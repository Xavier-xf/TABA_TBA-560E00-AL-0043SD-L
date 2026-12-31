/* Drive the actual dial-page key bindings and observe the dialog's rendered text. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "layout_base.h"
#include "key_diag.h"
#include "rtc_sync.h"
#if KEY_DIAG
/* Use a deterministic clock and drain the same ring as the serial reporter. */
#include <time.h>
static uint32_t now_us;
static int fake_clock(clockid_t id, struct timespec *ts)
{
    assert(id == CLOCK_MONOTONIC);
    ts->tv_sec = now_us / 1000000;
    ts->tv_nsec = (now_us % 1000000) * 1000;
    return 0;
}
#define clock_gettime fake_clock
#include "key_diag.c"
#undef clock_gettime
#endif

static void (*keys[KEY_INDEX_TOTAL][KEY_STATE_TOTAL])(void);
static int paints, calls, limit_prompts, x_labels, door_pulses, door_sounds;
static char last_status[128];
extern bool standby_timer_check(void);
static char painted[16], digital_time[6];
static int clock_paints, password_prompts, saves, monitoring_titles, leave_prompts;
static int active_labels;
static char active_value[4];
static MONITOR_VIEW monitor_view;
static bool rtc_paused, read_error, rtc_ready = true;
static DateSaveResult save_result;
static int arrow_y, highlight_y, stars, placeholders, status_paints, standby_polls;
static const layout *page = &layout_dial;

static void check_bounds(const position *p)
{
    if (page == &layout_time_set || page == &layout_password)
        assert(p->point.y >= TABA_LOGO_Y || p->point.y + p->vector.height <= TABA_LOGO_Y);
}
static enum language lang = language_english;
static struct ak_date rtc = {.year = 2026, .month = 0, .day = 0, .hour = 9, .minute = 5};
static char last_password_row[2][96];
static text last_settings_card_text;
static text last_settings_floor_text;
static char last_settings_card_str[64];

bool key_touch_handle_register(KEY_INDEX k, KEY_STATE s, void (*f)(void))
{
    keys[k][s] = f;
    return true;
}

bool text_display(text *t, const char *str)
{
    if (!strcmp(str, font_str(STR_MONITORING))) {
        assert((page == &layout_dial || page == &layout_standby) && t->align == CENTER_MIDDLE);
        ++monitoring_titles;
    }
    if (!strcmp(str, "Unit 96 left")) ++leave_prompts;
    if (!strcmp(str, font_str(STR_ACTIVE_DEVICES))) {
        assert(page == &layout_dial || page == &layout_standby);
        assert(t->align == RIGHT_MIDDLE && t->pos.point.x == 250 && t->pos.point.y == 8);
        ++active_labels;
    }
    if (t->font_color == 0xff7affff) {
        assert(t->align == CENTER_MIDDLE && strlen(str) < sizeof active_value);
        strcpy(active_value, str);
    }
    if (t->pos.point.x == 364 && t->pos.point.y == 8) {
        assert(t->erase && strlen(str) == 5);
        strcpy(digital_time, str);
        ++clock_paints;
    }
    check_bounds(&t->pos);
    if (page == &layout_time_set && t->pos.point.y == 0) {
        assert(t->pos.vector.height <= TABA_LOGO_Y);
        snprintf(last_status, sizeof last_status, "%s", str);
    }
    if (page == &layout_dial && !strcmp(str, font_str(STR_DIAL_UNIT))) {
        assert(t->font_size == 32);
        assert(t->pos.point.y == (lang == language_english ? 217 : 219));
    }
    if (page == &layout_dial && !strcmp(str, font_str(STR_HOME_ID_SET_LIMIT))) {
        assert(t->pos.point.y + t->pos.vector.height < 220);
        assert(t->erase && t->bg_color && t->font_color == 0xfffed606);
        ++limit_prompts;
    }
    if (page == &layout_dial && t->pos.point.y == 162 && lang == language_persian) {
        assert(!strcmp(str, "برای تصحیح فشار دهید"));
        assert(t->align == RIGHT_MIDDLE && t->pos.point.x + t->pos.vector.width == 380);
        ++x_labels;
    }
    if (page == &layout_settings && !strcmp(str, font_str(STR_SET_CARD_MANAGEMENT))) {
        last_settings_card_text = *t;
        snprintf(last_settings_card_str, sizeof(last_settings_card_str), "%s", str);
    }
    if (page == &layout_settings && !strcmp(str, font_str(STR_SET_CONFIGURE_UNIT_ADDR))) {
        last_settings_floor_text = *t;
    }
    if (page == &layout_password && t->pos.point.y < TABA_LOGO_Y) {
        if (t->pos.vector.width == 32) {
            assert(!strcmp(str, "*"));
            ++stars;
        } else if (t->pos.point.y == 155) {
            snprintf(last_status, sizeof(last_status), "%s", str);
            ++status_paints;
        } else {
            assert(strstr(str, lang == language_english ? "6-Digit" : "6 رقم"));
            if (t->pos.point.y == 4)
                snprintf(last_password_row[0], sizeof(last_password_row[0]), "%s", str);
            else if (t->pos.point.y == 79)
                snprintf(last_password_row[1], sizeof(last_password_row[1]), "%s", str);
            if (t->font_color == 0xFFFFD740) highlight_y = t->pos.point.y;
            ++password_prompts;
        }
    }
    if (t != &DialClass.dialog_box[DIAL_NUMBER_DIALOG_BOX]->font.text1) return true;
    assert(t->font_size == 25 && t->align == CENTER_MIDDLE);
    assert(t->pos.point.y + t->offset.y == (lang == language_english ? 222 : 228));
    assert(strlen(str) < sizeof(painted));
    strcpy(painted, str);
    return true;
}

