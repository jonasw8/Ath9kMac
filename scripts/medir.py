"""Amostra somente contadores públicos da estação Ath9kMac com HAL compartilhado."""
import re, time, subprocess, argparse, json
from datetime import datetime,timezone
BASE="DriverVersion Chipset RadioBackend StationLink DiagnosticResetGeneration".split()
FIX=["Ath9k"+k for k in BASE]+["Ath9kFamily"+k for k in ("Channel","ProgrammedWidthMHz","DMAActive","AssociationSerial")]
COUNT=["Ath9kStationEthernet"+d+"Bytes" for d in ("TX","RX")]+["Ath9kFamily"+k for k in
 "TXCompleted TXNoACKs TXTransportErrors TXTimeouts TXRecoveries TXAggregates TXAggregateMPDUs TXPartialBA TXAggregateRetries TXRetryAggregateMPDUs TXAggregateDrops TXBARs TXBARFailures RXDescriptors RXCRC".split()]
OPTION=["Ath9kFamily"+k for k in "HTProbes HTProbeACKs TXProbeSkips TXEarlyRefills TXBatchReductions TXBatchIncreases TXRetryLimitDrops TXRetryQueueDrops TXRetrySessionDrops TXIdleWithBacklogEvents TXIdleWithBacklogTotalUs RXBudgetHits RXTimeBudgetHits RXDMAAssembled TXStatusInvalidRecords RXStatusInvalidRecords HTStreamFallbacks TXContradictoryBA TXMissingBA DMARecoveries IRQFaults".split()]
OPTION+=["Ath9kFamily"+k for k in
    "TXCompleteBA TXEmptyBA TXNoValidBA TXAggregateTransport TXFailedAggregates PowerReductions LoadTransitions ThermalUpdates ThermalSkipped AntennaSamples AntennaSkipped DynAckSamples DynAckUpdates ANISamples".split()]
OPTION+=["Ath9kFamily"+k for k in "RegulatoryNarrowings HTBatchEstimates HTRobustFallbacks UAPSDFallbacks PowerNapMs PowerNaps ResumeLinks WoWUnknown WoWPattern WoWMagic WoWBeacon ProactiveRoams DynAckIdleRestores DynAckDeferrals TXBAExpired RXBAExpired TXBARequestTimeouts TXBALateResponses TXBARenegotiations TXBatchRadioLosses TXAttemptClamps TXGrouped TXFinalSTBC TXFinalSGI TXFinalWide TXBAHealthChecks SurveyCycles SurveyBusy SurveyRX SurveyTX SurveyRejected PowerDeferred WoWFallbacks SleepCount ResumeCount TXBatchRound0 TXUnconfirmedRound0 TXFinalNSS1 TXBatchRound1 TXUnconfirmedRound1 TXFinalNSS2 TXBatchRound2 TXUnconfirmedRound2 TXFinalNSS3 TXBatchUpTo4 TXBatchUpTo8 TXBatchUpTo16 TXBatchUpTo32 TXBatchTID0 TXInvalidBATID0 TXBatchTID1 TXInvalidBATID1 TXBatchTID2 TXInvalidBATID2 TXBatchTID3 TXInvalidBATID3 TXBatchTID4 TXInvalidBATID4 TXBatchTID5 TXInvalidBATID5 TXBatchTID6 TXInvalidBATID6 TXBatchTID7 TXInvalidBATID7 TXWrongBATID IRQCST IRQGTT IRQTXTimeouts PowerEntries PowerExits PowerDozes PowerWakes UAPSDTriggers UAPSDEOSP UAPSDTimeouts".split()]
OPTION+=["Ath9kFamily"+k for k in "PeriodicCalibrationRuns PeriodicIQRetries PeriodicIQUpdated PeriodicIQRetained PeriodicIQFaults CalibrationRecoveryAttempts CalibrationRecoveries".split()]
OPTION+=["Ath9kFamily"+k for k in "HTExtendedHolds ANIExpiries TXSparseBA TXLegacyRefills HTBurstReductions UAPSDRestarts RXWindowFrees RXWindowFailures APWaits APReturns".split()]
OPTION+=["Ath9kFamily"+k for k in (
    "TXBARIndependent TXBARConcurrent TXBARBlockedUs TXSeriesTrims TXSeriesCaps "
    "TXSeriesCandidateBytes TXSeriesFullBytes TXChainReductions TXChainFallbacks TXQueueSamples TXQueueMisses "
    "MACClockStalls BBWatchdogs BBPassive TraceCaptures OspreyChecks WoWPHYRestores KiwiAWOWEntries").split()]
GAUGES=["Ath9kFamily"+k for k in
    "KiwiEligible KiwiCLKREQ KiwiAWOW ClockPM WoWPHYSaved OspreyMismatch OspreyMode OspreyRows TXIndividualBAR TXPreserveSeries BBStatus MCIRealtime WaitingForAP RXWindowBytes RXWindowPeakBytes DMAPoolBytes RoamOwner PowerSaveEnabled UAPSDNegotiated PeriodicIQActive CalibrationLastRecoveryDurationMs BTBlockedByASPM BTAntennaDiversity WoWOEM WoWForced UAPSDPaused ResumeLinkMs GTKRekeyOffload WoWUnavailable WoWReasonValid WoWReason WoWTriggers TXBudgetUs TXRetryBudgetUs LoadValid Congested OtherBusyPct DynAckActive DynAckMeanUs DynAckJitterUs DynAckTimeoutUs ANIOFDMLevel ANICCKLevel ANIBeaconRSSI ANIBeaconRSSIValid ThermalMask ThermalRaw PowerCeilingTwiceDb DescriptorCeilingTwiceDb PAPRDActive PAPRDChains MCIActive MCIPriority BTWirePriority".split()]
