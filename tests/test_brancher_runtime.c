/* Real brancher main-loop steps, UART interrupts, software timers and GPIO events.
 * Simulated time includes the two 10 ms waits in the production decoder. */
#include "brancher_host.h"
#include "timer.inc"
#include "events.inc"

static unsigned elapsed, sent[256], first[256], last[256];
static u8 frame[10];
static const u8 *arriving;
static unsigned remaining;
static void byte_in(u8 b);

void DelayXms(u16 ms)
{
    assert(ms == 10);
    while (ms--) {
        ++elapsed;
        TIMER0_Int();
        if (remaining && !(ms & 1)) { byte_in(*arriving++); --remaining; }
    }
}

static void flush_tx(void)
{
    unsigned n = 0, total = 0;
    while (TI1) {
        INT_UART1();
        if (!UartClass.tx_falg) break;
        assert(++total < UART1_TX_BUFF_SIZE && n < sizeof frame);
        frame[n++] = S1BUF;
        TI1 = 1;
        if (n < 3 || n != 3u + frame[1]) continue;
        u8 checksum = 0, cmd = frame[2];
        for (unsigned i = 1; i < n - 3; ++i) checksum += frame[i];
        assert(frame[0] == CMD_START && frame[n - 3] == checksum);
        assert(frame[n - 2] == CMD_END && frame[n - 1] == n - 1);
        if (!sent[cmd]++) first[cmd] = elapsed;
        last[cmd] = elapsed;
        n = 0;
    }
    assert(!n && !UartClass.tx_falg && UartClass.tx_in_index == UartClass.tx_out_index);
}

static void cycle(void)
{
    Event ev;
    sys_event_check();
    if (msg_event_get(&ev) == 1) msg_event_process(&ev);
    assert(!((Intercom.monitor_status == MONITOR_START_WAIT_ACK ||
              Intercom.monitor_status == MONITOR_END_WAIT_ACK) &&
             (Intercom.unlock_status == UNLOCK_START_WAIT_ACK ||
              Intercom.unlock_status == UNLOCK_END_WAIT_ACK)));
    flush_tx();
}
static void run_ms(unsigned n)
{
    while (n--) { ++elapsed; TIMER0_Int(); cycle(); cycle(); }
    assert(protection == 0x78 && EA && ET0);
}
static void byte_in(u8 b)
{
    S1BUF = b;
    RI1 = 1;
    INT_UART1();
    assert(!RI1);
}
static void queue_frame(u8 cmd, unsigned n, u8 a, u8 b, u8 c, u8 d)
{
    const u8 args[] = {a, b, c, d};
    u8 len = 3 + n, check = cmd + len;
    byte_in(CMD_START); byte_in(len); byte_in(cmd);
    for (unsigned i = 0; i < n; ++i) { byte_in(args[i]); check += args[i]; }
    byte_in(check); byte_in(CMD_END);
}
static void receive(u8 cmd, unsigned n, u8 a, u8 b, u8 c, u8 d)
{
    queue_frame(cmd, n, a, b, c, d);
    cycle(); cycle();
    assert(UartClass.rx_in_index == UartClass.rx_out_index);
}
static void ack(void) { receive(CMD_ACK, 1, 1, 0, 0, 0); }
static void query(void) { receive(CMD_READ_MONITOR_STATUS, 0, 0, 0, 0, 0); }
static void monitor(void)
{
    P25 = 0; run_ms(170);
    assert(Intercom.monitor_status == MONITOR_START_WAIT_ACK);
    ack();
    assert(Intercom.monitor_status == MONITOR_BUSY);
}

