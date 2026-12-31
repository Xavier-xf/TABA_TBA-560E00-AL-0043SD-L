// Drive the real UART decoder, intercom state, layout timer and X handler with a fake clock.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "audio_play_api.h"
#include "layout_base.h"
#include "gpio_control.h"
#include "leo_audio_play.h"
#include "uart.h"

STR_DialClass DialClass;
STR_HomeIdSetClass HomeIdSetClass;
layout layout_dial;
static unsigned long long now = UINT32_MAX - 1000u;
static unsigned char rx[10];
static int remaining, dials, target, admin, queries, acks, beats, camera_starts, restores;
static int lock_starts, lock_ends;
static int amp_closes, card_pulses;
static bool camera, mic, amp, visible, back_hint;
static enum language lang = language_english;
static char message_text[80], notice_text[80];
static unsigned devices, badge_paints;
static bool badge_label;
static void (*back)(void);

int uart_put(char *bytes, int len)
{
    unsigned char *b = (unsigned char *)bytes;
    assert(len == b[1] + 2 && b[0] == CMD_START && b[len - 1] == CMD_END);
    if (b[2] == CMD_DIAL) {
        assert(len == 9);
        target = b[3] * 1000 + b[4] * 100 + b[5] * 10 + b[6];
        ++dials;
    } else if (b[2] == CMD_READ_MONITOR_STATUS) {
        ++queries;
    } else if (b[2] == CMD_ACK) {
        assert(len == 6 && b[3] == 1);
        ++acks;
    } else {
        assert(b[2] == CMD_HEARTBEAT);
        ++beats;
    }
    return len;
}
int uart_get(char *bytes, int len)
{
    if (!remaining) return -1;
    if (len > remaining) len = remaining;
    if (len > 2) len = 2; // Partial UART reads, including inside an identity.
    memcpy(bytes, rx, len);
    remaining -= len;
    memmove(rx, rx + len, remaining);
    return len;
}
static void frame(unsigned cmd, int data)
{
    int len = data >= 0 ? 4 : 3;
    rx[0] = CMD_START; rx[1] = len; rx[2] = cmd;
    if (data >= 0) rx[3] = data;
    rx[len] = len + cmd + (data < 0 ? 0 : data);
    rx[len + 1] = CMD_END;
    remaining = len + 2;
    intercom_event_detect();
    assert(!remaining);
}
static void extended(unsigned cmd, unsigned addr, unsigned token, unsigned hi, unsigned lo, bool bad)
{
    // Include the extra length byte that the branch UART sends after F0.
    unsigned char wire[] = {CMD_START, 7, cmd, addr, token, hi, lo,
                            (7 + cmd + addr + token + hi + lo) ^ bad, CMD_END, 9};
    memcpy(rx, wire, sizeof wire);
    remaining = sizeof wire;
    intercom_event_detect();
    assert(remaining == 1);
    intercom_event_detect();
    assert(!remaining);
}
static void report(unsigned cmd, unsigned addr, unsigned ch, unsigned seq, unsigned room)
{
    extended(cmd, addr, (seq << 2) | (ch - 1), room / 100, room % 100, false);
}
static void restore(void) { ++restores; }
static bool boot_error;

static void tick(unsigned ms)
{
    now += ms;
    intercom_event_detect();
    if (visible) layout_calling.timer();
}
bool key_touch_handle_register(KEY_INDEX k, KEY_STATE s, void (*f)(void))
{
    assert(k == KEY_INDEX_STAR && s == KEY_STATE_DOWN);
    back = f;
    return true;
}
void os_layout_goto(const layout *p)
{
    assert(p == &layout_dial && visible);
    visible = false;
    layout_calling.quit();
    assert(intercom_call_poll() == CALL_IDLE && Intercom.status != INT_WAIT_ACK);
}
void dial_home_id_init(void) { memset(DialClass.home_id, 0, sizeof DialClass.home_id); }
bool text_display(text *t, const char *s)
{
    if (t->pos.point.y == 227) return true; // boot version
    if (t->pos.point.y == 173) {
        assert(!strcmp(s, font_str(STR_HOME_ID_SET_FAIL)));
        boot_error = true;
        return true;
    }
    assert(strcmp(s, "No Answer") && strcmp(s, "Connected") && strcmp(s, "Ringing..."));
    if (!strcmp(s, font_str(STR_CALLING_BACK))) back_hint = true;
    else if (t->pos.point.y < 36) {
        assert(t->pos.point.x >= 250 && t->pos.point.x + t->pos.vector.width <= 468);
        assert(t->pos.point.y + t->pos.vector.height <= 44);
        if (t->font_color == 0xff7affff) {
            assert(t->font_size == (lang == language_english ? 25 : 28));
            assert(badge_label && strspn(s, "0123456789") == strlen(s));
            assert(sscanf(s, "%u", &devices) == 1 && devices && devices <= 512);
            ++badge_paints;
        } else {
            assert(t->font_size == (lang == language_english ? 21 : 24));
            assert(!strcmp(s, lang == language_english ? "Active devices:" : "مانیتورهای فعال:"));
            badge_label = true;
        }
    }
    else {
        assert(t->align == CENTER_MIDDLE && t->pos.point.y + t->pos.vector.height <= 145);
        assert(2 * t->pos.point.x + t->pos.vector.width == 480);
        if (t->pos.point.y == 94) {
            assert(t->font_color == 0xFFF5C612);
            snprintf(notice_text, sizeof notice_text, "%s", s);
        } else snprintf(message_text, sizeof message_text, "%s", s);
    }
    return true;
}
bool gui_erase(const position *p, unsigned int c)
{
    bool full = p->vector.width == 480 && p->vector.height == 272;
    assert(full || p->point.y == 270 || p->point.y + p->vector.height <= 145);
    if (full || (p->point.y == 8 && p->vector.height == 36 && !c)) {
        badge_label = false;
        devices = 0;
    }
    if (full || p->point.y == 94) notice_text[0] = 0;
    return true;
}
bool text_init(text *t, const position *p, int size) { *t = (text){.pos = *p, .font_size = size}; return true; }
bool icon_init(icon *i, const position *p, const resource *r)
{
    if (r->id == ROM_R_IMG_TB_LG_PNG) return true;
    assert(p->point.y + p->vector.height <= TABA_LOGO_Y && r->id == ROM_R_IMG_CALL_PAGE_STAR_ICON_PNG);
    return true;
}
bool icon_display(const icon *i) { return true; }
enum language language_get(void) { return lang; }
void taba_btn_display(void) {}
int get_int_conf(enum sys_conf key) { assert(key == ADMIN_CALL_NUMBER); return admin; }
unsigned long long os_get_ms(void) { return now; }
void ak_get_ostime(struct ak_timeval *t) { t->sec = now / 1000; t->usec = now % 1000 * 1000; }
long ak_diff_ms_time(const struct ak_timeval *a, const struct ak_timeval *b)
{
    return ((long)a->sec - (long)b->sec) * 1000 + ((long)a->usec - (long)b->usec) / 1000;
}
void ak_sleep_ms(const int ms) {}
bool standby_timer_close(void) { return true; }
bool standby_timer_reset(void) { return true; }
bool camera_led_gpio_control(bool on) { return true; }
bool camera_power_gpio_control(bool on) { camera_starts += on; camera = on; return true; }
bool amplifier_gpio_control(bool on) { amp_closes += !on; amp = on; return true; }
bool mic_mute_gpio_control(bool on) { mic = on; return true; }
bool intercom_open_door(bool on)
{
    if (on) ++lock_starts;
    else ++lock_ends;
    return true;
}

