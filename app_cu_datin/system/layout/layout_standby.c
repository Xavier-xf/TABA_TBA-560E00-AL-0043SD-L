#include "os_sys_api.h"
#include "ui_api.h"
#include "rom.h"
#include "layout_base.h"
#include "gpio_control.h"
#include "key_diag.h"

static analog_clock standy_clock;
static KEY_INDEX standby_held_key = KEY_INDEX_NONE;
static struct ak_timeval standby_key_press_start_time;

static void standby_clock_update(bool force)
{
	static int last_minute = -1;
	static int last_second = -1;
	static int last_date = -1;
	struct ak_date date;
	if (ak_get_localdate(&date) != AK_SUCCESS)
	{
		/* 进页时读取失败，下一次读到时间后仍需绘制整组时钟。 */
		if (force)
			last_minute = last_date = -1;
		return;
	}

	int minute = date.hour * 60 + date.minute;
	if (force || minute != last_minute || date.second != last_second)
	{
		analog_clock_update();
		last_second = date.second;
	}
	if (force || minute != last_minute)
	{
		/* 模拟钟的右边界为 x=359，数字时间独立擦除。 */
		position pos = {{364, 8}, {110, 54}};
		text clock_text;
		char value[16];
		snprintf(value, sizeof(value), "%02d:%02d", date.hour, date.minute);
		text_init(&clock_text, &pos, 32);
		clock_text.erase = true;
		text_display(&clock_text, value);
		last_minute = minute;
	}

	/* RTC 的月和日从 0 开始，换历和显示时均从 1 开始。 */
	if (date.month < 0 || date.month > 11 || date.day < 0 || date.day > 30)
		return;
	int today = date.year * 10000 + (date.month + 1) * 100 + date.day + 1;
	if (force || today != last_date)
	{
		bool persian = language_get() == language_persian;
		long ymd[3] = {date.year, date.month + 1, date.day + 1};
		if (persian)
			gregorian_to_jalali(date.year, date.month + 1, date.day + 1, ymd);

		position pos = {{364, 62}, {110, 34}};
		text date_text;
		char value[16];
		snprintf(value, sizeof(value), "%04ld/%02ld/%02ld", ymd[0], ymd[1], ymd[2]);
		text_init(&date_text, &pos, persian ? 24 : 20);
		date_text.erase = true;
		text_display(&date_text, value);
		last_date = today;
	}
}

/***
 * 描述: 返回息屏界面
 * 日期: 2022-08-15 15:29
 * 作者:
 ***/
void goto_layout_standby(void)
{
	os_layout_goto(&layout_standby);
}
static void layout_standby_enter(void)
{
	LOG_WHITE(">>> enter layout standby \n\r");
	standby_held_key = KEY_INDEX_NONE;
	amplifier_standby_begin();
	StandbyClass.data_init();
	KD_STAGE(KD_BACKGROUND, StandbyClass.bg_show());
	StandbyClass.key_register();
	standby_timer_close();

	KD_STAGE(KD_CLOCK, analog_clock_init(&standy_clock));
	KD_STAGE(KD_CLOCK, standby_clock_update(true));
}

static void layout_standby_quit(void)
{
	monitor_overlay_hide(NULL);
	LOG_WHITE(">>> quit layout standby  \n\r");
	/* Both clocks draw to the GUI layer. The TABA background stays in place. */
	standby_timer_open(0, NULL);

	amplifier_gpio_control(true);
	KD_STAGE(KD_CLOCK, analog_clock_deinit());
}

static void standby_bg_display(void)
{
	StandbyClass.bg_index = WELOCOME_BG;
}

static void standby_key0_up(void)
{

	dial_input_add_number(0);
	os_layout_goto(&layout_dial);
}

static void standby_key1_up(void)
{

	dial_input_add_number(1);
	os_layout_goto(&layout_dial);
}

static void standby_key2_up(void)
{

	dial_input_add_number(2);
	os_layout_goto(&layout_dial);
}

