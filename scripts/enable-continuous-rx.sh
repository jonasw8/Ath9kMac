#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
channel=${1:-1}
sh "$project_dir/scripts/enable-passive-rx.sh" "$channel" >/dev/null
/usr/libexec/PlistBuddy -c 'Set :IOKitPersonalities:AR9002:AR9287:Ath9kExperimentalAR9287ContinuousRX true' "$project_dir/Ath9kMac/Info.plist"
printf 'AR9287 continuous RX enabled on channel %s (verified stop/rearm, no TX).\n' "$channel"
printf 'Build with: sh scripts/build-macos.sh\n'
