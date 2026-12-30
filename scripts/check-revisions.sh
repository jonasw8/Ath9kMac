#!/bin/sh
# Exercise the HAL board fixtures without touching a PCI device.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/ath9k-revisions.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
hal=Ath9kMac/Hardware/LinuxHAL
for source in "$hal"/*.c "$hal"/ath9k/*.c; do
    "${CC:-cc}" -std=gnu17 -O2 -fno-strict-aliasing -Wno-address-of-packed-member \
      -Werror=implicit-function-declaration -Werror=incompatible-pointer-types \
      -c "$source" -o "$tmp/$(basename "$source" .c).o"
done
"${CC:-cc}" -std=gnu17 -O2 -Wno-address-of-packed-member tests/test_hal_revisions.c "$tmp"/*.o -o "$tmp/revision"
# Mode 0 = 2.4 GHz, 1 = both bands, 2 = 5 GHz only.
count=0
for id in 0023 0024 0027 0029 002a 002b 002c 002d 002e 0030 0032 0033 0034 0036 0037; do
    modes="0"
    case "$id" in
        0023|0024|0027|0029|002a|0030|0033|0034) modes="0 1 2";;
    esac
    case "$id" in
        0023|0024|0036) revisions="0 1 2";;
        0027) revisions="0 1";;
        0029|002a) revisions="1 2";;
        002b|002c) revisions="2";;
        002d|002e) revisions="1 2 3";;
        0030|0034) revisions="2 3";;
        0032|0037) revisions="1";;
        0033) revisions="4";;
    esac
    for rev in $revisions; do
        for mode in $modes; do
            "$tmp/revision" "$id" "$rev" "$mode"
            echo "$id $rev $mode PASS"
            count=$((count+1))
        done
    done
done
test "$count" -eq 64