static void standby_key3_up(void)
{

	dial_input_add_number(3);
	os_layout_goto(&layout_dial);
}

static void standby_key4_up(void)
{

	dial_input_add_number(4);
	os_layout_goto(&layout_dial);
}

static void standby_key5_up(void)
{

	dial_input_add_number(5);
	os_layout_goto(&layout_dial);
}

static void standby_key6_up(void)
{

	dial_input_add_number(6);
	os_layout_goto(&layout_dial);
}

static void standby_key7_up(void)
{

	dial_input_add_number(7);
	os_layout_goto(&layout_dial);
}

static void standby_key8_up(void)
{

	dial_input_add_number(8);
	os_layout_goto(&layout_dial);
}

static void standby_key9_up(void)
{

	dial_input_add_number(9);
	os_layout_goto(&layout_dial);
}

static void standby_key_up_up(void)
{
}

static void standby_key_down_up(void)
{
}

static void standby_clock_redraw(void)
{
	standby_clock_update(true);
}

static void standby_key_star_down(void)
{
	monitor_overlay_hide(standby_clock_redraw);
	standby_held_key = KEY_INDEX_STAR;
	ak_get_ostime(&standby_key_press_start_time);
}

static void standby_key_pound_down(void)
{
	monitor_overlay_hide(standby_clock_redraw);
	standby_held_key = KEY_INDEX_POUND;
	ak_get_ostime(&standby_key_press_start_time);
}

/* 只响应待机页自己收到的按下事件，避免跨页松手误唤醒。 */
static void standby_key_check(KEY_INDEX key, KEY_STATE state)
{
	if (standby_held_key != key)
		return;

	struct ak_timeval now;
	ak_get_ostime(&now);
	if (ak_diff_ms_time(&now, &standby_key_press_start_time) >= PASSWORD_HOLD_MS)
	{
		standby_held_key = KEY_INDEX_NONE;
		if (key == KEY_INDEX_STAR && !unlock_password_is_set())
			return;
		PasswordClass.trigger_mode = key == KEY_INDEX_STAR ? INPUT_UNLOCK : INPUT_SETTING;
		os_layout_goto(&layout_password);
	}
	else if (state == KEY_STATE_UP)
	{
		standby_held_key = KEY_INDEX_NONE;
	}
}

static void standby_key_star_long(void)
{
	standby_key_check(KEY_INDEX_STAR, KEY_STATE_LONG_DOWN);
}

static void standby_key_star_up(void)
{
	standby_key_check(KEY_INDEX_STAR, KEY_STATE_UP);
}

static void standby_key_pound_long(void)
{
	standby_key_check(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN);
}

static void standby_key_pound_up(void)
{
	standby_key_check(KEY_INDEX_POUND, KEY_STATE_UP);
}

static void standby_key_guard_up(void)
{
	CallingClass.call_object = CALL_GUARD;
	os_layout_goto(&layout_calling);
}

static void standby_key_ring_up(void)
{
	os_layout_goto(&layout_dial);
}

