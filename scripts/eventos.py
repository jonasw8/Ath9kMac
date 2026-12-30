"""Valida a retomada de tráfego após um evento observado, sem comandar o rádio."""
import argparse
import json
import re
import subprocess
import time

import ciclos
from politica_estabilidade import bounded, validate_sample

EVENTS = {"csa": "ChannelSwitches", "cancelamento": "ChannelSwitchCancelled",
          "roaming": "Roams", "potencia": "LocalRetunes", "repouso": "ResumeLinks", "restauracao": "PowerRestorations",
          "largura": "LocalRetunes"}
TRANSITIONS = ("ChannelSwitches", "ChannelSwitchCancelled", "ChannelSwitchActions",
               "ChannelSwitchPreserved", "LocalRetunes", "Roams", "PreservedResumes",
               "PreservedSequences", "PowerRestorations")
TRACK = TRANSITIONS + ("RXBytes", "TXBytes",
         "TXStatusInvalidRecords", "RXStatusInvalidRecords")
LEVELS = ("RequestedPowerTwiceDb", "PowerCeilingTwiceDb", "DescriptorCeilingTwiceDb",
          "TXConfiguredDepth", "TXAggregateDepth")
FLAGS = ("TXQuiet", "ChannelSwitchPending", "ChannelSwitchResuming", "RoamLinkHeld")
BT = ("MCIHandles", "MCIPriority", "BTWirePriority")
KEYS = {("Ath9kStationEthernet" if s in ("RXBytes", "TXBytes") else "Ath9kFamily")+s: s
        for s in TRACK+LEVELS+FLAGS+BT}


def parse(raw):
    state = ciclos.parse(raw)
    values = {}
    for key, value in re.findall(r'"(Ath9k\w+)"\s*=\s*([^\n]+)', raw):
        if key not in KEYS:
            continue
        short = KEYS[key]
        if short in values:
            raise ValueError("Leitura duplicada em "+short)
        value = value.strip().strip('"')
        if short in FLAGS or short == "BTWirePriority":
            if value not in ("Yes", "No"):
                raise ValueError("Estado inválido em "+short)
            values[short] = value == "Yes"
        else:
            values[short] = bounded(value, 0, 2**64-1, short)
    if set(KEYS.values()) != values.keys():
        raise ValueError("Telemetria de eventos incompleta")
    if stable((state, values)):
        validate_sample(values, "", "1.0.0")
        if state[0][2] not in ("20", "40") or int(state[0][3]) <= 0:
            raise ValueError("Canal ou largura inválida")
    return state, values


def stable(sample):
    return sample[0][2] and not any(sample[1][k] for k in FLAGS)


def read():
    return parse(subprocess.check_output(
        ["/usr/sbin/ioreg", "-r", "-l", "-w", "0", "-c", "Ath9kPCIDevice"],
        text=True, errors="replace", timeout=15))


def evaluate(kind, samples):
    it = iter(samples)
    first = prev = next(it)
    if not stable(first):
        raise ValueError("Inicie com a estação conectada e sem troca em curso")
    anchor = None
    report = None
    bt = 0
    total = 1
    for now in it:
        total += 1
        check = ciclos.compare(first[0], prev[0], now[0])
        if any(now[1][k] < prev[1][k] for k in TRACK):
            raise ValueError("Reinício dos contadores de evento")
        delta = {k: now[1][k]-first[1][k] for k in TRACK}
        delta.update(check["delta"])
        bt += int(any(now[1][k] for k in BT))
        faults = check["falhas_ou_recuperacoes"] + sum(delta[k] for k in (
            "TXStatusInvalidRecords", "RXStatusInvalidRecords", "RXWindowFailures",
            "CalibrationRecoveryAttempts", "PeriodicIQFaults"))
        # Discard traffic from before the latest event, reset, reassociation
        # or brief interruption. The next observation starts a new window.
        if (not stable(now) or prev[0][0] != now[0][0]
                or any(now[0][1][k] != prev[0][1][k] for k in
                       ("AssociationSerial", "SleepCount", "ResumeCount", "ResumeLinks"))
                or any(now[1][k] != prev[1][k] for k in TRANSITIONS)):
            anchor = None
        if anchor is None and stable(now) and delta[EVENTS[kind]]:
            anchor = now
        progress = {k: now[1][k]-anchor[1][k] if anchor else 0 for k in ("TXBytes", "RXBytes")}
        start, end = first[0][0], now[0][0]
        ok = bool(delta[EVENTS[kind]])
        if kind == "csa":
            ok &= delta["ChannelSwitchPreserved"] == delta["ChannelSwitches"]
            ok &= 0 < delta["PreservedSequences"] <= min(delta["PreservedResumes"], delta["ChannelSwitches"])
            ok &= not delta["AssociationSerial"] and not delta["Roams"]
        if kind in ("cancelamento", "potencia", "restauracao", "largura"):
            ok &= (start[3] == end[3] and not delta["ChannelSwitches"]
                   and not delta["AssociationSerial"] and not delta["Roams"])
        if kind in ("potencia", "restauracao", "largura"):
            ok &= (delta["LocalRetunes"] > 0 and delta["PreservedResumes"] > 0
                   and now[1]["RequestedPowerTwiceDb"] == first[1]["RequestedPowerTwiceDb"])
            change = now[1]["PowerCeilingTwiceDb"] - first[1]["PowerCeilingTwiceDb"]
            if kind == "largura":
                ok &= (start[2], end[2]) == ("40", "20")
            else:
                ok &= start[2] == end[2] and (change < 0 if kind == "potencia" else change > 0)
        if kind == "repouso":
            ok &= check["retomadas_com_link_em_dia"]
        else:
            ok &= not check["ciclos_observados"]
        if faults:
            status = "falha_ou_recuperacao"
        elif not delta[EVENTS[kind]]:
            status = "evento_ausente"
        elif not (stable(now) and ok):
            status = "transicao_incompleta_ou_incompativel"
        elif not all(progress.values()):
            status = "sem_trafego_bidirecional_posterior"
        else:
            status = "confirmado"
        report = dict(evento=kind, resultado=status, placa=start[1], amostras=total,
                      canal=[int(start[3]), int(end[3])], largura_mhz=[int(start[2]), int(end[2])],
                      delta=delta, trafego_apos_evento=progress, amostras_com_indicacao_bt=bt,
                      limites=[{k: row[1][k] for k in LEVELS} for row in (first, now)])
        prev = now
    if not report:
        raise ValueError("Janela sem amostras após o início")
    return (0 if status == "confirmado" else 2 if status.startswith(("evento_", "sem_")) else 1), report


def observe(seconds):
    yield read()
    end = time.monotonic()+seconds
    while True:
        time.sleep(min(1, max(0, end-time.monotonic())))
        yield read()
        if time.monotonic() >= end:
            break


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evento", choices=EVENTS)
    parser.add_argument("segundos", type=int, nargs="?", default=120)
    args = parser.parse_args()
    if not 5 <= args.segundos <= 86400:
        parser.error("A duração deve ficar entre 5 e 86400 segundos")
    try:
        code, report = evaluate(args.evento, observe(args.segundos))
    except (ValueError, OSError, subprocess.SubprocessError) as err:
        code, report = 1, dict(resultado="coleta_invalida", motivo=str(err))
    print(json.dumps(report, indent=2, ensure_ascii=False))
    return code


if __name__ == "__main__":
    raise SystemExit(main())
