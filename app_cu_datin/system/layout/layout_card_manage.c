#include "layout_base.h"
#include "leo_audio_play.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLUE   0xff0070b9
#define CYAN   0xff79ffff
#define YELLOW 0xffffed40
#define WHITE  0xffffffff
#define RED    0xffff3434
#define NAVY   0xff003f70

typedef enum { UNIT_PAGE, TAG_PAGE, CONFIRM_UNIT, CONFIRM_TAG } CardPage;

// 输入、确认和显示仅在 UI 线程操作。单卡确认保留完整原始 ID，而非仅保留显示的数字。
static struct
{
	CardPage page;
	char input[CARD_TAG_DIGITS + 1];
	CardRecord match;
	bool yes;
	STRING_ID notice;
	bool error;
	uint32_t since;
} ui;

// 在写入完成前冻结按键和读头。工作线程不访问页面，不在 UART 回调里绘图或写 Flash。
static struct
{
	pthread_t thread;
	bool busy, done;
	CardAction action;
	CardRecord record;
	CardResult result;
} job;

static int current_unit(void)
{
	int n = atoi(ui.input);
	return n > 0 && n < CARD_UNIT_LIMIT ? n : 0;
}

static void fill(int x, int y, int w, int h, unsigned color)
{
	position pos = {{x, y}, {w, h}};
	gui_erase(&pos, color);
}

static void label_aligned(int x, int y, int w, int h, int size, unsigned color, align a, const char *value)
{
	if (!value[0])
		return;
	position pos = {{x, y}, {w, h}};
	text t;
	text_init(&t, &pos, size);
	t.align = a;
	t.font_color = color;
	text_display(&t, value);
}

static void label(int x, int y, int w, int h, int size, unsigned color, const char *value)
{
	label_aligned(x, y, w, h, size, color, CENTER_MIDDLE, value);
}

typedef enum { HINT_DOWN, HINT_UP_DOWN, HINT_GUARD, HINT_DELETE, HINT_OK } CardHint;

static void arrow(int x, int dir)
{
	for (int i = 0; i < 8; ++i)
		fill(x - i, 172 + dir * (i - 7), 2 + i * 2, 1, WHITE);
	fill(x - 1, dir == 1 ? 172 : 165, 4, 8, WHITE);
}

static void hint(int x, int width, CardHint key, STRING_ID id)
{
	bool rtl = language_get() == language_persian;
	int left = rtl ? x + width - 42 : x;
	if (key == HINT_GUARD || key == HINT_DELETE)
	{
		// 复用拨号页原图，紧贴底栏上方。
		const resource guard = resource_get(ROM_R_IMG_CALL_PAGE_GUARD_ICON_PNG);
		const resource star = resource_get(ROM_R_IMG_CALL_PAGE_STAR_ICON_PNG);
		position pos = {{left, TABA_LOGO_Y - 42}, {42, 42}};
		icon img;
		icon_init(&img, &pos, key == HINT_GUARD ? &guard : &star);
		icon_display(&img);
	}
	else
	{
		fill(left, 157, 42, 30, NAVY);
		if (key == HINT_OK)
			label(left, 157, 42, 30, 17, WHITE, "OK");
		else if (key == HINT_DOWN)
			arrow(left + 20, -1);
		else
		{
			arrow(left + 11, 1);
			arrow(left + 29, -1);
		}
	}
	bool confirm = ui.page == CONFIRM_UNIT || ui.page == CONFIRM_TAG;
	label(rtl ? x : x + 42, 156, width - 42, 32, confirm ? 26 : 17, confirm ? YELLOW : CYAN, font_str(id));
}

static void field(int x, int y, int w, const char *input)
{
	fill(x, y, w, 42, WHITE);
	fill(x + 1, y + 1, w - 2, 40, 0xff000000);
	label(x + 2, y + 1, w - 4, 40, 28, WHITE, input);
}

