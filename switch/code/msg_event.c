#include ".\include\msg_event.h"
#include ".\include\interrupt.h"
#include ".\include\kevin_function.h"
#include <stdio.h>
#include "stdlib.h"

#define EVENT_QUEUE_MAX  64
#define BRANCHER_HEARTBEAT_TIMEOUT_MS 5000
#define BRANCHER_LED_BLINK_INTERVAL_MS 500

static Event EventQueue[EVENT_QUEUE_MAX];
static int EventQueueIndex = 0;
static int EventQueueCont = 0;
static BOOL home_monitor_sent[HOME_INDEX_TOTAL] = {false};
static uint32_t last_heartbeat_cpu_count = 0;
static uint32_t last_led_blink_cpu_count = 0;
static BOOL brancher_link_online = true;

static uint32_t cpu_count_diff(uint32_t now, uint32_t before)
{
    if(now >= before) {
        return now - before;
    }
    return (4294967295UL - before) + now + 1;
}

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

    if(last_heartbeat_cpu_count == 0) {
        last_heartbeat_cpu_count = now;
        last_led_blink_cpu_count = now;
        POWER_LED = LOW_LEVEL;
        return;
    }

    if(cpu_count_diff(now, last_heartbeat_cpu_count) < BRANCHER_HEARTBEAT_TIMEOUT_MS) {
        if(brancher_link_online == false) {
            brancher_link_online = true;
            POWER_LED = LOW_LEVEL;
        }
        return;
    }

    brancher_link_online = false;
    if(cpu_count_diff(now, last_led_blink_cpu_count) >= BRANCHER_LED_BLINK_INTERVAL_MS) {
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

// 回读和拨号共用同一个有效房号。不能将输入反推为 8 位地址，避免折返误呼。
static u16 effective_room(u8 channel)
{
    uint8_t *digits;
    u16 index;

    switch(channel) {
        case HOME_ID1: digits = Intercom.home1_id; break;
        case HOME_ID2: digits = Intercom.home2_id; break;
        case HOME_ID3: digits = Intercom.home3_id; break;
        case HOME_ID4: digits = Intercom.home4_id; break;
        default: return 0;
    }
    if(is_home_id_set(digits)) {
        return digits[0] * 1000u + digits[1] * 100u + digits[2] * 10u + digits[3];
    }

    index = base_address * 4u + channel;
    if(DIP_SW8) {
        return index;
    }
    // 楼层模式每层 01～10 户，自定义号不做楼层换算。
    return ((index - 1u) / 10u + 1u) * 100u + (index - 1u) % 10u + 1u;
}

static void intercom_receive_dial(uint8_t data1, uint8_t data2, uint8_t data3, uint8_t data4)
{
    Event event = {0};
    u8 channel;
    u16 number;

    if(data1 > 9 || data2 > 9 || data3 > 9 || data4 > 9) {
        return;
    }
    number = data1 * 1000u + data2 * 100u + data3 * 10u + data4;
    if(!number) {
        return;
    }
    for(channel = HOME_ID1; channel <= HOME_ID4; channel++) {
        if(number == effective_room(channel)) {
            send_can_cmd_encode(CMD_ACK, 0x00, CMD_NULL, CMD_NULL, CMD_NULL);
            event.type = EVENT_TYPE_CALL;
            event.arg1 = channel;
            msg_event_post(&event);
            return;
        }
    }
}

static void intercom_receive_set_home_id(uint8_t home_id, uint8_t data_high, uint8_t data_low,uint8_t brancher_id)
{
    if(brancher_id==base_address){
        uint16_t  home_number;

        home_number = (uint16_t)((data_high << 8) | data_low);
    
        if(home_id == HOME_ID1) {
            UserData.home1_id[0] = home_number/1000;
            UserData.home1_id[1] = home_number%1000/100;
            UserData.home1_id[2] = home_number%100/10;
            UserData.home1_id[3] = home_number%10;
        } else if(home_id == HOME_ID2) {
            UserData.home2_id[0] = home_number/1000;
            UserData.home2_id[1] = home_number%1000/100;
            UserData.home2_id[2] = home_number%100/10;
            UserData.home2_id[3] = home_number%10;
        } else if(home_id == HOME_ID3) {
            UserData.home3_id[0] = home_number/1000;
            UserData.home3_id[1] = home_number%1000/100;
            UserData.home3_id[2] = home_number%100/10;
            UserData.home3_id[3] = home_number%10;
        } else if(home_id == HOME_ID4) {
            UserData.home4_id[0] = home_number/1000;
            UserData.home4_id[1] = home_number%1000/100;
            UserData.home4_id[2] = home_number%100/10;
            UserData.home4_id[3] = home_number%10;
        }
        if(home_id >= HOME_ID1 && home_id <= HOME_ID4) {
            save_user_data();
        }
        send_can_cmd_encode(CMD_ACK, 0x00, CMD_NULL, CMD_NULL, CMD_NULL);
    }


}

static void intercom_unlock_check(void)
{
    if(Intercom.unlock_status == UNLOCK_START_WAIT_ACK) {
        Intercom.unlock_status = UNLOCK_BUSY;
    }
    if(Intercom.unlock_status == UNLOCK_END_WAIT_ACK) {
        Intercom.unlock_status = UNLOCK_IDLE;
    }
}

static void intercom_monitor_check(void)
{
    if(Intercom.monitor_status == MONITOR_START_WAIT_ACK) {
        Intercom.monitor_status = MONITOR_BUSY;
    }
    if(Intercom.monitor_status == MONITOR_END_WAIT_ACK) {
        Intercom.monitor_status = MONITOR_IDLE;
    }
}

static void intercom_receive_ack(uint8_t data1)
{
    if(data1 == 0x00) {
        return ;
    }
    intercom_unlock_check();
    intercom_monitor_check();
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

static uint8_t get_rand_data(uint8_t range)
{
    uint8_t rand_data;

    srand(cpu_count);
    rand_data = rand() % range + 1;
    return rand_data;
}

static uint8_t send_status_count = 0;
static void send_monitor_status(void)
{
    // 首次回复和补发均有随机延迟。期间最后一路若已结束，不再上报忙。
    if(Intercom.monitor_status != MONITOR_BUSY) {
        send_status_count = 0;
        return;
    }

    send_can_cmd_encode(CMD_SEND_MONITOR_STATUS, 0x01, CMD_NULL, CMD_NULL, CMD_NULL);
    if(send_status_count) {
        uint8_t rand_data;
        send_status_count--;
        rand_data = get_rand_data(50);
        set_timer(TIMER3, TID_10mSEC*rand_data, send_monitor_status);
    }
}

static void intercom_send_monitor_status(void)
{

    if(Intercom.monitor_status == MONITOR_BUSY) {
        uint8_t rand_data;
        send_status_count = 1;
        rand_data = get_rand_data(50);
        set_timer(TIMER3, TID_10mSEC*rand_data, send_monitor_status);
    }
}

static void sys_intercome_check(void)
{
    uint8_t cmd, data1, data2, data3, data4;

    if(receive_can_cmd_decode(&cmd, &data1, &data2, &data3, &data4) == 1) {
        intercom_refresh_link_online();
        switch(cmd) {
        case CMD_DIAL:
            intercom_receive_dial(data1, data2, data3, data4);
            break;
        case CMD_SET_HOME_ID:
            intercom_receive_set_home_id(data1, data2, data3,data4);
            break;
        case CMD_READ_HOME_ID:
            intercom_send_home_id(data1,data2);
            break;
        case CMD_READ_MONITOR_STATUS:
            intercom_send_monitor_status();
            break;
        case CMD_ACK:
            intercom_receive_ack(data1);
            break;
        case CMD_HEARTBEAT:
            intercom_receive_heartbeat();
            break;
        }
    }
}
static LEVEL pre_status = HIGH_LEVEL;
static uint8_t debounce_timer = 0;      // 防抖定时器ID
static uint8_t debounce_flag = 0;       // 防抖处理标志
static void unlock_debounce_timeout(void);
/***********************************************************************
@Function:    开锁事件检测（带100ms防抖）
@Input:       (void)
@Output:      (void)
@Description: 检测UNLOCK_GPIO是否被拉低，低电平有开锁，高电平无开锁
              增加100ms防抖处理，防止按键抖动误触发
              只对低电平（开锁开始）进行防抖，高电平（开锁结束）立即响应
@Author:      kevin
@Date:        2021-08-24
@Modified:    2025-12-7 增加防抖功能
************************************************************************/
static void sys_unlock_check(void)
{
    Event event = {0};
    
    // 读取当前GPIO状态
    LEVEL current_gpio = (UNLOCK_GPIO == 0) ? LOW_LEVEL : HIGH_LEVEL;
    
    // 处理高电平 -> 开锁结束（立即响应，不需要防抖）
    if((current_gpio == HIGH_LEVEL) && (Intercom.unlock_status == UNLOCK_BUSY)) {
        // 取消可能存在的防抖定时器
        if(debounce_flag) {
            kill_timer(TIMER0);
            debounce_flag = 0;
        }
        
        pre_status = HIGH_LEVEL;
        event.type = EVENT_TYPE_UNLOCK_END;
        msg_event_post(&event);
        return;
    }
    
    // 处理低电平 -> 开锁开始（需要防抖）
    if((current_gpio == LOW_LEVEL) && (pre_status == HIGH_LEVEL) && 
       (Intercom.unlock_status == UNLOCK_IDLE)) {
        if(!debounce_flag) {
            // 第一次检测到低电平，启动防抖定时器
            debounce_flag = 1;
            set_timer(TIMER0, TID_100mSEC, unlock_debounce_timeout);
        }
    } else if(current_gpio == HIGH_LEVEL) {
        // 当前是高电平，取消防抖
        if(debounce_flag) {
            kill_timer(TIMER0);
            debounce_flag = 0;
        }
    }
}

/***********************************************************************
@Function:    开锁防抖超时处理
@Input:       (void)
@Output:      (void)
@Description: 防抖定时器超时后的处理，确认开锁事件
@Author:      kevin
@Date:        2023-11-15
************************************************************************/
static void unlock_debounce_timeout(void)
{
    Event event = {0};
    
    // 防抖定时器超时，确认开锁事件
    if(debounce_flag) {
        // 检查当前GPIO状态是否仍为低电平
        if((UNLOCK_GPIO == 0) && (pre_status == HIGH_LEVEL) && 
           (Intercom.unlock_status == UNLOCK_IDLE)) {
            // 确认开锁开始
            pre_status = LOW_LEVEL;
            event.type = EVENT_TYPE_UNLOCK_START;
            msg_event_post(&event);
        }
        
        // 重置防抖标志
        debounce_flag = 0;
    }
    
    // 清除定时器
    kill_timer(TIMER0);
}



static void home1_monitor_check(void)
{
    Event event = {0};

    if(!POWER_HOME1_GPIO && home_monitor_sent[HOME_INDEX_1]==false) {
        event.type = EVENT_TYPE_MONITOR_START;
        event.arg1 = HOME_ID1;
        msg_event_post(&event);
    }

//    if(!POWER_HOME1_GPIO && !AUDIO_VIDEO_CH1_GPIO) {
//        event.type = EVENT_TYPE_OPEN_AUDIO_VIDEO;
//        event.arg1 = HOME_ID1;
//        msg_event_post(&event);
//    } else if(POWER_HOME1_GPIO && AUDIO_VIDEO_CH1_GPIO) {
//        event.type = EVENT_TYPE_CLOSE_AUDIO_VIDEO;
//        event.arg1 = HOME_ID1;
//        msg_event_post(&event);
//    }
}

static void home2_monitor_check(void)
{
    Event event = {0};

    if(!POWER_HOME2_GPIO && home_monitor_sent[HOME_INDEX_2]==false) {
        event.type = EVENT_TYPE_MONITOR_START;
        event.arg1 = HOME_ID2;
        msg_event_post(&event);
    }

//    if(!POWER_HOME2_GPIO && !AUDIO_VIDEO_CH2_GPIO) {
//        event.type = EVENT_TYPE_OPEN_AUDIO_VIDEO;
//        event.arg1 = HOME_ID2;
//        msg_event_post(&event);
//    } else if(POWER_HOME2_GPIO && AUDIO_VIDEO_CH2_GPIO) {
//        event.type = EVENT_TYPE_CLOSE_AUDIO_VIDEO;
//        event.arg1 = HOME_ID2;
//        msg_event_post(&event);
//    }
}

static void home3_monitor_check(void)
{
    Event event = {0};

    if(!POWER_HOME3_GPIO && home_monitor_sent[HOME_INDEX_3]==false) {
        event.type = EVENT_TYPE_MONITOR_START;
        event.arg1 = HOME_ID3;
        msg_event_post(&event);
    }

//    if(!POWER_HOME3_GPIO && !AUDIO_VIDEO_CH3_GPIO) {
//        event.type = EVENT_TYPE_OPEN_AUDIO_VIDEO;
//        event.arg1 = HOME_ID3;
//        msg_event_post(&event);
//    } else if(POWER_HOME3_GPIO && AUDIO_VIDEO_CH3_GPIO) {
//        event.type = EVENT_TYPE_CLOSE_AUDIO_VIDEO;
//        event.arg1 = HOME_ID3;
//        msg_event_post(&event);
//    }
}

static void home4_monitor_check(void)
{
    Event event = {0};

    if(!POWER_HOME4_GPIO && home_monitor_sent[HOME_INDEX_4]==false) {
        event.type = EVENT_TYPE_MONITOR_START;
        event.arg1 = HOME_ID4;
        msg_event_post(&event);
    }

//    if(!POWER_HOME4_GPIO && !AUDIO_VIDEO_CH4_GPIO) {
//        event.type = EVENT_TYPE_OPEN_AUDIO_VIDEO;
//        event.arg1 = HOME_ID4;
//        msg_event_post(&event);
//    } else if(POWER_HOME4_GPIO && AUDIO_VIDEO_CH4_GPIO) {
//        event.type = EVENT_TYPE_CLOSE_AUDIO_VIDEO;
//        event.arg1 = HOME_ID4;
//        msg_event_post(&event);
//    }
}

static void home_monitor_end_check(void)
{
    Event event = {0};
    int i;
    if(Intercom.monitor_status != MONITOR_BUSY)
        return ;
    if(POWER_HOME1_GPIO && POWER_HOME2_GPIO && POWER_HOME3_GPIO && POWER_HOME4_GPIO) {
        for(i = HOME_INDEX_1; i < HOME_INDEX_TOTAL; i++) {
            home_monitor_sent[i] = false;
        }
        event.type = EVENT_TYPE_MONITOR_END;
        msg_event_post(&event);
        Intercom.monitor_status = MONITOR_END_WAIT_ACK;
    }
    POWER_HOME1_GPIO ? (home_monitor_sent[HOME_INDEX_1] = false) : 0,
    POWER_HOME2_GPIO ? (home_monitor_sent[HOME_INDEX_2] = false) : 0,
    POWER_HOME3_GPIO ? (home_monitor_sent[HOME_INDEX_3] = false) : 0,
    POWER_HOME4_GPIO ? (home_monitor_sent[HOME_INDEX_4] = false) : 0;
}


/***********************************************************************
@Function:    监控事件检测
@Input:       (void)
@Output:      (void)
@Description: 每个楼层分支器可以连接4个住宅home1-home4
			  当有住宅监控时POWER_HOME_GPIO(home1-4)被拉低
@Author:      kevin
@Date:        2021-08-24
************************************************************************/
static void sys_monitor_check(void)
{
    home1_monitor_check();
    home2_monitor_check();
    home3_monitor_check();
    home4_monitor_check();
    home_monitor_end_check();
}


/***********************************************************************
@Function:    楼层号事件检测
@Input:       (void)
@Output:      (void)
@Description: 获取楼层分支器房号
@Author:      kevin
@Date:        2021-08-24
***********************************************************************/
static void sys_get_hoom_id(void)
{
    uint8_t i;
    for(i = 0; i < 4; i++) {
        Intercom.home1_id[i] = UserData.home1_id[i];
        Intercom.home2_id[i] = UserData.home2_id[i];
        Intercom.home3_id[i] = UserData.home3_id[i];
        Intercom.home4_id[i] = UserData.home4_id[i];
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
        sys_get_hoom_id();
        sys_intercome_check();
    }
    sys_unlock_check();
    sys_monitor_check();
    sys_timer_check();
    brancher_link_status_check();
}




static void sys_call_process(HOME_ID id)
{
    //open_audio_video_ch(id);
    call_home(id);
}

static BOOL check_home_monitor_sent_reset(HOME_ID id)
{
    if(home_monitor_sent[id] == true) {
        return false;
    }
    return true;

}
static void intercom_wait_ack(void)
{

    if (Intercom.send_count > 0) {
        Intercom.send_count--;
        if(Intercom.monitor_status == MONITOR_START_WAIT_ACK) {
            send_can_cmd_encode(CMD_MONITOR_START, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
        } else if(Intercom.monitor_status == MONITOR_END_WAIT_ACK) {
            send_can_cmd_encode(CMD_MONITOR_END, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
        }
        if(Intercom.unlock_status == UNLOCK_START_WAIT_ACK) {
            send_can_cmd_encode(CMD_UNLOCK_START, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
        } else if(Intercom.unlock_status == UNLOCK_END_WAIT_ACK) {
            send_can_cmd_encode(CMD_UNLOCK_END, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
        }
        set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
    } else {
        if((Intercom.monitor_status == MONITOR_START_WAIT_ACK) || (Intercom.monitor_status == MONITOR_END_WAIT_ACK)) {
            Intercom.monitor_status = MONITOR_IDLE;
        }
        if((Intercom.unlock_status == UNLOCK_START_WAIT_ACK) || (Intercom.unlock_status == UNLOCK_END_WAIT_ACK)) {
            Intercom.unlock_status = UNLOCK_IDLE;
        }
    }

}

/***********************************************************************
@Function:    开锁事件处理
@Input:       (void)
@Output:      (void)
@Description: 发送开锁指令到CAN总线
@Author:      kevin
@Date:        2021-08-26
***********************************************************************/
static void sys_unlock_start_process(void)
{

    Intercom.unlock_status = UNLOCK_START_WAIT_ACK;
    Intercom.send_count = 3;
    send_can_cmd_encode(CMD_UNLOCK_START, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
    set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
}


/***********************************************************************
@Function:    关锁事件处理
@Input:       (void)
@Output:      (void)
@Description: 发送关锁指令到CAN总线
@Author:      kevin
@Date:        2021-08-26
***********************************************************************/
static void sys_unlock_end_process(void)
{

    Intercom.unlock_status = UNLOCK_END_WAIT_ACK;
    Intercom.send_count = 3;
    send_can_cmd_encode(CMD_UNLOCK_END, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
    set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
}


/***********************************************************************
@Function:    监控事件处理
@Input:       (HOME_ID) 房间监控事件
@Output:      (void)
@Description: 发送开始监控指令到CAN总线
@Author:      kevin
@Date:        2021-08-26
***********************************************************************/
static void sys_monitor_start_process(HOME_ID id)
{
    if(Intercom.monitor_status == MONITOR_IDLE||check_home_monitor_sent_reset(id)) {
        home_monitor_sent[id] = true;
        Intercom.monitor_status = MONITOR_START_WAIT_ACK;
        Intercom.send_count = 3;
        send_can_cmd_encode(CMD_MONITOR_START, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
        set_timer(TIMER2, TID_800mSEC, intercom_wait_ack);
    }
    //open_audio_video_ch(id);
}


/***********************************************************************
@Function:    监控事件处理
@Input:       (void)
@Output:      (void)
@Description: 发送结束监控指令到CAN总线
@Author:      kevin
@Date:        2021-08-26
***********************************************************************/
static void sys_monitor_end_process(void)
{

    Intercom.send_count = 3;
    //close_audio_video_ch(TOTAL_HOME_ID);
    send_can_cmd_encode(CMD_MONITOR_END, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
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
        sys_timer_process(ev->arg1);
        break;
    case EVENT_TYPE_CALL:
        sys_call_process(ev->arg1);
        break;
    case EVENT_TYPE_UNLOCK_START:
        sys_unlock_start_process();
        break;
    case EVENT_TYPE_UNLOCK_END:
        sys_unlock_end_process();
        break;
    case EVENT_TYPE_MONITOR_START:
        sys_monitor_start_process(ev->arg1);
        break;
    case EVENT_TYPE_MONITOR_END:
        sys_monitor_end_process();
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
        if(msg_event_get(&ev)) {
            msg_event_process(&ev);
        }
    }
}