static unsigned fired;
static void fire(void) { ++fired; }
static void stale(void) { assert(0 && "stale timer callback"); }
static void test_timer(void)
{
    Event ev, old;
    for (unsigned i = 0; i < TIMER_TOTAL; ++i) set_timer(i, 1, stale);
    set_timer_init();
    run_ms(30);
    set_timer(TIMER1, TID_100mSEC, fire);
    unsigned before = cpu_count;
    receive(CMD_HEARTBEAT, 0, 0, 0, 0, 0);
    assert(cpu_count - before == 20);
    run_ms(79);
    assert(!fired);
    run_ms(1);
    assert(fired == 1);

    set_timer(TIMER2, 1, stale);
    DelayXms(10); sys_timer_check();
    assert(msg_event_get(&old) == 1);
    kill_timer(TIMER2);
    msg_event_process(&old);
    set_timer(TIMER2, 1, fire);
    DelayXms(10); sys_timer_check();
    msg_event_process(&old);
    assert(fired == 1);
    assert(msg_event_get(&ev) == 1);
    msg_event_process(&ev);
    msg_event_process(&ev);
    assert(fired == 2);

    // Queue pressure cannot permanently lose the only RING/lock timeout.
    ev = (Event){0};
    for (int i = 0; i < EVENT_QUEUE_MAX; ++i) assert(msg_event_post(&ev) == 0);
    set_timer(TIMER1, 1, fire);
    DelayXms(10); sys_timer_check();
    run_ms(100);
    assert(fired == 3);
    run_ms(65200);
    set_timer(TIMER1, 100, fire);
    run_ms(999);
    assert(fired == 3);
    run_ms(1);
    assert(fired == 4);
}

static void test_unlock(void)
{
    P01 = 0; run_ms(75); P01 = 1; run_ms(75);
    assert(!sent[CMD_UNLOCK_START] && !sent[CMD_UNLOCK_END]);
    P01 = 0; run_ms(110);
    assert(sent[CMD_UNLOCK_START] == 1);
    P01 = 1; run_ms(2); // Release before the first AA. Never repeat B2 after release.
    assert(sent[CMD_UNLOCK_END] == 1);
    run_ms(3300);
    assert(Intercom.unlock_status == UNLOCK_IDLE && sent[CMD_UNLOCK_START] == 1);
    assert(sent[CMD_UNLOCK_END] == 4);

    P01 = 0; run_ms(3600);
    assert(sent[CMD_UNLOCK_START] == 5); // Held, all start ACKs lost, no new grant.
    P01 = 1; run_ms(2);
    assert(sent[CMD_UNLOCK_END] == 5);
    ack();
    P01 = 0; run_ms(110); ack();
    assert(sent[CMD_UNLOCK_START] == 6 && Intercom.unlock_status == UNLOCK_BUSY);
    P01 = 1; run_ms(1); ack();
    assert(Intercom.unlock_status == UNLOCK_IDLE && sent[CMD_UNLOCK_END] == 6);

    // A queued 100 ms confirmation must not outlive the physical low.
    P01 = 0; cycle();
    for (int i = 0; i < 10; ++i) DelayXms(10);
    sys_timer_check();
    assert(EventQueueCont == 1);
    P01 = 1; cycle();
    assert(sent[CMD_UNLOCK_START] == 6 && sent[CMD_UNLOCK_END] == 6);

    // B3 must not wait behind or get dropped by a full foreground queue.
    P01 = 0; run_ms(110);
    Event ev = {0};
    for (int i = 0; i < EVENT_QUEUE_MAX; ++i) assert(!msg_event_post(&ev));
    P01 = 1; cycle();
    assert(sent[CMD_UNLOCK_START] == 7 && sent[CMD_UNLOCK_END] == 7);
    run_ms(100); ack();
    assert(Intercom.unlock_status == UNLOCK_IDLE && !EventQueueCont);
}

