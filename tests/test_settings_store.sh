#!/bin/sh
set -eu
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
app=$tests/../app_cu_datin
src=$app/system/src
dir=$(mktemp -d "${TMPDIR:-/tmp}/taba-settings.XXXXXXXX")
trap 'rm -rf "$dir"' EXIT
# Use the host INI library only through the public API. All DATA paths point to a fresh sandbox.
"${CC:-cc}" -std=gnu11 -Wall -Werror -pthread -fsanitize=address,undefined -no-pie \
    -fno-sanitize-recover=all -fno-builtin -I"$app/include" -I"$app/include/api" -I"$app/include/anyka" \
    -I"$app/system/layout" -I"$src" -I"$app/system/ui" -DTABA_DATA_DIR='"."' -DCARD_ID_DATA_PATH='"./card_data"' \
    "$tests/test_settings_store.c" "$src/user_data.c" "$src/settings_file.c" "$src/factory_reset.c" \
    "$src/room_index.c" "$src/card_store.c" "$src/card_file.c" -l:libiniparser.so.1 \
    -Wl,--wrap=iniparser_load,--wrap=iniparser_set,--wrap=iniparser_dump_ini,--wrap=card_factory_clear \
    -Wl,--wrap=fopen,--wrap=settings_create,--wrap=fflush,--wrap=fclose,--wrap=fsync,--wrap=rename,--wrap=fwrite,--wrap=fread,--wrap=statvfs \
    -o "$dir/store"
for case in store migrate no-space bad bad-template empty-template prepare-fail clear-fail template normal prepared marker-link cleared index ini sync ambiguous index-link damaged changed invalid-commit; do
    mkdir "$dir/run-$case"
    (
        cd "$dir/run-$case"
        case "$case" in
            prepared|marker-link) ../store "$case"; ../store resume-old ;;
            cleared|index|ini|sync|ambiguous|index-link) ../store "$case"; ../store resume ;;
            damaged|changed) ../store cleared; ../store "$case" ;;
            *) ../store "$case" ;;
        esac
    )
done
echo 'PASS: isolated factory reset, I/O failures and fresh-process recovery without repeating card erase'
