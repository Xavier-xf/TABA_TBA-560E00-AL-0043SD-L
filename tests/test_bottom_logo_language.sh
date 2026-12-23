#!/bin/sh
set -eu

lang_h="app_cu_datin/system/layout/language.h"
lang_c="app_cu_datin/system/layout/language.c"
layout_base="app_cu_datin/system/layout/layout_base.c"
layout_system_set="app_cu_datin/system/layout/layout_system_set.c"
layout_calling="app_cu_datin/system/layout/layout_calling.c"
logo_resource="app_cu_datin/system/ui/r/img/taba_icon.png"
expected_logo_sha256="55fa360582c0a4b97b976e7edad70ad0ed45ce8b4cdb290be116e8cb484f6051"

grep -Eq 'STR_LOGO_TABA' "$lang_h"
grep -Eq 'STR_LOGO_ELECTRONICS' "$lang_h"

grep -Eq '\{"TABA", "تابا"\}' "$lang_c"
grep -Eq '\{"Electronics", "الکترونیک"\}' "$lang_c"

grep -Eq 'font_str\(STR_LOGO_TABA\)' "$layout_base"
grep -Eq 'font_str\(STR_LOGO_ELECTRONICS\)' "$layout_base"
grep -Fq 'position brand_pos = {{0, 222}, {480, 34}};' "$layout_base"
grep -Eq 'text_init\(&brand_text, &brand_pos, 24\)' "$layout_base"

grep -Eq 'static void system_set_logo_refresh\(void\)' "$layout_system_set"
grep -Fq 'position star_pos = TABA_LOGO_POS;' "$layout_base"
grep -Fq 'position pos = TABA_LOGO_POS;' "$layout_system_set"
grep -Eq 'gui_erase\(&pos, 0x00\);' "$layout_system_set"
grep -Eq 'taba_btn_display\(\);' "$layout_system_set"
grep -Eq 'font_file_reload\(\);' "$layout_system_set"
grep -Eq 'SystemSetClass.widget_show.font\(\);' "$layout_system_set"
grep -Eq 'system_set_logo_refresh\(\);' "$layout_system_set"

grep -Eq 'static void calling_text_area_clear\(void\)' "$layout_calling"
grep -Eq 'calling_text_area_clear\(\);' "$layout_calling"
! grep -Eq 'reverse\(' "$layout_calling"
grep -Fq 'snprintf(string, sizeof(string), "%s NO.%u ...", (char *)font_str(STR_CALLING_USER), number);' "$layout_calling"
grep -Fq 'snprintf(string, sizeof(string), "%s %u", (char *)font_str(STR_CALLING_USER), number);' "$layout_calling"
grep -Fq 'text_display(&notice, font_str(STR_CALLING_UNAVAILABLE));' "$layout_calling"
grep -Fq 'text_display(&label, font_str(STR_CALLING_BACK));' "$layout_calling"

actual_logo_sha256="$(sha256sum "$logo_resource" | awk '{print $1}')"
[ "$actual_logo_sha256" = "$expected_logo_sha256" ]

echo "bottom logo language checks passed"
