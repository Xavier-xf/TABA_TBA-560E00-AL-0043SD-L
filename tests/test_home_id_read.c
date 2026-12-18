#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "layout_base.h"
#include "gpio_control.h"
#include "uart.h"

STR_UserData UserData;
STR_DialClass DialClass;
STR_CallingClass CallingClass;
WhereToConnect whichAway;
layout layout_settings;
static const layout *page;
static void (*keys[KEY_INDEX_TOTAL])(void);
static unsigned long long now;
static int count, saves, exits, reads, writes, beats;
static unsigned char rx[16], channel, address;
static int remaining, expected_address, guard_number;
static char status[64], retry[64], title[64];
static position status_area, retry_area;
static enum language lang = language_english;

int uart_put(char *bytes, int len)
{
    unsigned char *b = (unsigned char *)bytes;
    assert(b[0] == CMD_START && len == b[1] + 2 && b[len - 1] == CMD_END);
    if (b[2] == CMD_HEARTBEAT) {
        beats++;
    } else if (b[2] == CMD_READ_HOME_ID) {
        assert(len == 7 && b[4] == expected_address);
        reads++;
        channel = b[3];
        address = b[4];
    } else {
        assert(len == 9 && b[2] == CMD_SET_HOME_ID && b[3] == HOME_ID1);
        assert(b[6] == expected_address && b[6] == address);
        assert(Intercom.status == INT_SET_HOME_ID);
        assert((b[4] * 256 + b[5]) == (writes < 2 ? 7 : 765));
        writes++;
    }
    return len;
}

int uart_get(char *buf, int len)
{
    if (!remaining) return -1;
    if (len > 2) len = 2; /* partial reads */
    if (len > remaining) len = remaining;
    memcpy(buf, rx, len);
    remaining -= len;
    memmove(rx, rx + len, remaining);
    return len;
}

static void receive(const unsigned char *bytes, int len)
{
    memcpy(rx, bytes, len);
    remaining = len;
    intercom_event_detect();
    assert(!remaining);
}

static void reply(int ch, int room)
{
    unsigned char frame[] = {CMD_START, 6, CMD_SEND_HOME_ID, ch, room / 100, room % 100,
                             6 + CMD_SEND_HOME_ID + ch + room / 100 + room % 100, CMD_END};
    receive(frame, sizeof(frame));
}

static void acknowledge_write(void)
{
    receive((unsigned char[]){CMD_START, 4, CMD_ACK, 0, 174, CMD_END}, 6);
}

static void tick(unsigned ms)
{
    now += ms;
    layout_home_id_set.timer();
}

static void type_digits(const char *s)
{
    for (; *s; ++s) keys[KEY_INDEX_0 + *s - '0']();
}

static void enter(int number)
{
    char digits[8], expected[64];
    assert(page == &layout_OutPUT);
    snprintf(digits, sizeof(digits), "%d", number);
    type_digits(digits);
    expected_address = number - 1;
    *title = 0;
    keys[KEY_INDEX_POUND]();
    assert(page == &layout_home_id_set);
    snprintf(expected, sizeof(expected), "%s   %d", (char *)font_str(STR_HOME_ID_OUT_ID), number);
    assert(!strcmp(title, expected));
    assert(!strcmp(status, font_str(STR_BRANCH_READING)) && !*retry);
}

static void reject_number(const char *digits)
{
    type_digits(digits);
    keys[KEY_INDEX_POUND]();
    assert(page == &layout_OutPUT && OutPUTClass.cur_focus.status == OUTPUT_STATUS_ERROR);
    assert(!reads && !writes);
    for (int i = 0; i < 41; ++i) page->timer();
    assert(OutPUTClass.cur_focus.status == OUTPUT_STATUS_NONE);
}

static void expect_locked(void)
{
    int before = writes;
    ENUM_HOME_ID_SET_DIALOG_BOX focus = HomeIdSetClass.cur_focus;
    keys[KEY_INDEX_8]();
    keys[KEY_INDEX_DOWN]();
    assert(HomeIdSetClass.cur_focus == focus);
    keys[KEY_INDEX_UP]();
    assert(HomeIdSetClass.cur_focus == focus && before == writes);
    for (int i = 0; i < 4; ++i) {
        assert(!HomeIdSetClass.dialog_box[i]->font.string1[0]);
        assert(!HomeIdSetClass.set_id[i]);
    }
}

