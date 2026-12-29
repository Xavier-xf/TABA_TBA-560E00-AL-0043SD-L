#include ".\include\msg_event.h"
#include ".\include\interrupt.h"
#include ".\include\kevin_function.h"
#include <string.h>

#define EVENT_QUEUE_MAX  64
#define BRANCHER_HEARTBEAT_TIMEOUT_MS 5000
#define BRANCHER_LED_BLINK_INTERVAL_MS 500

static Event EventQueue[EVENT_QUEUE_MAX];
static int EventQueueIndex = 0;
static int EventQueueCont = 0;
// One identity per activation, shared by B4, its retries and the matching BB/B5.
// All deadlines below are < 256 ticks. Unsigned 8-bit differences handle wrap.
#define MONITOR_DEBOUNCE_TICKS 15u
#define NOTICE_LIFETIME_TICKS 200u
#define QUERY_GUARD_TICKS 105u
#define ROOM_GUARD_TICKS 50u
#define HOME_MASK(id) (1u << ((id) - HOME_ID1))

typedef struct {
    u8 changed_at;
    u8 left_at;
    u8 address;
    u8 sequence;
    u16 room;
} MONITOR_HOME;

static MONITOR_HOME homes[HOME_INDEX_TOTAL];
static u8 home_sample, home_working, home_announced, home_leaving, home_rejoined;
static u8 report_channel; // B4/B5 in flight; AA 01 does not identify a channel
static u8 guard_since, guard_ticks;
static uint32_t last_heartbeat_cpu_count = 1;
static uint32_t last_led_blink_cpu_count = 1;
static BOOL brancher_link_online = true;

static void intercom_refresh_link_online(void)
{
    last_heartbeat_cpu_count = cpu_count;
    last_led_blink_cpu_count = cpu_count;
    brancher_link_online = true;
    POWER_LED = LOW_LEVEL;
}

static void intercom_receive_heartbeat(void)
{
    intercom_refresh_link_online();
}

static void brancher_link_status_check(void)
{
    uint32_t now = cpu_count;

    if(brancher_link_online && now - last_heartbeat_cpu_count < BRANCHER_HEARTBEAT_TIMEOUT_MS) {
        return;
    }
    brancher_link_online = false;
    if(now - last_led_blink_cpu_count >= BRANCHER_LED_BLINK_INTERVAL_MS) {
        POWER_LED = !POWER_LED;
        last_led_blink_cpu_count = now;
    }
}



/*************************************************************************
@Function:    从队列中获取系统事件
@Input:       (Event)    修改获取到的事件
@Output:      (char)
              return  1：获取系统事件成功
		      return -1：获取系统事件失败，队列为空
@Description:
@Author:      kevin
@Date:        2021-08-24
*************************************************************************/
static char msg_event_get(Event* ev)
{
    int index;
    if(EventQueueCont == 0) {
        ev->type = EVENT_TYPE_NONE;
        ev->arg1 = 0;
        ev->arg2 = 0;
        return -1;
    }
    index = EventQueueIndex;
    EventQueueIndex = (EventQueueIndex + 1) % EVENT_QUEUE_MAX;
    EventQueueCont--;
    ev->type = EventQueue[index].type;
    ev->arg1 = EventQueue[index].arg1;
    ev->arg2 = EventQueue[index].arg2;
    return 1;
}


/************************************************************************
@Function:    将系统事件放入队列
@Input:       (Event)    要放入的事件
@Output:      (char)
		      return  0：添加系统事件成功
		      return -1：添加系统事件失败，队列溢出
@Description:
@Author:      kevin
@Date:        2021-08-24
************************************************************************/
char msg_event_post(Event* ev)
{
    int index;

    if (EventQueueCont >= EVENT_QUEUE_MAX) {
        return -1;
    }
    index = (EventQueueIndex + EventQueueCont) % EVENT_QUEUE_MAX;
    EventQueue[index].type = ev->type;
    EventQueue[index].arg1 = ev->arg1;
    EventQueue[index].arg2 = ev->arg2;
    EventQueueCont++;
    return 0;
}

