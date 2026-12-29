#include "brancher_host.h"

/* Fast exhaustive tests: inject logical requests and control callback delivery.
 * test_brancher_runtime.c drives the real ISR, decoder, event queue and timers. */
static u8 request_cmd, args[4], reply[5];
static unsigned sent[256];
uint32_t cpu_count;
volatile u8 monitor_tick_10ms;
u16 timer_now_ms(void) { return (u16)cpu_count; }
void DelayXms(u16 ms) { assert(ms == 10); }

static void (*monitor_response)(void), (*retry_timer)(void);
void set_timer(u8 id, u16 interval, void (*func)(void))
{
    if (id == TIMER3) {
        assert(interval >= 1 && interval <= 70);
        monitor_response = func;
    } else if (id == TIMER2) {
        assert(interval == TID_800mSEC);
        retry_timer = func;
    }
}
void kill_timer(u8 id)
{
    if (id == TIMER2) retry_timer = NULL;
    if (id == TIMER3) monitor_response = NULL;
}
void sys_timer_check(void)
{
    if (++cpu_count % 10 == 0) ++monitor_tick_10ms;
}
void sys_timer_process(enum SetTimerID id, u16 generation) {}
static char take_request(u8 *cmd, u8 *a, u8 *b, u8 *c, u8 *d)
{
    if (!request_cmd) return -1;
    *cmd = request_cmd;
    request_cmd = 0;
    *a = args[0]; *b = args[1]; *c = args[2]; *d = args[3];
    return 1;
}
static void record_reply(u8 cmd, u8 a, u8 b, u8 c, u8 d)
{
    reply[0] = cmd; reply[1] = a; reply[2] = b; reply[3] = c; reply[4] = d;
    ++sent[cmd];
    if (cmd == CMD_MONITOR_START || cmd == CMD_MONITOR_LEAVE || cmd == CMD_MONITOR_END) {
        u8 fields[5];
        UART_CLASS previous = UartClass;
        UartClass = (UART_CLASS){0};
        send_can_cmd_encode(cmd, a, b, c, d);
        assert(UartClass.tx_in_index == 10 && TxBuf[0] == CMD_START && TxBuf[1] == 7 &&
               TxBuf[7] == (u8)(7 + cmd + a + b + c + d) && TxBuf[8] == CMD_END && TxBuf[9] == 9);
        for (unsigned i = 0; i < 10; ++i) post_uart_rx_buf(TxBuf[i]);
        assert(receive_can_cmd_decode(fields, fields+1, fields+2, fields+3, fields+4) == 1);
        assert(!memcmp(fields, reply, sizeof reply) && UartClass.rx_out_index == 9);
        UartClass = previous;
    }
}
#define receive_can_cmd_decode take_request
#define send_can_cmd_encode record_reply
#include "events.inc"
#undef receive_can_cmd_decode
#undef send_can_cmd_encode

