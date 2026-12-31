#include "ui_api.h"
#include "rom.h"
#include "layout_base.h"
#include "key_diag.h"
#include "rtc_sync.h"

/* 输入值按界面上的数字保存。按 OK 校验通过后才写入日期，SDK 的月、日从 0 开始。 */
static struct ak_date original_date;
static int input_value;
static int input_digits;
static bool input_error;
static bool source_valid;
static unsigned confirmed;
static int error_ticks;
static bool error_before_standby;

static void time_set_leave(bool standby);

static bool time_set_date_valid(const struct ak_date *date, bool persian)
{
	if (date->month < 0 || date->month > 11 || date->day < 0 || date->day > 30 ||
		date->hour < 0 || date->hour > 23 || date->minute < 0 || date->minute > 59 ||
		date->second < 0 || date->second > 59)
		return false;

	int year = date->year;
	if (persian)
	{
		if (year < 1358 || year > 1416)
			return false;

		/* 用保存时的同一套转换判断波斯历闰日，越界的日期会进到下个月。 */
		long gregorian[3], jalali[3];
		jalali_to_gregorian(year, date->month + 1, date->day + 1, gregorian);
		if (gregorian[0] < RTC_YEAR_MIN || gregorian[0] > RTC_YEAR_MAX)
			return false;
		gregorian_to_jalali(gregorian[0], gregorian[1], gregorian[2], jalali);
		return jalali[0] == year && jalali[1] == date->month + 1 && jalali[2] == date->day + 1;
	}

	if (year < RTC_YEAR_MIN || year > RTC_YEAR_MAX)
		return false;
	static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
	return date->day < days[date->month] + (date->month == 1 && leap);
}

/* 五行统一对齐，最后一行仅占 y=154..187，不覆盖底栏。 */
static int time_set_row_y(TIME_SET_MAIN_FOUCUS field)
{
	return 10 + 36 * field;
}

static void time_set_brackets(TIME_SET_MAIN_FOUCUS field)
{
	static const resource brackets[][2] = {
		{resource_get(ROM_R_IMG_SYSTEM_SET_LEFT_ICON_PNG), resource_get(ROM_R_IMG_SYSTEM_SET_RIGHT_ICON_PNG)},
		{resource_get(ROM_R_IMG_SYSTEM_SET_LEFT_FOCUS_PNG), resource_get(ROM_R_IMG_SYSTEM_SET_RIGHT_FOCUS_PNG)}};
	bool editing = TimeSetClass.cur_focus.layer == TIME_SET_ADJUST_LAYER && TimeSetClass.cur_focus.main == field;
	for (int side = 0; side < 2; ++side)
	{
		position pos = {{side ? 363 : 278, time_set_row_y(field) + 5}, {12, 24}};
		icon bracket;
		icon_init(&bracket, &pos, &brackets[editing][side]);
		bracket.erase = true;
		icon_display(&bracket);
	}
}

static int time_set_field_width(TIME_SET_MAIN_FOUCUS field)
{
	return field == YEAR_SET_FOCUS ? 4 : 2;
}

static int time_set_field_offset(TIME_SET_MAIN_FOUCUS field)
{
	return field == MONTH_SET_FOCUS || field == DAY_SET_FOCUS ? 1 : 0;
}

static void time_set_field_display(TIME_SET_MAIN_FOUCUS field)
{
	/* 单行更新，擦除范围不覆盖相邻行。 */
	position pos = {{290, time_set_row_y(field)}, {70, 34}};
	char string[16];
	text value;
	text_init(&value, &pos, 20);
	value.erase = true;
	if (TimeSetClass.cur_focus.layer == TIME_SET_ADJUST_LAYER && TimeSetClass.cur_focus.main == field)
	{
		if (input_digits)
			snprintf(string, sizeof(string), "%0*d", input_digits, input_value);
		else
			snprintf(string, sizeof(string), "%s", field == YEAR_SET_FOCUS ? "----" : "--");
		if (input_error)
			value.font_color = 0xFFFF5555;
	}
	else
	{
		int number = *TimeSetClass.date_array[field] + time_set_field_offset(field);
		snprintf(string, sizeof(string), "%0*d", time_set_field_width(field), number);
	}
	text_display(&value, string);
}

