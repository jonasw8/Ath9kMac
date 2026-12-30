#!/usr/bin/env python3
"""Capture AR9287 counters and compare two endpoints of one traffic test."""
import argparse
import datetime
import json
import math
import os
from pathlib import Path
import platform
import plistlib
import re
import subprocess
import sys
import tempfile
import time

FORMAT = 'Ath9kTXPerformance/1'
COUNTERS = set('''Ath9kStationTXSubmitted Ath9kStationTXCompleted Ath9kStationTXACKed
Ath9kStationTXFailed Ath9kStationTXTimeouts Ath9kStationTXBatches Ath9kStationTXBatchFrames
Ath9kStationTXRetryEstimate Ath9kStationEthernetRX Ath9kStationEthernetTX
Ath9kStationEthernetRXBytes Ath9kStationEthernetTXBytes Ath9kStationRateProbes
Ath9kStationRateProbeACKs Ath9kStationFallbackACKs Ath9kTXStatusCompletions
Ath9kTXStatusRetryEstimate Ath9kTXCompletionTimerCalls Ath9kTXCompletionTimerArms
Ath9kTXCompletionTimerFailures Ath9kTXCompletionTimerNoProgress Ath9kTXCompletionTimerIgnored
Ath9kTXCompletionTimerTotalUs Ath9kTXObservedBatches Ath9kTXBatchObservedTotalUs
Ath9kTXFIFOUnderrunCompletions Ath9kTXFIFOUnderruns
Ath9kTXDataUnderruns Ath9kTXDelimiterUnderruns Ath9kTXFIFOPrograms
Ath9kTXFIFOTriggerAdjustments Ath9kTXFIFOTriggerAtLimit Ath9kTXFIFOFailures
Ath9kHTTXAggregates Ath9kHTTXSubframes Ath9kHTTXPartialBA Ath9kHTTXMissingBA
Ath9kHTTXRetried Ath9kHTTXWrongTID Ath9kHTTXNoBATIDIgnored Ath9kHTTXFeedbackDiscarded
Ath9kHTTXInvalidFinalSeries Ath9kHTRXAggregates Ath9kHTRXSubframes Ath9kHTRateProbes
Ath9kHTRateProbeACKs Ath9kHTBARequests Ath9kHTBAResponses Ath9kHTBADeclines
Ath9kHTReorderBuffered Ath9kHTReorderReleased Ath9kHTReorderDuplicates
Ath9kHTReorderOld Ath9kHTReorderTimeouts Ath9kHTReorderGaps Ath9kHTReorderDiscarded
Ath9kPassiveRXDescriptorsConsumed Ath9kPassiveRXFIFOOverruns Ath9kPassiveRXCRCErrors
Ath9kWorkServiceCalls Ath9kWorkServiceTotalUs Ath9kWorkCCMPEncryptCalls
Ath9kWorkCCMPEncryptTotalUs Ath9kWorkCCMPDecryptCalls Ath9kWorkCCMPDecryptTotalUs'''.split())
COUNTER_PATTERNS = [re.compile(p) for p in (
    r'Ath9k(?:StationTX|TXStatus)FinalSeries[0-3]',
    r'Ath9kTXCompletion(?:MPDUs|Statuses)(?:Direct|RXIRQ|RXTimer|TXTimer)',
    r'Ath9kTXMCS(?:[0-9]|1[0-5])(?:Attempts|ACKs|Bytes|FailedPackets|TransportErrors|FinalMPDUs)',
    r'Ath9kTX(?:Data|EAPOL|Management)(?:Rate[0-9]+|Size(?:Small|Medium|Large))(?:Attempts|ACKs|AttemptFailures|Bytes|FailedPackets|TransportErrors)',
    r'Ath9kFrontendRX(?:Offered|Queued|Submitted|SubmittedBytes|StateDrops|AllocationErrors|CopyErrors|Flushes|QueueMismatch|InputErrors|Rejected|HeaderErrors|InterfaceErrors|BSDPackets|BSDBytes|BSDTXPackets|BSDDropped|BSDNoProtocol)')]
