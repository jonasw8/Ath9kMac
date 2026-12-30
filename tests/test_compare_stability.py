import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory

compare = runpy.run_path(str(Path(__file__).resolve().parents[1]/"scripts/comparar-estabilidade.py"))["compare"]
with TemporaryDirectory() as tmp:
    a,b,c = [Path(tmp)/(key+".json") for key in "abc"]
    session = dict(Ath9kChipset="AR9287",Ath9kFamilyChannel="1",Ath9kFamilyProgrammedWidthMHz="20",
                   Ath9kDriverVersion="0.1.27",Ath9kRadioBackend="linux-hardware-station",
                   Ath9kStationLink="Yes",Ath9kFamilyDMAActive="Yes")
    delta = dict(Ath9kStationEthernetTXBytes=15000000,Ath9kStationEthernetRXBytes=30000000,
                 Ath9kFamilyTXNoACKs=14299,Ath9kFamilyTXCompleted=36225,
                 Ath9kFamilyTXAggregates=4323,Ath9kFamilyTXNoValidBA=1562,
                 Ath9kFamilyTXAggregateDrops=2037,Ath9kFamilyTXAggregateMPDUs=30364,
                 Ath9kFamilyRXCRC=7379,Ath9kFamilyRXDescriptors=69078)
    def emit(path):
        path.write_text(json.dumps(dict(sessao=session,delta=delta,segundos=120,
            mcs_primeira={"MCS00":[8357,3039],"MCS07":[15997,10000]})),encoding="utf-8")
    emit(a)
    session["Ath9kDriverVersion"]="0.1.28"
    delta["Ath9kFamilyTXNoValidBA"]=0
    emit(b)
    delta["Ath9kFamilyTXNoValidBA"]=1562
    emit(c)
    med = compare([a],[b,c])["medianas"]
    assert med["sem_ba_valido_por_agregado_pct"] == [round(n*100/4323,3) for n in (1562,781,-781)]
    assert med["mcs0_inicial_pct"][0] == round(835700/24354,3)
    assert med["TX_Mbps"] == [1,1,0]
    assert med["ba_parcial_por_agregado_pct"] == [None]*3
    delta["Ath9kFamilyTXAggregates"]=0
    delta["Ath9kFamilyTXNoValidBA"]=0
    emit(c)
    assert compare([a],[c])["medianas"]["sem_ba_valido_por_agregado_pct"][1:] == [None,None]
    delta.update(Ath9kFamilyTXAggregates=12,Ath9kFamilyTXPartialBA=2,Ath9kFamilyTXSparseBA=1,
                 Ath9kFamilyTXBatchRound0=6,Ath9kFamilyTXBatchRound1=4,Ath9kFamilyTXBatchRound2=0,
                 Ath9kFamilyTXUnconfirmedRound1=1,Ath9kFamilyTXIdleWithBacklogTotalUs=1200000)
    emit(c)
    metrics=compare([a],[c])["medianas"]
    assert metrics["ba_parcial_por_agregado_pct"][1]==20
    assert metrics["ba_esparso_por_agregado_pct"]==[None,10,None]
    assert metrics["tempo_com_fila_ociosa_pct"][1]==1
    assert metrics["sem_confirmacao_rodada_1_pct"][1]==25
    delta.update(Ath9kFamilyTXSeriesCaps=21,Ath9kFamilyTXSeriesTrims=42,
                 Ath9kFamilyTXBARBlockedUs=120000)
    emit(c)
    metrics=compare([a],[c])["medianas"]
    assert metrics["agregados_limitados_por_taxa_pct"]==[None,round(2100/delta["Ath9kFamilyTXAggregates"],3),None]
    assert metrics["agregados_com_menos_taxas_pct"][1]==round(4200/delta["Ath9kFamilyTXAggregates"],3)
    assert metrics["tempo_bloqueado_por_bar_pct"]==[None,0.1,None]
    delta["Ath9kFamilyRXWindowFailures"]=1
    emit(c)
    try:compare([a],[c])
    except ValueError:pass
    else:raise AssertionError("RX allocation failure accepted")
    delta["Ath9kFamilyRXWindowFailures"]=0
    session["Ath9kFamilyChannel"]="11"
    emit(c)
    for left,right in (([a],[a]),([a],[c]),([a,b],[c])):
        try:
            compare(left,right)
        except ValueError:
            continue
        raise AssertionError("invalid comparison accepted")
print("Comparison: medians, missing/empty denominators, duplicate files and channel/version checks passed")

