#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "layout_base.h"
#include "gpio_control.h"
#include "uart.h"
#include "room_index.h"

STR_UserData UserData;
STR_DialClass DialClass;
STR_CallingClass CallingClass;
layout layout_settings;
static const layout *page;
static void (*keys[KEY_INDEX_TOTAL])(void);
static unsigned long long now;
static int written_channel, written_room, logo_visible;
static int count, saves, exits, reads, writes, beats;
static bool popup, fail_save, index_error;
static unsigned char rx[16], channel, address;
static int remaining, expected_address, guard_number;
static char status[64], retry[64], title_label[64], title_num[16], prompt[64], limit_msg[96];
static int title_label_right, title_num_x, title_num_right;
static bool testing_monitor, camera, led, amp, mic;
static int monitor_queries;
static position status_area, retry_area;
static enum language lang = language_english;

int uart_put(char *bytes, int len)
{
    unsigned char *b = (unsigned char *)bytes;
    assert(b[0] == CMD_START && len == b[1] + 2 && b[len - 1] == CMD_END);
    if (b[2] == CMD_HEARTBEAT) {
        beats++;
    } else if (b[2] == CMD_ACK) {
        assert(testing_monitor && len == 6 && b[3] == 1);
    } else if (b[2] == CMD_READ_MONITOR_STATUS) {
        assert(testing_monitor && len == 5);
        monitor_queries++;
    } else if (b[2] == CMD_READ_HOME_ID) {
        assert(len == 7 && b[4] == expected_address);
        reads++;
        channel = b[3];
        address = b[4];
    } else {
        assert(len == 9 && b[2] == CMD_SET_HOME_ID && b[3] >= HOME_ID1 && b[3] <= HOME_ID4);
        assert(b[6] == expected_address && b[6] == address);
        assert(Intercom.status == INT_SET_HOME_ID);
        written_channel = b[3];
        written_room = b[4] * 256 + b[5];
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
    char digits[8];
    assert(page == &layout_OutPUT);
    snprintf(digits, sizeof(digits), "%d", number);
    type_digits(digits);
    expected_address = number - 1;
    *title_label = *title_num = 0;
    keys[KEY_INDEX_POUND]();
    assert(page == &layout_home_id_set);
    assert(!strcmp(title_label, font_str(STR_HOME_ID_OUT_ID)));
    assert(!strcmp(title_num, digits));
    assert(title_num_x >= title_label_right && title_num_right < 190);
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

static void check_slot(int slot, unsigned int room)
{
    STR_WidgetDialogBox *box = HomeIdSetClass.dialog_box[slot];
    char expected[12];
    snprintf(expected, sizeof(expected), "%u", room);
    assert(HomeIdSetClass.set_id[slot] == room);
    assert(!box->cursor.index && !strcmp(box->font.string1, expected));
    for (int i = 0; i < 4; ++i) assert(!HomeIdSetClass.show_id[slot][i]);
}

static void read_four(int m1, int m2, int m3, int m4)
{
    int rooms[] = {m1, m2, m3, m4};
    int before = saves;
    for (int i = 0; i < 4; ++i) {
        assert(channel == i + 1);
        reply(i + 1, rooms[i]);
        if (i < 3) tick(31);
        assert(saves == before && HomeIdSetClass.set_status != HOME_ID_SET_STATUS_SUCCESS);
    }
    tick(31);
    for (int i = 0; i < 4; ++i) check_slot(i, rooms[i]);
    assert(!strcmp(status, font_str(STR_BRANCH_ONLINE)) && !*retry);
}

static void monitor_event(unsigned char cmd)
{
    receive((unsigned char[]){CMD_START, 3, cmd, 3 + cmd, CMD_END}, 5);
}

static void expect_busy(KEY_INDEX key)
{
    INTERCOM_STATUS previous = Intercom.status;
    type_digits("94");
    assert(!*prompt);
    keys[key]();
    assert(Intercom.status == previous && camera && led && amp && mic);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_BUSY && !HomeIdSetClass.cur_focus);
    assert(!strcmp(prompt, font_str(STR_HOME_ID_SET_BUSY)) && !strcmp(status, font_str(STR_BRANCH_ONLINE)));
    assert(logo_visible && !*retry && !writes && reads == 4 && saves == 1);
    for (int i = 0; i < 4; i++) {
        check_slot(i, 9 + i);
        assert(UserData.home_id[i] == 9 + i);
    }
}

static void test_monitor_busy(void)
{
    testing_monitor = true;
    monitor_event(CMD_MONITOR_START);
    receive((unsigned char[]){CMD_START, 7, CMD_MONITOR_START, 2, 5, 0, 10,
                              7 + CMD_MONITOR_START + 2 + 5 + 10, CMD_END}, 9);
    enter(3);
    /* A partial departure between B6 and B7 must not advance, abort or retry the read. */
    receive((unsigned char[]){CMD_START, 7, CMD_MONITOR_LEAVE, 2, 5, 0, 10,
                              7 + CMD_MONITOR_LEAVE + 2 + 5 + 10, CMD_END}, 9);
    assert(Intercom.status == INT_TALK && !monitor_queries && reads == 1 && channel == 1 && !beats);
    read_four(9, 10, 11, 12);
    now += 12000;
    intercom_event_detect();
    assert(Intercom.status == INT_TALK);
    expect_busy(KEY_INDEX_POUND);
    for (int i = 0; i < 30; i++) tick(31);
    assert(!*prompt && logo_visible && HomeIdSetClass.set_status == HOME_ID_SET_STATUS_NONE);

    intercom_event_detect();
    monitor_event(CMD_MONITOR_END);
    now += 300;
    intercom_event_detect();
    assert(monitor_queries == 1 && Intercom.status == INT_READ_MONITOR_STATUS);
    expect_busy(KEY_INDEX_DOWN);
    /* A different active monitor keeps the bus occupied. */
    receive((unsigned char[]){CMD_START, 4, CMD_SEND_MONITOR_STATUS, 1, 5 + CMD_SEND_MONITOR_STATUS, CMD_END}, 6);
    now += 1000;
    intercom_event_detect();
    assert(Intercom.status == INT_TALK);
    expect_busy(KEY_INDEX_UP);
    monitor_event(CMD_MONITOR_END);
    now += 800;
    intercom_event_detect();
    assert(monitor_queries == 2 && Intercom.status == INT_IDLE && !camera && !led && !amp && !mic);
    tick(31);
    assert(!exits && !writes && reads == 4 && saves == 1);
    type_digits("94");
    keys[KEY_INDEX_POUND]();
    assert(writes == 1 && written_room == 94 && written_channel == HOME_ID1);
    acknowledge_write();
    read_four(94, 10, 11, 12);
    assert(writes == 1 && reads == 8 && saves == 2 && !exits && HomeIdSetClass.cur_focus == 1);
    assert(!strcmp(prompt, font_str(STR_HOME_ID_SET_SUCCESS)) && UserData.home_id[0] == 94);
    puts("PASS: T10-A Busy during monitor, release check, second monitor and same-page manual retry");
}

static void test_room_save(void)
{
    enter(3);
    read_four(9, 10, 11, 12);
    assert(saves == 1 && count == 4);
    for (int i = 0; i < 4; ++i) {
        keys[KEY_INDEX_UP]();
        assert(HomeIdSetClass.cur_focus == (i + 1) % 4);
    }
    for (int i = 0; i < 4; ++i) {
        keys[KEY_INDEX_DOWN]();
        assert(HomeIdSetClass.cur_focus == 3 - i);
    }
    assert(!writes);
    /* T08: reject a duplicate, restore the confirmed number even on quick navigation. */
    type_digits("10");
    keys[KEY_INDEX_POUND]();
    tick(31);
    assert(!writes && HomeIdSetClass.cur_focus == 0);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_EXISTED);
    assert(!strcmp(prompt, "Exists"));
    keys[KEY_INDEX_UP]();
    check_slot(0, 9);
    assert(HomeIdSetClass.cur_focus == 1);
    keys[KEY_INDEX_DOWN]();
    type_digits("0000");
    keys[KEY_INDEX_UP]();
    check_slot(0, 9);
    assert(!writes && HomeIdSetClass.cur_focus == 0);
    /* Room numbers > 3099 must show the limit popup, reject writes, and restore the slot. */
    assert(Intercom.set_id(HOME_ID1, 3100) == HOME_WRITE_REJECTED);
    assert(Intercom.set_id(HOME_ID1, 9999) == HOME_WRITE_REJECTED);
    type_digits("3100");
    keys[KEY_INDEX_POUND]();
    assert(!writes && HomeIdSetClass.cur_focus == 0 && HomeIdSetClass.set_status == HOME_ID_SET_STATUS_LIMIT);
    assert(!strcmp(limit_msg, "Unit number must be between 1 and 3099"));
    check_slot(0, 9);
    keys[KEY_INDEX_STAR](); /* X dismisses the limit popup without leaving the page */
    assert(page == &layout_home_id_set && logo_visible && HomeIdSetClass.set_status == HOME_ID_SET_STATUS_NONE);
    type_digits("9999");
    keys[KEY_INDEX_DOWN]();
    assert(!writes && HomeIdSetClass.set_status == HOME_ID_SET_STATUS_LIMIT);
    for (int i = 0; i < 30; ++i) tick(31);
    assert(logo_visible && HomeIdSetClass.set_status == HOME_ID_SET_STATUS_NONE);
    type_digits("009"); /* unchanged */
    keys[KEY_INDEX_DOWN]();
    check_slot(0, 9);
    assert(!writes && HomeIdSetClass.cur_focus == 3);
    type_digits("1");
    keys[KEY_INDEX_STAR]();
    keys[KEY_INDEX_UP]();
    check_slot(3, 12);
    assert(!writes && HomeIdSetClass.cur_focus == 0);

    /* T09: no second write or focus change until the first readback is complete. */
    type_digits("95");
    keys[KEY_INDEX_POUND]();
    assert(writes == 1 && written_channel == 1 && written_room == 95);
    int before = reads;
    type_digits("97");
    keys[KEY_INDEX_POUND]();
    keys[KEY_INDEX_DOWN]();
    keys[KEY_INDEX_UP]();
    keys[KEY_INDEX_RING]();
    reply(1, 95);
    receive((unsigned char[]){CMD_START, 5, CMD_ACK, 0, 0, 175, CMD_END}, 7);
    tick(299);
    assert(reads == before && writes == 1 && HomeIdSetClass.cur_focus == 0);
    assert(HomeIdSetClass.set_id[0] == 9 && UserData.home_id[0] == 9);
    acknowledge_write();
    acknowledge_write();
    assert(reads == before + 1 && writes == 1);
    read_four(95, 10, 11, 12);
    assert(HomeIdSetClass.cur_focus == 1 && saves == 2 && UserData.home_id[0] == 95);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_SUCCESS);
    type_digits("97"); /* success prompt still visible */
    keys[KEY_INDEX_POUND]();
    assert(writes == 2 && written_channel == 2 && written_room == 97);
    before = reads;
    tick(300); /* lost ACK: read back without repeating B1 */
    acknowledge_write();
    assert(reads == before + 1 && writes == 2);
    read_four(95, 97, 11, 12);
    assert(HomeIdSetClass.cur_focus == 2 && saves == 3 && UserData.home_id[1] == 97);
    assert(UserData.home_id[0] == 95 && count == 4);
    for (int i = 0; i < 31; ++i) tick(31);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_NONE);
    type_digits("02558"); /* four digit limit and 0xff low byte */
    keys[KEY_INDEX_UP]();
    assert(writes == 3 && written_channel == 3 && written_room == 255);
    acknowledge_write();
    read_four(95, 97, 11, 12); /* ACK, but old value */
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_FAIL);
    assert(!strcmp(prompt, "Fail"));
    assert(HomeIdSetClass.cur_focus == 2 && saves == 3 && UserData.home_id[2] == 11);
    type_digits("255");
    keys[KEY_INDEX_DOWN]();
    acknowledge_write();
    read_four(95, 97, 255, 12);
    assert(writes == 4 && HomeIdSetClass.cur_focus == 1 && saves == 4);

    /* T10: no reply, then a partial reply. Retry is read-only. */
    keys[KEY_INDEX_DOWN]();
    type_digits("94");
    keys[KEY_INDEX_POUND]();
    tick(300); tick(300); tick(300); tick(5000);
    assert(!strcmp(status, "Offline") && *retry && Intercom.status == INT_IDLE);
    assert(writes == 5 && saves == 4 && HomeIdSetClass.cur_focus == 0);
    check_slot(0, 95);
    acknowledge_write();
    keys[KEY_INDEX_POUND]();
    reply(1, 94);
    tick(300); tick(300);
    assert(!strcmp(status, "Read Error") && *retry && writes == 5 && saves == 4);
    check_slot(0, 95);
    keys[KEY_INDEX_RING]();
    read_four(94, 97, 255, 12);
    assert(writes == 5 && count == 4 && saves == 5 && UserData.home_id[0] == 94);

    /* A known number outside this board still requires explicit confirmation. */
    UserData.home_id[count++] = 777;
    assert(HomeIdSetClass.cur_focus == 1 && HomeIdSetClass.set_status == HOME_ID_SET_STATUS_SUCCESS);
    type_digits("777");
    keys[KEY_INDEX_UP]();
    assert(HomeIdSetClass.layer == LAYER_DIALOG && !logo_visible);
    type_digits("3");
    keys[KEY_INDEX_STAR]();
    assert(logo_visible && HomeIdSetClass.layer == LAYER_MAIN && writes == 5);
    check_slot(1, 97);
    type_digits("777");
    keys[KEY_INDEX_UP]();
    keys[KEY_INDEX_DOWN](); /* NO */
    keys[KEY_INDEX_POUND]();
    assert(logo_visible && HomeIdSetClass.cur_focus == 1 && writes == 5);
    check_slot(1, 97);
    type_digits("777");
    keys[KEY_INDEX_DOWN]();
    keys[KEY_INDEX_POUND](); /* YES */
    assert(logo_visible && writes == 6 && written_channel == 2 && written_room == 777);
    acknowledge_write();
    read_four(94, 777, 255, 12);
    assert(saves == 6 && count == 4 && HomeIdSetClass.cur_focus == 0);
    /* Navigate by channel, not the order of 94, 777, 255 and 12. */
    keys[KEY_INDEX_UP](); keys[KEY_INDEX_UP]();
    assert(HomeIdSetClass.cur_focus == 2 && writes == 6);
    keys[KEY_INDEX_DOWN](); keys[KEY_INDEX_DOWN]();
    assert(HomeIdSetClass.cur_focus == 0 && writes == 6);
    for (int i = 0; i < count; ++i) assert(UserData.home_id[i] != 97);
    type_digits("333");
    keys[KEY_INDEX_POUND]();
    keys[KEY_INDEX_STAR](); /* cancel while awaiting ACK */
    before = reads;
    acknowledge_write();
    assert(page == &layout_OutPUT && Intercom.status == INT_IDLE && reads == before && saves == 6);
    /* Re-entry, recovery without a write and an unexpected third value. */
    now += 500;
    enter(3);
    read_four(94, 777, 255, 12);
    assert(count == 4 && saves == 6);
    type_digits("93");
    keys[KEY_INDEX_DOWN]();
    tick(300); tick(300); tick(300);
    assert(!strcmp(status, "Offline") && *retry);
    keys[KEY_INDEX_POUND]();
    read_four(94, 777, 255, 12);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_FAIL && HomeIdSetClass.cur_focus == 0);
    assert(saves == 6 && writes == 8 && UserData.home_id[0] == 94);
    type_digits("93");
    keys[KEY_INDEX_DOWN]();
    acknowledge_write();
    read_four(96, 777, 255, 12);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_FAIL && HomeIdSetClass.cur_focus == 0);
    assert(saves == 7 && writes == 9 && UserData.home_id[0] == 96);
    /* Editing must not take over an ongoing call or use a corrupt index. */
    Intercom.status = INT_TALK;
    type_digits("91");
    keys[KEY_INDEX_POUND]();
    assert(Intercom.status == INT_TALK && writes == 9);
    assert(!strcmp(prompt, "Busy"));
    check_slot(0, 96);
    Intercom.status = INT_IDLE;
    count = sizeof(UserData.home_id) / sizeof(UserData.home_id[0]) + 1;
    type_digits("91");
    keys[KEY_INDEX_UP]();
    acknowledge_write();
    read_four(91, 777, 255, 12);
    assert(writes == 10 && saves == 7 && HomeIdSetClass.cur_focus == 1);
    puts("PASS: T08/T09/T10 validation, readback, quick edits, timeout, retry, confirmation and cancellation");
}