// 判断房号是否被设置过（非默认值）
static uint8_t is_home_id_set(uint8_t* home_id)
{
    // 检查是否为默认值 {0, 0xFF, 0, 0xFF}
    if(home_id[0] == 0 && home_id[1] == 0xFF && home_id[2] == 0 && home_id[3] == 0xFF) {
        return 0; // 默认值，未设置
    }
    return 1; // 已设置
}

static u8 *room_digits(u8 channel)
{
    switch(channel) {
        case HOME_ID1: return UserData.home1_id;
        case HOME_ID2: return UserData.home2_id;
        case HOME_ID3: return UserData.home3_id;
        case HOME_ID4: return UserData.home4_id;
        default: return NULL;
    }
}

// 回读、拨号和监控共用同一个已确认房号，不从输入反推 8 位地址。
static u16 effective_room(u8 channel)
{
    u8 *digits = room_digits(channel);
    u16 index;

    if(!digits) return 0;
    if(is_home_id_set(digits)) {
        return digits[0] * 1000u + digits[1] * 100u + digits[2] * 10u + digits[3];
    }

    index = base_address * 4u + channel;
    if(sequential_mode) {
        return index;
    }
    // 楼层模式每层 01～10 户，自定义号不做楼层换算。
    return ((index - 1u) / 10u + 1u) * 100u + (index - 1u) % 10u + 1u;
}

static void intercom_receive_dial(u16 number)
{
    Event event = {0};
    u8 channel;

    for(channel = HOME_ID1; channel <= HOME_ID4; channel++) {
        if(number == effective_room(channel)) {
            event.type = EVENT_TYPE_CALL;
            event.arg1 = channel;
            if(msg_event_post(&event) == 0) {
                send_can_cmd_encode(CMD_ACK, 0x00, CMD_NULL, CMD_NULL, CMD_NULL);
            }
            return;
        }
    }
}

static void intercom_receive_set_home_id(u8 channel, u16 number)
{
    u8 *digits = room_digits(channel);
    u8 previous[4];

    if(!digits) return;
    memcpy(previous, digits, sizeof(previous));
    if(number != effective_room(channel)) {
        digits[0] = number / 1000u;
        digits[1] = number / 100u % 10u;
        digits[2] = number / 10u % 10u;
        digits[3] = number % 10u;
    }
    if(!save_user_data()) {
        // Never publish an unverified B1 via B7. At most one recovery attempt
        // if the old page was erased, none if it is still intact.
        memcpy(digits, previous, sizeof(previous));
        save_user_data();
        return;
    }
    send_can_cmd_encode(CMD_ACK, 0x00, CMD_NULL, CMD_NULL, CMD_NULL);
}

// AA 01 and TIMER2 are shared. Only one transaction may own them. A B2/B3
// can preempt a B4/B5, but must not consume its retries or change its identity.
#define ACK_RETRIES 3u
static MONITOR_STATUS paused_monitor;
static u8 paused_retries;
static void intercom_wait_ack(void);

static BOOL unlock_waiting(void)
{
    return Intercom.unlock_status == UNLOCK_START_WAIT_ACK ||
           Intercom.unlock_status == UNLOCK_END_WAIT_ACK;
}

static BOOL monitor_waiting(void)
{
    return Intercom.monitor_status == MONITOR_START_WAIT_ACK ||
           Intercom.monitor_status == MONITOR_END_WAIT_ACK;
}

static void finish_ack_wait(void)
{
    kill_timer(TIMER2);
    Intercom.send_count = 0;
    if(unlock_waiting()) {
        // No ACK is not proof that B2 was lost. Still require B3 on release.
        Intercom.unlock_status = Intercom.unlock_status == UNLOCK_START_WAIT_ACK ?
                                 UNLOCK_BUSY : UNLOCK_IDLE;
        if(paused_monitor) {
            // Do not accept a late AA for the paused monitor until it retries.
            set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
        }
    } else if(monitor_waiting()) {
        Intercom.monitor_status = Intercom.monitor_status == MONITOR_START_WAIT_ACK ?
                                  MONITOR_BUSY : MONITOR_IDLE;
    }
}

