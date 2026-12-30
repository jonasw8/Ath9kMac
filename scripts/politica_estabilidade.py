"""Regras comuns para as coletas periódicas e os relatórios já gravados."""

import re

def format_version(version):
    # Legacy logs keep their original requirements. Later betas and stable
    # builds must not silently fall back to permissive legacy parsing.
    match = re.fullmatch(r"1\.0\.0b([0-9]+)", version)
    if match:
        beta = int(match[1])
        return 3 if beta>=7 else 2 if beta==6 else 1 if beta==5 else 0
    return 0 if version.startswith("0.") else 3

def bounded(value, low, high, name):
    if type(value) not in (str,int) or not str(value).isascii() or not str(value).isdecimal():
        raise ValueError("Métrica inválida em "+name)
    n=int(value)
    if not low<=n<=high:
        raise ValueError("Métrica fora do intervalo em "+name)
    return n

def validate_sample(row, prefix, version):
    current = format_version(version)>=3
    descriptor, limit = prefix+"DescriptorCeilingTwiceDb", prefix+"PowerCeilingTwiceDb"
    if current or descriptor in row:
        ceiling=bounded(row.get(limit),1,63,limit)
        bounded(row.get(descriptor),0,ceiling,descriptor)
    initial, active=prefix+"TXConfiguredDepth",prefix+"TXAggregateDepth"
    if current or initial in row:
        configured=bounded(row.get(initial),0,2,initial)
        bounded(row.get(active),0,configured,active)
    if current or prefix+"RequestedPowerTwiceDb" in row:
        requested=bounded(row.get(prefix+"RequestedPowerTwiceDb"),1,63,"RequestedPowerTwiceDb")
        bounded(row.get(limit),1,requested,limit)

required = tuple("Ath9kFamily"+key for key in (
    "CalibrationRecoveryAttempts", "CalibrationRecoveries", "TXRecoveries", "TXTimeouts",
    "TXTransportErrors", "DMARecoveries", "IRQFaults", "TXStatusInvalidRecords", "RXStatusInvalidRecords"))
faults = required + ("Ath9kFamilyRXWindowFailures", "Ath9kFamilyPeriodicIQFaults","Ath9kFamilyTXAggregateDepthFallbacks")
experiments = ("TXIndividualBAR", "TXPreserveSeries")
core = experiments + ("PowerCeilingTwiceDb",)
fixed = ("PowerSaveEnabled", "UAPSDNegotiated", "KiwiCLKREQ", "KiwiAWOW", "ClockPM")
# RSSI, carga, ANI, orçamento de TX e potência por descritor variam com o tráfego.
numeric = ("TXConfiguredDepth","TXAggregateDepth","RequestedPowerTwiceDb")
fields = core + fixed + numeric

def check_faults(delta, complete):
    for key in faults:
        if delta.get(key, 0):
            raise ValueError("Falha ou recuperação em "+key)
    if complete:
        for key in required:
            if key not in delta:
                raise ValueError("Campo obrigatório ausente "+key)

def radio_config(start, end, version, prefix=""):
    if not isinstance(start, dict) or not isinstance(end, dict):
        raise ValueError("Amostra de rádio inválida")
    for endpoint in (start,end):
        validate_sample(endpoint,prefix,version)
    result = {}
    for key in fields:
        name = prefix+key
        if (name in start) != (name in end) or start.get(name) != end.get(name):
            raise ValueError("Configuração mudou dentro da janela em "+key)
        if name not in start:
            if key in core and format_version(version)>=1:
                raise ValueError("Política de rádio ausente em "+key)
            continue
        value = start[name]
        if key in numeric:
            value=bounded(value,1 if key=="RequestedPowerTwiceDb" else 0,63 if key=="RequestedPowerTwiceDb" else 2,key)
        elif key == "PowerCeilingTwiceDb":
            if type(value) not in (str,int) or not str(value).isdecimal() or not 0 < int(value) <= 63:
                raise ValueError("Teto de potência inválido")
            value = int(value)
        elif value not in ("Yes", "No"):
            raise ValueError("Política de rádio inválida em "+key)
        result[key] = value
    return result


def validate_snapshot(lines):
    """Lê somente a saída filtrada do validate-hardware.sh."""
    row = {}
    for line in lines:
        name, sep, value = line.rstrip("\n").partition("=")
        if not sep or not name or name in row:
            raise ValueError("Amostra ausente ou duplicada")
        row[name] = value
    validate_sample(row, "Ath9kFamily", row["Ath9kDriverVersion"])


if __name__ == "__main__":
    import sys
    try:
        validate_snapshot(sys.stdin)
    except (KeyError, ValueError) as error:
        message = str(error)
        if "DescriptorCeilingTwiceDb" in message:
            message = "Descritor TX acima do teto ou inválido. " + message
        elif "PowerCeilingTwiceDb" in message:
            message = "Teto do HAL incompatível com o pedido. " + message
        raise SystemExit(message)
