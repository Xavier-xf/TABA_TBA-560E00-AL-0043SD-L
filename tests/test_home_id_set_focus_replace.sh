#!/bin/sh
set -eu

# Exercise the actual key callbacks, UI and UART instead of matching private helper names.
exec sh "$(dirname -- "$0")/test_home_id_read.sh" --save