static void next_board(int number)
{
    keys[KEY_INDEX_STAR]();
    assert(page == &layout_OutPUT);
    now += 500;
    enter(number);
}

static bool known(int room)
{
    for (int i = 0; i < count; ++i) if (UserData.home_id[i] == room) return true;
    return false;
}

static void test_sources(void)
{
    UserData.home_id[count++] = 700; // no source in the previous format
    enter(1); read_four(99,2,3,4);
    next_board(2); read_four(5,6,7,8);
    type_digits("99"); keys[KEY_INDEX_POUND]();
    assert(HomeIdSetClass.layer == LAYER_DIALOG && !writes);
    keys[KEY_INDEX_POUND]();
    acknowledge_write(); read_four(99,6,7,8);
    next_board(1); read_four(99,2,3,4);
    type_digits("98"); keys[KEY_INDEX_POUND]();
    acknowledge_write(); read_four(98,2,3,4);
    assert(known(99) && known(98) && known(700));
    next_board(3); read_four(9,10,11,12);
    type_digits("99"); keys[KEY_INDEX_POUND]();
    assert(HomeIdSetClass.layer == LAYER_DIALOG && writes == 2);
    keys[KEY_INDEX_STAR]();
    next_board(4); read_four(13,14,15,16);
    type_digits("88"); keys[KEY_INDEX_POUND]();
    assert(written_room == 88);
    next_board(4); // X after B1, before readback
    read_four(88,14,15,16);
    assert(!known(13) && known(88) && known(700));
    type_digits("13"); keys[KEY_INDEX_POUND]();
    assert(writes == 4 && written_room == 13);
    fail_save = true;
    acknowledge_write(); read_four(13,14,15,16);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_SUCCESS && index_error);
    assert(known(88) && !known(13));
    fail_save = false;
    next_board(4); read_four(13,14,15,16);
    assert(known(13) && !known(88) && !index_error);
    // A refresh moves two original slots at once; do not remove an ID still on this board.
    next_board(4); read_four(14,13,15,16);
    assert(known(13) && known(14) && known(700));
    next_board(2); read_four(5,6,7,8);
    assert(!known(99) && known(98));
    for (int i = 0; i < 2; ++i) {
        lang = i ? language_persian : language_english;
        next_board(1); read_four(98,2,3,4);
        type_digits("3100"); keys[KEY_INDEX_POUND]();
        assert(popup);
        now += 500;
        keys[KEY_INDEX_RING]();
        assert(!popup && logo_visible);
        if (i) { tick(300); tick(300); }
        else read_four(98,2,3,4);
        for (int t = 0; t < 45; ++t) tick(31);
        assert(!popup && logo_visible && HomeIdSetClass.set_status == HOME_ID_SET_STATUS_NONE);
    }
    puts("PASS: shared and stale room sources, isolated local save failure, limit popup and bell");
}