static void unit_page(void)
{
	int unit = current_unit();
	char count[8] = "-";
	int stored = unit ? card_count(unit) : -1;
	if (stored >= 0)
		snprintf(count, sizeof(count), "%d", stored);
	label(6, 17, 88, 42, 24, YELLOW, font_str(STR_RFID_UNIT));
	field(95, 17, 98, ui.input);
	label(4, 68, 153, 38, 22, YELLOW, font_str(STR_RFID_COUNT));
	label(157, 68, 40, 38, 24, YELLOW, count);
	label(201, 10, 276, 32, 19, CYAN, font_str(STR_RFID_ENTER));
	label(201, 43, 276, 32, 19, CYAN, font_str(STR_RFID_TAP));
	if (!ui.input[0])
	{
		hint(20, 202, HINT_DOWN, STR_RFID_ONE);
		hint(325, 132, HINT_GUARD, STR_CALLING_BACK);
	}
	else
	{
		hint(153, 166, HINT_GUARD, STR_RFID_CLEAR);
		if (unit)
		{
			hint(8, 135, HINT_UP_DOWN, STR_RFID_UNIT_NO);
			hint(329, 143, HINT_DELETE, STR_RFID_DELETE_ALL);
		}
	}
}

static void tag_page(void)
{
	label(0, 4, 480, 34, 24, YELLOW, font_str(STR_RFID_ONE));
	label(0, 38, 480, 30, 20, CYAN, font_str(STR_RFID_TAG));
	label(50, 72, 100, 42, 23, YELLOW, font_str(STR_CARD_MANAGE_TAG));
	field(150, 72, 235, ui.input);
	if (ui.input[0])
	{
		hint(20, 166, HINT_GUARD, STR_RFID_CLEAR);
		hint(301, 156, HINT_OK, STR_RFID_FIND);
	}
	else
		hint(325, 132, HINT_GUARD, STR_CALLING_BACK);
}

static void confirmation(void)
{
	bool one = ui.page == CONFIRM_TAG;
	char line[80];
	label_aligned(24, 14, 296, 32, 20, YELLOW, LEFT_MIDDLE, font_str(one ? STR_RFID_ONE : STR_RFID_ALL));
	snprintf(line, sizeof(line), "%s %d", (char *)font_str(STR_RFID_UNIT), ui.match.unit);
	label_aligned(24, 56, 296, 35, 20, WHITE, LEFT_MIDDLE, line);
	if (one)
	{
		snprintf(line, sizeof(line), "%s %s", (char *)font_str(STR_CARD_MANAGE_TAG), ui.input);
		label_aligned(24, 98, 296, 34, 20, WHITE, LEFT_MIDDLE, line);
	}
	else
	{
		snprintf(line, sizeof(line), "%s %d", (char *)font_str(STR_RFID_COUNT), card_count(ui.match.unit));
		label_aligned(24, 98, 296, 34, 20, WHITE, LEFT_MIDDLE, line);
	}
	for (int i = 0; i < 2; ++i)
	{
		int y = 23 + i * 70;
		unsigned color = ui.yes == i ? RED : YELLOW;
		if (ui.yes == i)
			fill(330, y, 137, 46, NAVY);
		label(332, y, 22, 46, 24, color, "<");
		label(354, y, 89, 46, 26, color, font_str(i ? STR_COMMON_YES : STR_COMMON_NO));
		label(443, y, 22, 46, 24, color, ">");
	}
	hint(8, 135, HINT_UP_DOWN, STR_RFID_SELECT);
	hint(161, 146, HINT_OK, STR_RFID_CONFIRM);
	hint(329, 143, HINT_GUARD, STR_RFID_CANCEL);
}

static void display(void)
{
	fill(0, 0, 480, TABA_LOGO_Y, BLUE);
	if (ui.page == UNIT_PAGE)
		unit_page();
	else if (ui.page == TAG_PAGE)
		tag_page();
	else
	{
		confirmation();
		return;
	}
	if (ui.notice != STR_TOTAL)
	{
		fill(7, 116, 466, 34, ui.error ? 0xff98272f : NAVY);
		label(10, 116, 460, 34, 21, WHITE, font_str(ui.notice));
	}
}

static void refresh(STRING_ID notice, bool error)
{
	card_reader_route(READER_BLOCKED, 0);
	ui.notice = notice;
	ui.since = os_get_ms();
	ui.error = error;
	display();
	if (!job.busy)
	{
		if (ui.page == TAG_PAGE)
			card_reader_route(READER_TAG, 0);
		else if (ui.page == UNIT_PAGE && current_unit())
			card_reader_route(READER_ENROLL, current_unit());
	}
	if (error)
		card_manage_warn_sound_play();
}