OPTION += ["Ath9kFamily"+k for k in ("TXAggregateDepthFallbacks", "HTRXReorderGapTimeouts",
    "HTRXReorderOld", "HTRXReorderGaps", "ChannelSwitchCancelled", "ChannelSwitchActions", "LocalRetunes")]
GAUGES += ["Ath9kFamily"+k for k in ("TXConfiguredDepth","TXAggregateDepth","RequestedPowerTwiceDb")]
MCS="Ath9kFamilyTXMCSAttemptsACKs"
TABLES={MCS:"MCS","Ath9kFamilyTXMCSFirst":"primeira","Ath9kFamilyTXMCSRetry":"reenvio"}
def snapshot():
    raw=subprocess.check_output(['/usr/sbin/ioreg','-r','-l','-w','0','-c','Ath9kPCIDevice'],text=True,timeout=10)
    result={}
    for k,v in re.findall(r'"(Ath9k\w+)"\s*=\s*([^\n]+)',raw):
        if k not in FIX+COUNT+OPTION+GAUGES and k not in TABLES:continue
        if k in result:raise ValueError('Mais de uma placa ou campo duplicado')
        result[k]=v.strip().strip('"')
    missing=set(FIX+COUNT+[MCS])-set(result)
    if missing:raise ValueError('Campos ausentes: '+', '.join(sorted(missing)))
    if result['Ath9kStationLink']!='Yes' or result['Ath9kFamilyDMAActive']!='Yes':
        raise ValueError('Estação sem link ou DMA inativo')
    for field,prefix in TABLES.items():
        for item in result.pop(field,'').split(','):
            if not item:continue
            match=re.fullmatch(r'(\d+):(\d+)/(\d+)',item)
            if not match:raise ValueError("MCS inválido")
            idx,n,acks=map(int,match.groups())
            key=prefix+"%02d"%idx
            if idx>=24 or key in result or acks>n:raise ValueError("Contador MCS inválido")
            result[key]=[n,acks]
    from politica_estabilidade import validate_sample
    validate_sample(result, "Ath9kFamily", result["Ath9kDriverVersion"])
    return result
def diff(a,b):
    if any(a[k]!=b[k] for k in FIX): raise ValueError('Mudou a sessão, geração ou o canal')
    delta={}
    for k in COUNT+OPTION:
        if k not in a or k not in b:continue
        d=int(b[k])-int(a[k])
        if d<0:raise ValueError('Contador reiniciado: '+k)
        delta[k]=d
    rates={}
    for k in sorted(set(a)|set(b)):
        if not k.startswith('MCS'):continue
        rates[k]=[y-x for x,y in zip(a.get(k,[0,0]),b.get(k,[0,0]))]
        if min(rates[k])<0 or rates[k][1]>rates[k][0]:raise ValueError('Janela de taxas mudou')
    return delta,rates

def details(a,b):
    report={}
    from politica_estabilidade import format_version
    report["formato_radio"]=format_version(a["Ath9kDriverVersion"])
    for prefix,label in (("primeira","mcs_primeira"),("reenvio","mcs_reenvios")):
        table={}
        for k in sorted(set(a)|set(b)):
            if not k.startswith(prefix):continue
            n,ack=[y-x for x,y in zip(a.get(k,[0,0]),b.get(k,[0,0]))]
            if n<0 or ack<0 or ack>n:raise ValueError("Janela MCS inválida em "+label)
            if n:table["MCS"+k[-2:]]=[n,ack]
        report[label]=table
    for label,data in (("radio_inicio",a),("radio_fim",b)):
        report[label]={k.replace("Ath9kFamily","",1):data[k] for k in GAUGES if k in data}
    return report

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('segundos',type=int,nargs='?',default=60)
    t=ap.parse_args().segundos
    if not 5<=t<=3600:ap.error('Use de 5 a 3600 segundos')
    a=snapshot();start=time.monotonic();stamp=datetime.now(timezone.utc).isoformat()
    print('Coletando por %ds. Use a conexão normalmente ou faça o upload de teste.'%t,file=__import__('sys').stderr)
    prev=a
    while True:
        time.sleep(min(2,max(0,t-time.monotonic()+start)))
        b=snapshot();diff(prev,b);prev=b
        if time.monotonic()-start>=t:break
    dt=time.monotonic()-start
    d,m=diff(a,b)
    print(json.dumps(dict(inicio_utc=stamp,segundos=round(dt,2),sessao={k:a[k] for k in FIX},delta=d,
        mcs_tentativas_acks=m,**details(a,b),mbps_medios_interface={s:round(d['Ath9kStationEthernet'+s+'Bytes']*8/dt/1e6,3) for s in ('TX','RX')}),indent=2))
if __name__=='__main__':
    try:main()
    except (ValueError,AttributeError,OSError,subprocess.SubprocessError) as e:raise SystemExit('Coleta inválida. '+str(e))
