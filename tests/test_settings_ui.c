#include "layout_base.h"
#include "factory_reset.h"
#include "gpio_api.h"
#include "ak_thread.h"
#include <assert.h>
#include <setjmp.h>
#include <string.h>

layout layout_dial, layout_time_set, layout_settings, layout_standby;
static const layout *page;
static enum language lang, stored;
static void (*keys[KEY_INDEX_TOTAL])(void);
static void (*timeout)(void), (*poll_button)(void);
static int font_changes, saves, errors, failures, completed, progress, reboots, resets;
static unsigned yes, no;
static bool fail_save, fail_reboot;
static ReaderMode reader;
static FactoryStage stop_at, next;
static thread_func button_thread;
static jmp_buf button_exit;
static int polls;

bool key_touch_handle_register(KEY_INDEX key, KEY_STATE state, void (*cb)(void))
{
    assert(state == KEY_STATE_DOWN);
    keys[key] = cb;
    return true;
}
bool text_init(text *t, const position *p, int size)
{
    *t = (text){.pos = *p, .font_size = size};
    return true;
}
bool text_display(text *t, const char *str)
{
    assert(t->pos.point.y >= TABA_LOGO_Y || t->pos.point.y + t->pos.vector.height <= TABA_LOGO_Y);
    if (!strcmp(str, font_str(STR_COMMON_YES))) yes = t->font_color;
    if (!strcmp(str, font_str(STR_COMMON_NO))) no = t->font_color;
    if (!strcmp(str, font_str(STR_RFID_ERROR))) ++errors;
    if (!strcmp(str, font_str(STR_HOME_ID_SET_FAIL))) ++failures;
    if (!strcmp(str, font_str(STR_COMPLETE))) ++completed;
    if (strstr(str,"100%")) ++progress;
    return true;
}
bool gui_erase(const position *p, unsigned c) { return true; }
bool icon_init(icon *i, const position *p, const resource *r) { *i=(icon){.pos=*p,.res=*r}; return true; }
bool icon_display(const icon *i) { return true; }
enum language language_get(void) { return lang; }
void language_set(enum language value) { lang = value; }
void font_file_load(const resource *r)
{
    assert(r->id == (lang == language_english ? ROM_R_FONT_BYEKAN_TTF : ROM_R_FONT_BNAZANIN_TTF));
    ++font_changes;
}
void os_layout_goto(const layout *to)
{
    if (page && page->quit) page->quit();
    page = to;
    if (page->enter) page->enter();
}
void goto_layout_standby(void) { os_layout_goto(&layout_standby); }
bool standby_timer_open(int ms, void (*fn)(void)) { timeout = fn; return true; }
bool standby_timer_close(void) { timeout = NULL; return true; }
int get_int_conf(enum sys_conf key) { assert(key == LANGUAGE); return stored; }
int set_int_conf(enum sys_conf key, int n)
{
    assert(key == LANGUAGE && n == lang);
    ++saves;
    if (fail_save) return -1;
    stored = n;
    return 0;
}
bool user_reset_passwords(void) { ++resets; return !fail_save; }
void card_reader_route(ReaderMode mode, int unit) { reader = mode; }
FactoryStage factory_reset_step(FactoryStage step)
{
    assert(step == next && reader == READER_BLOCKED && !timeout);
    if (step == stop_at)
        return step == FACTORY_COMMIT ? FACTORY_BLOCKED : FACTORY_FAILED;
    return ++next;
}
int __wrap_usleep(useconds_t us) { return 0; }
int __wrap_system(const char *cmd)
{
    assert(!strcmp(cmd, "reboot") && next == FACTORY_DONE && completed && reader == READER_BLOCKED);
    ++reboots;
    return fail_reboot ? -1 : 0;
}
bool timed_event_check_init(void (*cb)(void)) { poll_button = cb; return true; }
void timed_event_check_start(void) { assert(poll_button); }
int ak_thread_create(ak_pthread_t *t, thread_func fn, void *a, int stack, int prio)
{
    button_thread = fn;
    return 0;
}
bool gpio_read(int pin, GPIO_LEVEL *value)
{
    assert(pin == 60);
    *value = GPIO_LEVEL_LOW;
    return true;
}
void ak_sleep_ms(const int ms)
{
    assert(ms == 500);
    if (++polls == 10) longjmp(button_exit,1);
}
static void press_reset(void)
{
    polls = 0;
    if (!setjmp(button_exit)) button_thread(NULL);
    // Only the UI loop may switch pages.
    poll_button();
}
static void tick(int n) { while (n-- && page->timer) page->timer(); }
static void key(KEY_INDEX k) { assert(page == &layout_system_set); keys[k](); }