static void show_error(CardResult result)
{
	STRING_ID id = STR_RFID_ERROR;
	switch (result)
	{
	case CARD_NOT_FOUND: id = STR_RFID_NOT_FOUND; break;
	case CARD_AMBIGUOUS: id = STR_RFID_AMBIGUOUS; break;
	case CARD_DUPLICATE: id = STR_RFID_DUPLICATE; break;
	case CARD_FULL: id = STR_RFID_FULL; break;
	default: break;
	}
	refresh(id, true);
}

static void *save_worker(void *arg)
{
	(void)arg;
	job.result = card_update(job.action, &job.record);
	__atomic_store_n(&job.done, true, __ATOMIC_RELEASE);
	return NULL;
}

static void save(CardAction action, const CardRecord *record)
{
	job.record = *record;
	job.action = action;
	job.busy = true;
	job.done = false;
	ui.page = action == CARD_REMOVE_ONE ? TAG_PAGE : UNIT_PAGE;
	refresh(action == CARD_ENROLL ? STR_RFID_WAIT : STR_CARD_MANAGE_WAIT_DELETE, false);
	if (pthread_create(&job.thread, NULL, save_worker, NULL) != 0)
	{
		job.busy = false;
		show_error(CARD_ERROR);
	}
}

static void save_finished(void)
{
	pthread_join(job.thread, NULL);
	job.busy = false;
	if (job.result != CARD_OK)
	{
		show_error(job.result);
		return;
	}
	if (job.action == CARD_REMOVE_ONE)
	{
		ui.input[0] = 0;
		ui.match = (CardRecord){0};
	}
	refresh(job.action == CARD_ENROLL ? STR_RFID_SAVED :
		(job.action == CARD_REMOVE_ONE ? STR_RFID_DELETED : STR_RFID_CLEARED), false);
	card_manage_success_sound_play();
}

static bool receive_card(void)
{
	CardRecord event;
	if (!card_reader_take(&event))
		return false;
	standby_timer_reset();
	if (ui.page == UNIT_PAGE && event.unit && event.unit == current_unit())
		save(CARD_ENROLL, &event);
	else if (ui.page == TAG_PAGE)
	{
		// 刷到未知卡也要清掉上一次的目标，不能让下一次 OK 误删旧卡。
		ui.input[0] = 0;
		ui.match = (CardRecord){0};
		CardResult result = card_find(NULL, event.id, &ui.match);
			if (result == CARD_OK && card_tag(event.id, ui.input))
			{
			refresh(STR_TOTAL, false);
				card_manage_success_sound_play();
			}
		else
		{
			ui.input[0] = 0;
			show_error(result);
		}
	}
	return true;
}

static void confirm_key(KEY_INDEX key)
{
	bool one = ui.page == CONFIRM_TAG;
	if (key == KEY_INDEX_UP || key == KEY_INDEX_DOWN)
		ui.yes = !ui.yes;
	else if (key == KEY_INDEX_POUND && ui.yes)
	{
		save(one ? CARD_REMOVE_ONE : CARD_REMOVE_UNIT, &ui.match);
		return;
	}
	else if (key == KEY_INDEX_GUARD || key == KEY_INDEX_POUND)
	{
		ui.page = one ? TAG_PAGE : UNIT_PAGE;
		refresh(STR_TOTAL, false);
		return;
	}
	else
		return;
	display();
}

static void tag_ok(void)
{
	if (strlen(ui.input) != CARD_TAG_DIGITS)
	{
		refresh(STR_RFID_BAD_TAG, true);
		return;
	}
	CardRecord match;
	CardResult result = card_find(ui.input, ui.match.id[0] ? ui.match.id : NULL, &match);
	if (result != CARD_OK)
	{
		show_error(result);
		return;
	}
	ui.match = match;
	ui.page = CONFIRM_TAG;
	ui.yes = false;
	refresh(STR_TOTAL, false);
}