static void command(u8 cmd, u8 a, u8 b, u8 c, u8 d)
{
    memset(reply, 0, sizeof reply);
    request_cmd = cmd;
    args[0] = a; args[1] = b; args[2] = c; args[3] = d;
    sys_event_check();
    assert(!request_cmd && protection == 0x78);
}
static void poll_ms(unsigned n)
{
    while (n--) sys_event_check();
    assert(protection == 0x78);
}
static void power_on_mode(u8 addr, u8 sequential)
{
    memset(&UserData, 0, sizeof UserData);
    memset(&Intercom, 0, sizeof Intercom);
    erases = writes = 0;
    cpu_count = 1;
    P01 = P12 = P25 = P26 = P27 = P32 = 1;
    UartClass = (UART_CLASS){0};
    memset(homes, 0, sizeof homes);
    memset(sent, 0, sizeof sent);
    memset(reply, 0, sizeof reply);
    home_sample = home_working = home_announced = home_leaving = home_rejoined = 0;
    guard_ticks = monitor_tick_10ms = report_channel = 0;
    EventQueueCont = EventQueueIndex = 0;
    monitor_response = retry_timer = NULL;
    paused_monitor = MONITOR_IDLE;
    debounce_flag = 0;
    P23 = sequential;
    dip(addr);
    user_data_init();
}
static void boot_mode(u8 addr, u8 sequential)
{
    power_on_mode(addr, sequential);
    poll_ms(150);
    assert(base_address == addr);
}
static void boot(u8 addr) { boot_mode(addr, 1); }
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
        u16 floor[4];
        for (unsigned i = 0; i < 4; ++i) {
            unsigned n = addr * 4 + i;
            floor[i] = (n / 10 + 1) * 100 + n % 10 + 1;
        }
        memset(page, 0xff, sizeof page);
        boot(addr);
        check_four(NULL);
        assert(erases == 1 && page[0x20] == addr);
        for (unsigned i = 0; i < 4; ++i) set_room(i + 1, rooms[i]);
        check_four(rooms);
        assert(erases == 5);
        boot(addr);
        check_four(rooms);
        assert(!erases && !writes);
        // Live SW8 change resets all four ports, but not the bus address.
        P23 = 0;
        poll_ms(150);
        assert(dip_switch_value == addr && base_address == addr);
        check_four(floor);
        assert(erases == 1 && page[0x20] == addr);
        for (unsigned i = 0; i < 4; ++i) set_room(i + 1, rooms[i]);
        boot_mode(addr, 0);
        check_four(rooms);
        assert(!erases && !writes);
        boot(addr); // Change SW8 while powered off.
        check_four(NULL);
        assert(erases == 1 && page[0x20] == addr);
        boot(addr);
        check_four(NULL);
        assert(!erases && !writes);
    }
    puts("PASS: 128 addresses, both modes: retain on restart, reset on live/offline SW8 change");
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
        assert(erases == 0 && writes == 8 && page[0x20] == addr);
        boot(addr);
        check_four(rooms);
        assert(!erases && !writes);

        // The Dec 18 firmware has the address record but no mode record.
        memset(page + 0x24, 0xff, 4);
        boot_mode(addr, 0);
        check_four(rooms);
        assert(!erases && writes == 4 && !memcmp(legacy, page, sizeof legacy));
        boot_mode(addr, 0);
        check_four(rooms);
        assert(!erases && !writes);
        boot(addr);
        check_four(NULL);
        assert(erases == 1);
        for (unsigned i = 0; i < 4; ++i) set_room(i + 1, rooms[i]);
    }

    // Corrupt address or incomplete migration must not clear valid legacy rooms.
    for (unsigned i = 0; i < 8; ++i) {
        page[0x20 + i] ^= 1;
        boot(2);
        check_four(rooms);
        assert(erases == 1 && page[0x20] == 2);
        boot(2);
        assert(!erases && !writes);
    }
    memset(page + 0x24, 0xff, 4);
    boot(1); // Known address changed during v1 -> new firmware upgrade.
    check_four(NULL);
    assert(erases == 1 && page[0x20] == 1);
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
    power_on_mode(0, 1);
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

    P23 = 0;
    poll_ms(70);
    check_four(mixed); // Do not expose the raw switch during debounce.
    P23 = 1;
    dip(1); poll_ms(80);
    dip(2); poll_ms(150);
    check_four(mixed);
    assert(!erases && !writes);

    set_room(2, 109);
    P23 = 0;
    poll_ms(150);
    check_four((u16[]){109, 110, 201, 202}); // M2 must not alias the new M1.
    assert(erases == 2 && base_address == 2);
    set_room(3, 66);
    P23 = 1;
    poll_ms(150);
    check_four(NULL);
    assert(erases == 4 && base_address == 2);
    set_room(4, 4021);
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

static void test_write_verify(void)
{
    memset(page, 0xff, sizeof page);
    boot(2);
    set_room(1, 9);
    assert(erases == 1); // Explicitly writing the effective default is a no-op.
    for (unsigned i = 0; i < 4; ++i) set_room(i + 1, rooms[i]);
    unsigned attempts = erases;
    set_room(1, 99);
    assert(erases == attempts);
    command(CMD_SET_HOME_ID, 0, 0, 20, 2);
    assert(!reply[0]);
    command(CMD_SET_HOME_ID, 1, 0, 0, 2);
    assert(!reply[0]);
    command(CMD_SET_HOME_ID, 1, 0x27, 0x10, 2);
    assert(!reply[0] && erases == attempts);

    fail_erase = 1;
    command(CMD_SET_HOME_ID, 1, 0, 97, 2);
    assert(!reply[0]);
    check_four(rooms);
    fail_erase = 0;
    boot(2);
    check_four(rooms);

    // One missed byte anywhere (including a different room and final marker)
    // must suppress AA 00, restore RAM and attempt a bounded page recovery.
    const u8 offsets[] = {3, 0x15, 0x20, 0x24, 0x16};
    for (unsigned i = 0; i < sizeof offsets; ++i) {
        fail_offset = offsets[i];
        command(CMD_SET_HOME_ID, 1, 0, 97, 2);
        assert(fail_offset == -1 && !reply[0] && erases <= 2);
        check_four(rooms);
        boot(2);
        check_four(rooms);
    }
    write_budget = 20;
    command(CMD_SET_HOME_ID, 1, 0, 97, 2);
    assert(!reply[0]);
    check_four(rooms);
    attempts = erases;
    poll_ms(5000);
    assert(erases == attempts && erases <= 2);
    write_budget = -1;
    set_room(1, 99); // Same RAM, but not the same Flash.
    assert(erases == attempts + 1);
    boot(2);
    check_four(rooms);
    set_room(1, 97);
    boot(2);
    check_four((u16[]){97, 96, 98, 93});
    puts("PASS: IAP verification, failed erase, interrupted writes, no false ACK or erase loop");
}

