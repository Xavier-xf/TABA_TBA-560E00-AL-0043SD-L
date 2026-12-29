#!/bin/sh
set -eu

tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/door-lock.XXXXXXXX")
trap 'rm -f "$bin"' EXIT

# Host libc/pthread plus production C files. Never link a GPIO or serial driver.
"${CC:-cc}" -std=gnu11 -Werror=implicit-function-declaration -pthread \
    -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
    -I"$app/system/src" -I"$app/system/ui" "$tests/test_door_lock.c" \
    "$app/system/src/gpio_control.c" "$app/system/src/swiping_card.c" \
    "$app/system/layout/layout_password.c" "$app/system/src/dialog_box.c" \
    -Wl,--wrap=pthread_create,--wrap=clock_gettime,--wrap=nanosleep,--wrap=pthread_condattr_setclock \
    -Wl,--wrap=pthread_cond_wait,--wrap=pthread_cond_timedwait \
    -Wl,--wrap=pthread_cond_signal,--wrap=pthread_cond_broadcast -o "$bin"

# Separate processes reset singleton state, including lazy worker initialization.
for scenario in password card overlap intercom-limit low-retry no-worker no-timed-wait no-clock amplifier; do
    "$bin" "$scenario" >/dev/null
done
