#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
sh "$project_dir/scripts/enable-calibration.sh" "${1:-1}"
/usr/libexec/PlistBuddy -c 'Set :IOKitPersonalities:AR9002:AR9287:Ath9kExperimentalAR9287PassiveRX true' "$project_dir/Ath9kMac/Info.plist"
printf 'AR9287 bounded passive RX enabled (1024 descriptors / 32 seconds, no TX).\n'
