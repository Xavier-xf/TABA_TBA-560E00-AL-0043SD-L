#include "ui_api.h"
#include "rom.h"
#include "layout_base.h"
#include "string.h"
#include <stdint.h>

#define CALL_NOTICE_MS 2000u
static bool notice_visible;
static uint32_t notice_ms;

/*********************************************************************************************************
 * 函 数 名 : calling_icon_display
 * 功能说明 : 显示通话界面的图标控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 主要显示taba按钮控件，无其他图标元素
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

/*************************************************************************
 * @brief  字符串逆序
 * @date   2022-11-02 15:38
 **************************************************************************/
/*********************************************************************************************************
 * 函 数 名 : reverse
 * 功能说明 : 将字符串进行逆序处理
 * 形    参 : left：字符串起始指针；right：字符串结束指针
 * 返 回 值 : 无
 * 备    注 : 用于波斯语数字显示的逆序处理，通过交换首尾字符实现逆序
 *********************************************************************************************************/
static void reverse(char *left, char *right)
{
	while (left < right)
	{
		char tmp = 0;
		tmp = *left;
		*left = *right;
		*right = tmp;
		left++;
		right--;
	}
}

static void calling_text_area_clear(void)
{
	position pos = {{90, 82}, {340, 60}};
	gui_erase(&pos, 0x00000000);
}

/*********************************************************************************************************
 * 函 数 名 : calling_ring_font_display
 * 功能说明 : 显示呼叫用户的文字提示信息，适配英语和波斯语布局
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 英语直接显示单元号，波斯语需将数字字符串逆序后显示，附带省略号排版适配
 *********************************************************************************************************/
static void calling_ring_font_display(void)
{
	unsigned int number = DialClass.home_id[0] * 1000 + DialClass.home_id[1] * 100 + DialClass.home_id[2] * 10 + DialClass.home_id[3];

	if (language_get() == language_english)
	{ /* 英语 */
		position pos = {{110, 86}, {310, 50}};
		text input_unit;
		char string[48];

		calling_text_area_clear();
		snprintf(string, sizeof(string), "%s NO.%u ...", (char *)font_str(STR_CALLING_USER), number);
		text_init(&input_unit, &pos, 36);
		input_unit.align = LEFT_TOP;
		text_display(&input_unit, string);
	}
	else
	{ /* 波斯语 */
		char arr[8] = {0};
		snprintf(arr, sizeof(arr), "%u", number);
		reverse(arr, arr + strlen(arr) - 1);

		position pos = {{110, 86}, {310, 50}};
		text input_unit;
		char string[48];
		calling_text_area_clear();
		text_init(&input_unit, &pos, 36);
		snprintf(string, sizeof(string), "%s %s", (char *)font_str(STR_CALLING_USER), arr);

		text_display(&input_unit, string);
	}
}

/*********************************************************************************************************
 * 函 数 名 : calling_guard_font_display
 * 功能说明 : 显示呼叫警卫的文字提示信息
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 文字位置(124,86)，尺寸310x50，字体大小36，左上对齐
 *********************************************************************************************************/
static void calling_guard_font_display(void)
{
	position pos = {{120, 86}, {310, 50}};
	text input_unit;

	calling_text_area_clear();
	text_init(&input_unit, &pos, 36);
	input_unit.align = LEFT_TOP;
	text_display(&input_unit, font_str(STR_CALLING_GUARD));
}

static void unavailable_font_display(void)
{
	position pos = {{95, 86}, {310, 50}};
	text notice;
	calling_text_area_clear();
	text_init(&notice, &pos, 36);
	notice.align = CENTER_TOP;
	text_display(&notice, font_str(STR_CALLING_UNAVAILABLE));
}

/*********************************************************************************************************
 * 函 数 名 : calling_font_display
 * 功能说明 : 根据呼叫对象显示对应的文字提示
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 呼叫用户显示单元号提示，呼叫警卫显示警卫提示，通过CallingClass.call_object判断
 *********************************************************************************************************/
static void calling_font_display(void)
{
	if (CallingClass.call_object == CALL_USER)
		calling_ring_font_display();
	else
		calling_guard_font_display();
}

/*********************************************************************************************************
 * 函 数 名 : layout_calling_init
 * 功能说明 : 通话布局的初始化函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 预留初始化接口，当前无具体初始化逻辑
 *********************************************************************************************************/
static void layout_calling_init(void)
{
}

static void calling_back(void)
{
	os_layout_goto(&layout_dial);
}

static void layout_calling_enter(void)
{
	// 呼叫页使用独立保护时间，不继承拨号页的 60 秒待机退出。
	standby_timer_close();
	notice_visible = false;
	key_touch_handle_register(KEY_INDEX_STAR, KEY_STATE_DOWN, calling_back);
	CallingClass.widget_show.icon();
	CallingClass.widget_show.font();
	Intercom.call();
}

static void layout_calling_quit(void)
{
	intercom_call_cancel();
	dial_home_id_init();
}

static void layout_calling_timer(void)
{
	CALL_STATUS status = intercom_call_poll();
	if (status == CALL_FINISHED)
	{
		calling_back();
		return;
	}
	// 工作信号在响铃时就会出现。持续显示 Calling，不假定已接听。
	if (status != CALL_UNAVAILABLE)
		return;
	if (!notice_visible)
	{
		unavailable_font_display();
		notice_ms = os_get_ms();
		notice_visible = true;
	}
	else if ((uint32_t)os_get_ms() - notice_ms >= CALL_NOTICE_MS)
		calling_back();
}

STR_CallingClass CallingClass = {
	{calling_icon_display, calling_font_display, NULL, NULL, NULL},
	CALL_USER};

layout layout_calling = {
	.init = layout_calling_init,
	.enter = layout_calling_enter,
	.quit = layout_calling_quit,
	.timer = layout_calling_timer};