static int password_pages;
void os_layout_goto(const layout *to)
{
    if (to == &layout_calling) { ++calls; return; }
    assert(to == &layout_password || to == &layout_dial || to == &layout_standby ||
           to == &layout_settings || to == &layout_time_set || to == &layout_system_set);
    if (to == &layout_password) ++password_pages;
    memset(keys, 0, sizeof(keys));
    if (page->quit) page->quit();
    assert(!rtc_paused);
    page = to;
    if (page->enter) page->enter();
    assert(rtc_paused == (page == &layout_time_set));
}

/* Hardware and other pages referenced by the layout, but not under test. */
layout layout_system_set, layout_card_manage, layout_OutPUT;
MONITOR_VIEW intercom_monitor_poll(bool show) { return monitor_view; }
CALL_STATUS intercom_call_poll(void) { assert(0); return CALL_IDLE; }
unsigned int intercom_call_cancel(bool manual) { assert(0); }
STR_SystemSetClass SystemSetClass;
STR_IntercomClass Intercom;
static long clock_ms;
unsigned long long os_get_ms(void) { return clock_ms; }
bool bg_resource_load(const resource *r, const position *p, const point *o, align a) { return true; }
void amplifier_standby_begin(void) { assert(page == &layout_standby); standby_polls = 0; }
void amplifier_standby_poll(void) { assert(page == &layout_standby); ++standby_polls; }
bool amplifier_gpio_control(bool on) { assert(on); return true; }
bool analog_clock_init(const analog_clock *c) { return true; }
bool analog_clock_update(void) { return true; }
bool analog_clock_deinit(void) { return true; }
int ak_get_localdate(struct ak_date *d)
{
    if (read_error) return AK_FAILED;
    *d = rtc;
    return AK_SUCCESS;
}
bool rtc_sync_is_ready(void) { return rtc_ready; }
void rtc_sync_set_editing(bool editing)
{
    assert(page == &layout_time_set && rtc_paused != editing);
    rtc_paused = editing;
}
DateSaveResult __wrap_date_set(const struct ak_date *d)
{
    assert(rtc_paused && d->year >= RTC_YEAR_MIN && d->year <= RTC_YEAR_MAX);
    ++saves;
    if (save_result != DATE_SYSTEM_ERROR) rtc = *d;
    rtc_ready = save_result == DATE_SAVED;
    return save_result;
}
void swiping_card_sound_play(void) { ++door_sounds; }
void warn_sound_play(void) { assert(0); }
bool password_open_door_pulse(void) { ++door_pulses; return true; }
static int unlock_configured = 1;
static int settings_writes;
static bool settings_error;
static char unlock_pwd_buf[32] = "2 2 2 2 2 2";
static char setting_pwd_buf[32] = "3 3 3 3 3 3";
int unlock_password_is_set(void) { return unlock_configured; }
char *get_string_conf(enum sys_conf index)
{
    assert(index == UNLOCK_PASSWORD || index == SET_PASSWORD);
    return index == UNLOCK_PASSWORD ? unlock_pwd_buf : setting_pwd_buf; /* Synthetic fixtures. */
}
int set_string_conf(enum sys_conf index, char *value)
{
    ++settings_writes;
    if (settings_error) return -1;
    assert(index == UNLOCK_PASSWORD || index == SET_PASSWORD);
    if (index == UNLOCK_PASSWORD) {
        snprintf(unlock_pwd_buf, sizeof(unlock_pwd_buf), "%s", value);
        unlock_configured = value[0] != '\0';
    } else {
        snprintf(setting_pwd_buf, sizeof(setting_pwd_buf), "%s", value);
    }
    return 0;
}
void ak_get_ostime(struct ak_timeval *t)
{
    t->sec = clock_ms / 1000;
    t->usec = clock_ms % 1000 * 1000;
}
long ak_diff_ms_time(const struct ak_timeval *a, const struct ak_timeval *b)
{
    return ((long)a->sec - (long)b->sec) * 1000 + ((long)a->usec - (long)b->usec) / 1000;
}
enum language language_get(void) { return lang; }
bool icon_init(icon *i, const position *p, const resource *r)
{
    *i = (icon){0};
    if (p) i->pos = *p;
    if (r) i->res = *r;
    return true;
}
bool icon_display(const icon *i)
{
    check_bounds(&i->pos);
    if (page == &layout_password && i->res.id == ROM_R_IMG_SET_PAGE_FOCUS_PNG)
        arrow_y = i->pos.point.y;
    return true;
}
bool text_init(text *t, const position *p, int size) { *t = (text){.pos = *p, .font_size = size}; return true; }
bool gui_erase(const position *p, unsigned int c)
{
    check_bounds(p);
    if (!c && (p->vector.height == 272 || (p->point.y == 8 && p->vector.width == 218)))
        active_value[0] = 0;
    if (p == &DialClass.dialog_box[DIAL_NUMBER_DIALOG_BOX]->box.pos) {
        assert(c == 0 && p->point.x == 155 && p->point.y == 221);
        assert(p->vector.width == 176 && p->vector.height == 36);
        painted[0] = '\0';
        ++paints;
    }
    if (page == &layout_password && p->point.y == arrow_y && p->vector.height == 32)
        arrow_y = 0;
    return true;
}
bool draw_rect(const position *p, unsigned int c)
{
    check_bounds(p);
    if (page == &layout_password && p->vector.height == 2) ++placeholders;
    return true;
}

