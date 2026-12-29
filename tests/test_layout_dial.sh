#!/bin/sh
set -eu

tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/layout-dial.XXXXXXXX")
trap 'rm -f "$bin"' EXIT

# A fifth write to the four-byte subarray can land in struct padding, not a red zone.
for diag in 0 1; do
    "${CC:-cc}" -std=gnu11 -fsanitize=bounds -fno-sanitize-recover=bounds \
        -DKEY_DIAG="$diag" -pthread -Werror=format -Wformat \
        -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
        -I"$app/system/src" -I"$app/system/ui" "$app/system/layout/layout_dial.c" \
        "$app/system/layout/layout_password.c" "$app/system/src/dialog_box.c" \
        "$app/system/layout/layout_standby.c" "$app/system/layout/layout_settings.c" \
        "$app/system/layout/layout_time_set.c" "$app/system/layout/language.c" \
        "$app/system/layout/layout_calling.c" \
        -ffunction-sections -fdata-sections -Wl,--gc-sections,--wrap=date_set \
        "$app/system/layout/layout_base.c" "$app/os_lib/os_standby.c" "$tests/test_layout_dial.c" -o "$bin"
    "$bin"
done
