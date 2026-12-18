#!/usr/bin/env bash
set -euo pipefail

tests=$(cd -- "$(dirname -- "$0")" && pwd)
src=$tests/../switch/code
tmp=$(mktemp -d "${TMPDIR:-/tmp}/brancher-rooms.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
ulimit -c 0

# Use the MCU's own storage, DIP and event code. Only the 8051 peripherals are mocked.
sed '/^#include/d' "$src"/include/{kevin_function,msg_event,interrupt,drv_iap}.h > "$tmp/brancher.h"
sed -n '/^uint8_t dip_switch_value/,/^static void close_all_call_home/{
    /^static void close_all_call_home/!p
}
/^static void get_user_data/,/^#define UART1_RX_BUFF_SIZE/{
    /^#define UART1_RX_BUFF_SIZE/!p
}' "$src/kevin_function.c" > "$tmp/storage.inc"
sed '/^#include/d' "$src/msg_event.c" > "$tmp/events.inc"
"${CC:-cc}" -std=gnu11 -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
    -Werror=implicit-function-declaration -Werror=incompatible-pointer-types \
    -I"$tmp" "$tests/test_brancher_rooms.c" -o "$tmp/test"
ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}" "$tmp/test"