static void key(KEY_INDEX k, KEY_STATE s)
{
#if KEY_DIAG
    now_us += 10000;
    key_diag_dispatch_begin(now_us - 300, now_us - 200, (struct key_scan){0}, "dial",
                            s == KEY_STATE_DOWN ? "down" : s == KEY_STATE_UP ? "up" : "long");
    if (s == KEY_STATE_DOWN) now_us += 500; /* global callback */
#endif
    if (s == KEY_STATE_DOWN) standby_timer_reset();
    if (keys[k][s]) keys[k][s]();
#if KEY_DIAG
    now_us += 700;
    key_diag_dispatched();
#endif
}

static void type_digits(const char *s)
{
    for (; *s; ++s) {
        KEY_INDEX k = KEY_INDEX_0 + (*s - '0');
        key(k, KEY_STATE_DOWN);
        key(k, KEY_STATE_UP);
    }
}

static void tap_x(void)
{
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
}

static void expect_room(const char *digits)
{
    for (size_t i = 0; i < sizeof(DialClass.home_id); ++i)
        assert(DialClass.home_id[i] == (i < strlen(digits) ? digits[i] - '0' : 0));
}

static void expect_edit(const char *digits, const char *screen, int draws)
{
    expect_room(digits);  /* Includes zeroing the removed element. */
    assert(DialClass.dialog_box[DIAL_NUMBER_DIALOG_BOX]->cursor.index == strlen(digits));
    assert(paints == draws && strcmp(painted, screen) == 0);
}

static void test_edit(void)
{
    type_digits("1234");
    expect_edit("1234", "1 2 3 4", 4);
    type_digits("5");
    expect_edit("1234", "1 2 3 4", 4);
    for (int i = 0; i < 32; ++i) type_digits("6789012345");
    expect_edit("1234", "1 2 3 4", 4);

    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    expect_edit("123", "1 2 3", 5);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    expect_edit("123", "1 2 3", 5);
    type_digits("5");
    expect_edit("1235", "1 2 3 5", 6);
    for (int i = 0; i < 4; ++i) tap_x();
    expect_edit("", "", 10);
    assert(page == &layout_dial);
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    assert(page == &layout_dial);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    assert(page == &layout_standby && !strcmp(digital_time, "09:05"));
    expect_edit("", "", 10);
    ++rtc.second;
    page->timer();
    assert(clock_paints == 1);
    ++rtc.minute;
    page->timer();
    assert(clock_paints == 2 && !strcmp(digital_time, "09:06"));
    /* Standby short presses on X, UP, DOWN and OK must have no effect. */
    tap_x();
    key(KEY_INDEX_UP, KEY_STATE_DOWN);
    key(KEY_INDEX_UP, KEY_STATE_UP);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    key(KEY_INDEX_DOWN, KEY_STATE_UP);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    key(KEY_INDEX_POUND, KEY_STATE_UP);
    assert(page == &layout_standby);
    /* Digit key wakes standby into dial, then X clears and stays on dial. */
    type_digits("1");
    assert(page == &layout_dial);
    tap_x();
    assert(page == &layout_dial);
    puts("PASS: four-digit limit, X down/up, erase and refill (1235)");
}

static void test_dial_limit(void)
{
    assert(page == &layout_dial && !calls);
    limit_prompts = 0; /* diagnostic stress also exercises 4321 */
    lang = language_persian;
    os_layout_goto(&layout_dial);
    int labels = x_labels;
    assert(labels > 0);
    type_digits("310");
    assert(!limit_prompts);
    type_digits("0");
    assert(limit_prompts == 1 && !strcmp(painted, "3 1 0 0"));
    clock_ms += 1499;
    page->timer();
    assert(x_labels == labels);
    ++clock_ms;
    page->timer();
    assert(x_labels == labels + 1 && !strcmp(painted, "3 1 0 0"));
    key(KEY_INDEX_RING, KEY_STATE_DOWN);
    assert(limit_prompts == 2 && !calls && page == &layout_dial);
    tap_x();
    assert(x_labels == labels + 2 && !strcmp(painted, "3 1 0"));
    key(KEY_INDEX_RING, KEY_STATE_DOWN);
    assert(calls == 1 && CallingClass.call_object == CALL_USER);
    expect_room("0310");
    calls = 0;
    lang = language_english;
    os_layout_goto(&layout_dial);
    type_digits("99999");
    assert(limit_prompts == 3 && !strcmp(painted, "9 9 9 9"));
    key(KEY_INDEX_RING, KEY_STATE_DOWN);
    assert(limit_prompts == 4 && !calls);
    os_layout_goto(&layout_standby);
    type_digits("1");
    clock_ms += 2000;
    page->timer();
    assert(!strcmp(painted, "1") && !calls);
    tap_x();
    puts("PASS: T32 out-of-range prompt, timeout, X correction, no call and no stale prompt");
}

static void test_dial_digits(void)
{
    for (char c = '0'; c <= '9'; ++c) {
        char digit[] = {c, 0};
        type_digits(digit);
        assert(!strcmp(painted, digit));
        tap_x();
        assert(!strcmp(painted, ""));
    }
    type_digits("1808");
    assert(!strcmp(painted, "1 8 0 8"));
    tap_x();
    assert(!strcmp(painted, "1 8 0"));
    os_layout_goto(&layout_dial);
    assert(!strcmp(painted, ""));
    puts("PASS: common text path for digits 0-9, 1808, backspace and re-entry");
}

static void enter_unlock(void);