static void intercom_send_home_id(uint8_t channel, uint8_t brancher_id)
{
    u16 number;
    if(brancher_id != base_address || channel < HOME_ID1 || channel > HOME_ID4) {
        return;
    }
    number = effective_room(channel);
    send_can_cmd_encode(CMD_SEND_HOME_ID, channel, number / 100u, number % 100u, CMD_NULL);
}

static u8 working_pins(void)
{
    return (POWER_HOME1_GPIO ? 0u : 1u) | (POWER_HOME2_GPIO ? 0u : 2u) |
           (POWER_HOME3_GPIO ? 0u : 4u) | (POWER_HOME4_GPIO ? 0u : 8u);
}

// B8 has an 800 ms window on the hall. Stagger both B9 replies, leaving
// headroom for RX turnaround and UART transfer. Both slots are relative to B8.
#define QUERY_CUTOFF_TICKS 70u
static u16 query_started_ms;
static u8 query_second_slot;

static void send_monitor_status(void)
{
    u8 active = home_announced & home_working;
    u16 elapsed = timer_now_ms() - query_started_ms;
    u8 age, delay;

    // Discard late callbacks even after the 8-bit switch clock has wrapped.
    if(!active || elapsed >= QUERY_CUTOFF_TICKS * 10u) return;
    if(!(active & working_pins())) {
        // High, but not yet stable: neither assert busy nor lose the query
        // on a short glitch. A confirmed last exit cancels TIMER3.
        set_timer(TIMER3, TID_10mSEC, send_monitor_status);
        return;
    }
    send_can_cmd_encode(CMD_SEND_MONITOR_STATUS, 0x01, CMD_NULL, CMD_NULL, CMD_NULL);
    if(query_second_slot) {
        age = elapsed / 10u;
        delay = query_second_slot > age + TID_20mSEC ? query_second_slot - age : TID_20mSEC;
        query_second_slot = 0;
        if(age + delay < QUERY_CUTOFF_TICKS) {
            set_timer(TIMER3, delay, send_monitor_status);
        }
    }
}

static void intercom_send_monitor_status(void)
{
    u8 seed = (u8)cpu_count;
    u8 first;

    if(!(home_announced & home_working)) {
        kill_timer(TIMER3);
        return;
    }
    // Boards with the same uptime and first slot split by address bits 4..6
    // in the second round. These are collision reductions, not CAN arbitration.
    query_started_ms = timer_now_ms();
    first = 2u + 2u * ((base_address * 7u + seed) & 15u);
    query_second_slot = 36u + 2u * ((base_address * 5u + (base_address >> 4) + seed) & 15u);
    set_timer(TIMER3, first, send_monitor_status);
}

// Leave notifications yield to the whole query/routing transaction, not
// just its first byte. A shorter hold must not truncate an existing B8 window.
static void defer_notice(u8 ticks)
{
    u8 now = monitor_tick_10ms;
    u8 age = now - guard_since;
    if(age >= guard_ticks || guard_ticks - age < ticks) {
        guard_since = now;
        guard_ticks = ticks;
    }
}

static void sys_intercome_check(void)
{
    u8 cmd, data1, data2, data3, data4;
    u16 number;

    if(receive_can_cmd_decode(&cmd, &data1, &data2, &data3, &data4) != 1) return;

    // All boards hear each other. Only validated commands originating from
    // the hall count as link presence, even when addressed to another board.
    switch(cmd) {
    case CMD_DIAL:
        if(data1 > 9 || data2 > 9 || data3 > 9 || data4 > 9) break;
        number = data1 * 1000u + data2 * 100u + data3 * 10u + data4;
        if(!number) break;
        intercom_refresh_link_online();
        defer_notice(ROOM_GUARD_TICKS);
        intercom_receive_dial(number);
        break;
    case CMD_SET_HOME_ID:
        number = ((u16)data2 << 8) | data3;
        if(data1 < HOME_ID1 || data1 > HOME_ID4 || data4 > 127 || !number || number > 9999u) break;
        intercom_refresh_link_online();
        defer_notice(ROOM_GUARD_TICKS);
        if(data4 == base_address) intercom_receive_set_home_id(data1, number);
        break;
    case CMD_READ_HOME_ID:
        if(data1 < HOME_ID1 || data1 > HOME_ID4 || data2 > 127) break;
        intercom_refresh_link_online();
        defer_notice(ROOM_GUARD_TICKS);
        intercom_send_home_id(data1, data2);
        break;
    case CMD_READ_MONITOR_STATUS:
        intercom_refresh_link_online();
        defer_notice(QUERY_GUARD_TICKS);
        intercom_send_monitor_status();
        break;
    case CMD_ACK:
        if(data1 != 0x01) break; // AA 00 is sent by a brancher.
        intercom_refresh_link_online();
        if(unlock_waiting() || monitor_waiting()) finish_ack_wait();
        break;
    case CMD_HEARTBEAT:
        intercom_receive_heartbeat();
        break;
    case CMD_MONITOR_END:
        defer_notice(QUERY_GUARD_TICKS);
        break;
    case CMD_UNLOCK_START:
    case CMD_UNLOCK_END:
        defer_notice(ROOM_GUARD_TICKS);
        break;
    }
}

