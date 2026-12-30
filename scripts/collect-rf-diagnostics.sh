#!/bin/sh
set -eu
printf 'Loaded version:\n'
/usr/bin/kmutil showloaded | /usr/bin/grep -i ath9kmac || true
printf '\nRF/calibration and readiness:\n'
/usr/sbin/ioreg -r -l -w 0 -c Ath9kPCIDevice | /usr/bin/grep -E 'Ath9k(Chipset|Family|RadioBackend|Control|Disconnect|HardwareCCMP|PMF|External|Background|ADCDC|Diagnostic|HT|Work|TX|Driver|RXDMA|Station|Network|ANI|IQ|NF|LegacyRX|IntegratedINI|PassiveRX|RecoveryState|HardwarePhase|PHYOperational|DMABusMasterEnabled|InitialRTCAwake|MACRevision|Silicon|EEPROM|AR9002(PowerOn|WarmReset|PLL|RTCState|Preflight)|PCI(Command|BusMaster|Memory)|CalibrationStatus)' | /usr/bin/grep -v '"Ath9kStationPSK"'

printf "\nAth9k network interface subtree:\n"
/usr/sbin/ioreg -r -l -w 0 -c Ath9kEthernetController | /usr/bin/grep -E 'Ath9kEthernetController|IOEthernetInterface|"Ath9kFrontend[^"]*"|"(BSD Name|IOBSDName|IOInterfaceUnit|IOInterfaceNamePrefix|IOLinkStatus|IOActiveMedium|IOMediumDictionary)"' || true

printf '\nBSD interface counters:\n'
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
iface=$(/usr/sbin/ioreg -r -l -w 0 -c Ath9kEthernetController | /usr/bin/awk -f "$project_dir/scripts/network-interface.awk")
case "$iface" in
    en[0-9]*) /usr/sbin/netstat -ibn -I "$iface" || true ;;
    *) printf 'Interface BSD ainda não registrada.\n' ;;
esac