static void test_monitor_overlay(void)
{
    assert(page == &layout_dial && lang == language_english);
    int before = calls;
    Intercom.status = INT_TALK;
    monitor_view.session = 1;
    monitor_view.active_devices = 2;
    page->timer();
    assert(monitoring_titles == 1 && calls == before);
    assert(active_labels == 1 && !strcmp(active_value, "2"));
    monitor_view.left_room = 96;
    monitor_view.active_devices = 1;
    page->timer();
    page->timer();
    assert(leave_prompts == 1 && active_labels == 2 && !strcmp(active_value, "1"));
    tap_x(); /* No standby transition on UP and no immediate re-opening. */
    page->timer();
    assert(page == &layout_dial && monitoring_titles == 1 && calls == before && !*active_value);
    monitor_view = (MONITOR_VIEW){.session = 2};
    page->timer();
    assert(monitoring_titles == 2);
    type_digits("98");
    assert(!strcmp(painted, "9 8"));
    ++monitor_view.session;
    page->timer(); /* Existing input is never covered. */
    assert(monitoring_titles == 2 && calls == before && !strcmp(painted, "9 8"));
    tap_x(); tap_x();
    page->timer();
    assert(monitoring_titles == 3);
    monitor_view.session = 0;
    Intercom.status = INT_IDLE;
    int drawn = paints;
    page->timer();
    assert(paints == drawn + 1 && page == &layout_dial && !*painted);

    tap_x();
    assert(page == &layout_standby);
    int clocks = clock_paints;
    monitor_view.session = 4;
    monitor_view.active_devices = 12;
    Intercom.status = INT_TALK;
    page->timer();
    ++rtc.minute;
    page->timer();
    assert(monitoring_titles == 4 && clock_paints == clocks && !strcmp(active_value, "12"));
    tap_x();
    page->timer();
    assert(page == &layout_standby && clock_paints == clocks + 1 && monitoring_titles == 4 && !*active_value);
    monitor_view.session = 5;
    page->timer();
    assert(monitoring_titles == 5);
    monitor_view.session = 0;
    page->timer();
    assert(page == &layout_standby && clock_paints == clocks + 2);
    monitor_view.session = 6;
    page->timer();
    type_digits("1");
    assert(page == &layout_dial && !strcmp(painted, "1") && calls == before);
    tap_x();
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    monitor_view.session = 7;
    page->timer(); /* Do not steal a hold that started before B4. */
    assert(monitoring_titles == 6);
    clock_ms += PASSWORD_HOLD_MS;
    key(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN);
    assert(page == &layout_password && PasswordClass.trigger_mode == INPUT_SETTING);
    page->timer();
    assert(monitoring_titles == 6 && calls == before);
    tap_x();
    assert(page == &layout_dial);
    page->timer();
    assert(monitoring_titles == 7);
    key(KEY_INDEX_GUARD, KEY_STATE_DOWN);
    assert(calls == before + 1 && CallingClass.call_object == CALL_GUARD);
    for (int standby = 0; standby <= 1; ++standby) {
        os_layout_goto(standby ? &layout_standby : &layout_dial);
        ++monitor_view.session;
        page->timer();
        assert(monitoring_titles == 8 + standby);
        enter_unlock(); /* The same press dismisses the overlay and can still become a long X. */
        tap_x();
        assert(page == &layout_dial && Intercom.status == INT_TALK);
        page->timer();
        assert(monitoring_titles == 8 + standby && calls == before + 1);
    }
    monitor_view = (MONITOR_VIEW){0};
    Intercom.status = INT_IDLE;
    puts("PASS: incoming-only monitoring on standby/dial, X, clock restore, first digit, guard and hold");
}

static void test_call(const char *input, CALL_OBJECT target, const char *room)
{
    layout_dial.init();
    dial_home_id_init();
    calls = 0;
    CallingClass.call_object = 0;
    type_digits(input);
    key(KEY_INDEX_RING, KEY_STATE_DOWN);
    assert(calls == (target != 0) && CallingClass.call_object == target);
    expect_room(room);
}

#if KEY_DIAG
static void flip(int result)
{
    now_us += 5000;
    uint32_t start = now_us;
    now_us += 2000;
    key_diag_display(start, result, (struct key_fb){.put = 2000});
}

static void test_response_trace(void)
{
    /* The UI can finish before a slow audio reset, even across a clock wrap. */
    now_us = UINT32_MAX - 50000;
    key_diag_poll(12000, 10500);
    assert(scan.work_us == 1500 && scan.sleep_us == 10500);
    key_diag_read(350, false);
    key_diag_dispatch_begin(now_us - 300, now_us - 250, key_diag_take_scan(), "dial", "down");
    struct key_trace *a = key_diag_audio_request(now_us);
    assert(a && a->scan.read_us == 350 && a->scan.gap_us == 12000);
    now_us += 500;
    key_diag_callback(KD_GLOBAL_US, now_us - 500);
    key_diag_dispatched();
    flip(1);
    assert(slot_state[a - responses] == SLOT_BUSY && a->ui == 800 && !a->fb && !a->wait);

    /* A second key completes in the opposite order. */
    key_diag_dispatch_begin(now_us, now_us, (struct key_scan){0}, "settings", "down");
    struct key_trace *b = key_diag_audio_request(now_us);
    assert(b && b != a && b->id == a->id + 1);
    now_us += 10000;
    key_diag_audio_done(b, "submitted", true);
    assert(slot_state[b - responses] == SLOT_BUSY);
    KD_STAGE(KD_ENTER, now_us += 50000);
    key_diag_switch("system_set", 50000);
    key_diag_callback(KD_PAGE_US, now_us - 55000);
    key_diag_dispatched();
    flip(0);
    assert(slot_state[b - responses] == SLOT_READY && b->level == 50);
    assert(b->ui == 67000 && b->switch_us == 50000 && b->page_us == 55000);
    assert(b->stage[KD_ENTER] == 50000 && b->display.put == 2000 && !a->display.put);
    assert(!strcmp(b->to, "system_set") && b->audio_us == 10000 && b->sent);
    key_diag_audio_wake(a, 1000);
    key_diag_audio_config(a, &(struct key_ao){.from_hz = 8000, .to_hz = 16000,
                          .format_us = 705000, .change = true, .ok = true});
    now_us = a->request + 729000;
    key_diag_audio_done(a, "submitted", true);
    assert(slot_state[a - responses] == SLOT_READY && a->level == 200);
    assert(a->audio_us == 729000 && a->wake == 1000 && a->global == 500);
    assert(a->ao.format_us == 705000 && metrics[KD_AO_UP] == 1);
    report(0);
    assert(slot_state[a - responses] == SLOT_FREE && slot_state[b - responses] == SLOT_FREE);
    puts("PASS: correlated audio and display timings, idle display, switch and clock wrap");
}

