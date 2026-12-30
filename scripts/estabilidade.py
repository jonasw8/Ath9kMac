"""Validação passiva para uso junto de medir.py do Ath9kMac."""
import argparse, json, time, sys, subprocess
from medir import snapshot, diff, FIX, details
from politica_estabilidade import check_faults, radio_config, required

def check(a, b):
    d, rates = diff(a,b)
    check_faults(d, complete=True)
    if "Ath9kFamilyTXAggregateDepth" in a and "Ath9kFamilyTXConfiguredDepth" in a:
        if "Ath9kFamilyTXAggregateDepthFallbacks" not in d:
            raise ValueError("Contador de redução de agregação ausente")
    radio_config(a, b, a["Ath9kDriverVersion"], "Ath9kFamily")
    return d,rates

def interval(prev, current, elapsed, max_gap):
    if elapsed<=0 or elapsed>max_gap:
        raise ValueError("Intervalo de coleta inválido (%.2f s)"%elapsed)
    d,_=check(prev,current)
    details(prev,current)
    return any(d["Ath9kStationEthernet"+direction+"Bytes"] for direction in ("RX","TX"))

def summary(d):
    aggs=d["Ath9kFamilyTXAggregates"]
    result={"mpdus_por_agregado":round(d["Ath9kFamilyTXAggregateMPDUs"]/aggs,2) if aggs else None}
    idle=d.get("Ath9kFamilyTXIdleWithBacklogTotalUs")
    events=d.get("Ath9kFamilyTXIdleWithBacklogEvents")
    if idle is not None and events is not None:
        result.update(espera_total_us=idle,eventos_de_espera=events)
    return result

def tx_summary(d):
    def ratio(numerator,denominator):
        n=d.get("Ath9kFamilyTX"+numerator)
        total=d.get("Ath9kFamilyTX"+denominator)
        return round(n*100/total,2) if total and n is not None else None
    # Retries and completions refer to transmission events, not unique IP packets.
    completed=sum(d.get("Ath9kFamilyTXBatchRound"+str(i),0) for i in range(3))
    report=dict(sem_ack_por_conclusao_pct=ratio("NoACKs","Completed"),
                ba_parcial_por_agregado_pct=(round(100*d["Ath9kFamilyTXPartialBA"]/completed,2)
                    if completed and "Ath9kFamilyTXPartialBA" in d else ratio("PartialBA","Aggregates")),
                descartes_por_mpdu_agregado_pct=ratio("AggregateDrops","AggregateMPDUs"))
    if "Ath9kFamilyTXSeriesCaps" in d:
        report["series"]={
            "agregados_limitados":d["Ath9kFamilyTXSeriesCaps"],
            "agregados_com_menos_taxas":d.get("Ath9kFamilyTXSeriesTrims"),
            "bytes_candidatos":d.get("Ath9kFamilyTXSeriesCandidateBytes"),
            "bytes_com_todas_as_taxas":d.get("Ath9kFamilyTXSeriesFullBytes")}
    if "Ath9kFamilyTXBARIndependent" in d:
        report["bar"]={
            "independentes":d["Ath9kFamilyTXBARIndependent"],
            "sobreposicoes":d.get("Ath9kFamilyTXBARConcurrent"),
            "espera_us":d.get("Ath9kFamilyTXBARBlockedUs")}
    reasons={"limite":"RetryLimitDrops","fila":"RetryQueueDrops","sessao":"RetrySessionDrops"}
    if all("Ath9kFamilyTX"+k in d for k in reasons.values()):
        report["descartes"]={key:d["Ath9kFamilyTX"+k] for key,k in reasons.items()}
    categories={"completos":"CompleteBA","parciais":"PartialBA","falhas_totais":"FailedAggregates",
                "mapa_vazio":"EmptyBA","sem_ba_valido":"NoValidBA","transporte":"AggregateTransport"}
    if all("Ath9kFamilyTX"+key in d for key in categories.values()):
        report["agregados"]={label:d["Ath9kFamilyTX"+key] for label,key in categories.items()}
    if "Ath9kFamilyTXBatchRound0" in d:
        report["agregados_concluidos"]=completed
        report["rodadas"]=[dict(rodada=i,agregados=d.get("Ath9kFamilyTXBatchRound"+str(i)),
            sem_confirmacao=d.get("Ath9kFamilyTXUnconfirmedRound"+str(i)),
            percentual=ratio("UnconfirmedRound"+str(i),"BatchRound"+str(i))) for i in range(3)]
        report["por_tid"]={str(i):dict(agregados=d.get("Ath9kFamilyTXBatchTID"+str(i)),
            sem_ba_valido=d.get("Ath9kFamilyTXInvalidBATID"+str(i))) for i in range(8)
            if d.get("Ath9kFamilyTXBatchTID"+str(i))}
    if "Ath9kFamilyTXSparseBA" in d:
        report["ba_esparso"]=d["Ath9kFamilyTXSparseBA"]
        report["reposicoes_legacy"]=d.get("Ath9kFamilyTXLegacyRefills")
        report["reducoes_por_perdas_consecutivas"]=d.get("Ath9kFamilyHTBurstReductions")
    return report

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("segundos", type=int, nargs="?", default=120)
    parser.add_argument("--intervalo",type=int,default=1,choices=range(1,11),help="Segundos entre coletas")
    parser.add_argument("--serie",action="store_true",help="Emite um JSON por intervalo em stderr, sem SSID ou BSSID")
    args=parser.parse_args()
    t=args.segundos
    if not 5<=t<=86400:parser.error("Use de 5 a 86400 segundos")
    a=prev=snapshot()
    check(a,a)
    start=last=time.monotonic()
    quiet=longest=gap=0.0
    samples=1
    if not args.serie:print("Inicie o tráfego pela interface em teste.",file=sys.stderr)
    while True:
        left=t-(time.monotonic()-start)
        if left<=0:break
        time.sleep(min(left,args.intervalo))
        b=snapshot()
        now=time.monotonic()
        dt=now-last
        busy=interval(prev,b,dt,args.intervalo+5)
        if args.serie:
            d,_=diff(prev,b)
            print(json.dumps(dict(t=round(now-start,3),dt=round(dt,3),delta=d,
                  radio=details(prev,b)["radio_fim"]),separators=(",",":")),file=sys.stderr)
        gap=max(dt,gap)
        quiet=0.0 if busy else quiet+dt
        longest=max(quiet,longest)
        last=now
        samples+=1
        prev=b
    elapsed=last-start
    delta,rates=check(a,prev)
    speeds={}
    for direction in ("RX","TX"):
        n=delta["Ath9kStationEthernet"+direction+"Bytes"]
        if n<=0:raise ValueError("Sem tráfego "+direction+" na interface")
        speeds[direction]=round(8*n/elapsed/1e6,3)
    print(json.dumps(dict(amostras=samples,segundos=round(elapsed,2),
          sessao={k:a[k] for k in FIX},delta=delta,mcs=rates,**details(a,prev),
          mbps_interface=speeds,fila=summary(delta),transmissao=tx_summary(delta),maior_intervalo_s=round(gap,3),
          maior_janela_sem_trafego_s=round(longest,3)),indent=2))
if __name__=="__main__":
    try:main()
    except (ValueError,KeyError,AttributeError,OSError,subprocess.SubprocessError) as e:
        raise SystemExit("Janela rejeitada. "+str(e))