static void time_set_icon_display(void)
{
	taba_btn_display();
	for (int field = 0; field < TOTAL_TIME_SET_FOCUS; field++)
		time_set_brackets(field);
}

static void time_set_font_display(void)
{
	static const STRING_ID labels[] = {STR_TIME_SET_YEAR, STR_TIME_SET_MONTH, STR_TIME_SET_DAY,
									   STR_TIME_SET_HOUR, STR_TIME_SET_MINUTE};
	for (int field = 0; field < TOTAL_TIME_SET_FOCUS; field++)
	{
		position pos = {{86, time_set_row_y(field)}, {160, 34}};
		text label;
		text_init(&label, &pos, 20);
		label.align = LEFT_MIDDLE;
		text_display(&label, font_str(labels[field]));
		time_set_field_display(field);
	}
}

static void time_set_arrow(bool show)
{
	position pos = {{382, time_set_row_y(TimeSetClass.cur_focus.main) + 1}, {32, 32}};
	if (!show)
	{
		gui_erase(&pos, 0x00);
		return;
	}
	icon focus;
	resource res = resource_get(ROM_R_IMG_SET_PAGE_FOCUS_PNG);
	icon_init(&focus, &pos, &res);
	icon_display(&focus);
}

static void time_set_focus_display(void)
{
	time_set_arrow(TimeSetClass.cur_focus.layer == TIME_SET_MAIN_LAYER);
}

static void time_set_move_focus(int step)
{
	if (error_ticks || TimeSetClass.cur_focus.layer != TIME_SET_MAIN_LAYER)
		return;
	time_set_arrow(false);
	int current = TimeSetClass.cur_focus.main;
	TimeSetClass.cur_focus.main = (current + TOTAL_TIME_SET_FOCUS + step) % TOTAL_TIME_SET_FOCUS;
	time_set_arrow(true);
}

static void time_set_key_up(void)
{
	time_set_move_focus(-1);
}

static void time_set_key_down(void)
{
	time_set_move_focus(1);
}

static void time_set_begin_edit(void)
{
	input_value = input_digits = 0;
	input_error = false;
	TimeSetClass.cur_focus.layer = TIME_SET_ADJUST_LAYER;
	time_set_brackets(TimeSetClass.cur_focus.main);
	time_set_focus_display();
}

static void time_set_end_edit(void)
{
	TimeSetClass.cur_focus.layer = TIME_SET_MAIN_LAYER;
	time_set_brackets(TimeSetClass.cur_focus.main);
	time_set_field_display(TimeSetClass.cur_focus.main);
	time_set_arrow(true);
}

static void time_set_digit(int digit)
{
	if (error_ticks)
		return;
	if (TimeSetClass.cur_focus.layer == TIME_SET_MAIN_LAYER)
		time_set_begin_edit();
	if (input_error)
	{
		/* 错误后输入数字可直接重填，按 X 则仍能逐位修改。 */
		input_value = input_digits = 0;
		input_error = false;
	}
	if (input_digits >= time_set_field_width(TimeSetClass.cur_focus.main))
		return;
	input_value = input_value * 10 + digit;
	input_digits++;
	time_set_field_display(TimeSetClass.cur_focus.main);
}

static void time_set_key_star(void)
{
	if (error_ticks)
		return;
	if (TimeSetClass.cur_focus.layer == TIME_SET_MAIN_LAYER)
	{
		time_set_leave(false);
		return;
	}
	if (!input_digits)
	{
		time_set_end_edit();
		return;
	}
	input_error = false;
	input_value /= 10;
	input_digits--;
	time_set_field_display(TimeSetClass.cur_focus.main);
}