static void standby_key_register(void)
{

	key_touch_handle_register(KEY_INDEX_0, KEY_STATE_DOWN, standby_key0_up);
	key_touch_handle_register(KEY_INDEX_1, KEY_STATE_DOWN, standby_key1_up);
	key_touch_handle_register(KEY_INDEX_2, KEY_STATE_DOWN, standby_key2_up);
	key_touch_handle_register(KEY_INDEX_3, KEY_STATE_DOWN, standby_key3_up);
	key_touch_handle_register(KEY_INDEX_4, KEY_STATE_DOWN, standby_key4_up);
	key_touch_handle_register(KEY_INDEX_5, KEY_STATE_DOWN, standby_key5_up);
	key_touch_handle_register(KEY_INDEX_6, KEY_STATE_DOWN, standby_key6_up);
	key_touch_handle_register(KEY_INDEX_7, KEY_STATE_DOWN, standby_key7_up);
	key_touch_handle_register(KEY_INDEX_8, KEY_STATE_DOWN, standby_key8_up);
	key_touch_handle_register(KEY_INDEX_9, KEY_STATE_DOWN, standby_key9_up);
	key_touch_handle_register(KEY_INDEX_UP, KEY_STATE_DOWN, standby_key_up_up);
	key_touch_handle_register(KEY_INDEX_DOWN, KEY_STATE_DOWN, standby_key_down_up);

	key_touch_handle_register(KEY_INDEX_STAR, KEY_STATE_DOWN, standby_key_star_down);
	key_touch_handle_register(KEY_INDEX_STAR, KEY_STATE_LONG_DOWN, standby_key_star_long);
	key_touch_handle_register(KEY_INDEX_STAR, KEY_STATE_UP, standby_key_star_up);

	key_touch_handle_register(KEY_INDEX_POUND, KEY_STATE_UP, standby_key_pound_up);
	key_touch_handle_register(KEY_INDEX_POUND, KEY_STATE_LONG_DOWN, standby_key_pound_long);
	key_touch_handle_register(KEY_INDEX_POUND, KEY_STATE_DOWN, standby_key_pound_down);

	key_touch_handle_register(KEY_INDEX_GUARD, KEY_STATE_DOWN, standby_key_guard_up);
	key_touch_handle_register(KEY_INDEX_RING, KEY_STATE_DOWN, standby_key_ring_up);
}

static void standby_data_init(void)
{
	SettingsClass.cur_focus = SYSTEM_SET_FOCUS;
	SystemSetClass.cur_focus.main = LANGUAGE_SET_FOCUS;
	SystemSetClass.cur_focus.layer = SYSTEM_SET_MAIN_LAYER;
}

static void layout_standby_timer(void)
{
	if (standby_held_key == KEY_INDEX_NONE)
	{
		amplifier_standby_poll();
		if (monitor_overlay_poll(standby_clock_redraw))
			return;
	}
	standby_clock_update(false);
}

static void layout_standy_init(void)
{
	printf("初始化待机室界面...\n");
	// 加载时钟相关资源
	resource bg_res = resource_get(ROM_R_IMG_CLOCK_CLOCK_PNG);	 // 时钟背景
	resource dot_res = resource_get(ROM_R_IMG_CLOCK_POINT_PNG);	 // 时钟点
	resource hour_res = resource_get(ROM_R_IMG_CLOCK_HOUR_PNG);	 // 小时指针
	resource min_res = resource_get(ROM_R_IMG_CLOCK_MINUTE_PNG); // 分钟指针
	resource sec_res = resource_get(ROM_R_IMG_CLOCK_S_PNG);		 // 秒针

	// 配置时钟结构体参数
	standy_clock.bg_res = bg_res;
	standy_clock.dot_res = dot_res;
	standy_clock.hour_res = hour_res;
	standy_clock.min_res = min_res;
	standy_clock.sec_res = sec_res;
	standy_clock.hour_center_y = 56; // 小时指针中心点Y坐标
	standy_clock.min_center_y = 67;	 // 分钟指针中心点Y坐标
	standy_clock.sec_center_y = 85;	 // 秒针中心点Y坐标

	// 检查资源是否有效
	LOG_WHITE("bg_res id: %ld, size: %d\n\r", bg_res.id, bg_res.size);
	LOG_WHITE("hour_res id: %ld, size: %d\n\r", hour_res.id, hour_res.size);
	position pos = {{121, 16}, {238, 238}};
	standy_clock.pos = pos;
}

STR_StandbyClass StandbyClass = {
	standby_bg_display,
	standby_key_register,
	standby_data_init,
	WELOCOME_BG,
};

layout layout_standby = {

	.init = layout_standy_init,
	.enter = layout_standby_enter,
	.quit = layout_standby_quit,
	.timer = layout_standby_timer};