with TemporaryDirectory() as tmp:
    a,b,c = [Path(tmp)/(key+".json") for key in "abc"]
    radio = dict(TXIndividualBAR="Yes",TXPreserveSeries="Yes",PowerCeilingTwiceDb="20",
                 PowerSaveEnabled="No",UAPSDNegotiated="No",ClockPM="Yes")
    session.update(Ath9kDriverVersion="1.0.0b6",Ath9kFamilyChannel="1")
    counters = ("CalibrationRecoveryAttempts","CalibrationRecoveries","TXRecoveries","TXTimeouts",
                "TXTransportErrors","DMARecoveries","IRQFaults","TXStatusInvalidRecords","RXStatusInvalidRecords")
    delta.update({"Ath9kFamily"+field:0 for field in counters})
    def write(path, start=radio, end=None, version="1.0.0b6", changes=None, remove=None):
        d=dict(delta,**(changes or {}))
        if remove:del d[remove]
        data=dict(sessao=dict(session,Ath9kDriverVersion=version),delta=d,segundos=120)
        if start is not None:
            data.update(radio_inicio=start,radio_fim=end if end is not None else start)
        path.write_text(json.dumps(data),encoding="utf-8")
    def reject(left,right,fragment):
        try:compare(left,right)
        except ValueError as exc:
            assert fragment in str(exc),(str(exc),fragment)
        else:raise AssertionError(fragment)
    write(a);write(c)
    for name in ("TXIndividualBAR","TXPreserveSeries"):
        alt=dict(radio,**{name:"No"})
        write(b,alt)
        reject([a,b],[c],name)
        result=compare([a,c],[b])
        assert result["politica_verificada"] and result["variavel"]==name
        assert result["radio_depois"][name]=="No" and result["radio_antes"][name]=="Yes"
        write(b,radio,alt);reject([a],[b],name)
        write(b,alt,version="1.0.0b5");reject([a],[b],"Mais de uma")
    write(b,dict(radio,TXIndividualBAR="No",TXPreserveSeries="No"))
    reject([a],[b],"Mais de uma")
    write(b,dict(radio,PowerCeilingTwiceDb="10"));reject([a],[b],"PowerCeilingTwiceDb")
    write(b,dict(radio,TXPreserveSeries="0"));reject([a],[b],"TXPreserveSeries")
    write(b,dict(radio,PowerSaveEnabled="Yes"));reject([a],[b],"PowerSaveEnabled")
    write(b,dict(radio,ANIBeaconRSSI="44"),dict(radio,ANIBeaconRSSI="32"))
    assert compare([a],[b])["variavel"]=="nenhuma"
    for field in counters+("RXWindowFailures","PeriodicIQFaults"):
        write(b,changes={"Ath9kFamily"+field:1});reject([a],[b],field)
    write(b,remove="Ath9kFamilyTXStatusInvalidRecords");reject([a],[b],"TXStatusInvalidRecords")
    write(b,version="1.0.0b5")
    assert compare([b],[a])["variavel"]=="Ath9kDriverVersion"
    write(b,start=None);reject([a],[b],"ausente")
    write(b,start=None,version="0.1.28");write(c,start=None,version="0.1.27")
    reject([a],[b],"mesmos campos")
    legacy=compare([c],[b])
    assert not legacy["politica_verificada"] and legacy["variavel"]=="indeterminada"
print("b6: single-variable comparisons, group and window consistency, status errors and legacy data passed")

with TemporaryDirectory() as tmp:
    a,b,c = [Path(tmp)/(key+".json") for key in "abc"]
    radio7=dict(radio,TXConfiguredDepth=2,TXAggregateDepth=2,RequestedPowerTwiceDb=40,
                DescriptorCeilingTwiceDb=18)
    delta["Ath9kFamilyTXAggregateDepthFallbacks"]=0
    def latest(path, sample, v="1.0.0b7"):
        write(path,sample,version=v)
        raw=json.loads(path.read_text())
        raw["formato_radio"]=3
        path.write_text(json.dumps(raw))
    latest(a,radio7)
    latest(b,dict(radio7,TXConfiguredDepth=1,TXAggregateDepth=1))
    reject([a],[b],"TXConfiguredDepth")
    latest(c,dict(radio7,DescriptorCeilingTwiceDb=21))
    reject([a],[c],"DescriptorCeiling")
    latest(c,dict(radio7,DescriptorCeilingTwiceDb=0))
    assert compare([a],[c])["variavel"]=="nenhuma"
    latest(c,radio7,"1.0.0b8")
    assert compare([a],[c])["variavel"]=="Ath9kDriverVersion"
    write(c,radio7,version="1.0.0b7")
    reject([a],[c],"Formato")
    write(a,radio)
    write(b,dict(radio,DescriptorCeilingTwiceDb=21))
    reject([a],[b],"DescriptorCeiling")
print("b7: depth isolation, invalid ceilings and versioned collection schema passed")