static void enter(int number)
{
    assert(!visible);
    visible = true;
    back = NULL;
    back_hint = false;
    badge_label = false;
    devices = 0;
    notice_text[0] = 0;
    CallingClass.call_object = number ? CALL_USER : CALL_GUARD;
    for (int i = 3; i >= 0; --i) {
        DialClass.home_id[i] = number % 10;
        number /= 10;
    }
    layout_calling.enter();
    assert(back && back_hint);
}
static void end_monitor(void)
{
    frame(CMD_MONITOR_END, -1);
    tick(800);
    assert(!camera && !mic && Intercom.status == INT_IDLE);
}
static void test_normal(void)
{
    enter(9999);
    assert(target == 9999 && !strcmp(message_text, "Calling ..."));
    frame(CMD_ACK, 0);
    assert(intercom_call_poll() == CALL_MATCHED);
    frame(CMD_MONITOR_START, -1);
    assert(camera && mic && amp && intercom_call_mutes_keys());
    for (int i = 0; i < 200; ++i) tick(31); // Past the old 80 ticks and uint32 rollover.
    assert(visible && intercom_call_poll() == CALL_ACTIVE && !devices && !badge_label);
    assert(!strcmp(message_text, "Calling ..."));
    frame(CMD_MONITOR_END, -1);
    assert(queries == 1 && intercom_call_poll() == CALL_END_CHECK);
    tick(799);
    assert(visible && camera);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(900);
    assert(visible && camera && intercom_call_poll() == CALL_ACTIVE);
    end_monitor();
    assert(!visible && !amp);
    tick(2000);
    assert(amp);
}
static void test_failures(void)
{
    enter(8888);
    frame(CMD_ACK, 1);
    tick(2999);
    assert(visible && intercom_call_poll() == CALL_WAIT_ACK);
    now++;
    frame(CMD_ACK, 0); // Even a delayed UI tick must not accept an expired ACK.
    tick(0);
    assert(visible && !strcmp(message_text, "Unavailable") && Intercom.status == INT_IDLE);
    frame(CMD_MONITOR_START, -1);
    tick(1999);
    assert(visible && camera && !strcmp(message_text, "Unavailable"));
    tick(1);
    assert(!visible && camera);
    end_monitor();
    enter(9);
    tick(2900);
    frame(CMD_ACK, 0);
    tick(9999);
    frame(CMD_ACK, 0);
    assert(visible && intercom_call_poll() == CALL_MATCHED);
    tick(1);
    assert(!strcmp(message_text, "Unavailable"));
    back();
    assert(!visible && Intercom.status == INT_IDLE);
}
static void test_cancel(void)
{
    enter(9);
    int sent = dials;
    back();
    assert(!visible && !intercom_call_mutes_keys() && !DialClass.home_id[3]);
    enter(10);
    frame(CMD_ACK, 0);
    tick(299);
    assert(dials == sent && intercom_call_poll() == CALL_QUEUED);
    tick(1);
    assert(dials == sent + 1 && target == 10 && intercom_call_poll() == CALL_WAIT_ACK);
    frame(CMD_MONITOR_START, -1); // B4 before AA 00.
    frame(CMD_ACK, 0);
    assert(intercom_call_poll() == CALL_ACTIVE);
    back();
    assert(!visible && camera && amp && mic && Intercom.status == INT_TALK);
    frame(CMD_MONITOR_END, -1);
    enter(3);
    tick(799);
    assert(dials == sent + 1 && intercom_call_poll() == CALL_QUEUED);
    tick(1);
    assert(target == 3 && dials == sent + 2 && !camera);
    frame(CMD_ACK, 0);
    frame(CMD_MONITOR_START, -1);
    frame(CMD_MONITOR_END, -1);
    back();
    assert(Intercom.status == INT_READ_MONITOR_STATUS && camera);
    tick(800);
    assert(!camera && Intercom.status == INT_IDLE);
}
static void test_redial_tone(void)
{
    enter(9);
    frame(CMD_ACK, 0);
    frame(CMD_MONITOR_START, -1);
    assert(intercom_call_mutes_keys());
    back(); // No B5 or timer tick between X and the next digit.
    assert(!intercom_call_mutes_keys() && camera && mic && amp);
    frame(CMD_MONITOR_START, -1);
    assert(!intercom_call_mutes_keys());
    enter(10);
    assert(target == 10 && !intercom_call_mutes_keys());
    back();
    assert(!intercom_call_mutes_keys() && camera);
    end_monitor();
}
static void test_existing_monitor(void)
{
    frame(CMD_MONITOR_START, -1);
    enter(8888);
    tick(3000);
    assert(camera && !strcmp(message_text, "Unavailable") && Intercom.status == INT_TALK);
    back();
    enter(9);
    frame(CMD_ACK, 0);
    tick(11000);
    assert(visible && camera && intercom_call_poll() == CALL_MATCHED);
    end_monitor();
    assert(!visible);
    enter(9);
    frame(CMD_ACK, 0);
    tick(1000);
    frame(CMD_MONITOR_START, -1);
    tick(118999);
    assert(visible);
    tick(1);
    assert(!visible && camera); // The page timeout is not a forced remote disconnect.
    end_monitor();
}

