#!/usr/bin/env python3
"""Correlate kext, BSD and netstat RX counters. Does not change the interface."""
import argparse
import json
import platform
import plistlib
import re
import socket
import subprocess
import time
from pathlib import Path

FRONTEND = (
    "Offered", "Queued", "Submitted", "SubmittedBytes", "StateDrops",
    "AllocationErrors", "CopyErrors", "Flushes", "QueueMismatch", "Pending",
    "InputErrors", "Rejected", "HeaderErrors", "InterfaceErrors", "BSDPackets",
    "BSDBytes", "BSDTXPackets", "BSDDropped", "BSDNoProtocol", "BSDIfIndex",
    "LastInputErrno", "BSDStatsValid", "NativeFlushed", "NativeUnconfirmed",
    "BSDCorrections", "BSDCorrectedPackets", "BSDCorrectedBytes", "BSDCorrectionFailures",
    "IONetworkPackets", "InputErrnoValid", "NativeImmediate", "QueueFullDrops", "BSDSamples",
)
COUNTERS = {"Ath9kFrontendRX" + key for key in FRONTEND}
COUNTERS |= {"Ath9kStationEthernetRX", "Ath9kStationEthernetRXBytes",
             "Ath9kHTRXAggregates", "Ath9kHTRXSubframes", "Ath9kHTRXAggregateDMABytes",
             "Ath9kFamilyHTRXAggregates", "Ath9kFamilyHTRXSubframes",
             "Ath9kFamilyRXDeliveryDrops", "Ath9kFamilyRXCryptoDrops",
             "Ath9kFrontendRXBSDPendingPackets", "Ath9kFrontendRXBSDPendingBytes"}
ACCOUNTING = {"disabled", "stats-unavailable", "verifying-stall", "observing",
              "interface-changed", "bsd-drops", "bsd-counting", "bsd-partial-or-reset",
              "fresh-check-failed", "increment-failed", "readback-unavailable",
              "readback-mismatch", "verified-repair", "forward-only"}
GAUGES = {"Ath9kFrontendRXBSDPendingPackets", "Ath9kFrontendRXBSDPendingBytes",
          "Ath9kFrontendRXPending", "Ath9kFrontendRXBSDIfIndex",
          "Ath9kFrontendRXLastInputErrno", "Ath9kFrontendRXBSDStatsValid", "Ath9kFrontendRXInputErrnoValid", "link_index"}
BSD_SAMPLE = {"Ath9kFrontendRXBSD" + key for key in ("Packets", "Bytes", "TXPackets", "Dropped", "NoProtocol")}


def nodes(tree):
    for node in tree:
        yield node
        yield from nodes(node.get("IORegistryEntryChildren", []))


def contains_interface(node, interface):
    return any(n.get("IOBSDName", n.get("BSD Name")) == interface for n in nodes([node]))


def select(tree, interface, ifindex):
    roots = [n for n in tree if contains_interface(n, interface)]
    if not roots and len(tree) == 1:
        # Only use numeric identity when the name is not published yet.
        names = [n.get("IOBSDName", n.get("BSD Name")) for n in nodes(tree)
                 if n.get("IOBSDName", n.get("BSD Name"))]
        if not names and any(n.get("Ath9kFrontendRXBSDIfIndex") == ifindex for n in nodes(tree)):
            roots = tree
    if len(roots) != 1:
        raise ValueError("Não foi possível identificar uma única instância Ath9k para a interface.")
    root = roots[0]
    frontends = [n for n in nodes([root]) if "Ath9kFrontendRXSubmitted" in n]
    matched = [n for n in frontends if n.get("Ath9kFrontendRXBSDIfIndex") == ifindex]
    if len(matched) == 1:
        frontends = matched
    if len(frontends) != 1:
        raise ValueError("Frontend ausente ou ambíguo; confirme o nome enX.")
    frontend = frontends[0]
    recorded_index = frontend.get("Ath9kFrontendRXBSDIfIndex", 0)
    if recorded_index not in (0, ifindex):
        raise ValueError("O frontend observado pertence a outra interface BSD.")
    if not all(isinstance(value, int) for value in (
            root.get("IORegistryEntryID"), frontend.get("IORegistryEntryID"),
            root.get("Ath9kDiagnosticResetGeneration"))):
        raise ValueError("Identidade/geração ausentes; aguarde a publicação do diagnóstico do driver.")
    values = {k: v for n in (root, frontend) for k, v in n.items()
              if k in COUNTERS and isinstance(v, (int, bool))}
    mode = frontend.get("Ath9kFrontendRXDelivery", "unknown")
    if mode not in ("unknown", "ionetwork-interface-queue", "ionetwork-interface-immediate",
                    "public-ifnet-input-explicit-deltas", "public-ifnet-input-single-owner"):
        mode = "unknown"
    state = frontend.get("Ath9kFrontendRXBSDAccounting")
    return {"provider_id": root.get("IORegistryEntryID"),
            "accounting": state if isinstance(state, str) and state in ACCOUNTING else "unknown",
            "frontend_id": frontend.get("IORegistryEntryID"),
            "generation": root.get("Ath9kDiagnosticResetGeneration"),
            "delivery_mode": mode,
            "version": root.get("CFBundleShortVersionString", root.get("Ath9kDriverVersion", "")),
            "counters": values}