static void test_mode_record_failures(void)
{
    memset(page, 0xff, sizeof page);
    boot(2);
    for (unsigned i = 0; i < 4; ++i) set_room(i + 1, rooms[i]);
    memset(page + 0x24, 0xff, 4);
    fail_offset = 0x24; // a single missed byte when appending the new mode
    boot(2);
    check_four(rooms);
    assert(!erases && page[0x24] == 1 && page[0x27] == 0x4d);
    boot_mode(2, 0);
    check_four((u16[]){109, 110, 201, 202});

    set_room(4, 93);
    fail_offset = 0x26;
    P23 = 1;
    poll_ms(150);
    check_four(NULL);
    assert(erases == 4 && page[0x24] == 1 && page[0x26] == 1);
    boot(2);
    check_four(NULL);
    assert(!erases && !writes);

    fail_erase = 1;
    P23 = 0;
    poll_ms(5000);
    assert(erases == 2 && !writes); // permanent error: no erase loop
    fail_erase = 0;
    boot_mode(2, 0);
    check_four((u16[]){109, 110, 201, 202});
    assert(erases == 1);
    puts("PASS: SW8 migration and reset write failures, bounded retries");
}

// Independent truth table: 128 addresses x 10000 inputs x two modes x two configurations.
static void test_dial_range(int sequential, int custom)
{
    for (unsigned addr = 0; addr < 128; ++addr) {
        u8 expected[10000] = {0};
        memset(page, 0xff, sizeof page);
        boot_mode(addr, sequential);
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

static void process(EVENT_TYPE type, int ch)
{
    Event e;
    assert(msg_event_get(&e) == 1 && e.type == type && e.arg1 == ch);
    msg_event_process(&e);
}

static void expect_report(u8 cmd, u8 addr, u8 ch, u8 seq, u16 room)
{
    assert(reply[0] == cmd && reply[1] == addr && reply[2] == (seq << 2) + ch - 1);
    assert(reply[3] == room / 100 && reply[4] == room % 100);
}

static void start_port(u8 ch, u8 seq, u16 room)
{
    process(EVENT_TYPE_MONITOR_START, ch);
    expect_report(CMD_MONITOR_START, base_address, ch, seq, room);
    assert(Intercom.monitor_status == MONITOR_START_WAIT_ACK && retry_timer == intercom_wait_ack);
    command(CMD_ACK, 1, 0, 0, 0);
    assert(Intercom.monitor_status == MONITOR_BUSY && !retry_timer && !Intercom.send_count);
    intercom_wait_ack(); /* stale timeout event queued before AA 01 */
    assert(!retry_timer && !reply[0]);
}

static void test_monitor_response(void)
{
    // The last monitor may end between the query and either delayed reply.
    for (int sent = 0; sent <= 2; ++sent) {
        memset(page, 0xff, sizeof page);
        boot(2);
        P25 = 0;
        poll_ms(170);
        start_port(1, 1, 9);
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
        poll_ms(170);
        process(EVENT_TYPE_MONITOR_END, 1);
        expect_report(CMD_MONITOR_END, 2, 1, 1, 9);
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

static void test_monitor_ports(void)
{
    memset(page, 0xff, sizeof page);
    boot(2);
    for (unsigned i = 0; i < 4; ++i) set_room(i + 1, rooms[i]);
    poll_ms(600);
    P25 = 0;
    poll_ms(90);
    P25 = 1;
    poll_ms(200);
    assert(!EventQueueCont && !sent[CMD_MONITOR_START]);
    monitor_tick_10ms = 248; // debounce crosses the 8-bit timer wrap
    P25 = P26 = P27 = 0;
    poll_ms(170);
    assert(EventQueueCont == 1);
    process(EVENT_TYPE_MONITOR_START, 1);
    expect_report(CMD_MONITOR_START, 2, 1, 1, 99);
    command(CMD_ACK, 0, 0, 0, 0);
    poll_ms(100);
    assert(!EventQueueCont && Intercom.monitor_status == MONITOR_START_WAIT_ACK);
    intercom_wait_ack();
    expect_report(CMD_MONITOR_START, 2, 1, 1, 99);
    command(CMD_ACK, 1, 0, 0, 0);
    start_port(2, 1, 96);
    start_port(3, 1, 98);
    assert(sent[CMD_MONITOR_START] == 4 && !EventQueueCont);

    P27 = 1;
    poll_ms(90);
    P27 = 0;
    poll_ms(600);
    assert(!home_leaving && !sent[CMD_MONITOR_LEAVE]);
    P27 = 1;
    P12 = 0;
    poll_ms(400);
    P12 = 1;
    UartClass.tx_falg = 1;
    poll_ms(200);
    UartClass.tx_falg = 0;
    UartClass.rx_in_index = 1;
    poll_ms(200);
    assert(!sent[CMD_MONITOR_LEAVE]);
    UartClass.rx_out_index = 1;
    poll_ms(600);
    expect_report(CMD_MONITOR_LEAVE, 2, 3, 1, 98);
    assert(sent[CMD_MONITOR_LEAVE] == 1 && Intercom.monitor_status == MONITOR_BUSY);
    assert(!sent[CMD_MONITOR_END] && !EventQueueCont);
    uint32_t last = last_heartbeat_cpu_count;
    command(CMD_MONITOR_LEAVE, 5, 4, 0, 21);
    assert(!reply[0] && last_heartbeat_cpu_count == last);
    P25 = 1;
    poll_ms(650);
    expect_report(CMD_MONITOR_LEAVE, 2, 1, 1, 99);
    poll_ms(1000);
    assert(sent[CMD_MONITOR_LEAVE] == 2 && !sent[CMD_MONITOR_END]);
    P26 = 1;
    poll_ms(170);
    process(EVENT_TYPE_MONITOR_END, 2);
    expect_report(CMD_MONITOR_END, 2, 2, 1, 96);
    intercom_wait_ack();
    expect_report(CMD_MONITOR_END, 2, 2, 1, 96);
    command(CMD_ACK, 1, 0, 0, 0);
    command(CMD_READ_MONITOR_STATUS, 0, 0, 0, 0);
    poll_ms(2400);
    assert(sent[CMD_MONITOR_LEAVE] == 2 && !EventQueueCont && !monitor_response);
    puts("PASS: actual MCU codec, stable pin edges, queued B4s, custom identities, retries and BB bus idle");
}

static void test_monitor_backoff(void)
{
    memset(page, 0xff, sizeof page);
    boot(2);
    P25 = P26 = P27 = P32 = 0;
    poll_ms(170);
    for (unsigned ch = 1; ch <= 4; ++ch) start_port(ch, 1, 8 + ch);
    P26 = 1;
    poll_ms(170);
    unsigned left = home_leaving;
    assert(left && get_room(3) == 11);
    poll_ms(490);
    assert(!sent[CMD_MONITOR_LEAVE]);
    P26 = 0;
    command(CMD_READ_HOME_ID, 1, 2, 0, 0);
    poll_ms(200);
    start_port(2, 2, 10); // rejoin cancels any unsent departure
    poll_ms(1000);
    assert(!home_leaving && !sent[CMD_MONITOR_LEAVE]);
    P27 = 1;
    poll_ms(170);
    command(CMD_READ_MONITOR_STATUS, 0, 0, 0, 0);
    assert(monitor_response);
    poll_ms(600);
    command(CMD_DIAL, 0, 0, 1, 2);
    assert(reply[0] == CMD_ACK && reply[1] == 0);
    process(EVENT_TYPE_CALL, 4);
    poll_ms(450);
    assert(!sent[CMD_MONITOR_LEAVE]);
    poll_ms(500);
    expect_report(CMD_MONITOR_LEAVE, 2, 3, 1, 11);
    assert(sent[CMD_MONITOR_LEAVE] == 1);

    P32 = 1;
    P01 = 0;
    poll_ms(100);
    unlock_debounce_timeout();
    assert(!EventQueueCont && reply[0] == CMD_UNLOCK_START);
    command(CMD_ACK, 1, 0, 0, 0);
    assert(Intercom.unlock_status == UNLOCK_BUSY);
    poll_ms(2300); // expire rather than retransmit a low priority BB
    assert(!home_leaving && sent[CMD_MONITOR_LEAVE] == 1);
    P01 = 1;
    poll_ms(1);
    assert(!EventQueueCont && reply[0] == CMD_UNLOCK_END);
    command(CMD_ACK, 1, 0, 0, 0);
    assert(Intercom.unlock_status == UNLOCK_IDLE);
    P25 = P26 = 1;
    poll_ms(170);
    process(EVENT_TYPE_MONITOR_END, 1);
    command(CMD_ACK, 1, 0, 0, 0);
    poll_ms(2500);
    assert(!EventQueueCont && sent[CMD_MONITOR_END] == 1 && sent[CMD_MONITOR_LEAVE] == 1);
    puts("PASS: BB cancellation, B8/read/dial/unlock priority, expiry and coalesced board idle");
}

static void test_monitor_identity(void)
{
    memset(page, 0xff, sizeof page);
    boot_mode(127, 0); // floor numbering: index 512 -> room 5202
    homes[4].sequence = 61;
    P32 = 0;
    poll_ms(170);
    process(EVENT_TYPE_MONITOR_START, 4);
    expect_report(CMD_MONITOR_START, 127, 4, 62, 5202);
    command(CMD_READ_MONITOR_STATUS, 0, 0, 0, 0);
    assert(monitor_response && retry_timer);
    monitor_response(); /* Another board went idle while our start ACK was missing. */
    assert(reply[0] == CMD_SEND_MONITOR_STATUS && reply[1] == 1 && Intercom.send_count == 3);
    P23 = 1;
    for (int i = 0; i < 4; ++i) {
        poll_ms(800);
        intercom_wait_ack();
        expect_report(CMD_MONITOR_START, 127, 4, 62, 5202);
    }
    assert(Intercom.monitor_status == MONITOR_BUSY && sent[CMD_MONITOR_START] == 4);
    P32 = 1;
    poll_ms(170);
    process(EVENT_TYPE_MONITOR_END, 4);
    expect_report(CMD_MONITOR_END, 127, 4, 62, 5202);
    command(CMD_ACK, 1, 0, 0, 0);
    P32 = 0;
    poll_ms(170);
    start_port(4, 0, 512);
    P32 = 1;
    P25 = 0;
    poll_ms(80);
    P25 = 1;
    poll_ms(95);
    process(EVENT_TYPE_MONITOR_END, 4);
    expect_report(CMD_MONITOR_END, 127, 4, 0, 512);
    assert(!sent[CMD_MONITOR_LEAVE] && erases == 2);
    puts("PASS: floor address, pin handover, original room across SW8 changes, lost ACK and sequence 62 -> 0");
}

static void test_monitor_bus(void)
{
    unsigned slots[64] = {0}, used = 0;
    for (unsigned address = 0; address < 128; ++address) {
        memset(page, 0xff, sizeof page);
        boot(address);
        command(CMD_HEARTBEAT, 0, 0, 0, 0);
        command(CMD_MONITOR_START, 127, 4, 1, 23);
        command(CMD_MONITOR_LEAVE, 127, 4, 1, 23);
        command(CMD_MONITOR_END, 127, 5, 1, 24);
        command(CMD_READ_MONITOR_STATUS, 0, 0, 0, 0);
        poll_ms(1200);
        assert(!monitor_response && !EventQueueCont);
        for (unsigned cmd = 0; cmd < 256; ++cmd) assert(!sent[cmd]);

        P25 = P26 = 0;
        poll_ms(170);
        start_port(1, 1, address * 4 + 1);
        start_port(2, 1, address * 4 + 2);
        P26 = 1;
        poll_ms(170);
        assert(home_leaving);
        u8 start = homes[2].left_at;
        while (!sent[CMD_MONITOR_LEAVE] && (u8)(monitor_tick_10ms - start) < 55)
            poll_ms(1);
        unsigned delay = (u8)(monitor_tick_10ms - start);
        assert(delay >= 4 && delay <= 49 && sent[CMD_MONITOR_LEAVE] == 1);
        if (slots[delay]++ == 0) ++used;
        expect_report(CMD_MONITOR_LEAVE, address, 2, 1, address * 4 + 2);
    }
    assert(used >= 20);
    puts("PASS: 128 simulated DIP addresses: idle boards silent, single BB staggered across 20+ slots");
}

int main(void)
{
    test_monitor_response();
    test_monitor_ports();
    test_monitor_backoff();
    test_monitor_identity();
    test_monitor_bus();
    test_all_addresses();
    test_upgrade();
    test_switches();
    test_write_verify();
    test_mode_record_failures();
    for (int seq = 0; seq <= 1; ++seq)
        for (int custom = 0; custom <= 1; ++custom)
            test_dial_range(seq, custom);
    memset(page, 0xff, sizeof page);
    boot_mode(2, 0);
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