static void test_arbitration(void)
{
    P25 = 0; run_ms(170);
    assert(sent[CMD_MONITOR_START] == 1);
    u8 identity[4];
    memcpy(identity, frame + 3, sizeof identity);
    P01 = 0; run_ms(120);
    assert(sent[CMD_UNLOCK_START] == 1);
    ack();
    assert(Intercom.unlock_status == UNLOCK_BUSY && sent[CMD_MONITOR_START] == 1);
    P01 = 1; run_ms(1);
    assert(sent[CMD_UNLOCK_END] == 1);
    ack(); run_ms(1000);
    assert(sent[CMD_MONITOR_START] == 2 && !memcmp(identity, frame + 3, sizeof identity));
    ack();
    assert(Intercom.monitor_status == MONITOR_BUSY);

    P01 = 0; run_ms(110);
    P26 = 0; run_ms(200);
    assert(sent[CMD_MONITOR_START] == 2); // New monitor waits behind B2.
    ack(); run_ms(10);
    P01 = 1; run_ms(2); // B3 wins even when M2 is waiting for its B4 ACK.
    assert(sent[CMD_UNLOCK_END] == 2);
    P26 = 1; run_ms(200);
    ack(); run_ms(1600);
    assert(sent[CMD_MONITOR_LEAVE] == 1 && !sent[CMD_MONITOR_END]);
    P25 = 1; run_ms(170);
    assert(sent[CMD_MONITOR_END] == 1);
    P01 = 0; run_ms(110); ack();
    P01 = 1; run_ms(2); ack(); run_ms(1000);
    assert(sent[CMD_MONITOR_END] == 2 && !memcmp(identity, frame + 3, sizeof identity));
    ack();
    assert(Intercom.monitor_status == MONITOR_IDLE);

    // One monitor retry already used. Neither a stray AA before resumption
    // nor a new unlock may clear or replenish the remaining two retries.
    unsigned n = sent[CMD_MONITOR_START];
    P25 = 0; run_ms(1000);
    assert(sent[CMD_MONITOR_START] == n + 2);
    P01 = 0; run_ms(110); ack();
    P01 = 1; run_ms(2); ack(); ack();
    run_ms(2500);
    assert(sent[CMD_MONITOR_START] == n + 4 && Intercom.monitor_status == MONITOR_BUSY);

    P26 = 0; run_ms(170);
    P01 = 0; run_ms(110);
    P01 = P26 = 1; run_ms(900); // Cancel paused B4, not the active B3 timer.
    assert(sent[CMD_UNLOCK_END] == 6 && Intercom.unlock_status == UNLOCK_END_WAIT_ACK);
    ack(); run_ms(1000);
    assert(sent[CMD_MONITOR_START] == n + 5 && sent[CMD_MONITOR_LEAVE] == 2);
}

static void test_exit(void)
{
    P25 = 0; run_ms(170);
    P25 = 1; run_ms(170);
    assert(sent[CMD_MONITOR_START] == 1 && sent[CMD_MONITOR_END] == 1);
    assert(first[CMD_MONITOR_END] - first[CMD_MONITOR_START] < 300);
    ack(); run_ms(3300);
    assert(sent[CMD_MONITOR_START] == 1 && sent[CMD_MONITOR_END] == 1);
    monitor();
    P26 = 0; run_ms(170);
    P26 = 1; run_ms(1000);
    assert(sent[CMD_MONITOR_START] == 3 && sent[CMD_MONITOR_LEAVE] == 1);
    assert(Intercom.monitor_status == MONITOR_BUSY);
    assert(frame[2] == CMD_MONITOR_LEAVE && frame[4] == 5 && frame[6] == 10);

    // The last port can leave, rejoin and leave again while B3 owns TIMER2.
    // If no fresh B4 went out, the hall still needs B5 for the original token.
    P01 = 0; run_ms(110); P01 = 1; run_ms(1);
    P25 = 1; run_ms(170);
    P25 = 0; run_ms(170);
    P25 = 1; run_ms(170);
    ack();
    assert(sent[CMD_MONITOR_START] == 3 && sent[CMD_MONITOR_END] == 2);
    assert(frame[2] == CMD_MONITOR_END && frame[4] == 8 && frame[6] == 9);
    ack();
    monitor();
    P01 = 0; run_ms(110); P01 = 1; run_ms(1);
    P25 = 1; run_ms(170);
    P25 = 0; run_ms(170);
    ack();
    assert(sent[CMD_MONITOR_START] == 5 && frame[4] == 16); // fresh B4 for stable rejoin
    ack();
    P25 = 1; run_ms(170);
    assert(sent[CMD_MONITOR_END] == 3 && frame[4] == 16);
}

