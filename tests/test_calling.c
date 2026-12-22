// Drive the real UART decoder, intercom state, layout timer and X handler with a fake clock.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "layout_base.h"
#include "gpio_control.h"
#include "uart.h"

STR_DialClass DialClass;
STR_HomeIdSetClass HomeIdSetClass;
layout layout_dial;
static unsigned long long now = UINT32_MAX - 1000u;
static unsigned char rx[10];
static int remaining, dials, target, admin, queries;
static bool camera, mic, amp, visible, back_hint;
static enum language lang = language_english;
static char message_text[80];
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
    } else {
        assert(b[2] == CMD_HEARTBEAT || b[2] == CMD_ACK);
    }
    return len;
}
int uart_get(char *bytes, int len)
{
    if (!remaining) return -1;
    if (len > remaining) len = remaining;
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
    assert(strcmp(s, "No Answer") && strcmp(s, "Connected") && strcmp(s, "Ringing..."));
    if (!strcmp(s, font_str(STR_CALLING_BACK))) back_hint = true;
    else snprintf(message_text, sizeof message_text, "%s", s);
    return true;
}
bool gui_erase(const position *p, unsigned int c)
{
    assert(p->point.y + p->vector.height <= 145);
    return true;
}
bool text_init(text *t, const position *p, int size) { *t = (text){.pos = *p}; return true; }
bool icon_init(icon *i, const position *p, const resource *r)
{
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
bool camera_power_gpio_control(bool on) { camera = on; return true; }
bool amplifier_gpio_control(bool on) { amp = on; return true; }
bool mic_mute_gpio_control(bool on) { mic = on; return true; }
bool intercom_open_door(bool on) { return true; }

static void enter(int number)
{
    assert(!visible);
    visible = true;
    back = NULL;
    back_hint = false;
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
    assert(target == 9999 && !strcmp(message_text, "Calling NO.9999 ..."));
    frame(CMD_ACK, 0);
    assert(intercom_call_poll() == CALL_MATCHED);
    frame(CMD_MONITOR_START, -1);
    assert(camera && mic && amp && intercom_call_mutes_keys());
    for (int i = 0; i < 200; ++i) tick(31); // Past the old 80 ticks and uint32 rollover.
    assert(visible && intercom_call_poll() == CALL_ACTIVE);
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
    lang = language_persian;
    enter(1234);
    assert(strstr(message_text, "4321"));
    tick(3000);
    assert(!strcmp(message_text, "در دسترس نیست"));
    tick(2000);
    assert(!visible);
}
int main(void)
{
    layout_calling.init();
    test_normal();
    test_failures();
    test_cancel();
    test_redial_tone();
    test_existing_monitor();
    test_delayed_confirmation();
    test_guard_and_language();
    puts("PASS: call UI, ACK/monitor isolation, X/redial, guard, timeouts and Persian");
    return 0;
}
