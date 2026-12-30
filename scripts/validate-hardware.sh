#!/bin/sh
# Run on the target Mac after connecting. Only emit allowlisted telemetry.
set -eu
PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH
die(){ printf 'FALHA — %s\n' "$*" >&2; exit 1; }
[ "$(uname -s)" = Darwin ] || die "A validação física exige macOS."
mode=${1:-ar9287}
duration=${2:-60}
case "$duration" in ''|*[!0-9]*) die "Duração inválida.";; esac
[ "$duration" -ge 5 ] && [ "$duration" -le 3600 ] || die "Use de 5 a 3600 segundos."
case "$mode" in ar9287|ar9287-link|dfs|dfs-stop|station) ;; *) die "Use ar9287, ar9287-link, dfs, dfs-stop ou station.";; esac
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
get_iface(){
    ioreg -r -l -w 0 -c Ath9kEthernetController | awk -f "$root/scripts/network-interface.awk"
}
snapshot(){
    data=$(ioreg -r -l -w 0 -c Ath9kPCIDevice |
        awk -F '"' '$2 ~ /^Ath9k(DriverVersion|DiagnosticResetGeneration|Chipset|RadioBackend|AR9287SharedHALActive|StationLink|ControlPhase|ControlLastError|ExternalSMEActive|PMFNegotiated|DMABusMasterEnabled|Family(AssociationSerial|TXRecoveries|StationReady|RequestedPowerTwiceDb|TXConfiguredDepth|TXAggregateDepth|PowerCeilingTwiceDb|DescriptorCeilingTwiceDb|JoinPowerRetries|InitialCal(Stage|IQDeferred|IQStopped|ValidMask|RXSeen|NFSamples|NFRefreshes)|Channel|DMAActive|BuffersRetained|CalibrationReady|ProgrammedWidthMHz|TXTimeouts|TXStatusInvalidRecords|RXStatusInvalidRecords|TXTransportErrors|DMARecoveries|IRQFaults|CalibrationRecoveryAttempts|CalibrationRecoveries|RadarTrains|RXCryptoDrops|RXDeliveryDrops)|StationEthernet(RX|TX)Bytes|DFSClient(Enabled|Active|Stops|PowerTwiceDb))$/ {
            v=$3;sub(/^[[:space:]]*=[[:space:]]*/,"",v); if(NF>=5)v=$4; print $2 "=" v }')
    [ "$(printf '%s\n' "$data" | grep -c '^Ath9kDriverVersion=')" = 1 ] || die "Conecte uma única placa Ath9kMac."
}
value(){ printf '%s\n' "$data" | awk -F= -v name="Ath9k$1" '$1==name{print $2;exit}'; }
want(){ got=$(value "$1"); [ "$got" = "$2" ] || die "$1 retornou '$got', esperado '$2'."; }
num(){
    number=$(value "$1")
    case "$number" in ''|*[!0-9]*) return 1;; esac
    printf '%s' "$number"
}
validate_link(){
    want DriverVersion 1.0.0
    want RadioBackend linux-hardware-station
    want StationLink Yes
    want ControlPhase connected
    want FamilyDMAActive Yes
    for field in DiagnosticResetGeneration FamilyAssociationSerial FamilyChannel FamilyProgrammedWidthMHz FamilyTXRecoveries FamilyTXTimeouts FamilyTXStatusInvalidRecords FamilyRXStatusInvalidRecords FamilyTXTransportErrors FamilyDMARecoveries FamilyIRQFaults FamilyCalibrationRecoveryAttempts FamilyCalibrationRecoveries; do
        num "$field" >/dev/null || die "Métrica ausente ou inválida $field."
    done
    ceiling=$(num FamilyPowerCeilingTwiceDb) || die "Teto do HAL ausente."
    descriptor=$(num FamilyDescriptorCeilingTwiceDb) || die "Teto do descritor ausente."
    # Use the same bounds and field requirements as estabilidade.py.
    printf '%s\n' "$data" | python3 -I -B "$root/scripts/politica_estabilidade.py" ||
        die "Amostra de rádio rejeitada."
    want FamilyBuffersRetained No
    want DMABusMasterEnabled Yes
    if [ "$mode" != ar9287-link ]; then want FamilyCalibrationReady Yes; fi
    want ControlLastError ""
    case "$mode" in
    ar9287|ar9287-link)
        case "$(value Chipset)" in AR9287|"AR9287 PCI") ;; *) die "A placa ativa não é uma AR9287.";; esac
        want AR9287SharedHALActive Yes
        if [ "$mode" = ar9287-link ]; then
            want FamilyProgrammedWidthMHz 20
            want FamilyStationReady Yes
            case "$(value FamilyInitialCalStage)" in
            complete)
                want FamilyCalibrationReady Yes
                want FamilyInitialCalIQDeferred No
                want FamilyInitialCalIQStopped No
                want FamilyInitialCalValidMask 4;;
            iq-pending|iq-stopped)
                want FamilyCalibrationReady No
                want FamilyInitialCalIQDeferred Yes
                want FamilyInitialCalValidMask 0
                if [ "$(value FamilyInitialCalStage)" = iq-stopped ]; then
                    want FamilyInitialCalIQStopped Yes
                else
                    want FamilyInitialCalIQStopped No
                fi;;
            *) die "Etapa de IQ inesperada.";;
            esac
        else
            want FamilyInitialCalStage complete
        fi
        want FamilyInitialCalRXSeen Yes
        want FamilyInitialCalNFSamples 5
        refreshes=$(num FamilyInitialCalNFRefreshes) || die "Contagem de atualização de NF ausente."
        [ "$refreshes" -ge 1 ] || die "Sem atualização final de NF."
        num FamilyTXStatusInvalidRecords >/dev/null || die "Contador de descritores TX ausente."
        num FamilyRXStatusInvalidRecords >/dev/null || die "Contador de descritores RX ausente.";;
    dfs*)
        want DFSClientEnabled Yes; want DFSClientActive Yes; want FamilyProgrammedWidthMHz 20
        power=$(num DFSClientPowerTwiceDb) || die "Potência ausente."
        [ "$power" -gt 0 ] && [ "$power" -le 20 ] || die "Potência DFS inesperada."
        case "$(value FamilyChannel)" in 52|56|60|64|100|104|108|112|116|120|124|128|132|136|140) ;; *) die "Fora de DFS.";; esac;;
    esac
}
https(){
    route_iface=$(route -n get default 2>/dev/null | awk '/interface:/{print $2; exit}')
    [ "$route_iface" = "$iface" ] || die "A rota padrão não usa $iface. Verifique cabo e VPN."
    ip=$(ipconfig getifaddr "$iface") || die "Sem IPv4 em $iface."
    case "$ip" in ''|169.254.*) die "Sem IPv4 utilizável.";; esac
    response=$(curl -q --noproxy '*' --interface "$iface" -4 -sS --max-time 12 -o /dev/null \
        -w '%{local_ip} %{http_code}' https://www.apple.com/) || die "Falha de HTTPS por $iface."
    case "$response" in "$ip 2"??|"$ip 3"??) ;; *) die "HTTP ou IP de origem inesperado.";; esac
}
snapshot
validate_link
iface=$(get_iface)
[ -n "$iface" ] || die "Interface BSD ausente."
printf 'Teste %s em %s, %s, canal %s, largura %s MHz, SME externo %s, PMF %s\n' \
    "$mode" "$iface" "$(value Chipset)" "$(value FamilyChannel)" "$(value FamilyProgrammedWidthMHz)" \
    "$(value ExternalSMEActive)" "$(value PMFNegotiated)"