static void test_delete_trace(void)
{
    for (unsigned group = 0; group < 2; ++group) {
        type_digits(group ? "12345" : "1234");
        flip(0);
        for (unsigned i = 0; i < 4; ++i) {
            if (group == 0 && i == 0) now_us = UINT32_MAX - 15000;
            key(KEY_INDEX_STAR, KEY_STATE_DOWN);
            assert(staged == 1);
            flip(0);
            const struct delete_trace *t = trace_at(published - 1);
            assert(t->run == group + 1 && t->step == i + 1 && t->extra == group);
            assert(t->down_cb == 500);
            assert(t->post == 100 && t->queue == 200 && t->callback == 1200);
            assert(t->wait == 5000 && t->fb == 2000 && t->total == 8500);
            assert(!t->result && !t->superseded);
            now_us += 500000;
            key(KEY_INDEX_STAR, KEY_STATE_UP);
            assert(!staged && DialClass.dialog_box[DIAL_NUMBER_DIALOG_BOX]->cursor.index == 3 - i);
        }
        expect_room("");
    }
    assert(published == 8 && metrics[KD_X_DOWN] == 8 && metrics[KD_X_UP] == 8);
    report(1);
    assert(consumed == published && !metrics[KD_X_DOWN]);
    type_digits("12345");
    tap_x();
    tap_x();
    assert(staged == 2 && consumed == published);
    flip(0);
    assert(trace_at(published - 2)->superseded && !trace_at(published - 1)->superseded);
    assert(trace_at(published - 2)->total > trace_at(published - 1)->total);
    tap_x();
    flip(-1);
    assert(trace_at(published - 1)->result == -1 && metrics[KD_FB_FAIL] == 1);
    unsigned before_up = published;
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    flip(1);
    expect_room("1");
    assert(published == before_up && metrics[KD_NO_FB] == 1);
    tap_x();
    flip(0);
    for (int n = 0; n < TRACE_CAPACITY / 4; ++n) {
        type_digits("4321");
        for (int i = 0; i < 4; ++i) tap_x();
        flip(0);
    }
    assert(published - consumed == TRACE_CAPACITY && metrics[KD_DEL_DROP] == 4);
    expect_room("");
    paints = 0;
    puts("PASS: consecutive X timings with/without extra digit, wrap, shared/failed flip and ring limits");
}
#endif

static void check_password_error(int row)
{
    int messages = status_paints, before = placeholders;
    int arrow = arrow_y, highlight = highlight_y;
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    for (int tick = 0; tick < 30; ++tick) page->timer();
    assert(page == &layout_password && PasswordClass.cur_focus == row);
    assert(PasswordClass.password_status == PASSWORD_STATUS_NONE);
    assert(PasswordClass.dialog_box[row]->cursor.index == 0);
    assert(arrow_y == arrow && highlight_y == highlight);
    assert(status_paints == messages + 1 && placeholders == before + 6);
}

static void test_standby(void)
{
    assert(password_prompts == 2);
    for (int i = 0; i < 2; ++i) {
        lang = i ? language_persian : language_english;
        os_layout_goto(&layout_settings);
        SettingsClass.cur_focus = i ? PASSWORD_SET_FOCUS : UNLOCK_SET_FOCUS;
        int prompts = password_prompts, blanks = placeholders;
        key(KEY_INDEX_POUND, KEY_STATE_DOWN);
        assert(page == &layout_password && password_prompts == prompts + 2);
        assert(arrow_y == 41 && highlight_y == 4 && placeholders == blanks + 12);
        type_digits("1");
        check_password_error(ENUM_PASSWORD_DIALOG_BOX1);
        int masks = stars;
        type_digits(i ? "333333" : "222222");
        assert(stars == masks + 6 && password_prompts == prompts + 2);
        key(KEY_INDEX_POUND, KEY_STATE_DOWN);
        assert(PasswordClass.trigger_mode == (i ? INPUT_NEW_SETTING : INPUT_NEW_UNLOCK));
        assert(PasswordClass.cur_focus == ENUM_PASSWORD_DIALOG_BOX2);
        assert(!PasswordClass.dialog_box[0]->font.string1[0]);
        assert(arrow_y == 116 && highlight_y == 79 && password_prompts == prompts + 4);
        blanks = placeholders;
        type_digits("12");
        tap_x();
        assert(placeholders == blanks + 1 && stars == masks + 8);
        assert(PasswordClass.dialog_box[1]->cursor.index == 1);
        check_password_error(ENUM_PASSWORD_DIALOG_BOX2);
        tap_x();
        assert(page == &layout_settings);
        tap_x();
        assert(page == &layout_dial);
        tap_x();
        assert(page == &layout_standby);
        KEY_INDEX shortcut = i ? KEY_INDEX_POUND : KEY_INDEX_STAR;
        key(shortcut, KEY_STATE_UP);
        key(shortcut, KEY_STATE_DOWN);
        clock_ms += 2999;
        key(shortcut, KEY_STATE_LONG_DOWN);
        assert(page == &layout_standby);
        ++clock_ms;
        key(shortcut, KEY_STATE_LONG_DOWN);
        key(shortcut, KEY_STATE_UP);
        assert(page == &layout_password && PasswordClass.trigger_mode == (i ? INPUT_SETTING : INPUT_UNLOCK));
        tap_x();
        assert(page == &layout_dial);
    }
    lang = language_english;
    Intercom.status = INT_TALK;
    tap_x();
    assert(page == &layout_dial);
    Intercom.status = INT_IDLE;
    puts("PASS: settings back, standby, hold shortcuts, prompt lengths and active call");
}

