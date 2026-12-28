#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/rtc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "ak_thread.h"
#include "rtc_sync.h"

static sem_t asleep, tick;
static pthread_t worker;
static bool stop, opened;
static time_t sys, hw;
static int reads, writes, open_count, read_delay;
static enum { OK, BUSY, LEGACY, BAD_READ, BAD_DATE, BAD_WRITE, IGNORED_WRITE } fault;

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

int main(void)
{
    alarm(15);
    assert(sem_init(&asleep, 0, 0) == 0 && sem_init(&tick, 0, 0) == 0);
    rtc_sync_start();
    assert(sem_wait(&asleep) == 0);
    struct tm date = {.tm_year = 126, .tm_mon = 11, .tm_mday = 31, .tm_hour = 23,
                      .tm_min = 56, .tm_sec = 58, .tm_isdst = -1};
    sys = mktime(&date);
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
    stop = true;
    assert(sem_post(&tick) == 0 && pthread_join(worker, NULL) == 0);
    sem_destroy(&tick);
    sem_destroy(&asleep);
    return 0;
}
