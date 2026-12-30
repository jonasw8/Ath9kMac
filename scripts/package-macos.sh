#!/bin/sh
# Compile the default profile and archive only the validated Release bundle.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
[ "$#" -eq 0 ] || { echo 'Uso: sh scripts/package-macos.sh' >&2; exit 2; }
sh scripts/build-macos.sh Release
bundle="$root/build/Release/Ath9kMac.kext"
plist="$bundle/Contents/Info.plist"
version=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$plist")
expected=$(awk -F '"' '/^constexpr char kDriverVersion\[\]=/{print $2}' Ath9kMac/Core/Version.hpp)
[ -n "$version" ] && [ "$version" = "$expected" ] || {
    echo 'Versão divergente entre o projeto e o produto do Xcode.' >&2
    exit 1
}
stage=$(mktemp -d "$root/build/package.XXXXXX")
trap 'rm -rf "$stage"' EXIT HUP INT TERM
archive="Ath9kMac-$version-kext.zip"
/usr/bin/ditto -c -k --keepParent "$bundle" "$stage/$archive"
/usr/bin/unzip -tq "$stage/$archive"
/usr/bin/ditto -x -k "$stage/$archive" "$stage/check"
cmp "$bundle/Contents/MacOS/Ath9kMac" "$stage/check/Ath9kMac.kext/Contents/MacOS/Ath9kMac"
cmp "$plist" "$stage/check/Ath9kMac.kext/Contents/Info.plist"
mv "$stage/$archive" "$root/build/$archive"
printf 'Pacote local para teste. O script não assina nem instala a kext.\n'
/usr/bin/shasum -a 256 "$root/build/$archive"
