#!/bin/sh
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/settings-ui.XXXXXXXX")
trap 'rm -f "$bin"' EXIT
# No devices, DATA files or real reboot. The UI drives only mock services.
"${CC:-cc}" -std=gnu11 -O1 -Wall -Werror=implicit-function-declaration -pthread \
    -fsanitize=undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections \
    -I"$app/include/api" -I"$app/include/anyka" -I"$app/system/layout" \
    -I"$app/system/src" -I"$app/system/ui" "$tests/test_settings_ui.c" \
    "$app/system/layout/layout_base.c" "$app/system/layout/language.c" \
    "$app/system/layout/layout_info.c" "$app/system/layout/layout_system_set.c" \
    "$app/system/src/dialog_box.c" "$app/system/src/reset_btn.c" \
    -Wl,--gc-sections,--wrap=system,--wrap=usleep -o "$bin"
"$bin"