static void test_language(void)
{
    os_layout_goto(&layout_system_set);
    for (int i = 0; i < 3; ++i) {
        key(KEY_INDEX_POUND); key(KEY_INDEX_UP);
        assert(lang == language_persian && stored == language_english);
        fail_save = true;
        if (i == 2) timeout(); else key(i ? KEY_INDEX_STAR : KEY_INDEX_POUND);
        assert(errors == i + 1 && lang == stored && saves == errors && font_changes == 2*errors);
        key(KEY_INDEX_POUND);
        tick(45);
        assert(page == (i == 2 ? &layout_standby : &layout_system_set));
    }
    os_layout_goto(&layout_system_set);
    fail_save = false;
    key(KEY_INDEX_POUND); key(KEY_INDEX_DOWN); key(KEY_INDEX_STAR);
    assert(stored == language_persian && saves == 4);
    key(KEY_INDEX_POUND); key(KEY_INDEX_UP); key(KEY_INDEX_POUND);
    assert(stored == language_english && saves == 5);
    puts("PASS: language rollback, font reload, X/OK, idle timeout and retry");
}

static void confirm_reset(void)
{
    SystemSetClass.cur_focus.main = SYSTEM_SET_RESET_FOCUS;
    os_layout_goto(&layout_system_set);
    key(KEY_INDEX_POUND);
    assert(no == 0xffff0000 && yes == 0xffffffff);
    key(KEY_INDEX_POUND);
    assert(page == &layout_system_set && SystemSetClass.cur_focus.layer == SYSTEM_SET_MAIN_LAYER);
    key(KEY_INDEX_POUND); key(KEY_INDEX_UP);
    assert(yes == 0xffff0000 && no == 0xffffffff);
    key(KEY_INDEX_STAR);
    key(KEY_INDEX_POUND);
    assert(no == 0xffff0000 && yes == 0xffffffff);
    key(KEY_INDEX_DOWN); key(KEY_INDEX_POUND);
    assert(page == &layout_info && message == RESET_SYSTEM && !timeout && reader == READER_BLOCKED);
}

static void test_reset(FactoryStage fault, bool reboot_error)
{
    // Start a fresh simulated boot for each terminal state.
    layout_info.init();
    reader = READER_DOOR;
    stop_at = fault;
    next = FACTORY_PREPARE;
    completed = failures = progress = reboots = resets = 0;
    fail_reboot = reboot_error;
    confirm_reset();
    tick(1);
    if (fault != FACTORY_PREPARE) {
        press_reset();
        assert(!resets && message == RESET_SYSTEM);
    }
    tick(200);
    if (fault == FACTORY_DONE) {
        assert(progress == 1 && completed == 1 && reboots == 1 && failures == reboot_error);
        assert(page == &layout_info && reader == READER_BLOCKED);
    } else {
        assert(!progress && !completed && !reboots && failures == 1);
        if (fault == FACTORY_COMMIT) {
            press_reset();
            assert(!resets && page == &layout_info && reader == READER_BLOCKED);
        } else assert(page == &layout_dial && reader == READER_DOOR);
    }
}
int main(void)
{
    layout_info.init();
    reset_button_init();
    layout_system_set.init();
    test_language();
    for (int ok = 0; ok < 2; ++ok) {
        fail_save = !ok;
        int before = errors;
        press_reset();
        assert(page == &layout_info);
        tick(130);
        assert(page == &layout_dial && completed == ok && errors == before + !ok && !reboots);
    }
    for (int l = 0; l < language_total; ++l) {
        stored = lang = l;
        for (int f = FACTORY_PREPARE; f <= FACTORY_DONE; ++f)
            test_reset(f, false);
        test_reset(FACTORY_DONE,true);
    }
    puts("PASS: bilingual No by default, highlight, reset button isolation, failure blocking and one simulated reboot");
    return 0;
}
