/* Host-only boundary fakes. Exercise production password, card and lock code. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include "gpio_api.h"
#include "gpio_control.h"
#include "layout_base.h"
#include "leo_audio_play.h"
#include "uart.h"

static unsigned long now_ms = 10000;
STR_IntercomClass Intercom;
static bool audio_busy, testing_amp, fail_amp;
static unsigned amp_writes, settle_ms;
static GPIO_LEVEL amp_output;
bool audio_play_busy_or_tail(void) { return audio_busy; }

/* Run the real worker on a host pthread. Only one side of the semaphore handoff
 * runs at a time. Its actual condvar deadline (not a test-side pulse model)
 * determines when it next runs. Signals wake it earlier; no real-time sleeps. */
static sem_t resume, parked;
static void *(*worker)(void *);
static void *worker_arg;
static pthread_cond_t *waiting_on;
static unsigned long wake_ms;
static bool notified, fail_create, fail_clock, fail_condclock, fail_wait;

static void *start_worker(void *unused)
{
    assert(sem_wait(&resume) == 0);
    return worker(worker_arg);
}
int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int __wrap_pthread_create(pthread_t *id, const pthread_attr_t *attr, void *(*fn)(void *), void *arg)
{
    if (fail_create) return EAGAIN;
    assert(!worker);
    worker = fn;
    worker_arg = arg;
    return __real_pthread_create(id, attr, start_worker, NULL);
}
int __wrap_clock_gettime(clockid_t clock, struct timespec *t)
{
    assert(clock == CLOCK_MONOTONIC);
    if (fail_clock) { errno = EIO; return -1; }
    *t = (struct timespec){now_ms / 1000, now_ms % 1000 * 1000000L};
    return 0;
}
int __real_pthread_condattr_setclock(pthread_condattr_t *, clockid_t);
int __wrap_pthread_condattr_setclock(pthread_condattr_t *a, clockid_t clock)
{
    assert(clock == CLOCK_MONOTONIC);
    return fail_condclock ? EINVAL : __real_pthread_condattr_setclock(a, clock);
}
static unsigned long ms_ceil(const struct timespec *ts)
{
    assert(ts->tv_nsec >= 0 && ts->tv_nsec < 1000000000L);
    return ts->tv_sec * 1000UL + (ts->tv_nsec + 999999L) / 1000000L;
}
static void park_until(pthread_cond_t *c, unsigned long deadline_ms)
{
    wake_ms = deadline_ms;
    waiting_on = c;
    notified = false;
    assert(sem_post(&parked) == 0 && sem_wait(&resume) == 0);
    waiting_on = NULL;
}
int __wrap_nanosleep(const struct timespec *req, struct timespec *rem)
{
    if (testing_amp) {
        settle_ms += ms_ceil(req);
        now_ms += ms_ceil(req);
        return 0;
    }
    park_until(NULL, now_ms + ms_ceil(req));  /* Worker backs off after a failed LOW. */
    return 0;
}
static int wait_until(pthread_cond_t *c, pthread_mutex_t *m, unsigned long deadline_ms)
{
    assert(pthread_mutex_unlock(m) == 0);
    park_until(c, deadline_ms);
    assert(pthread_mutex_lock(m) == 0);
    return notified ? 0 : ETIMEDOUT;
}
int __wrap_pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m)
{
    return wait_until(c, m, ULONG_MAX);
}
int __wrap_pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *ts)
{
    if (fail_wait) return EINVAL;
    return wait_until(c, m, ms_ceil(ts));
}
int __wrap_pthread_cond_signal(pthread_cond_t *c)
{
    if (c == waiting_on) notified = true;
    return 0;
}
int __wrap_pthread_cond_broadcast(pthread_cond_t *c) { return __wrap_pthread_cond_signal(c); }

static void advance(unsigned long ms)
{
    unsigned long target = now_ms + ms;
    while (worker && (notified || wake_ms <= target)) {
        if (!notified && now_ms < wake_ms) now_ms = wake_ms;
        assert(sem_post(&resume) == 0 && sem_wait(&parked) == 0);
    }
    now_ms = target;
}

static GPIO_LEVEL lock_level = GPIO_LEVEL_LOW;
static unsigned int highs, lows, fail_lows;

