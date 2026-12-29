#include ".\include\interrupt.h"
#include ".\include\REG_MG82F6D64.H"
#include "string.h"
#include ".\include\msg_event.h"
#include ".\include\kevin_function.h"




/*==============================================================================
author: Dary.
date : 	2020年3月13日19:16:26
func :	Timer
==============================================================================*/

uint16_t     timer0_cnt;

void Timer0_Interrupt_Enable(uint16_t uSecTime)
{
	TMOD |= 0x01;  
	timer0_cnt = 65536 - uSecTime;	 

	TH0 = (uint8_t)(timer0_cnt >> 8);
	TL0 = (uint8_t)(timer0_cnt);

	ET0 = 1;	//开启定时器
	TR0 = 1;	//开启中断
}

// Timer0 counts elapsed time even while the foreground waits for UART bytes.
static volatile uint16_t tick_1msec;
volatile uint8_t monitor_tick_10ms;
static uint8_t divider;
static uint16_t last_ms, watchdog_ms;
uint32_t cpu_count = 1;
TIMER Timer[TIMER_TOTAL];

void TIMER0_Int(void) interrupt 1 // Timer0, 1 ms
{
    uint8_t sfrpi_backup = SFRPI;
    TH0 = (uint8_t)(timer0_cnt >> 8);
    TL0 = (uint8_t)timer0_cnt;
    ++tick_1msec;
    if(++divider == 10) {
        divider = 0;
        ++monitor_tick_10ms;
    }
    SFRPI = sfrpi_backup;
}

uint16_t timer_now_ms(void)
{
    uint16_t now;
    uint8_t enabled = ET0;
    // A 16-bit read is not atomic on this MCU. Leave the UART interrupt enabled.
    ET0 = 0;
    now = tick_1msec;
    ET0 = enabled;
    return now;
}

void set_timer_init(void)
{
    ET0 = 0;
    tick_1msec = last_ms = watchdog_ms = 0;
    monitor_tick_10ms = divider = 0;
    cpu_count = 1;
    memset(Timer, 0, sizeof(Timer));
    Timer0_Interrupt_Enable(1000);
}

void kill_timer(uint8_t id)
{
    if(id >= TIMER_TOTAL) return;
    ++Timer[id].generation;
    Timer[id].wCount = 0;
    Timer[id].func = NULL;
}

void set_timer(uint8_t id, uint16_t Interval, void (*func)(void))
{
    if(id >= TIMER_TOTAL) return;
    kill_timer(id);
    if(!Interval || !func) return;
    Timer[id].sampled_ms = timer_now_ms();
    Timer[id].wCount = Interval;
    Timer[id].func = func;
}

void sys_timer_check(void)
{
    uint8_t id;
    uint16_t ticks;
    uint16_t now = timer_now_ms();
    Event event;

    if(now == last_ms) return;
    cpu_count += (uint16_t)(now - last_ms);
    last_ms = now;
    if((uint16_t)(now - watchdog_ms) >= 110u) {
        watchdog_ms = now;
        WDTCR = (0xe6 | 0x10);
    }

    for(id = TIMER0; id < TIMER_TOTAL; ++id) {
        if(!Timer[id].wCount) continue;
        // Anchor at set_timer(), not the previous loop: a timer armed after a
        // blocking receive must not be charged for time before it existed.
        ticks = (uint16_t)(now - Timer[id].sampled_ms);
        if(ticks < 10u) continue;
        ticks /= 10u;
        if(ticks < Timer[id].wCount) {
            Timer[id].wCount -= ticks;
            Timer[id].sampled_ms += ticks * 10u;
            continue;
        }
        event.type = EVENT_TYPE_TIMER;
        event.arg1 = id;
        event.arg2 = Timer[id].generation;
        // Keep an expired timer armed until there is room in the queue.
        if(msg_event_post(&event) == 0) Timer[id].wCount = 0;
    }
}

void sys_timer_process(enum SetTimerID id, uint16_t generation)
{
    void (*func)(void);
    if(id >= TIMER_TOTAL || generation != Timer[id].generation ||
       Timer[id].wCount || !Timer[id].func) return;
    func = Timer[id].func;
    Timer[id].func = NULL;  // consume once; the callback may re-arm this slot
    func();
}

void delay_ms(uint16_t time)
{
    uint16_t start = timer_now_ms();
    while((uint16_t)(timer_now_ms() - start) < time);
}