printf 'Pedido %s, HAL %s, descritor %s (meios dBm), profundidade TX %s de %s, novas preparações por potência %s\n' \
    "$(value FamilyRequestedPowerTwiceDb)" "$ceiling" "$descriptor" "$(value FamilyTXAggregateDepth)" \
    "$(value FamilyTXConfiguredDepth)" "$(value FamilyJoinPowerRetries)"
beforeRX=$(num StationEthernetRXBytes)
beforeTX=$(num StationEthernetTXBytes)
stops=$(num DFSClientStops)
faults(){ printf '%s\n' "$data" | grep -E '^Ath9k(DiagnosticResetGeneration|Family(AssociationSerial|Channel|ProgrammedWidthMHz|TXRecoveries|TXTimeouts|TXStatusInvalidRecords|RXStatusInvalidRecords|TXTransportErrors|DMARecoveries|IRQFaults|CalibrationRecoveryAttempts|CalibrationRecoveries))=' | sort; }
beforeErrors=$(faults)
if [ "$mode" = dfs-stop ]; then
    echo "Desligue o AP de teste ou faça uma troca normal de canal pelo AP."
else
    https
fi
end=$(($(date +%s)+duration))
while [ "$(date +%s)" -lt "$end" ]; do
    sleep 2
    snapshot
    if [ "$mode" = dfs-stop ] && [ "$(num DFSClientStops)" -gt "$stops" ]; then
        want StationLink No
        want DFSClientActive No
        want FamilyDMAActive No
        want FamilyBuffersRetained No
        want DMABusMasterEnabled No
        case "$(value ControlLastError)" in
        family-dfs-beacon-lost|family-dfs-evacuation|family-dfs-switch-action|family-dfs-radar)
            echo "Parada confirmada pelo driver. Motivo $(value ControlLastError)."; exit 0;;
        *) die "Parada com erro inesperado.";;
        esac
    fi
    validate_link
    [ "$(faults)" = "$beforeErrors" ] || die "Contadores de falha ou sessão mudaram. Rode o diagnóstico de controle."
done
[ "$mode" != dfs-stop ] || die "A saída do canal não foi observada."
[ "$(get_iface)" = "$iface" ] || die "Interface mudou durante o teste."
https
sleep 2
snapshot
validate_link
[ "$(faults)" = "$beforeErrors" ] || die "Falha no final do teste."
rx=$(( $(num StationEthernetRXBytes) - beforeRX ))
tx=$(( $(num StationEthernetTXBytes) - beforeTX ))
[ "$rx" -gt 0 ] && [ "$tx" -gt 0 ] || die "Os dois contadores de tráfego devem avançar."
printf 'Teste de link concluído. RX +%s bytes, TX +%s bytes. HTTPS por %s confirmado.\n' "$rx" "$tx" "$iface"

if [ "$mode" = ar9287-link ]; then
    printf 'Estado final da IQ — %s. Este teste avalia conectividade.\n' "$(value FamilyInitialCalStage)"
fi