bool gpio_set(const int pin, GPIO_LEVEL level)
{
    assert(level == GPIO_LEVEL_LOW || level == GPIO_LEVEL_HIGH);
    if (pin == IO_AMPLIFIER_CTRL) {
        assert(testing_amp);
        ++amp_writes;
        if (fail_amp) return false;
        amp_output = level;
        return true;
    }
    if (pin == IO_CAMERA_POWER_CTRL) return true;
    assert(pin == IO_LOCK_CTRL);
    if (level == GPIO_LEVEL_HIGH) {
        ++highs;
    } else {
        ++lows;
        if (fail_lows) {
            --fail_lows;
            return false;  /* Pin stays energized until a write succeeds. */
        }
    }
    lock_level = level;
    return true;
}

unsigned long long os_get_ms(void) { return now_ms; }
void ak_get_ostime(struct ak_timeval *t)
{
    *t = (struct ak_timeval){now_ms / 1000, now_ms % 1000 * 1000};
}
long ak_diff_ms_time(const struct ak_timeval *a, const struct ak_timeval *b)
{
    return ((long)a->sec - (long)b->sec) * 1000 + ((long)a->usec - (long)b->usec) / 1000;
}

static void (*keys[KEY_INDEX_TOTAL][KEY_STATE_TOTAL])(void);
bool key_touch_handle_register(KEY_INDEX k, KEY_STATE s, void (*f)(void))
{
    keys[k][s] = f;
    return true;
}

static void type_digits(const char *digits)
{
    for (; *digits; ++digits) {
        void (*f)(void) = keys[KEY_INDEX_0 + *digits - '0'][KEY_STATE_DOWN];
        assert(f);
        f();
    }
}

/* In-memory credentials and UART. No devices, real credentials or card database. */
char *get_string_conf(enum sys_conf index)
{
    return index == UNLOCK_PASSWORD ? "7 1 8 2 9 3" : "4 4 4 4 4 4";
}
bool card_registered(const char *id) { return !strcmp(id, "ID:212121212121212121212121"); }
static char card_byte;
int uart_receive(int fd, char *buf, int len, int timeout)
{
    assert(fd == -1 && len == 12);
    if (!card_byte) return 0;
    memset(buf, card_byte, len);
    card_byte = 0;
    return len;
}
static void scan(char byte)
{
    card_byte = byte;
    swiping_card_event_detect(-1);  /* Receive a complete synthetic card. */
}

/* Other dependencies of the linked layouts (presentation, audio, settings, navigation). */
layout layout_dial, layout_settings;
STR_UserData UserData;
int get_int_conf(enum sys_conf i) { return 0; }
int set_string_conf(enum sys_conf i, char *v) { assert(0 && "unexpected credential edit"); return -1; }
void os_layout_goto(const layout *to) {}
void goto_layout_standby(void) {}
bool standby_timer_open(int ms, void (*f)(void)) { return true; }
bool standby_timer_close(void) { return true; }
int unlock_password_is_set(void) { return 1; }
bool standby_timer_reset(void) { return true; }
void taba_btn_display(void) {}
void swiping_card_sound_play(void) {}
void warn_sound_play(void) {}
void card_manage_success_sound_play(void) { assert(0 && "unexpected card enrollment"); }
void card_manage_warn_sound_play(void) { assert(0 && "unexpected card management warning"); }
enum language language_get(void) { return language_english; }
void *font_str(STRING_ID id) { return "test"; }
bool icon_init(icon *i, const position *p, const resource *r) { *i = (icon){0}; return true; }
bool icon_display(const icon *i) { return true; }
bool text_init(text *t, const position *p, int size) { *t = (text){0}; return true; }
bool text_display(text *t, const char *str) { return true; }
bool gui_erase(const position *p, unsigned int c) { return true; }
bool draw_rect(const position *p, unsigned int c) { return true; }

