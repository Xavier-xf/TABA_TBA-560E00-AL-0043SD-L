/* Drive the actual dial-page key bindings and observe the dialog's rendered text. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "layout_base.h"
#include "key_diag.h"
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
static int paints, calls;
static char painted[16];

bool key_touch_handle_register(KEY_INDEX k, KEY_STATE s, void (*f)(void))
{
    keys[k][s] = f;
    return true;
}

bool text_display(text *t, const char *str)
{
    if (t != &DialClass.dialog_box[DIAL_NUMBER_DIALOG_BOX]->font.text1) return true;
    assert(strlen(str) < sizeof(painted));
    strcpy(painted, str);  /* Snapshot at draw time, not the mutable widget buffer. */
    ++paints;
    return true;
}

static int password_pages;
static const layout *page = &layout_dial;
void os_layout_goto(const layout *to)
{
    if (to == &layout_calling) { ++calls; return; }
    assert(to == &layout_password || to == &layout_dial);
    if (to == &layout_password) ++password_pages;
    memset(keys, 0, sizeof(keys));
    page->quit();
    page = to;
    page->enter();
}

/* Hardware and other pages referenced by the layout, but not under test. */
STR_SwipingCardClass SwipingCard;
STR_CallingClass CallingClass;
layout layout_calling, layout_settings;
WhereToConnect whichAway;
static long clock_ms;
unsigned long long os_get_ms(void) { return clock_ms; }
void taba_btn_display(void) {}
void swiping_card_sound_play(void) { assert(0); }
void warn_sound_play(void) { assert(0); }
bool password_open_door_pulse(void) { assert(0); return false; }
char *get_string_conf(enum sys_conf index) { assert(0); return NULL; }
int set_string_conf(enum sys_conf index, char *value) { assert(0); return -1; }
void ak_get_ostime(struct ak_timeval *t)
{
    t->sec = clock_ms / 1000;
    t->usec = clock_ms % 1000 * 1000;
}
long ak_diff_ms_time(const struct ak_timeval *a, const struct ak_timeval *b)
{
    return ((long)a->sec - (long)b->sec) * 1000 + ((long)a->usec - (long)b->usec) / 1000;
}
void goto_layout_standby(void) {}
bool standby_timer_open(int ms, void (*f)(void)) { return true; }
enum language language_get(void) { return language_english; }
void *font_str(STRING_ID id) { return NULL; }
bool icon_init(icon *i, const position *p, const resource *r) { *i = (icon){0}; if (r) i->res = *r; return true; }
bool icon_display(const icon *i) { return true; }
bool text_init(text *t, const position *p, int size) { *t = (text){0}; return true; }
bool gui_erase(const position *p, unsigned int c) { return true; }
bool draw_rect(const position *p, unsigned int c) { return true; }

static void key(KEY_INDEX k, KEY_STATE s)
{
#if KEY_DIAG
    now_us += 10000;
    key_diag_dispatch_begin(now_us - 300, now_us - 200, (struct key_scan){0}, "dial",
                            s == KEY_STATE_DOWN ? "down" : s == KEY_STATE_UP ? "up" : "long");
    if (s == KEY_STATE_DOWN) now_us += 500; /* global callback */
#endif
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
    tap_x();
    expect_edit("", "", 10);
    puts("PASS: four-digit limit, X down/up, erase and refill (1235)");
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

    for (int i = 0; i < 5; ++i) tap_x();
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
    test_call("", 0, "0000");
    test_call("0000", CALL_GUARD, "0000");
    test_call("42", CALL_USER, "0042");
    test_call("1234", CALL_USER, "1234");
    puts("PASS: empty, all-zero, short and four-digit dialing");
    return 0;
}
