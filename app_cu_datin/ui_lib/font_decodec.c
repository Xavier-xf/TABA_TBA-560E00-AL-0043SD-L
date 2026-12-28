#include "ui_api.h"
#include "stdlib.h"
#include <ft2build.h>
#include "math.h"
#include "ak_mem.h"
#include "rom.h"
#include "ui.h"
#include "string.h"
#include <wchar.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include "digit_outlines.h"


static int font_file_size = 0;
static unsigned char* font_file_addres = NULL;

extern unsigned char* rom_base_addres;

extern bool position_adj(const position* str_temp_pos,int dst_width,int dst_height,align align,position* dst_pos);

unsigned char* fb_gui_addres_get(const position* pos,int* row_byte);


void font_file_load(const resource* resource)
{
    font_file_size = resource->size;
    font_file_addres = rom_base_addres + resource->id;
}

#if 1
static wchar_t persian_number_index(unsigned char c){

	switch(c){
		case '0': 
			return 0x6F0;
			break;
		case '1': 
			return 0x6F1;
			break;
		case '2': 
			return 0x6F2;
			break;
		case '3': 
			return 0x6F3;
			break;
		case '4': 
			return 0x6F4;
			break;
		case '5': 
			return 0x6F5;
			break;
		case '6': 
			return 0x6F6;
			break;
		case '7': 
			return 0x6F7;
			break;
		case '8': 
			return 0x6F8;
			break;
		case '9': 
			return 0x6F9;
			break;
		default :
			return 0x6F0;
			break;
	}
}
#endif

static int utf2_unicode(wchar_t* des, int size, const char* str_temp, bool persian)
{
    int s = 0, d = 0;
    while (s < size) {
        unsigned char c = str_temp[s];
        if ((c & 0x80) == 0) {
            des[d++] = persian && c >= '0' && c <= '9' ? persian_number_index(c) : c;
            s++;
        }else if((c & 0xE0) == 0xC0 && s + 1 < size){  ///< 110x-xxxx 10xx-xxxx
            wchar_t *wideChar = &des[d++];
            *wideChar  = (str_temp[s + 0] & 0x3F) << 6;
            *wideChar |= (str_temp[s + 1] & 0x3F);
            s += 2;
        }else if((c & 0xF0) == 0xE0 && s + 2 < size){  ///< 1110-xxxx 10xx-xxxx 10xx-xxxx
            wchar_t *wideChar = &des[d++];
            *wideChar  = (str_temp[s + 0] & 0x1F) << 12;
            *wideChar |= (str_temp[s + 1] & 0x3F) << 6;
            *wideChar |= (str_temp[s + 2] & 0x3F);
            s += 3;
        } else if((c & 0xF8) == 0xF0 && s + 3 < size){
            wchar_t *wideChar =  &des[d++];
            *wideChar  = (str_temp[s + 0] & 0x0F) << 18;
            *wideChar |= (str_temp[s + 1] & 0x3F) << 12;
            *wideChar |= (str_temp[s + 2] & 0x3F) << 6;
            *wideChar |= (str_temp[s + 3] & 0x3F);
            s += 4;
        } else {
            break;
        }
    }
    return d;
}


 
/* Draw the same ten proportional outlines in fixed-width cells at every UI size.
 * FreeType's bitmap origin is bottom left. Convert the 1024-unit paths to 26.6
 * directly in the existing line buffer, without creating a second face or bitmap. */
static bool draw_digit(FT_Library library, FT_Bitmap *line, unsigned int digit,
                       FT_Pos left, int baseline, int advance, int height)
{
    digit_outline glyph = digit_outlines[digit];
    FT_Vector points[DIGIT_MAX_POINTS];
    char tags[DIGIT_MAX_POINTS];
    FT_Outline path = {
        .n_contours = glyph.count, .n_points = glyph.ends[glyph.count - 1] + 1,
        .contours = glyph.ends, .points = points, .tags = tags,
        .flags = FT_OUTLINE_REVERSE_FILL
    };
    FT_Pos bottom = ((int)line->rows - baseline) * 64;
    for (int k = 0; k < path.n_points; ++k) {
        points[k].x = left + (glyph.points[k].x * advance + 8) / 16;
        points[k].y = bottom + (glyph.points[k].y * height + 8) / 16;
        tags[k] = glyph.points[k].tag;
    }
    return FT_Outline_Get_Bitmap(library, &path, line) == 0;
}