static void test_password(void)
{
    layout_password.init();
    layout_password.enter();
    type_digits("111111");
    layout_password.timer();
    assert(!highs);
    layout_password.quit();
    layout_password.enter();
    type_digits("718293");
    assert(lock_level == GPIO_LEVEL_HIGH);
    unsigned int before = lows;
    layout_password.quit();  /* Leave before even the first welcome redraw. */
    advance(899);
    assert(lows == before && lock_level == GPIO_LEVEL_HIGH);
    advance(1);
    assert(lock_level == GPIO_LEVEL_LOW);

    before = highs;
    layout_password.enter();
    for (int i = 0; i < 35; ++i) layout_password.timer();
    assert(highs == before && lock_level == GPIO_LEVEL_LOW);  /* No stale authorization. */
    type_digits("718293");
    layout_password.timer();  /* Leave during welcome this time. */
    layout_password.quit();
    assert(lock_level == GPIO_LEVEL_HIGH);
    advance(900);
    assert(lock_level == GPIO_LEVEL_LOW);
    before = highs;
    layout_password.enter();
    layout_password.timer();
    assert(highs == before);
}

static void test_card(void)
{
    scan('?');  /* Not enrolled. */
    advance(300);
    swiping_card_event_detect(-1);
    assert(!highs);
    scan('!');  /* Enrolled. Stop polling UART immediately after authorization. */
    assert(lock_level == GPIO_LEVEL_HIGH);
    unsigned int before = lows;
    advance(999);
    assert(lows == before && lock_level == GPIO_LEVEL_HIGH);
    advance(1);
    assert(lock_level == GPIO_LEVEL_LOW);
}

static void test_overlap(void)
{
    camera_power_gpio_control(false);
    assert(!intercom_open_door(true) && !highs);
    assert(card_open_door_pulse());
    unsigned int before = lows;
    advance(20);
    assert(password_open_door_pulse());  /* Shorter new pulse must not truncate the card. */
    advance(979);
    assert(lock_level == GPIO_LEVEL_HIGH && lows == before);
    advance(1);
    assert(lock_level == GPIO_LEVEL_LOW);

    assert(camera_power_gpio_control(true));
    assert(password_open_door_pulse());
    before = lows;
    advance(800);
    assert(password_open_door_pulse());  /* Fresh authorization renews this source. */
    advance(899);
    assert(lock_level == GPIO_LEVEL_HIGH && lows == before);
    assert(intercom_open_door(true));
    advance(2000);  /* Timed authorization expires underneath the intercom hold. */
    assert(lock_level == GPIO_LEVEL_HIGH && lows == before);
    assert(camera_power_gpio_control(false));
    assert(intercom_open_door(false));  /* END must still work after camera-off. */
    assert(lock_level == GPIO_LEVEL_LOW);

    assert(camera_power_gpio_control(true));
    assert(intercom_open_door(true));
    assert(card_open_door_pulse());
    before = lows;
    advance(300);
    assert(intercom_open_door(false));  /* Ending intercom cannot clear the card. */
    advance(699);
    assert(lock_level == GPIO_LEVEL_HIGH && lows == before);
    advance(1);
    assert(lock_level == GPIO_LEVEL_LOW);
}

static void test_intercom_limit(void)
{
    assert(camera_power_gpio_control(true));
    assert(intercom_open_door(true));
    unsigned int before = lows;
    for (int i = 0; i < 3; ++i) {
        advance(800);
        assert(intercom_open_door(true));  /* B2 retransmissions are not new grants. */
    }
    advance(2599);
    assert(lock_level == GPIO_LEVEL_HIGH && highs == 1 && lows == before);
    advance(1);  /* No B3 and no more traffic or UI activity. */
    assert(lock_level == GPIO_LEVEL_LOW && lows == before + 1);
    assert(intercom_open_door(false) && lows == before + 1);

    assert(intercom_open_door(true));
    advance(100);
    assert(intercom_open_door(false) && lock_level == GPIO_LEVEL_LOW);
    advance(100);
    assert(intercom_open_door(true));
    advance(4999);  /* The previous deadline cannot shorten this grant. */
    assert(lock_level == GPIO_LEVEL_HIGH);
    advance(1);
    assert(lock_level == GPIO_LEVEL_LOW);

    assert(intercom_open_door(true));
    advance(4500);
    assert(card_open_door_pulse());
    advance(500);
    assert(intercom_open_door(false));
    advance(499);
    assert(lock_level == GPIO_LEVEL_HIGH);
    advance(1);
    assert(lock_level == GPIO_LEVEL_LOW);

    assert(intercom_open_door(true));
    advance(100);
    assert(password_open_door_pulse());
    advance(4899);
    assert(lock_level == GPIO_LEVEL_HIGH);
    fail_lows = 1;
    advance(1);
    assert(!fail_lows && lock_level == GPIO_LEVEL_HIGH);
    advance(50);
    assert(lock_level == GPIO_LEVEL_LOW);

    fail_wait = true;
    assert(intercom_open_door(true));
    advance(0);
    assert(lock_level == GPIO_LEVEL_LOW);
}

