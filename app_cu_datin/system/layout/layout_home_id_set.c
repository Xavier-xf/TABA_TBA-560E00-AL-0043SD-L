#include "ui_api.h"
#include "rom.h"
#include "layout_base.h"
#include "string.h"
#include "intercom.h"
#include "key_diag.h"

// 房号设置焦点位置数组（4个输入框的坐标和尺寸）
static const position HomeIdSetFocusPos[HOME_ID_SET_TOTAL_DIALOG_BOX] =
	{
		{{24, 113}, {92, 60}},
		{{140, 113}, {92, 60}},
		{{256, 113}, {92, 60}},
		{{372, 113}, {92, 60}}};

static HOME_READ_STATUS read_status = HOME_READ_IDLE;
static void home_id_read_start(void);
static void home_id_read_status_display(void);
static unsigned char home_id_set_status_show_count;

// 仅页面线程操作。串口层锁定刚读过的分支器地址，页面锁定这一次修改。
static struct
{
	bool active;
	ENUM_HOME_ID_SET_DIALOG_BOX slot;
	unsigned int original;
	unsigned int target;
	bool previous;
} pending_save;

static void OUT_font_display(void)
{
	bool persian = language_get() == language_persian;
	position label_pos = {{24, 15}, {persian ? 116 : 70, 40}};
	position num_pos = {{persian ? 142 : 96, 15}, {46, 40}};
	char num_str[16];
	text system_set;

	snprintf(num_str, sizeof(num_str), "%d", HomeIdSetClass.branch_number);
	text_init(&system_set, &label_pos, 24);
	system_set.align = LEFT_MIDDLE;
	text_display(&system_set, font_str(STR_HOME_ID_OUT_ID));

	text_init(&system_set, &num_pos, 24);
	system_set.align = LEFT_MIDDLE;
	text_display(&system_set, num_str);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m1_font_display
 * 功能说明 : 显示房号设置M1输入框的标题文字
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 定位在(24,59)，字体大小20
 *********************************************************************************************************/
static void home_id_set_m1_font_display(void)
{
	position pos = {{24, 59}, {92, 50}};
	text m1_text;

	text_init(&m1_text, &pos, 20);
	text_display(&m1_text, font_str(STR_HOME_ID_SET_M1));
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m2_font_display
 * 功能说明 : 显示房号设置M2输入框的标题文字
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 定位在(140,59)，字体大小20
 *********************************************************************************************************/
static void home_id_set_m2_font_display(void)
{
	position pos = {{140, 59}, {92, 50}};
	text m2_text;

	text_init(&m2_text, &pos, 20);
	text_display(&m2_text, font_str(STR_HOME_ID_SET_M2));
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m3_font_display
 * 功能说明 : 显示房号设置M3输入框的标题文字
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 定位在(256,59)，字体大小20
 *********************************************************************************************************/
static void home_id_set_m3_font_display(void)
{
	position pos = {{256, 59}, {92, 50}};
	text m3_text;

	text_init(&m3_text, &pos, 20);
	text_display(&m3_text, font_str(STR_HOME_ID_SET_M3));
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m4_font_display
 * 功能说明 : 显示房号设置M4输入框的标题文字
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 定位在(372,59)，字体大小20
 *********************************************************************************************************/
static void home_id_set_m4_font_display(void)
{
	position pos = {{372, 59}, {92, 50}};
	text m4_text;

	text_init(&m4_text, &pos, 20);
	text_display(&m4_text, font_str(STR_HOME_ID_SET_M4));
}

static const position prompt_area = {{380, 15}, {92, 40}};
static const position limit_popup_area = {{0, 151}, {480, 84}};
static const position limit_text_area = {{16, 168}, {448, 50}};

static void home_id_set_dialog_display(void);
static void display_current_home_id_set_focus(void);
static void home_id_set_icon_display(void);

static void home_id_set_status_prompt_close(void)
{
	if (HomeIdSetClass.set_status == HOME_ID_SET_STATUS_NONE)
		return;
	bool was_limit = HomeIdSetClass.set_status == HOME_ID_SET_STATUS_LIMIT;
	HomeIdSetClass.set_status = HOME_ID_SET_STATUS_NONE;
	home_id_set_status_show_count = 0;
	if (was_limit)
	{
		gui_erase(&limit_popup_area, 0x00);
		home_id_set_dialog_display();
		display_current_home_id_set_focus();
		home_id_set_icon_display();
	}
	else
	{
		gui_erase(&prompt_area, 0x00);
	}
}

static void home_id_set_prompt(SET_HOME_ID_STATUS result)
{
	text label;
	HomeIdSetClass.set_status = result;
	home_id_set_status_show_count = 0;
	if (result == HOME_ID_SET_STATUS_LIMIT)
	{
		icon popup;
		resource box_res = resource_get(ROM_R_IMG_CARD_MANEAGE_DIALOG_BOX_PNG);
		icon_init(&popup, &limit_popup_area, &box_res);
		icon_display(&popup);
		text_init(&label, &limit_text_area, 20);
		label.font_color = 0xFFFED606;
		text_display(&label, font_str(STR_HOME_ID_SET_LIMIT));
		return;
	}
	text_init(&label, &prompt_area, 20);
	if (result != HOME_ID_SET_STATUS_SUCCESS)
		label.font_color = 0xFFFED606;
	STRING_ID message = STR_HOME_ID_SET_FAIL;
	if (result == HOME_ID_SET_STATUS_SUCCESS)
		message = STR_HOME_ID_SET_SUCCESS;
	else if (result == HOME_ID_SET_STATUS_EXISTED)
		message = STR_HOME_ID_SET_EXISTED;
	else if (result == HOME_ID_SET_STATUS_BUSY)
		message = STR_HOME_ID_SET_BUSY;
	text_display(&label, font_str(message));
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_font_display
 * 功能说明 : 批量显示所有房号设置输入框的标题文字
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 依次调用M1-M4的标题显示函数
 *********************************************************************************************************/
static void home_id_set_font_display(void)
{
	OUT_font_display();
	home_id_set_m1_font_display();
	home_id_set_m2_font_display();
	home_id_set_m3_font_display();
	home_id_set_m4_font_display();
}
static void home_id_set_icon_display(void)
{
	taba_btn_display();
}
/*********************************************************************************************************
 * 函 数 名 : clear_prev_home_id_set_focus
 * 功能说明 : 清除上一个焦点输入框的高亮显示
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 根据当前焦点位置清除对应区域的焦点图标
 *********************************************************************************************************/
static void clear_prev_home_id_set_focus(void)
{
	gui_erase(&HomeIdSetFocusPos[HomeIdSetClass.cur_focus], 0x00);
}

/*********************************************************************************************************
 * 函 数 名 : display_current_home_id_set_focus
 * 功能说明 : 显示当前焦点输入框的高亮图标
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 加载焦点图标资源并显示在当前焦点位置
 *********************************************************************************************************/
static void display_current_home_id_set_focus(void)
{
	icon focus;

	resource res = resource_get(ROM_R_IMG_ROOM_ID_SET_FOCUS_PNG);
	icon_init(&focus, &HomeIdSetFocusPos[HomeIdSetClass.cur_focus], &res);
	icon_display(&focus);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_focus_display
 * 功能说明 : 初始化显示房号设置的焦点相关元素
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 先显示标签按钮，再显示当前焦点
 *********************************************************************************************************/
static void home_id_set_focus_display(void)
{
	display_current_home_id_set_focus();
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_dialog_display
 * 功能说明 : 显示所有4个房号设置输入框的对话框
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 依次显示M1-M4输入框的对话框控件
 *********************************************************************************************************/
static void home_id_set_dialog_display(void)
{
	widget_dialog_box_display(HomeIdSetClass.dialog_box[HOME_ID_SET_M1_DIALOG_BOX]);
	widget_dialog_box_display(HomeIdSetClass.dialog_box[HOME_ID_SET_M2_DIALOG_BOX]);
	widget_dialog_box_display(HomeIdSetClass.dialog_box[HOME_ID_SET_M3_DIALOG_BOX]);
	widget_dialog_box_display(HomeIdSetClass.dialog_box[HOME_ID_SET_M4_DIALOG_BOX]);
}

/*********************************************************************************************************
 * 函 数 名 : display_prev_home_id_set_dialog
 * 功能说明 : 显示上一个焦点对应的房号输入框对话框
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 根据当前焦点位置显示对应对话框
 *********************************************************************************************************/
static void display_prev_home_id_set_dialog(void)
{
	widget_dialog_box_display(HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]);
}

/*********************************************************************************************************
 * 函 数 名 : goto_prev_home_id_set_focus
 * 功能说明 : 将焦点切换到上一个房号输入框
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : M1→M4，M2→M1，M3→M2，M4→M3 循环切换
 *********************************************************************************************************/
static void goto_prev_home_id_set_focus(void)
{
	switch (HomeIdSetClass.cur_focus)
	{
	case HOME_ID_SET_M1_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M4_DIALOG_BOX;
		break;
	case HOME_ID_SET_M2_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M1_DIALOG_BOX;
		break;
	case HOME_ID_SET_M3_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M2_DIALOG_BOX;
		break;
	case HOME_ID_SET_M4_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M3_DIALOG_BOX;
		break;
	default:
		break;
	}
}

/*********************************************************************************************************
 * 函 数 名 : goto_next_home_id_set_focus
 * 功能说明 : 将焦点切换到下一个房号输入框
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : M1→M2，M2→M3，M3→M4，M4→M1 循环切换
 *********************************************************************************************************/
static void goto_next_home_id_set_focus(void)
{
	switch (HomeIdSetClass.cur_focus)
	{
	case HOME_ID_SET_M1_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M2_DIALOG_BOX;
		break;
	case HOME_ID_SET_M2_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M3_DIALOG_BOX;
		break;
	case HOME_ID_SET_M3_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M4_DIALOG_BOX;
		break;
	case HOME_ID_SET_M4_DIALOG_BOX:
		HomeIdSetClass.cur_focus = HOME_ID_SET_M1_DIALOG_BOX;
		break;

	default:
		break;
	}
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_dialog_box_font_change
 * 功能说明 : 根据输入框光标位置更新显示的数字字符串
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 光标位置0清空，1-4位依次拼接对应数字（带空格分隔）
 *********************************************************************************************************/
static void home_id_set_dialog_box_font_change(void)
{
	switch (HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->cursor.index)
	{
	case 0:
		memset(HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->font.string1, 0, 10);
		break;
	case 1:
		sprintf(HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->font.string1,
				"%d",
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][0]);
		break;
	case 2:
		sprintf(HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->font.string1,
				"%d %d",
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][0],
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][1]);
		break;
	case 3:
		sprintf(HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->font.string1,
				"%d %d %d",
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][0],
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][1],
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][2]);
		break;
	case 4:
		sprintf(HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->font.string1,
				"%d %d %d %d",
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][0],
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][1],
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][2],
				HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][3]);
		break;
	}
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_sub_number
 * 功能说明 : 房号输入框退格（删除最后一位数字）
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 光标位置>0时，清空当前位并将光标左移，更新显示字符串
 *********************************************************************************************************/
