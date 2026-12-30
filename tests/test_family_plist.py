"""Check the shipped plist against the PCI family assignments and exercise the profile helper."""
import plistlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
source = root / "Ath9kMac/Info.plist"
bundle = plistlib.loads(source.read_bytes())
families = bundle["IOKitPersonalities"]
catalog = (root / "Ath9kMac/Core/ChipCatalog.cpp").read_text()
entries = re.findall(r'\{\s*kAtherosVendorID,\s*(0x[0-9a-fA-F]+),\s*"[^"]+",\s*Family::(\w+)', catalog)
expected = {int(device, 16): family for device, family in entries}
assert len(expected) == len(entries) == 15
assert set(families) == set(expected.values())
actual = {}
for family, item in families.items():
    assert item["IOProviderClass"] == "IOPCIDevice"
    assert item["IOClass"] == "Ath9kPCIDevice"
    assert item["CFBundleIdentifier"] == bundle["CFBundleIdentifier"]
    assert item["IOUserClientClass"] == "Ath9kUserClient"
    assert item["Ath9kMatchFamily"] == ("AR5008/AR9001" if family == "AR5008" else family)
    assert item["Ath9kEnableReadOnlyProbe"] is False
    assert item["IOProbeScore"] == 100
    for token in item["IOPCIMatch"].split():
        assert re.fullmatch(r"0x[0-9a-fA-F]{4}168[Cc]", token), token
        device = int(token, 16) >> 16
        assert device not in actual, (device, family)
        actual[device] = family
assert actual == expected, (actual, expected)

adapter = (root / "Ath9kMac/macOS/Ath9kPCIDevice.cpp").read_text()
for family, model in (("AR9002", "AR9287"), ("AR9002", "AR9287PCI"),
                      ("AR9004", "AR9485"), ("AR9004", "AR9565")):
    profile = families[family][model]
    option_group = "AR9287" if model == "AR9287PCI" else model
    names = adapter.split(option_group.lower() + "Options[] = {", 1)[1].split("};", 1)[0]
    allowed = set(re.findall(r'"(Ath9k\w+)"', names))
    assert set(profile) <= allowed, (model, set(profile) - allowed)
    assert not profile.get("Ath9kStationPSK")
    assert not profile.get("Ath9kStationSSID")
    assert not profile.get("Ath9kStationBSSID")

with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "Info.plist"
    for args, target in (([], "AR9287"), (["--pci"], "AR9287PCI")):
        path.write_bytes(source.read_bytes())
        subprocess.run([sys.executable, str(root / "scripts/configure-station.py"),
                        "--ssid", "Test", "--bssid", "02:11:22:33:44:55",
                        "--channel", "6", "--country", "BR", "--open",
                        "--plist", str(path), *args], check=True, capture_output=True)
        updated = plistlib.loads(path.read_bytes())
        profiles = updated["IOKitPersonalities"]["AR9002"]
        assert profiles[target]["Ath9kStationSSID"] == "Test"
        assert profiles[target]["Ath9kAR9287DiagnosticChannel"] == 6
        profiles[target] = families["AR9002"][target]
        assert updated == bundle
print("Info.plist: 15 unique PCI IDs in 4 families, diagnostic mode off, isolated board profiles passed")
