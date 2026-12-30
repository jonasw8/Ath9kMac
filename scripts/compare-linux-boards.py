#!/usr/bin/env python3
"""Compare the supported PCI subset with ath9k at 2687c848e578, offline."""
import csv
import hashlib
from pathlib import Path
import plistlib
import re
import sys

if len(sys.argv) != 3:
    raise SystemExit("Uso: python3 scripts/compare-linux-boards.py RAIZ_LINUX SAIDA")
project = Path(__file__).resolve().parents[1] / "Ath9kMac"
hal = project / "Hardware/LinuxHAL"
tree, output = map(Path, sys.argv[1:])
ath = tree / "drivers/net/wireless/ath/ath9k"


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def code(path):
    return re.sub(r"/\*.*?\*/|//[^\n]*", " ", path.read_text(), flags=re.S)


def table(name, columns, rows):
    output.mkdir(parents=True, exist_ok=True)
    with (output / name).open("w", encoding="utf-8-sig", newline="") as f:
        w = csv.writer(f, delimiter=";")
        w.writerow(columns.split())
        w.writerows(rows)


pci = code(ath / "pci.c")
ids = [int(n, 16) for n in re.findall(r"PCI_VDEVICE\(\s*ATHEROS,\s*(0x\w+)\s*\)", pci)]
catalog = re.findall(
    r'kAtherosVendorID,\s*(0x\w+),\s*"([^"]+)",\s*Family::(\w+),\s*'
    r'EepromLayout::(\w+),\s*\{\s*(\d+),\s*true,\s*(\w+),\s*(\w+)\s*\},\s*(0x\w+)',
    code(project / "Core/ChipCatalog.cpp"))
drivers = plistlib.loads((project / "Info.plist").read_bytes())["IOKitPersonalities"]
matched = {}
for driver in drivers.values():
    for item in driver["IOPCIMatch"].split():
        dev, vendor = divmod(int(item, 16), 65536)
        require(vendor == 0x168c and dev not in matched, item)
        matched[dev] = driver["Ath9kMatchFamily"].split("/")[0]
require(len(ids) == len(catalog) == len(matched) == 15 and
        sorted(ids) == sorted(matched) == sorted(int(c[0], 16) for c in catalog),
        "IDs divergentes em pci.c, ChipCatalog.cpp ou Info.plist")

# Check every explicit subsystem match, including combined flags.
vendors = dict(re.findall(r"#define\s+(PCI_VENDOR_ID_\w+)\s+(0x\w+)", code(tree / "include/linux/pci_ids.h")))
external = re.findall(
    r"PCI_DEVICE_SUB\(\s*PCI_VENDOR_ID_ATHEROS,\s*(\w+),\s*(\w+),\s*(\w+)\s*\),\s*"
    r"\.driver_data\s*=\s*([^}]+)\}", pci)
profiles = code(hal / "OEMProfiles.h").split("athFamilyProfiles[] = {")[1].split("};")[0]
internal = re.findall(r"\{\s*(0x\w+),\s*(0x\w+),\s*(0x\w+),\s*([^}]+)\}", profiles)
require(len(external) == pci.count("PCI_DEVICE_SUB(") == len(internal) == profiles.count("{") > 0,
        "Tabela OEM incompleta")


def normalize(rows, prefix):
    result = {}
    for device, vendor, card, flags in rows:
        key = (int(device, 16), int(vendors.get(vendor, vendor), 16), int(card, 16))
        bits = [s.strip() for s in flags.strip().rstrip(",").split("|")]
        require(key not in result and all(s.startswith(prefix) for s in bits), str(key))
        result[key] = sorted(s[len(prefix):] for s in bits)
    return result


oem = normalize(external, "ATH9K_PCI_")
local = normalize(internal, "OEM_")
for k in sorted(oem.keys() | local.keys()):
    require(oem.get(k) == local.get(k), "Perfis divergentes em %04x:%04x:%04x" % k)

# Keep this check tied to the reference's stream rules. Stop if they change.
common = re.sub(r"\s+", "", code(ath / "common-init.c"))
require("if(AR_SREV_9271(ah)||AR_SREV_9330(ah)||AR_SREV_9485(ah)||AR_SREV_9565(ah))"
        "max_streams=1;elseif(AR_SREV_9462(ah))max_streams=2;"
        "elseif(AR_SREV_9300_20_OR_LATER(ah))max_streams=3;elsemax_streams=2;" in common,
        "Rever os limites de fluxos em common-init.c")
hw = re.sub(r"\s+", "", code(ath / "hw.c"))
require("AR_SREV_9285(ah)||AR_SREV_9330(ah)||AR_SREV_9565(ah))pCap->chip_chainmask=1;" in hw
        and "devid!=AR2427_DEVID_PCIE" in hw, "Rever AR9285 e AR2427 em hw.c")
srev = {name: int(value, 16) for name, value in
        re.findall(r"#define\s+AR_SREV_VERSION_(\d+)\s+(0x\w+)", code(ath / "reg.h"))}
boards = []
for device, name, family, layout, nss, five, ht, version in catalog:
    num, mac = int(device, 16), int(version, 16)
    single = mac in (srev["9285"], srev["9485"], srev["9565"])
    expected = 1 if single else 2 if mac == srev["9462"] or mac < srev["9300"] else 3
    require(family == matched[num] and int(nss) == expected and (ht == "true") == (num != 0x2c),
            "Conferir família, HT e fluxos em " + name)
    boards.append(["168c:%04x" % num, name, family, layout, version, nss,
                   "2,4 / 5" if five == "true" else "2,4", ht, sum(k[0] == num for k in oem)])

# Compare ordered hexadecimal values, without comments or formatting.
ini = []
for path in sorted((hal / "ath9k").glob("*initvals.h")):
    a, b = ([int(x, 16) for x in re.findall(r"\b0[xX][0-9a-fA-F]+", code(src))]
            for src in (path, ath / path.name))
    require(a and a == b, "Tabela de inicialização divergente em " + path.name)
    digest = hashlib.sha256(" ".join(map(str, a)).encode("ascii")).hexdigest()
    ini.append([path.name, len(a), digest])
require(len(ini) == 17, "Quantidade inesperada de tabelas de inicialização")
table("placas.csv", "PCI Modelo Família EEPROM SREV FluxosMáximos GHz HT40 PerfisOEM", boards)
table("oem.csv", "PCI Fabricante Subsistema Flags",
      [[*["0x%04x" % x for x in k], ",".join(oem[k])] for k in sorted(oem)])
table("ini.csv", "Arquivo Valores SHA256_decimais_separados_por_espaço", ini)
print(f"PCI={len(boards)} OEM={len(oem)} INI={len(ini)} valores={sum(r[1] for r in ini)} OK")