static void home_id_set_sub_number(void)
{
	unsigned char index = HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->cursor.index;

	if (index > 0)
	{
		unsigned char delete_index = index - 1;

		HomeIdSetClass.show_id[HomeIdSetClass.cur_focus][delete_index] = 0;
		HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->cursor.index--;
		home_id_set_dialog_box_font_change();
	}
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_input_number_display
 * 功能说明 : 更新显示当前焦点输入框的数字和焦点图标
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 先显示对话框，再显示焦点图标
 *********************************************************************************************************/
static void home_id_set_input_number_display(void)
{
	widget_dialog_box_display(HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]);
	display_current_home_id_set_focus();
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_add_number
 * 功能说明 : 向当前焦点输入框添加指定数字
 * 形    参 : number - 要添加的数字（0-9）
 * 返 回 值 : 无
 * 备    注 : 光标未到最大值时，存入数字并右移光标，更新显示
 *********************************************************************************************************/
static void home_id_set_add_number(unsigned char number)
{
	if (read_status != HOME_READ_ONLINE || HomeIdSetClass.layer != LAYER_MAIN)
		return;
	home_id_set_status_prompt_close();
	int slot = HomeIdSetClass.cur_focus;
	STR_Cursor *cursor = &HomeIdSetClass.dialog_box[slot]->cursor;
	if (cursor->index <= cursor->max_index)
	{
		HomeIdSetClass.show_id[slot][cursor->index++] = number;
		home_id_set_dialog_box_font_change();
		home_id_set_input_number_display();
	}
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key0_up
 * 功能说明 : 数字键0的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字0
 *********************************************************************************************************/
static void home_id_set_key0_up(void)
{
	home_id_set_add_number(0);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key1_up
 * 功能说明 : 数字键1的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字1
 *********************************************************************************************************/
static void home_id_set_key1_up(void)
{
	home_id_set_add_number(1);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key2_up
 * 功能说明 : 数字键2的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字2
 *********************************************************************************************************/
static void home_id_set_key2_up(void)
{
	home_id_set_add_number(2);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key3_up
 * 功能说明 : 数字键3的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字3
 *********************************************************************************************************/
static void home_id_set_key3_up(void)
{
	home_id_set_add_number(3);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key4_up
 * 功能说明 : 数字键4的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字4
 *********************************************************************************************************/
static void home_id_set_key4_up(void)
{
	home_id_set_add_number(4);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key5_up
 * 功能说明 : 数字键5的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字5
 *********************************************************************************************************/
static void home_id_set_key5_up(void)
{
	home_id_set_add_number(5);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key6_up
 * 功能说明 : 数字键6的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字6
 *********************************************************************************************************/
static void home_id_set_key6_up(void)
{
	home_id_set_add_number(6);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key7_up
 * 功能说明 : 数字键7的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字7
 *********************************************************************************************************/
static void home_id_set_key7_up(void)
{
	home_id_set_add_number(7);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key8_up
 * 功能说明 : 数字键8的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字8
 *********************************************************************************************************/
static void home_id_set_key8_up(void)
{
	home_id_set_add_number(8);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key9_up
 * 功能说明 : 数字键9的按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 向当前焦点输入框添加数字9
 *********************************************************************************************************/
static void home_id_set_key9_up(void)
{
	home_id_set_add_number(9);
}

/*********************************************************************************************************
 * 函 数 名 : selectDialogTitle_display
 * 功能说明 : 显示房号已存在确认对话框的标题
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 显示在(0,145)区域，字体大小20
 *********************************************************************************************************/
static void selectDialogTitle_display(void)
{
	position pos = {{0, 155 - 10}, {480, 50}};
	text title;
	text_init(&title, &pos, 20);
	text_display(&title, font_str(STR_HOME_ID_SET_SELECT_DIALOG_BOX_TITLE1));
}

/*********************************************************************************************************
 * 函 数 名 : selectDialog_display
 * 功能说明 : 显示房号已存在的确认对话框（YES/NO）
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 根据select状态设置YES/NO字体颜色（黄色高亮选中项）
 *********************************************************************************************************/
static void selectDialog_display(void)
{
	if (HomeIdSetClass.layer == LAYER_DIALOG)
	{
		LOG_WHITE("redisplay dialog\n");
		if (HomeIdSetClass.select == SELECT_YES)
		{
			HomeIdSetClass.selectDialog->font.text2.font_color = 0xFFFED606;
			HomeIdSetClass.selectDialog->font.text3.font_color = 0xFFFFFFFF;
		}
		else
		{
			HomeIdSetClass.selectDialog->font.text2.font_color = 0xFFFFFFFF;
			HomeIdSetClass.selectDialog->font.text3.font_color = 0xFFFED606;
		}
		widget_dialog_box_display(HomeIdSetClass.selectDialog);
	}

	selectDialogTitle_display();
}

// 光标只记录本次手输的位数。回显已确认房号时归零，首键直接替换。
static void home_id_restore_slot(int slot)
{
	STR_WidgetDialogBox *box = HomeIdSetClass.dialog_box[slot];
	box->cursor.index = 0;
	memset(HomeIdSetClass.show_id[slot], 0, sizeof(HomeIdSetClass.show_id[slot]));
	snprintf(box->font.string1, 10, "%u", HomeIdSetClass.set_id[slot]);
}

static void home_id_move_focus(bool previous)
{
	if (previous)
		goto_prev_home_id_set_focus();
	else
		goto_next_home_id_set_focus();
}

static bool home_id_on_branch(unsigned int room)
{
	for (int i = 0; i < HOME_ID_SET_TOTAL_DIALOG_BOX; ++i)
		if (HomeIdSetClass.set_id[i] == room)
			return true;
	return false;
}

#define HOME_ID_CAPACITY (int)(sizeof(UserData.home_id) / sizeof(UserData.home_id[0]))

static int home_id_local_index(int room, int count)
{
	if (room > 0 && count <= HOME_ID_CAPACITY)
	{
		for (int i = 0; i < count; ++i)
			if (UserData.home_id[i] == room)
				return i;
	}
	return -1;
}

static void home_id_reject_edit(SET_HOME_ID_STATUS reason)
{
	home_id_restore_slot(HomeIdSetClass.cur_focus);
	home_id_set_input_number_display();
	home_id_set_prompt(reason);
}

static void home_id_write_start(void)
{
	HOME_WRITE_RESULT result = Intercom.set_id(pending_save.slot + HOME_ID1, pending_save.target);
	if (result != HOME_WRITE_STARTED)
	{
		home_id_reject_edit(result == HOME_WRITE_BUSY ? HOME_ID_SET_STATUS_BUSY : HOME_ID_SET_STATUS_FAIL);
		return;
	}
	pending_save.active = true;
	read_status = HOME_READ_PENDING;
	home_id_read_status_display();
}

static void home_id_navigate(bool previous)
{
	if (read_status != HOME_READ_ONLINE)
		return;
	if (HomeIdSetClass.layer == LAYER_DIALOG)
	{
		HomeIdSetClass.select = HomeIdSetClass.select == SELECT_YES ? SELECT_NO : SELECT_YES;
		selectDialog_display();
		return;
	}

	home_id_set_status_prompt_close();
	int slot = HomeIdSetClass.cur_focus;
	unsigned char digits = HomeIdSetClass.dialog_box[slot]->cursor.index;
	unsigned int room = 0;
	for (int i = 0; i < digits; ++i)
		room = room * 10 + HomeIdSetClass.show_id[slot][i];

	if (!digits || room == HomeIdSetClass.set_id[slot])
	{
		home_id_restore_slot(slot);
		clear_prev_home_id_set_focus();
		display_prev_home_id_set_dialog();
		home_id_move_focus(previous);
		home_id_set_input_number_display();
		return;
	}
	if (!room || home_id_on_branch(room))
	{
		home_id_reject_edit(room ? HOME_ID_SET_STATUS_EXISTED : HOME_ID_SET_STATUS_FAIL);
		return;
	}
	if (room >= UNIT_NUMBER_LIMIT)
	{
		home_id_reject_edit(HOME_ID_SET_STATUS_LIMIT);
		return;
	}

	pending_save.slot = slot;
	pending_save.original = HomeIdSetClass.set_id[slot];
	pending_save.target = room;
	pending_save.previous = previous;
	if (home_id_local_index(room, get_int_conf(SET_HOME_ID_INDEX)) >= 0)
	{
		HomeIdSetClass.layer = LAYER_DIALOG;
		HomeIdSetClass.select = SELECT_YES;
		selectDialog_display();
		return;
	}
	home_id_write_start();
}

static void home_id_confirm_edit(bool accepted)
{
	HomeIdSetClass.layer = LAYER_MAIN;
	gui_erase(&HomeIdSetClass.selectDialog->box.pos, 0x00);
	if (!accepted)
		home_id_restore_slot(pending_save.slot);
	home_id_set_dialog_display();
	display_current_home_id_set_focus();
	home_id_set_icon_display();
	if (accepted)
		home_id_write_start();
}

static void home_id_set_key_up_up(void)
{
	home_id_navigate(true);
}

static void home_id_set_key_down_up(void)
{
	home_id_navigate(false);
}

static void home_id_set_key_star_up(void)
{
	if (HomeIdSetClass.layer == LAYER_DIALOG)
	{
		home_id_confirm_edit(false);
		return;
	}
	if (HomeIdSetClass.set_status == HOME_ID_SET_STATUS_LIMIT)
	{
		home_id_set_status_prompt_close();
		return;
	}
	home_id_set_status_prompt_close();
	if (read_status == HOME_READ_ONLINE && HomeIdSetClass.dialog_box[HomeIdSetClass.cur_focus]->cursor.index > 0)
	{
		home_id_set_sub_number();
		home_id_set_input_number_display();
		return;
	}
	os_layout_goto(&layout_OutPUT);
}

// OK 在读失败时仅重读，绝不重发写入指令。
static void home_id_set_key_ring_up(void)
{
	if (read_status == HOME_READ_OFFLINE || read_status == HOME_READ_ERROR)
		home_id_read_start();
	else if (HomeIdSetClass.layer == LAYER_DIALOG)
		home_id_confirm_edit(HomeIdSetClass.select == SELECT_YES);
	else
		home_id_navigate(false);
}

static void home_id_read_key_pound_up(void)
{
	if (HomeIdSetClass.layer == LAYER_MAIN && read_status != HOME_READ_PENDING)
		home_id_read_start();
}

static void set_home_id_init(void)
{
	pending_save.active = false;
	HomeIdSetClass.layer = LAYER_MAIN;
	HomeIdSetClass.select = SELECT_YES;
	HomeIdSetClass.set_status = HOME_ID_SET_STATUS_NONE;
	home_id_set_status_show_count = 0;
	memset(HomeIdSetClass.set_id, 0, sizeof(HomeIdSetClass.set_id));
	memset(HomeIdSetClass.show_id, 0, sizeof(HomeIdSetClass.show_id));
	for (int i = 0; i < HOME_ID_SET_TOTAL_DIALOG_BOX; ++i)
	{
		STR_WidgetDialogBox *box = HomeIdSetClass.dialog_box[i];
		box->cursor.index = 0;
		box->font.text1.font_color = 0xFFFFFFFF;
		box->font.string1[0] = '\0';
	}
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_key_register
 * 功能说明 : 注册房号设置界面的所有按键回调函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 注册数字键、方向键、*键、铃声键、#键的DOWN状态回调
 *********************************************************************************************************/
static void home_id_set_key_register(void)
{
	key_touch_handle_register(KEY_INDEX_0, KEY_STATE_DOWN, home_id_set_key0_up);
	key_touch_handle_register(KEY_INDEX_1, KEY_STATE_DOWN, home_id_set_key1_up);
	key_touch_handle_register(KEY_INDEX_2, KEY_STATE_DOWN, home_id_set_key2_up);
	key_touch_handle_register(KEY_INDEX_3, KEY_STATE_DOWN, home_id_set_key3_up);
	key_touch_handle_register(KEY_INDEX_4, KEY_STATE_DOWN, home_id_set_key4_up);
	key_touch_handle_register(KEY_INDEX_5, KEY_STATE_DOWN, home_id_set_key5_up);
	key_touch_handle_register(KEY_INDEX_6, KEY_STATE_DOWN, home_id_set_key6_up);
	key_touch_handle_register(KEY_INDEX_7, KEY_STATE_DOWN, home_id_set_key7_up);
	key_touch_handle_register(KEY_INDEX_8, KEY_STATE_DOWN, home_id_set_key8_up);
	key_touch_handle_register(KEY_INDEX_9, KEY_STATE_DOWN, home_id_set_key9_up);

	key_touch_handle_register(KEY_INDEX_UP, KEY_STATE_DOWN, home_id_set_key_up_up);
	key_touch_handle_register(KEY_INDEX_DOWN, KEY_STATE_DOWN, home_id_set_key_down_up);

	key_touch_handle_register(KEY_INDEX_STAR, KEY_STATE_DOWN, home_id_set_key_star_up);
	key_touch_handle_register(KEY_INDEX_RING, KEY_STATE_DOWN, home_id_read_key_pound_up);
	key_touch_handle_register(KEY_INDEX_POUND, KEY_STATE_DOWN, home_id_set_key_ring_up);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m1_dialog_box_init
 * 功能说明 : 初始化M1房号输入框的对话框控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 设置图标、字体、光标参数，初始化对话框控件
 *********************************************************************************************************/
static void home_id_set_m1_dialog_box_init(void)
{
	icon box;
	static char number_string[10];
	STR_DialogFont font = {{0}, {0}, {0}, NULL, NULL, NULL};
	STR_Cursor cursor = {{{0, 0}, {0, 0}}, 0, 0, 0};

	cursor.max_index = 3;
	resource box_res = resource_get(ROM_R_IMG_ROOM_ID_SET_DIALOG_BOX_PNG);
	icon_init(&box, &HomeIdSetFocusPos[HOME_ID_SET_M1_DIALOG_BOX], &box_res);

	text_init(&font.text1, &HomeIdSetFocusPos[HOME_ID_SET_M1_DIALOG_BOX], 22);
	font.string1 = number_string;

	widget_dialog_box_init(HomeIdSetClass.dialog_box[HOME_ID_SET_M1_DIALOG_BOX],
						   &box,
						   &font,
						   &cursor);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m2_dialog_box_init
 * 功能说明 : 初始化M2房号输入框的对话框控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 设置图标、字体、光标参数，初始化对话框控件
 *********************************************************************************************************/
static void home_id_set_m2_dialog_box_init(void)
{
	icon box;
	static char number_string[10];
	STR_DialogFont font = {{0}, {0}, {0}, NULL, NULL, NULL};
	STR_Cursor cursor = {{{0, 0}, {0, 0}}, 0, 0, 0};

	cursor.max_index = 3;
	resource box_res = resource_get(ROM_R_IMG_ROOM_ID_SET_DIALOG_BOX_PNG);
	icon_init(&box, &HomeIdSetFocusPos[HOME_ID_SET_M2_DIALOG_BOX], &box_res);

	text_init(&font.text1, &HomeIdSetFocusPos[HOME_ID_SET_M2_DIALOG_BOX], 22);
	font.string1 = number_string;

	widget_dialog_box_init(HomeIdSetClass.dialog_box[HOME_ID_SET_M2_DIALOG_BOX],
						   &box,
						   &font,
						   &cursor);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m3_dialog_box_init
 * 功能说明 : 初始化M3房号输入框的对话框控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 设置图标、字体、光标参数，初始化对话框控件
 *********************************************************************************************************/
static void home_id_set_m3_dialog_box_init(void)
{
	icon box;
	static char number_string[10];
	STR_DialogFont font = {{0}, {0}, {0}, NULL, NULL, NULL};
	STR_Cursor cursor = {{{0, 0}, {0, 0}}, 0, 0, 0};

	cursor.max_index = 3;
	resource box_res = resource_get(ROM_R_IMG_ROOM_ID_SET_DIALOG_BOX_PNG);
	icon_init(&box, &HomeIdSetFocusPos[HOME_ID_SET_M3_DIALOG_BOX], &box_res);

	text_init(&font.text1, &HomeIdSetFocusPos[HOME_ID_SET_M3_DIALOG_BOX], 22);
	font.string1 = number_string;

	widget_dialog_box_init(HomeIdSetClass.dialog_box[HOME_ID_SET_M3_DIALOG_BOX],
						   &box,
						   &font,
						   &cursor);
}

/*********************************************************************************************************
 * 函 数 名 : home_id_set_m4_dialog_box_init
 * 功能说明 : 初始化M4房号输入框的对话框控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 设置图标、字体、光标参数，初始化对话框控件
 *********************************************************************************************************/
static void home_id_set_m4_dialog_box_init(void)
{
	icon box;
	static char number_string[10];
	STR_DialogFont font = {{0}, {0}, {0}, NULL, NULL, NULL};
	STR_Cursor cursor = {{{0, 0}, {0, 0}}, 0, 0, 0};

	cursor.max_index = 3;
	resource box_res = resource_get(ROM_R_IMG_ROOM_ID_SET_DIALOG_BOX_PNG);
	icon_init(&box, &HomeIdSetFocusPos[HOME_ID_SET_M4_DIALOG_BOX], &box_res);

	text_init(&font.text1, &HomeIdSetFocusPos[HOME_ID_SET_M4_DIALOG_BOX], 22);
	font.string1 = number_string;

	widget_dialog_box_init(HomeIdSetClass.dialog_box[HOME_ID_SET_M4_DIALOG_BOX],
						   &box,
						   &font,
						   &cursor);
}

/*********************************************************************************************************
 * 函 数 名 : selectDialog_init
 * 功能说明 : 初始化房号已存在的确认对话框控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 设置对话框背景、标题、YES/NO文字的位置和样式
 *********************************************************************************************************/
static void selectDialog_init(void)
{
	icon box;
	STR_DialogFont font = {{0}, {0}, {0}, NULL, NULL, NULL};
	STR_Cursor cursor = {{{0, 0}, {0, 0}}, 0, 0, 0};

	position box_pos = {{0, 151}, {480, 84}};
	resource box_res = resource_get(ROM_R_IMG_CARD_MANEAGE_DIALOG_BOX_PNG);
	icon_init(&box, &box_pos, &box_res);

	position text1_pos = {{0, 155 + 15}, {480, 50}};
	text_init(&font.text1, &text1_pos, 20);
	font.string1 = font_str(STR_HOME_ID_SET_SELECT_DIALOG_BOX_TITLE2);

	position text2_pos = {{180, 185 + 10}, {60, 50}};
	text_init(&font.text2, &text2_pos, 20);
	font.string2 = font_str(STR_COMMON_YES);

	position text3_pos = {{240, 185 + 10}, {60, 50}};
	text_init(&font.text3, &text3_pos, 20);
	font.string3 = font_str(STR_COMMON_NO);

	widget_dialog_box_init(HomeIdSetClass.selectDialog,
						   &box,
						   &font,
						   &cursor);
}

/*********************************************************************************************************
 * 函 数 名 : layout_home_id_set_init
 * 功能说明 : 初始化房号设置布局的所有输入框控件
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 依次初始化M1-M4输入框的对话框控件
 *********************************************************************************************************/
static void layout_home_id_set_init(void)
{
	home_id_set_m1_dialog_box_init();
	home_id_set_m2_dialog_box_init();
	home_id_set_m3_dialog_box_init();
	home_id_set_m4_dialog_box_init();
}

static void home_id_read_status_display(void)
{
	// 状态和重试提示只刷新顶栏，避免擦到下方的 TABA 图标。
	position header = {{190, 15}, {282, 40}};
	position status = {{190, 15}, {184, 40}};
	text label;
	gui_erase(&header, 0x00);
	if (read_status == HOME_READ_PENDING || read_status == HOME_READ_ONLINE)
	{
		text_init(&label, &status, 22);
		text_display(&label, font_str(read_status == HOME_READ_PENDING ? STR_BRANCH_READING : STR_BRANCH_ONLINE));
	}
	else
	{
		// 读取失败时不能保存，右侧可用于显示重试提示。
		position retry = {{322, 15}, {150, 40}};
		status.vector.width = retry.point.x - status.point.x;
		text_init(&label, &status, 22);
		label.font_color = 0xFFFED606;
		text_display(&label, font_str(read_status == HOME_READ_OFFLINE ? STR_BRANCH_OFFLINE : STR_BRANCH_READ_ERROR));
		text_init(&label, &retry, 20);
		text_display(&label, font_str(STR_BRANCH_RETRY));
	}
}

static void home_id_read_start(void)
{
	intercom_home_read_cancel();
	// 保存超时后保留原快照和待核对目标，重读时不丢失原号。
	if (!pending_save.active)
	{
		set_home_id_init();
		KD_STAGE(KD_WIDGET, HomeIdSetClass.widget_show.dialog_box());
	}
	read_status = HOME_READ_PENDING;
	home_id_read_status_display();
	KD_STAGE(KD_COMMAND, Intercom.read_id());
}

// 本地只存去重房号集合。仅在整组回读后更新，避免用旧下标覆盖其它房号。
static void home_id_register_rooms(void)
{
	int count = get_int_conf(SET_HOME_ID_INDEX);
	if (count < 0 || count > HOME_ID_CAPACITY)
		return;

	int end = count;
	bool changed = false;
	if (pending_save.active && !home_id_on_branch(pending_save.original))
	{
		int old = home_id_local_index(pending_save.original, end);
		int actual = HomeIdSetClass.set_id[pending_save.slot];
		if (old >= 0 && actual > 0)
		{
			if (home_id_local_index(actual, end) < 0)
				UserData.home_id[old] = actual;
			else
			{
				memmove(&UserData.home_id[old], &UserData.home_id[old + 1],
						(end - old - 1) * sizeof(UserData.home_id[0]));
				UserData.home_id[--end] = 0;
			}
			changed = true;
		}
	}
	for (int i = 0; i < HOME_ID_SET_TOTAL_DIALOG_BOX && end < HOME_ID_CAPACITY; ++i)
	{
		int room = HomeIdSetClass.set_id[i];
		if (room > 0 && home_id_local_index(room, end) < 0)
			UserData.home_id[end++] = room;
	}
	if (changed || end != count)
		user_data_save();
	if (end != count)
		set_int_conf(SET_HOME_ID_INDEX, end);
}

static void home_id_read_update(void)
{
	// poll 仅在四路全部有效时覆盖 set_id，超时仍保留最后一次确认值。
	read_status = intercom_home_read_poll(HomeIdSetClass.set_id);
	if (read_status == HOME_READ_PENDING)
		return;

	home_id_read_status_display();
	if (read_status != HOME_READ_ONLINE)
	{
		if (pending_save.active)
		{
			home_id_restore_slot(pending_save.slot);
			home_id_set_input_number_display();
		}
		return;
	}

	home_id_register_rooms();
	for (int i = 0; i < HOME_ID_SET_TOTAL_DIALOG_BOX; ++i)
		home_id_restore_slot(i);
	if (pending_save.active)
	{
		bool matched = HomeIdSetClass.set_id[pending_save.slot] == pending_save.target;
		pending_save.active = false;
		if (matched)
			home_id_move_focus(pending_save.previous);
		home_id_set_prompt(matched ? HOME_ID_SET_STATUS_SUCCESS : HOME_ID_SET_STATUS_FAIL);
	}
	home_id_set_dialog_display();
	display_current_home_id_set_focus();
}

static void layout_home_id_set_enter(void)
{
	LOG_WHITE("enter layout home id set \n\r");
	KD_STAGE(KD_ICON, HomeIdSetClass.widget_show.icon());
	KD_STAGE(KD_FONT, HomeIdSetClass.widget_show.font());
	selectDialog_init();
	HomeIdSetClass.key_register();
	home_id_read_start();
}

/*********************************************************************************************************
 * 函 数 名 : layout_home_id_set_quit
 * 功能说明 : 退出房号设置布局的清理函数
 * 形    参 : 无
 * 返 回 值 : 无
 * 备    注 : 初始化参数+重置焦点到M1输入框
 *********************************************************************************************************/
static void layout_home_id_set_quit(void)
{
	LOG_WHITE(">>> quit layout home id set \n\r");
	intercom_home_read_cancel();
	read_status = HOME_READ_IDLE;
	set_home_id_init();
	HomeIdSetClass.cur_focus = HOME_ID_SET_M1_DIALOG_BOX;
}

static void layout_home_id_set_timer(void)
{
	if (read_status == HOME_READ_PENDING)
		home_id_read_update();
	else if (HomeIdSetClass.set_status != HOME_ID_SET_STATUS_NONE && ++home_id_set_status_show_count >= 30)
		home_id_set_status_prompt_close();
}

// M1-M4房号输入框对话框实例
STR_WidgetDialogBox HomeIdSetM1DialogBox;
STR_WidgetDialogBox HomeIdSetM2DialogBox;
STR_WidgetDialogBox HomeIdSetM3DialogBox;
STR_WidgetDialogBox HomeIdSetM4DialogBox;

// 房号输入框对话框指针数组
STR_WidgetDialogBox *HomeIdSetDialogBox[HOME_ID_SET_TOTAL_DIALOG_BOX] = {
	&HomeIdSetM1DialogBox,
	&HomeIdSetM2DialogBox,
	&HomeIdSetM3DialogBox,
	&HomeIdSetM4DialogBox,
};

// 确认对话框实例
STR_WidgetDialogBox selectDialogBox;

// 房号设置类实例（核心状态管理）
STR_HomeIdSetClass HomeIdSetClass = {
	.widget_show = {home_id_set_icon_display, home_id_set_font_display, home_id_set_focus_display, home_id_set_dialog_display, NULL},
	.dialog_box = HomeIdSetDialogBox,
	.key_register = home_id_set_key_register,
	.selectDialog = &selectDialogBox,
};

// 房号设置布局实例（UI生命周期管理）
layout layout_home_id_set = {
	.init = layout_home_id_set_init,
	.enter = layout_home_id_set_enter,
	.quit = layout_home_id_set_quit,
	.timer = layout_home_id_set_timer};