int main(void)
{
    layout_OutPUT.init();
    layout_home_id_set.init();
    page = &layout_OutPUT;
    page->enter();
    type_digits("0");
    assert(!OutPUTClass.dialog_box[0]->cursor.index);
    reject_number("");
    reject_number("0");
    reject_number("129");
    reject_number("999");
    type_digits("12");
    keys[KEY_INDEX_STAR]();
    keys[KEY_INDEX_STAR]();
    reject_number("");
    type_digits("249");
    keys[KEY_INDEX_POUND]();
    assert(page == &layout_OutPUT && OutPUTClass.cur_focus.main == OUPUT_UNIT_FOCUS);
    type_digits("102");
    keys[KEY_INDEX_POUND]();
    assert(guard_number == 102 && !reads && !writes);
    for (int i = 0; i < 41; ++i) page->timer();
    enter(3);
    assert(reads == 1 && channel == 1 && address == 2);
    expect_locked();
    keys[KEY_INDEX_POUND]();
    keys[KEY_INDEX_RING]();
    tick(299);
    assert(reads == 1);
    tick(1);
    assert(reads == 2 && channel == 1);
    intercom_event_detect();
    assert(!beats);
    tick(300);
    assert(!strcmp(status, "Offline") && !strcmp(retry, "OK: Retry"));
    Intercom.set_id();
    assert(!writes && Intercom.status != INT_SET_HOME_ID);
    reply(1, 23);
    expect_locked();
    assert(reads == 2 && !saves);

    keys[KEY_INDEX_POUND]();
    assert(reads == 3 && !*retry);
    reply(4, 99); /* out of order */
    receive((unsigned char[]){CMD_START, 250}, 2);
    receive((unsigned char[]){CMD_START, 6, CMD_SEND_HOME_ID, 1, 0, 19, 0, CMD_END}, 8);
    receive((unsigned char[]){CMD_START, 6, CMD_SEND_HOME_ID, 1, 0}, 5);
    receive((unsigned char[]){CMD_START, 4, CMD_SEND_HOME_ID, 1, 188, CMD_END}, 6);
    reply(1, 10000); /* invalid high pair */
    assert(reads == 3);
    reply(1, 99);
    reply(1, 99);
    assert(channel == 2 && reads == 4);
    tick(300);
    assert(channel == 2 && reads == 5);
    tick(300);
    assert(!strcmp(status, "Read Error") && *retry && !saves);
    expect_locked();
    tick(500);
    intercom_event_detect();
    assert(beats == 1);

    keys[KEY_INDEX_POUND]();
    for (int i = 1; i <= 4; i++) {
        assert(channel == i && address == 2);
        reply(i, 8 + i);
        expect_locked(); /* UART never edits the widgets */
    }
    tick(31);
    assert(!strcmp(status, "Online") && !*retry && saves == 1 && count == 4);
    for (int i = 0; i < 4; i++) {
        assert(UserData.home_id[i] == 9 + i);
        assert(atoi(HomeIdSetClass.dialog_box[i]->font.string1) == 9 + i);
        keys[KEY_INDEX_POUND]();
    }
    assert(!writes && HomeIdSetClass.cur_focus == 0);
    keys[KEY_INDEX_7]();
    keys[KEY_INDEX_POUND]();
    assert(writes == 1);
    keys[KEY_INDEX_RING]();
    acknowledge_write();
    tick(300);
    assert(!strcmp(status, "Reading...") && saves == 1 && channel == 1);
    expect_locked();
    keys[KEY_INDEX_STAR]();
    assert(exits == 1);
    int before = reads;
    reply(1, 9);
    enter(128);
    reply(1, 9); /* delayed reply during the address change */
    assert(reads == before);
    tick(300);
    assert(address == 127 && channel == 1 && reads == before + 1);
    tick(300);
    tick(300);
    assert(!strcmp(status, "Offline") && saves == 1);
    keys[KEY_INDEX_STAR]();
    lang = language_persian;
    enter(1);
    assert(address == 0);
    tick(300);
    tick(300);
    assert(!strcmp(status, font_str(STR_BRANCH_OFFLINE)));
    assert(!strcmp(retry, font_str(STR_BRANCH_RETRY)));
    keys[KEY_INDEX_POUND]();
    assert(!strcmp(status, font_str(STR_BRANCH_READING)) && !*retry);
    for (int i = 1; i <= 4; i++) reply(i, 9995 + i);
    tick(31);
    assert(!strcmp(status, font_str(STR_BRANCH_ONLINE)) && strcmp(status, "Online"));
    assert(!strcmp(HomeIdSetClass.dialog_box[3]->font.string1, "9999"));
    keys[KEY_INDEX_DOWN]();
    keys[KEY_INDEX_DOWN]();
    assert(HomeIdSetClass.cur_focus == HOME_ID_SET_M3_DIALOG_BOX);
    keys[KEY_INDEX_STAR](); /* read-only X behavior is intentionally unchanged */
    assert(exits == 3);

    lang = language_english;
    now += 500;
    enter(3);
    for (int i = 1; i <= 4; ++i) reply(i, 8 + i);
    tick(31);
    assert(count == 8 && saves == 2); /* rereading known numbers is idempotent */
    keys[KEY_INDEX_7]();
    keys[KEY_INDEX_POUND]();
    assert(writes == 2 && saves == 2 && UserData.home_id[0] == 9);
    acknowledge_write();
    tick(31);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_SUCCESS);
    assert(UserData.home_id[0] == 7 && count == 8 && saves == 3);
    acknowledge_write(); /* duplicate ACK must not commit the same edit twice */
    tick(31);
    assert(saves == 3);
    for (int i = 0; i < 30; ++i) tick(31); /* let the save confirmation close */
    keys[KEY_INDEX_DOWN]();
    assert(HomeIdSetClass.cur_focus == HOME_ID_SET_M3_DIALOG_BOX);
    type_digits("123");
    keys[KEY_INDEX_STAR]();
    assert(page == &layout_home_id_set && writes == 2);
    assert(!strcmp(HomeIdSetClass.dialog_box[2]->font.string1, "1 2"));
    keys[KEY_INDEX_STAR]();
    keys[KEY_INDEX_STAR]();
    keys[KEY_INDEX_STAR]();
    assert(page == &layout_OutPUT && writes == 2);
    for (int number = 1; number <= 128; ++number) {
        now += 500;
        enter(number);
        for (int i = 1; i <= 4; ++i) {
            assert(channel == i && address == number - 1);
            reply(i, 4 * (number - 1) + i);
        }
        tick(31);
        assert(!strcmp(status, "Online"));
        for (int i = 0; i < 4; ++i)
            assert(atoi(HomeIdSetClass.dialog_box[i]->font.string1) == 4 * (number - 1) + i + 1);
        int old_writes = writes;
        type_digits("765");
        keys[KEY_INDEX_POUND]();
        assert(writes == old_writes + 1);
        keys[KEY_INDEX_STAR]();
    }
    puts("PASS: branch 1..128 display/read/write, invalid numbers, guard, retry, offline, incomplete, stale replies, logo bounds and X behavior");
}

