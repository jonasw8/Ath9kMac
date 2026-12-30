#!/usr/bin/env python3
"""Generate PCI station channel permissions from pinned Linux data."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ROOT / 'regulatory/sources'
CHANNELS_5GHZ = tuple(map(int, re.search(
    r'^#define ATH9K_CHANNELS_5GHZ (.+)$',
    (ROOT/'Shared/Ath9kChannels.h').read_text(), re.M)[1].split(',')))
assert len(CHANNELS_5GHZ) == 24
LINUX = '9d66f26fefacebfeed15de31c1123451a17ff119'
REGDB = '40095bd16e53d5c5682fd6e7e3dbbbfaf0fe5410'
HASHES = {
    'db.txt': 'd0cbad77ec607cde10ba8ae6157a29ae24e66388f97b813b648333d953356eda',
    'regd.h': '17ddca22d3e35d396cc6dc9005f364157dc34937d609156c80c48d37c7afc73f',
    'regd_common.h': '95eca0ec1ab9e7ea248b4b9cc4ad3081cc9f61eb036e7faa9959acb49b356941',
}

def update_5ghz(row, low, high, bandwidth, limit, allowed, dfs_only):
    for index, channel in enumerate(CHANNELS_5GHZ):
        frequency = 5000 + 5*channel
        # ath_is_radar_freq() treats these frequencies as radar channels
        # independently of the country rule. This station visits passively.
        radar = 5260 <= frequency <= 5700
        bit = 1 << index
        if low < frequency+10 and high > frequency-10:
            if not dfs_only or bandwidth < 20 or not limit:
                row['blocked_dfs'] |= bit
            if bandwidth < 20 or not allowed or radar:
                row['blocked_tx'] |= bit
            row['eirp_twice_db'][index] = min(row['eirp_twice_db'][index], limit)
        if low <= frequency-10 and high >= frequency+10 and bandwidth >= 20:
            row['rx_mask'] |= bit
            if dfs_only and radar:
                row['client_dfs'] |= bit
            if allowed and not radar:
                row['tx_mask'] |= bit
        for offset, key in ((1, 'plus'), (-1, 'minus')):
            extension = channel + 4*offset
            lower = min(channel, extension)
            base = 36 if lower < 100 else 100 if lower < 149 else 149
            if extension not in CHANNELS_5GHZ or (lower-base)%8:
                continue
            center = frequency+10*offset
            if bandwidth >= 40 and allowed:
                if low <= center-20 and high >= center+20:
                    row['ht40_'+key] |= bit
            elif low < center+20 and high > center-20:
                row['blocked_'+key] |= bit

def generate():
    for name, expected in HASHES.items():
        assert hashlib.sha256((SOURCES/name).read_bytes()).hexdigest() == expected, name
    countries = {}
    dfs = {}
    current = None
    for raw in (SOURCES/'db.txt').read_text().splitlines():
        line = raw.split('#', 1)[0].strip()
        match = re.fullmatch(r'country ([A-Z0-9]{2}):(?:.*)', line)
        if match:
            current = match[1]
            assert current not in countries, current
            region = line.split(':', 1)[1].strip()
            dfs[current] = {'DFS-FCC': 1, 'DFS-ETSI': 2, 'DFS-JP': 3}.get(region, 0)
            countries[current] = {'rx_mask': 0, 'tx_mask': 0, 'eirp_twice_db': [255]*13, 'ht40_plus': 0, 'ht40_minus': 0, 'blocked_plus': 0, 'blocked_minus': 0}
            countries[current]['5ghz'] = {**countries[current], 'blocked_tx': 0, 'client_dfs': 0, 'blocked_dfs': 0, 'eirp_twice_db': [255]*len(CHANNELS_5GHZ)}
            continue
        if not current or not line.startswith('('):
            continue
        match = re.fullmatch(r'\(([\d.]+)\s*-\s*([\d.]+)\s*@\s*([\d.]+)\),\s*\(([\d.]+)(?:\s*(mW))?\)(.*)', line)
        if not match:
            assert not re.match(r'\((24|5[0-8])\d\d', line), line
            continue
        low, high, bandwidth = map(float, match.group(1, 2, 3))
        use_2ghz = low <= 2482 and high >= 2402
        use_5ghz = low <= 5835 and high >= 5170
        if not (use_2ghz or use_5ghz):
            continue
        power = float(match[4])
        if match[5]:
            assert power > 0
            power = 10 * math.log10(power)
        limit = math.floor(power*2 + 1e-9)
        assert 0 <= limit <= 126, line
        flags = {x.strip() for x in match[6].split(',') if x.strip()}
        allowed = flags <= {'AUTO-BW'}
        if use_5ghz:
            update_5ghz(countries[current]['5ghz'], low, high, bandwidth, limit, allowed,
                        'DFS' in flags and flags <= {'DFS','AUTO-BW'})
        if not use_2ghz or bandwidth < 20:
            continue
        # A 40-MHz channel must fit one unrestricted rule that explicitly
        # permits that bandwidth. Two separate 20-MHz permissions do not
        # establish a 40-MHz permission.
        if bandwidth < 40 or not allowed:
            for channel in range(1, 14):
                for offset, key in ((1, 'blocked_plus'), (-1, 'blocked_minus')):
                    center = 2407 + 5*channel + 10*offset
                    if low < center+20 and high > center-20:
                        countries[current][key] |= 1 << (channel-1)
        if bandwidth >= 40 and allowed:
            for channel in range(1, 14):
                for offset, key in ((1, 'ht40_plus'), (-1, 'ht40_minus')):
                    extension = channel + 4*offset
                    center = 2407 + 5*channel + 10*offset
                    if 1 <= extension <= 13 and low <= center-20 and high >= center+20:
                        countries[current][key] |= 1 << (channel-1)
        for channel in range(1, 14):
            mhz = 2407 + 5*channel
            if low <= mhz-10 and high >= mhz+10:
                row = countries[current]
                bit = 1 << (channel-1)
                was_present = bool(row['rx_mask'] & bit)
                row['rx_mask'] |= bit
                # Intersect overlapping rules, including NO-IR restrictions.
                if not was_present and allowed:
                    row['tx_mask'] |= bit
                elif not allowed:
                    row['tx_mask'] &= ~bit
                row['eirp_twice_db'][channel-1] = min(row['eirp_twice_db'][channel-1], limit)
    for row in countries.values():
        row['ht40_plus'] &= ~row['blocked_plus'] & row['tx_mask'] & (row['tx_mask'] >> 4)
        row['ht40_minus'] &= ~row['blocked_minus'] & row['tx_mask'] & (row['tx_mask'] << 4)
        row['eirp_twice_db'] = [0 if v == 255 else v for v in row['eirp_twice_db']]
        band = row['5ghz']
        band['tx_mask'] &= ~band['blocked_tx']
        band['client_dfs'] &= ~band['blocked_dfs'] & band['rx_mask']
        assert not band['tx_mask'] & band['client_dfs']
        for offset, key in ((1, 'plus'), (-1, 'minus')):
            for index, channel in enumerate(CHANNELS_5GHZ):
                bit = 1 << index
                if not band['ht40_'+key]&bit:
                    continue
                other = 1 << CHANNELS_5GHZ.index(channel+4*offset)
                if band['blocked_'+key]&bit or (band['tx_mask']&(bit|other)) != (bit|other):
                    band['ht40_'+key] &= ~bit
        band['eirp_twice_db'] = [0 if v == 255 else v for v in band['eirp_twice_db']]
    rd = (SOURCES/'regd.h').read_text()
    common = (SOURCES/'regd_common.h').read_text()
    constants = {'CTL_FCC': 0x10, 'CTL_ETSI': 0x30, 'CTL_MKK': 0x40,
                 'NO_CTL': 255, 'DEBUG_REG_DMN': 511, 'CTRY_DEBUG': 511, 'CTRY_DEFAULT': 0}
    for name, number in re.findall(r'^\s*([A-Z][A-Z0-9_]+)\s*=\s*(0x[\da-fA-F]+|\d+)(?:\s*,|\s*$)', rd+'\n'+common, re.M):
        constants[name] = int(number, 0)
    country_table = common.split('allCountries[] = {', 1)[1].split('};', 1)[0]
    boards = []
    first_country = {}
    for code, pair, alpha2 in re.findall(r'\{\s*(CTRY_\w+)\s*,\s*(\w+)\s*,\s*"([A-Z0-9]{2})"\s*\}', country_table):
        boards.append({'code': constants[code], 'pair': constants[pair], 'alpha2': alpha2})
        first_country.setdefault(constants[pair], alpha2)
    pair_table = common.split('regDomainPairs[] = {', 1)[1].split('};', 1)[0]
    pairs = []
    for pair, ctl5, ctl2 in re.findall(r'\{\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*\}', pair_table):
        value = constants[pair]
        if value == 0:
            continue  # Linux defaults EEPROM 0 to the US country mapping.
        pairs.append({'pair': value, 'ctl': constants[ctl2], 'ctl5': constants[ctl5], 'alpha2': first_country.get(value, '00')})
    assert len(countries) == 183 and len(boards) > 100 and len(pairs) > 50
    assert countries['00']['tx_mask'] == 0x7ff
    assert countries['BR']['tx_mask'] == countries['CN']['tx_mask'] == 0x1fff
    assert next(b for b in boards if b['code'] == 156)['alpha2'] == 'CN'
    license_text = common[:common.index('#ifndef')].strip()
    header = [license_text, '// Regulatory country data: see regulatory/sources/LICENSE.regdb.',
              '// Generated by scripts/generate-regulatory.py; do not edit.', '#pragma once',
              '#include <stdint.h>', 'namespace Ath9k { namespace Regulatory { namespace Tables {',
              'struct Band5GHz {uint32_t rxMask,txMask,ht40Plus,ht40Minus,dfsClient;uint8_t eirpTwiceDb[24];};',
              'struct Country {char alpha2[3];uint16_t rxMask,txMask,ht40Plus,ht40Minus;uint8_t eirpTwiceDb[13];Band5GHz band5;uint8_t dfs;};',
              'constexpr Country countries[] = {']
    for name, row in sorted(countries.items()):
        band = row['5ghz']
        header.append('    {"%s",0x%04x,0x%04x,0x%04x,0x%04x,{%s},{0x%06x,0x%06x,0x%06x,0x%06x,0x%06x,{%s}},%u},' %
                      (name, row['rx_mask'], row['tx_mask'], row['ht40_plus'], row['ht40_minus'], ','.join(map(str, row['eirp_twice_db'])),
                       band['rx_mask'], band['tx_mask'], band['ht40_plus'], band['ht40_minus'], band['client_dfs'], ','.join(map(str, band['eirp_twice_db'])), dfs[name]))
    header += ['};', 'struct BoardCountry {uint16_t code,pair;char alpha2[3];};', 'constexpr BoardCountry boardCountries[] = {']
    header += ['    {%u,0x%04x,"%s"},' % (b['code'], b['pair'], b['alpha2']) for b in boards]
    header += ['};', 'struct Pair {uint16_t value,ctl,ctl5;char alpha2[3];};', 'constexpr Pair pairs[] = {']
    header += ['    {0x%04x,0x%02x,0x%02x,"%s"},' % (b['pair'], b['ctl'], b['ctl5'], b['alpha2']) for b in pairs]
    header += ['};', 'constexpr char databaseCommit[]="'+REGDB+'";',
               'constexpr char linuxCommit[]="'+LINUX+'";', '} } }', '']
    data = {'regdb_commit': REGDB, 'linux_commit': LINUX, 'source_sha256': HASHES,
            'projection': '2.4 and 5 GHz, 20/40 MHz, explicit max bandwidth and restrictive overlaps/flags',
            'channels_5ghz': CHANNELS_5GHZ,
            'countries': countries, 'board_countries': boards, 'pairs': pairs}
    return {'Ath9kMac/Hardware/Regulatory/RegulatoryTables.hpp': '\n'.join(header),
            'regulatory/countries.json': json.dumps(data, indent=2, sort_keys=True)+'\n'}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    for name, text in generate().items():
        path = ROOT/name
        if args.check:
            assert path.read_text() == text, 'Generated file differs: '+name
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
    print('Regulatory projection: pinned hashes, 183 countries and EEPROM maps verified')

if __name__ == '__main__':
    main()