extern wchar_t* convertArabic(wchar_t* normal,wchar_t* conver_str);
bool font_decodec(font_decodec_info* info)
	//(const char* string, unsigned int font_color , const position* res_pos, const point* offset, align align,int font_size)
{
	//unsigned long long start = os_get_ms();
    FT_Library library = NULL;
    FT_Face face = NULL, fallback = NULL;
    bool persian = language_get() == language_persian;
    size_t len = strlen(info->string);
    wchar_t unicode_str[256] = {0};
    if (len >= sizeof(unicode_str) / sizeof(unicode_str[0]))
        return false;
    unsigned char* buffer = NULL;
    bool reslut = true;

	if(FT_Init_FreeType(&library))
    {
		printf("free init ft fail \n\r");
		reslut =  false;
        goto FONT_DECODEC_FINISH;
	}


	if(FT_New_Memory_Face(library,font_file_addres,font_file_size,0,&face))
    {
		printf("new memory face fail \n\r");
		reslut =  false;
        goto FONT_DECODEC_FINISH;
	}


	if(FT_Set_Char_Size(face,info->font_size*64,0,0,0))
    {
		printf("setting char size fail \n\r");
		reslut =  false;
        goto FONT_DECODEC_FINISH;
	}

	FT_Matrix matrix;

	double angle = ( 0.0 / 360 ) * 3.14159 * 2; 
    matrix.xx = (FT_Fixed)( cos( angle ) * 0x10000L );
    matrix.xy = (FT_Fixed)(-sin( angle ) * 0x10000L );
    matrix.yx = (FT_Fixed)( sin( angle ) * 0x10000L );
    matrix.yy = (FT_Fixed)( cos( angle ) * 0x10000L );

    int unicode_num;
    if (persian) {
        wchar_t normal[256] = {0};
        utf2_unicode(normal, len, info->string, true);
        convertArabic(normal, unicode_str);
        // Lam-alef ligatures consume two input letters but only produce one glyph.
        unicode_num = wcslen(unicode_str);
    } else {
        unicode_num = utf2_unicode(unicode_str, len, info->string, false);
    }

    int ascender = face->size->metrics.ascender >> 6;
    int image_width = info->pos->vector.width;
    int image_height = ascender * 3 / 2;
    // Leave space for Persian accents and BYEKAN capitals above the common baseline.
    if (persian && image_height < info->pos->vector.height) {
        int pad = info->font_size / 8;
        if (pad * 2 > info->pos->vector.height - image_height)
            pad = (info->pos->vector.height - image_height) / 2;
        ascender += pad;
        image_height += pad * 2;
    }
    if (image_height > info->pos->vector.height)
        image_height = info->pos->vector.height;
	buffer = (unsigned char*)ak_mem_alloc(MODULE_ID_APP,image_width*image_height);
	if(buffer == NULL)
	{
		reslut = false;
        goto FONT_DECODEC_FINISH;
	}
	memset(buffer, 0, image_width*image_height);

    FT_Int n, i, j, p, q, x_max, x_base, y_base;
	FT_Vector pen = {0,0};

    FT_Bitmap line = {
        .buffer = buffer, .rows = image_height, .width = image_width, .pitch = image_width,
        .pixel_mode = FT_PIXEL_MODE_GRAY, .num_grays = 256
    };
    /* Preserve the original digit advance; use one visible height and baseline for 0-9. */
    int advance = (info->font_size * 555 + 500) / 1000;
    int digit_height = (info->font_size * 74 + 50) / 100;
    int width = 0;
    for (n = 0; n < unicode_num; ++n) {
        wchar_t ch = unicode_str[n];
        /* Persian digits have already been converted to U+06F0..U+06F9. */
        if (ch >= '0' && ch <= '9' &&
            draw_digit(library, &line, ch - '0', pen.x, ascender, advance, digit_height)) {
            pen.x += advance * 64;
            int end = pen.x >> 6;
            if (end > width)
                width = end < image_width ? end : image_width;
            continue;
        }
        FT_Face glyph_face = face;
        if (persian && !FT_Get_Char_Index(face, unicode_str[n])) {
            // Load the other ROM font once, only for missing glyphs such as the OK key.
            if (!fallback &&
                (FT_New_Memory_Face(library, rom_base_addres + ROM_R_FONT_BYEKAN_TTF,
                                    ROM_R_FONT_BYEKAN_TTF_SIZE, 0, &fallback) ||
                 FT_Set_Char_Size(fallback, info->font_size * 64, 0, 0, 0))) {
                reslut = false;
                goto FONT_DECODEC_FINISH;
            }
            if (FT_Get_Char_Index(fallback, unicode_str[n]))
                glyph_face = fallback;
        }
        FT_Set_Transform(glyph_face, &matrix, &pen);
        if (FT_Load_Char(glyph_face, unicode_str[n], FT_LOAD_RENDER))
        {
            printf("load %c fail \n\r",unicode_str[n]);
            continue;
        }

        FT_GlyphSlot slot = glyph_face->glyph;
        x_base = slot->bitmap_left;
        y_base = ascender - slot->bitmap_top;
        int rows = slot->bitmap.rows;
        int dot_shift = 0;
        if (ch == ':') {
            int reference = persian ? (info->font_size * 55 + 50) / 100 : digit_height;
            /* Keep the baseline of Persian words; centre time separators on digits. */
            if (!persian || (n && unicode_str[n - 1] >= 0x06F0 && unicode_str[n - 1] <= 0x06F9))
                y_base = ascender - (reference + rows) / 2;

            /* Aim for 5/8 of the digit height, moving both dots equally without scaling them. */
            int target = reference * 5 / 8;
            if (target > rows)
                dot_shift = (target - rows + 1) / 2;
        }
        x_max = x_base + slot->bitmap.width;
        if (x_max > width)
            width = x_max < image_width ? x_max : image_width;
        for (q = 0; q < rows; ++q) {
            int row = y_base + q;
            if (dot_shift)
                row += q < rows / 2 ? -dot_shift : dot_shift;
            if (row < 0 || row >= image_height)
                continue;
            for (i = x_base, p = 0; i < x_max; ++i, ++p) {
                if (i < 0 || i >= image_width)
                    continue;
                // Overlapping Persian glyphs must not erase or thin the preceding stroke.
                unsigned char *pixel = &buffer[row * image_width + i];
                unsigned char coverage = slot->bitmap.buffer[q * slot->bitmap.pitch + p];
                if (!persian || coverage > *pixel)
                    *pixel = coverage;
            }
        }
        pen.x += slot->advance.x;
        pen.y += slot->advance.y;
    }	

    position display_pos;
	int height = image_height;
	if(position_adj(info->pos, width,height, info->align,&display_pos) == false){

		printf("adj position fail %s\n\r",info->string);
		reslut =  false;
        goto FONT_DECODEC_FINISH;
	}
	if(info->offset!= NULL)
	{
    	display_pos.point.x += info->offset->x;
		display_pos.point.y += info->offset->y;
	}
	
	int row_byte;
	unsigned char* dst_addr_start = fb_gui_addres_get(&display_pos, &row_byte);

	unsigned char* palpha = buffer;

	unsigned char sub_alpha;

	for( i = 0 ; i < display_pos.vector.height ; i++)
    {
		unsigned char* dst_addr = dst_addr_start;

		unsigned char* str_temp_addr = palpha;
		
		for(j = 0 ; j < display_pos.vector.width ; j++)
		{
			unsigned char alpha = *str_temp_addr;
			unsigned int s_argb = ((unsigned int)alpha<<24)|(info->font_color&0xFFFFFF);
			unsigned int d_argb = *(unsigned int *)dst_addr;
			
			if(alpha == 0){   
                    
            }
			else if((alpha == 0xFF)||(((d_argb>>24)&0xFF) < ALPHA_LEVEL))
			{
				*(unsigned int*)dst_addr = s_argb;
				
            }
			else
			{ 
                sub_alpha = 255 - alpha;
				unsigned int d_data  = (( d_argb >> 24)* sub_alpha +   alpha * alpha) >> 8;
				d_data <<= 8;
				d_data |= (((d_argb >> 16) & 0xFF)* sub_alpha + ((s_argb >> 16) & 0xFF) * alpha) >> 8;
				d_data <<= 8;
				d_data |= (((d_argb >> 8 ) & 0xFF) * sub_alpha + ((s_argb >>  8) & 0xFF) * alpha) >> 8;
				d_data <<= 8;
				d_data |= (( d_argb  & 0xFF) * sub_alpha + ((s_argb) & 0xFF) * alpha) >> 8;
				*(unsigned int *)dst_addr = d_data;
            }
			str_temp_addr += 1;
			dst_addr += 4;
		}
		dst_addr_start += row_byte;
		palpha  += image_width;
    }
	
FONT_DECODEC_FINISH:

    if(buffer != NULL)
    {
        ak_mem_free(buffer);
    }
    if (fallback) FT_Done_Face(fallback);
    if (face) FT_Done_Face(face);
    if (library) FT_Done_FreeType(library);
	//printf("indoor=================>>font decodec :%llu ms \n\r",os_get_ms() - start);
	return reslut;
}
