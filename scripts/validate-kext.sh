#!/bin/sh
set -eu

fail()
{
    printf 'error: Ath9kMac: %s\n' "$*" >&2
    exit 1
}

[ "$#" -eq 1 ] || fail "usage: sh scripts/validate-kext.sh /path/to/Ath9kMac.kext"
bundle=$1
plist="$bundle/Contents/Info.plist"
binary="$bundle/Contents/MacOS/Ath9kMac"

# Check this first so a codeless/stale product fails with a useful message.
[ -s "$binary" ] || fail "executable missing or empty: $binary. Rebuild the complete Ath9kMac target before loading the kext."
[ -f "$plist" ] || fail "Info.plist missing: $plist"
/usr/bin/plutil -lint "$plist" >/dev/null || fail "invalid Info.plist: $plist"
if /usr/libexec/PlistBuddy -c 'Print :OSBundleLibraries:com.apple.kpi.networking' "$plist" >/dev/null 2>&1; then
    fail "invalid dependency com.apple.kpi.networking. Remove that OSBundleLibraries entry from the source Info.plist and rebuild; keep IONetworkingFamily and com.apple.kpi.bsd."
fi
for dependency in com.apple.iokit.IONetworkingFamily com.apple.kpi.bsd; do
    /usr/libexec/PlistBuddy -c "Print :OSBundleLibraries:$dependency" "$plist" >/dev/null 2>&1 ||
        fail "required dependency missing: $dependency"
done
executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$plist") || fail "CFBundleExecutable missing"
[ "$executable" = Ath9kMac ] || fail "CFBundleExecutable must be Ath9kMac; found: $executable"
# Apple's lipo consumes every argument after -verify_arch as an architecture.
# The input executable must therefore appear before that option.
/usr/bin/xcrun lipo "$binary" -verify_arch x86_64 || fail "could not verify x86_64 architecture; see the lipo diagnostic above"
header=$(/usr/bin/xcrun otool -arch x86_64 -hv "$binary") || fail "unable to read x86_64 Mach-O header"
# Apple's otool prints MH_KEXT_BUNDLE as KEXTBUNDLE (without an underscore).
# Accept either spelling as a complete header token, not a filename match.
if ! printf '%s\n' "$header" | /usr/bin/grep -Eq '(^|[[:space:]])KEXT_?BUNDLE([[:space:]]|$)'; then
    printf '%s\n' "$header" >&2
    fail "unexpected x86_64 Mach-O file type; expected KEXTBUNDLE; see header above"
fi
symbols=$(/usr/bin/xcrun nm -g -j "$binary") || fail "unable to read executable symbols"
printf '%s\n' "$symbols" | /usr/bin/grep -q '^_Ath9kMac_start$' || fail "Ath9kMac_start is missing from the executable"
printf '%s\n' "$symbols" | /usr/bin/grep -q '^_Ath9kMac_stop$' || fail "Ath9kMac_stop is missing from the executable"
printf '%s\n' "$symbols" | /usr/bin/grep -q Ath9kPCIDevice || fail "Ath9kPCIDevice is missing from the executable"
undefined=$(/usr/bin/xcrun nm -u -j "$binary") || fail "unable to read imported executable symbols"
if printf '%s\n' "$undefined" | /usr/bin/grep -Eq '^__Z[0-9]+(bpf_|ifnet_|mbuf_)'; then
    printf '%s\n' "$undefined" | /usr/bin/grep -E '^__Z[0-9]+(bpf_|ifnet_|mbuf_)' >&2
    fail "BSD KPI imported with C++ linkage. Wrap unguarded C headers in extern C and rebuild."
fi
for kpi in _bpf_tap_in _ifnet_input _ifnet_stat_increment_in; do
    printf '%s\n' "$undefined" | /usr/bin/grep -q "^${kpi}\$" ||
        fail "required C KPI import missing: $kpi"
done
printf 'Ath9kMac: validated x86_64 kext executable: %s\n' "$binary"