static void enter_field(const char *value, bool valid)
{
    type_digits(value);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(TimeSetClass.cur_focus.layer == (valid ? TIME_SET_MAIN_LAYER : TIME_SET_ADJUST_LAYER));
}

static void save_error_then_retry(const char *digits)
{
    settings_error = true;
    int before = settings_writes;
    type_digits(digits);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(PasswordClass.password_status == PASSWORD_SAVE_FAILED);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(settings_writes == before + 1);
    for (int i = 0; i < 30; ++i) page->timer();
    assert(page == &layout_password && !strcmp(last_status, font_str(STR_RFID_ERROR)));
    assert(PasswordClass.password_status == PASSWORD_STATUS_NONE);
    settings_error = false;
    type_digits(digits);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    for (int i = 0; i < 30; ++i) page->timer();
    assert(page == &layout_settings && settings_writes == before + 2);
}

static void test_time_set(void)
{
    rtc = (struct ak_date){.year = 2025, .month = 1, .day = 27, .hour = 10, .minute = 12};
    os_layout_goto(&layout_time_set);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    type_digits("20");
    tap_x(); tap_x(); tap_x();
    assert(TimeSetClass.cur_focus.layer == TIME_SET_MAIN_LAYER && TimeSetClass.date.year == 2025);
    tap_x();
    assert(page == &layout_system_set && saves == 0);
    os_layout_goto(&layout_time_set);
    enter_field("2024", true);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    enter_field("13", false);
    enter_field("02", true);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    enter_field("30", false);
    enter_field("29", true);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    enter_field("24", false);
    enter_field("00", true);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    enter_field("60", false);
    tap_x();
    enter_field("1", false);
    enter_field("05", true);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    enter_field("2025", false);
    os_layout_goto(&layout_standby); /* Timeout while editing an invalid year. */
    assert(saves == 1 && rtc.year == 2024 && rtc.month == 1 && rtc.day == 28);
    assert(!strcmp(digital_time, "00:05"));
    lang = language_persian;
    rtc = (struct ak_date){.year = 2025, .month = 2, .day = 18};
    os_layout_goto(&layout_time_set);
    assert(TimeSetClass.date.year == 1403 && TimeSetClass.date.month == 11);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
    enter_field("31", false);
    enter_field("30", true);
    tap_x();
    assert(saves == 2 && rtc.year == 2025 && rtc.month == 2 && rtc.day == 19);
    lang = language_english;
    os_layout_goto(&layout_dial);
    puts("PASS: time editing, cancellation, range checks, Gregorian and Persian leap days");
}

static void time_error(STRING_ID error)
{
    assert(page == &layout_time_set && rtc_paused && !strcmp(last_status, font_str(error)));
    int before = saves;
    tap_x(); // no repeated attempt from the failure message
    for (int i = 0; i < 45; ++i) page->timer();
    assert(saves == before);
}

static void test_calendar(void)
{
    int before = saves;
    int days = 0;
    lang = language_persian;
    for (int y = 1980; y <= 2037; ++y) {
        for (int m = 1; m <= 12; ++m) {
            int n = m == 2 ? 28 + (y % 4 == 0) : (m == 4 || m == 6 || m == 9 || m == 11 ? 30 : 31);
            for (int d = 1; d <= n; ++d) {
                rtc = (struct ak_date){.year=y,.month=m-1,.day=d-1};
                TimeSetClass.data_init();
                const struct ak_date *j = &TimeSetClass.date;
                long g[3];
                jalali_to_gregorian(j->year,j->month+1,j->day+1,g);
                assert(g[0] == y && g[1] == m && g[2] == d);
                ++days;
            }
        }
    }
    assert(days == 21185 && saves == before);
    for (int first = 0; first < 2; ++first) {
        rtc = first ? (struct ak_date){.year=1980} : (struct ak_date){.year=2037,.month=11,.day=30};
        os_layout_goto(&layout_time_set);
        assert(TimeSetClass.date.year == (first ? 1358 : 1416));
        key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
        key(KEY_INDEX_DOWN, KEY_STATE_DOWN);
        char day[16];
        snprintf(day,sizeof day,"%02d", TimeSetClass.date.day + (first ? 0 : 2));
        enter_field(day,false); // outside the supported Gregorian year
        snprintf(day,sizeof day,"%02d", TimeSetClass.date.day + 1);
        enter_field(day,true);
        tap_x();
        assert(page == &layout_system_set && saves == before);
    }
    rtc = (struct ak_date){.year=2020,.month=1,.day=28,.hour=11,.second=13};
    os_layout_goto(&layout_time_set);
    tap_x();
    assert(saves == before && rtc.year == 2020 && rtc.day == 28);
    lang = language_english;
    read_error = true;
    os_layout_goto(&layout_time_set);
    time_error(STR_TIME_ENTER_YEAR);
    tap_x();
    assert(page == &layout_system_set && saves == before);
    read_error = false;
    rtc = (struct ak_date){.year=1970};
    os_layout_goto(&layout_time_set);
    time_error(STR_TIME_ENTER_YEAR);
    key(KEY_INDEX_UP, KEY_STATE_DOWN);
    enter_field("15",true);
    tap_x();
    time_error(STR_TIME_ENTER_YEAR);
    assert(saves == before);
    enter_field("2026",true);
    tap_x();
    assert(rtc.year == 2026 && page == &layout_system_set && saves == before+1);

    os_layout_goto(&layout_time_set);
    enter_field("2021",true);
    read_error = true;
    tap_x();
    time_error(STR_RFID_ERROR);
    read_error = false;
    tap_x();
    assert(page == &layout_system_set && saves == before+1);
    os_layout_goto(&layout_time_set);
    enter_field("2021",true);
    save_result = DATE_SYSTEM_ERROR;
    tap_x();
    time_error(STR_RFID_ERROR);
    tap_x();
    assert(page == &layout_system_set && saves == before+2 && rtc.year == 2026);

    os_layout_goto(&layout_time_set);
    enter_field("2021",true);
    save_result = DATE_RTC_ERROR;
    tap_x();
    time_error(STR_TIME_RTC_ERROR);
    assert(rtc.year == 2021 && saves == before+3 && !rtc_ready);
    save_result = DATE_SAVED;
    enter_field("2021",true);
    tap_x();
    assert(page == &layout_system_set && rtc_ready && saves == before+4);
    os_layout_goto(&layout_time_set);
    enter_field("2026",true);
    save_result = DATE_SYSTEM_ERROR;
    clock_ms += 61000;
    assert(standby_timer_check());
    time_error(STR_RFID_ERROR);
    assert(page == &layout_standby && saves == before+5);
    save_result = DATE_SAVED;
    rtc_ready = true;
    os_layout_goto(&layout_dial);
    puts("PASS: 21185 day round trips, partial Persian boundary years, read failures and one verified save per edit");
}

