#include "intercom.h"
#include "uart.h"
#include "layout_base.h"
#include "gpio_control.h"
#include <stdint.h>
#include "string.h"
typedef enum
{
	INTERCOM_BUSINESS_NONE = 0,
	INTERCOM_BUSINESS_CALL,
	INTERCOM_BUSINESS_SET_HOME_ID,
	INTERCOM_BUSINESS_READ_HOME_ID,
	INTERCOM_BUSINESS_READ_MONITOR_STATUS,
	INTERCOM_BUSINESS_LOCAL_RESPONSE
} INTERCOM_BUSINESS_TYPE;

// UI 发起/取消业务，串口线程分派应答。收帧不持锁，状态变化和发帧按顺序处理。
static pthread_mutex_t intercom_lock = PTHREAD_MUTEX_INITIALIZER;
#define CALL_ACK_MS 3000u
#define CALL_START_MS 10000u
#define CALL_GUARD_MS 120000u
#define ACK_DRAIN_MS 300u
static struct
{
	CALL_STATUS status;
	unsigned int number;
	uint32_t sent_ms;
	uint32_t matched_ms;
	bool monitor_at_start;
	bool saw_start;
} outgoing;
static bool drain_ack;
static uint32_t cancelled_ms;
static struct ak_timeval monitor_query_start;
static struct ak_timeval g_monitor_2min_start_time = {0, 0};
static struct ak_timeval g_heartbeat_send_time = {0, 0};
static struct ak_timeval g_intercom_bus_active_time = {0, 0};
static struct ak_timeval g_intercom_bus_busy_start_time = {0, 0};
static struct ak_timeval g_intercom_bus_release_time = {0, 0};
static struct ak_timeval g_amplifier_reopen_time = {0, 0};
static bool g_heartbeat_started = false;
static bool g_intercom_bus_active_started = false;
static bool g_intercom_bus_busy_started = false;
static bool g_intercom_bus_release_started = false;
static bool g_intercom_bus_busy = false;
static bool g_amplifier_reopen_pending = false;
static INTERCOM_BUSINESS_TYPE g_intercom_business_type = INTERCOM_BUSINESS_NONE;
static void send_can_cmd_encode(unsigned char cmd, unsigned char data1, unsigned char data2, unsigned char data3, unsigned char data4);
static void intercom_business_begin(INTERCOM_BUSINESS_TYPE type)
{
	ak_get_ostime(&g_intercom_bus_busy_start_time);
	g_intercom_bus_busy_started = true;
	g_intercom_bus_release_started = false;
	g_intercom_bus_busy = true;
	g_intercom_business_type = type;
}

static void intercom_business_finish_delay(void)
{
	if (!g_intercom_bus_busy)
	{
		return;
	}
	ak_get_ostime(&g_intercom_bus_release_time);
	g_intercom_bus_release_started = true;
}

static void intercom_bus_busy_release(void)
{
	g_intercom_bus_busy = false;
	g_intercom_bus_busy_started = false;
	g_intercom_bus_release_started = false;
	g_intercom_business_type = INTERCOM_BUSINESS_NONE;
}

static void intercom_unlock_start_process(void)
{
	Intercom.send_cmd(CMD_ACK, 0x01, CMD_NULL, CMD_NULL, CMD_NULL);
	intercom_open_door(true);
}

static void intercom_unlock_end_process(void)
{
	Intercom.send_cmd(CMD_ACK, 0x01, CMD_NULL, CMD_NULL, CMD_NULL);
	intercom_open_door(false);
}

static void intercom_amplifier_reopen_cancel(void)
{
	g_amplifier_reopen_pending = false;
}

static void intercom_talk_output_close_then_reopen_amp(void)
{
	camera_led_gpio_control(false);
	camera_power_gpio_control(false);
	mic_mute_gpio_control(false);
	amplifier_gpio_control(false);
	ak_get_ostime(&g_amplifier_reopen_time);
	g_amplifier_reopen_pending = true;
}