GAUGES = set('''Ath9kStationDataRateKbps Ath9kStationControlRateKbps
Ath9kStationLastPrimaryRateRaw Ath9kStationLastFinalRateRaw Ath9kTXDataLastFinalRateRaw
Ath9kTXDataFinalRateValid Ath9kTXFIFOProgrammed Ath9kTXFIFOTriggerLevel
Ath9kTXFIFOTriggerBytes Ath9kTXFIFOTriggerPendingIncrements Ath9kTXFIFOConfigRaw
Ath9kTXFIFOLastUnderrunStatus Ath9kStationTXLastBatchElapsedMs Ath9kStationTXMaxBatchElapsedMs
Ath9kStationTXBatchHighWater Ath9kStationTXQueueHighWater Ath9kHTShortGI
Ath9kHTTXBAActive Ath9kFrontendRXBSDStatsValid Ath9kFrontendRXBSDIfIndex
Ath9kDiagnosticPublishedAtMs Ath9kPassiveRXElapsedMs Ath9kTXCompletionTimerAttached
Ath9kTXCompletionTimerArmed Ath9kTXCompletionTimerMaxUs Ath9kTXCompletionTimerMaxLatenessMs
Ath9kTXBatchObservedMaxUs'''.split())
GAUGES.add('Ath9kHTTXLastCompletionImageRead')
EPOCH = ('Ath9kDiagnosticResetGeneration', 'Ath9kDiagnosticRXStartedMs')
CONFIG = ('Ath9kAR9287DiagnosticChannel', 'Ath9kStationCountry',
          'Ath9kStationPowerRequestedTwiceDb', 'Ath9kStationRegulatoryEIRPTwiceDb',
          'Ath9kStationAppliedPowerLimitTwiceDb', 'Ath9kStationPowerCfgCTL',
          'Ath9kStationBSSID', 'Ath9kEEPROMMACAddress', 'Ath9kHT20Requested', 'Ath9kHT20Active',
          'Ath9kFrontendRXBSDIfIndex', 'Ath9kTXCompletionPollMs')
EVENTS = ('Ath9kStationLinkUps', 'Ath9kStationWPA2Authorizations',
          'Ath9kRXDMARuntimeRecoveryRequests', 'Ath9kRXDMAResetAttempts',
          'Ath9kRXDMAResetRestarts')


FAMILY_EPOCH = ('Ath9kDiagnosticResetGeneration', 'Ath9kFamilyAssociationSerial',
                'Ath9kFamilyChannel', 'Ath9kFamilyProgrammedWidthMHz', 'Ath9kFamilyDMAActive')
FAMILY_EVENTS = tuple('Ath9kFamily'+s for s in
                      'TXRecoveries DMARecoveries IRQFaults TXTimeouts TXTransportErrors RXStatusInvalidRecords TXStatusInvalidRecords'.split())
GAUGES.update(FAMILY_EPOCH + FAMILY_EVENTS + ('Ath9kFamilyTXMCSAttemptsACKs','Ath9kFamilyTXAverageAggregateBytes'))
COUNTERS.update('Ath9kFamily'+s for s in
    'TXCompleted TXUnderruns TXNoACKs TXAggregates TXAggregateMPDUs TXAggregateRetries TXRetryAggregateMPDUs TXPartialBA TXMissingBA TXAggregateDrops HTStreamFallbacks HTProbes HTProbeACKs TXProbeSkips RXDescriptors RXCRC RXDMAAssembled RXBudgetHits RXTimeBudgetHits'.split())


GAUGES.update('Ath9kFamilyMCS'+v for v in ('20Long','20Short','40Long','40Short'))

def counter(key):
    return key in COUNTERS or any(p.fullmatch(key) for p in COUNTER_PATTERNS)


def selected(key):
    # Whitelist only. Never serialize SSID, PMK, passphrase or arbitrary plist properties.
    return (counter(key) or key in GAUGES or key in EPOCH + CONFIG + EVENTS or
            re.fullmatch(r'Ath9kHTTXLastCompletion(?:Status[0-9]|Slot|PlanUsed|ResetGeneration)', key) or
            re.fullmatch(r'Ath9kStationPower(?:MCS|Rate|CTLLimit)[0-9]+TwiceDb', key) or
            re.fullmatch(r'Ath9kTX(?:MCS[0-9]+|DataRate[0-9]+)Probability1024', key))


def nodes(roots):
    for node in roots:
        if isinstance(node, dict):
            yield node
            yield from nodes(node.get('IORegistryEntryChildren', []))


