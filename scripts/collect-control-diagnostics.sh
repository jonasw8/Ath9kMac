#!/bin/sh
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
[ "$(uname -s)" = Darwin ] || { printf 'Execute no macOS.\n' >&2; exit 1; }
printf 'Coleta UTC %s\n' "$(/bin/date -u '+%Y-%m-%dT%H:%M:%SZ')"
/usr/sbin/sysctl kern.boottime || true
printf 'Kext carregada:\n'
kmutil showloaded | /usr/bin/grep -i ath9k || true
printf '\nInicialização PCI e build do macOS:\n'
/usr/bin/sw_vers
/usr/sbin/ioreg -r -d 1 -l -w 0 -c IOPCIDevice |
    /usr/bin/grep -E '"Ath9k(Start|BAR0Status|SREVRaw|EEPROMStatus|PassiveRXBlocker|FamilyHALAttach|FamilyLastFailedRegister|FamilyPCISubsystem|FamilyCalibrationStorage)' || true
printf '\nControle (metadados sem PMK/PTK/GTK):\n'
cli_path=${1:-}
if [ -n "$cli_path" ] && [ -x "$cli_path" ]; then
    "$cli_path" status || true
else
    printf 'Opcional: informe como argumento o caminho do ath9kctl compilado no projeto Connectivity.\n'
fi
frontend=$(/usr/sbin/ioreg -r -l -w 0 -c Ath9kEthernetController)
iface=$(printf '%s\n' "$frontend" | /usr/bin/awk -f "$project_dir/scripts/network-interface.awk")
if [ -n "$iface" ]; then
    printf '\nInterface BSD da Ath9kMac (%s)\n' "$iface"
    /usr/sbin/netstat -ibn -I "$iface" | /usr/bin/awk 'NR == 1 || $3 ~ /^<Link#/' || true
    printf '\nEntrega RX do frontend:\n'
    printf '%s\n' "$frontend" |
        /usr/bin/grep -E '"Ath9kFrontendRX(Delivery|Offered|Queued|Submitted(Bytes)?|Pending|Rejected|InputErrors|BSD(Accounting|PendingPackets|PendingBytes|StatsValid|Packets|Bytes|IfIndex|Corrections|CorrectedPackets|CorrectedBytes|CorrectionFailures))"' || true
fi
printf '\nEnergia, DMA e prontidão:\n'
status='HardwareCCMP|PMF|External|ForegroundScan|Background|Disconnect|ChannelSwitch|ADCDC|HTProgrammed|HTNegotiated|HTRX|HTTX|HTPeer|Family|DevicePM|DevicePower|PCISleepPM|PCIEPowerOwner|PCIeChipPower|Control|RecoveryState|DiagnosticResetGeneration|DMABusMasterEnabled|AllDMAStopVerified|RXDMA|TXCompletionTimerFailures|LastPeerActivityTimeout'
station='Station(Airtime|UAPSD|PowerSave|BSSPowerLimitTwiceDb|AppliedPowerLimitTwiceDb|State|Link|GroupCipher|TKIP|EthernetRX|EthernetTX|SecurityStatus|LastSecurityFailure|APProbe|LastTXFailure|TXStop|TXBuild|TXLive|TXFailure(Reg0840|Reg0a00|RateIndex|Slot|PlanUsed|PlanRate[0-3]|PlanTries[0-3]|Done|Corrupt))'
radio='Chipset|RadioBackend|AR9287SharedHALActive|DFSClient|MACVersion|MACRevision|EEPROMRegDomain0|AR9565RXIQStatus|IntegratedINI(Status|IQValid|PowerCycleRequired|CleanupFailed|Power(ClosedLoop|Result|Writes))|PassiveRX(Status|Active|BuffersRetainedForSafety|DMAStopVerified|Stop|Failed|Failure)'
/usr/sbin/ioreg -r -l -w 0 -c Ath9kPCIDevice | /usr/bin/grep -E "\"Ath9k($status|$station|$radio)" || true