static void test_monitor_after_call_timeout(void)
{
    // The local 120 s guard starts at B0, the channel guard at the last fresh B4.
    enter(1);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 1, 1);
    tick(80000);
    report(CMD_MONITOR_START, 0, 2, 1, 2);
    tick(5000);
    report(CMD_MONITOR_LEAVE, 0, 1, 1, 1);
    tick(34999);
    assert(visible && devices == 1 && !strcmp(message_text, "Monitoring ..."));
    unsigned session = intercom_monitor_poll(false).session;
    int sent = dials, before = queries, replies = acks, starts = camera_starts;
    tick(1);
    assert(!visible && !monitor_overlay_poll(NULL) && camera && mic && amp);
    assert(!intercom_call_mutes_keys());
    report(CMD_MONITOR_START, 0, 2, 1, 2); // retry, not a new viewer
    assert(!monitor_overlay_poll(NULL) && camera_starts == starts);
    tick(2000);
    report(CMD_MONITOR_START, 0, 3, 1, 3);
    assert(intercom_monitor_poll(false).session == session);
    assert(monitor_overlay_poll(NULL) && !strcmp(message_text, "Monitoring ..."));
    assert(devices == 2 && !*notice_text && !visible && camera && mic && amp);
    assert(dials == sent && queries == before && acks == replies + 2);
    report(CMD_MONITOR_LEAVE, 0, 2, 1, 2);
    assert(monitor_overlay_poll(NULL) && devices == 1 && !strcmp(notice_text, "Unit 2 left"));
    report(CMD_MONITOR_END, 0, 3, 1, 3);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera && queries == before + 1);

    // M1 is still a called unit when M2 joins between the two deadlines.
    enter(1);
    frame(CMD_ACK, 0);
    tick(1000);
    report(CMD_MONITOR_START, 0, 1, 2, 1);
    tick(118999);
    tick(1);
    assert(!visible && !monitor_overlay_poll(NULL) && camera);
    tick(300);
    report(CMD_MONITOR_START, 0, 2, 2, 2);
    assert(monitor_overlay_poll(NULL) && devices == 2 && !strcmp(message_text, "Calling ..."));
    report(CMD_MONITOR_LEAVE, 0, 1, 2, 1);
    assert(monitor_overlay_poll(NULL) && devices == 1 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 2, 2, 2);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);

    // Timeout inside a cross-board B8 query. B9 is not a join. A fresh activation
    // on the same port is, even if a lost BB means the total stays at one.
    enter(1);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 3, 1);
    tick(90000);
    report(CMD_MONITOR_START, 1, 1, 1, 5);
    tick(29900);
    report(CMD_MONITOR_END, 0, 1, 3, 1);
    tick(99);
    assert(visible && devices == 2 && intercom_monitor_poll(false).checking);
    tick(1);
    assert(!visible && !monitor_overlay_poll(NULL));
    frame(CMD_SEND_MONITOR_STATUS, 1);
    assert(!monitor_overlay_poll(NULL) && camera);
    report(CMD_MONITOR_START, 1, 1, 2, 5);
    assert(monitor_overlay_poll(NULL) && devices == 1 && !*notice_text);
    assert(!strcmp(message_text, "Monitoring ..."));
    assert(monitor_overlay_hide(NULL)); // explicit X still hides the entire session
    report(CMD_MONITOR_START, 1, 2, 1, 6);
    assert(!monitor_overlay_poll(NULL) && camera);
    report(CMD_MONITOR_END, 1, 2, 1, 6);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);
    puts("PASS: fresh B4 after local 120 s timeout reopens monitoring; retries do not");
}

static void test_delayed_confirmation(void)
{
    // A short session can already be over by the time AA 00 arrives.
    enter(9);
    frame(CMD_MONITOR_START, -1);
    tick(300);
    end_monitor();
    assert(visible && intercom_call_poll() == CALL_WAIT_ACK);
    frame(CMD_ACK, 0);
    tick(31);
    assert(!visible && !camera && Intercom.status == INT_IDLE);

    // If the end query is still pending, keep the page until it completes.
    enter(9);
    frame(CMD_MONITOR_START, -1);
    frame(CMD_MONITOR_END, -1);
    frame(CMD_ACK, 0);
    tick(799);
    assert(visible && camera && intercom_call_poll() == CALL_END_CHECK);
    tick(1);
    assert(!visible && !camera);

    // An expired monitor reply cannot revive the channel before the next UART tick.
    enter(9);
    frame(CMD_ACK, 0);
    frame(CMD_MONITOR_START, -1);
    frame(CMD_MONITOR_END, -1);
    now += 850;
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(31);
    assert(!visible && !camera && Intercom.status == INT_IDLE);

    // A later session on the same port must not inherit the old, delayed AA 00.
    enter(9);
    report(CMD_MONITOR_START, 2, 1, 1, 9);
    report(CMD_MONITOR_END, 2, 1, 1, 9);
    now += 850;
    report(CMD_MONITOR_START, 2, 1, 2, 9);
    frame(CMD_ACK, 0);
    assert(intercom_call_poll() == CALL_FINISHED);
    tick(1);
    assert(!visible && camera && monitor_overlay_poll(NULL));
    assert(!strcmp(message_text, "Monitoring ...") && !*notice_text);
    report(CMD_MONITOR_END, 2, 1, 2, 9);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);
}
static void test_guard_and_language(void)
{
    int before = dials;
    admin = 0;
    enter(0);
    tick(1);
    assert(dials == before && !strcmp(message_text, "Unavailable"));
    back();
    admin = 1025;
    enter(0);
    assert(target == 1025 && !strcmp(message_text, "Calling Guard ..."));
    frame(CMD_ACK, 0);
    frame(CMD_MONITOR_START, -1);
    tick(5000);
    back();
    assert(camera && !visible && !intercom_call_mutes_keys());
    end_monitor();
    enter(0);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 7, 2, 1, 1025);
    tick(1);
    assert(devices == 1 && !strcmp(message_text, "Calling Guard ..."));
    report(CMD_MONITOR_END, 7, 2, 1, 1025);
    tick(800);
    assert(!visible && !camera);
    lang = language_persian;
    enter(1234);
    assert(!strcmp(message_text, "در حال تماس ..."));
    tick(3000);
    assert(!strcmp(message_text, "در دسترس نیست"));
    tick(2000);
    assert(!visible);
    enter(1234);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 7, 1, 1, 1234);
    report(CMD_MONITOR_START, 7, 2, 2, 999);
    tick(1);
    assert(devices == 2 && !strcmp(message_text, "در حال تماس ..."));
    report(CMD_MONITOR_LEAVE, 7, 1, 1, 1234);
    tick(1);
    assert(devices == 1 && !strcmp(message_text, "در حال مشاهده ..."));
    assert(!strcmp(notice_text, "واحد 1234 خارج شد"));
    report(CMD_MONITOR_END, 7, 2, 2, 999);
    tick(800);
    assert(!visible && !camera);
}
static void test_partial_leave(void)
{
    int before = queries;
    enter(99);
    report(CMD_MONITOR_START, 2, 1, 1, 99); // B4 before AA 00
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 2, 2, 1, 96);
    report(CMD_MONITOR_START, 2, 3, 1, 98);
    tick(10);
    assert(intercom_call_poll() == CALL_ACTIVE && !strcmp(message_text, "Calling ...") && devices == 3);
    unsigned paints = badge_paints;
    int replies = acks;
    report(CMD_MONITOR_LEAVE, 1, 3, 1, 98); // wrong board
    report(CMD_MONITOR_LEAVE, 2, 4, 1, 98); // wrong port
    report(CMD_MONITOR_LEAVE, 2, 3, 0, 98); // wrong activation
    report(CMD_MONITOR_LEAVE, 2, 3, 1, 93); // wrong room
    tick(1);
    assert(!*notice_text && devices == 3 && paints == badge_paints);
    report(CMD_MONITOR_LEAVE, 2, 3, 1, 98);
    assert(!*notice_text && devices == 3); // The UART thread never paints the screen.
    tick(0);
    assert(!strcmp(notice_text, "Unit 98 left") && !strcmp(message_text, "Calling ...") && devices == 2);
    tick(1000);
    report(CMD_MONITOR_LEAVE, 2, 3, 1, 98);
    tick(999);
    assert(!strcmp(notice_text, "Unit 98 left") && devices == 2 && badge_paints == paints + 1);
    tick(1);
    assert(!*notice_text && camera && amp && mic && intercom_call_mutes_keys());
    assert(acks == replies && queries == before);
    report(CMD_MONITOR_START, 2, 3, 2, 98);
    report(CMD_MONITOR_END, 2, 3, 1, 98); // old B5 after a rejoin
    report(CMD_MONITOR_LEAVE, 2, 3, 1, 98);
    tick(0);
    assert(!*notice_text && queries == before && Intercom.status == INT_TALK && devices == 3);

    report(CMD_MONITOR_LEAVE, 2, 3, 2, 98);
    report(CMD_MONITOR_LEAVE, 2, 1, 1, 99);
    tick(0);
    assert(!strcmp(message_text, "Monitoring ...") && !strcmp(notice_text, "Unit 98 left") && devices == 1);
    tick(2000);
    assert(!strcmp(notice_text, "Unit 99 left") && queries == before);
    report(CMD_MONITOR_END, 2, 2, 1, 96);
    tick(799);
    assert(visible && camera && queries == before + 1 && strcmp(notice_text, "Unit 96 left"));
    tick(1); // never hold the last departure for an extra two seconds
    assert(!visible && !camera && !mic && !intercom_monitor_poll(true).session);
    report(CMD_MONITOR_END, 2, 2, 1, 96);
    assert(Intercom.status == INT_IDLE && queries == before + 1);
    puts("PASS: B4/BB per-port identity, stale/repeated exits, 2s FIFO and last B5");
}

