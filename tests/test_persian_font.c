#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include "ak_mem.h"
#include "ui.h"
#include "language.h"
#include "rom.h"

extern unsigned char *rom_base_addres;
extern void font_file_load(const resource *font);
static const resource persian = resource_get(ROM_R_FONT_BNAZANIN_TTF);
static const resource english = resource_get(ROM_R_FONT_BYEKAN_TTF);
static enum language current = language_persian;
static unsigned int screen[64][1024];
static FT_ULong glyphs[256];
static int count, fallback_count;
static int only_glyph;
static position box, drawn;
static int colon_left, colon_right;

enum language language_get(void) { return current; }
long ak_get_os_timestamp(void) { return 0; }
void *ak_mem_alloc_(int module, unsigned size, const char *func, long time) { return malloc(size); }
int ak_mem_free(void *ptr) { free(ptr); return 0; }

unsigned char *fb_gui_addres_get(const position *pos, int *stride)
{
    assert(pos->point.x >= 0 && pos->point.x + pos->vector.width <= box.vector.width);
    assert(pos->point.y >= 0 && pos->point.y + pos->vector.height <= box.vector.height);
    drawn = *pos;
    *stride = sizeof(screen[0]);
    return (unsigned char *)&screen[pos->point.y][pos->point.x];
}

FT_Error __real_FT_Load_Char(FT_Face, FT_ULong, FT_Int32);
FT_Error __wrap_FT_Load_Char(FT_Face face, FT_ULong ch, FT_Int32 flags)
{
    assert(count < 256 && ch != 0 && FT_Get_Char_Index(face, ch) != 0);
    glyphs[count++] = ch;
    if (current == language_persian && (ch == 'O' || ch == 'K')) {
        assert(face->stream->base == rom_base_addres + english.id);
        ++fallback_count;
    } else {
        const resource *font = current == language_persian ? &persian : &english;
        assert(face->stream->base == rom_base_addres + font->id);
    }
    FT_Error error = __real_FT_Load_Char(face, ch, flags);
    assert(!error);
    if (ch == ':') {
        colon_left = face->glyph->bitmap_left;
        colon_right = colon_left + face->glyph->bitmap.width;
    }
    /* Hide ink only: keep the shaped glyphs, advances and alignment identical. */
    if (only_glyph && count != only_glyph)
        face->glyph->bitmap.rows = 0;
    return error;
}

static void render_box(const char *str, int width, int height, int size)
{
    box = (position){{0, 0}, {width, height}};
    font_decodec_info text = {.string = str, .font_color = 0xffffffff, .pos = &box,
                              .align = CENTER_MIDDLE, .font_size = size};
    memset(screen, 0, sizeof(screen));
    count = fallback_count = 0;
    colon_left = colon_right = 0;
    assert(font_decodec(&text));
    /* ASCII digits are rendered directly from outlines, not through FT_Load_Char. */
    assert(count || (current == language_english && strspn(str, "0123456789") == strlen(str)));
    for (int y = 0; y < box.vector.height; y++)
        for (int x = 0; x < width; x++)
            if (screen[y][x]) return;
    assert(0 && "no rendered pixels");
}

static void render(const char *str, int width, int size)
{
    render_box(str, width, 40, size);
}

/* Measure the ink, not the font metrics: the two dots must straddle the text centre. */
static void check_colon(const char *str, int width, int height, int size)
{
    render_box(str, width, height, size);
    assert(colon_right > colon_left && drawn.vector.width < width);
    int top[2] = {height, height}, bottom[2] = {-1, -1};
    int dots = 0, previous = 0, gap = 0;
    for (int y = 0; y < height; ++y) {
        int dot = 0;
        for (int x = 0; x < drawn.vector.width; ++x) {
            if (!screen[y][drawn.point.x + x]) continue;
            int colon = x >= colon_left && x < colon_right;
            if (y < top[colon]) top[colon] = y;
            bottom[colon] = y;
            if (colon) dot = 1;
        }
        if (dot && !previous) ++dots;
        if (!dot && dots == 1) ++gap;
        previous = dot;
    }
    assert(dots == 2 && top[0] < top[1] && bottom[0] > bottom[1]);
    assert(abs(top[0] + bottom[0] - top[1] - bottom[1]) <= 1);
    /* Leave at least a third of the visible text height clear between the dots. */
    assert(gap >= (bottom[0] - top[0] + 1) / 3);
}

