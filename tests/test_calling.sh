#!/bin/sh
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/calling.XXXXXXXX")
trap 'rm -f "$bin"' EXIT
"${CC:-cc}" -std=gnu11 -pthread -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
    -Werror=implicit-function-declaration -Werror=format -Wformat \
    -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
    -I"$app/system/src" -I"$app/system/ui" "$tests/test_calling.c" \
    "$app/system/src/intercom.c" "$app/system/src/swiping_card.c" \
    "$app/system/src/leo_audio_play.c" "$app/system/layout/language.c" \
    "$app/system/layout/layout_calling.c" "$app/system/layout/layout_logo.c" -o "$bin"
ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" "$bin"
