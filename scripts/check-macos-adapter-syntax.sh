#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
# Declaration-only check on Linux; not an Xcode/SDK/ABI or hardware test.
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic -fno-exceptions -fno-rtti \
    -fsyntax-only -I"$project_dir/tests/iokit_shims" \
    "$project_dir"/Ath9kMac/macOS/*.cpp
printf 'macOS adapter syntax check passed (declaration shims, not the SDK).\n'