def netstat(text, interface):
    for line in text.splitlines():
        fields = line.split()
        if len(fields) < 11 or fields[0].rstrip("*") != interface or not fields[2].startswith("<Link#"):
            continue
        if not all(value.isdecimal() for value in fields[4:11]):
            raise ValueError("Contadores netstat indisponíveis na linha Link.")
        names = ("rx_packets", "rx_errors", "rx_bytes", "tx_packets", "tx_errors", "tx_bytes", "collisions")
        result = dict(zip(names, map(int, fields[4:11])))
        match = re.fullmatch(r"<Link#([0-9]+)>", fields[2])
        if not match:
            raise ValueError("Índice Link inválido.")
        result["link_index"] = int(match[1])
        return result
    raise ValueError("A interface não apareceu na linha Link do netstat.")


def differences(before, after):
    same = all(before.get(k) == after.get(k) for k in (
        "provider_id", "frontend_id", "generation", "delivery_mode", "version", "ifindex"))
    if not same or before["netstat"].get("link_index") != after["netstat"].get("link_index"):
        return {"valid": False, "reason": "provider-geracao-ou-backend-mudou", "kext": {}, "netstat": {}}
    groups = {}
    for group in ("counters", "netstat"):
        a, b = before[group], after[group]
        keys = (a.keys() & b.keys()) - GAUGES
        if group == "counters" and not all(
                snapshot.get("Ath9kFrontendRXBSDStatsValid") for snapshot in (a, b)):
            keys -= BSD_SAMPLE
        if any(b[k] < a[k] for k in keys):
            return {"valid": False, "reason": "contador-reiniciado", "kext": {}, "netstat": {}}
        groups["kext" if group == "counters" else group] = {k: b[k] - a[k] for k in sorted(keys)}
    driver = groups["kext"]
    interface = groups["netstat"]
    fresh_ifnet = driver.get("Ath9kFrontendRXBSDSamples", 0) > 0
    counters = {
        "driver_handoff": (driver.get("Ath9kFrontendRXSubmitted"), driver.get("Ath9kFrontendRXSubmittedBytes")),
        "ifnet_stat": (driver.get("Ath9kFrontendRXBSDPackets"), driver.get("Ath9kFrontendRXBSDBytes")) if fresh_ifnet else (None, None),
        "netstat_link": (interface.get("rx_packets"), interface.get("rx_bytes")),
    }
    handoff, bsd, net = counters.values()
    observation = "intervalo-inconclusivo"
    if all(value is not None and value > 0 for value in (*handoff, *bsd, *net)):
        observation = "bsd-rx-avancou"
    elif all(value is not None and value > 0 for value in handoff) and bsd == net == (0, 0):
        observation = "recepcao-entregue-com-rx-bsd-zerado-no-intervalo"
    elif all(value is not None and value > 0 for value in handoff) and all(
            value is not None for value in (*bsd, *net)):
        observation = "divergencia-entre-contadores-rx"
    # Once repair starts the baseline was zero. Compare lifetime totals
    # from the same frontend publish, never two asynchronously sampled deltas.
    end = after["counters"]
    if driver.get("Ath9kFrontendRXBSDCorrectionFailures", 0):
        observation = "falha-na-correcao-rx-bsd"
    elif fresh_ifnet and end.get("Ath9kFrontendRXBSDStatsValid") and end.get("Ath9kFrontendRXBSDCorrections", 0):
        for count, submitted in (("BSDPackets", "Submitted"), ("BSDBytes", "SubmittedBytes")):
            if end.get("Ath9kFrontendRX" + count, 0) > end.get("Ath9kFrontendRX" + submitted, float("inf")):
                observation = "rx-bsd-acima-do-entregue-apos-correcao"
                break
    rx = {name: {"packets": pair[0], "bytes": pair[1]} for name, pair in counters.items()}
    return {"valid": True, "rx_observation": observation, "rx": rx, **groups}


