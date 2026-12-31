#!/bin/sh
set -eu
awk 'NR == 1 { if ($1 != "mode:") invalid = 1; next }
NF == 3 { total += $2; if ($3 > 0) covered += $2 }
END {
    if (invalid || !total) { print "No valid coverage data"; exit 1 }
    printf "Statement coverage: %.2f%% (required: 80%%)\n", covered * 100 / total
    if (covered * 100 < total * 80) exit 1
}' "$1"
