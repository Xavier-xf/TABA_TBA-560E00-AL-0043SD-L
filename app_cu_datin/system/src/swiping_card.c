#include "layout_base.h"
#include "gpio_control.h"
#include "uart.h"
#include "leo_audio_play.h"
#include <stdint.h>
#include <string.h>

#define FRAME_SIZE CARD_RAW_SIZE

// 路由、分片和待领取的整帧共用一把锁。切换房号/页面时不沿用上一状态的卡。
static pthread_mutex_t reader_lock = PTHREAD_MUTEX_INITIALIZER;
static ReaderMode route = READER_DOOR;
static CardRecord pending;
static unsigned char frame[FRAME_SIZE];
static int used;
static bool discard_frame;

void card_reader_route(ReaderMode mode, int unit)
{
	pthread_mutex_lock(&reader_lock);
	route = mode;
	// 读完再丢弃跨页面的半帧，不能把它的尾部当作下一张卡的开头。
	if (used)
		discard_frame = true;
	pending = (CardRecord){.unit = unit};
	pthread_mutex_unlock(&reader_lock);
}

bool card_reader_take(CardRecord *event)
{
	pthread_mutex_lock(&reader_lock);
	bool available = pending.id[0] != 0;
	if (available)
	{
		*event = pending;
		pending.id[0] = 0;
	}
	pthread_mutex_unlock(&reader_lock);
	return available;
}

static void handle_frame(uint32_t now)
{
	static const char hex[] = "0123456789abcdef";
	static uint32_t door_at, door_delay, last_scan;
	static char last_id[CARD_ID_SIZE];
	char id[CARD_ID_SIZE] = "ID:";
	for (int i = 0; i < FRAME_SIZE; ++i)
	{
		id[3 + 2 * i] = hex[frame[i] >> 4];
		id[4 + 2 * i] = hex[frame[i] & 15];
	}
	// 同一张卡停在读头上时，离开管理页、关闭弹窗也不能变成另一笔操作。
	bool repeated = !strcmp(id, last_id) && now - last_scan < 500;
	memcpy(last_id, id, sizeof(id));
	last_scan = now;
	if (route != READER_DOOR)
	{
		if (!repeated && route != READER_BLOCKED && !pending.id[0])
			memcpy(pending.id, id, sizeof(id));
		return;
	}
	if (repeated || now - door_at < door_delay)
		return;
	standby_timer_reset();
	bool registered = card_registered(id);
	if (registered && card_open_door_pulse())
		swiping_card_sound_play();
	else
		warn_sound_play();
	door_at = now;
	door_delay = registered ? 1000 : 300;
}

void swiping_card_event_detect(int card_fd_serial)
{
	static uint32_t last_part;
	pthread_mutex_lock(&reader_lock);
	uint32_t now = os_get_ms();
	if (now - last_part >= 100)
	{
		used = 0;
		discard_frame = false;
	}
	// 串口任务每 10 ms 轮询；非阻塞读取，避免持锁等待 100 ms 挡住按键。
	int n = uart_receive(card_fd_serial, (char *)frame + used, FRAME_SIZE - used, 0);
	if (n > 0 && n <= FRAME_SIZE - used)
	{
		last_part = now;
		used += n;
		if (used == FRAME_SIZE)
		{
			used = 0;
			if (!discard_frame)
				handle_frame(now);
			discard_frame = false;
		}
	}
	pthread_mutex_unlock(&reader_lock);
}
