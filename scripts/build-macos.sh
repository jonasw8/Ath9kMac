#!/bin/sh
set -eu

project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
configuration=${1:-Release}
profile=${2:-default}
if [ "$#" -gt 2 ]; then exit 1; fi
case "$configuration/$profile" in
    Debug/default|Release/default) suffix= ;;
    Debug/dedicated|Release/dedicated) suffix=-AR9287-dedicated ;;
    *) printf 'Usage: sh scripts/build-macos.sh [Debug|Release] [default|dedicated]\n' >&2; exit 1 ;;
esac
products="$project_dir/build/$configuration$suffix"

[ "$(uname -s)" = Darwin ] || {
    printf 'This build requires macOS and full Xcode with kernel SDK headers.\n' >&2
    exit 1
}
command -v xcodebuild >/dev/null 2>&1 || {
    printf 'xcodebuild was not found. Select your full Xcode installation.\n' >&2
    exit 1
}

# Catch the 0.0.48 dependency typo before spending time compiling.
if /usr/libexec/PlistBuddy -c 'Print :OSBundleLibraries:com.apple.kpi.networking' \
    "$project_dir/Ath9kMac/Info.plist" >/dev/null 2>&1; then
    printf 'Invalid dependency com.apple.kpi.networking in Ath9kMac/Info.plist. Remove that OSBundleLibraries entry before building.\n' >&2
    exit 1
fi

# Xcode can refuse to clean an existing directory it does not own. Keep
# build/ intact and let the build system update the target incrementally.
build_target()
{
    set --
    if [ "$profile" = dedicated ]; then
        set -- "INFOPLIST_FILE=$diagnostics/AR9287.plist"
    fi
    xcodebuild \
        -project "$project_dir/Ath9kMac.xcodeproj" \
        -target Ath9kMac \
        -configuration "$configuration" \
        -sdk macosx \
        ARCHS=x86_64 \
        ONLY_ACTIVE_ARCH=NO \
        CODE_SIGNING_ALLOWED=NO \
        SYMROOT="$project_dir/build" \
        OBJROOT="$project_dir/build/Intermediates$suffix" \
        CONFIGURATION_BUILD_DIR="$products" \
        "$@" build
}

# Show live output and retain xcodebuild's status, even in sh without pipefail.
# A failed build keeps its private log, outside the target output directory.
diagnostics=$(mktemp -d "${TMPDIR:-/tmp}/ath9kmac-build.XXXXXX")
log="$diagnostics/xcodebuild.log"
if [ "$profile" = dedicated ]; then
    # Only the disposable input and this build directory differ. Neither
    # the source plist nor a previously built shared kext is modified.
    cp "$project_dir/Ath9kMac/Info.plist" "$diagnostics/AR9287.plist"
    for model in AR9287 AR9287PCI; do
        /usr/libexec/PlistBuddy -c "Set :IOKitPersonalities:AR9002:$model:Ath9kAR9287SharedHAL false" "$diagnostics/AR9287.plist"
    done
fi
{
    result=0
    build_target || result=$?
    printf '%s\n' "$result" > "$diagnostics/status"
} 2>&1 | tee "$log"
read -r result < "$diagnostics/status"
if [ "$result" -ne 0 ]; then
    awk '
        /(^|[[:space:]])(fatal )?error:/ {
            print "\nPrimeiro erro do Xcode"
            print
            for (i=0; i<5; i++) { if ((getline) <= 0) break; print }
            exit
        }
    ' "$log" >&2
    printf '\nLog completo em %s\n' "$log" >&2
    exit "$result"
fi
rm -f "$diagnostics/status" "$log" "$diagnostics/AR9287.plist"
rmdir "$diagnostics"

built_bundle="$products/Ath9kMac.kext"
if [ "$profile" = dedicated ]; then
    for model in AR9287 AR9287PCI; do
        flag=$(/usr/libexec/PlistBuddy -c "Print :IOKitPersonalities:AR9002:$model:Ath9kAR9287SharedHAL" "$built_bundle/Contents/Info.plist")
        [ "$flag" = false ] || { echo "error: perfil dedicado ausente para $model" >&2; exit 1; }
    done
fi
/bin/sh "$project_dir/scripts/validate-kext.sh" "$built_bundle"
expected=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$project_dir/Ath9kMac/Info.plist")
actual=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$built_bundle/Contents/Info.plist")
if [ -z "$expected" ] || [ "$expected" != "$actual" ]; then
    printf 'error: Ath9kMac: versão do produto %s difere da versão do projeto %s.\n' "$actual" "$expected" >&2
    exit 1
fi
printf '\nBuild ready: %s\n' "$built_bundle"