static void intercom_amplifier_reopen_check(void)
{
	struct ak_timeval now_time;

	if (!g_amplifier_reopen_pending)
	{
		return;
	}

	ak_get_ostime(&now_time);
	if (ak_diff_ms_time(&now_time, &g_amplifier_reopen_time) >= INTERCOM_AMPLIFIER_REOPEN_DELAY_MS)
	{
		amplifier_gpio_control(true);
		g_amplifier_reopen_pending = false;
	}
}

// AA 00 没有来源和序号。快速退出后留出短暂的旧应答排空时间，不将其作为新呼叫依据。
static void defer_next_call(void)
{
	drain_ack = true;
	cancelled_ms = os_get_ms();
}

// 按键音只跟随本机呼叫页，不跟随公共监控通道。按键回调不等待串口锁。
static bool call_keys_muted;

bool intercom_call_mutes_keys(void)
{
	return __atomic_load_n(&call_keys_muted, __ATOMIC_RELAXED);
}

static void call_finish(CALL_STATUS result)
{
	if (Intercom.status == INT_WAIT_ACK)
		Intercom.status = INT_IDLE;
	__atomic_store_n(&call_keys_muted, false, __ATOMIC_RELAXED);
	outgoing.status = result;
}

static void intercom_monitor_start_process(void)
{
	Intercom.send_cmd(CMD_ACK, 0x01, CMD_NULL, CMD_NULL, CMD_NULL);
	Intercom.status = INT_TALK;
	if (outgoing.status == CALL_WAIT_ACK)
		outgoing.saw_start = true;
	else if (outgoing.status == CALL_MATCHED || outgoing.status == CALL_END_CHECK)
	{
		if (outgoing.status == CALL_MATCHED && !outgoing.monitor_at_start &&
			(uint32_t)os_get_ms() - outgoing.matched_ms >= CALL_START_MS)
			call_finish(CALL_UNAVAILABLE);
		else
			outgoing.status = CALL_ACTIVE;
	}
	intercom_amplifier_reopen_cancel();
	camera_led_gpio_control(true);
	camera_power_gpio_control(true);
	amplifier_gpio_control(true);
	mic_mute_gpio_control(true);

	ak_get_ostime(&g_monitor_2min_start_time);

	if (!outgoing.monitor_at_start && (outgoing.status == CALL_WAIT_ACK || outgoing.status == CALL_ACTIVE))
		__atomic_store_n(&call_keys_muted, true, __ATOMIC_RELAXED);
}

