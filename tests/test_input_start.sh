#!/bin/sh
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/input-start.XXXXXXXX")
trap 'rm -f "$bin"' EXIT
compile() {
    "${CC:-cc}" -std=gnu11 -O1 -pthread -ffunction-sections -fdata-sections \
        -fsanitize=undefined -fno-sanitize-recover=all -Wl,--gc-sections \
        -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
        -I"$app/system/src" -I"$app/system/ui" -I"$app/queue_lib" "$@" -o "$bin"
    "$bin"
}
compile "$tests/test_key_input.c"
compile "$tests/test_uart_start.c" \
    -Wl,--wrap=open,--wrap=close,--wrap=isatty,--wrap=fcntl,--wrap=tcgetattr,--wrap=tcsetattr,--wrap=tcflush
