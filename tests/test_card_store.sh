#!/bin/sh
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
src=$tests/../app_cu_datin/system/src
work=$(mktemp -d "${TMPDIR:-/tmp}/taba-cards-test.XXXXXXXX")
trap 'rm -f "$work/test" "$work/export" "$work/card_data" "$work/card_data.tmp" "$work/out"; rmdir "$work"' EXIT
compile() {
    "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -pthread -O1 -g -U_FORTIFY_SOURCE \
        -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
        -DCARD_ID_DATA_PATH='"card_data"' -I"$src" "$src/card_store.c" "$src/card_file.c" "$@"
}
compile "$tests/../tools/card_export.c" -o "$work/export"
compile "$tests/test_card_store.c" -Wl,--wrap=pwrite,--wrap=fsync,--wrap=rename,--wrap=fstatvfs,--wrap=realloc,--wrap=pread -o "$work/test"
cd "$work"
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
ulimit -c 0
./test