static void time_set_key_ok(void)
{
	if (error_ticks)
		return;
	TIME_SET_MAIN_FOUCUS field = TimeSetClass.cur_focus.main;
	if (TimeSetClass.cur_focus.layer == TIME_SET_MAIN_LAYER)
	{
		time_set_begin_edit();
		time_set_field_display(field);
		return;
	}
	if (input_digits)
	{
		int *value = TimeSetClass.date_array[field];
		int previous = *value;
		*value = input_value - time_set_field_offset(field);
		if (!time_set_date_valid(&TimeSetClass.date, language_get() == language_persian))
		{
			*value = previous;
			input_error = true;
			time_set_field_display(field);
			return;
		}
		confirmed |= 1u << field;
	}
	time_set_end_edit();
}

static void time_set_key0(void) { time_set_digit(0); }
static void time_set_key1(void) { time_set_digit(1); }
static void time_set_key2(void) { time_set_digit(2); }
static void time_set_key3(void) { time_set_digit(3); }
static void time_set_key4(void) { time_set_digit(4); }
static void time_set_key5(void) { time_set_digit(5); }
static void time_set_key6(void) { time_set_digit(6); }
static void time_set_key7(void) { time_set_digit(7); }
static void time_set_key8(void) { time_set_digit(8); }
static void time_set_key9(void) { time_set_digit(9); }

static void time_set_key_register(void)
{
	static void (*const digits[])(void) = {
		time_set_key0, time_set_key1, time_set_key2, time_set_key3, time_set_key4,
		time_set_key5, time_set_key6, time_set_key7, time_set_key8, time_set_key9};
	for (int key = KEY_INDEX_0; key <= KEY_INDEX_9; key++)
		key_touch_handle_register(key, KEY_STATE_DOWN, digits[key - KEY_INDEX_0]);
	key_touch_handle_register(KEY_INDEX_UP, KEY_STATE_DOWN, time_set_key_up);
	key_touch_handle_register(KEY_INDEX_DOWN, KEY_STATE_DOWN, time_set_key_down);
	key_touch_handle_register(KEY_INDEX_STAR, KEY_STATE_DOWN, time_set_key_star);
	key_touch_handle_register(KEY_INDEX_POUND, KEY_STATE_DOWN, time_set_key_ok);
}

static void time_set_data_init(void)
{
	TimeSetClass.cur_focus = (STR_TimeSetFocus){YEAR_SET_FOCUS, TIME_SET_MAIN_LAYER};
	struct ak_date *date = &TimeSetClass.date;
	confirmed = 0;
	source_valid = ak_get_localdate(date) == AK_SUCCESS && time_set_date_valid(date, false);
	if (!source_valid)
		*date = (struct ak_date){.year = 2000}; // 仅作为编辑起点，不自动写入
	if (language_get() == language_persian)
	{
		long jalali[3];
		gregorian_to_jalali(date->year, date->month + 1, date->day + 1, jalali);
		date->year = jalali[0];
		date->month = jalali[1] - 1;
		date->day = jalali[2] - 1;
	}
	original_date = *date;
}

static void time_set_draw(void)
{
	position area = {{0, 0}, {480, TABA_LOGO_Y}};
	gui_erase(&area, 0);
	KD_STAGE(KD_ICON, TimeSetClass.widget_show.icon());
	KD_STAGE(KD_FONT, TimeSetClass.widget_show.font());
	KD_STAGE(KD_WIDGET, TimeSetClass.widget_show.focus());
}

static void time_set_standby(void)
{
	time_set_leave(true);
}

static void layout_time_set_enter(void)
{
	LOG_WHITE(">>> enter layout time set \n\r");
	rtc_sync_set_editing(true);
	standby_timer_open(0, time_set_standby);
	error_before_standby = false;
	error_ticks = 0;
	TimeSetClass.data_init();
	time_set_draw();
	TimeSetClass.key_register();
	if (!source_valid)
	{
		settings_error_display(STR_TIME_ENTER_YEAR);
		error_ticks = 45;
	}
}

