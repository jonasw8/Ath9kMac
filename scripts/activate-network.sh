#!/bin/sh
set -eu
[ "$(uname -s)" = Darwin ] || { printf 'Execute no macOS.\n' >&2; exit 1; }
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
iface=$(/usr/sbin/ioreg -r -l -w 0 -c Ath9kEthernetController | /usr/bin/awk -f "$project_dir/scripts/network-interface.awk")
case "$iface" in
    en[0-9]*) ;;
    *) printf 'A interface BSD da Ath9kMac ainda não foi registrada. Execute collect-rf-diagnostics.sh.\n' >&2; exit 1 ;;
esac
order=$(/usr/sbin/networksetup -listnetworkserviceorder)
desired_name="Ath9k WLAN Adapter"
service=$(printf '%s\n' "$order" | /usr/bin/awk -v device="$iface" -v desired="$desired_name" '
    /^\([0-9]+\) / {name=$0; sub(/^\([0-9]+\) /,"",name); sub(/^\*/,"",name)}
    index($0,"Device: " device ")") {if (name==desired) {print name; found=1; exit}; if (first=="") first=name}
    END {if (!found && first!="") print first}')
if [ "$service" != "$desired_name" ]; then
    # Service names are global. Never rename/delete a different adapter to
    # make room for ours. The source interface is scoped by the PCI owner.
    all_services=$(/usr/sbin/networksetup -listallnetworkservices)
    if printf '%s\n' "$all_services" | /usr/bin/awk -v desired="$desired_name" '
        {sub(/^\*/,"",$0); if ($0==desired) found=1} END {exit !found}'; then
        printf 'O nome "%s" já está em uso por outro serviço. Nenhum serviço foi renomeado.\n' "$desired_name" >&2
        exit 1
    fi
fi
if [ -z "$service" ]; then
    service=$desired_name
    sudo /usr/sbin/networksetup -createnetworkservice "$service" "$iface"
elif [ "$service" != "$desired_name" ]; then
    sudo /usr/sbin/networksetup -renamenetworkservice "$service" "$desired_name"
    service=$desired_name
fi
sudo /usr/sbin/networksetup -setnetworkserviceenabled "$service" on
sudo /usr/sbin/networksetup -setdhcp "$service"
sudo /sbin/ifconfig "$iface" up
printf 'Serviço: %s — interface: %s\n' "$service" "$iface"
printf 'Configuração DHCP atual da interface:\n'
/usr/sbin/networksetup -getinfo "$service"