def settled_deltas(before, after, settled):
    # Validate both intervals separately. A reset between samples must
    # invalidate the cumulative verdict even if totals later catch up.
    first = differences(before, after)
    tail = differences(after, settled)
    total = differences(before, settled)
    for part in (first, tail, total):
        if not part["valid"]:
            return {"valid": False, "reason": part["reason"]}
    handoff = tail["rx"]["driver_handoff"]
    quiet = handoff["packets"] == 0 and handoff["bytes"] == 0
    return {"valid": True, "no_new_handoff": quiet, "tail": tail, "total": total}


def run(args):
    return subprocess.check_output(args, timeout=15)


def snapshot(interface):
    start = time.monotonic_ns()
    index = socket.if_nametoindex(interface)
    tree = plistlib.loads(run(["ioreg", "-a", "-r", "-l", "-c", "Ath9kPCIDevice"]))
    data = select(tree, interface, index)
    data["netstat"] = netstat(run(["netstat", "-ibn", "-I", interface]).decode(), interface)
    if data["netstat"]["link_index"] != index or socket.if_nametoindex(interface) != index:
        raise ValueError("A identidade BSD da interface mudou durante a coleta.")
    data.update(interface=interface, ifindex=index, monotonic_ns=start,
                collection_span_ms=round((time.monotonic_ns() - start) / 1e6, 3))
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--interface", required=True, help="Interface da Ath9k, por exemplo en4")
    parser.add_argument("--seconds", type=int, default=15)
    parser.add_argument("--settle", type=int, default=0,
                        help="Segundos para uma terceira amostra após parar a transferência (0 a 60)")
    parser.add_argument("--output", type=Path, default=Path("ath9k-rx-accounting.json"))
    args = parser.parse_args()
    if not re.fullmatch(r"en[0-9]+", args.interface) or not 1 <= args.seconds <= 60:
        parser.error("Use uma interface enX e intervalo de 1 a 60 segundos.")
    if not 0 <= args.settle <= 60:
        parser.error("Use de 0 a 60 segundos para a terceira amostra.")
    if platform.system() != "Darwin":
        parser.error("A coleta ao vivo precisa ser executada no macOS.")
    try:
        before = snapshot(args.interface)
        print(f"Coletando {args.seconds}s. Use a conexão durante este intervalo.", flush=True)
        time.sleep(args.seconds)
        after = snapshot(args.interface)
        delta = differences(before, after)
        report = {"before": before, "after": after, "delta": delta,
                  "note": "As amostras são sequenciais e o BSD pode publicar os contadores com atraso. A coleta exclui pacotes e credenciais."}
        if args.settle:
            print(f"Pare a transferência. Nova amostra em {args.settle} s.", flush=True)
            time.sleep(args.settle)
            final = snapshot(args.interface)
            settled = settled_deltas(before, after, final)
            report.update(settled=final, settled_deltas=settled)
            if not settled["valid"]:
                print("Amostra final inválida por mudança da interface ou dos contadores.")
            elif not settled["no_new_handoff"]:
                print("O intervalo final ainda teve entregas RX ou a medição ficou incompleta.")
            else:
                print("Intervalo total após estabilização", settled["total"]["rx_observation"])
        args.output.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n")
        if delta["valid"]:
            for label, values in delta["rx"].items():
                if values["packets"] is None or values["bytes"] is None:
                    print(f"{label}: amostra indisponível")
                else:
                    print(f"{label}: +{values['packets']} pacotes, +{values['bytes']} bytes")
            if "Ath9kFrontendRXBSDCorrections" in delta["kext"]:
                def change(suffix):
                    return delta["kext"].get("Ath9kFrontendRXBSD" + suffix, 0)
                print(f"Correções BSD no intervalo {change('Corrections')}, "
                      f"{change('CorrectedPackets')} pacotes, {change('CorrectedBytes')} bytes, "
                      f"{change('CorrectionFailures')} falhas")
            print(delta["rx_observation"])
        else:
            print(delta["reason"])
        print(f"Salvo: {args.output}")
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Coleta interrompida: {error}\n")


if __name__ == "__main__":
    main()
