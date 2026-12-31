#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/rtc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/timex.h>
#include <time.h>
#include <unistd.h>
#include "ak_thread.h"
#include "rtc_sync.h"
#include "ak_common.h"

static sem_t asleep, tick;
static pthread_t worker;
static bool stop, opened;
static time_t sys, hw;
static int reads, writes, open_count, read_delay;
static int boot_result, sys_sets;
static bool sys_fail, sys_mismatch;
int __wrap_system(const char *command)
{
    assert(!strcmp(command,"hwclock -s"));
    return boot_result;
}
int __wrap_clock_settime(clockid_t id, const struct timespec *time)
{
    assert(id == CLOCK_REALTIME && !time->tv_nsec);
    ++sys_sets;
    if (sys_fail) { errno = EIO; return -1; }
    sys = time->tv_sec + (sys_mismatch ? 5 : 0);
    return 0;
}
static enum { OK, BUSY, LEGACY, BAD_READ, BAD_DATE, BAD_WRITE, IGNORED_WRITE } fault;

/* The offline board reports TIME_ERROR even on successful frequency writes. */
static struct timex kernel_clock = {.status = STA_UNSYNC, .tick = 10000};
static int adj_calls, adj_writes, fail_call;
static bool ignore_freq;

int __wrap_adjtimex(struct timex *tx)
{
    ++adj_calls;
    if (tx->modes) {
        assert(adj_calls == 2 && !kernel_clock.freq);
        assert(tx->modes == ADJ_FREQUENCY && tx->freq == -5963776L);
        ++adj_writes;
    }
    if (adj_calls == fail_call) {
        errno = EPERM;
        return -1;
    }
    if (tx->modes && !ignore_freq) kernel_clock.freq = tx->freq;
    *tx = kernel_clock;
    return (tx->status & STA_UNSYNC) ? TIME_ERROR : TIME_OK;
}

int ak_thread_create(ak_pthread_t *id, thread_func fn, void *arg, int stack, int priority)
{
    assert(stack == ANYKA_THREAD_MIN_STACK_SIZE && priority == -1);
    return pthread_create(id, NULL, fn, arg);
}

int ak_thread_detach(ak_pthread_t id)
{
    worker = id; /* Join it at the end of the test instead. */
    return 0;
}

int __wrap_clock_nanosleep(clockid_t clock, int flags, const struct timespec *req, struct timespec *rem)
{
    static int calls;
    assert(clock == CLOCK_MONOTONIC && flags == 0 && req->tv_nsec == 0);
    assert(req->tv_sec == (calls == 1 ? 17 : 60));
    if (++calls == 1) {
        *rem = (struct timespec){17, 0};
        return EINTR;
    }
    assert(sem_post(&asleep) == 0 && sem_wait(&tick) == 0);
    if (stop) pthread_exit(NULL);
    return 0;
}

time_t __wrap_time(time_t *out)
{
    if (out) *out = sys;
    return sys;
}

int __wrap_open(const char *path, int flags, ...)
{
    assert(!opened && (flags & O_CLOEXEC));
    ++open_count;
    if (fault == LEGACY && !strcmp(path, "/dev/rtc0")) {
        errno = ENOENT;
        return -1;
    }
    assert(!strcmp(path, fault == LEGACY ? "/dev/rtc" : "/dev/rtc0"));
    if (fault == BUSY) {
        errno = EBUSY;
        return -1;
    }
    opened = true;
    return 42;
}

int __wrap_close(int fd)
{
    assert(fd == 42 && opened);
    opened = false;
    return 0;
}