static u8 debounce_flag;

static void begin_unlock(u8 cmd)
{
    if(monitor_waiting()) {
        if(Intercom.send_count) {
            paused_monitor = Intercom.monitor_status;
            paused_retries = Intercom.send_count;
        }
        finish_ack_wait();
    }
    Intercom.unlock_status = cmd == CMD_UNLOCK_START ? UNLOCK_START_WAIT_ACK : UNLOCK_END_WAIT_ACK;
    Intercom.send_count = ACK_RETRIES;
    send_can_cmd_encode(cmd, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
    set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
}

// Timer callbacks already run in the foreground. Do not queue a second
// unlock event that could outlive the press or be lost in a full queue.
static void unlock_debounce_timeout(void)
{
    if(!debounce_flag) return;
    debounce_flag = 0;
    if(!UNLOCK_GPIO && Intercom.unlock_status == UNLOCK_IDLE) {
        begin_unlock(CMD_UNLOCK_START);
    }
}

static void sys_unlock_check(void)
{
    if(!UNLOCK_GPIO) {
        if(Intercom.unlock_status == UNLOCK_IDLE && !debounce_flag) {
            debounce_flag = 1;
            set_timer(TIMER0, TID_100mSEC, unlock_debounce_timeout);
        }
        return;
    }
    if(debounce_flag) {
        kill_timer(TIMER0);
        debounce_flag = 0;
    }
    // Release immediately, cancelling even an unacknowledged B2 retry.
    if(Intercom.unlock_status == UNLOCK_BUSY || Intercom.unlock_status == UNLOCK_START_WAIT_ACK) {
        begin_unlock(CMD_UNLOCK_END);
    }
}

// Data: DIP address, sequence:6 | (channel - 1):2, room / 100, room % 100.
// Sequence 63 is reserved: 0xFF is omitted by the existing UART encoder.
static void send_monitor_frame(u8 cmd, u8 id)
{
    MONITOR_HOME *home = &homes[id];
    if(home->address > 127 || !home->room || home->room > 9999u) {
        if(cmd != CMD_MONITOR_LEAVE) {
            send_can_cmd_encode(cmd, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
        }
        return;
    }
    send_can_cmd_encode(cmd, home->address, (home->sequence << 2) | (id - 1u),
                        home->room / 100u, home->room % 100u);
}

static void sys_monitor_check(void)
{
    Event event = {0};
    u8 now = monitor_tick_10ms;
    u8 pins = working_pins();
    u8 active = home_announced & home_working;
    u8 id, mask;
    MONITOR_HOME *home;

    if(!pins && !home_sample && !home_working && !home_announced) {
        return;
    }
    for(id = HOME_ID1; id <= HOME_ID4; ++id) {
        mask = HOME_MASK(id);
        home = &homes[id];
        if((pins ^ home_sample) & mask) {
            home->changed_at = now;
        } else if(((pins ^ home_working) & mask) &&
                  (u8)(now - home->changed_at) >= MONITOR_DEBOUNCE_TICKS) {
            home_working ^= mask;
            if(pins & mask) {
                home_leaving &= ~mask;
                // B3 may delay the last B5. Keep the old identity until a
                // fresh B4 actually replaces it: this low may end first.
                if(home_announced & mask) home_rejoined |= mask;
            } else {
                home_rejoined &= ~mask;
            }
        }
    }
    home_sample = pins;
    if(active && !(home_announced & home_working)) {
        kill_timer(TIMER3);
    }

    // Retire a stale B4 only after the same high debounce as BB/B5. Preserve
    // its announced identity until the departure has been classified below.
    if((Intercom.monitor_status == MONITOR_START_WAIT_ACK ||
        paused_monitor == MONITOR_START_WAIT_ACK) && !(home_working & HOME_MASK(report_channel))) {
        paused_monitor = MONITOR_IDLE;
        if(!unlock_waiting()) finish_ack_wait();
    }

    // Only retire individual ports if another *reported* port is still low.
    // A new/bouncing low must not swallow the last B5. No UART sends here.
    if(pins & home_working & home_announced) {
        for(id = HOME_ID1; id <= HOME_ID4; ++id) {
            mask = HOME_MASK(id);
            if((home_announced & mask) && !(home_working & mask)) {
                home_announced &= ~mask;
                home_leaving |= mask;
                homes[id].left_at = now;
            }
        }
    }

    // The shared AA/TIMER2 transaction can only retain one B4 or B5 at a time.
    if(EventQueueCont || debounce_flag || unlock_waiting() || monitor_waiting() || paused_monitor) {
        return;
    }
    if(!home_working && !pins && home_announced) {
        // Coalesce simultaneous exits into one board-idle B5. Never contend
        // with its B8/B9 exchange by flushing leftover BB notifications.
        for(id = HOME_ID1; id <= HOME_ID4; ++id) {
            if(home_announced & HOME_MASK(id)) {
                event.type = EVENT_TYPE_MONITOR_END;
                event.arg1 = id;
                if(!msg_event_post(&event)) {
                    home_leaving = home_announced = 0;
                }
                return;
            }
        }
    }
    if(base_address > 127 || base_address != dip_switch_value) {
        return;
    }
    for(id = HOME_ID1; id <= HOME_ID4; ++id) {
        mask = HOME_MASK(id);
        if((home_working & pins & mask) && (!(home_announced & mask) || (home_rejoined & mask))) {
            event.type = EVENT_TYPE_MONITOR_START;
            event.arg1 = id;
            msg_event_post(&event);
            return;
        }
    }
}

// One best-effort BB per departure. Never borrow an ACK, a timer or a retry
// from unlock/monitor control. Check RX/TX even when a frame failed to decode.
static void monitor_notice_check(void)
{
    static u8 last_rx, quiet_since;
    u8 now = monitor_tick_10ms;
    u8 id, mask, wait;
    MONITOR_HOME *home;

    if((u8)(now - guard_since) >= guard_ticks) {
        guard_ticks = 0;
    }
    if(!home_leaving) {
        last_rx = UartClass.rx_in_index;
        quiet_since = now;
        return;
    }
    for(id = HOME_ID1; id <= HOME_ID4; ++id) {
        mask = HOME_MASK(id);
        if((home_leaving & mask) && (u8)(now - homes[id].left_at) >= NOTICE_LIFETIME_TICKS) {
            home_leaving &= ~mask;
        }
    }
    if(guard_ticks || EventQueueCont || !(home_sample & home_working & home_announced) ||
       Intercom.monitor_status != MONITOR_BUSY || paused_monitor || Intercom.unlock_status != UNLOCK_IDLE ||
       !UNLOCK_GPIO || debounce_flag || !RXD_GPIO || UartClass.tx_falg ||
       UartClass.tx_in_index != UartClass.tx_out_index || UartClass.rx_in_index != UartClass.rx_out_index ||
       last_rx != UartClass.rx_in_index) {
        last_rx = UartClass.rx_in_index;
        quiet_since = now;
        return;
    }
    for(id = HOME_ID1; id <= HOME_ID4; ++id) {
        mask = HOME_MASK(id);
        if(!(home_leaving & mask) || (home_sample & mask)) {
            continue;
        }
        home = &homes[id];
        // 20 ms slots exceed a 10-byte frame at 9600 8N1. Mix the address
        // and activation so boards powered on together do not all pick slot 0.
        wait = 4u + 2u * ((home->address * 7u + (home->address >> 4) +
                           home->sequence * 3u + id) % 23u);
        if((u8)(now - home->left_at) < wait || (u8)(now - quiet_since) < wait) {
            continue;
        }
        home_leaving &= ~mask;
        quiet_since = now;
        send_monitor_frame(CMD_MONITOR_LEAVE, id);
        return;
    }
}

/***********************************************************************
@Function:    系统事件检测
@Input:       (void)
@Output:      (void)
@Description:
@Author:      kevin
@Date:        2021-08-24
***********************************************************************/
static void sys_event_check(void)
{
    if(update_branch_target()) {
        sys_intercome_check();
    }
    sys_unlock_check();
    sys_monitor_check();
    sys_timer_check();
    monitor_notice_check();
    brancher_link_status_check();
}




static void sys_call_process(HOME_ID id)
{
    //open_audio_video_ch(id);
    call_home(id);
}

static void intercom_wait_ack(void)
{
    if(!unlock_waiting() && paused_monitor) {
        Intercom.monitor_status = paused_monitor;
        Intercom.send_count = paused_retries;
        paused_monitor = MONITOR_IDLE;
    }
    if(!unlock_waiting() && !monitor_waiting()) return;
    if(!Intercom.send_count) {
        finish_ack_wait();
        return;
    }
    --Intercom.send_count;
    if(unlock_waiting()) {
        send_can_cmd_encode(Intercom.unlock_status == UNLOCK_START_WAIT_ACK ?
                            CMD_UNLOCK_START : CMD_UNLOCK_END, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
    } else {
        send_monitor_frame(Intercom.monitor_status == MONITOR_START_WAIT_ACK ?
                           CMD_MONITOR_START : CMD_MONITOR_END, report_channel);
    }
    set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
}

static void sys_monitor_start_process(HOME_ID id)
{
    MONITOR_HOME *home = &homes[id];
    home->address = base_address;
    home->room = effective_room(id);
    if(++home->sequence >= 63u) {
        home->sequence = 0;
    }
    home_rejoined &= ~HOME_MASK(id);
    home_announced |= HOME_MASK(id);
    report_channel = id;
    Intercom.monitor_status = MONITOR_START_WAIT_ACK;
    Intercom.send_count = ACK_RETRIES;
    send_monitor_frame(CMD_MONITOR_START, report_channel);
    set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
}

static void sys_monitor_end_process(HOME_ID id)
{
    report_channel = id;
    Intercom.monitor_status = MONITOR_END_WAIT_ACK;
    Intercom.send_count = ACK_RETRIES;
    send_monitor_frame(CMD_MONITOR_END, report_channel);
    set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
}

static void sys_open_audio_video_process(HOME_ID id)
{

    //open_audio_video_ch(id);
}

static void sys_close_audio_video_process(HOME_ID id)
{

    //close_audio_video_ch(id);
}



/***************************************************************
@Function:    系统事件处理
@Input:       (void)
@Output:      (void)
@Description: 当检测到有系统事件发生时做出相对应的事件处理
@Author:      kevin
@Date:        2022-02-17
****************************************************************/
static void msg_event_process(Event* ev)
{
    switch(ev->type) {
    case EVENT_TYPE_TIMER:
        sys_timer_process(ev->arg1, ev->arg2);
        break;
    case EVENT_TYPE_CALL:
        sys_call_process(ev->arg1);
        break;
    case EVENT_TYPE_MONITOR_START:
        sys_monitor_start_process(ev->arg1);
        break;
    case EVENT_TYPE_MONITOR_END:
        sys_monitor_end_process(ev->arg1);
        break;
    case EVENT_TYPE_OPEN_AUDIO_VIDEO:
        sys_open_audio_video_process(ev->arg1);
        break;
    case EVENT_TYPE_CLOSE_AUDIO_VIDEO:
        sys_close_audio_video_process(ev->arg1);
        break;
    }
}


void msg_run(void)
{
    Event ev;
    while(1) {
        WDTCR |= (0x01<<4);     //清除看门狗
        sys_event_check();
        if(msg_event_get(&ev) == 1) {
            msg_event_process(&ev);
        }
    }
}
