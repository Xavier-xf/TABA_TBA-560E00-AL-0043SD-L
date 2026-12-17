#!/bin/sh
set -eu

tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
bin=$(mktemp "${TMPDIR:-/tmp}/audio-play-recovery.XXXXXXXX")
trap 'rm -f "$bin"' EXIT

for diag in 0 1; do
    "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -pthread \
        -DKEY_DIAG="$diag" -I"$app/include/anyka" -I"$app/include/api" -I"$app/include/libmad" \
        -I"$app/system/src" "$app/audio_play_lib/audio_play.c" "$app/audio_output_lib/audio_output.c" \
        "$tests/test_audio_play_recovery.c" -o "$bin"
    "$bin"
done