static void test_low_retry(void)
{
    assert(password_open_door_pulse());
    unsigned int before = lows;
    fail_lows = 2;
    advance(900);
    assert(lows > before);
    advance(1000);  /* No more page, UART or lock calls to drive a retry. */
    assert(lows >= before + 3 && !fail_lows && lock_level == GPIO_LEVEL_LOW);

    assert(camera_power_gpio_control(true) && intercom_open_door(true));
    fail_lows = 1;
    intercom_open_door(false);
    advance(1000);
    assert(!fail_lows && lock_level == GPIO_LEVEL_LOW);

    /* A pending retry is not permission to write LOW over a fresh grant. */
    assert(card_open_door_pulse());
    fail_lows = 1;
    advance(1000);
    assert(!fail_lows);
    assert(password_open_door_pulse());
    before = lows;
    advance(899);
    assert(lows == before && lock_level == GPIO_LEVEL_HIGH);
    advance(1);
    assert(lock_level == GPIO_LEVEL_LOW);
}

static void test_amplifier(void)
{
    testing_amp = true;
    assert(amplifier_gpio_control(false) && amp_output == GPIO_LEVEL_HIGH);
    amplifier_prepare_click();
    amplifier_prepare_click();
    assert(amp_writes == 2 && settle_ms == 20 && amp_output == GPIO_LEVEL_LOW);

    amplifier_standby_begin();
    now_ms += 299;
    amplifier_standby_poll();
    assert(amp_writes == 2);
    assert(amplifier_gpio_control(true));  /* Wake before the deadline. */
    now_ms += 100;
    amplifier_standby_poll();
    assert(amp_writes == 2);

    amplifier_standby_begin();
    now_ms += 300;
    audio_busy = true;
    amplifier_standby_poll();
    audio_busy = false;
    Intercom.status = INT_TALK;
    amplifier_standby_poll();
    assert(amp_writes == 2);
    Intercom.status = INT_IDLE;
    fail_amp = true;
    amplifier_standby_poll();
    assert(amp_writes == 3 && amp_output == GPIO_LEVEL_LOW);
    fail_amp = false;
    amplifier_standby_poll();
    assert(amp_writes == 4 && amp_output == GPIO_LEVEL_HIGH);

    assert(amplifier_gpio_control(true));  /* UI opened the amp first. */
    now_ms += 8;
    amplifier_prepare_click();
    assert(amp_writes == 5 && settle_ms == 32);
    assert(!highs && !lows);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    alarm(10);  /* Diagnose a stalled worker instead of hanging the test suite. */
    assert(sem_init(&resume, 0, 0) == 0 && sem_init(&parked, 0, 0) == 0);
    if (!strcmp(argv[1], "password")) test_password();
    else if (!strcmp(argv[1], "amplifier")) test_amplifier();
    else if (!strcmp(argv[1], "card")) test_card();
    else if (!strcmp(argv[1], "overlap")) test_overlap();
    else if (!strcmp(argv[1], "intercom-limit")) test_intercom_limit();
    else if (!strcmp(argv[1], "low-retry")) test_low_retry();
    else {
        fail_create = !strcmp(argv[1], "no-worker");
        fail_condclock = !strcmp(argv[1], "no-timed-wait");
        fail_clock = !strcmp(argv[1], "no-clock");
        assert(fail_create || fail_clock || fail_condclock);
        assert(!password_open_door_pulse() && !card_open_door_pulse());
        assert(camera_power_gpio_control(true));
        assert(!intercom_open_door(true));
        assert(!highs && lock_level == GPIO_LEVEL_LOW);
    }
    fprintf(stderr, "PASS: door lock / %s\n", argv[1]);
    return 0;
}
