import importlib.util
from pathlib import Path

source = Path(__file__).resolve().parent.parent / 'scripts/configure-station.py'
spec = importlib.util.spec_from_file_location('configure_station', source)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
p = {}
module.configure(p, 'IEEE', '02:11:22:33:44:55', 1, True, 'password')
# WPA2 Annex H known PMK vector, independent of the supplicant implementation.
assert p['Ath9kStationPSK'] == 'f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e'
assert p['Ath9kExperimentalAR9287Station'] and not p['Ath9kExperimentalFullBringup']
assert p['Ath9kStationHT20'] is True
module.configure(p, 'AP', '02:11:22:33:44:55', 11, legacy=True)
assert p['Ath9kStationHT20'] is False
assert not p['Ath9kStationWPA2'] and p['Ath9kStationPSK'] == ''
for ssid, bssid, channel in [('', '02:11:22:33:44:55', 1), ('a'*33, '02:11:22:33:44:55', 1),
                             ('AP', '01:11:22:33:44:55', 1), ('AP', '02:11:22:33:44:55', 14)]:
    try:
        module.configure({}, ssid, bssid, channel)
    except ValueError:
        continue
    raise AssertionError('invalid profile accepted')
assert p['Ath9kStationCountry']=='00'
module.configure(p, 'AP', '02:11:22:33:44:55', 13, country='br')
assert p['Ath9kStationCountry']=='BR' and p['Ath9kAR9287DiagnosticChannel']==13
for country, channel in [('00',12),('US',13),('BR',14),('ZZ',1)]:
    try:
        module.configure({},'AP','02:11:22:33:44:55',channel,country=country)
    except ValueError:
        continue
    raise AssertionError('invalid country/channel accepted')
for power in (10, 20):
    module.configure(p, 'AP', '02:11:22:33:44:55', 1, country='BR', power_dbm=power)
    assert p['Ath9kStationPowerLimitTwiceDb'] == power * 2
for power in (0, 21, 25, 256):
    try:
        module.configure({}, 'AP', '02:11:22:33:44:55', 1, country='BR', power_dbm=power)
    except ValueError:
        continue
    raise AssertionError('invalid power request accepted')
print('Station configuration: PMK published vector, security mode, conflict flags and input bounds passed')
