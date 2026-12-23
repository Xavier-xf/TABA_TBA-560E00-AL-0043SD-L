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
static position box;

enum language language_get(void) { return current; }
long ak_get_os_timestamp(void) { return 0; }
void *ak_mem_alloc_(int module, unsigned size, const char *func, long time) { return malloc(size); }
int ak_mem_free(void *ptr) { free(ptr); return 0; }

unsigned char *fb_gui_addres_get(const position *pos, int *stride)
{
    assert(pos->point.x >= 0 && pos->point.x + pos->vector.width <= box.vector.width);
    assert(pos->point.y >= 0 && pos->point.y + pos->vector.height <= box.vector.height);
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
    return error;
}

static void render(const char *str, int width, int size)
{
    box = (position){{0, 0}, {width, 40}};
    font_decodec_info text = {.string = str, .font_color = 0xffffffff, .pos = &box,
                              .align = CENTER_MIDDLE, .font_size = size};
    memset(screen, 0, sizeof(screen));
    count = fallback_count = 0;
    assert(font_decodec(&text));
    assert(count > 0);
    for (int y = 0; y < box.vector.height; y++)
        for (int x = 0; x < width; x++)
            if (screen[y][x]) return;
    assert(0 && "no rendered pixels");
}

static void card_hints(void)
{
    render(font_str(STR_RFID_UNIT_NO), 93, 17);
    render(font_str(STR_RFID_CLEAR), 124, 17);
    render(font_str(STR_RFID_DELETE_ALL), 101, 17);
    render(font_str(STR_RFID_SELECT), 93, 17);
    render(font_str(STR_RFID_CONFIRM), 104, 17);
    render(font_str(STR_RFID_CANCEL), 101, 17);
    render(font_str(STR_RFID_ALL), 330, 21);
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
    card_hints();
    assert(!strcmp(font_str(STR_COMMON_YES), "بله") && !strcmp(font_str(STR_COMMON_NO), "خیر"));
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
    /* Verify calling room number is rendered forward (1-2-3, not 3-2-1) and factory 100% is forward. */
    render("در حال تماس 123", 310, 36);
    assert(glyphs[0] == 0x6F1 && glyphs[1] == 0x6F2 && glyphs[2] == 0x6F3 && glyphs[3] == ' ');
    render("بازیابی تنظیمات کارخانه 100%", 480, 20);
    assert(glyphs[0] == 0x6F1 && glyphs[1] == 0x6F0 && glyphs[2] == 0x6F0 && glyphs[3] == '%' && glyphs[4] == ' ');
    /* Verify new UI labels fit inside their actual layout bounding boxes without clipping. */
    render(font_str(STR_HOME_ID_OUT_ID), 124, 26);
    render(font_str(STR_HOME_ID_OUT_ID), 116, 24);
    render("128", 46, 24);
    render(font_str(STR_HOME_ID_SET_LIMIT), 448, 20);
    render("تابا الکترونیک", 480, 24);
    for (int i = 0; i < STR_TOTAL; i++) {
        char text[256];
        int len = snprintf(text, sizeof(text), font_str(i), 6);
        assert(len > 0 && (size_t)len < sizeof(text));
        render(text, 1024, 22);
    }
    current = language_english;
    font_file_load(&english);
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
    printf("PASS: %d Persian strings, ligatures, ROM fallback, digits and English switch\n", STR_TOTAL);
    return 0;
}
