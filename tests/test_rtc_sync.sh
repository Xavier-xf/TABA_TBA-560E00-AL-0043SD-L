#!/bin/sh
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rtc-sync.XXXXXXXX")
trap 'rm -f "$tmp/test" "$tmp/log"; rmdir "$tmp"' EXIT

export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
# No host RTC or wall clock access. Drive the real worker one minute at a time.
for aging in 0 1; do
    "${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -pthread \
        -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie \
        -DTABA_CLOCK_AGING="$aging" -I"$app/include/anyka" -I"$app/system/src" \
        "$app/system/src/rtc_sync.c" "$tests/test_rtc_sync.c" \
        -Wl,--wrap=adjtimex,--wrap=clock_nanosleep,--wrap=time,--wrap=open,--wrap=ioctl,--wrap=close \
        -Wl,--wrap=system,--wrap=clock_settime -o "$tmp/test"
    for zone in UTC0 TST-3:30; do
        TZ="$zone" "$tmp/test" >"$tmp/log"
        grep -Fq 'RTC-SYS +3s -> +0s verified' "$tmp/log"
        grep -Fq 'RTC-SYS -2s -> +0s verified' "$tmp/log"
        if grep -Eq 'RTC-SYS .* -> [+-][2-9][0-9]*s verified' "$tmp/log"; then exit 1; fi
        if [ "$aging" = 1 ]; then
            test "$(grep -Fc 'SYS freq=-5963776 (-91 ppm) verified' "$tmp/log")" = 1
            grep -Fq 'SYS freq mismatch: expected=-5963776 actual=0' "$tmp/log"
        fi
        grep 'PASS:' "$tmp/log"
    done
done
