"""Leia o histórico TX/RX da b6, inclusive depois que o link cair."""
import argparse
import json
import re
import subprocess
import sys

EVENTS = ("", "envio", "conclusao", "recepcao", "falha", "envio_BAR", "conclusao_BAR")
QUEUES = ("BE", "BK", "VI", "VO")
MAXIMUM = (2**64-1, 2**32-1, 6, 255, 16, 65535, 32, 32, 255, 255, 255)
FIELDS = ("ms", "geracao", "tipo", "fila", "tid", "indice", "mpdus", "confirmados",
          "repeticoes", "taxa_hw", "status")
ALLOWED = {"DriverVersion", "Chipset", "FamilyTraceLive", "FamilyTraceReason", "FamilyTraceFrozen",
           "FamilyTraceCaptures"}
ALLOWED.update("FamilyTXQ"+k for k in
               "Valid Reason TimeMs Generation AC STS TXE TXD CBR MISC Ready Shutdown Observation TSF".split())

def decode(value):
    events = []
    rows = value.split("|") if value else []
    if len(rows) > 64:
        raise ValueError("Mais de 64 eventos")
    for row in rows:
        values = row.split(",")
        if len(values) != len(FIELDS) or any(not re.fullmatch("[0-9]{1,20}", n) for n in values):
            raise ValueError("Evento truncado ou inválido")
        numbers = list(map(int, values))
        if any(n > bound for n, bound in zip(numbers, MAXIMUM)):
            raise ValueError("Valor fora do intervalo")
        item = dict(zip(FIELDS, numbers))
        kind, ac = item["tipo"], item["fila"]
        if not kind or item["confirmados"] > item["mpdus"]:
            raise ValueError("Tipo ou contagem de confirmações inválida")
        if kind == 4:
            if ac != 255:
                raise ValueError("Marcador de falha inválido")
            item["fila"] = None
        else:
            queues = ("RX baixa", "RX alta") if kind == 3 else QUEUES
            if ac >= len(queues):
                raise ValueError("Fila inválida")
            item["fila"] = queues[ac]
        if item["tid"] == 16:
            item["tid"] = None
        item["tipo"] = EVENTS[kind]
        events.append(item)
    return events

def report(raw, live=False):
    data = {}
    for name, value in re.findall(r'"Ath9k(\w+)"\s*=\s*([^\n]+)', raw):
        if name not in ALLOWED:
            continue
        if name in data:
            raise ValueError("Mais de uma placa ou campo duplicado")
        data[name] = value.strip().strip('"')
    if data.get("DriverVersion") != "1.0.0":
        raise ValueError("A coleta exige a Ath9kMac 1.0.0 carregada")
    key = "FamilyTraceLive" if live else "FamilyTraceFrozen"
    events = decode(data.get(key, ""))
    result = {"placa": data.get("Chipset"), "capturas": int(data.get("FamilyTraceCaptures", 0)),
              "origem": "ao vivo" if live else "última falha", "eventos": events}
    if not events:
        result["aviso"] = ("Sem histórico ao vivo. Verifique Ath9kLiveTrace e o estado da estação."
                           if live else "Nenhuma falha capturada desde a inicialização da kext.")
    elif not live:
        if events[-1]["tipo"] != "falha":
            raise ValueError("Faltou o marcador de falha")
        result["motivo"] = data.get("FamilyTraceReason")
        if (result["motivo"] in ("family-tx-no-progress", "family-mac-clock-stall")
                and data.get("FamilyTXQGeneration") == str(events[-1]["geracao"])):
            result["fila_dma"] = {k[len("FamilyTXQ"):]: v for k,v in data.items() if k.startswith("FamilyTXQ")}
    return result

def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--ao-vivo", action="store_true", help="ler a amostra opcional de até 64 eventos")
    live = args.parse_args().ao_vivo
    try:
        data = subprocess.check_output(["/usr/sbin/ioreg", "-r", "-l", "-w", "0", "-c",
                                        "Ath9kPCIDevice"], text=True, timeout=10)
        print(json.dumps(report(data, live), indent=2, ensure_ascii=False))
    except (OSError, subprocess.SubprocessError, ValueError) as error:
        sys.exit(str(error))

if __name__ == "__main__":
    main()
