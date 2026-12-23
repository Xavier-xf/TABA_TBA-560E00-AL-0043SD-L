/* Drive the production UI, serial parser and file store. No devices or real card data. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "layout_base.h"
#include "leo_audio_play.h"
#include "gpio_control.h"
#include "uart.h"

layout layout_settings;
static void (*keys[KEY_INDEX_TOTAL])(void);
static int doors, successes, warnings, visits;
static bool fail_sync, guard_icon, delete_icon;
static unsigned now = 5000;
static char frame[12], shown[32][128];
static unsigned colors[32];
static align aligns[32];
static int xs[32], sizes[32];
static int length, labels;
static enum language lang = language_english;
int __real_fsync(int);
int __wrap_fsync(int fd) { return fail_sync ? -1 : __real_fsync(fd); }
unsigned long long os_get_ms(void) { return now; }
bool standby_timer_reset(void) { return true; }
bool card_open_door_pulse(void) { ++doors; return true; }
void warn_sound_play(void) { ++warnings; }
void swiping_card_sound_play(void) {}
void card_manage_success_sound_play(void) { ++successes; }
void card_manage_warn_sound_play(void) { ++warnings; }
void taba_btn_display(void) {}
enum language language_get(void) { return lang; }
void os_layout_goto(const layout *to)
{
    assert(to == &layout_settings);
    layout_card_manage.quit();
    ++visits;
}
bool key_touch_handle_register(KEY_INDEX k, KEY_STATE s, void (*f)(void))
{
    assert(s == KEY_STATE_DOWN);
    keys[k] = f;
    return true;
}
static void bounds(const position *p)
{
    assert(p->point.x >= 0 && p->point.x + p->vector.width <= 480);
    assert(p->point.y >= 0 && p->point.y + p->vector.height <= TABA_LOGO_Y);
}
bool gui_erase(const position *p, unsigned c)
{
    bounds(p);
    if (!p->point.y) {
        labels = 0;
        guard_icon = delete_icon = false;
    }
    return true;
}
bool icon_init(icon *img, const position *p, const resource *r)
{
    bounds(p);
    assert(p->vector.width == 42 && p->vector.height == 42);
    *img = (icon){.pos = *p, .res = *r};
    return true;
}
bool icon_display(const icon *img)
{
    if (img->res.id == ROM_R_IMG_CALL_PAGE_GUARD_ICON_PNG) guard_icon = true;
    else if (img->res.id == ROM_R_IMG_CALL_PAGE_STAR_ICON_PNG) delete_icon = true;
    else assert(0 && "unexpected card icon");
    return true;
}
bool text_init(text *t, const position *p, int size)
{
    bounds(p);
    *t = (text){.pos = *p, .font_size = size, .align = CENTER_MIDDLE};
    return true;
}
bool text_display(text *t, const char *s)
{
    assert(labels < 32 && strlen(s) < sizeof shown[0]);
    strcpy(shown[labels], s);
    aligns[labels] = t->align;
    xs[labels] = t->pos.point.x;
    sizes[labels] = t->font_size;
    colors[labels++] = t->font_color;
    return true;
}
static int find_label(const char *s)
{
    for (int i = 0; i < labels; ++i) if (!strcmp(shown[i], s)) return i;
    return -1;
}
static unsigned visible(const char *s)
{
    int i = find_label(s);
    return i >= 0 ? colors[i] : 0;
}
int uart_receive(int fd, char *data, int n, int timeout)
{
    assert(fd == -1 && length <= n);
    memcpy(data, frame, length);
    int got = length;
    length = 0;
    return got;
}
static void feed(const char *part, int n)
{
    assert(n <= sizeof frame);
    memcpy(frame, part, n);
    length = n;
    swiping_card_event_detect(-1);
}
static void scan(const char *tag)
{
    assert(strlen(tag) == 10);
    now += 1100;
    feed(tag, 10);
    now += 10;
    feed("\r\n", 2);
    layout_card_manage.timer();
}
static void result(STRING_ID id)
{
    for (int i = 0; i < 2000 && !visible(font_str(id)); ++i) {
        usleep(1000);
        layout_card_manage.timer();
    }
    if (!visible(font_str(id))) fprintf(stderr, "missing: %s\n", (char *)font_str(id));
    assert(visible(font_str(id)));
}
static void key(KEY_INDEX k) { assert(keys[k]); keys[k](); }
static void digits(const char *s) { while (*s) key(KEY_INDEX_0 + *s++ - '0'); }
#define UP KEY_INDEX_UP
#define DOWN KEY_INDEX_DOWN
#define X KEY_INDEX_STAR
#define OK KEY_INDEX_POUND
#define GUARD KEY_INDEX_GUARD
#define A "0000000001"
#define B "0000000002"
#define C "0000000003"
#define D "0000000004"
#define ID_A "ID:303030303030303030310d0a"
#define ID_B "ID:303030303030303030320d0a"

static void check_confirmation(void)
{
    assert(!visible("Are you sure?") && !visible("آیا مطمئن هستید؟"));
    assert(visible(font_str(STR_COMMON_NO)) == 0xffff3434);
    int yes = find_label(font_str(STR_COMMON_YES));
    assert(yes >= 0 && sizes[yes] == 26 && colors[yes] == 0xffffed40);
    const STRING_ID hints[] = {STR_RFID_SELECT, STR_RFID_CONFIRM, STR_RFID_CANCEL};
    for (int i = 0; i < 3; ++i) {
        int j = find_label(font_str(hints[i]));
        assert(j >= 0 && sizes[j] == sizes[yes] && colors[j] == colors[yes]);
    }
}

static void unit_flow(void)
{
    const position logo = TABA_LOGO_POS;
    assert(logo.point.x == 0 && logo.vector.width == 480);
    assert(logo.point.y == TABA_LOGO_Y && logo.vector.height == ROM_R_IMG_TABA_ICON_PNG_CY);
    assert(logo.point.y + logo.vector.height == 272);
    card_id_data_init();
    layout_card_manage.enter();
    key(X); key(UP); key(OK); scan(A);
    assert(!visits && guard_icon && !delete_icon && visible("Back") && visible("Delete one card"));
    assert(!visible(font_str(STR_RFID_AUTO)));
    digits("0"); key(UP); key(DOWN); scan(A); key(X);
    assert(!visits && !doors && !successes && visible(font_str(STR_RFID_INVALID)));
    assert(!delete_icon && guard_icon && visible("Clear input") && !visible("Unit No."));
    key(GUARD); digits("3100"); key(DOWN); scan(A); assert(visible("3100")); key(GUARD);
    assert(!successes && card_count(3100) == -1);
    digits("1"); key(DOWN); assert(visible("1")); key(GUARD);
    digits("99"); key(UP); assert(visible("100")); key(DOWN); assert(visible("99")); key(GUARD);
    digits("1009"); key(UP); assert(visible("1010")); key(DOWN); assert(visible("1009")); key(GUARD);
    digits("3099"); key(UP); assert(visible("3099")); key(GUARD);
    digits("123");
    assert(visible("0") && visible("123") && guard_icon && delete_icon);
    assert(visible("Unit No.") && visible("Clear input") && visible("Delete all"));
    scan(A); key(UP); key(GUARD); key(X); // no retarget while saving
    result(STR_RFID_SAVED);
    assert(successes == 1 && visible("1") && visible("123"));
    scan(B); result(STR_RFID_SAVED);
    assert(card_count(123) == 2 && !doors && successes == 2);
    key(UP); assert(visible("124") && visible("0")); scan(A); result(STR_RFID_DUPLICATE);
    assert(!card_count(124) && successes == 2);
    scan(C); result(STR_RFID_SAVED);
    assert(card_count(124) == 1 && successes == 3);
    key(DOWN); assert(visible("123") && visible("2"));
    key(GUARD); assert(!visits && visible("Back") && !delete_icon); key(GUARD);
    assert(visits == 1);
    struct stat st;
    assert(!stat("card_data", &st) && st.st_size == 32 + 3 * 32);
    card_id_data_init();
    assert(card_registered(ID_A) && card_registered(ID_B) && card_count(124) == 1);
    scan(A); scan(D); assert(doors == 1);
    layout_card_manage.enter();
    digits("123"); key(X);
    assert(visible("No") == 0xffff3434 && visible("Unit: 123") && visible("Stored cards: 2"));
    const char *confirm_lines[] = {"Delete all cards for this unit", "Unit: 123", "Stored cards: 2"};
    check_confirmation();
    for (int i = 0; i < 3; ++i) {
        int idx = find_label(confirm_lines[i]);
        assert(idx >= 0 && aligns[idx] == LEFT_MIDDLE && xs[idx] == 24 && sizes[idx] == 20);
    }
    assert(visible("Select") && visible("Cancel") && guard_icon && !delete_icon);
    scan(C); key(OK); assert(card_count(123) == 2 && doors == 1);
    key(X); key(DOWN); scan(D); key(X);
    assert(visible("Yes") == 0xffff3434 && !delete_icon);
    key(GUARD);
    assert(visible("123") && visible("2") && delete_icon && card_count(123) == 2 && successes == 3);
    fail_sync = true;
    scan(D); result(STR_RFID_ERROR);
    assert(card_count(123) == 2 && successes == 3);
    key(X); key(UP); key(OK); result(STR_RFID_ERROR);
    assert(card_count(123) == 2 && successes == 3);
    fail_sync = false;
    card_id_data_init();
    assert(card_count(123) == 2 && card_count(124) == 1);
    scan(D); result(STR_RFID_SAVED); assert(card_count(123) == 3);
}
static void single_and_unit_delete(void)
{
    key(GUARD); key(DOWN); key(X); key(UP); key(DOWN);
    assert(guard_icon && !delete_icon && visible("Back") && visible("TAG:") && !visible("Find card"));
    digits("000000000"); key(OK); result(STR_RFID_BAD_TAG);
    digits("8"); key(OK); result(STR_RFID_NOT_FOUND);
    key(X); key(UP); key(DOWN);
    assert(visible("0000000008") && visible("Clear input") && visible("Find card") && !delete_icon);
    key(GUARD); assert(!visible("0000000008") && visible("TAG:") && visible("Back"));
    digits(A); key(OK);
    check_confirmation();
    assert(visible("TAG: " A) && visible("Unit: 123") && visible("No") == 0xffff3434);
    key(OK); assert(card_registered(ID_A));
    int before_scan = successes, before_warn = warnings;
    scan(B); assert(visible(B) && successes == before_scan + 1 && warnings == before_warn);
    scan("0000000009"); key(OK);
    assert(!visible(B) && !visible("Yes") && successes == before_scan + 1 && warnings > before_warn);
    scan(B); assert(successes == before_scan + 2);
    key(GUARD); key(OK); result(STR_RFID_BAD_TAG);
    digits(A); key(OK); key(DOWN); key(X);
    assert(visible("TAG: " A) && visible("Yes") == 0xffff3434 && guard_icon && !delete_icon);
    key(GUARD); assert(visible(A) && visible("Find card") && card_registered(ID_A));
    key(OK); key(UP); assert(visible("Yes") == 0xffff3434);
    key(OK); result(STR_RFID_DELETED);
    assert(!visible(A) && visible("TAG:") && visible("Back") && !delete_icon);
    assert(!card_registered(ID_A) && card_registered(ID_B) && card_count(123) == 2);
    digits(D); key(OK); key(UP); key(OK); result(STR_RFID_DELETED);
    assert(card_count(123) == 1 && card_registered(ID_B) && card_count(124) == 1);
    key(GUARD); assert(visible("Unit:") && visible("Back") && visits == 1);
    digits("123"); key(X); key(DOWN); key(OK); key(GUARD); key(UP); result(STR_RFID_CLEARED);
    assert(visible("123") && visible("0") && !card_count(123) && card_count(124) == 1);
    key(X); result(STR_RFID_EMPTY); key(GUARD); key(GUARD);
    card_id_data_init();
    scan(A); scan(B); assert(doors == 1);
    scan(C); assert(doors == 2 && visits == 2);
}
static void limits_and_persistence(void)
{
    lang = language_persian;
    layout_card_manage.enter();
    digits("3098");
    feed("00000", 5); key(UP); feed("00001\r\n", 7); layout_card_manage.timer();
    assert(visible("3099") && !card_count(3098) && !card_count(3099) && visible(font_str(STR_RFID_UNIT_NO)));
    // A complete subsequent frame must work without an inter-frame timeout.
    now += 10; feed("0123456780\r\n", 12); layout_card_manage.timer();
    result(STR_RFID_SAVED); assert(card_count(3099) == 1);
    int hint = find_label("حذف همه");
    assert(hint >= 0 && sizes[hint] == 17 && xs[hint] == 329 && colors[hint] == 0xff79ffff);
    assert(!visible("حذف همه کارت های این واحد"));
    key(X);
    check_confirmation();
    assert(visible("حذف همه کارت های این واحد"));
    key(UP); key(OK); result(STR_RFID_CLEARED);
    assert(visible("کارت های واحد حذف شدند") && visible("حذف همه"));
    assert(!card_count(3099));
    for (int i = 0; i < 10; ++i) {
        char s[16]; snprintf(s, sizeof s, "012345678%d", i);
        scan(s); result(STR_RFID_SAVED);
        assert(card_count(3099) == i + 1);
    }
    scan(A); result(STR_RFID_FULL); assert(card_count(3099) == 10);
    key(GUARD); key(DOWN); digits("0123456789"); key(OK);
    check_confirmation();
    assert(visible("واحد 3099") && visible("تگ / کارت 0123456789"));
    key(GUARD); key(GUARD); key(GUARD); key(GUARD);
    assert(doors == 2 && visits == 3);
    card_id_data_init();
    assert(card_count(3099) == 10 && card_count(124) == 1);
    // Supply an actual fixed-slot file, never patch a live compact database.
    // Simulate ambiguous legacy entries. A typed number must never pick an arbitrary unit.
    FILE *f = fopen("card_data", "w+b"); assert(f);
    assert(!ftruncate(fileno(f), 31000 * 32));
    char raw[32] = ID_A;
    assert(!fseek(f, 8 * 320, SEEK_SET) && fwrite(raw, 1, 32, f) == 32);
    strcpy(raw + 23, "0a0d");
    assert(!fseek(f, 9 * 320, SEEK_SET) && fwrite(raw, 1, 32, f) == 32);
    assert(!fclose(f)); card_id_data_init();
    CardRecord r;
    assert(card_find(A, NULL, &r) == CARD_AMBIGUOUS);
    assert(card_find(NULL, ID_A, &r) == CARD_OK && r.unit == 8);
    assert(card_update(CARD_REMOVE_ONE, &r) == CARD_OK && card_count(9) == 1);
    assert(card_update(CARD_REMOVE_ONE, &r) == CARD_NOT_FOUND);
    card_id_data_init();
    assert(!card_registered(ID_A) && card_registered(raw) && !card_count(8) && card_count(9) == 1);
    assert(!truncate("card_data", 4096));
    card_id_data_init();
    assert(!card_registered(raw) && card_count(9) < 0);
    assert(card_update(CARD_ENROLL, &r) == CARD_ERROR);
    assert(card_factory_clear()); card_id_data_init(); assert(card_count(9) == 0);
}
int main(void)
{
    unit_flow(); single_and_unit_delete(); limits_and_persistence();
    puts("PASS: RFID guard, unit stepping, icons, serial input, auto-save, restart, write failure, limits, TAG, delete scope and door isolation");
    return 0;
}
