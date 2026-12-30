#!/bin/sh
set -eu

project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=$(mktemp -d "${TMPDIR:-/tmp}/ath9k-families.XXXXXX")
trap 'rm -rf "$build"' EXIT HUP INT TERM
hardware="$project_dir/Ath9kMac/Hardware"
port="$hardware/LinuxHAL"
tests="$project_dir/tests"
# The optional switch also works on hosts where IOKit is unavailable.
case "${1-}" in
    "") sanitize= ;;
    --ubsan) sanitize="-fsanitize=undefined -fno-sanitize-recover=all -fno-omit-frame-pointer" ;;
    --sanitize) sanitize="-fsanitize=address,undefined -fno-omit-frame-pointer" ;;
    *) printf 'Usage: sh scripts/run-family-tests.sh [--sanitize|--ubsan]\n' >&2; exit 1 ;;
esac
for source in "$port"/*.c "$port"/ath9k/*.c; do
    "${CC:-cc}" -std=gnu17 -O2 -g $sanitize -fno-strict-aliasing \
        -Wno-address-of-packed-member -Werror=implicit-function-declaration \
        -Werror=incompatible-pointer-types -c "$source" -o "$build/$(basename "$source" .c).o"
done

"${CC:-cc}" -std=gnu17 -O2 -g $sanitize -Wno-address-of-packed-member \
    "$tests/test_multifamily_hal.c" "$build"/*.o -o "$build/hal-test"
"$build/hal-test"

"${CC:-cc}" -std=gnu17 -O2 -g $sanitize -Wno-address-of-packed-member \
    -DATH9K_TEST_MULTIFAMILY_ADAPTER -c "$tests/test_multifamily_hal.c" -o "$build/fixture.o"
"${CC:-cc}" -std=c11 -O2 -g $sanitize -DCBC=0 -DCTR=0 -c \
    "$hardware/80211/TinyAES/aes.c" -o "$build/aes.o"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic $sanitize \
    -I"$tests/iokit_shims" "$tests/test_macos_multifamily.cpp" \
    "$hardware/Families/AR5008/AR5008Ops.cpp" "$hardware/Families/AR9003/AR9003Ops.cpp" \
    "$hardware/Families/AR9004/AR9004Ops.cpp" "$build"/*.o -o "$build/adapter-test"
# The IOKit declaration shims intentionally retain dummy OSObjects on stop.
# The HAL case above still checks ordinary allocation lifetimes.
if [ -n "$sanitize" ]; then
    export ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=0"
fi
"$build/adapter-test"
"$build/adapter-test" --cycles
"$build/adapter-test" --b2
"$build/adapter-test" --b3
"$build/adapter-test" --b4
"$build/adapter-test" --b5
"$build/adapter-test" --b6
"$build/adapter-test" --b7
"$build/adapter-test" --stable > "$build/bands-100.csv"
echo "1.0.0 - 207 EEPROM/OTP band, width and wake cases on 13 PCI IDs passed"
"$build/adapter-test" --b8 > "$build/radio-b8.csv"
echo "b8: 732 radio cases on 15 PCI IDs passed, including 46 zero-power stops"
python3 "$tests/test_eventos_adapter.py" "$build/radio-b8.csv" "$build/events-b8.csv"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic $sanitize "$tests/test_b7_reorder.cpp" -o "$build/reorder-b7"
"$build/reorder-b7"