static void test_called_permutations(void)
{
    static const unsigned permutations[][3] = {
        {1,2,3}, {1,3,2}, {2,1,3}, {2,3,1}, {3,1,2}, {3,2,1}
    };
    unsigned cases = 0;
    for (int mode = 0; mode < 3; ++mode)
        for (int in = 0; in < 6; ++in)
            for (int out = 0; out < 6; ++out) {
                unsigned seq = ++cases % 63;
                int before = queries, replies = acks, sent = dials;
                for (int i = 0; i < 3; ++i) {
                    unsigned r = permutations[in][i];
                    enter(r);
                    assert(target == (int)r);
                    if (mode != 1) frame(CMD_ACK, 0);
                    report(CMD_MONITOR_START, 0, r, seq, r);
                    if (mode == 1) frame(CMD_ACK, 0);
                    tick(500);
                    assert(visible && camera && mic && amp && intercom_call_poll() == CALL_ACTIVE);
                    assert(!strcmp(message_text, "Calling ...") && devices == i + 1u);
                    if (i < 2) back(); // local X, not a remote hangup
                }
                const unsigned *exit = permutations[out];
                for (int i = 0; i < 2; ++i) {
                    char expected[32];
                    report(CMD_MONITOR_LEAVE, 0, exit[i], seq, exit[i]);
                    tick(10);
                    assert(visible && camera && mic && amp && intercom_call_poll() == CALL_ACTIVE);
                    assert(!strcmp(message_text, "Calling ...") && devices == 2u - i);
                    snprintf(expected, sizeof expected, "Unit %u left", exit[mode == 2 ? 0 : i]);
                    assert(!strcmp(notice_text, expected));
                    tick(mode == 2 ? 110 : 2160);
                }
                if (mode == 2) {
                    tick(1800);
                    char expected[32];
                    snprintf(expected, sizeof expected, "Unit %u left", exit[1]);
                    assert(!strcmp(notice_text, expected) && devices == 1);
                }
                assert(queries == before && acks == replies + 3 && dials == sent + 3);
                report(CMD_MONITOR_END, 0, exit[2], seq, exit[2]);
                tick(799);
                assert(visible && devices == 1 && !strcmp(message_text, "Calling ..."));
                tick(1);
                assert(!visible && !camera && !mic && queries == before + 1 && acks == replies + 4);
            }
    assert(cases == 108);
    puts("PASS: 108 three-call permutations (ACK first, B4 first, quick exits), 3/2/1 stay Calling");
}

static void test_remote_only(void)
{
    int sent = dials;
    report(CMD_MONITOR_START, 0, 1, 1, 1);
    report(CMD_MONITOR_START, 0, 2, 1, 2);
    assert(monitor_overlay_poll(restore) && !strcmp(message_text, "Monitoring ...") && !*notice_text);
    assert(devices == 2);
    unsigned session = intercom_monitor_poll(false).session;
    report(CMD_MONITOR_LEAVE, 0, 2, 1, 2);
    assert(monitor_overlay_poll(restore) && !strcmp(notice_text, "Unit 2 left") && devices == 1);
    report(CMD_MONITOR_START, 0, 2, 2, 2);
    assert(monitor_overlay_poll(restore) && !*notice_text && devices == 2);
    report(CMD_MONITOR_LEAVE, 0, 2, 1, 2);
    assert(monitor_overlay_poll(restore) && !*notice_text && devices == 2);
    assert(monitor_overlay_hide(restore) && restores == 1);
    assert(!monitor_overlay_poll(restore) && camera && mic && amp);
    assert(!intercom_call_mutes_keys() && intercom_call_poll() == CALL_IDLE);
    report(CMD_MONITOR_LEAVE, 0, 2, 2, 2);
    report(CMD_MONITOR_END, 0, 1, 1, 1);
    tick(800);
    assert(!camera && !intercom_monitor_poll(true).session);

    frame(CMD_MONITOR_START, -1); // old board, new monitoring session
    assert(intercom_monitor_poll(false).session != session);
    assert(monitor_overlay_poll(restore) && !*notice_text && !devices);
    report(CMD_MONITOR_LEAVE, 0, 2, 2, 2); // cannot inherit any old identity
    assert(monitor_overlay_poll(restore) && !*notice_text);
    frame(CMD_MONITOR_END, -1);
    tick(799);
    assert(monitor_overlay_poll(restore) && !*notice_text);
    tick(1);
    assert(!monitor_overlay_poll(restore) && restores == 2 && dials == sent);
    puts("PASS: pure monitoring without a local dial, rejoin, local X and legacy boards");
}

