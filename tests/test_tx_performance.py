import copy
import importlib.util
import json
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile

script = Path(__file__).resolve().parent.parent / 'scripts/tx-performance.py'
spec = importlib.util.spec_from_file_location('tx_performance', script)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
driver = dict(IORegistryEntryID=981, Ath9kDriverVersion='0.0.62', Ath9kStationLink=True,
              Ath9kDiagnosticResetGeneration=1, Ath9kDiagnosticRXStartedMs=1000,
              Ath9kStationTXCompleted=10, Ath9kTXFIFOUnderrunCompletions=0,
              Ath9kStationEthernetTXBytes=100, Ath9kStationEthernetRXBytes=200,
              Ath9kTXStatusCompletions=5, Ath9kHTTXAggregates=2, Ath9kHTTXSubframes=4,
              Ath9kHTTXPartialBA=1, Ath9kHTTXMissingBA=0,
              Ath9kStationLinkUps=1, Ath9kStationWPA2Authorizations=1,
              Ath9kTXMCS7Probability1024=800, Ath9kTXFIFOTriggerLevel=8,
              Ath9kHT20Active=True, Ath9kStationPowerRequestedTwiceDb=20,
              Ath9kHTTXWrongTID=1, Ath9kHTTXNoBATIDIgnored=2,
              Ath9kHTTXLastCompletionStatus9=0x70000001,
              Ath9kTXCompletionPollMs=1, Ath9kTXObservedBatches=5,
              Ath9kTXBatchObservedTotalUs=10000, Ath9kTXCompletionMPDUsTXTimer=2,
              Ath9kStationPSK='NEVER-COPY-THIS', Ath9kStationSSID='PRIVATE',
              IORegistryEntryChildren=[dict(Ath9kFrontendRXSubmitted=10,
                                           Ath9kFrontendRXBSDStatsValid=True)])
entry, version, metrics = m.project_registry(plistlib.dumps([driver]))
assert entry == 981 and version == '0.0.62' and metrics['Ath9kFrontendRXSubmitted'] == 10
assert 'Ath9kStationPSK' not in metrics and 'Ath9kStationSSID' not in metrics
before = dict(format=m.FORMAT, host='mac', boot='boot-1', service_id=entry,
              version=version, monotonic_ns=1_000_000_000, metrics=metrics)
after = copy.deepcopy(before)
after['monotonic_ns'] += 10_000_000_000
a = after['metrics']
a.update(Ath9kStationTXCompleted=30, Ath9kTXStatusCompletions=10,
         Ath9kStationEthernetTXBytes=1_000_100, Ath9kStationEthernetRXBytes=2_000_200,
         Ath9kHTTXAggregates=4, Ath9kHTTXSubframes=10,
         Ath9kHTTXPartialBA=2, Ath9kHTTXMissingBA=1,
         Ath9kTXFIFOUnderrunCompletions=1, Ath9kTXFIFOTriggerLevel=9,
         Ath9kTXMCS7Probability1024=850, Ath9kTXMCS15Attempts=5,
         Ath9kHTTXWrongTID=2, Ath9kHTTXNoBATIDIgnored=4,
         Ath9kTXObservedBatches=10, Ath9kTXBatchObservedTotalUs=35000,
         Ath9kTXCompletionMPDUsTXTimer=12)
result = m.compare(before, after)
assert result['summary']['tx_mbps'] == .8 and result['summary']['rx_mbps'] == 1.6
assert result['summary']['tx_mpdu_per_aggregate'] == 3
assert result['summary']['partial_ba_fraction'] == .5 and result['summary']['missing_ba_fraction'] == .5
assert result['summary']['tx_underrun_fraction'] == .2
assert result['summary']['tx_submit_to_harvest_mean_us']==5000
assert result['summary']['tx_fast_timer_mpdu_fraction']==.5
assert result['missing_endpoints'] == ['Ath9kTXMCS15Attempts']
assert 'Ath9kTXMCS7Probability1024' not in result['delta']
assert result['gauges_after']['Ath9kTXFIFOTriggerLevel'] == 9
assert result['delta']['Ath9kHTTXWrongTID']==1 and result['delta']['Ath9kHTTXNoBATIDIgnored']==2
assert 'Ath9kHTTXLastCompletionStatus9' not in result['delta']
assert result['gauges_after']['Ath9kHTTXLastCompletionStatus9']==0x70000001
for field, value in [('boot', 'boot-2'), ('service_id', 982), ('version', '0.0.63'),
                     ('monotonic_ns', before['monotonic_ns'])]:
    changed = copy.deepcopy(after); changed[field] = value
    try:
        m.compare(before, changed)
    except ValueError:
        continue
    raise AssertionError(f'mismatched {field} accepted')