static void test_query(void)
{
    monitor();
    P25 = 1; run_ms(15); query(); run_ms(5); P25 = 0; run_ms(750);
    assert(sent[CMD_SEND_MONITOR_STATUS] == 2 && !sent[CMD_MONITOR_END]);
    cpu_count = 2; // address 2: first slot +20 ms, while the pin is high.
    query(); run_ms(10); P25 = 1; run_ms(55);
    assert(sent[CMD_SEND_MONITOR_STATUS] == 2);
    P25 = 0; run_ms(700);
    assert(sent[CMD_SEND_MONITOR_STATUS] == 4 && !sent[CMD_MONITOR_END]);
    unsigned answered = sent[CMD_SEND_MONITOR_STATUS];
    P25 = 1; run_ms(15); query(); run_ms(800);
    assert(sent[CMD_SEND_MONITOR_STATUS] == answered && sent[CMD_MONITOR_END] == 1);
    ack();
    monitor();
    // Same tick on all boards: use the address in BOTH slots; overlapping first
    // slots must not also produce overlapping second slots.
    unsigned seen[80][80] = {{0}}, starts[80] = {0}, slots = 0;
    for (unsigned a = 0; a < 128; ++a) {
        dip(a); run_ms(150);
        cpu_count = 1234;
        sent[CMD_SEND_MONITOR_STATUS] = 0;
        unsigned start = elapsed;
        query(); run_ms(760);
        unsigned t1 = first[CMD_SEND_MONITOR_STATUS] - start;
        unsigned t2 = last[CMD_SEND_MONITOR_STATUS] - start;
        assert(sent[CMD_SEND_MONITOR_STATUS] == 2 && t1 >= 20 && t2 > t1 + 10 && t2 <= 740);
        assert(!seen[t1/10][t2/10]++);
        if (!starts[t1/10]++) ++slots;
    }
    assert(slots >= 12);
    // A callback blocked by the main loop must not revive an expired query.
    query();
    answered = sent[CMD_SEND_MONITOR_STATUS];
    for (int i = 0; i < 85; ++i) DelayXms(10);
    run_ms(100);
    assert(sent[CMD_SEND_MONITOR_STATUS] == answered);
    query();
    for (int i = 0; i < 265; ++i) DelayXms(10); // wrap of the 8-bit debounce clock
    run_ms(100);
    assert(sent[CMD_SEND_MONITOR_STATUS] == answered);
}

static void test_heartbeat(void)
{
    receive(CMD_HEARTBEAT, 0, 0, 0, 0, 0);
    run_ms(4900);
    assert(brancher_link_online && !P11);
    run_ms(110);
    assert(!brancher_link_online);
    u8 led = P11;
    run_ms(500);
    assert(P11 != led);
    for (unsigned cmd = CMD_UNLOCK_START; cmd <= CMD_MONITOR_LEAVE; ++cmd) {
        if (cmd == CMD_READ_HOME_ID || cmd == CMD_READ_MONITOR_STATUS || cmd == CMD_HEARTBEAT) continue;
        receive(cmd, cmd == CMD_SEND_MONITOR_STATUS ? 1 : 4, 1, 2, 3, 4);
        assert(!brancher_link_online);
    }
    receive(CMD_ACK, 1, 0, 0, 0, 0);
    receive(CMD_DIAL, 4, 11, 0, 0, 9);
    receive(CMD_READ_HOME_ID, 2, 0, 3, 0, 0);
    receive(CMD_HEARTBEAT, 1, 1, 0, 0, 0);
    receive(0xfe, 0, 0, 0, 0, 0);
    assert(!brancher_link_online);
    receive(CMD_READ_HOME_ID, 2, 1, 3, 0, 0); // Valid request for another board.
    assert(brancher_link_online && !P11 && !sent[CMD_SEND_HOME_ID]);
    run_ms(5010);
    assert(!brancher_link_online);
    ack(); // AA 01 is from the hall, AA 00 is not.
    assert(brancher_link_online && !P11);
}

static void test_redial(void)
{
    monitor();
    receive(CMD_DIAL, 4, 0, 0, 0, 9);
    assert(P33 && P37);
    run_ms(480);
    receive(CMD_DIAL, 4, 0, 0, 1, 0);
    assert(!P33 && !P37 && P34 && P40 && !P25);
    run_ms(999);
    assert(P34 && P40);
    run_ms(1);
    assert(!P34 && !P40 && !P25 && Intercom.monitor_status == MONITOR_BUSY);
    assert(sent[CMD_ACK] == 2 && !sent[CMD_MONITOR_END]);
    Event ev = {0};
    for (int i = 0; i < EVENT_QUEUE_MAX; ++i) assert(!msg_event_post(&ev));
    receive(CMD_DIAL, 4, 0, 0, 0, 9);
    run_ms(100);
    assert(!P33 && !P37 && sent[CMD_ACK] == 2); // never ACK a dropped call
}