static void test_other_board(void)
{
    int before = queries;
    enter(99);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 2, 1, 4, 99);
    report(CMD_MONITOR_START, 127, 4, 62, 5202);
    tick(0);
    assert(devices == 2);
    report(CMD_MONITOR_END, 2, 1, 4, 99);
    frame(CMD_SEND_MONITOR_STATUS, 0);
    tick(799);
    assert(queries == before + 1 && visible && !*notice_text && !strcmp(message_text, "Calling ...") && devices == 2);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(0);
    assert(!strcmp(notice_text, "Unit 99 left") && !strcmp(message_text, "Monitoring ...") && devices == 1);
    report(CMD_MONITOR_END, 2, 1, 4, 99);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(2000);
    assert(queries == before + 1 && !*notice_text && camera && amp && mic);
    report(CMD_MONITOR_END, 127, 4, 62, 5202);
    tick(10);
    assert(!*notice_text && intercom_monitor_poll(false).checking);
    report(CMD_MONITOR_START, 3, 2, 0, 77); // a new B4 also confirms continued use
    tick(0);
    assert(!strcmp(notice_text, "Unit 5202 left") && Intercom.status == INT_TALK);
    back();
    assert(!monitor_overlay_poll(restore) && camera && mic && amp);
    report(CMD_MONITOR_END, 3, 2, 0, 77);
    tick(800);
    assert(!camera && !intercom_monitor_poll(true).session);
    puts("PASS: cross-board B5 waits for B9 or fresh B4, retry ACK only and X suppresses re-open");
}

static void test_identity_isolation(void)
{
    enter(99);
    report(CMD_MONITOR_START, 1, 2, 1, 96);
    frame(CMD_ACK, 0);
    assert(!intercom_call_mutes_keys() && intercom_call_poll() == CALL_MATCHED);
    tick(10000);
    assert(!strcmp(message_text, "Unavailable") && camera);
    back();
    // A known room can already be monitoring when the call is placed.
    report(CMD_MONITOR_START, 2, 1, 6, 99);
    report(CMD_MONITOR_START, 3, 1, 1, 99);
    enter(99);
    frame(CMD_ACK, 0);
    assert(intercom_call_poll() == CALL_ACTIVE);
    tick(0);
    assert(devices == 3); // two separate ports with room 99, plus room 96
    report(CMD_MONITOR_END, 2, 1, 6, 99);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(0);
    assert(!*notice_text && !strcmp(message_text, "Calling ...") && devices == 2); // other 99 still active
    report(CMD_MONITOR_END, 3, 1, 1, 99);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(0);
    assert(!strcmp(notice_text, "Unit 99 left") && !strcmp(message_text, "Monitoring ...") && devices == 1);
    report(CMD_MONITOR_END, 1, 2, 1, 96);
    tick(800);
    assert(!visible && !camera);
    puts("PASS: unrelated B4 cannot confirm a call; same number counts two devices but only one room exit");
}

static void test_call_sources(void)
{
    int before = queries;
    enter(1);
    frame(CMD_ACK, 0);
    tick(50);
    assert(!devices); // ACK does not prove that a device is working.
    back();
    enter(2);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 2, 21, 2);
    report(CMD_MONITOR_START, 0, 1, 21, 1); // after X and after the next dial
    report(CMD_MONITOR_START, 0, 3, 21, 3);
    report(CMD_MONITOR_START, 0, 4, 21, 4);
    tick(1);
    assert(devices == 4 && !strcmp(message_text, "Calling ..."));
    report(CMD_MONITOR_LEAVE, 0, 2, 21, 2);
    tick(1);
    assert(devices == 3 && !strcmp(message_text, "Calling ..."));
    report(CMD_MONITOR_START, 0, 2, 22, 2); // now monitoring, not called again
    report(CMD_MONITOR_LEAVE, 0, 1, 21, 1);
    tick(1);
    assert(devices == 3 && !strcmp(message_text, "Monitoring ..."));
    assert(!strcmp(notice_text, "Unit 1 left"));
    report(CMD_MONITOR_START, 0, 2, 22, 2);
    report(CMD_MONITOR_LEAVE, 0, 2, 21, 2);
    report(CMD_MONITOR_END, 0, 2, 21, 2);
    tick(1);
    assert(devices == 3 && queries == before && !strcmp(message_text, "Monitoring ..."));
    back();
    enter(3); // already monitoring; not an additional device
    tick(1);
    assert(devices == 3);
    frame(CMD_ACK, 0);
    tick(1);
    assert(devices == 3 && !strcmp(message_text, "Calling ..."));
    report(CMD_MONITOR_START, 0, 3, 22, 3); // replaces an activation whose BB was lost
    tick(1);
    assert(devices == 3 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 4, 21, 4); // coalesced idle, not just M4
    tick(800);
    assert(!visible && !camera && queries == before + 1);

    // The previous activation ended while AA 00 was in flight.
    enter(1);
    report(CMD_MONITOR_START, 0, 1, 23, 1);
    report(CMD_MONITOR_START, 0, 2, 23, 2);
    report(CMD_MONITOR_LEAVE, 0, 1, 23, 1);
    report(CMD_MONITOR_START, 0, 1, 24, 1);
    frame(CMD_ACK, 0);
    tick(1);
    assert(devices == 2 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 1, 24, 1);
    tick(800);
    assert(!visible && !camera);
    puts("PASS: per-activation source across X, late B4/ACK, 4 working ports and voluntary re-entry");
}

static void test_board_counts(void)
{
    enter(1);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 30, 1);
    report(CMD_MONITOR_START, 0, 2, 30, 2);
    back();
    enter(5);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 1, 1, 30, 5);
    report(CMD_MONITOR_START, 1, 2, 30, 6);
    tick(1);
    assert(devices == 4);
    report(CMD_MONITOR_END, 1, 1, 30, 5);
    tick(300);
    assert(devices == 4 && !*notice_text);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(1);
    assert(!strcmp(message_text, "Calling ...") && devices == 2);
    assert(!strcmp(notice_text, "Unit 5 left") && camera && mic);
    report(CMD_MONITOR_END, 1, 1, 30, 5);
    report(CMD_MONITOR_LEAVE, 0, 1, 30, 1);
    tick(1);
    assert(devices == 1 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 2, 30, 2);
    tick(800);
    assert(!visible && !camera);

    // Same dial can reach two boards. They are different physical devices.
    enter(99);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 1, 1, 31, 99);
    report(CMD_MONITOR_START, 2, 2, 31, 99);
    tick(1);
    assert(devices == 2);
    report(CMD_MONITOR_END, 1, 1, 31, 99);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(1);
    assert(devices == 1 && !strcmp(message_text, "Calling ...") && !*notice_text);
    report(CMD_MONITOR_END, 2, 2, 31, 99);
    tick(800);
    assert(!visible && !camera);
    puts("PASS: per-board idle clears all its ports, concurrent same-number B4 replies, no premature title switch");
}

