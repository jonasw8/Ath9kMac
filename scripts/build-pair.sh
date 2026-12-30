#!/bin/sh
# Verify the source pair first. No installation, loading or network changes.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
only_check=no
if [ "$#" -gt 0 ] && [ "$1" = "--check" ]; then only_check=yes; shift; fi
if [ "$#" -gt 1 ]; then
    echo 'Uso: sh scripts/build-pair.sh [--check] [diretório do Connectivity]' >&2
    exit 2
fi
app_root="$root/../Ath9k Connectivity"
if [ "$#" -eq 1 ]; then app_root=$1; fi
if [ ! -d "$app_root/Ath9k Connectivity.xcodeproj" ]; then
    echo 'Coloque Ath9k Connectivity ao lado de Ath9kMac ou indique a pasta do projeto do app.' >&2
    exit 2
fi
app_root=$(CDPATH= cd -- "$app_root" && pwd)
for name in Ath9kAdvancedABI.h Ath9kChannels.h Ath9kControlABI.h Ath9kHTCapabilities.h; do
    cmp "$root/Shared/$name" "$app_root/Shared/$name" || {
        echo "Cabeçalho incompatível em $name" >&2
        exit 1
    }
done
python3 - "$root" "$app_root" <<'PY'
import json, pathlib, plistlib, re, sys
root, app = map(pathlib.Path, sys.argv[1:])
def require(condition, message):
    if not condition:
        raise SystemExit(message)
with (root/"Ath9kMac/Info.plist").open("rb") as source:
    info = plistlib.load(source)
require(all(info[k]=="1.0.0" for k in ("CFBundleVersion", "CFBundleShortVersionString")),
        "Versão inesperada no Info.plist da kext")
for path, version, build in ((root, "1.0.0", "138"), (app, "0.1.36", "37")):
    project = next(path.glob("*.xcodeproj/project.pbxproj")).read_text()
    for key, wanted in (("MARKETING_VERSION", version), ("CURRENT_PROJECT_VERSION", build)):
        values = re.findall(r'"?'+key+r'"?\s*=\s*"?([^";\s]+)"?;', project)
        require(len(values)>=2 and set(values)=={wanted}, "Versão divergente em "+key+" de "+path.name)
entries = json.loads((app/"Resources/Localizable.xcstrings").read_text())["strings"]
key = "Requested %@ · HAL %@ · TX %@"
require(entries[key]["localizations"]["pt-BR"]["stringUnit"]["value"].count("%@")==3,
        "Tradução de potência incompatível")
print("Fontes conferidos. Ath9kMac 1.0.0 e Ath9k Connectivity 0.1.36")
PY
if [ "$only_check" = yes ]; then exit 0; fi
if [ "$(uname -s)" != Darwin ] || ! xcrun --sdk macosx --find xcodebuild >/dev/null; then
    echo 'A compilação requer macOS com Xcode completo.' >&2
    exit 1
fi
(cd "$app_root" && sh scripts/run-host-tests.sh && sh scripts/build-app.sh Release)
(cd "$root" && sh scripts/package-macos.sh)
app="$app_root/build/Release/Ath9k Connectivity.app"
kext="$root/build/Release/Ath9kMac.kext"
python3 - "$app" "$kext" <<'PY'
from pathlib import Path
import plistlib, sys
for name, version in zip(sys.argv[1:], ("0.1.36", "1.0.0")):
    contents = Path(name)/"Contents"
    with (contents/"Info.plist").open("rb") as source:
        info = plistlib.load(source)
    executable = contents/"MacOS"/info["CFBundleExecutable"]
    if info["CFBundleShortVersionString"] != version or not executable.is_file() or not executable.stat().st_size:
        raise SystemExit("Produto inválido em "+name)
    print(name)
PY
