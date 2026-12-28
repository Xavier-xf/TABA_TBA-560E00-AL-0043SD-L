#!/bin/sh
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rtc-sync.XXXXXXXX")
trap 'rm -f "$tmp/test" "$tmp/log"; rmdir "$tmp"' EXIT

# No host RTC or wall clock access. Drive the real worker one minute at a time.
"${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
    -I"$app/include/anyka" -I"$app/system/src" \
    "$app/system/src/rtc_sync.c" "$tests/test_rtc_sync.c" \
    -Wl,--wrap=clock_nanosleep,--wrap=time,--wrap=open,--wrap=ioctl,--wrap=close -o "$tmp/test"
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
for zone in UTC0 TST-3:30; do
    TZ="$zone" "$tmp/test" >"$tmp/log"
    grep -Fq 'RTC-SYS +3s -> +0s verified' "$tmp/log"
    grep -Fq 'RTC-SYS -2s -> +0s verified' "$tmp/log"
    if grep -Eq 'RTC-SYS .* -> [+-][2-9][0-9]*s verified' "$tmp/log"; then exit 1; fi
    grep 'PASS:' "$tmp/log"
done