static void test_early_x(void)
{
    // X after B0 but before AA, after AA, or after B4. Only this dial is hidden.
    for (unsigned step = 0; step < 6; ++step) {
        enter(1);
        tick(50);
        if (step == 0 || step >= 4) back();
        if (step < 4) frame(CMD_ACK, 0);
        if (step == 1 || step == 3) back();
        unsigned room = step == 3 ? 2 : 1;
        tick(100);
        report(CMD_MONITOR_START, 0, room, step, room);
        if (step == 2) back();
        assert(!visible && camera && mic && Intercom.status == INT_TALK);
        assert(monitor_overlay_poll(NULL) == (step == 3));
        if (step == 4) frame(CMD_ACK, 0); // B4 before the late ACK
        tick(320);
        assert(monitor_overlay_poll(NULL) == (step == 3 || step == 5));
        if (step == 3 || step == 5) assert(!strcmp(message_text, "Monitoring ..."));
        report(CMD_MONITOR_START, 0, 3, step, 3);
        assert(monitor_overlay_poll(NULL) == (step == 3 || step == 5));
        report(CMD_MONITOR_END, 0, 3, step, 3);
        tick(850);
        assert(!monitor_overlay_poll(NULL) && !camera);
        report(CMD_MONITOR_START, 0, 1, step + 1, 1);
        assert(monitor_overlay_poll(NULL) && !strcmp(message_text, "Monitoring ..."));
        report(CMD_MONITOR_END, 0, 1, step + 1, 1);
        tick(850);
        assert(!monitor_overlay_poll(NULL) && !camera);
    }
    puts("PASS: early X survives AA/B4 reordering without hiding other or subsequent monitoring");
}

static void test_dial_handover(void)
{
    // The old monitor's B8 times out before a newly matched unit sends B4.
    report(CMD_MONITOR_START, 1, 1, 32, 5);
    enter(1);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_END, 1, 1, 32, 5);
    tick(800);
    assert(visible && !camera && !devices && intercom_call_poll() == CALL_MATCHED);
    report(CMD_MONITOR_START, 0, 1, 32, 1);
    tick(1);
    assert(devices == 1 && !strcmp(message_text, "Calling ...") && !*notice_text);
    report(CMD_MONITOR_END, 0, 1, 32, 1);
    tick(800);
    assert(!visible && !camera);

    // X even before AA 00: the response in the drain window concerns room 1, not 2.
    now = (now | (unsigned long long)UINT32_MAX) - 120; // rollover inside the drain
    enter(1);
    int sent = dials;
    back();
    enter(2);
    tick(50);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 33, 1);
    tick(249);
    assert(dials == sent && intercom_call_poll() == CALL_QUEUED && devices == 1);
    tick(1);
    assert(dials == sent + 1 && target == 2 && intercom_call_poll() == CALL_WAIT_ACK);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 2, 33, 2);
    tick(1);
    assert(devices == 2);
    report(CMD_MONITOR_LEAVE, 0, 2, 33, 2);
    tick(1);
    assert(devices == 1 && !strcmp(message_text, "Calling ...") && !strcmp(notice_text, "Unit 2 left"));
    report(CMD_MONITOR_END, 0, 1, 33, 1);
    tick(800);
    assert(!visible && !camera);

    // A reply after the drain window cannot label an unrelated monitoring session.
    enter(1);
    back();
    tick(301);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 34, 1);
    assert(monitor_overlay_poll(NULL) && devices == 1 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 1, 34, 1);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);

    enter(1);
    tick(2990);
    back();
    tick(20); // drain cannot extend the original 3 s deadline
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 35, 1);
    assert(monitor_overlay_poll(NULL) && devices == 1 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 1, 35, 1);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);

    enter(1);
    frame(CMD_ACK, 0);
    back();
    tick(10000); // no B4 in the start window; later activity is not a called device
    report(CMD_MONITOR_START, 0, 1, 36, 1);
    assert(monitor_overlay_poll(NULL) && devices == 1 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 1, 36, 1);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);
    puts("PASS: matched B4 across session close and old ACK during X drain stays isolated from redial");
}

static void test_unknown_totals(void)
{
    report(CMD_MONITOR_START, 0, 1, 41, 1);
    assert(monitor_overlay_poll(NULL) && devices == 1);
    frame(CMD_MONITOR_START, -1); // unidentifiable device: don't display partial totals
    assert(monitor_overlay_poll(NULL) && !devices && !badge_label);
    report(CMD_MONITOR_START, 0, 2, 41, 2);
    assert(monitor_overlay_poll(NULL) && !devices && !strcmp(message_text, "Monitoring ..."));
    frame(CMD_MONITOR_END, -1);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    assert(monitor_overlay_poll(NULL) && !devices);
    report(CMD_MONITOR_END, 0, 1, 41, 1);
    tick(800);
    assert(!monitor_overlay_poll(NULL));
    report(CMD_MONITOR_START, 0, 1, 42, 1);
    assert(monitor_overlay_poll(NULL) && devices == 1);
    assert(monitor_overlay_hide(NULL));
    enter(23);
    tick(20);
    assert(devices == 1); // no increment for sending B0
    tick(2980);
    assert(!strcmp(message_text, "Unavailable") && !devices && !badge_label);
    back();
    report(CMD_MONITOR_END, 0, 1, 42, 1);
    tick(800);
    assert(!camera);

    // Count and title have different evidence. A known called unit has left;
    // the old board only joined later, for monitoring.
    enter(1);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 43, 1);
    tick(1);
    assert(devices == 1);
    frame(CMD_MONITOR_START, -1);
    tick(1);
    assert(!devices && !strcmp(message_text, "Calling ..."));
    report(CMD_MONITOR_END, 0, 1, 43, 1);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(1);
    assert(!devices && !strcmp(message_text, "Monitoring ...") && !strcmp(notice_text, "Unit 1 left"));
    end_monitor();
    assert(!visible);

    enter(5); // This time it is the called board itself that has no identity.
    frame(CMD_ACK, 0);
    frame(CMD_MONITOR_START, -1);
    report(CMD_MONITOR_START, 0, 1, 44, 1);
    tick(1);
    assert(!devices && !strcmp(message_text, "Calling ..."));
    report(CMD_MONITOR_END, 0, 1, 44, 1);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(1);
    assert(!devices && !strcmp(message_text, "Calling ...") && !strcmp(notice_text, "Unit 1 left"));
    end_monitor();
    assert(!visible);

    // B9 proves that a source we did not see is still active; a subsequent
    // fresh B4 does not make the partial count a reliable total.
    report(CMD_MONITOR_START, 0, 1, 45, 1);
    assert(monitor_overlay_poll(NULL) && devices == 1);
    report(CMD_MONITOR_END, 0, 1, 45, 1);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    report(CMD_MONITOR_START, 1, 1, 45, 5);
    assert(monitor_overlay_poll(NULL) && !devices && !badge_label);
    report(CMD_MONITOR_END, 1, 1, 45, 5);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);

    // A valid BB means another port on that specific board is still working.
    // If we missed its B4, the other board's one known port is not the total.
    report(CMD_MONITOR_START, 0, 1, 46, 1);
    report(CMD_MONITOR_START, 1, 1, 46, 5);
    assert(monitor_overlay_poll(NULL) && devices == 2);
    int before = queries;
    report(CMD_MONITOR_LEAVE, 0, 1, 46, 1);
    assert(monitor_overlay_poll(NULL) && !devices && !badge_label);
    assert(!strcmp(notice_text, "Unit 1 left") && queries == before);
    report(CMD_MONITOR_END, 0, 2, 46, 2);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    assert(monitor_overlay_poll(NULL) && !devices && camera);
    report(CMD_MONITOR_END, 1, 1, 46, 5);
    tick(800);
    assert(!monitor_overlay_poll(NULL) && !camera);
    puts("PASS: no partial, zero or stale badge for mixed boards and unavailable calls, next session recovers");
}