static void enter_unlock(void)
{
    assert(page == &layout_dial || page == &layout_standby);
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    clock_ms += 3000;
    key(KEY_INDEX_STAR, KEY_STATE_LONG_DOWN);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    assert(page == &layout_password && PasswordClass.trigger_mode == INPUT_UNLOCK);
}

static void test_unlock_retry(void)
{
    os_layout_goto(&layout_dial);
    for (int attempt = 0; attempt < 3; ++attempt) {
        enter_unlock();
        type_digits("111111");
        for (int tick = 0; tick < 30 && page == &layout_password; ++tick) page->timer();
        assert(page == (attempt < 2 ? &layout_dial : &layout_password));
    }
    assert(!strcmp(last_status, "Please wait 30 seconds"));
    int masks = stars;
    clock_ms += 16000;
    assert(!standby_timer_check());
    page->timer();
    assert(!strcmp(last_status, "Please wait 14 seconds"));
    type_digits("6");
    assert(stars == masks && !door_pulses);
    clock_ms += 14000;
    for (int tick = 0; tick < 40; ++tick) page->timer();
    assert(page == &layout_password && PasswordClass.password_status == PASSWORD_STATUS_NONE);
    assert(!PasswordClass.dialog_box[0]->cursor.index && !PasswordClass.dialog_box[0]->font.string1[0]);
    type_digits("111111");
    page->timer();
    assert(!strcmp(last_status, "Please wait 60 seconds"));
    tap_x();
    assert(page == &layout_dial);
    os_layout_goto(&layout_settings);
    SettingsClass.cur_focus = PASSWORD_SET_FOCUS;
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(page == &layout_password && PasswordClass.trigger_mode == INPUT_OLD_SETTING);
    type_digits("333333"); /* management password remains independent */
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(PasswordClass.trigger_mode == INPUT_NEW_SETTING);
    tap_x();
    assert(page == &layout_settings);
    os_layout_goto(&layout_dial);
    enter_unlock();
    assert(!strcmp(last_status, "Please wait 57 seconds"));
    clock_ms += 56999;
    assert(!standby_timer_check());
    page->timer();
    assert(!strcmp(last_status, "Please wait 1 seconds"));
    masks = stars;
    type_digits("6");
    assert(stars == masks && !door_pulses);
    ++clock_ms; /* key before the next display tick */
    type_digits("6");
    assert(stars == masks + 1 && PasswordClass.dialog_box[0]->cursor.index == 1);
    type_digits("54321");
    for (int tick = 0; tick < 30; ++tick) page->timer();
    assert(door_pulses == 1 && door_sounds == 1 && page == &layout_dial);
    for (int attempt = 0; attempt < 3; ++attempt) {
        enter_unlock();
        type_digits("111111");
        for (int tick = 0; tick < 30 && page == &layout_password; ++tick) page->timer();
    }
    assert(page == &layout_password && !strcmp(last_status, "Please wait 30 seconds"));
    clock_ms += 30000;
    assert(!standby_timer_check());
    page->timer();
    clock_ms += 14999;
    assert(!standby_timer_check() && page == &layout_password);
    clock_ms += 2;
    assert(standby_timer_check() && page == &layout_standby && door_pulses == 1);
    puts("PASS: T34 same-page retry, independent lockouts, 30/60s, X re-entry and fresh 15s idle");
}

