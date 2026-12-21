#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
#include "brancher.h"

#define IAPLB_P 3
static u8 P14, P15, P16, P17, P20, P21, P22, P23, P11, WDTCR;
static u8 P01 = 1, P25 = 1, P26 = 1, P27 = 1, P32 = 1;
USER_DATA UserData;
INTERCOM_CLASS Intercom;
uint32_t cpu_count;
#include "storage.inc"
#include "events.inc"

static u8 page[512], protection = 0x78;
static unsigned erases, writes;
static u8 request_cmd, args[4], reply[5];

u8 PageP_Read(u8 reg) { assert(reg == IAPLB_P); return protection; }
void PageP_Write(u8 reg, u8 val) { assert(reg == IAPLB_P); protection = val; }
u8 IAP_Read(u8 hi, u8 lo) { assert(hi == 0x72); return page[lo]; }
void IAP_Erase(u8 hi, u8 lo)
{
    assert(hi == 0x72 && protection == hi);
    memset(page, 0xff, sizeof page);
    erases++;
}
void IAP_Program(u8 hi, u8 lo, u8 val)
{
    assert(hi == 0x72 && protection == hi);
    assert(lo < 0x0c || (lo >= 0x12 && lo < 0x1a) || (lo >= 0x20 && lo < 0x24));
    assert(page[lo] == 0xff);
    page[lo] &= val;
    writes++;
}

static void (*monitor_response)(void);
void set_timer(u8 id, u16 interval, void (*func)(void))
{
    if (id == TIMER3) {
        assert(interval >= 1 && interval <= 50);
        monitor_response = func;
    }
}
void kill_timer(u8 id) {}
void sys_timer_check(void) { ++cpu_count; }
void sys_timer_process(enum SetTimerID id) {}
void call_home(HOME_ID ch) {}
char receive_can_cmd_decode(u8 *cmd, u8 *a, u8 *b, u8 *c, u8 *d)
{
    if (!request_cmd) return -1;
    *cmd = request_cmd;
    request_cmd = 0;
    *a = args[0]; *b = args[1]; *c = args[2]; *d = args[3];
    return 1;
}
void send_can_cmd_encode(u8 cmd, u8 a, u8 b, u8 c, u8 d)
{
    reply[0] = cmd; reply[1] = a; reply[2] = b; reply[3] = c; reply[4] = d;
}
static void command(u8 cmd, u8 a, u8 b, u8 c, u8 d)
{
    memset(reply, 0, sizeof reply);
    request_cmd = cmd;
    args[0] = a; args[1] = b; args[2] = c; args[3] = d;
    sys_event_check();
    assert(!request_cmd && protection == 0x78);
}
static void dip(u8 addr)
{
    P14 = !(addr & 1); P15 = !(addr & 2); P16 = !(addr & 4); P17 = !(addr & 8);
    P20 = !(addr & 16); P21 = !(addr & 32); P22 = !(addr & 64);
}
static void poll_ms(unsigned n)
{
    while (n--) sys_event_check();
    assert(protection == 0x78);
}
static void power_on(u8 addr)
{
    memset(&UserData, 0, sizeof UserData);
    memset(&Intercom, 0, sizeof Intercom);
    erases = writes = 0;
    cpu_count = 1;
    P23 = 1;
    dip(addr);
    user_data_init();
}
static void boot(u8 addr)
{
    power_on(addr);
    poll_ms(150);
    assert(base_address == addr);
}
static void set_room(u8 ch, u16 number)
{
    command(CMD_SET_HOME_ID, ch, number >> 8, number & 255, base_address);
    assert(reply[0] == CMD_ACK);
}
static u16 get_room(u8 ch)
{
    command(CMD_READ_HOME_ID, ch, base_address, 0, 0);
    assert(reply[0] == CMD_SEND_HOME_ID && reply[1] == ch);
    return reply[2] * 100 + reply[3];
}
static void check_room(u8 ch, u16 number)
{
    Event event;
    assert(get_room(ch) == number);
    command(CMD_DIAL, number / 1000, number / 100 % 10, number / 10 % 10, number % 10);
    assert(reply[0] == CMD_ACK && msg_event_get(&event) == 1);
    assert(event.type == EVENT_TYPE_CALL && event.arg1 == ch);
}
static const u16 rooms[] = {99, 96, 98, 93};
static void check_four(const u16 *expected)
{
    for (unsigned i = 0; i < 4; ++i)
        check_room(i + 1, expected ? expected[i] : base_address * 4 + i + 1);
}
static void test_all_addresses(void)
{
    for (unsigned addr = 0; addr < 128; addr++) {
        memset(page, 0xff, sizeof page);
        boot(addr);
        check_four(NULL);
        assert(erases == 1 && writes == 24 && page[0x20] == addr);
        for (unsigned i = 0; i < 4; ++i) set_room(i + 1, rooms[i]);
        check_four(rooms);
        assert(erases == 5 && writes == 5 * 24);
        boot(addr);
        check_four(rooms);
        assert(erases == 0 && writes == 0);
    }
}

