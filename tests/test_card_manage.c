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
static bool fail_sync;
static unsigned now = 5000;
static char frame[12], shown[32][128];
static unsigned colors[32];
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
    assert(p->point.y >= 0 && p->point.y + p->vector.height <= 193);
}
bool gui_erase(const position *p, unsigned c)
{
    bounds(p);
    if (!p->point.y) labels = 0;
    return true;
}
bool text_init(text *t, const position *p, int size)
{
    bounds(p);
    *t = (text){.pos = *p, .font_size = size};
    return true;
}
bool text_display(text *t, const char *s)
{
    assert(labels < 32 && strlen(s) < sizeof shown[0]);
    strcpy(shown[labels], s);
    colors[labels++] = t->font_color;
    return true;
}
static unsigned visible(const char *s)
{
    for (int i = 0; i < labels; ++i) if (!strcmp(shown[i], s)) return colors[i];
    return 0;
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
#define A "0000000001"
#define B "0000000002"
#define C "0000000003"
#define D "0000000004"
#define ID_A "ID:303030303030303030310d0a"
#define ID_B "ID:303030303030303030320d0a"

static void unit_flow(void)
{
    card_id_data_init();
    layout_card_manage.enter();
    scan(A);
    digits("0"); scan(A); key(X);
    assert(!visits && !doors && !successes && visible(font_str(STR_RFID_INVALID)));
    key(UP); digits("3100"); scan(A); key(UP);
    assert(!successes && card_count(3100) == -1);
    digits("123");
    assert(visible("0") && visible("123"));
    scan(A); key(UP); key(X); // no retarget while saving
    result(STR_RFID_SAVED);
    assert(successes == 1 && visible("1") && visible("123"));
    scan(B); result(STR_RFID_SAVED);
    assert(card_count(123) == 2 && !doors && successes == 2);
    key(UP); digits("124"); scan(A); result(STR_RFID_DUPLICATE);
    assert(!card_count(124) && successes == 2);
    scan(C); result(STR_RFID_SAVED);
    assert(card_count(124) == 1 && successes == 3);
    key(UP); key(X);
    assert(visits == 1);
    struct stat st;
    assert(!stat("card_data", &st) && st.st_size == 32 + 3 * 32);
    card_id_data_init();
    assert(card_registered(ID_A) && card_registered(ID_B) && card_count(124) == 1);
    scan(A); scan(D); assert(doors == 1);
    layout_card_manage.enter();
    digits("123"); key(X);
    assert(visible("No") == 0xffff3434 && visible("123"));
    scan(C); key(OK); assert(card_count(123) == 2 && doors == 1);
    key(X); key(DOWN); scan(D); key(X);
    assert(visible("2") && card_count(123) == 2 && successes == 3);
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
    key(UP); key(DOWN);
    digits("000000000"); key(OK); result(STR_RFID_BAD_TAG);
    digits("8"); key(OK); result(STR_RFID_NOT_FOUND);
    key(X); digits("1"); key(OK);
    assert(visible(A) && visible("123") && visible("No") == 0xffff3434);
    key(OK); assert(card_registered(ID_A));
    scan(B); assert(visible(B)); scan("0000000009"); key(OK);
    assert(!visible(B) && !visible("Yes"));
    scan(A); key(OK); key(DOWN); key(X); assert(card_registered(ID_A));
    key(OK); key(UP); assert(visible("Yes") == 0xffff3434);
    key(OK); result(STR_RFID_DELETED);
    assert(!card_registered(ID_A) && card_registered(ID_B) && card_count(123) == 2);
    digits(D); key(OK); key(UP); key(OK); result(STR_RFID_DELETED);
    assert(card_count(123) == 1 && card_registered(ID_B) && card_count(124) == 1);
    key(X); digits("123"); key(X); key(DOWN); key(OK); result(STR_RFID_CLEARED);
    assert(visible("0") && !card_count(123) && card_count(124) == 1);
    key(X); result(STR_RFID_EMPTY); key(UP); key(X);
    card_id_data_init();
    scan(A); scan(B); assert(doors == 1);
    scan(C); assert(doors == 2 && visits == 2);
}
static void limits_and_persistence(void)
{
    lang = language_persian;
    layout_card_manage.enter();
    digits("3099");
    feed("00000", 5); key(UP); digits("3099"); feed("00001\r\n", 7);
    // A complete subsequent frame must work without an inter-frame timeout.
    now += 10; feed("0123456780\r\n", 12); layout_card_manage.timer();
    result(STR_RFID_SAVED); assert(card_count(3099) == 1);
    key(X); key(UP); key(OK); result(STR_RFID_CLEARED);
    assert(!card_count(3099));
    for (int i = 0; i < 10; ++i) {
        char s[16]; snprintf(s, sizeof s, "012345678%d", i);
        scan(s); result(STR_RFID_SAVED);
        assert(card_count(3099) == i + 1);
    }
    scan(A); result(STR_RFID_FULL); assert(card_count(3099) == 10);
    key(UP); key(DOWN); digits("0123456789"); key(OK);
    assert(visible("3099") && visible("0123456789"));
    key(X); key(UP); key(X); key(X);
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
    puts("PASS: RFID serial input, auto-save, restart, write failure, limits, TAG, delete scope and door isolation");
    return 0;
}
