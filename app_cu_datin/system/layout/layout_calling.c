#include "ui_api.h"
#include "rom.h"
#include "layout_base.h"
#include <stdint.h>

#define CALL_NOTICE_MS 2000u
static bool manual_back;
static bool unavailable_visible;
static uint32_t unavailable_ms;
static unsigned int overlay_session;
static unsigned int hidden_session; // 手动收起整次会话
static unsigned int last_call_join; // 呼叫页已显示到哪一次加入
static STRING_ID shown_title;
static unsigned int shown_room;
static unsigned int shown_devices;

/*********************************************************************************************************
 * 函 数 名 : calling_icon_display
 * 功能说明 : 显示通话界面的图标控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 呼叫页与纯监控共用底标和 X / Back 提示
 *********************************************************************************************************/
static void calling_icon_display(void)
{
	taba_btn_display();

	// 沿用拨号页的 X 图标，文字和图标均放在底部 TABA 标志上方。
	bool english = language_get() == language_english;
	position key_pos = {{english ? 180 : 258, 145}, {42, 42}};
	position label_pos = {{english ? 226 : 164, 145}, {90, 42}};
	resource res = resource_get(ROM_R_IMG_CALL_PAGE_STAR_ICON_PNG);
	icon key;
	icon_init(&key, &key_pos, &res);
	icon_display(&key);
	text label;
	text_init(&label, &label_pos, 24);
	label.align = CENTER_MIDDLE;
	text_display(&label, font_str(STR_CALLING_BACK));
}

// 台数独立于标题和黄色退出房号。右上角固定到 y=44，0 表示尚无可靠总数。
static void calling_devices_display(unsigned int devices)
{
	if (shown_devices == devices)
		return;
	shown_devices = devices;
	bool english = language_get() == language_english;
	int width = english ? 218 : 192;
	int x = 468 - width;
	if (!devices)
	{
		position area = {{x, 8}, {width, 36}};
		gui_erase(&area, 0);
		return;
	}

	// 直接在 GUI 层画深蓝标签，不需要替换 ROM 图片。
	const position background[] = {
		{{x + 4, 8}, {width - 8, 36}},
		{{x + 2, 9}, {width - 4, 34}},
		{{x + 1, 10}, {width - 2, 32}},
		{{x, 12}, {width, 28}},
	};
	for (unsigned int i = 0; i < sizeof(background) / sizeof(background[0]); ++i)
		gui_erase(&background[i], 0xFF0B2552);

	// 按 ROM 实际字宽居中组合，最多 128 × 4 台。波斯语数字在左，位序不变。
	int value_width = devices < 10 ? 20 : devices < 100 ? 34 : 48;
	int margin = (width - (english ? 142 : 123) - value_width - 8) / 2;
	int value_x = english ? 468 - margin - value_width : x + margin;
	int label_x = english ? x : value_x + value_width + 7;
	position label_pos = {{label_x, 8}, {english ? value_x - 7 - x : 468 - label_x, 36}};
	position value_pos = {{value_x, 8}, {value_width, 36}};
	text label, value;
	text_init(&label, &label_pos, english ? 21 : 24);
	label.align = english ? RIGHT_MIDDLE : LEFT_MIDDLE;
	text_display(&label, font_str(STR_ACTIVE_DEVICES));
	char number[12];
	snprintf(number, sizeof(number), "%u", devices);
	text_init(&value, &value_pos, english ? 25 : 28);
	value.align = CENTER_MIDDLE;
	value.offset.y = english ? -2 : 2;
	value.font_color = 0xFF7AFFFF;
	text_display(&value, number);
}

static void calling_text_display(STRING_ID title, unsigned int left_room, unsigned int devices)
{
	calling_devices_display(devices);
	if (shown_title != title)
	{
		position pos = {{16, 44}, {448, 50}};
		text heading;
		gui_erase(&pos, 0);
		text_init(&heading, &pos, 36);
		heading.align = CENTER_MIDDLE;
		text_display(&heading, font_str(title));
		shown_title = title;
	}
	if (shown_room != left_room)
	{
		position pos = {{16, 94}, {448, 44}};
		gui_erase(&pos, 0);
		if (left_room)
		{
			char line[64];
			text notice;
			snprintf(line, sizeof(line), (const char *)font_str(STR_UNIT_LEFT), left_room);
			text_init(&notice, &pos, 26);
			notice.align = CENTER_MIDDLE;
			notice.font_color = 0xFFF5C612;
			text_display(&notice, line);
		}
		shown_room = left_room;
	}
}