static void test_upgrade(void)
{
    // Fixed legacy offsets, including the gap before M4. No stored address.
    const u8 legacy[] = {
        0, 0, 9, 9,   0, 0, 9, 6,   0, 0, 9, 8,
        0, 0xff, 0xff, 0xff, 0xff, 0xff,
        0, 0, 9, 3,   0, 0xff, 0, 0xff, 0
    };
    for (unsigned addr = 0; addr <= 2; addr++) {
        memset(page, 0xff, sizeof page);
        memcpy(page, legacy, sizeof legacy);
        boot(addr);
        check_four(rooms);
        assert(!memcmp(legacy, page, sizeof legacy));
        assert(erases == 0 && writes == 4 && page[0x20] == addr);
        boot(addr);
        check_four(rooms);
        assert(!erases && !writes);
    }

    // Corrupt address or incomplete migration must not clear valid legacy rooms.
    for (unsigned i = 0; i < 4; ++i) {
        page[0x20 + i] ^= 1;
        boot(2);
        check_four(rooms);
        assert(erases == 1 && page[0x20] == 2);
        boot(2);
        assert(!erases && !writes);
    }
}

static void test_switches(void)
{
    memset(page, 0xff, sizeof page);
    boot(2);
    set_room(4, 4021);
    set_room(1, 305);
    boot(2);
    const u16 mixed[] = {305, 10, 11, 4021};
    check_four(mixed);
    command(CMD_SET_HOME_ID, 2, 0, 96, 1);
    assert(!reply[0] && !erases && !writes);

    // During power-up the first queued query must use the final stable address.
    power_on(0);
    args[0] = 4; args[1] = 2;
    request_cmd = CMD_READ_HOME_ID;
    for (unsigned i = 0; i < 12; ++i) {
        dip(i & 1);
        poll_ms(25);
        assert(request_cmd && !erases && !writes);
    }
    dip(2);
    poll_ms(50);
    assert(!request_cmd && reply[0] == CMD_SEND_HOME_ID && reply[1] == 4);
    assert(reply[2] == 40 && reply[3] == 21);
    check_four(mixed);

    P23 = 0; // SW8 selects floor numbering, not the address.
    poll_ms(150);
    check_room(1, 305);
    check_room(2, 110);
    check_room(3, 201);
    check_room(4, 4021);
    P23 = 1;
    dip(1); poll_ms(80);
    dip(2); poll_ms(150);
    check_four(mixed);
    assert(!erases && !writes);

    boot(1); // Real address change with power off.
    check_four(NULL);
    assert(erases == 1 && page[0x20] == 1);
    command(CMD_DIAL, 4, 0, 2, 1);
    assert(!reply[0] && !EventQueueCont);
    boot(1);
    check_four(NULL);
    assert(!erases && !writes);
    set_room(2, 96);
    cpu_count = UINT32_MAX - 60;
    dip(0); poll_ms(90);
    assert(base_address == 1 && erases == 1);
    poll_ms(20);
    assert(base_address == 0 && erases == 2 && page[0x20] == 0);
    check_four(NULL);
    boot(0);
    check_four(NULL);
    assert(!erases && !writes);
}

