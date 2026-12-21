#!/bin/sh
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
work=$(mktemp -d "${TMPDIR:-/tmp}/taba-rfid.XXXXXXXX")
trap 'rm -f "$work/test" "$work/card_data" "$work/card_data.tmp"; rmdir "$work"' EXIT
# Only synthetic records in a private directory. The storage path is overridden at compile time.
"${CC:-cc}" -std=gnu11 -pthread -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
    -Werror=implicit-function-declaration -Werror=format -Wformat -DCARD_ID_DATA_PATH='"card_data"' \
    -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
    -I"$app/system/src" -I"$app/system/ui" "$tests/test_card_manage.c" \
    "$app/system/src/card_store.c" "$app/system/src/card_file.c" "$app/system/src/swiping_card.c" \
    "$app/system/layout/layout_card_manage.c" "$app/system/layout/language.c" \
    -Wl,--wrap=fsync -o "$work/test"
cd "$work"
ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" ./test