int __wrap_ioctl(int fd, unsigned long request, ...)
{
    assert(opened && fd == 42);
    va_list args;
    va_start(args, request);
    struct rtc_time *value = va_arg(args, struct rtc_time *);
    va_end(args);
    struct tm date;
    if (request == RTC_RD_TIME) {
        ++reads;
        if (fault == BAD_READ) {
            errno = EIO;
            return -1;
        }
        assert(localtime_r(&hw, &date));
        *value = (struct rtc_time){date.tm_sec, date.tm_min, date.tm_hour, date.tm_mday,
                                   date.tm_mon, date.tm_year, date.tm_wday, date.tm_yday, -1};
        if (fault == BAD_DATE) value->tm_mday = 32;
        sys += read_delay;
        read_delay = 0;
        return 0;
    }
    assert(request == RTC_SET_TIME && localtime_r(&sys, &date));
    assert(value->tm_year == date.tm_year && value->tm_mon == date.tm_mon &&
           value->tm_mday == date.tm_mday && value->tm_wday == date.tm_wday &&
           value->tm_hour == date.tm_hour && value->tm_min == date.tm_min &&
           value->tm_sec == date.tm_sec);
    ++writes;
    if (fault == BAD_WRITE) {
        errno = EIO;
        return -1;
    }
    if (fault != IGNORED_WRITE) hw = sys;
    return 0;
}

static int sample(int delta)
{
    sys += 60;
    hw = sys + delta;
    open_count = reads = writes = 0;
    assert(sem_post(&tick) == 0 && sem_wait(&asleep) == 0);
    assert(!opened && writes <= 1);
    if (writes && fault != BAD_WRITE) assert(reads == 2);
    return writes;
}

static void stop_worker(void)
{
    stop = true;
    assert(sem_post(&tick) == 0 && pthread_join(worker, NULL) == 0);
    stop = false;
}

static void test_manual(time_t initial)
{
    sys = initial;
    boot_result = 1 << 8;
    rtc_sync_load();
    assert(!sample(3) && !sample(3) && !open_count);
    boot_result = 0;
    sys = 0;
    rtc_sync_load();
    sys = initial;
    assert(!sample(3) && !sample(3) && !open_count);

    rtc_sync_set_editing(true);
    struct ak_date value = {.year=2021, .month=1, .day=28, .hour=23, .minute=59, .second=59};
    assert(date_set(&value) == DATE_SYSTEM_ERROR && !sys_sets && !open_count);
    value.year = 2038;
    assert(date_set(&value) == DATE_SYSTEM_ERROR && !sys_sets);
    value.year = 2020;
    sys_fail = true;
    assert(date_set(&value) == DATE_SYSTEM_ERROR && sys_sets == 1 && !open_count);
    sys_fail = false; sys_mismatch = true;
    assert(date_set(&value) == DATE_SYSTEM_ERROR && sys_sets == 2 && !open_count);
    sys_mismatch = false;
    for (fault = BUSY; fault <= IGNORED_WRITE; ++fault) {
        hw = initial;
        reads = writes = 0;
        assert(date_set(&value) == (fault == LEGACY ? DATE_SAVED : DATE_RTC_ERROR));
        assert(!opened && writes == (fault != BUSY));
        assert(reads == (fault != BUSY && fault != BAD_WRITE));
    }
    fault = OK;
    rtc_sync_set_editing(false);
    assert(!sample(2) && !sample(2) && !open_count);
    rtc_sync_set_editing(true);
    for (int y = 1980; y <= 2037; ++y) {
        value.year = y;
        value.month = y == 2037 ? 11 : 0;
        value.day = y == 2037 ? 30 : 0;
        assert(date_set(&value) == DATE_SAVED && hw == sys);
        struct tm local;
        assert(localtime_r(&hw,&local) && local.tm_year == y-1900 && local.tm_mon == value.month &&
               local.tm_mday == value.day+1 && local.tm_hour == 23 && local.tm_min == 59);
    }
    sys = initial;
    rtc_sync_set_editing(false);
    assert(!sample(2) && sample(2)); // successful manual save re-enables calibration
    puts("PASS: invalid startup, SYS rejection/mismatch, manual RTC verification and 1980..2037");
}

#if TABA_CLOCK_AGING
static void check_startup(int calls, int sets)
{
    adj_calls = adj_writes = 0;
    rtc_sync_start();
    assert(sem_wait(&asleep) == 0); /* RTC worker starts even if adjtimex fails. */
    stop_worker();
    assert(adj_calls == calls && adj_writes == sets);
}

