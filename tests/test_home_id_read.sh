#!/bin/sh
set -eu

tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/home-id-read.XXXXXXXX")
trap 'rm -f "$bin"' EXIT

# Drive the production decoder, intercom, key callbacks and layout with a fake clock/UART.
"${CC:-cc}" -std=gnu11 -pthread -fsanitize=undefined -fno-sanitize-recover=all \
    -Werror=implicit-function-declaration -Werror=format -Wformat \
    -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
    -I"$app/system/src" -I"$app/system/ui" "$tests/test_home_id_read.c" \
    "$app/system/src/intercom.c" "$app/system/src/dialog_box.c" "$app/system/src/room_index.c" \
    "$app/system/layout/language.c" "$app/system/layout/layout_OutPUT.c" \
    "$app/system/layout/layout_home_id_set.c" -o "$bin"
"$bin" "$@"
if [ "${1:-}" = --save ]; then
    "$bin" --busy
    "$bin" --busy fa
    "$bin" --sources
fi
