/* Drive the actual dial-page key bindings and observe the dialog's rendered text. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "layout_base.h"

static void (*keys[KEY_INDEX_TOTAL][KEY_STATE_TOTAL])(void);
static int paints, calls;
static char painted[16];

bool key_touch_handle_register(KEY_INDEX k, KEY_STATE s, void (*f)(void))
{
    keys[k][s] = f;
    return true;
}

bool text_display(text *t, const char *str)
{
    assert(t == &DialClass.dialog_box[DIAL_NUMBER_DIALOG_BOX]->font.text1);
    assert(strlen(str) < sizeof(painted));
    strcpy(painted, str);  /* Snapshot at draw time, not the mutable widget buffer. */
    ++paints;
    return true;
}

void os_layout_goto(const layout *to) { assert(to == &layout_calling); ++calls; }

/* Hardware and other pages referenced by the layout, but not under test. */
STR_SwipingCardClass SwipingCard;
STR_CallingClass CallingClass;
STR_PasswordClass PasswordClass;
layout layout_calling, layout_password;
KEY_LONG_PRESS_GOTO_LAYOUT key_long_press_goto_layout;
WhereToConnect whichAway;
void ak_get_ostime(struct ak_timeval *t) { *t = (struct ak_timeval){0}; }
long ak_diff_ms_time(const struct ak_timeval *a, const struct ak_timeval *b) { return 0; }
void goto_layout_standby(void) {}
bool standby_timer_open(int ms, void (*f)(void)) { return true; }
enum language language_get(void) { return language_english; }
void *font_str(STRING_ID id) { return NULL; }
bool icon_init(icon *i, const position *p, const resource *r) { *i = (icon){.res = *r}; return true; }
bool icon_display(const icon *i) { return true; }
bool text_init(text *t, const position *p, int size) { *t = (text){0}; return true; }
bool gui_erase(const position *p, unsigned int c) { return true; }
bool draw_rect(const position *p, unsigned int c) { return true; }

static void key(KEY_INDEX k, KEY_STATE s)
{
    if (keys[k][s]) keys[k][s]();
}

static void type_digits(const char *s)
{
    for (; *s; ++s) {
        KEY_INDEX k = KEY_INDEX_0 + (*s - '0');
        key(k, KEY_STATE_DOWN);
        key(k, KEY_STATE_UP);
    }
}

static void tap_x(void)
{
    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
}

static void expect_room(const char *digits)
{
    for (size_t i = 0; i < sizeof(DialClass.home_id); ++i)
        assert(DialClass.home_id[i] == (i < strlen(digits) ? digits[i] - '0' : 0));
}

static void expect_edit(const char *digits, const char *screen, int draws)
{
    expect_room(digits);  /* Includes zeroing the removed element. */
    assert(DialClass.dialog_box[DIAL_NUMBER_DIALOG_BOX]->cursor.index == strlen(digits));
    assert(paints == draws && strcmp(painted, screen) == 0);
}

static void test_edit(void)
{
    type_digits("1234");
    expect_edit("1234", "1 2 3 4", 4);
    type_digits("5");
    expect_edit("1234", "1 2 3 4", 4);
    for (int i = 0; i < 32; ++i) type_digits("6789012345");
    expect_edit("1234", "1 2 3 4", 4);

    key(KEY_INDEX_STAR, KEY_STATE_DOWN);
    expect_edit("1234", "1 2 3 4", 4);
    key(KEY_INDEX_STAR, KEY_STATE_UP);
    expect_edit("123", "1 2 3", 5);
    type_digits("5");
    expect_edit("1235", "1 2 3 5", 6);
    for (int i = 0; i < 4; ++i) tap_x();
    expect_edit("", "", 10);
    tap_x();
    expect_edit("", "", 10);
    puts("PASS: four-digit limit, X down/up, erase and refill (1235)");
}

static void test_call(const char *input, CALL_OBJECT target, const char *room)
{
    layout_dial.init();
    dial_home_id_init();
    calls = 0;
    CallingClass.call_object = 0;
    type_digits(input);
    key(KEY_INDEX_RING, KEY_STATE_DOWN);
    assert(calls == (target != 0) && CallingClass.call_object == target);
    expect_room(room);
}

int main(void)
{
    layout_dial.init();
    DialClass.key_register();
    test_edit();
    test_call("", 0, "0000");
    test_call("0000", CALL_GUARD, "0000");
    test_call("42", CALL_USER, "0042");
    test_call("1234", CALL_USER, "1234");
    puts("PASS: empty, all-zero, short and four-digit dialing");
    return 0;
}