int main(int argc, char **argv)
{
    layout_OutPUT.init();
    layout_home_id_set.init();
    page = &layout_OutPUT;
    page->enter();
    if (argc > 1 && !strcmp(argv[1], "--sources")) {
        test_sources();
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--save")) {
        test_room_save();
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--busy")) {
        if (argc > 2 && !strcmp(argv[2], "fa")) lang = language_persian;
        test_monitor_busy();
        return 0;
    }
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
    guard_number = 249;
    type_digits("102");
    fail_save = true;
    keys[KEY_INDEX_POUND]();
    assert(OutPUTClass.cur_focus.status == OUTPUT_STATUS_ERROR && guard_number == 249);
    for (int i = 0; i < 41; ++i) page->timer();
    fail_save = false;
    keys[KEY_INDEX_POUND]();
    assert(OutPUTClass.cur_focus.status == OUTPUT_STATUS_SUCCESS);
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
    assert(Intercom.set_id(HOME_ID1, 7) == HOME_WRITE_REJECTED);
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
    assert(writes == 1 && written_channel == 1 && written_room == 7);
    keys[KEY_INDEX_RING]();
    acknowledge_write();
    tick(300);
    assert(!strcmp(status, "Reading...") && saves == 1 && channel == 1);
    assert(HomeIdSetClass.cur_focus == 0 && HomeIdSetClass.set_id[0] == 9);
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
    assert(HomeIdSetClass.cur_focus == HOME_ID_SET_M4_DIALOG_BOX);
    keys[KEY_INDEX_UP]();
    assert(HomeIdSetClass.cur_focus == HOME_ID_SET_M1_DIALOG_BOX);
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
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_NONE && saves == 2);
    read_four(7, 10, 11, 12);
    assert(HomeIdSetClass.set_status == HOME_ID_SET_STATUS_SUCCESS);
    assert(UserData.home_id[0] == 7 && count == 8 && saves == 3);
    acknowledge_write(); /* duplicate ACK must not commit the same edit twice */
    tick(31);
    assert(saves == 3);
    for (int i = 0; i < 30; ++i) tick(31); /* let the save confirmation close */
    keys[KEY_INDEX_UP]();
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
        assert(writes == old_writes + 1 && written_channel == 1 && written_room == 765);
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
    if (page == &layout_home_id_set && t->pos.point.y == 59)
        assert(t->font_size == (lang == language_persian ? 24 : 20));
    if (page == &layout_home_id_set && t->pos.point.y == 113)
        assert(t->font_size == (lang == language_persian ? 30 : 22));
    if (page == &layout_OutPUT) assert(strcmp(s, font_str(STR_HOME_ID_UNIT_SET)) != 0);
    if (page == &layout_home_id_set && t->pos.point.y == 15 && t->pos.point.x == 24) {
        snprintf(title_label, sizeof(title_label), "%s", s);
        title_label_right = t->pos.point.x + t->pos.vector.width;
    } else if (page == &layout_home_id_set && t->pos.point.y == 15 && t->pos.point.x < 190) {
        snprintf(title_num, sizeof(title_num), "%s", s);
        title_num_x = t->pos.point.x;
        title_num_right = t->pos.point.x + t->pos.vector.width;
    }
    if (page != &layout_home_id_set) return true;
    if (t->pos.point.x == 16 && t->pos.point.y == 168) {
        assert(t->pos.vector.width == 448 && t->font_color == 0xFFFED606);
        popup = true;
        snprintf(limit_msg, sizeof(limit_msg), "%s", s);
    } else if (t->pos.point.x == 380 && t->pos.point.y == 15) {
        assert(t->pos.point.x >= status_area.point.x + status_area.vector.width);
        assert(t->pos.vector.width == 92 && t->pos.vector.height == 40);
        if (!strcmp(s, font_str(STR_HOME_ID_SET_BUSY))) assert(t->font_color == 0xFFFED606);
        snprintf(prompt, sizeof(prompt), "%s", s);
    } else if (!strcmp(s, font_str(STR_LOCAL_INDEX_ERROR))) {
        index_error = true;
    } else if (!strcmp(s, font_str(STR_BRANCH_RETRY))) {
        retry_area = t->pos;
        assert(retry_area.point.x >= status_area.point.x + status_area.vector.width);
        assert(retry_area.point.x + retry_area.vector.width <= 480);
        assert(retry_area.point.y + retry_area.vector.height <= 59);
        snprintf(retry, sizeof(retry), "%s", s);
    } else if (!strcmp(s, font_str(STR_BRANCH_READING)) || !strcmp(s, font_str(STR_BRANCH_ONLINE)) ||
               !strcmp(s, font_str(STR_BRANCH_OFFLINE)) || !strcmp(s, font_str(STR_BRANCH_READ_ERROR))) {
        index_error = false;
        status_area = t->pos;
        assert(status_area.point.x >= 190 && status_area.point.y + status_area.vector.height <= 59);
        snprintf(status, sizeof(status), "%s", s);
    }
    return true;
}
bool gui_erase(const position *p, unsigned int c)
{
    if (page != &layout_home_id_set) return true;
    if (p->point.y == 15 && p->point.x <= 380 && p->point.x + p->vector.width >= 472) *prompt = 0;
    /* No read, retry or edit may clear the TABA footer. */
    if (p->point.y == 151 && p->vector.height == 84 && p->vector.width == 480)
    {
        popup = false;
        logo_visible = 0; /* the confirmation dialog temporarily covers the logo */
    }
    else
        assert(p->point.y + p->vector.height <= TABA_LOGO_Y);
    if (*retry && p->point.x <= retry_area.point.x && p->point.y <= retry_area.point.y &&
        p->point.x + p->vector.width >= retry_area.point.x + retry_area.vector.width &&
        p->point.y + p->vector.height >= retry_area.point.y + retry_area.vector.height)
        *retry = 0;
    return true;
}
bool text_init(text *t, const position *p, int size) { *t = (text){.pos = *p, .font_size = size}; return true; }
bool icon_init(icon *i, const position *p, const resource *r) { *i = (icon){.pos = *p}; if (r) i->res = *r; return true; }
bool icon_display(const icon *i) { return true; }
bool draw_rect(const position *p, unsigned int c) { return true; }
enum language language_get(void) { return lang; }
void taba_btn_display(void) { logo_visible = 1; }
bool user_data_check_sync(void) { return !fail_save; }
bool user_data_save(const STR_UserData *next)
{
    if (fail_save) return false;
    UserData = *next;
    count = room_index_count(next, -1);
    ++saves;
    return true;
}
int get_int_conf(enum sys_conf key) { assert(key == SET_HOME_ID_INDEX); return count; }
int set_int_conf(enum sys_conf key, int value)
{
    if (fail_save) return -1;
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
bool camera_led_gpio_control(bool on) { assert(testing_monitor); led = on; return true; }
bool camera_power_gpio_control(bool on) { assert(testing_monitor); camera = on; return true; }
bool amplifier_gpio_control(bool on) { assert(testing_monitor); amp = on; return true; }
bool mic_mute_gpio_control(bool on) { assert(testing_monitor); mic = on; return true; }
bool intercom_open_door(bool on) { assert(0); return false; }
int get_camera_power_state(void) { return 0; }
