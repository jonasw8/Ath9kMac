#!/usr/bin/env python3
"""Configure the experimental AR9287 station; never print a passphrase/PSK."""
import argparse
import getpass
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import tempfile


def configure(profile, ssid, bssid, channel, secure=False, password=None, power_dbm=20, legacy=False, country="00"):
    raw = ssid.encode('utf-8')
    if not 1 <= len(raw) <= 32 or '\x00' in ssid:
        raise ValueError('SSID deve ter de 1 a 32 bytes UTF-8, sem NUL.')
    if not re.fullmatch(r'(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}', bssid):
        raise ValueError('BSSID inválido.')
    peer = bytes.fromhex(bssid.replace(':', ''))
    if peer[0] & 1 or not any(peer):
        raise ValueError('BSSID deve ser unicast e diferente de zero.')
    country = country.upper()
    database = json.loads((Path(__file__).resolve().parent.parent / 'regulatory/countries.json').read_text())['countries']
    if country not in database:
        raise ValueError('País desconhecido na base regulatória.')
    if not 1 <= channel <= 13 or not 1 <= power_dbm <= 20:
        raise ValueError('Canal deve ser 1–13; teto solicitado deve ser 1–20 dBm.')
    if not database[country]['tx_mask'] & (1 << (channel - 1)):
        raise ValueError('Canal não autorizado para transmissão no país escolhido.')
    psk = ''
    if secure:
        if password is None:
            raise ValueError('Falta a senha WPA2.')
        if re.fullmatch(r'[0-9a-fA-F]{64}', password):
            psk = password.lower()
        elif 8 <= len(password.encode('utf-8')) <= 63:
            psk = hashlib.pbkdf2_hmac('sha1', password.encode('utf-8'), raw, 4096, 32).hex()
        else:
            raise ValueError('Senha WPA2 deve ter 8–63 bytes ou uma PSK hexadecimal de 64 caracteres.')
    for key in ('Ath9kExperimentalAR9287INI', 'Ath9kExperimentalAR9287PHYAfterINI',
                'Ath9kExperimentalAR9287CalibrateAfterINI', 'Ath9kExperimentalAR9287PassiveRX',
                'Ath9kExperimentalAR9287ContinuousRX', 'Ath9kExperimentalAR9287Station'):
        profile[key] = True
    for key in ('Ath9kExperimentalFullBringup', 'Ath9kExperimentalINISurvey',
                'Ath9kExperimentalAR9287Stage1', 'Ath9kExperimentalPHYProbe',
                'Ath9kExperimentalPHY', 'Ath9kExperimentalADDAC',
                'Ath9kExperimentalINIMode', 'Ath9kExperimentalINIExtended',
                'Ath9kExperimentalINIDigital', 'Ath9kExperimentalChainmask'):
        profile[key] = False
    profile.update(Ath9kStationSSID=ssid, Ath9kStationBSSID=bssid.lower(),
                   Ath9kAR9287DiagnosticChannel=channel, Ath9kStationWPA2=secure,
                   Ath9kStationPSK=psk, Ath9kStationPowerLimitTwiceDb=power_dbm * 2,
                   Ath9kStationHT20=not legacy, Ath9kStationCountry=country)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ssid', required=True)
    parser.add_argument('--bssid', required=True)
    parser.add_argument('--channel', required=True, type=int)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--open', action='store_true')
    mode.add_argument('--wpa2', action='store_true')
    parser.add_argument('--legacy', action='store_true', help='Usar associação legacy sem HT20/WMM/A-MPDU.')
    parser.add_argument('--pci', action='store_true', help='Configurar AR9287 PCI (002d). O padrão é PCIe (002e).')
    parser.add_argument('--country', default='00', help='País ISO (ex.: BR); padrão 00 conservador. A EEPROM também limita o canal.')
    parser.add_argument('--power-dbm', type=int, default=20,
                        help='Teto solicitado de EIRP total, 1–20 dBm (padrão 20); país, EEPROM, CTL e alvos podem reduzi-lo.')
    parser.add_argument('--plist', type=Path,
                        default=Path(__file__).resolve().parent.parent / 'Ath9kMac/Info.plist')
    args = parser.parse_args()
    password = getpass.getpass('Senha WPA2 (não será exibida): ') if args.wpa2 else None
    with args.plist.open('rb') as stream:
        data = plistlib.load(stream)
    try:
        personalities = data['IOKitPersonalities']
        profiles = personalities.get('AR9002', personalities)
        configure(profiles['AR9287PCI' if args.pci else 'AR9287'], args.ssid, args.bssid, args.channel,
                  args.wpa2, password, args.power_dbm, args.legacy, args.country)
    except KeyError:
        parser.error('Perfil AR9287 ausente no Info.plist selecionado.')
    except ValueError as error:
        parser.error(str(error))
    # Replace atomically. The configured file contains an authentication key.
    fd, temporary = tempfile.mkstemp(prefix='.ath9k-profile-', dir=args.plist.parent)
    try:
        with os.fdopen(fd, 'wb') as stream:
            plistlib.dump(data, stream, sort_keys=False)
        os.chmod(temporary, 0o600)
        os.replace(temporary, args.plist)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)
    print('Perfil AR9287 configurado para WPA2-PSK/CCMP.' if args.wpa2 else 'Perfil AR9287 configurado para rede aberta.')
    print(f'Teto solicitado: {args.power_dbm} dBm de EIRP total; consulte no ioreg os limites efetivamente aplicados.')
    print('Compile: sh scripts/build-macos.sh')


if __name__ == '__main__':
    main()