static void test_missed_start(void)
{
    int before = queries;
    report(CMD_MONITOR_START, 2, 1, 7, 99);
    report(CMD_MONITOR_START, 3, 4, 1, 96);
    report(CMD_MONITOR_END, 2, 1, 7, 99);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    assert(intercom_monitor_poll(true).left_room == 99);

    // A B5 without its B4 is queried once, never renamed into a previous exit.
    report(CMD_MONITOR_END, 2, 1, 8, 1234);
    tick(400);
    report(CMD_MONITOR_END, 2, 1, 8, 1234);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    assert(queries == before + 2 && intercom_monitor_poll(true).left_room == 99);
    tick(1600);
    assert(!intercom_monitor_poll(true).left_room && camera);
    report(CMD_MONITOR_END, 3, 4, 1, 96);
    tick(800);
    assert(!camera);

    // An unpaired B5 from another port cannot erase a newer, known call.
    enter(1);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 9, 1);
    report(CMD_MONITOR_END, 0, 4, 7, 4);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(1);
    assert(devices == 1 && !*notice_text && !strcmp(message_text, "Calling ..."));
    report(CMD_MONITOR_END, 0, 1, 9, 1);
    tick(800);
    assert(!camera && !visible);

    // A B5 without any session must not leave a phantom session or block a new B4.
    report(CMD_MONITOR_END, 0, 2, 8, 2);
    assert(!intercom_monitor_poll(false).session);
    report(CMD_MONITOR_START, 0, 2, 8, 2);
    assert(camera && monitor_overlay_poll(NULL) && devices == 1 && !*notice_text);
    report(CMD_MONITOR_END, 0, 2, 8, 2);
    tick(800);
    assert(!camera && !monitor_overlay_poll(NULL));
    puts("PASS: unpaired B5 cannot retire another port or create a phantom session");
}

static void test_unlock_frames(void)
{
    int before = acks;
    frame(CMD_UNLOCK_START, 0);
    extended(CMD_UNLOCK_START, 2, 4, 0, 9, false);
    assert(!lock_starts && acks == before);
    frame(CMD_UNLOCK_START, -1);
    assert(lock_starts == 1 && acks == before + 1);
    frame(CMD_UNLOCK_END, 1);
    extended(CMD_UNLOCK_END, 2, 4, 0, 9, false);
    assert(!lock_ends && acks == before + 1);
    frame(CMD_UNLOCK_END, -1);
    assert(lock_ends == 1 && acks == before + 2);
    puts("PASS: only empty B2/B3 frames dispatch door commands and receive ACK");
}

// A registered card through the normal door reader. Let real intercom frames
// arrive between the production prompt's start and finish callbacks.
static void (*card_finish)(void);
int uart_receive(int fd, char *buf, int len, int timeout)
{
    assert(fd == -1 && len == CARD_RAW_SIZE);
    memset(buf, '!', len);
    return len;
}
bool card_registered(const char *id) { return !strcmp(id, "ID:212121212121212121212121"); }
bool card_open_door_pulse(void) { ++card_pulses; return true; }
bool audio_play_init(audio_info *info, int num) { return true; }
void amplifier_prepare_click(void) { assert(0 && "unexpected click"); }
void audio_play_with_policy(int index, int vol, void (*start)(void), void (*finish)(void),
                            enum audio_play_policy policy)
{
    assert(index == RING_SLOT_CARD_TONE && start && finish);
    start();
    card_finish = finish;
}
void audio_play(int index, int vol, void (*start)(void), void (*finish)(void))
{
    audio_play_with_policy(index, vol, start, finish, AUDIO_PLAY_NORMAL);
}
static void swipe_card(void)
{
    int before = card_pulses;
    card_finish = NULL;
    swiping_card_event_detect(-1);
    assert(card_pulses == before + 1 && card_finish && amp);
}

static void test_card_prompt_amp(void)
{
    enter(123);
    frame(CMD_ACK, 0);
    report(CMD_MONITOR_START, 0, 1, 1, 123);
    int before = amp_closes;
    swipe_card();
    card_finish();
    tick(10000);
    assert(visible && intercom_call_poll() == CALL_ACTIVE && amp && camera && mic);
    assert(amp_closes == before);

    back(); // X hides the UI, not the shared channel.
    report(CMD_MONITOR_START, 1, 1, 1, 5);
    swipe_card();
    report(CMD_MONITOR_END, 0, 1, 1, 123);
    assert(Intercom.status == INT_READ_MONITOR_STATUS);
    card_finish();
    assert(amp && amp_closes == before);
    frame(CMD_SEND_MONITOR_STATUS, 1);
    tick(1000);
    swipe_card(); // Only the other board's monitor remains.
    card_finish();
    assert(!visible && Intercom.status == INT_TALK && amp && mic && camera && amp_closes == before);

    report(CMD_MONITOR_END, 1, 1, 1, 5);
    tick(800);
    assert(!amp && amp_closes == before + 1);
    tick(1999);
    assert(!amp);
    tick(1);
    assert(amp);
    swipe_card();
    card_finish();
    assert(!amp && Intercom.status == INT_IDLE);

    tick(1000);
    swipe_card();
    frame(CMD_MONITOR_START, -1); // Monitoring began while the prompt was playing.
    card_finish();
    assert(amp && amp_closes == before + 2);
    end_monitor();
    tick(2000);
    puts("PASS: card prompt releases idle amp but never cuts calls, monitoring or busy checks");
}

