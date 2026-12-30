#!/usr/bin/env python3
import importlib.util
from pathlib import Path
from copy import deepcopy

path = Path(__file__).resolve().parents[1] / "scripts/collect-rx-accounting.py"
spec = importlib.util.spec_from_file_location("accounting", path)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
line = "en4 1500 <Link#13> c4:e9:84:46:0c:aa 12 0 4096 3 0 1024 0\n"
assert module.netstat(line, "en4")["rx_packets"] == 12
frontend = {"IORegistryEntryID": 9, "Ath9kFrontendRXSubmitted": 12,
            "Ath9kFrontendRXBSDIfIndex": 13, "secret": b"never output"}
root = {"IORegistryEntryID": 8, "Ath9kDiagnosticResetGeneration": 2,
        "IORegistryEntryChildren": [frontend, {"IOBSDName": "en4"}], "PMK": "never output"}
before = module.select([root], "en4", 13)
before["netstat"] = module.netstat(line, "en4")
assert "PMK" not in str(before) and "secret" not in str(before)
after = deepcopy(before)
after["counters"]["Ath9kFrontendRXSubmitted"] += 4
after["netstat"]["rx_packets"] += 4
delta = module.differences(before, after)
assert delta["valid"] and delta["kext"]["Ath9kFrontendRXSubmitted"] == 4 and delta["netstat"]["rx_packets"] == 4
assert delta["rx_observation"] == "intervalo-inconclusivo"
after["netstat"]["rx_bytes"] += 256
before["counters"].update(Ath9kFrontendRXSubmittedBytes=1024, Ath9kFrontendRXBSDSamples=3,
                          Ath9kFrontendRXBSDStatsValid=True, Ath9kFrontendRXBSDPackets=12,
                          Ath9kFrontendRXBSDBytes=4096)
after["counters"].update(Ath9kFrontendRXSubmittedBytes=1280, Ath9kFrontendRXBSDSamples=4,
                         Ath9kFrontendRXBSDStatsValid=True, Ath9kFrontendRXBSDPackets=16,
                         Ath9kFrontendRXBSDBytes=4352)
measured = module.differences(before, after)
assert measured["rx_observation"] == "bsd-rx-avancou"
assert all(value == {"packets": 4, "bytes": 256} for value in measured["rx"].values())
repaired = deepcopy(after)
repaired["counters"].update(Ath9kFrontendRXBSDCorrections=1, Ath9kFrontendRXBSDCorrectionFailures=0,
                            Ath9kFrontendRXSubmittedBytes=4352)
assert module.differences(before, repaired)["rx_observation"] == "bsd-rx-avancou"
repaired["counters"]["Ath9kFrontendRXBSDPackets"] += 1
assert module.differences(before, repaired)["rx_observation"] == "rx-bsd-acima-do-entregue-apos-correcao"
repaired["counters"]["Ath9kFrontendRXBSDCorrectionFailures"] = 1
initial = deepcopy(before)
initial["counters"]["Ath9kFrontendRXBSDCorrectionFailures"] = 0
assert module.differences(initial, repaired)["rx_observation"] == "falha-na-correcao-rx-bsd"
stale = deepcopy(after)
stale["counters"]["Ath9kFrontendRXBSDSamples"] = 3
assert module.differences(before, stale)["rx"]["ifnet_stat"]["packets"] is None
zero = deepcopy(after)
zero["netstat"] = deepcopy(before["netstat"])
assert module.differences(before, zero)["rx_observation"] == "divergencia-entre-contadores-rx"
zero["counters"].update(Ath9kFrontendRXBSDPackets=12, Ath9kFrontendRXBSDBytes=4096)
assert module.differences(before, zero)["rx_observation"] == "recepcao-entregue-com-rx-bsd-zerado-no-intervalo"
after["netstat"]["link_index"] += 1
assert not module.differences(before, after)["valid"]
after["netstat"]["link_index"] -= 1
before["counters"]["Ath9kFrontendRXBSDPackets"] = 8
after["counters"]["Ath9kFrontendRXBSDPackets"] = 0  # An unavailable sample is not a reset.
after["counters"]["Ath9kFrontendRXBSDStatsValid"] = False
assert module.differences(before, after)["valid"]
assert "Ath9kFrontendRXBSDIfIndex" not in delta["kext"]
after["delivery_mode"] = "ionetwork-interface-queue"
assert not module.differences(before, after)["valid"]
after["delivery_mode"] = before["delivery_mode"]
before["counters"]["Ath9kFrontendRXInputErrnoValid"] = False
after["counters"]["Ath9kFrontendRXInputErrnoValid"] = False
assert "Ath9kFrontendRXInputErrnoValid" not in module.differences(before, after)["kext"]
after["generation"] += 1
assert not module.differences(before, after)["valid"]
after = deepcopy(before)
after["netstat"]["rx_packets"] -= 1
assert not module.differences(before, after)["valid"]
for tree, index in (([root, root], 13), ([root], 14)):
    try:
        module.select(tree, "en4", index)
    except ValueError:
        pass
    else:
        raise AssertionError("Ambiguous/wrong interface accepted")
print("RX accounting: Link-only parser, exact instance/index, no secrets, deltas and epoch/counter reset rejection passed")

legacy_name = deepcopy(root)
legacy_name["IORegistryEntryChildren"][1] = {"BSD Name": "en4"}
assert module.select([legacy_name], "en4", 13)["provider_id"] == 8
wrong_name = deepcopy(root)
wrong_name["IORegistryEntryChildren"][1] = {"IOBSDName": "en5"}
try:
    module.select([wrong_name], "en4", 13)
except ValueError:
    pass
else:
    raise AssertionError("Conflicting published interface name accepted")

# Delayed ifnet publication, a decreasing gauge, and mixed generations.
idle_start = deepcopy(initial)
idle_start["counters"].update(Ath9kFrontendRXBSDPackets=12, Ath9kFrontendRXBSDBytes=4096)
no_credit = deepcopy(zero)
no_credit["counters"].update(Ath9kFrontendRXBSDPendingPackets=4)
final = deepcopy(no_credit)
final["counters"].update(Ath9kFrontendRXBSDPendingPackets=0, Ath9kFrontendRXBSDSamples=5,
                         Ath9kFrontendRXBSDPackets=16, Ath9kFrontendRXBSDBytes=4352)
final["netstat"].update(rx_packets=16, rx_bytes=4352)
total = module.settled_deltas(idle_start, no_credit, final)
assert total["valid"] and total["no_new_handoff"]
assert total["total"]["rx_observation"] == "bsd-rx-avancou"
final["counters"]["Ath9kFrontendRXSubmitted"] += 1
assert not module.settled_deltas(idle_start, no_credit, final)["no_new_handoff"]
no_credit["generation"] += 1
assert not module.settled_deltas(idle_start, no_credit, final)["valid"]
frontend["Ath9kFrontendRXBSDAccounting"] = "verified-repair"
assert module.select([root], "en4", 13)["accounting"] == "verified-repair"
frontend["Ath9kFrontendRXBSDAccounting"] = "unknown-private-data"
assert module.select([root], "en4", 13)["accounting"] == "unknown"
print("F9: delayed publication, idle window, unrelated traffic, reset and accounting allowlist passed")