static void intercom_monitor_end_process(void)
{
	Intercom.send_cmd(CMD_ACK, 0x01, CMD_NULL, CMD_NULL, CMD_NULL);
	ak_sleep_ms(10);
	Intercom.send_cmd(CMD_READ_MONITOR_STATUS, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
	ak_get_ostime(&monitor_query_start);
	Intercom.status = INT_READ_MONITOR_STATUS;
	if (outgoing.status == CALL_ACTIVE)
		outgoing.status = CALL_END_CHECK;

	__atomic_store_n(&call_keys_muted, false, __ATOMIC_RELAXED);
}

// B7 只带通道和房号。串口线程收帧，页面定时器取整组结果，禁止逐帧写 UI。
#define HOME_READ_TIMEOUT_MS 300
static struct
{
	HOME_READ_STATUS status;
	unsigned char address;
	unsigned char channel;
	bool sent;
	bool waiting_ack;
	bool retried;
	bool received;
	unsigned int rooms[HOME_ID4];
	uint32_t sent_ms;
} home_read;

static void home_read_send(void)
{
	home_read.sent = true;
	home_read.sent_ms = os_get_ms();
	Intercom.send_cmd(CMD_READ_HOME_ID, home_read.channel, home_read.address, CMD_NULL, CMD_NULL);
}

// AA 00 不带地址、通道或房号。应答只触发回读，超时也只读，不重复写 Flash。
static void home_read_begin_channels(void)
{
	if (home_read.waiting_ack && Intercom.status == INT_SET_HOME_ID)
		Intercom.status = INT_IDLE;
	home_read.waiting_ack = false;
	home_read.channel = HOME_ID1;
	home_read.retried = false;
	home_read.received = false;
	home_read_send();
}

static void intercom_ack_process(unsigned char data1)
{
	if (data1 != 0x00)
		return;

	if (home_read.waiting_ack)
	{
		home_read_begin_channels();
		return;
	}
	// 仅在当前拨号的应答窗口接受一次。匹配不等于响铃或接听。
	uint32_t now = os_get_ms();
	if (outgoing.status == CALL_WAIT_ACK && now - outgoing.sent_ms < CALL_ACK_MS)
	{
		outgoing.matched_ms = now;
		outgoing.status = CALL_MATCHED;
		// B4 可能先于 AA 00 到达。已有监控不能单独使呼叫成功。
		if (outgoing.saw_start && Intercom.status == INT_TALK)
			outgoing.status = CALL_ACTIVE;
		else if (outgoing.saw_start && Intercom.status == INT_READ_MONITOR_STATUS)
			outgoing.status = CALL_END_CHECK;
		else if (outgoing.saw_start && Intercom.status == INT_IDLE)
			// 先收到开始和结束，空闲查询也已完成。迟到的确认不应重新等 10 秒。
			call_finish(CALL_FINISHED);
	}
}

static void home_read_finish(HOME_READ_STATUS status)
{
	home_read.status = status;
	if (g_intercom_business_type == INTERCOM_BUSINESS_READ_HOME_ID ||
		g_intercom_business_type == INTERCOM_BUSINESS_SET_HOME_ID)
		intercom_business_finish_delay();
}

void intercom_home_read_cancel(void)
{
	pthread_mutex_lock(&intercom_lock);
	if (home_read.waiting_ack)
	{
		defer_next_call();
		if (Intercom.status == INT_SET_HOME_ID)
			Intercom.status = INT_IDLE;
	}
	home_read.waiting_ack = false;
	if (home_read.status == HOME_READ_PENDING)
		home_read_finish(HOME_READ_IDLE);
	else
		home_read.status = HOME_READ_IDLE;
	pthread_mutex_unlock(&intercom_lock);
}

static void intercom_read_home_id(void)
{
	unsigned int number = HomeIdSetClass.branch_number;
	pthread_mutex_lock(&intercom_lock);
	if (home_read.status == HOME_READ_PENDING)
	{
		pthread_mutex_unlock(&intercom_lock);
		return;
	}
	if (number < 1 || number > BRANCH_NUMBER_MAX)
	{
		home_read_finish(HOME_READ_ERROR);
		pthread_mutex_unlock(&intercom_lock);
		return;
	}
	// 界面编号从 1 开始。四路读取、重试和写入共用本次选定的拨码地址。
	home_read.address = number - 1;
	home_read.status = HOME_READ_PENDING;
	// 退出后快速换地址时，先等上一条请求的应答窗口结束。
	if (home_read.sent && (uint32_t)os_get_ms() - home_read.sent_ms < HOME_READ_TIMEOUT_MS)
	{
		home_read.channel = 0;
	}
	else
	{
		home_read_begin_channels();
	}
	pthread_mutex_unlock(&intercom_lock);
}

static void intercom_read_home_id_process(unsigned char channel, unsigned char high, unsigned char low)
{
	if (home_read.status == HOME_READ_PENDING && channel >= HOME_ID1 && channel == home_read.channel)
	{
		home_read.received = true;
		if (high <= 99 && low <= 99)
		{
			home_read.rooms[channel - HOME_ID1] = high * 100 + low;
			if (channel == HOME_ID4)
			{
				home_read_finish(HOME_READ_ONLINE);
			}
			else
			{
				home_read.channel++;
				home_read.retried = false;
				home_read_send();
			}
		}
	}
}

HOME_READ_STATUS intercom_home_read_poll(unsigned int rooms[HOME_ID4])
{
	pthread_mutex_lock(&intercom_lock);
	if (home_read.status == HOME_READ_PENDING &&
		(uint32_t)os_get_ms() - home_read.sent_ms >= HOME_READ_TIMEOUT_MS)
	{
		if (!home_read.channel)
		{
			home_read_begin_channels();
		}
		else if (!home_read.retried)
		{
			home_read.retried = true;
			home_read_send();
		}
		else
		{
			home_read_finish(home_read.received ? HOME_READ_ERROR : HOME_READ_OFFLINE);
		}
	}
	HOME_READ_STATUS status = home_read.status;
	if (status == HOME_READ_ONLINE)
		memcpy(rooms, home_read.rooms, sizeof(home_read.rooms));
	pthread_mutex_unlock(&intercom_lock);
	return status;
}

static bool monitor_query_expired(void)
{
	struct ak_timeval now;
	ak_get_ostime(&now);
	return ak_diff_ms_time(&now, &monitor_query_start) >= 800;
}

static void intercom_read_monitor_status_process(unsigned char data1)
{
	// 串口可能阻塞至查询窗口以外，不能让迟到的 B9 恢复已经结束的监控。
	if (Intercom.status == INT_READ_MONITOR_STATUS && data1 == 1 && !monitor_query_expired())
	{
		Intercom.status = INT_TALK;
		if (outgoing.status == CALL_END_CHECK)
			outgoing.status = CALL_ACTIVE;
		LOG_WHITE("有楼层分支器监控\n");
	}
	intercom_business_finish_delay();
}

static void monitor_status_check(void)
{
	struct ak_timeval g_monitor_2min_end_time;

	if (Intercom.status == INT_READ_MONITOR_STATUS && monitor_query_expired())
	{
		Intercom.status = INT_IDLE;
		// 查询窗口内没有其他监控回复，只能确认公共通道释放，不能断言某户挂断。
		if (outgoing.status == CALL_END_CHECK)
			call_finish(CALL_FINISHED);
		intercom_talk_output_close_then_reopen_amp();
		intercom_business_finish_delay();
	}

	if (Intercom.status == INT_TALK)
	{
		ak_get_ostime(&g_monitor_2min_end_time);

		if (ak_diff_ms_time(&g_monitor_2min_end_time, &g_monitor_2min_start_time) >= MONITOR_2MIN_TIMEOUT_MS)
		{
			Intercom.status = INT_IDLE;
			if (outgoing.status == CALL_ACTIVE)
				call_finish(CALL_FINISHED);
			intercom_talk_output_close_then_reopen_amp();
			LOG_WHITE("Monitor 2 minutes timeout, force close!\n");
		}
		standby_timer_reset();
	}
}

static void intercom_mark_bus_activity(void)
{
	ak_get_ostime(&g_intercom_bus_active_time);
	g_intercom_bus_active_started = true;
}

static bool intercom_bus_busy_timed_out(struct ak_timeval *now_time)
{
	return g_intercom_bus_busy &&
		   g_intercom_bus_busy_started &&
		   ak_diff_ms_time(now_time, &g_intercom_bus_busy_start_time) >= INTERCOM_BUS_BUSY_TIMEOUT_MS;
}

static bool intercom_heartbeat_deferred(struct ak_timeval *now_time)
{
	if (!g_intercom_bus_busy)
	{
		return false;
	}
	if (!g_intercom_bus_release_started)
	{
		return true;
	}
	return ak_diff_ms_time(now_time, &g_intercom_bus_release_time) < INTERCOM_HEARTBEAT_DEFER_MS;
}

static void intercom_business_send_start(unsigned char cmd)
{
	switch (cmd)
	{
	case CMD_DIAL:
		intercom_business_begin(INTERCOM_BUSINESS_CALL);
		break;
	case CMD_SET_HOME_ID:
		intercom_business_begin(INTERCOM_BUSINESS_SET_HOME_ID);
		break;
	case CMD_READ_HOME_ID:
		if (g_intercom_business_type != INTERCOM_BUSINESS_READ_HOME_ID || g_intercom_bus_release_started)
		{
			intercom_business_begin(INTERCOM_BUSINESS_READ_HOME_ID);
		}
		break;
	case CMD_READ_MONITOR_STATUS:
		intercom_business_begin(INTERCOM_BUSINESS_READ_MONITOR_STATUS);
		break;
	}
}

static void intercom_business_state_check(void)
{
	if (!g_intercom_bus_busy)
	{
		return;
	}

	if (g_intercom_business_type == INTERCOM_BUSINESS_CALL &&
		Intercom.status != INT_WAIT_ACK)
	{
		intercom_business_finish_delay();
	}
}

static void intercom_heartbeat_check(void)
{
	struct ak_timeval now_time;

	ak_get_ostime(&now_time);
	intercom_business_state_check();
	if (intercom_bus_busy_timed_out(&now_time))
	{
		intercom_bus_busy_release();
	}
	if (intercom_heartbeat_deferred(&now_time))
	{
		return;
	}
	if (g_intercom_bus_busy)
	{
		intercom_bus_busy_release();
	}
	if (!g_heartbeat_started ||
		ak_diff_ms_time(&now_time, &g_heartbeat_send_time) >= INTERCOM_HEARTBEAT_INTERVAL_MS)
	{
		send_can_cmd_encode(CMD_HEARTBEAT, CMD_NULL, CMD_NULL, CMD_NULL, CMD_NULL);
		g_heartbeat_send_time = now_time;
		g_heartbeat_started = true;
	}
}

static void intercom_can_send_cmd(unsigned char cmd, unsigned char data1, unsigned char data2, unsigned char data3, unsigned char data4)
{
	if (cmd != CMD_HEARTBEAT)
	{
		intercom_mark_bus_activity();
		intercom_business_send_start(cmd);
	}
	send_can_cmd_encode(cmd, data1, data2, data3, data4);
}

void intercom_event_detect(void)
{
	unsigned char cmd, data1 = CMD_NULL, data2 = CMD_NULL, data3 = CMD_NULL, data4 = CMD_NULL;

	bool received = Intercom.receive_cmd(&cmd, &data1, &data2, &data3, &data4) == 1;
	pthread_mutex_lock(&intercom_lock);
	if (received)
	{
		intercom_mark_bus_activity();
		// LOG_WHITE("cmd = %#x  %#x, %#x, %#x, %#x \n", cmd, data1, data2, data3, data4);
		switch (cmd)
		{
		case CMD_UNLOCK_START:
			LOG_BLUE(">>> unlock start\n\r");
			intercom_business_begin(INTERCOM_BUSINESS_LOCAL_RESPONSE);
			intercom_unlock_start_process();
			intercom_business_finish_delay();
			break;
		case CMD_UNLOCK_END:
			LOG_BLUE(">>> unlock end\n\r");
			intercom_business_begin(INTERCOM_BUSINESS_LOCAL_RESPONSE);
			intercom_unlock_end_process();
			intercom_business_finish_delay();
			break;
		case CMD_MONITOR_START:
			LOG_BLUE(">>> monitor start\n\r");
			intercom_business_begin(INTERCOM_BUSINESS_LOCAL_RESPONSE);
			intercom_monitor_start_process();
			intercom_business_finish_delay();
			break;
		case CMD_MONITOR_END:
			LOG_BLUE(">>> monitor end\n\r");
			intercom_monitor_end_process();
			break;
		case CMD_SEND_HOME_ID:
			LOG_BLUE(">>>read to home id\n\r");
			intercom_read_home_id_process(data1, data2, data3);
			break;
		case CMD_SEND_MONITOR_STATUS:
			LOG_BLUE(">>>read to monitor status\n\r");
			intercom_read_monitor_status_process(data1);
			break;
		case CMD_ACK:
			// LOG_WHITE(">>>receive ack\n\r");
			intercom_ack_process(data1);
			break;
		}
	}

	intercom_heartbeat_check();
	monitor_status_check();
	intercom_amplifier_reopen_check();
	pthread_mutex_unlock(&intercom_lock);
}

/********************************************************************************
@Function:    CAN发送命令编码
@Input:       (unsigned char)  cmd：命令       data1-4 ：要发送的数据
@Output:      (void)
@Description: 将要发送的命令数据转化为标准协议
			  起始+长度+命令+数据+校验+结束
@Author:      kevin
@Date:        2021-09-24
*********************************************************************************/
static void send_can_cmd_encode(unsigned char cmd, unsigned char data1, unsigned char data2, unsigned char data3, unsigned char data4)
{

	char buf[10] = {0};
	unsigned char index = 0;
	unsigned char length = CMD_LENGTH_BASE;
	unsigned char check_code = 0;
	bool data1_null, data2_null, data3_null, data4_null;

	if (data1 != CMD_NULL)
	{
		length++;
		data1_null = false;
	}
	else
	{
		data1 = 0x00;
		data1_null = true;
	}

	if (data2 != CMD_NULL || cmd == CMD_SET_HOME_ID)
	{
		length++;
		data2_null = false;
	}
	else
	{
		data2 = 0x00;
		data2_null = true;
	}

	if (data3 != CMD_NULL || cmd == CMD_SET_HOME_ID)
	{
		length++;
		data3_null = false;
	}
	else
	{
		data3 = 0x00;
		data3_null = true;
	}

	if (data4 != CMD_NULL)
	{
		length++;
		data4_null = false;
	}
	else
	{
		data4 = 0x00;
		data4_null = true;
	}

	check_code = (length + cmd + data1 + data2 + data3 + data4) & 0xFF;

	buf[index] = CMD_START;
	index++;
	buf[index] = length;
	index++;
	buf[index] = cmd;
	index++;
	if (data1_null == false)
	{
		buf[index] = data1;
		index++;
	}
	if (data2_null == false)
	{
		buf[index] = data2;
		index++;
	}
	if (data3_null == false)
	{
		buf[index] = data3;
		index++;
	}
	if (data4_null == false)
	{
		buf[index] = data4;
		index++;
	}
	buf[index] = check_code;
	index++;
	buf[index] = CMD_END;

#if 0
	for (char i = 0; i <= index; i++)
	{
		printf("---------->> buf[%d] = %x\n\r", i, buf[i]);
	}
#endif
	uart_put(buf, (length + 0x02));
}

/**********************************************************************************
@Function:    CAN接收命令解码
@Input:       (unsigned char)  cmd：命令       data1-4 ：接收到的数据
@Output:      (char) return -1:接收到的命令不符合协议
					 return  1：接收的命令符合协议
@Description: 将接收到的数据进行解码，判断符合协议后赋值给命令和数据
@Author:      kevin
@Date:        2021-09-04
***********************************************************************************/
static char receive_can_cmd_decode(unsigned char *cmd, unsigned char *data1, unsigned char *data2, unsigned char *data3, unsigned char *data4)
{
	unsigned char buf[7], length;
	if (uart_get((char *)buf, 1) != 1 || buf[0] != CMD_START)
		return -1;
	ak_sleep_ms(10);
	if (uart_get((char *)&length, 1) != 1 || length < CMD_LENGTH_BASE || length > sizeof(buf))
		return -1;

	// 串口可能分段返回，整帧校验通过后再交给业务处理。
	int received = 0;
	while (received < length)
	{
		int n = uart_get((char *)buf + received, length - received);
		if (n <= 0)
			return -1;
		received += n;
	}
	if (buf[length - 1] != CMD_END || (buf[0] == CMD_SEND_HOME_ID && length != 6) ||
		(buf[0] == CMD_ACK && length != 4))
		return -1;
	unsigned char check = length;
	for (int i = 0; i < length - 2; ++i)
		check += buf[i];
	if (check != buf[length - 2])
		return -1;

	*cmd = buf[0];
	unsigned char *data[] = {data1, data2, data3, data4};
	for (int i = 0; i < length - CMD_LENGTH_BASE; ++i)
		*data[i] = buf[i + 1];
	return 1;
}

static void call_send_if_ready(uint32_t now)
{
	// 不打断 B5 后的总线查询，也不把上一笔改号/拨号的迟到回复当成本次回复。
	if ((drain_ack && now - cancelled_ms < ACK_DRAIN_MS) || Intercom.status == INT_READ_MONITOR_STATUS)
		return;
	drain_ack = false;
	unsigned int n = outgoing.number;
	outgoing.monitor_at_start = Intercom.status == INT_TALK;
	outgoing.saw_start = false;
	outgoing.sent_ms = now;
	outgoing.status = CALL_WAIT_ACK;
	if (!outgoing.monitor_at_start)
		Intercom.status = INT_WAIT_ACK;
	Intercom.send_cmd(CMD_DIAL, n / 1000, n / 100 % 10, n / 10 % 10, n % 10);
}

static void intercom_call_home_id(void)
{
	int number = 0;
	if (CallingClass.call_object == CALL_USER)
	{
		for (int i = 0; i < 4; ++i)
			number = number * 10 + DialClass.home_id[i];
	}
	else
		number = get_int_conf(ADMIN_CALL_NUMBER);

	pthread_mutex_lock(&intercom_lock);
	if (number <= 0 || number > 9999 || home_read.status == HOME_READ_PENDING || Intercom.status == INT_SET_HOME_ID)
		outgoing.status = CALL_UNAVAILABLE;
	else
	{
		outgoing.number = number;
		outgoing.status = CALL_QUEUED;
		outgoing.sent_ms = os_get_ms();
		call_send_if_ready(outgoing.sent_ms);
	}
	pthread_mutex_unlock(&intercom_lock);
}

CALL_STATUS intercom_call_poll(void)
{
	pthread_mutex_lock(&intercom_lock);
	uint32_t now = os_get_ms();
	uint32_t elapsed = now - outgoing.sent_ms;
	switch (outgoing.status)
	{
	case CALL_QUEUED:
		if (elapsed >= CALL_ACK_MS)
			call_finish(CALL_UNAVAILABLE);
		else
			call_send_if_ready(now);
		break;
	case CALL_WAIT_ACK:
		if (elapsed >= CALL_ACK_MS)
			call_finish(CALL_UNAVAILABLE);
		break;
	case CALL_MATCHED:
		// 同一分支器已有监控时，可能不会再发 B4。不能把旧监控的结束当作本户挂断。
		if (outgoing.monitor_at_start)
		{
			if (elapsed >= CALL_GUARD_MS ||
				(Intercom.status == INT_IDLE && now - outgoing.matched_ms >= CALL_START_MS))
				call_finish(CALL_FINISHED);
		}
		else if (now - outgoing.matched_ms >= CALL_START_MS)
			call_finish(CALL_UNAVAILABLE);
		break;
	case CALL_ACTIVE:
	case CALL_END_CHECK:
		if (elapsed >= CALL_GUARD_MS)
			call_finish(CALL_FINISHED);
		break;
	default:
		break;
	}
	CALL_STATUS status = outgoing.status;
	pthread_mutex_unlock(&intercom_lock);
	return status;
}

void intercom_call_cancel(void)
{
	pthread_mutex_lock(&intercom_lock);
	if (outgoing.status == CALL_WAIT_ACK)
		defer_next_call();
	// X 仅结束本地等待，不发送远端挂断，不关闭其他住户的音视频。
	call_finish(CALL_IDLE);
	pthread_mutex_unlock(&intercom_lock);
}

static HOME_WRITE_RESULT intercom_set_home_id(unsigned char channel, unsigned int room)
{
	if (channel < HOME_ID1 || channel > HOME_ID4 || !room || room >= UNIT_NUMBER_LIMIT)
		return HOME_WRITE_REJECTED;

	pthread_mutex_lock(&intercom_lock);
	if (home_read.status != HOME_READ_ONLINE)
	{
		pthread_mutex_unlock(&intercom_lock);
		return HOME_WRITE_REJECTED;
	}
	// Online 表示已读到四路房号，监控或查询占用期间仍不能发起写入。
	if (Intercom.status != INT_IDLE)
	{
		pthread_mutex_unlock(&intercom_lock);
		return HOME_WRITE_BUSY;
	}
	// 使用刚读完的分支器地址，等待应答期间不接受任何 B7。
	home_read.status = HOME_READ_PENDING;
	home_read.channel = 0;
	home_read.waiting_ack = true;
	home_read.sent_ms = os_get_ms();
	Intercom.status = INT_SET_HOME_ID;
	Intercom.send_cmd(CMD_SET_HOME_ID, channel, room >> 8, room & 0xff, home_read.address);
	pthread_mutex_unlock(&intercom_lock);
	return HOME_WRITE_STARTED;
}

STR_IntercomClass Intercom = {
	INT_IDLE,				// status
	intercom_can_send_cmd, // send_cmd
	receive_can_cmd_decode, // receive_cmd
	intercom_call_home_id,	// call
	intercom_set_home_id,	// set_id
	intercom_read_home_id,	// read_id
};
