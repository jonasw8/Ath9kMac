#!/usr/bin/env python3
"""Exercise the actual parser on the native BSD property and absent names."""
from pathlib import Path
import subprocess

parser = Path(__file__).resolve().parent.parent / 'scripts/network-interface.awk'

def parse(text):
    return subprocess.run(['awk', '-f', str(parser)], input=text, text=True,
                          check=True, capture_output=True).stdout.strip()

assert parse('+-o Ath9kEthernetController\n  +-o IOEthernetInterface\n    "BSD Name" = "en7"\n') == 'en7'
assert parse('"IOBSDName" = "en12"\n') == 'en12'
assert parse('"BSD Name" = "awdl0"\n"BSD Name" = "en3"\n') == 'en3'
assert parse('"BSD Name" = "en2oops"\n') == ''
assert parse('"IOInterfaceUnit" = 7\n"IOInterfaceNamePrefix" = "en"\n') == ''
assert parse('') == ''
print('Interface parser: native BSD Name, legacy spelling, exact enX and absent-name cases passed')