static void test_uart(void)
{
    SFRPI = 3;
    // Six complete 10-byte frames fit. A seventh must not overwrite their heads.
    for (int i = 0; i < 7; ++i) send_can_cmd_encode(CMD_MONITOR_START, 2, i, 0, 9);
    flush_tx();
    assert(sent[CMD_MONITOR_START] == 6 && frame[4] == 5 && SFRPI == 3);
    send_can_cmd_encode(CMD_MONITOR_END, 2, 160, 0, 9); // wrap, embedded A0
    flush_tx();
    assert(sent[CMD_MONITOR_END] == 1 && frame[4] == 160);

    queue_frame(CMD_READ_HOME_ID, 2, 1, 2, 0, 0);
    for (int i = 0; i < 80; ++i) byte_in(0x55);
    run_ms(80);
    assert(sent[CMD_SEND_HOME_ID] == 1 && frame[5] == 9);
    // A bad length, bad checksum or truncated frame cannot consume the next A0.
    for (int i = 0; i < 3; ++i) {
        byte_in(CMD_START);
        if (i) { byte_in(7); byte_in(CMD_SET_HOME_ID); byte_in(1); }
        if (i == 2) { byte_in(0); byte_in(25); byte_in(2); byte_in(0); byte_in(CMD_END); }
        queue_frame(CMD_READ_HOME_ID, 2, 1, 2, 0, 0);
        run_ms(15);
        assert(sent[CMD_SEND_HOME_ID] == i + 2 && frame[5] == 9 && !sent[CMD_ACK]);
    }
    const u8 short_cmds[] = {CMD_ACK, CMD_DIAL, CMD_READ_HOME_ID, CMD_SET_HOME_ID};
    for (unsigned i = 0; i < sizeof short_cmds; ++i) {
        u8 fields[5];
        queue_frame(short_cmds[i], 0, 0, 0, 0, 0);
        assert(receive_can_cmd_decode(fields, fields+1, fields+2, fields+3, fields+4) != 1);
        run_ms(10);
    }
    receive(CMD_SET_HOME_ID, 4, 1, 0, 160, 2);
    receive(CMD_READ_HOME_ID, 2, 1, 2, 0, 0);
    assert(sent[CMD_ACK] == 1 && frame[4] == 1 && frame[5] == 60);

    // Even a matching checksum cannot bridge a known RX gap.
    unsigned replies = sent[CMD_SEND_HOME_ID];
    for (int i = 0; i < 59; ++i) byte_in(0x55);
    byte_in(CMD_START); byte_in(5); byte_in(CMD_READ_HOME_ID); byte_in(1);
    byte_in(0x55); // full
    cycle(); // foreground has made space but not consumed the partial frame
    byte_in(2); byte_in(5 + CMD_READ_HOME_ID + 1 + 2); byte_in(CMD_END);
    run_ms(10);
    assert(sent[CMD_SEND_HOME_ID] == replies);
    receive(CMD_READ_HOME_ID, 2, 1, 2, 0, 0);
    assert(sent[CMD_SEND_HOME_ID] == replies + 1 && SFRPI == 3);

    // Only A0 is available initially. The rest arrives via RI1 during both
    // existing 10 ms waits, including a literal FF as the low room byte.
    const u8 suffix[] = {7, CMD_SET_HOME_ID, 1, 0, 0xff, 2,
                         (7 + CMD_SET_HOME_ID + 1 + 0xff + 2) & 0xff, CMD_END};
    unsigned start = elapsed;
    arriving = suffix;
    remaining = sizeof suffix;
    byte_in(CMD_START);
    cycle();
    assert(elapsed == start + 20 && !remaining && sent[CMD_ACK] == 2);
    receive(CMD_READ_HOME_ID, 2, 1, 2, 0, 0);
    assert(frame[4] == 2 && frame[5] == 55 && SFRPI == 3);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    memset(page, 0xff, sizeof page);
    set_timer_init();
    dip(2); user_data_init(); run_ms(150);
    assert(base_address == 2);
    if (!strcmp(argv[1], "timer")) test_timer();
    else if (!strcmp(argv[1], "unlock")) test_unlock();
    else if (!strcmp(argv[1], "arbitration")) test_arbitration();
    else if (!strcmp(argv[1], "exit")) test_exit();
    else if (!strcmp(argv[1], "query")) test_query();
    else if (!strcmp(argv[1], "heartbeat")) test_heartbeat();
    else if (!strcmp(argv[1], "redial")) test_redial();
    else if (!strcmp(argv[1], "uart")) test_uart();
    else assert(0);
    printf("PASS: MCU event loop / %s\n", argv[1]);
}
