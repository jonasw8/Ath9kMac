"""Check the macOS validation harness using synthetic IORegistry snapshots only."""
import subprocess,tempfile,os
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    folder=Path(tmp)
    def tool(name,text):
        p=folder/name
        p.write_text('#!/bin/sh\nset -eu\n'+text+'\n')
        p.chmod(0o700)
    source=(root/'scripts/validate-hardware.sh').read_text().replace('PATH=/usr/bin:', 'PATH="$FIXTURE":/usr/bin:')
    source=source.replace('root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)','root="$PROJECT"')
    tool('validate',source)
    tool('legacy',(root/'scripts/collect-legacy-dma.sh').read_text().replace('PATH=/usr/bin:', 'PATH="$FIXTURE":/usr/bin:'))
    tool('uname','echo Darwin')
    tool('ipconfig','echo 192.0.2.4')
    tool('route','echo "interface: $ROUTE"')
    tool('curl','echo "192.0.2.4 200"')
    tool('date','cat "$FIXTURE/time"')
    tool('sleep','echo $(( $(cat "$FIXTURE/time") + 2 )) > "$FIXTURE/time"')
    tool('ioreg',r"""
case "$*" in *Ath9kEthernetController*) echo '  | "BSD Name" = "en7"';exit 0;; esac
t=$(cat "$FIXTURE/time")
if [ "$SCENARIO" = missing ]; then exit 0; fi
calstage=complete
refresh=1
if [ "$SCENARIO" = no-refresh ]; then refresh=0; fi
if [ "$SCENARIO" = iq-pending ]; then calstage=iq; fi
reset=0;recovery=0;association=1
if [ "$t" -gt 0 ]; then
    case "$SCENARIO" in reset) reset=1;; recovery) recovery=1;; reconnect) association=2;; esac
fi
ceiling=20;descriptor=20
requested=20;configured=1;active=1
if [ "$t" -gt 0 ]; then
    case "$SCENARIO" in
        requested) requested=10;;
        depth) active=2;;
        bad-depth) configured=3;;
        missing-depth) configured=;;
        invalid-request) requested=64;;
        duplicate) echo '  | "Ath9kFamilyRequestedPowerTwiceDb" = 20';;
    esac
fi
if [ "$SCENARIO" = over-limit ] && [ "$t" -gt 0 ]; then ceiling=10; fi
if [ "$SCENARIO" = prohibited ]; then ceiling=0;descriptor=0;fi
invalid=0
if [ "$SCENARIO" = rx-invalid ] && [ "$t" -gt 0 ]; then invalid=1; fi
link=Yes;reason='';phase=connected;off=0;dfs=No;chip='AR9287';channel=1
if [ "$SCENARIO" = dfs ] || [ "$SCENARIO" = dfs-stop ]; then dfs=Yes;chip=AR9300;channel=100;fi
if [ "$t" -gt 0 ] && [ "$SCENARIO" = dfs-stop ];then off=1;link=No;dfs=No;phase=error;reason=family-dfs-beacon-lost;fi
ready=$link; deferred=No; stopped=No; mask=4
case "$SCENARIO" in
    ar9287-link|false-iq)
        ready=No; deferred=Yes; mask=0; calstage=iq-pending
        if [ "$t" -gt 2 ]; then calstage=iq-stopped; stopped=Yes; fi
        if [ "$SCENARIO" = false-iq ]; then mask=4; fi;;
esac
cat <<EOF
  | "Ath9kDriverVersion" = "1.0.0"
  | "Ath9kRadioBackend" = "linux-hardware-station"
  | "Ath9kChipset" = "$chip"
  | "Ath9kAR9287SharedHALActive" = Yes
  | "Ath9kStationLink" = $link
  | "Ath9kFamilyDMAActive" = $link
  | "Ath9kFamilyBuffersRetained" = No
  | "Ath9kFamilyCalibrationReady" = $ready
  | "Ath9kFamilyStationReady" = $link
  | "Ath9kFamilyRequestedPowerTwiceDb" = $requested
  | "Ath9kFamilyTXConfiguredDepth" = $configured
  | "Ath9kFamilyTXAggregateDepth" = $active
  | "Ath9kFamilyPowerCeilingTwiceDb" = $ceiling
  | "Ath9kFamilyDescriptorCeilingTwiceDb" = $descriptor
  | "Ath9kFamilyJoinPowerRetries" = 1
  | "Ath9kFamilyTXLegacySingleBatch" = Yes
  | "Ath9kFamilyTXLegacyFallbackGeneration" = 7
  | "Ath9kFamilyTXStallLinked" = Yes
  | "Ath9kFamilyTXStallChains" = 2
  | "Ath9kFamilyTXStallFinalDone" = Yes
  | "Ath9kFamilyTXStallMembers" = 4
  | "Ath9kFamilyTXStallPosition" = "tail"
  | "Ath9kFamilyTXAMPDUDisabled" = Yes
  | "Ath9kFamilyTXExtraRecoveryAttempts" = 1
  | "Ath9kFamilyTXStallPrivate" = "private-test-field"
  | "Ath9kFamilyInitialCalIQDeferred" = $deferred
  | "Ath9kFamilyInitialCalIQStopped" = $stopped
  | "Ath9kFamilyInitialCalValidMask" = $mask
  | "Ath9kFamilyInitialCalStage" = "$calstage"
  | "Ath9kFamilyInitialCalRXSeen" = Yes
  | "Ath9kFamilyInitialCalNFSamples" = 5
  | "Ath9kFamilyInitialCalNFRefreshes" = $refresh
  | "Ath9kFamilyInitialCalTriggerAGC" = 822560
  | "Ath9kFamilyInitialCalRXMask" = 3
  | "Ath9kFamilyInitialCalCalMask" = 3
  | "Ath9kFamilyInitialCalTimeouts" = 1
  | "Ath9kFamilyInitialCalFirstTimeoutTiming" = 76652544
  | "Ath9kFamilyInitialCalIQOFDM" = 9
  | "Ath9kFamilyInitialCalTiming4" = 76587008
  | "Ath9kFamilyInitialCalPrivate" = "private-test-field"
  | "Ath9kIntegratedINIIQSnapshotAGC" = 822560
  | "Ath9kIntegratedINIIQSnapshotPrivate" = "private-test-field"
  | "Ath9kFamilyLastCalibrationErrno" = 0
  | "Ath9kDMABusMasterEnabled" = $link
  | "Ath9kControlPhase" = "$phase"
  | "Ath9kControlLastError" = "$reason"
  | "Ath9kFamilyChannel" = $channel
  | "Ath9kStationEthernetTXBytes" = $((t+2))
  | "Ath9kStationEthernetRXBytes" = $((t+3))
  | "Ath9kDFSClientEnabled" = Yes
  | "Ath9kDFSClientActive" = $dfs
  | "Ath9kDFSClientPowerTwiceDb" = 20
  | "Ath9kFamilyProgrammedWidthMHz" = 20
  | "Ath9kDFSClientStops" = $off
  | "Ath9kDiagnosticResetGeneration" = $reset
  | "Ath9kFamilyTXRecoveries" = $recovery
  | "Ath9kFamilyAssociationSerial" = $association
  | "Ath9kFamilyCalibrationRecoveryAttempts" = 0
  | "Ath9kFamilyCalibrationRecoveries" = 0
  | "Ath9kFamilyDMARecoveries" = 0
  | "Ath9kFamilyIRQFaults" = 0
  | "Ath9kFamilyTXTransportErrors" = 0
  | "Ath9kFamilyTXTimeouts" = 0
  | "Ath9kFamilyTXStatusInvalidRecords" = 0
  | "Ath9kFamilyRXStatusInvalidRecords" = $invalid
  | "Ath9kFamilyRXStatusDeferred" = 1
  | "Ath9kFamilyTXStatusFault" = "unprogrammed-final-series"
  | "Ath9kFamilyTXStatusFaultSeriesMask" = 1
  | "Ath9kFamilyTXStatusFaultRecordDone" = 6291457
  | "Ath9kFamilyTXStatusFaultPrivate" = "private-test-field"
  | "Ath9kStationSSID" = "private-test-network"
EOF
""")
    for mode,iface in [('ar9287','en7'),('ar9287-link','en7'),('dfs','en7'),('dfs-stop','en7'),('ar9287','en0')]:
        (folder/'time').write_text('0\n')
        r=subprocess.run(['/bin/sh',str(folder/'validate'),mode,'5'],capture_output=True,
            env={'FIXTURE':tmp,'PROJECT':str(root),'ROUTE':iface,'SCENARIO':mode})
        assert (r.returncode==0)==(iface=='en7'),(mode,r.stdout,r.stderr)
        assert b'private-test-network' not in r.stdout+r.stderr
    (folder/'time').write_text('0\n')
    env={'FIXTURE':tmp,'PROJECT':str(root),'ROUTE':'en7','SCENARIO':'rx-invalid'}
    r=subprocess.run(['/bin/sh',str(folder/'validate'),'ar9287','5'],capture_output=True,env=env)
    assert r.returncode!=0 and b'Contadores de falha' in r.stderr,(r.stdout,r.stderr)
    r=subprocess.run(['/bin/sh',str(folder/'legacy')],capture_output=True,env=env)
    assert r.returncode==0 and b'private-test' not in r.stdout+r.stderr
    assert b'"Ath9kIntegratedINIIQSnapshotAGC"' in r.stdout
    for key in ('TXLegacySingleBatch','TXLegacyFallbackGeneration','TXStallLinked','TXStallChains','TXStallFinalDone',
                'TXStallMembers','TXStallPosition','TXAMPDUDisabled','TXExtraRecoveryAttempts','StationReady','InitialCalIQDeferred','InitialCalIQStopped','InitialCalNFRefreshes','InitialCalTriggerAGC','InitialCalRXMask','InitialCalCalMask',
                'InitialCalTimeouts','InitialCalFirstTimeoutTiming','InitialCalIQOFDM','InitialCalStage','InitialCalNFSamples','InitialCalRXSeen','InitialCalTiming4','LastCalibrationErrno',
                'RXStatusDeferred','TXStatusFault','TXStatusFaultSeriesMask','TXStatusFaultRecordDone'):
        assert ('"Ath9kFamily'+key+'"').encode() in r.stdout
    assert b'"Ath9kFamilyJoinPowerRetries"' in r.stdout
    for case,reason in (("over-limit",b"Descritor TX acima"),("prohibited",b"Teto do HAL"),
                        ("requested",b"Teto do HAL"),("depth",b"TXAggregateDepth"),
                        ("bad-depth",b"TXConfiguredDepth"),("missing-depth",b"TXConfiguredDepth"),
                        ("invalid-request",b"RequestedPowerTwiceDb"),("duplicate",b"duplicada")):
        (folder/'time').write_text('0\n')
        env['SCENARIO']=case
        r=subprocess.run(['/bin/sh',str(folder/'validate'),'ar9287','5'],capture_output=True,env=env)
        assert r.returncode!=0 and reason in r.stderr,(case,r.stdout,r.stderr)
    for case in ('reset','recovery','reconnect'):
        (folder/'time').write_text('0\n')
        env['SCENARIO']=case
        r=subprocess.run(['/bin/sh',str(folder/'validate'),'ar9287-link','5'],capture_output=True,env=env)
        assert r.returncode!=0 and b'Contadores de falha' in r.stderr,(case,r.stdout,r.stderr)
    env['SCENARIO']='no-refresh' 
    r=subprocess.run(['/bin/sh',str(folder/'validate'),'ar9287','5'],capture_output=True,env=env)
    assert r.returncode!=0 and b'NF' in r.stderr
    env['SCENARIO']='iq-pending'
    r=subprocess.run(['/bin/sh',str(folder/'validate'),'ar9287','5'],capture_output=True,env=env)
    assert r.returncode!=0 and b'FamilyInitialCalStage' in r.stderr
    for scenario,mode in [('ar9287-link','ar9287'),('false-iq','ar9287-link')]:
        env['SCENARIO']=scenario
        r=subprocess.run(['/bin/sh',str(folder/'validate'),mode,'5'],capture_output=True,env=env)
        assert r.returncode!=0 and b'Family' in r.stderr,(scenario,r.stdout,r.stderr)
    env['SCENARIO']='missing'
    r=subprocess.run(['/bin/sh',str(folder/'legacy')],capture_output=True,env=env)
    assert r.returncode!=0 and not r.stdout
print('Legacy DMA diagnostic allowlist, missing kext and RX invalid counter checks passed')
print('Synthetic macOS diagnostics: shared AR9287, DFS client, beacon loss and wrong-route rejection passed')