int main(void)
{
    layout_dial.init();
    layout_password.init();
    DialClass.key_register();
#if KEY_DIAG
    test_response_trace();
    test_delete_trace();
#endif
    test_edit();
    type_digits("1234");
    clock_ms = 500;
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    int after_down = paints;
    clock_ms += 2999;
    key(KEY_INDEX_STAR, KEY_STATE_LONG_DOWN);
    assert(password_pages == 0);
    expect_edit("123", "1 2 3", after_down);
    ++clock_ms;
    key(KEY_INDEX_STAR, KEY_STATE_LONG_DOWN);
    assert(password_pages == 1 && page == &layout_password);
    assert(PasswordClass.trigger_mode == INPUT_UNLOCK && paints == after_down);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    assert(page == &layout_password);
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    assert(page == &layout_dial);  /* The first new X must return immediately. */
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    puts("PASS: X deletes once, opens unlock at 3000 ms, first new X returns");

    assert(page == &layout_dial);
    for (int i = 0; i < 3; ++i) {
        tap_x();
        assert(page == &layout_standby);
        tap_x();
        assert(page == &layout_standby);
        type_digits("9");
        assert(page == &layout_dial);
        tap_x();
        assert(page == &layout_dial);
    }
    clock_ms += 4000;
    key(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN); /* No matching DOWN. */
    assert(page == &layout_dial);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    clock_ms += 1800;
    key(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN);
    key(KEY_INDEX_POUND, KEY_STATE_UP);
    clock_ms += 1300;
    key(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN);
    assert(page == &layout_dial);
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    clock_ms += 2999;
    key(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN);
    assert(page == &layout_dial);
    ++clock_ms;
    key(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN);
    assert(password_pages == 2 && page == &layout_password && PasswordClass.trigger_mode == INPUT_SETTING);
    key(KEY_INDEX_POUND, KEY_STATE_UP);
    type_digits("1");
    tap_x();
    assert(page == &layout_password && PasswordClass.dialog_box[PasswordClass.cur_focus]->cursor.index == 0);
    tap_x();
    assert(page == &layout_dial);
    puts("PASS: repeated X, released/restarted OK, management entry and password backspace");
    test_standby();
    /* Verify initial unconfigured unlock password: hold X is disabled on standby & dial,
     * first settings entry creates + confirms new password, and lockouts are independent. */
    set_string_conf(UNLOCK_PASSWORD, "");
    assert(!unlock_password_is_set());
    os_layout_goto(&layout_standby);
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    clock_ms += 3000;
    key(KEY_INDEX_STAR, KEY_STATE_LONG_DOWN);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    assert(page == &layout_standby);
    os_layout_goto(&layout_dial);
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    clock_ms += 3000;
    key(KEY_INDEX_STAR, KEY_STATE_LONG_DOWN);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    assert(page == &layout_dial);
    os_layout_goto(&layout_settings);
    SettingsClass.cur_focus = UNLOCK_SET_FOCUS;
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(page == &layout_password && PasswordClass.trigger_mode == INPUT_FIRST_UNLOCK);
    assert(!strcmp(last_password_row[0], "Enter New 6-Digit Password:"));
    assert(!strcmp(last_password_row[1], "Re-enter New 6-Digit Password:"));
    /* Even if INPUT_OLD_UNLOCK is requested while unconfigured, enter() coerces to INPUT_FIRST_UNLOCK. */
    tap_x();
    assert(page == &layout_settings);
    PasswordClass.trigger_mode = INPUT_OLD_UNLOCK;
    os_layout_goto(&layout_password);
    assert(PasswordClass.trigger_mode == INPUT_FIRST_UNLOCK);
    assert(!strcmp(last_password_row[0], "Enter New 6-Digit Password:"));
    assert(!strcmp(last_password_row[1], "Re-enter New 6-Digit Password:"));
    /* Verify Persian settings card label sits 6px right of card icon (x=330, LEFT_TOP, size 20). */
    tap_x();
    lang = language_persian;
    os_layout_goto(&layout_settings);
    assert(last_settings_card_text.pos.point.x == 330 && last_settings_card_text.pos.point.y == 96);
    assert(last_settings_card_text.font_size == 20 && last_settings_card_text.align == LEFT_TOP);
    assert(last_settings_floor_text.pos.point.x == 330 && last_settings_floor_text.pos.point.y == 35);
    assert(last_settings_floor_text.font_size == 20 && last_settings_floor_text.align == LEFT_TOP);
    lang = language_english;
    os_layout_goto(&layout_settings);
    SettingsClass.cur_focus = UNLOCK_SET_FOCUS;
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(page == &layout_password && PasswordClass.trigger_mode == INPUT_FIRST_UNLOCK);
    type_digits("654321");
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(PasswordClass.trigger_mode == INPUT_FIRST_UNLOCK_AGAIN && PasswordClass.cur_focus == ENUM_PASSWORD_DIALOG_BOX2);
    type_digits("654320"); /* mismatch resets to row 0 without lockout */
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    assert(PasswordClass.trigger_mode == INPUT_FIRST_UNLOCK && PasswordClass.cur_focus == ENUM_PASSWORD_DIALOG_BOX1);
    for (int tick = 0; tick < 30; ++tick) page->timer();
    type_digits("654321");
    key(KEY_INDEX_POUND, KEY_STATE_DOWN);
    save_error_then_retry("654321");
    assert(page == &layout_settings && unlock_password_is_set() && !strcmp(get_string_conf(UNLOCK_PASSWORD), "6 5 4 3 2 1"));
    test_unlock_retry();
    for (int edit = 0; edit < 2; ++edit) {
        PasswordClass.trigger_mode = edit ? INPUT_NEW_SETTING : INPUT_NEW_UNLOCK;
        os_layout_goto(&layout_password);
        save_error_then_retry(edit ? "333333" : "222222");
    }
    set_string_conf(UNLOCK_PASSWORD, "2 2 2 2 2 2");
    os_layout_goto(&layout_dial);
    test_time_set();
    test_calendar();
    test_dial_limit();
    test_dial_digits();
    test_monitor_overlay();
    test_call("", 0, "0000");
    test_call("0", CALL_GUARD, "0000");
    test_call("3099", CALL_USER, "3099");
    test_call("0000", CALL_GUARD, "0000");
    test_call("42", CALL_USER, "0042");
    test_call("1234", CALL_USER, "1234");
    puts("PASS: empty, all-zero, short and four-digit dialing");
    return 0;
}