// Independent truth table: 128 addresses x 10000 inputs x two modes x two configurations.
static void test_dial_range(int sequential, int custom)
{
    for (unsigned addr = 0; addr < 128; ++addr) {
        u8 expected[10000] = {0};
        memset(page, 0xff, sizeof page);
        boot(addr);
        P23 = sequential;
        poll_ms(10);
        if (custom) {
            set_room(2, 1025);
            set_room(4, 9999);
        }
        for (unsigned ch = 1; ch <= 4; ++ch) {
            unsigned n = addr * 4 + ch;
            if (!sequential) n = ((n + 9) / 10) * 100 + (n - 1) % 10 + 1;
            if (custom && ch == 2) n = 1025;
            if (custom && ch == 4) n = 9999;
            assert(get_room(ch) == n && !expected[n]);
            expected[n] = ch;
        }
        for (unsigned n = 0; n < 10000; ++n) {
            Event e;
            command(CMD_DIAL, n / 1000, n / 100 % 10, n / 10 % 10, n % 10);
            if (expected[n]) {
                assert(reply[0] == CMD_ACK && reply[1] == 0);
                assert(msg_event_get(&e) == 1 && e.type == EVENT_TYPE_CALL && e.arg1 == expected[n]);
            } else {
                assert(!reply[0]);
            }
            assert(!EventQueueCont);
        }
    }
}

static void test_monitor_response(void)
{
    // The last monitor may end between the query and either delayed reply.
    for (int sent = 0; sent <= 2; ++sent) {
        memset(page, 0xff, sizeof page);
        boot(2);
        P25 = 0;
        home_monitor_sent[HOME_INDEX_1] = true;
        Intercom.monitor_status = MONITOR_BUSY;
        monitor_response = NULL;
        command(CMD_READ_MONITOR_STATUS, 0, 0, 0, 0);
        for (int i = 0; i < sent; ++i) {
            void (*pending)(void) = monitor_response;
            monitor_response = NULL;
            assert(pending);
            pending();
            assert(reply[0] == CMD_SEND_MONITOR_STATUS && reply[1] == 1);
            reply[0] = 0;
        }
        P25 = 1;
        home_monitor_end_check();
        Event e;
        assert(msg_event_get(&e) == 1 && e.type == EVENT_TYPE_MONITOR_END);
        msg_event_process(&e);
        assert(reply[0] == CMD_MONITOR_END);
        command(CMD_ACK, 1, 0, 0, 0);
        assert(Intercom.monitor_status == MONITOR_IDLE);
        if (monitor_response) {
            void (*pending)(void) = monitor_response;
            monitor_response = NULL;
            pending();
            assert(!reply[0] && !monitor_response);
        }
    }
    puts("PASS: no delayed busy report after last monitor ends");
}

int main(void)
{
    test_monitor_response();
    test_all_addresses();
    test_upgrade();
    test_switches();
    for (int seq = 0; seq <= 1; ++seq)
        for (int custom = 0; custom <= 1; ++custom)
            test_dial_range(seq, custom);
    memset(page, 0xff, sizeof page);
    boot(2);
    P23 = 0;
    set_room(1, 111);
    set_room(4, 200);
    check_room(1, 111);
    check_room(4, 200);
    command(CMD_DIAL, 0, 1, 0, 11); // Invalid digit must not alias 111.
    assert(!reply[0] && !EventQueueCont);
    puts("PASS: 5120000 exact room matches/non-matches, including mixed four-digit overrides");
    puts("PASS: brancher DIP 0..127, read/dial, reboot, migration, debounce and address changes");
    return 0;
}
