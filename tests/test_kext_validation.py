#!/usr/bin/env python3
"""Run the real kext validation policy with controlled platform tool outputs."""
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix='ath9k-kext-validation-') as temporary:
    work = Path(temporary)
    bundle = work / 'Ath9kMac.kext'
    executable = bundle / 'Contents/MacOS/Ath9kMac'
    executable.parent.mkdir(parents=True)
    executable.write_bytes(b'platform-tools-are-mocked')
    (bundle / 'Contents/Info.plist').write_bytes(plistlib.dumps({
        'CFBundleExecutable': 'Ath9kMac',
        'OSBundleLibraries': {
            'com.apple.iokit.IONetworkingFamily': '1.0.0',
            'com.apple.kpi.bsd': '1.0.0',
        },
    }))
    tool = work / 'platform-tool.py'
    tool.write_text('''#!/usr/bin/env python3
import os, plistlib, sys
from pathlib import Path
name = Path(sys.argv[0]).name
if name == 'plutil':
    plistlib.loads(Path(sys.argv[-1]).read_bytes())
elif name == 'PlistBuddy':
    data = plistlib.loads(Path(sys.argv[-1]).read_bytes())
    try:
        for key in sys.argv[2].removeprefix('Print :').split(':'):
            data = data[key]
    except KeyError:
        raise SystemExit(1)
    print(data)
elif name == 'xcrun':
    operation = sys.argv[1]
    if operation == 'otool':
        print('Mach header\\nX86_64 KEXTBUNDLE')
    elif operation == 'nm':
        if '-u' not in sys.argv:
            print('_Ath9kMac_start\\n_Ath9kMac_stop\\n__ZN14Ath9kPCIDevice4stopEP9IOService')
        print(os.environ['ATH9K_TEST_UNDEFINED'])
    elif operation != 'lipo':
        raise SystemExit('unexpected xcrun operation')
else:
    raise SystemExit('unexpected platform tool')
''')
    tool.chmod(0o700)
    script = (root / 'scripts/validate-kext.sh').read_text()
    for name, original in [('plutil', '/usr/bin/plutil'),
                           ('PlistBuddy', '/usr/libexec/PlistBuddy'),
                           ('xcrun', '/usr/bin/xcrun')]:
        target = work / name
        target.symlink_to(tool)
        script = script.replace(original, str(target))
    validator = work / 'validate.sh'
    validator.write_text(script)
    correct = ['_bpf_tap_in', '_ifnet_input', '_ifnet_stat', '_ifnet_stat_increment_in', '_mbuf_setdata',
               '__ZN14Ath9kPCIDevice4freeEv']

    def check(imports, expected):
        run = subprocess.run(['sh', str(validator), str(bundle)],
                             env=dict(os.environ, ATH9K_TEST_UNDEFINED='\n'.join(imports)),
                             text=True, capture_output=True)
        assert (run.returncode == 0) == (expected is None), (run.stdout, run.stderr)
        if expected:
            assert expected in run.stderr, run.stderr
        else:
            assert 'validated x86_64 kext executable' in run.stdout

    check(correct, None)
    check([name for name in correct if name != '_ifnet_stat_increment_in'],
          'required C KPI import missing: _ifnet_stat_increment_in')
    # The exact mangled symbol reported by kmutil for 0.0.59.
    check([name for name in correct if name != '_bpf_tap_in'] +
          ['__Z10bpf_tap_inP7__ifnetjP6__mbufPvm'], 'C++ linkage')
    check(correct + ['__Z11ifnet_inputPvS_S_'], 'C++ linkage')
    check(correct + ['__Z12mbuf_setdataPvS_m'], 'C++ linkage')
    check([name for name in correct if name != '_bpf_tap_in'],
          'required C KPI import missing: _bpf_tap_in')
    check([name for name in correct if name != '_ifnet_input'],
          'required C KPI import missing: _ifnet_input')
print('Kext validation: C KPI imports accepted; exact kmutil mangling, ifnet/mbuf mangling and missing imports rejected')