static DateSaveResult time_set_save(void)
{
	// 每组确认过的输入最多提交一次。失败后不得在 quit 或待机时再次写入。
	unsigned fields = confirmed;
	confirmed = 0;
	if (!fields)
		return DATE_SAVED;
	if (!source_valid && !(fields & (1u << YEAR_SET_FOCUS)))
		return DATE_SYSTEM_ERROR;
	const struct ak_date *date = &TimeSetClass.date;
	bool date_changed = !source_valid || date->year != original_date.year ||
		date->month != original_date.month || date->day != original_date.day;
	bool time_changed = date->hour != original_date.hour || date->minute != original_date.minute;
	// SYS 已设但 RTC 失败时，用户可重新确认同一个值来恢复校时。
	if (!date_changed && !time_changed && rtc_sync_is_ready())
		return DATE_SAVED;
	bool persian = language_get() == language_persian;
	struct ak_date current;
	if (!time_set_date_valid(date, persian) || ak_get_localdate(&current) != AK_SUCCESS)
		return DATE_SYSTEM_ERROR;
	if (date_changed)
	{
		if (persian)
		{
			long gregorian[3];
			jalali_to_gregorian(date->year, date->month + 1, date->day + 1, gregorian);
			current.year = gregorian[0];
			current.month = gregorian[1] - 1;
			current.day = gregorian[2] - 1;
		}
		else
		{
			current.year = date->year;
			current.month = date->month;
			current.day = date->day;
		}
	}
	if (time_changed)
	{
		current.hour = date->hour;
		current.minute = date->minute;
		current.second = 0;
	}
	if (!time_set_date_valid(&current, false))
		return DATE_SYSTEM_ERROR;
	return date_set(&current);
}

static void time_set_leave(bool standby)
{
	if (error_ticks)
		return;
	bool need_year = !source_valid && !(confirmed & (1u << YEAR_SET_FOCUS));
	DateSaveResult result = time_set_save();
	if (result == DATE_SAVED)
	{
		if (standby)
			goto_layout_standby();
		else
			os_layout_goto(&layout_system_set);
		return;
	}

	settings_error_display(need_year ? STR_TIME_ENTER_YEAR :
		result == DATE_RTC_ERROR ? STR_TIME_RTC_ERROR : STR_RFID_ERROR);
	error_before_standby = standby;
	error_ticks = 45;
}

static void layout_time_set_timer(void)
{
	if (error_ticks && --error_ticks == 0)
	{
		if (error_before_standby)
		{
			goto_layout_standby();
			return;
		}
		TimeSetClass.data_init();
		time_set_draw();
	}
}

static void layout_time_set_quit(void)
{
	LOG_WHITE(">>> quit layout time set \n\r");
	// 非按键跳转仍按原语义保存已确认的字段，未确认的输入不参与。
	if (confirmed && time_set_save() != DATE_SAVED)
		LOG_RED("Time change not verified\n");
	standby_timer_open(0, goto_layout_standby);
	rtc_sync_set_editing(false);
}

static int *DatePointerArray[TOTAL_TIME_SET_FOCUS] = {
	&TimeSetClass.date.year,
	&TimeSetClass.date.month,
	&TimeSetClass.date.day,
	&TimeSetClass.date.hour,
	&TimeSetClass.date.minute,
};

STR_TimeSetClass TimeSetClass = {
	{time_set_icon_display, time_set_font_display, time_set_focus_display, NULL, NULL},
	time_set_key_register,
	time_set_data_init,
	{YEAR_SET_FOCUS, TIME_SET_MAIN_LAYER},
	{2021, 01, 01, 00, 00, 00, 00},
	DatePointerArray,
};

layout layout_time_set = {
	.enter = layout_time_set_enter,
	.quit = layout_time_set_quit,
	.timer = layout_time_set_timer,
};
