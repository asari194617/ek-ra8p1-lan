#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
build=$1
for target in ek-remote-unit ek-remote-host; do
    report=$("${GCOV:-gcov}" -n "$build/CMakeFiles/$target.dir/http.c.gcno")
    percent=$(awk '/^Lines executed:/ { sub(/^Lines executed:/, ""); sub(/%.*/, ""); print; exit }' <<< "$report")
    printf '%s HTTP line coverage is %s%%\n' "$target" "$percent"
    awk -v percent="$percent" 'BEGIN { exit !(percent + 0 >= 80) }'
done