static void test_frequency(void)
{
    /* Only read/set/verify once across all of the minute ticks and manual edits. */
    assert(adj_calls == 3 && adj_writes == 1 && kernel_clock.freq == -5963776L);
    check_startup(1, 0); /* Application restart, not a reboot. */
    kernel_clock.freq = 65536;
    check_startup(1, 0);
    kernel_clock.freq = 0;
    kernel_clock.status = 0;
    check_startup(1, 0);
    kernel_clock.status = STA_UNSYNC | STA_PLL;
    check_startup(1, 0);
    kernel_clock.status = STA_UNSYNC;
    kernel_clock.tick = 9999;
    check_startup(1, 0);
    kernel_clock.tick = 10000;
    for (fail_call = 1; fail_call <= 3; ++fail_call) {
        kernel_clock.freq = 0;
        check_startup(fail_call, fail_call >= 2);
    }
    fail_call = 0;
    kernel_clock.freq = 0;
    ignore_freq = true;
    check_startup(3, 1);
    assert(kernel_clock.freq == 0);
    puts("PASS: -91 ppm once at startup, UNSYNC, restart, other adjustments and failures");
}
#endif

int main(void)
{
    alarm(15);
    assert(sem_init(&asleep, 0, 0) == 0 && sem_init(&tick, 0, 0) == 0);
    struct tm date = {.tm_year = 126, .tm_mon = 11, .tm_mday = 31, .tm_hour = 23,
                      .tm_min = 56, .tm_sec = 58, .tm_isdst = -1};
    sys = mktime(&date);
    rtc_sync_load();
    rtc_sync_start();
    assert(sem_wait(&asleep) == 0);
    assert(!sample(1) && !sample(2) && sample(3) && hw == sys); /* RTC already in January. */
    assert(!sample(-2) && !sample(2) && !sample(-2) && sample(-2));
    assert(!sample(2) && !sample(1) && !sample(2));
    rtc_sync_set_editing(true);
    assert(!sample(2) && !open_count);
    rtc_sync_set_editing(false);
    assert(!sample(2) && sample(2));
    assert(!sample(2));
    read_delay = 1;
    assert(!sample(2)); /* A read straddling the SYS tick is only 1 s clear. */
    assert(!sample(2));
    read_delay = 3;
    assert(!sample(3) && !sample(3));
    assert(!sample(61) && !sample(61));
    sys = 0;
    assert(!sample(3) && !sample(3)); /* Invalid startup date. */
    sys = mktime(&date);
    for (fault = BUSY; fault <= IGNORED_WRITE; ++fault) {
        assert(!sample(0) && !sample(2));
        assert(sample(2) == (fault == LEGACY || fault == BAD_WRITE || fault == IGNORED_WRITE));
        if (fault == LEGACY) assert(open_count == 2);
    }
    fault = OK;
    assert(!sample(2) && sample(2));
    assert(!sample(2));
    fault = BAD_READ;
    assert(!sample(2));
    fault = OK;
    assert(!sample(2) && sample(2));
    puts("PASS: RTC threshold, direction, date rollover, editing, device errors and readback");

    /* Measured 580 s relative gain in 88 h 45 min. The worker must not step SYS. */
    time_t start = sys;
    int elapsed = 0, corrections = 0;
    for (int minute = 1; minute <= 5325; ++minute) {
        int delta = ++elapsed * 580 / 5325;
        if (sample(delta)) {
            assert(delta >= 2 && hw == sys);
            elapsed = 0;
            ++corrections;
        }
        assert(sys == start + 60 * minute && labs(hw - sys) <= 2);
    }
    assert(corrections > 0);
    printf("PASS: 5325 simulated minutes, %d verified corrections, RTC-SYS within 2 s\n", corrections);
    test_manual(mktime(&date));
    stop_worker();
#if TABA_CLOCK_AGING
    test_frequency();
#else
    assert(adj_calls == 0);
    puts("PASS: normal build never calls adjtimex");
#endif
    sem_destroy(&tick);
    sem_destroy(&asleep);
    return 0;
}
