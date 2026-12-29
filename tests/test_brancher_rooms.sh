#!/usr/bin/env bash
set -euo pipefail

tests=$(cd -- "$(dirname -- "$0")" && pwd)
src=$tests/../switch/code
tmp=$(mktemp -d "${TMPDIR:-/tmp}/brancher-rooms.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
ulimit -c 0

# Use the MCU's own storage, DIP and event code. Only the 8051 peripherals are mocked.
sed '/^#include/d' "$src"/include/{kevin_function,msg_event,interrupt,drv_iap}.h > "$tmp/brancher.h"
sed '/^#include/d; s/ interrupt INT_VECTOR_UART1//' "$src/kevin_function.c" > "$tmp/kevin.inc"
sed '/^#include/d; s/ interrupt 1 / /' "$src/Interrupt.c" > "$tmp/timer.inc"
sed '/^#include/d' "$src/msg_event.c" > "$tmp/events.inc"

export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
for unit in runtime rooms; do
    "${CC:-cc}" -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
        -funsigned-char -fshort-enums -Werror=implicit-function-declaration -Werror=incompatible-pointer-types \
        -I"$tmp" "$tests/test_brancher_$unit.c" -o "$tmp/$unit"
done
"$tmp/rooms"
for scenario in timer unlock arbitration exit query heartbeat redial uart; do
    "$tmp/runtime" "$scenario"
done