def project_registry(raw):
    roots = plistlib.loads(raw)
    drivers = [n for n in nodes(roots) if 'Ath9kDriverVersion' in n]
    if len(drivers) != 1:
        raise ValueError('É necessário exatamente um serviço Ath9k carregado para esta coleta.')
    driver = drivers[0]
    if driver.get('Ath9kStationLink') is not True:
        raise ValueError('Aguarde o link associado antes de capturar os contadores.')
    metrics = {k: v for k, v in driver.items() if selected(k)}
    frontends = [n for n in nodes([driver]) if 'Ath9kFrontendRXSubmitted' in n]
    if len(frontends) > 1:
        raise ValueError('Mais de um frontend para o mesmo adaptador.')
    if frontends:
        metrics.update({k: v for k, v in frontends[0].items() if selected(k)})
    family = driver.get('Ath9kRadioBackend') == 'linux-hardware-station'
    if family and not driver.get('Ath9kFamilyDMAActive'):
        raise ValueError('DMA da estação inativo.')
    required = (FAMILY_EPOCH + FAMILY_EVENTS + ('Ath9kFamilyTXCompleted',) if family else
                EPOCH + ('Ath9kStationTXCompleted', 'Ath9kTXFIFOUnderrunCompletions'))
    for key in required:
        if key not in metrics:
            raise ValueError('Métrica obrigatória ausente — '+key+'.')
    if 'IORegistryEntryID' not in driver:
        raise ValueError('IORegistryEntryID ausente; não é possível identificar a sessão.')
    return driver['IORegistryEntryID'], driver['Ath9kDriverVersion'], metrics


def project_text(text):
    # Read only properties of the matching service. Never merge a child or
    # a second adapter, and never copy the complete IORegistry to disk.
    entries = re.findall(r'<class Ath9kPCIDevice, id (0x[0-9a-fA-F]+),', text)
    if len(entries) != 1:
        raise ValueError('Esperado um único serviço Ath9kPCIDevice.')
    props = {'IORegistryEntryID':int(entries[0],16)}
    inside = False
    for line in text.splitlines():
        if '<class Ath9kPCIDevice, id ' in line:
            inside = True
            continue
        if not inside:
            continue
        if '<class ' in line and '+-o ' in line:
            break
        match = re.fullmatch(r'[ |]*"(Ath9k\w+)"\s*=\s*(Yes|No|\d+|"[^"]*")\s*',line)
        if not match:
            continue
        key,value = match.groups()
        if key not in ('Ath9kDriverVersion','Ath9kStationLink','Ath9kRadioBackend') and not selected(key):
            continue
        if key in props:
            raise ValueError('Métrica duplicada — '+key)
        props[key] = (value == 'Yes' if value in ('Yes','No') else
                      value[1:-1] if value.startswith('"') else int(value))
    return project_registry(plistlib.dumps([props]))


def capture():
    if platform.system() != 'Darwin':
        raise ValueError('A captura deve ser executada no Mac com a kext carregada.')
    args = ['/usr/sbin/ioreg', '-l', '-r', '-c', 'Ath9kPCIDevice']
    data = subprocess.run(args + ['-a'], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=15)
    if data.returncode or not data.stdout.strip():
        text = subprocess.run(args + ['-w', '0'], check=True, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, timeout=15, text=True).stdout
        entry, version, metrics = project_text(text)
    else:
        entry, version, metrics = project_registry(data.stdout)
    boot = subprocess.run(['/usr/sbin/sysctl', '-n', 'kern.boottime'], check=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=5).stdout.decode().strip()
    if not boot:
        raise ValueError('Não foi possível identificar a inicialização do sistema.')
    return dict(format=FORMAT, host=platform.node(), boot=boot, service_id=entry,
                version=version, monotonic_ns=time.monotonic_ns(),
                captured_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(), metrics=metrics)


def read_snapshot(path):
    data = json.loads(path.read_text())
    if not isinstance(data, dict) or data.get('format') != FORMAT or not isinstance(data.get('metrics'), dict):
        raise ValueError('Arquivo de captura inválido.')
    if type(data.get('monotonic_ns')) is not int or data['monotonic_ns'] <= 0:
        raise ValueError('Relógio da captura inválido.')
    for k, v in data['metrics'].items():
        if counter(k) and (type(v) is not int or v < 0):
            raise ValueError(f'Contador inválido: {k}.')
    return data