static STRING_ID calling_title(void)
{
	return CallingClass.call_object == CALL_GUARD ? STR_CALLING_GUARD : STR_CALLING_USER;
}

static void calling_font_display(void)
{
	shown_title = STR_TOTAL;
	shown_room = 0;
	shown_devices = 0;
	calling_text_display(calling_title(), 0, 0);
}

static void calling_view_display(MONITOR_VIEW view, bool guard)
{
	// B5 只代表一块板空闲。查询期间保留上一帧，不短暂显示零台或提前切标题。
	STRING_ID title = guard ? STR_CALLING_GUARD : view.has_called ? STR_CALLING_USER : STR_MONITORING;
	if (view.checking && shown_title != STR_TOTAL)
		title = shown_title;
	unsigned int devices = view.checking && !view.unidentified ? shown_devices : view.active_devices;
	calling_text_display(title, view.left_room, devices);
}

static void overlay_clear(void)
{
	position screen = {{0, 0}, {480, 272}};
	gui_erase(&screen, 0);
}

bool monitor_overlay_hide(WidgetShowCallback redraw)
{
	if (!overlay_session)
		return false;
	hidden_session = overlay_session;
	overlay_session = 0;
	if (redraw)
	{
		overlay_clear();
		redraw();
	}
	return true;
}

// 纯监控借用原页的 GUI 层。无切页、无 B0、无音视频操作，保留原按键注册。
bool monitor_overlay_poll(WidgetShowCallback redraw)
{
	MONITOR_VIEW view = intercom_monitor_poll(true);
	// 呼叫页从拨号起算 120 秒，公共通道从最近一次 B4 起算，退页时可能仍在使用。
	// 自动退页后不重弹原画面；新加入可在同一会话重新显示，手动 X 仍生效。
	bool shown_in_call = view.join_serial && view.join_serial == last_call_join;
	if (!view.session || view.hidden_call || hidden_session == view.session || shown_in_call ||
		(view.checking && view.session != overlay_session))
	{
		monitor_overlay_hide(redraw);
		return false;
	}
	if (overlay_session != view.session)
	{
		overlay_session = view.session;
		overlay_clear();
		calling_icon_display();
		shown_title = STR_TOTAL;
		shown_room = 0;
		shown_devices = 0;
	}
	calling_view_display(view, false);
	return true;
}

static void layout_calling_init(void)
{
}

static void calling_back(void)
{
	// 即使本机退回拨号页，原监控仍可继续；同一次监控不马上再弹。
	manual_back = true;
	os_layout_goto(&layout_dial);
}

static void layout_calling_enter(void)
{
	standby_timer_close();
	manual_back = false;
	unavailable_visible = false;
	key_touch_handle_register(KEY_INDEX_STAR, KEY_STATE_DOWN, calling_back);
	CallingClass.widget_show.icon();
	CallingClass.widget_show.font();
	Intercom.call();
}

static void layout_calling_quit(void)
{
	unsigned int session = intercom_call_cancel(manual_back);
	if (manual_back)
		hidden_session = session;
	dial_home_id_init();
}

static void layout_calling_timer(void)
{
	CALL_STATUS status = intercom_call_poll();
	if (status == CALL_FINISHED)
	{
		os_layout_goto(&layout_dial);
		return;
	}
	if (status == CALL_UNAVAILABLE)
	{
		if (!unavailable_visible)
		{
			calling_text_display(STR_CALLING_UNAVAILABLE, 0, 0);
			unavailable_ms = os_get_ms();
			unavailable_visible = true;
		}
		else if ((uint32_t)os_get_ms() - unavailable_ms >= CALL_NOTICE_MS)
			os_layout_goto(&layout_dial);
		return;
	}
	bool active = status == CALL_ACTIVE || status == CALL_END_CHECK;
	MONITOR_VIEW view = intercom_monitor_poll(active);
	if (active && view.session)
	{
		hidden_session = 0; // X 后重新拨号并进入活动状态，取代上一次手动收起
		last_call_join = view.join_serial;
		calling_view_display(view, CallingClass.call_object == CALL_GUARD);
	}
	else if (!view.checking)
		// 重拨等待中只显示已经工作的端口；B0 和 AA 00 都不增加台数。
		calling_devices_display(view.active_devices);
}

STR_CallingClass CallingClass = {
	{calling_icon_display, calling_font_display, NULL, NULL, NULL},
	CALL_USER};

layout layout_calling = {
	.init = layout_calling_init,
	.enter = layout_calling_enter,
	.quit = layout_calling_quit,
	.timer = layout_calling_timer};