static void test_monitor_frames(void)
{
    int before = queries, replies = acks;
    frame(CMD_MONITOR_START, 2); // neither legacy nor full extended
    frame(CMD_MONITOR_END, 2);
    frame(CMD_MONITOR_LEAVE, -1);
    extended(CMD_MONITOR_START, 128, 0, 0, 1, false);
    extended(CMD_MONITOR_START, 127, 252, 0, 1, false);
    extended(CMD_MONITOR_START, 127, 0, 100, 1, false);
    extended(CMD_MONITOR_START, 127, 0, 0, 100, false);
    extended(CMD_MONITOR_START, 127, 0, 0, 0, false);
    extended(CMD_MONITOR_START, 127, 0, 1, 1, true);
    for (unsigned a = 0; a < 128; ++a)
        report(CMD_MONITOR_LEAVE, a, 4, 62, 9999);
    assert(replies == acks && before == queries && !camera && Intercom.status == INT_IDLE);
    assert(!intercom_monitor_poll(true).session);

    report(CMD_MONITOR_START, 127, 4, 62, 9999);
    report(CMD_MONITOR_START, 127, 1, 40, 1234); // token 0xA0 is data
    report(CMD_MONITOR_START, 127, 2, 60, 99);
    int starts = camera_starts;
    tick(110000);
    report(CMD_MONITOR_START, 127, 2, 60, 99); // retry must not extend 120 s
    assert(acks == replies + 4 && camera_starts == starts);
    report(CMD_MONITOR_LEAVE, 127, 1, 40, 1234);
    tick(8001); // unobserved while e.g. in settings
    assert(!intercom_monitor_poll(true).left_room);
    report(CMD_MONITOR_LEAVE, 127, 2, 60, 99);
    tick(1998);
    assert(camera && intercom_monitor_poll(true).left_room == 99);
    tick(1);
    assert(!camera && !intercom_monitor_poll(true).session && before == queries);
    puts("PASS: framed UART validation, 128 source addresses, expiry, no BB response or timeout extension");
}

static void test_address_capacity(void)
{
    // Sequential protocol simulation, not an electrical/bus collision test.
    int before = queries, replies = acks;
    for (unsigned a = 0; a < 128; ++a)
        for (unsigned ch = 1; ch <= 4; ++ch)
            report(CMD_MONITOR_START, a, ch, 10, 4 * a + ch);
    assert(monitor_overlay_poll(NULL) && devices == 512);
    unsigned paints = badge_paints;
    assert(monitor_overlay_poll(NULL) && badge_paints == paints);
    for (unsigned a = 0; a < 128; ++a)
        for (unsigned ch = 2; ch <= 4; ++ch)
            report(CMD_MONITOR_LEAVE, a, ch, 10, 4 * a + ch);
    assert(acks == replies + 512 && queries == before && camera && mic && amp);
    assert(monitor_overlay_poll(NULL) && devices == 128);
    const unsigned rooms[] = {2, 3, 4, 6};
    for (int i = 0; i < 4; ++i) {
        assert(intercom_monitor_poll(true).left_room == rooms[i]);
        tick(2000);
    }
    assert(!intercom_monitor_poll(true).left_room);
    for (unsigned a = 0; a < 128; ++a) {
        report(CMD_MONITOR_END, a, 1, 10, 4 * a + 1);
        if (a < 127) {
            frame(CMD_SEND_MONITOR_STATUS, 1);
            assert(monitor_overlay_poll(NULL) && devices == 127 - a);
        }
    }
    tick(800);
    assert(queries == before + 128 && acks == replies + 640 && !camera);
    assert(!intercom_monitor_poll(true).session);
    assert(!monitor_overlay_poll(NULL));
    puts("PASS: 128 boards x 4 concurrent records, bounded leave queue and no BB replies");

    // BB traffic can briefly defer a heartbeat, but cannot starve it forever.
    tick(5000);
    int last = beats;
    for (unsigned i = 1; i <= 200; ++i) {
        now += 20;
        report(CMD_MONITOR_LEAVE, i % 128, 2, 10, (i % 128) * 4 + 2);
        assert(beats == last + (i == 200)); /* 4 s limit, before the 5 s offline threshold */
    }
    assert(queries == before + 128 && acks == replies + 640 && !camera);
    tick(1000);
    assert(beats == last + 2);
    puts("PASS: sustained BB traffic does not starve the master heartbeat");
}

// A failed recovery or unreadable configuration must not start the business threads.
static bool can_resume, can_load;
static bool bus_ready, data_ready, layout_ready, card_ready;
bool factory_reset_resume(void)
{
    assert(!camera && !amp && !mic && !bus_ready);
    return can_resume;
}
ConfigStatus user_configure_init(void)
{
    assert(can_resume && !bus_ready && !card_ready);
    return can_load ? CONFIG_READY : CONFIG_UNAVAILABLE;
}
bool back_light_gpio_control(bool on) { return on; }
void intercom_uart_init(void)
{
    assert(!camera && !amp && !mic && !bus_ready);
    bus_ready = true;
}
void bg_img_init(void) {}
bool user_data_init(void)
{
    assert(bus_ready && !card_ready);
    report(CMD_MONITOR_START, 0, 1, 50, 1);
    assert(camera && amp && mic);
    data_ready = true;
    return true;
}
void card_id_data_init(void)
{
    tick(800);
    report(CMD_MONITOR_START, 0, 1, 50, 1);
    card_ready = true;
}
void layout_init(void) { assert(data_ready && card_ready); layout_ready = true; }
void font_file_reload(void) {}
void reset_button_init(void) { assert(layout_ready); }
void iic_touch_key_init(void) { assert(layout_ready); }
void swiping_card_uart_init(void) { assert(layout_ready && card_ready); }
static void test_boot(void)
{
    int starts = camera_starts, before = acks;
    camera = mic = amp = true;
    lang = language_english;
    for (int i = 0; i < 2; ++i) {
        can_resume = i;
        boot_error = false;
        layout_logo.enter();
        layout_logo.timer();
        assert(boot_error && !bus_ready && !card_ready && !data_ready && !layout_ready);
    }
    can_load = true;
    layout_logo.enter();
    assert(layout_ready && camera && amp && mic && Intercom.status == INT_TALK);
    assert(camera_starts == starts + 1 && acks == before + 2);
    assert(monitor_overlay_poll(NULL) && devices == 1 && !strcmp(message_text, "Monitoring ..."));
    report(CMD_MONITOR_END, 0, 1, 50, 1);
    tick(810);
    assert(!monitor_overlay_poll(NULL) && !camera && !mic);
    puts("PASS: failed boots stay blocked; early B4 and retry survive index and card loading");
}

int main(void)
{
    layout_calling.init();
    test_normal();
    test_card_prompt_amp();
    test_failures();
    test_cancel();
    test_redial_tone();
    test_existing_monitor();
    test_monitor_after_call_timeout();
    test_delayed_confirmation();
    test_partial_leave();
    test_remote_only();
    test_other_board();
    test_identity_isolation();
    test_missed_start();
    test_unlock_frames();
    test_monitor_frames();
    test_address_capacity();
    test_called_permutations();
    test_call_sources();
    test_board_counts();
    test_dial_handover();
    test_early_x();
    test_unknown_totals();
    test_guard_and_language();
    test_boot();
    puts("PASS: call UI, ACK/monitor isolation, X/redial, guard, timeouts and Persian");
    return 0;
}