def compare(before, after):
    for key in ('format', 'host', 'boot', 'service_id', 'version'):
        if key not in before or before[key] != after.get(key):
            raise ValueError(f'Capturas de sessões diferentes ({key}); refaça o par.')
    b, a = before['metrics'], after['metrics']
    family = 'Ath9kFamilyTXCompleted' in b
    epoch = FAMILY_EPOCH + FAMILY_EVENTS if family else EPOCH
    for key in epoch + CONFIG + EVENTS:
        if (key in epoch and key not in b) or b.get(key) != a.get(key):
            raise ValueError(f'Houve reset, reconexão ou mudança de configuração ({key}); refaça o par.')
    elapsed = (after['monotonic_ns'] - before['monotonic_ns']) / 1e9
    if not math.isfinite(elapsed) or elapsed <= 0:
        raise ValueError('A captura final deve ser posterior à inicial.')
    delta, missing = {}, []
    for key in sorted(set(b) | set(a)):
        if not counter(key):
            continue
        if key not in b or key not in a:
            missing.append(key)  # Never pretend that a missing endpoint was zero.
        elif type(b[key]) is not int or type(a[key]) is not int or min(a[key], b[key]) < 0:
            raise ValueError(f'Contador inválido: {key}.')
        elif a[key] < b[key]:
            raise ValueError(f'Contador regrediu ({key}); provável reset, refaça o par.')
        else:
            delta[key] = a[key] - b[key]
    def ratio(numerator, denominator):
        n, d = delta.get(numerator), delta.get(denominator)
        return round(n / d, 6) if n is not None and d else None
    summary = dict(
        tx_mbps=round(delta['Ath9kStationEthernetTXBytes'] * 8 / elapsed / 1e6, 4)
        if 'Ath9kStationEthernetTXBytes' in delta else None,
        rx_mbps=round(delta['Ath9kStationEthernetRXBytes'] * 8 / elapsed / 1e6, 4)
        if 'Ath9kStationEthernetRXBytes' in delta else None,
        tx_mpdu_per_aggregate=ratio('Ath9kHTTXSubframes', 'Ath9kHTTXAggregates'),
        rx_mpdu_per_aggregate=ratio('Ath9kHTRXSubframes', 'Ath9kHTRXAggregates'),
        partial_ba_fraction=ratio('Ath9kHTTXPartialBA', 'Ath9kHTTXAggregates'),
        missing_ba_fraction=ratio('Ath9kHTTXMissingBA', 'Ath9kHTTXAggregates'),
        tx_underrun_fraction=ratio('Ath9kTXFIFOUnderrunCompletions', 'Ath9kTXStatusCompletions'),
        tx_submit_to_harvest_mean_us=ratio('Ath9kTXBatchObservedTotalUs', 'Ath9kTXObservedBatches'),
        tx_fast_timer_mpdu_fraction=ratio('Ath9kTXCompletionMPDUsTXTimer', 'Ath9kStationTXCompleted'))
    if family:
        summary.update(tx_mpdu_per_aggregate=ratio('Ath9kFamilyTXAggregateMPDUs','Ath9kFamilyTXAggregates'),
                       partial_ba_fraction=ratio('Ath9kFamilyTXPartialBA','Ath9kFamilyTXAggregates'),
                       missing_ba_fraction=ratio('Ath9kFamilyTXMissingBA','Ath9kFamilyTXAggregates'),
                       no_ack_fraction=ratio('Ath9kFamilyTXNoACKs','Ath9kFamilyTXCompleted'))
    return dict(format='Ath9kTXPerformanceDelta/1', version=after['version'],
                elapsed_seconds=round(elapsed, 6), summary=summary,
                delta=delta, missing_endpoints=missing,
                gauges_after={k: v for k, v in a.items() if not counter(k)},
                note='A janela inclui todo o tráfego da interface. NoACK pode incluir novas tentativas.' if family else 'Médias incluem todo o intervalo entre capturas; não substituem o resultado do iperf3. '
                     'FinalSeries/RetryEstimate de StationTX pesam MPDUs; TXStatus conta uma conclusão por agregado ou quadro isolado. '
                     'PartialBA inclui MissingBA. Falhas TX podem incluir retransmissões do mesmo MPDU.')


def write_snapshot(path, data):
    fd, temporary = tempfile.mkstemp(prefix='.ath9k-performance-', dir=path.parent)
    try:
        with os.fdopen(fd, 'w') as stream:
            json.dump(data, stream, indent=2, sort_keys=True)
            stream.write('\n')
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    snap = commands.add_parser('capture', help='Gravar contadores atuais, sem sudo.')
    snap.add_argument('output', type=Path)
    diff = commands.add_parser('compare', help='Calcular deltas de um único teste, em JSON.')
    diff.add_argument('before', type=Path)
    diff.add_argument('after', type=Path)
    args = parser.parse_args()
    try:
        if args.command == 'capture':
            write_snapshot(args.output, capture())
            print(f'Captura salva: {args.output}')
        else:
            print(json.dumps(compare(read_snapshot(args.before), read_snapshot(args.after)), indent=2, sort_keys=True))
    except (ValueError, OSError, subprocess.SubprocessError, plistlib.InvalidFileException) as error:
        parser.exit(1, f'Erro na coleta: {error}\n')


if __name__ == '__main__':
    main()
