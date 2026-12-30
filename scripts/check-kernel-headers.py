#!/usr/bin/env python3
"""Check kext syntax and BSD C ABI names against real MacKernelSDK headers."""
import argparse
import json
from pathlib import Path
from clang import cindex

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--headers', type=Path, required=True)
parser.add_argument('--output', type=Path)
parser.add_argument('--source-root', type=Path,
                    help='Alternate project root, for checking an older regression fixture.')
args = parser.parse_args()
root = args.source_root.resolve() if args.source_root else Path(__file__).resolve().parent.parent
flags = ['-mkernel', '-target', 'x86_64-apple-darwin', '-mmacosx-version-min=11.5', '-DKERNEL', '-DKERNEL_EXTENSION', '-DKPI_64BIT',
         '-D__KERNEL__', '-fno-exceptions', '-fno-rtti', '-nostdinc',
         '-I' + str(args.headers), '-I' + str(args.headers / 'libkern')]
results = []
bsd_calls = {'bpf_tap_in', 'ifnet_input', 'ifnet_reference', 'ifnet_release',
             'ifnet_stat', 'ifnet_stat_increment_in', 'ifnet_index', 'mbuf_copydata', 'mbuf_copyback',
             'mbuf_setnextpkt', 'mbuf_nextpkt', 'mbuf_len', 'mbuf_setlen', 'mbuf_pkthdr_len',
             'mbuf_pkthdr_setrcvif', 'mbuf_pkthdr_setlen', 'mbuf_pkthdr_setheader',
             'mbuf_data', 'mbuf_next', 'mbuf_setdata'}
for source in sorted((root / 'Ath9kMac').rglob('*')):
    if source.suffix not in ('.cpp', '.c'):
        continue
    options = flags + (['-std=c++17', '-fapple-kext', '-fno-sized-deallocation'] if source.suffix == '.cpp' else ['-std=c17', '-DCBC=0', '-DCTR=0'])
    unit = cindex.Index.create().parse(str(source), args=options)
    diagnostics = [str(d) for d in unit.diagnostics if d.severity >= 2]
    result = {'file': str(source.relative_to(root)), 'diagnostics': diagnostics}
    if source.name == 'Ath9kEthernetController.cpp':
        imports = {}
        for cursor in unit.cursor.walk_preorder():
            if cursor.kind == cindex.CursorKind.CALL_EXPR and cursor.spelling in bsd_calls:
                declaration = cursor.referenced
                symbol = declaration.mangled_name if declaration else ''
                imports[cursor.spelling] = symbol
                if symbol != '_' + cursor.spelling:
                    diagnostics.append(f'BSD C ABI mismatch: {cursor.spelling}: '
                                       f'{symbol!r}; expected _{cursor.spelling}. '
                                       'Check extern "C" guards on the C header.')
        for required in ('bpf_tap_in', 'ifnet_input', 'ifnet_stat_increment_in'):
            if required not in imports:
                diagnostics.append(f'Required BSD handoff call missing: {required}')
        result['bsd_c_imports'] = imports
    results.append(result)
    for message in diagnostics:
        print(message)
if args.output:
    args.output.write_text(json.dumps(results, indent=2) + '\n')
print(json.dumps({'files': len(results), 'diagnostics': sum(len(r['diagnostics']) for r in results)}))
raise SystemExit(1 if any(r['diagnostics'] for r in results) else 0)