for key in ('Ath9kDiagnosticResetGeneration', 'Ath9kStationLinkUps',
            'Ath9kStationWPA2Authorizations', 'Ath9kStationPowerRequestedTwiceDb', 'Ath9kHT20Active',
            'Ath9kTXCompletionPollMs'):
    changed = copy.deepcopy(after); changed['metrics'][key] += 1
    try:
        m.compare(before, changed)
    except ValueError:
        continue
    raise AssertionError(f'changed {key} accepted')
changed = copy.deepcopy(after); changed['metrics']['Ath9kStationTXCompleted'] = 1
try:
    m.compare(before, changed)
except ValueError:
    pass
else:
    raise AssertionError('counter rollback accepted')
idle = m.compare(before, dict(before, monotonic_ns=2_000_000_000))
assert idle['summary']['tx_mpdu_per_aggregate'] is None
for modified in ([driver, driver], [dict(driver, Ath9kStationLink=False)],
                 [{k: v for k, v in driver.items() if k != 'Ath9kDiagnosticResetGeneration'}]):
    try:
        m.project_registry(plistlib.dumps(modified))
    except ValueError:
        continue
    raise AssertionError('ambiguous/stopped/old driver accepted')
with tempfile.TemporaryDirectory() as directory:
    paths = [Path(directory) / name for name in ('before.json', 'after.json')]
    for path, data in zip(paths, (before, after)):
        m.write_snapshot(path, data)
        assert path.stat().st_mode & 0o777 == 0o600
    run = subprocess.run([sys.executable, str(script), 'compare', *map(str, paths)],
                         capture_output=True, text=True, check=True)
    assert json.loads(run.stdout) == result and not run.stderr
print('TX performance deltas: measured interval, aggregation/BA/underrun units, gauge exclusion, missing endpoints, reset/reconnect rejection, credential whitelist and CLI passed')
shared=dict(IORegistryEntryID=11,Ath9kDriverVersion='1.0.0b7',Ath9kStationLink=True,
            Ath9kRadioBackend='linux-hardware-station',Ath9kFamilyTXCompleted=123,
            Ath9kFamilyTXAggregateMPDUs=8,Ath9kFamilyTXAggregates=2,Ath9kFamilyTXNoACKs=1,
            Ath9kFamilyTXMCSAttemptsACKs='7:3/2',Ath9kStationSSID='NEVER-EXPORT')
shared.update({k:0 for k in m.FAMILY_EVENTS+m.FAMILY_EPOCH})
shared.update(Ath9kFamilyDMAActive=True,Ath9kFamilyAssociationSerial=7,Ath9kFamilyChannel=1,
              Ath9kDiagnosticResetGeneration=4,Ath9kFamilyProgrammedWidthMHz=20)
entry,v,stats=m.project_registry(plistlib.dumps([shared]))
assert 'Ath9kStationSSID' not in stats and 'Ath9kFamilyTXMCSAttemptsACKs' in stats
b=dict(before,metrics=stats,service_id=entry,version=v)
a=copy.deepcopy(b);a['monotonic_ns']+=10**9
a['metrics'].update(Ath9kFamilyTXAggregates=4,Ath9kFamilyTXAggregateMPDUs=32,
                    Ath9kFamilyTXCompleted=155,Ath9kFamilyTXNoACKs=5)
summary=m.compare(b,a)['summary']
assert summary['tx_mpdu_per_aggregate']==12 and summary['no_ack_fraction']==.125
for key in m.FAMILY_EPOCH+m.FAMILY_EVENTS:
    bad=copy.deepcopy(a);bad['metrics'][key]+=1
    try:m.compare(b,bad)
    except ValueError:pass
    else:raise AssertionError(key)
print('Shared HAL performance and session invariants passed')
text='+-o Ath9kPCIDevice  <class Ath9kPCIDevice, id 0xb, registered>\n'
for key,value in shared.items():
    token=('Yes' if value else 'No') if type(value) is bool else json.dumps(value)
    text+='  |   "'+key+'" = '+token+'\n'
assert m.project_text(text)==(entry,v,stats)
try:m.project_text(text+text)
except ValueError:pass
else:raise AssertionError('ambiguous IORegistry')
print('IORegistry text fallback passed')