static void check_english_digits(void)
{
    for (int size = 17; size <= 36; ++size) {
        render("0123456789", 256, size);
        assert(drawn.vector.width % 10 == 0);
        int step = drawn.vector.width / 10;
        int first = -1, last = -1;
        for (int d = 0; d < 10; ++d) {
            int top = 40, bottom = -1, left = step, right = -1;
            for (int y = 0; y < 40; ++y)
                for (int x = 0; x < step; ++x) {
                    if (!screen[y][drawn.point.x + d * step + x]) continue;
                    if (y < top) top = y;
                    if (x < left) left = x;
                    if (x > right) right = x;
                    bottom = y;
                }
            assert(top < bottom && left < right);
            if (!d) { first = top; last = bottom; }
            assert(top == first && bottom == last);
            if (d == 1) {
                /* The stem must reach the baseline without a horizontal foot. */
                int x = drawn.point.x + d * step;
                assert(!memcmp(&screen[(top + bottom) / 2][x], &screen[bottom][x],
                               step * sizeof(screen[0][0])));
            }
            if (d == 8 && size == 25)
                assert(right - left + 1 <= 13 && bottom - top + 1 >= 19);
        }
        check_colon("10:41", 130, 56, size);
    }
    check_colon("11:08", 110, 54, 32);
    check_colon("10:41", 110, 54, 32);
    check_colon("UNIT:", 95, 39, 32);
    check_colon("OUT:", 124, 40, 26);
    check_colon("Guard:", 124, 40, 26);
    check_colon("OUT:", 70, 40, 24);
    check_colon("TAG:", 100, 42, 23);
    check_colon("Unit:", 88, 42, 24);
    check_colon("Stored cards:", 153, 38, 22);
    static const struct { const char *value; int width, height, size; } fields[] = {
        {"2026/12/24", 110, 34, 20}, {"1 8 0 8", 150, 28, 25}, {"128", 46, 40, 24},
        {"3 0 9 9", 92, 60, 22}, {"0123456789", 231, 40, 28}, {"Unit 3099 left", 448, 44, 26},
        {"Please wait 60 seconds", 448, 34, 20}, {"Re-enter New 6-Digit Password:", 414, 36, 22}
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        render_box(fields[i].value, fields[i].width, fields[i].height, fields[i].size);
        assert(drawn.vector.width < fields[i].width);
    }
}

static void check_calling_labels(void)
{
    STRING_ID titles[] = {STR_CALLING_USER, STR_CALLING_GUARD, STR_CALLING_UNAVAILABLE, STR_MONITORING};
    for (unsigned i = 0; i < sizeof(titles) / sizeof(titles[0]); ++i) {
        render_box(font_str(titles[i]), 448, 50, 36);
        assert(drawn.vector.width < 448);
    }
    int fa = current == language_persian;
    const char *caption = font_str(STR_ACTIVE_DEVICES);
    assert(!strcmp(caption, fa ? "مانیتورهای فعال:" : "Active devices:"));
    /* Narrowest caption box: the other side of the badge holds three digits. */
    render_box(caption, fa ? 131 : 153, 36, fa ? 24 : 21);
    assert(drawn.vector.width < box.vector.width);
    for (int n = 1; n <= 512; ++n) {
        char number[8];
        int digits = snprintf(number, sizeof number, "%d", n);
        int width = 6 + 14 * digits;
        render_box(number, width, 36, fa ? 28 : 25);
        assert(drawn.vector.width < width);
        if (fa) {
            assert(count == digits);
            for (int j = 0; j < digits; ++j) assert(glyphs[j] == 0x6f0u + number[j] - '0');
        }
    }
    char line[64];
    snprintf(line, sizeof(line), font_str(STR_UNIT_LEFT), 1234u);
    render_box(line, 448, 44, 26);
    assert(drawn.vector.width < 448);
    if (current == language_persian) {
        int i = 0;
        while (i < count && glyphs[i] != 0x6f1) ++i;
        assert(i > 0 && i + 4 < count && glyphs[i - 1] == ' ' && glyphs[i + 4] == ' ');
        for (int k = 0; k < 4; ++k) assert(glyphs[i + k] == 0x6f1u + k);
    } else {
        assert(!strcmp(line, "Unit 1234 left"));
    }
}

