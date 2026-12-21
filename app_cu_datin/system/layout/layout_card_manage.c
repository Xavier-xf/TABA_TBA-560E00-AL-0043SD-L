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

static void label(int x, int y, int w, int h, int size, unsigned color, const char *value)
{
	if (!value[0])
		return;
	position pos = {{x, y}, {w, h}};
	text t;
	text_init(&t, &pos, size);
	t.font_color = color;
	text_display(&t, value);
}

static void hint(int x, int width, KEY_INDEX key, STRING_ID id)
{
	bool rtl = language_get() == language_persian;
	int left = rtl ? x + width - 34 : x;
	fill(left, 159, 34, 28, NAVY);
	if (key == KEY_INDEX_UP || key == KEY_INDEX_DOWN)
	{
		int dir = key == KEY_INDEX_UP ? 1 : -1;
		for (int i = 0; i < 8; ++i)
			fill(left + 16 - i, 172 + dir * (i - 7), 2 + i * 2, 1, WHITE);
		fill(left + 15, dir == 1 ? 172 : 165, 4, 8, WHITE);
	}
	else
		label(left, 159, 34, 28, 17, WHITE, key == KEY_INDEX_STAR ? "X" : "OK");
	label(rtl ? x : x + 34, 157, width - 34, 32, 17, CYAN, font_str(id));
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
	label(201, 76, 276, 32, 16, CYAN, font_str(STR_RFID_AUTO));
	if (!ui.input[0])
	{
		hint(20, 232, KEY_INDEX_DOWN, STR_RFID_ONE);
		hint(325, 132, KEY_INDEX_STAR, STR_CALLING_BACK);
	}
	else
	{
		hint(12, 151, KEY_INDEX_UP, STR_RFID_CLEAR);
		if (unit)
			hint(188, 282, KEY_INDEX_STAR, STR_RFID_ALL);
	}
}

static void tag_page(void)
{
	label(0, 4, 480, 34, 24, YELLOW, font_str(STR_RFID_ONE));
	label(0, 38, 480, 30, 20, CYAN, font_str(STR_RFID_TAG));
	label(50, 72, 100, 42, 23, YELLOW, font_str(STR_CARD_MANAGE_TAG));
	field(150, 72, 235, ui.input);
	hint(8, 146, KEY_INDEX_UP, STR_RFID_CLEAR);
	hint(174, 151, KEY_INDEX_POUND, STR_RFID_FIND);
	hint(345, 125, KEY_INDEX_STAR, ui.input[0] ? STR_DIAL_STAR_CORRE : STR_CALLING_BACK);
}

static void confirmation(void)
{
	bool one = ui.page == CONFIRM_TAG;
	char unit[8];
	snprintf(unit, sizeof(unit), "%d", ui.match.unit);
	label(0, 9, 330, 32, 21, YELLOW, font_str(one ? STR_RFID_ONE : STR_RFID_ALL));
	label(53, 43, 111, 35, 22, WHITE, font_str(STR_RFID_UNIT));
	label(164, 43, 110, 35, 24, WHITE, unit);
	if (one)
		label(0, 76, 330, 34, 22, WHITE, ui.input);
	label(0, one ? 108 : 86, 330, 38, 25, YELLOW, font_str(STR_RFID_SURE));
	for (int i = 0; i < 2; ++i)
	{
		int y = 23 + i * 70;
		unsigned color = ui.yes == i ? RED : YELLOW;
		if (ui.yes == i)
			fill(330, y, 137, 46, NAVY);
		label(332, y, 22, 46, 24, color, "<");
		label(354, y, 89, 46, 26, color, font_str(i ? STR_CARD_MANAGE_YES : STR_CARD_MANAGE_NO));
		label(443, y, 22, 46, 24, color, ">");
	}
	hint(33, 161, KEY_INDEX_POUND, STR_RFID_CONFIRM);
	hint(289, 153, KEY_INDEX_STAR, STR_RFID_CANCEL);
}

static void display(void)
{
	fill(0, 0, 480, 193, BLUE);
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
			refresh(STR_TOTAL, false);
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
	else if (key == KEY_INDEX_STAR || key == KEY_INDEX_POUND)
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
	else if (key == KEY_INDEX_UP)
		ui.input[0] = 0;
	else if (key == KEY_INDEX_DOWN && !len && !tag)
		ui.page = TAG_PAGE;
	else if (key == KEY_INDEX_POUND && tag)
	{
		tag_ok();
		return;
	}
	else if (key == KEY_INDEX_STAR)
	{
		if (tag && len)
			ui.input[len - 1] = 0;
		else if (tag)
			ui.page = UNIT_PAGE;
		else if (!len)
		{
			os_layout_goto(&layout_settings);
			return;
		}
		else if (current_unit())
		{
			int count = card_count(current_unit());
			if (count <= 0)
			{
				refresh(count ? STR_RFID_ERROR : STR_RFID_EMPTY, true);
				return;
			}
			ui.match = (CardRecord){.unit = current_unit()};
			ui.page = CONFIRM_UNIT;
			ui.yes = false;
			refresh(STR_TOTAL, false);
			return;
		}
	}
	else
		return;
	ui.match = (CardRecord){0};
	bool invalid = ui.page == UNIT_PAGE && ui.input[0] && !current_unit();
	refresh(invalid ? STR_RFID_INVALID : STR_TOTAL, invalid && key == KEY_INDEX_STAR);
}

#define CARD_KEY(name) static void on_##name(void) { handle_key(KEY_INDEX_##name); }
CARD_KEY(0) CARD_KEY(1) CARD_KEY(2) CARD_KEY(3) CARD_KEY(4)
CARD_KEY(5) CARD_KEY(6) CARD_KEY(7) CARD_KEY(8) CARD_KEY(9)
CARD_KEY(STAR) CARD_KEY(POUND) CARD_KEY(UP) CARD_KEY(DOWN)

static void card_manage_enter(void)
{
	static void (*const handlers[])(void) = {
		on_0, on_1, on_2, on_3, on_4, on_5, on_6, on_7, on_8, on_9,
		on_STAR, on_POUND, on_UP, on_DOWN};
	memset(&ui, 0, sizeof(ui));
	refresh(STR_TOTAL, false);
	taba_btn_display();
	for (int key = KEY_INDEX_0; key <= KEY_INDEX_DOWN; ++key)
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
