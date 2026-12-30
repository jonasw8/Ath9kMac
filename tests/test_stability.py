"""Read-only station telemetry with synthetic registry snapshots."""
from pathlib import Path
from unittest.mock import patch
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'scripts'))
import medir
import estabilidade

def read(**overrides):
    keys=dict.fromkeys(medir.COUNT+medir.OPTION,0)
    keys.update(dict.fromkeys(medir.FIX,1))
    keys.update(Ath9kDriverVersion='"1.0.0b6"', Ath9kStationLink='Yes', Ath9kFamilyDMAActive='Yes',
                Ath9kFamilyTXMCSAttemptsACKs='"7:8/5,14:3/1"',Ath9kStationSSID='"PRIVATE"')
    keys.update(Ath9kFamilyTXIndividualBAR="Yes",Ath9kFamilyTXPreserveSeries="Yes",
                Ath9kFamilyPowerCeilingTwiceDb=20)
    keys.update(overrides)
    raw='\n'.join('  |   "%s" = %s'%(k,v) for k,v in keys.items())
    with patch.object(medir.subprocess,'check_output',return_value=raw):
        return medir.snapshot()

a=read()
assert 'Ath9kStationSSID' not in a
b=read(Ath9kFamilyTXMCSAttemptsACKs='"7:18/12,14:8/5"',Ath9kFamilyTXCompleted=12)
d,m=estabilidade.check(a,b)
assert m['MCS07']==[10,7] and m['MCS14']==[5,4] and d['Ath9kFamilyTXCompleted']==12
for field in list(estabilidade.required)+medir.FIX:
    try:estabilidade.check(a,dict(b,**{field:'2'}))
    except ValueError:pass
    else:raise AssertionError(field)
for invalid in (dict(b,MCS07=[0,0]),dict(b,MCS07=[10,9]),dict(b,Ath9kFamilyTXCompleted='-1')):
    try:estabilidade.check(a,invalid)
    except ValueError:pass
    else:raise AssertionError(invalid)
print('Stability: allowlist, per-MCS and station epochs, failures and regression checks passed')

assert not estabilidade.interval(a,b,1,6)
c=read(Ath9kStationEthernetTXBytes=400,Ath9kFamilyTXAggregates=2,
       Ath9kFamilyTXAggregateMPDUs=7,Ath9kFamilyTXIdleWithBacklogEvents=3,
       Ath9kFamilyTXIdleWithBacklogTotalUs=570)
assert estabilidade.interval(a,c,1,6)
assert estabilidade.summary(d)["mpdus_por_agregado"] is None
assert estabilidade.summary(estabilidade.check(a,c)[0])==dict(
    mpdus_por_agregado=3.5,espera_total_us=570,eventos_de_espera=3)
for bad in (0,-1,6.01):
    try:estabilidade.interval(a,c,bad,6)
    except ValueError:pass
    else:raise AssertionError(bad)
print("Stability: queue deltas and sampling gaps passed")

# Exercise a day of sampling on a virtual clock, without touching the radio.
import contextlib, io, json
def virtual_day():
    clock=0
    def advance(duration):
        nonlocal clock
        clock+=duration
    def snapshot():
        return dict(a,Ath9kStationEthernetTXBytes=str(clock*50),
                    Ath9kStationEthernetRXBytes=str(clock*100))
    out=io.StringIO()
    with patch.object(estabilidade,'snapshot',snapshot), patch.object(estabilidade.time,'monotonic',lambda:clock), \
         patch.object(estabilidade.time,'sleep',advance), patch.object(sys,'argv',['estabilidade.py','86400','--intervalo','10']), \
         contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
        estabilidade.main()
    r=json.loads(out.getvalue())
    assert r['segundos']==86400 and r['amostras']==8641
    assert r['maior_intervalo_s']==10 and r['maior_janela_sem_trafego_s']==0
    assert r['delta']['Ath9kStationEthernetTXBytes']==4320000
virtual_day()
print('Stability: 24 h virtual clock passed')

baseline=dict(Ath9kFamilyTXCompleted=62155,Ath9kFamilyTXNoACKs=12353,
              Ath9kFamilyTXAggregates=6885,Ath9kFamilyTXPartialBA=757,
              Ath9kFamilyTXAggregateDrops=765,Ath9kFamilyTXAggregateMPDUs=55401)
assert estabilidade.tx_summary(baseline)==dict(sem_ack_por_conclusao_pct=19.87,
    ba_parcial_por_agregado_pct=10.99,descartes_por_mpdu_agregado_pct=1.38)
assert estabilidade.tx_summary({})["sem_ack_por_conclusao_pct"] is None
b=read(Ath9kFamilyTXAggregateDrops=7,Ath9kFamilyTXRetryLimitDrops=4,
       Ath9kFamilyTXRetryQueueDrops=2,Ath9kFamilyTXRetrySessionDrops=1,
       Ath9kFamilyTXBatchReductions=5,Ath9kFamilyTXBatchIncreases=3)
d,_=estabilidade.check(a,b)
assert estabilidade.tx_summary(d)["descartes"]==dict(limite=4,fila=2,sessao=1)
assert d["Ath9kFamilyTXBatchReductions"]==5 and d["Ath9kFamilyTXBatchIncreases"]==3
print("Stability: AR9287 baseline and per-cause drop accounting passed")

a=read(Ath9kFamilyTXMCSFirst='"0:8/2,12:6/2"',Ath9kFamilyTXMCSRetry='"0:9/2"',Ath9kFamilyOtherBusyPct=91)
b=read(Ath9kFamilyTXMCSFirst='"0:8/2,12:18/7"',Ath9kFamilyTXMCSRetry='"0:19/4"',Ath9kFamilyOtherBusyPct=6,
       Ath9kFamilyTXFailedAggregates=3,Ath9kFamilyTXEmptyBA=1,Ath9kFamilyTXNoValidBA=2)