static void check_persian_forms(void)
{
    /* FreeType receives the shaped characters in screen order, left to right. */
    render(font_str(STR_SYSTEM_SET_LANG), 62, 18); /* فارسی */
    assert(count == 5 && glyphs[0] == 0xFBFD && glyphs[1] == 0xFEB3);
    render("ورودی", 155, 20); /* DAL cannot join to the following YEH. */
    assert(count == 5 && glyphs[0] == 0xFBFC);

    static const struct {
        const char *alone, *after_beh;
        FT_ULong isolated, final;
    } forms[] = {
        {"پ", "بپ", 0xFB56, 0xFB57},
        {"چ", "بچ", 0xFB7A, 0xFB7B},
        {"ژ", "بژ", 0xFB8A, 0xFB8B},
        {"ک", "بک", 0xFB8E, 0xFB8F},
        {"گ", "بگ", 0xFB92, 0xFB93},
        {"ی", "بی", 0xFBFC, 0xFBFD},
    };
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); ++i) {
        render(forms[i].alone, 80, 22);
        assert(count == 1 && glyphs[0] == forms[i].isolated);
        render(forms[i].after_beh, 80, 22);
        assert(count == 2 && glyphs[0] == forms[i].final && glyphs[1] == 0xFE91);
    }

    /* JEH joins to the preceding BEH only, never to the following one. */
    render("ژب", 80, 22);
    assert(count == 2 && glyphs[0] == 0xFE8F && glyphs[1] == 0xFB8A);
    render("بژب", 80, 22);
    assert(count == 3 && glyphs[0] == 0xFE8F && glyphs[1] == 0xFB8B && glyphs[2] == 0xFE91);
}

static void check_joined_strokes(const char *word, int size)
{
    unsigned char joined[40][155];
    render(word, 155, size);
    int glyph_count = count;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 155; ++x)
            joined[y][x] = screen[y][x] >> 24;

    /* No stroke may become fainter when its neighbours are drawn. */
    for (only_glyph = 1; only_glyph <= glyph_count; ++only_glyph) {
        render(word, 155, size);
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 155; ++x)
                assert((screen[y][x] >> 24) <= joined[y][x]);
    }
    only_glyph = 0;
}