bool key_touch_handle_register(KEY_INDEX k, KEY_STATE s, void (*f)(void))
{
    assert(s == KEY_STATE_DOWN);
    keys[k] = f;
    return true;
}
void os_layout_goto(const layout *p)
{
    assert(p == &layout_OutPUT || p == &layout_home_id_set);
    if (page == &layout_home_id_set) exits++;
    page->quit();
    page = p;
    page->enter();
}
bool text_display(text *t, const char *s)
{
    if (t->pos.point.x == 40 && t->pos.point.y == 15) snprintf(title, sizeof(title), "%s", s);
    if (page != &layout_home_id_set) return true;
    if (!strcmp(s, font_str(STR_BRANCH_RETRY))) {
        retry_area = t->pos;
        assert(retry_area.point.x >= status_area.point.x + status_area.vector.width);
        assert(retry_area.point.x + retry_area.vector.width <= 480);
        assert(retry_area.point.y + retry_area.vector.height <= 59);
        snprintf(retry, sizeof(retry), "%s", s);
    } else if (!strcmp(s, font_str(STR_BRANCH_READING)) || !strcmp(s, font_str(STR_BRANCH_ONLINE)) ||
               !strcmp(s, font_str(STR_BRANCH_OFFLINE)) || !strcmp(s, font_str(STR_BRANCH_READ_ERROR))) {
        status_area = t->pos;
        assert(status_area.point.x >= 190 && status_area.point.y + status_area.vector.height <= 59);
        snprintf(status, sizeof(status), "%s", s);
    }
    return true;
}
bool gui_erase(const position *p, unsigned int c)
{
    if (page != &layout_home_id_set) return true;
    /* The TABA image starts at row 193. No read, retry or edit may clear it. */
    assert(p->point.y + p->vector.height <= 193);
    if (*retry && p->point.x <= retry_area.point.x && p->point.y <= retry_area.point.y &&
        p->point.x + p->vector.width >= retry_area.point.x + retry_area.vector.width &&
        p->point.y + p->vector.height >= retry_area.point.y + retry_area.vector.height)
        *retry = 0;
    return true;
}
bool text_init(text *t, const position *p, int size) { *t = (text){.pos = *p}; return true; }
bool icon_init(icon *i, const position *p, const resource *r) { *i = (icon){.pos = *p}; if (r) i->res = *r; return true; }
bool icon_display(const icon *i) { return true; }
bool draw_rect(const position *p, unsigned int c) { return true; }
enum language language_get(void) { return lang; }
void taba_btn_display(void) {}
void user_data_save(void) { saves++; }
int get_int_conf(enum sys_conf key) { assert(key == SET_HOME_ID_INDEX); return count; }
int set_int_conf(enum sys_conf key, int value)
{
    if (key == ADMIN_CALL_NUMBER) guard_number = value;
    else { assert(key == SET_HOME_ID_INDEX); count = value; }
    return 0;
}
unsigned long long os_get_ms(void) { return now; }
void ak_get_ostime(struct ak_timeval *t) { t->sec = now / 1000; t->usec = now % 1000 * 1000; }
long ak_diff_ms_time(const struct ak_timeval *a, const struct ak_timeval *b)
{
    return ((long)a->sec - b->sec) * 1000 + ((long)a->usec - b->usec) / 1000;
}
void ak_sleep_ms(const int ms) {}
bool standby_timer_reset(void) { return true; }
bool camera_led_gpio_control(bool on) { assert(0); return false; }
bool camera_power_gpio_control(bool on) { assert(0); return false; }
bool amplifier_gpio_control(bool on) { assert(0); return false; }
bool mic_mute_gpio_control(bool on) { assert(0); return false; }
bool intercom_open_door(bool on) { assert(0); return false; }
int get_camera_power_state(void) { return 0; }
