"""Compara medianas de janelas de estabilidade.py sob a mesma carga e configuração."""
import argparse
import json
import math
import statistics
from pathlib import Path
import sys

# runpy also runs this script from the project root in the regression suite.
sys.path.insert(0, str(Path(__file__).resolve().parent))
try:
    from politica_estabilidade import check_faults, radio_config, core, experiments, format_version
finally:
    sys.path.pop(0)

config = ("Ath9kChipset", "Ath9kRadioBackend", "Ath9kFamilyChannel", "Ath9kFamilyProgrammedWidthMHz")
metrics = {
    "sem_ack_por_conclusao_pct": ("TXNoACKs", "TXCompleted"),
    "sem_ba_valido_por_agregado_pct": ("TXNoValidBA", "TXAggregates"),
    "descartes_por_mpdu_agregado_pct": ("TXAggregateDrops", "TXAggregateMPDUs"),
    "ba_esparso_por_agregado_pct": ("TXSparseBA", "TXAggregates"),
    "reenvios_por_mpdu_agregado_pct": ("TXAggregateRetries", "TXAggregateMPDUs"),
    "descartes_limite_por_mpdu_pct": ("TXRetryLimitDrops", "TXAggregateMPDUs"),
    "crc_por_descritor_pct": ("RXCRC", "RXDescriptors"),
    "ba_parcial_por_agregado_pct": ("TXPartialBA", "TXAggregates"),
}

def window(path):
    data = json.loads(path.read_text(encoding="utf-8"))
    session, delta, seconds = data["sessao"], data["delta"], data["segundos"]
    if type(seconds) not in (float,int) or not math.isfinite(seconds) or seconds <= 0 or session["Ath9kStationLink"] != "Yes" or session["Ath9kFamilyDMAActive"] != "Yes":
        raise ValueError("janela inativa ou duração inválida")
    if any(type(v) is not int or v < 0 for v in delta.values()):
        raise ValueError("contadores inválidos")
    version = session["Ath9kDriverVersion"]
    if not isinstance(version,str) or not version.strip():
        raise ValueError("Versão inválida")
    schema=format_version(version)
    if "formato_radio" in data or schema>=3:
        if type(data.get("formato_radio")) is not int or data["formato_radio"]!=schema:
            raise ValueError("Formato de rádio ausente ou incompatível")
    if schema>=3 and "Ath9kFamilyTXAggregateDepthFallbacks" not in delta:
        raise ValueError("Contador de redução de agregação ausente")
    check_faults(delta, complete=schema>=2)
    if ("radio_inicio" in data) != ("radio_fim" in data):
        raise ValueError("Falta uma extremidade da janela de rádio")
    radio = radio_config(data.get("radio_inicio",{}),data.get("radio_fim",{}),version)
    rounds=[delta.get("Ath9kFamilyTXBatchRound"+str(i)) for i in range(3)]
    completed=sum(rounds) if all(n is not None for n in rounds) else None
    row = {}
    for key, (num, den) in metrics.items():
        n, d = delta.get("Ath9kFamily"+num), delta["Ath9kFamily"+den]
        if den=="TXAggregates" and completed is not None:
            d=completed
        row[key] = 100*n/d if n is not None and d else None
    # Count policies at submission, not when a later BA closes a PPDU.
    submitted=delta["Ath9kFamilyTXAggregates"]
    for field,name in (("TXSeriesCaps","agregados_limitados_por_taxa_pct"),
                       ("TXSeriesTrims","agregados_com_menos_taxas_pct")):
        count=delta.get("Ath9kFamily"+field)
        row[name]=100*count/submitted if submitted and count is not None else None
    bar=delta.get("Ath9kFamilyTXBARBlockedUs")
    row["tempo_bloqueado_por_bar_pct"]=100*bar/(seconds*1000000) if bar is not None else None
    idle=delta.get("Ath9kFamilyTXIdleWithBacklogTotalUs")
    row["tempo_com_fila_ociosa_pct"]=100*idle/(seconds*1000000) if idle is not None else None
    for i,n in enumerate(rounds):
        missed=delta.get("Ath9kFamilyTXUnconfirmedRound"+str(i))
        row["sem_confirmacao_rodada_%d_pct"%i]=100*missed/n if n and missed is not None else None
    first = data.get("mcs_primeira", {})
    total = 0
    for n, ack in first.values():
        if type(n) is not int or type(ack) is not int or not 0 <= ack <= n:
            raise ValueError("tentativas HT inválidas")
        total += n
    row["mcs0_inicial_pct"] = 100*first.get("MCS00", [0])[0]/total if total else None
    for direction in ("RX", "TX"):
        n = delta["Ath9kStationEthernet"+direction+"Bytes"]
        if not n:
            raise ValueError("janela sem tráfego "+direction)
        row[direction+"_Mbps"] = 8*n/seconds/1e6
    return tuple(session[k] for k in config), version, radio, row

def group(paths):
    samples = [window(p) for p in paths]
    if not samples:
        raise ValueError("Grupo sem medições")
    conf, version, radio, first = samples[0]
    for c, v, policy, _ in samples[1:]:
        if c != conf or v != version:
            raise ValueError("Configurações ou versões diferentes no mesmo grupo")
        if policy != radio:
            changed = sorted(k for k in policy.keys() | radio.keys() if policy.get(k)!=radio.get(k))
            raise ValueError("Políticas diferentes no mesmo grupo em "+", ".join(changed))
    report = {}
    for key in first:
        values = [r[key] for _,_,_,r in samples]
        report[key] = statistics.median(values) if None not in values else None
    return conf, version, radio, report

def compare(before, after):
    paths = before+after
    if len({p.resolve() for p in paths}) != len(paths):
        raise ValueError("arquivo repetido")
    left, v1, p1, a = group(before)
    right, v2, p2, b = group(after)
    if left != right:
        raise ValueError("chipset, backend, canal ou largura diferentes")
    if p1.keys()!=p2.keys():
        raise ValueError("Os grupos não registraram os mesmos campos de rádio")
    changed = [k for k in p1 if p1[k]!=p2[k]]
    for key in changed:
        if key not in experiments:
            raise ValueError("Condições de rádio diferentes em "+key)
    if v1 != v2:
        changed.append("Ath9kDriverVersion")
    if len(changed)>1:
        raise ValueError("Mais de uma variável mudou entre os grupos em "+", ".join(changed))
    known = all(k in p1 for k in core)
    variable = changed[0] if changed else "nenhuma"
    result = {}
    for key in a:
        x,y = a[key],b[key]
        diff = y-x if x is not None and y is not None else None
        result[key] = [round(z,3) if z is not None else None for z in (x,y,diff)]
    return dict(configuracao=dict(zip(config,left)), versoes=[v1,v2],
                radio_antes=p1, radio_depois=p2, politica_verificada=known,
                variavel=variable if known else "indeterminada", mudancas_observadas=changed,
                janelas=[len(before),len(after)], colunas=["antes","depois","diferença em pontos percentuais ou Mbps"],
                medianas=result)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("--antes","--depois"):
        parser.add_argument(flag,type=Path,nargs="+",required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(compare(args.antes,args.depois),indent=2,ensure_ascii=False))
    except (OSError,KeyError,ValueError,TypeError,AttributeError,OverflowError) as exc:
        parser.error("Comparação recusada. "+str(exc))
