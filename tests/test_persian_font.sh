#!/bin/sh
set -eu

tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/persian-font.XXXXXXXX")
trap 'rm -f "$bin"' EXIT
ulimit -c 0

# Use the production renderer and ROM, with host FreeType in place of the ARM library.
"${CC:-cc}" -std=gnu11 -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
    -Werror=implicit-function-declaration -Werror=format -Wformat \
    -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
    -I"$app/system/ui" -I"$app/ui_lib" -I"$app/video_pro_lib" \
    "$tests/test_persian_font.c" "$app/ui_lib/font_decodec.c" \
    "$app/ui_lib/arabic_converter.c" "$app/ui_lib/ui.c" "$app/system/layout/language.c" \
    -Wl,--wrap=FT_Load_Char $(pkg-config --cflags --libs freetype2) -lm -o "$bin"
# LeakSanitizer cannot inspect threads in a ptraced sandbox. Keep ASan and UBSan enabled.
ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" "$bin" "$app/system/ui/rom.bin"