static void card_hints(void)
{
    render(font_str(STR_RFID_UNIT_NO), 93, 17);
    render(font_str(STR_RFID_CLEAR), 124, 17);
    render(font_str(STR_RFID_DELETE_ALL), 101, 17);
    render(font_str(STR_RFID_SELECT), 93, 26);
    render(font_str(STR_RFID_CONFIRM), 104, 26);
    render(font_str(STR_RFID_CANCEL), 101, 26);
    render(font_str(STR_RFID_ALL), 296, 20);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *fp = fopen(argv[1], "rb");
    assert(fp && fseek(fp, 0, SEEK_END) == 0);
    long size = ftell(fp);
    assert(size >= english.id + english.size && size >= persian.id + persian.size);
    rewind(fp);
    rom_base_addres = malloc(size);
    assert(rom_base_addres && fread(rom_base_addres, 1, size, fp) == (size_t)size);
    fclose(fp);

    font_file_load(&persian);
    check_persian_forms();
    check_joined_strokes("فارسی", 18);
    check_joined_strokes("تنظیمات", 20);
    card_hints();
    assert(!strcmp(font_str(STR_COMMON_YES), "بله") && !strcmp(font_str(STR_COMMON_NO), "خیر"));
    assert(!strcmp(font_str(STR_SET_CONFIGURE_UNIT_ADDR), "خروجی"));
    assert(!strcmp(font_str(STR_CARD_MANAGE_TAG), "تگ / کارت"));
    assert(!strcmp(font_str(STR_CARD_MANAGE_WAIT_DELETE), "در حال حذف"));
    render(font_str(STR_BRANCH_ONLINE), 184, 22);
    assert(count > 0);
    render(font_str(STR_BRANCH_OFFLINE), 132, 22);
    assert(count > 0);
    render(font_str(STR_BRANCH_RETRY), 150, 20);
    assert(count > 0 && fallback_count == 2);
    render(font_str(STR_HOME_ID_SET_BUSY), 92, 20);
    assert(count == 5 && !strcmp(font_str(STR_HOME_ID_SET_BUSY), "مشغول"));
    render(font_str(STR_CALLING_UNAVAILABLE), 310, 36);
    render(font_str(STR_CALLING_BACK), 90, 24);
    render("لالا", 132, 22);
    assert(count == 2 && glyphs[0] == 0xfefb && glyphs[1] == 0xfefb);
    render("12:34", 132, 22);
    assert(count == 5 && glyphs[0] == 0x6F1 && glyphs[2] == ':' && glyphs[4] == 0x6F4);
    check_colon("10:41", 110, 54, 32);
    check_colon("11:08", 110, 54, 32);
    render("1405/10/02", 132, 24);
    assert(count == 10 && glyphs[0] == 0x6F1 && glyphs[3] == 0x6F5 && glyphs[4] == '/' && glyphs[9] == 0x6F2);
    /* Verify digits do not swallow adjacent spaces in Persian prompts and countdowns. */
    char formatted[128];
    snprintf(formatted, sizeof(formatted), font_str(STR_PASSWORD_INPUT_PASSWORD), 6);
    render(formatted, 414, 22);
    assert(glyphs[3] == ' ' && glyphs[4] == 0x6F6 && glyphs[5] == ' ');
    snprintf(formatted, sizeof(formatted), font_str(STR_PASSWORD_WAIT_SECONDS), 60);
    render(formatted, 448, 20);
    int pos60 = -1;
    for (int k = 0; k + 1 < count; k++)
        if (glyphs[k] == 0x6F6 && glyphs[k + 1] == 0x6F0) pos60 = k;
    assert(pos60 > 0 && glyphs[pos60 - 1] == ' ' && glyphs[pos60 + 2] == ' ');
    check_calling_labels();
    /* The number in the factory reset prompt is also displayed forward. */
    render("بازیابی تنظیمات کارخانه 100%", 480, 20);
    assert(glyphs[0] == 0x6F1 && glyphs[1] == 0x6F0 && glyphs[2] == 0x6F0 && glyphs[3] == '%' && glyphs[4] == ' ');
    /* Verify new UI labels fit inside their actual layout bounding boxes without clipping. */
    render(font_str(STR_HOME_ID_OUT_ID), 124, 26);
    render(font_str(STR_HOME_ID_OUT_ID), 116, 24);
    render("128", 46, 24);
    render(font_str(STR_HOME_ID_SET_LIMIT), 448, 20);
    assert(!strcmp(font_str(STR_DIAL_STAR_CLEAR), "برای تصحیح فشار دهید"));
    render(font_str(STR_DIAL_STAR_CLEAR), 338, 26);
    render(font_str(STR_SYSTEM_SET_RESET), 210, 22);
    render(font_str(STR_HOME_ID_SET_M2), 92, 24);
    render(font_str(STR_HOME_ID_SET_M3), 92, 24);
    render("2 3 2 3", 92, 30);
    assert(glyphs[0] == 0x6f2 && glyphs[2] == 0x6f3 && glyphs[4] == 0x6f2 && glyphs[6] == 0x6f3);
    render("3099", 92, 30);
    assert(glyphs[0] == 0x6f3 && glyphs[1] == 0x6f0 && glyphs[2] == 0x6f9 && glyphs[3] == 0x6f9);
    render("تابا الکترونیک", 480, 24);
    for (int i = 0; i < STR_TOTAL; i++) {
        char text[256];
        int len = snprintf(text, sizeof(text), font_str(i), 6);
        assert(len > 0 && (size_t)len < sizeof(text));
        render(text, 1024, 22);
    }
    current = language_english;
    font_file_load(&english);
    check_english_digits();
    check_calling_labels();
    puts("PASS: uniform 0-9 at 17-36 px, no foot on 1, centred and spaced colons, numeric field widths");
    card_hints();
    assert(!strcmp(font_str(STR_COMMON_YES), "Yes") && !strcmp(font_str(STR_COMMON_NO), "No"));
    assert(!strcmp(font_str(STR_CARD_MANAGE_TAG), "TAG:"));
    assert(!strcmp(font_str(STR_CARD_MANAGE_WAIT_DELETE), "Deleting..."));
    render(font_str(STR_BRANCH_RETRY), 150, 20);
    assert(count == 9 && glyphs[0] == 'O' && glyphs[1] == 'K');
    render(font_str(STR_HOME_ID_SET_BUSY), 92, 20);
    assert(count == 4 && !strcmp(font_str(STR_HOME_ID_SET_BUSY), "Busy"));
    render(font_str(STR_CALLING_UNAVAILABLE), 310, 36);
    render(font_str(STR_CALLING_BACK), 90, 24);
    free(rom_base_addres);
    printf("PASS: %d Persian strings, contextual forms, joined strokes, ligatures, ROM fallback, digits and English switch\n", STR_TOTAL);
    return 0;
}
