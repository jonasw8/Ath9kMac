#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
configuration=${1:-Release}
case "$configuration" in
    Debug|Release) ;;
    *) printf 'Usage: sh scripts/load-built-kext.sh [Debug|Release]\n' >&2; exit 1 ;;
esac
[ "$(uname -s)" = Darwin ] || { printf 'Run this helper on macOS.\n' >&2; exit 1; }
built="$project_dir/build/$configuration/Ath9kMac.kext"
sh "$project_dir/scripts/validate-kext.sh" "$built"
# Keep previous releases in their own project trees for rollback.
for key in CFBundleIdentifier CFBundleVersion; do
    expected=$(/usr/libexec/PlistBuddy -c "Print :$key" "$project_dir/Ath9kMac/Info.plist")
    actual=$(/usr/libexec/PlistBuddy -c "Print :$key" "$built/Contents/Info.plist")
    [ -n "$expected" ] && [ "$actual" = "$expected" ] || {
        echo "Produto divergente em $key. Recompile esta versão antes de carregar." >&2
        exit 1
    }
done
# Leave build products owned by the developer so the next clean build works.
# Stage only a verified executable in a fresh directory; never merge a stale kext.
stage_dir=$(mktemp -d /private/tmp/ath9kmac-load.XXXXXX)
staged="$stage_dir/Ath9kMac.kext"
sudo /usr/bin/ditto "$built" "$staged"
sudo /usr/sbin/chown -R root:wheel "$staged"
sudo /bin/chmod -R go-w "$staged"
printf 'Loading verified build: %s\n' "$staged"
sudo /usr/bin/kmutil load -p "$staged"