d,r=estabilidade.check(a,b)
extra=medir.details(a,b)
assert extra["mcs_primeira"]=={"MCS12":[12,5]} and extra["mcs_reenvios"]=={"MCS00":[10,2]}
assert extra["radio_fim"]["OtherBusyPct"]=="6" and "Ath9kFamilyOtherBusyPct" not in d
assert estabilidade.tx_summary(d)["agregados"]["falhas_totais"]==3
for item in ('"0:1/2"','"24:5/3"','"0:5/2,0:1/0"','"x"'):
    try:read(Ath9kFamilyTXMCSFirst=item)
    except ValueError:pass
    else:raise AssertionError(item)
print("Radio collector: separate MCS counters, BA failures and gauges passed")

d={"Ath9kFamilyTXBatchRound0":20,"Ath9kFamilyTXUnconfirmedRound0":3,
   "Ath9kFamilyTXBatchTID0":15,"Ath9kFamilyTXInvalidBATID0":2}
summary=estabilidade.tx_summary(d)
assert summary["rodadas"][0]["percentual"]==15 and summary["rodadas"][2]["percentual"] is None
assert summary["por_tid"]=={"0":{"agregados":15,"sem_ba_valido":2}}
print("Release28 telemetry: round and TID aggregation passed")

a=read(Ath9kFamilyRXWindowBytes=264192,Ath9kFamilyRXWindowPeakBytes=264192)
b=read(Ath9kFamilyRXWindowBytes=0,Ath9kFamilyRXWindowPeakBytes=264192,
       Ath9kFamilyRXWindowFrees=1,Ath9kFamilyTXSparseBA=7,Ath9kFamilyTXLegacyRefills=42)
d,_=estabilidade.check(a,b)
assert d["Ath9kFamilyRXWindowFrees"]==1 and "Ath9kFamilyRXWindowBytes" not in d
assert estabilidade.tx_summary(d)["ba_esparso"]==7
assert estabilidade.tx_summary(d)["reposicoes_legacy"]==42
try:estabilidade.check(a,dict(b,Ath9kFamilyRXWindowFailures="1"))
except ValueError:pass
else:raise AssertionError("RX reorder allocation failure accepted")
print("b3: window gauges and allocation failures, sparse BA and refill telemetry passed")

a=read(Ath9kFamilyHTExtendedHolds=5,Ath9kFamilyMCIRealtime=4)
b=read(Ath9kFamilyHTExtendedHolds=8,Ath9kFamilyMCIRealtime=0)
d,_=estabilidade.check(a,b)
assert d["Ath9kFamilyHTExtendedHolds"]==3 and "Ath9kFamilyMCIRealtime" not in d
extra=medir.details(a,b)
assert extra["radio_inicio"]["MCIRealtime"]=="4" and extra["radio_fim"]["MCIRealtime"]=="0"
print("b4: extended NSS hold delta and expiring MCI realtime mask passed")

a=read(Ath9kFamilyTXSeriesCaps=2,Ath9kFamilyTXBARIndependent=2,Ath9kFamilyTXBARBlockedUs=20,Ath9kFamilyOspreyMode=1)
b=read(Ath9kFamilyTXSeriesCaps=7,Ath9kFamilyTXBARIndependent=5,Ath9kFamilyTXBARBlockedUs=31,Ath9kFamilyOspreyMode=4)
d,_=estabilidade.check(a,b)
summary=estabilidade.tx_summary(d)
assert summary["series"]["agregados_limitados"]==5 and summary["bar"]["independentes"]==3
assert summary["bar"]["espera_us"]==11 and "Ath9kFamilyOspreyMode" not in d
print("b5: per-TID BAR wait and aggregate fallback metrics passed")

for field,value in (("TXIndividualBAR","No"),("TXPreserveSeries","No"),
                    ("PowerCeilingTwiceDb","10"),("PeriodicIQFaults","1")):
    try:estabilidade.check(a,dict(b,**{"Ath9kFamily"+field:value}))
    except ValueError:pass
    else:raise AssertionError(field)
print("b6: per-sample policy changes and IQ faults rejected")

# A descriptor may vary with rate, but may never exceed the instantaneous HAL limit.
v7=dict(Ath9kDriverVersion='"1.0.0b7"', Ath9kFamilyTXConfiguredDepth=2,
        Ath9kFamilyTXAggregateDepth=2, Ath9kFamilyRequestedPowerTwiceDb=20,
        Ath9kFamilyDescriptorCeilingTwiceDb=10, Ath9kFamilyPowerCeilingTwiceDb=10)
base=read(**v7)
for bad in (dict(Ath9kFamilyDescriptorCeilingTwiceDb=20),
            dict(Ath9kFamilyTXAggregateDepth=3),dict(Ath9kFamilyRequestedPowerTwiceDb=5),
            dict(Ath9kFamilyTXAggregateDepthFallbacks=1),dict(Ath9kFamilyTXAggregateDepth=1)):
    try:estabilidade.check(base,read(**{**v7,**bad}))
    except ValueError:pass
    else:raise AssertionError(bad)
lower=read(**{**v7,"Ath9kFamilyDescriptorCeilingTwiceDb":6})
estabilidade.check(base,lower)
details=medir.details(base,lower)
assert details["formato_radio"]==3 and details["radio_fim"]["TXAggregateDepth"]=="2"
print("b7: requested, HAL and descriptor ceilings, aggregate depth and fallback checks passed")
