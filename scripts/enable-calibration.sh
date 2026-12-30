#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
channel=${1:-1}
case "$channel" in
    1|2|3|4|5|6|7|8|9|10|11|12|13) ;;
    *) printf 'Usage: sh scripts/enable-calibration.sh [1..13]\n' >&2; exit 1 ;;
esac
plist="$project_dir/Ath9kMac/Info.plist"
buddy=/usr/libexec/PlistBuddy
[ -x "$buddy" ] || { printf 'Run this helper on macOS.\n' >&2; exit 1; }
for key in Ath9kExperimentalAR9287INI Ath9kExperimentalAR9287PHYAfterINI Ath9kExperimentalAR9287CalibrateAfterINI; do
    "$buddy" -c "Set :IOKitPersonalities:AR9002:AR9287:$key true" "$plist"
done
for key in Ath9kExperimentalAR9287Station Ath9kStationWPA2 Ath9kExperimentalAR9287ContinuousRX Ath9kExperimentalAR9287PassiveRX Ath9kExperimentalAR9287Stage1 Ath9kExperimentalFullBringup Ath9kExperimentalINISurvey Ath9kExperimentalPHYProbe; do
    "$buddy" -c "Set :IOKitPersonalities:AR9002:AR9287:$key false" "$plist"
done
"$buddy" -c "Set :IOKitPersonalities:AR9002:AR9287:Ath9kAR9287DiagnosticChannel $channel" "$plist"
"$buddy" -c "Set :IOKitPersonalities:AR9002:AR9287:Ath9kStationPSK ''" "$plist"
printf 'AR9287 calibration enabled on channel %s. Build with: sh scripts/build-macos.sh\n' "$channel"