static void handle_key(KEY_INDEX key)
{
	if (job.busy || receive_card())
		return;
	if (ui.page == CONFIRM_UNIT || ui.page == CONFIRM_TAG)
	{
		confirm_key(key);
		return;
	}
	bool tag = ui.page == TAG_PAGE;
	size_t len = strlen(ui.input);
	if (key <= KEY_INDEX_9)
	{
		if (len >= (tag ? CARD_TAG_DIGITS : 4))
			return;
		ui.input[len] = '0' + key - KEY_INDEX_0;
		ui.input[len + 1] = 0;
	}
	else if (key == KEY_INDEX_GUARD)
	{
		if (len)
			ui.input[0] = 0;
		else if (tag)
			ui.page = UNIT_PAGE;
		else
		{
			os_layout_goto(&layout_settings);
			return;
		}
	}
	else if (!tag && !len && key == KEY_INDEX_DOWN)
		ui.page = TAG_PAGE;
	else if (!tag && (key == KEY_INDEX_UP || key == KEY_INDEX_DOWN))
	{
		int unit = current_unit();
		if (!unit)
			return;
		unit += key == KEY_INDEX_UP ? 1 : -1;
		if (unit < 1 || unit >= CARD_UNIT_LIMIT)
			return;
		snprintf(ui.input, sizeof(ui.input), "%d", unit);
	}
	else if (key == KEY_INDEX_POUND && tag)
	{
		tag_ok();
		return;
	}
	else if (!tag && len && key == KEY_INDEX_STAR)
	{
		int unit = current_unit();
		if (!unit)
		{
			refresh(STR_RFID_INVALID, true);
			return;
		}
		int count = card_count(unit);
		if (count <= 0)
		{
			refresh(count ? STR_RFID_ERROR : STR_RFID_EMPTY, true);
			return;
		}
		ui.match = (CardRecord){.unit = unit};
		ui.page = CONFIRM_UNIT;
		ui.yes = false;
		refresh(STR_TOTAL, false);
		return;
	}
	else
		return;
	ui.match = (CardRecord){0};
	bool invalid = ui.page == UNIT_PAGE && ui.input[0] && !current_unit();
	refresh(invalid ? STR_RFID_INVALID : STR_TOTAL, false);
}

#define CARD_KEY(name) static void on_##name(void) { handle_key(KEY_INDEX_##name); }
CARD_KEY(0) CARD_KEY(1) CARD_KEY(2) CARD_KEY(3) CARD_KEY(4)
CARD_KEY(5) CARD_KEY(6) CARD_KEY(7) CARD_KEY(8) CARD_KEY(9)
CARD_KEY(STAR) CARD_KEY(POUND) CARD_KEY(UP) CARD_KEY(DOWN) CARD_KEY(GUARD)

static void card_manage_enter(void)
{
	static void (*const handlers[])(void) = {
		on_0, on_1, on_2, on_3, on_4, on_5, on_6, on_7, on_8, on_9,
		on_STAR, on_POUND, on_UP, on_DOWN, on_GUARD};
	memset(&ui, 0, sizeof(ui));
	refresh(STR_TOTAL, false);
	taba_btn_display();
	for (int key = KEY_INDEX_0; key <= KEY_INDEX_GUARD; ++key)
		key_touch_handle_register(key, KEY_STATE_DOWN, handlers[key]);
}

static void card_manage_quit(void)
{
	card_reader_route(READER_BLOCKED, 0);
	if (job.busy)
	{
		pthread_join(job.thread, NULL);
		job.busy = false;
	}
	card_reader_route(READER_DOOR, 0);
}

static void card_manage_timer(void)
{
	if (job.busy)
	{
		if (__atomic_load_n(&job.done, __ATOMIC_ACQUIRE))
			save_finished();
		return;
	}
	if (!receive_card() && ui.notice != STR_TOTAL && ui.notice != STR_RFID_INVALID &&
		(uint32_t)os_get_ms() - ui.since >= 2000)
	{
		ui.notice = STR_TOTAL;
		fill(0, 116, 480, 34, BLUE);
	}
}

layout layout_card_manage = {
	.enter = card_manage_enter,
	.quit = card_manage_quit,
	.timer = card_manage_timer};
