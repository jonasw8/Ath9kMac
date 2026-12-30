#!/usr/bin/env python3
"""Exercise the build wrapper with a pre-existing build/ and simulated Xcode."""
import os
import plistlib
from pathlib import Path
import subprocess
import tempfile

source = Path(__file__).resolve().parents[1] / 'scripts' / 'build-macos.sh'
with tempfile.TemporaryDirectory(prefix='ath9k-build-test-') as temporary:
    root = Path(temporary)
    project = root / 'project with spaces'
    scripts = project / 'scripts'
    scripts.mkdir(parents=True)
    original = (source.parents[1] / 'Ath9kMac' / 'Info.plist').read_bytes()
    plist = project / 'Ath9kMac' / 'Info.plist'
    plist.parent.mkdir()
    plist.write_bytes(original)
    sentinel = project / 'build' / 'user file'
    sentinel.parent.mkdir()
    sentinel.write_text('preserve')
    temp = root / 'log path'
    temp.mkdir()

    def tool(name, script):
        path = root / name
        path.write_text('#!/bin/sh\nset -eu\n' + script)
        path.chmod(0o700)

    tool('uname', 'echo Darwin')
    tool('PlistBuddy', '''
case "$2" in
    *:Ath9kAR9287SharedHAL*)
        python3 - "$2" "$3" <<'END'
import os,plistlib,sys
from pathlib import Path
cmd,keys,*rest=sys.argv[1].split()
p=Path(sys.argv[2])
data=plistlib.loads(p.read_bytes())
field=data
for k in keys[1:].split(':')[:-1]: field=field[k]
name=keys.split(':')[-1]
if cmd=='Set':
    assert rest==['false'] and name in field
    field[name]=False
    p.write_bytes(plistlib.dumps(data))
else:
    assert cmd=='Print'
    print('true' if os.environ.get('STALE_PROFILE') else str(field[name]).lower())
END
        exit 0 ;;
    'Print :CFBundleVersion') ;;
    *) exit 1 ;;
esac
case "$3" in
    *.kext/*) echo "$TEST_VERSION" ;;
    *) echo '0.1.15' ;;
esac
''')
    tool('xcodebuild', '''
input=
for arg in "$@"; do
    [ "$arg" != clean ] || exit 85
    case "$arg" in
        INFOPLIST_FILE=*) input=${arg#*=} ;;
        CONFIGURATION_BUILD_DIR=*) dir=${arg#*=} ;;
        OBJROOT=*) objects=${arg#*=} ;;
    esac
done
[ "$dir/Ath9kMac.kext" = "$TEST_PRODUCT" ] || exit 87
if [ "$PROFILE" = dedicated ]; then
    [ -f "$input" ] && [ "$objects" = "$EXPECTED_OBJROOT" ] || exit 88
    mkdir -p "$TEST_PRODUCT/Contents"
    cp "$input" "$TEST_PRODUCT/Contents/Info.plist"
else
    [ -z "$input" ] || exit 89
fi
[ "$arg" = build ] || exit 86
echo 'CompileC Ath9kPCIFamilies.o'
if [ "$TEST_RESULT" != 0 ]; then
    echo "Ath9kPCIFamilies.cpp:3568:19: error: call to setProperty is ambiguous" >&2
    echo 'owner.setProperty("Ath9kFamilyWoWTriggers",0U,8);' >&2
    echo '** BUILD FAILED **'
    exit "$TEST_RESULT"
fi
''')
    (scripts / 'validate-kext.sh').write_text(
        'test "$1" = "$TEST_PRODUCT" || exit 71\necho validated\n')
    runner = scripts / 'build-macos.sh'
    runner.write_text(source.read_text().replace('/usr/libexec/PlistBuddy', 'PlistBuddy'))

    def run(config='Release', result=0, version='0.1.15', profile='', stale=False):
        suffix = '-AR9287-dedicated' if profile=='dedicated' else ''
        env = dict(os.environ, PATH=str(root) + os.pathsep + os.environ['PATH'],
                   TMPDIR=str(temp), TEST_RESULT=str(result), TEST_VERSION=version,
                   TEST_PRODUCT=str(sentinel.parent / (config+suffix) / 'Ath9kMac.kext'),
                   PROFILE=profile, STALE_PROFILE='yes' if stale else '',
                   EXPECTED_OBJROOT=str(sentinel.parent / ('Intermediates'+suffix)))
        args = ['sh', str(runner), config] + ([profile] if profile else [])
        process = subprocess.run(args, env=env, text=True,
                                 capture_output=True)
        assert plist.read_bytes()==original
        assert sentinel.read_text() == 'preserve'
        return process

    for config in ('Debug', 'Release'):
        r = run(config)
        assert r.returncode == 0 and 'validated' in r.stdout and 'Build ready' in r.stdout, r
        assert not list(temp.iterdir())
    r = run(profile='dedicated')
    assert r.returncode == 0 and 'Build ready' in r.stdout and not list(temp.iterdir()),r
    dedicated = sentinel.parent / 'Release-AR9287-dedicated/Ath9kMac.kext/Contents/Info.plist'
    expected=plistlib.loads(original)
    for key in ('AR9287','AR9287PCI'):
        expected['IOKitPersonalities']['AR9002'][key]['Ath9kAR9287SharedHAL']=False
    assert plistlib.loads(dedicated.read_bytes()) == expected
    r = run(profile='dedicated',stale=True)
    assert r.returncode and 'Build ready' not in r.stdout and 'perfil dedicado' in r.stderr
    assert run(profile='unexpected').returncode != 0
    r = run(version='0.1.14')
    assert r.returncode and '0.1.14' in r.stderr and 'Build ready' not in r.stdout, r
    r = run(result=65)
    assert r.returncode == 65 and 'validated' not in r.stdout, r
    assert '3568:19: error:' in r.stderr and 'Ath9kFamilyWoWTriggers' in r.stderr, r
    logs = list(temp.glob('*/xcodebuild.log'))
    assert len(logs) == 1 and str(logs[0]) in r.stderr
    assert '** BUILD FAILED **' in logs[0].read_text()
print('Build wrapper: isolated dedicated profile, incremental Debug/Release, existing files, stale product, compiler error and status passed')

# Verify the release archive and the stale-build guard in an isolated tree.
# Neither a real build nor a privileged load takes place.
import zipfile
with tempfile.TemporaryDirectory(prefix="ath9k package ") as directory:
    root=Path(directory)
    scripts=root/"scripts"
    scripts.mkdir()
    product=root/"build/Release/Ath9kMac.kext"
    binary=product/"Contents/MacOS/Ath9kMac"
    binary.parent.mkdir(parents=True)
    binary.write_bytes(b"fixture-only")
    project=root/"Ath9kMac"
    (project/"Core").mkdir(parents=True)
    for item in ("Info.plist","Core/Version.hpp"):
        (project/item).write_bytes((source.parents[1]/"Ath9kMac"/item).read_bytes())
    info=plistlib.loads((project/"Info.plist").read_bytes())
    plist=product/"Contents/Info.plist"
    plist.write_bytes(plistlib.dumps(info))
    version=info["CFBundleVersion"]
    for script in ("package-macos.sh","load-built-kext.sh"):
        text=(source.parent/script).read_text().replace("/usr/libexec/PlistBuddy","PlistBuddy").replace("/usr/bin/ditto","ditto")
        # In a failing regression stop before the first privileged operation.
        (scripts/script).write_text(text.replace("stage_dir=$(mktemp", "exit 90\nstage_dir=$(mktemp"))
    (scripts/"build-macos.sh").write_text('test "$1" = Release\n')
    (scripts/"validate-kext.sh").write_text('test -s "$1/Contents/MacOS/Ath9kMac"\n')
    def stub(name,body):
        path=root/name
        path.write_text("#!/usr/bin/env python3\n"+body)
        path.chmod(0o700)
    stub("uname",'print("Darwin")')
    stub("PlistBuddy",'''import plistlib,sys
with open(sys.argv[3],"rb") as f:print(plistlib.load(f)[sys.argv[2].split(":")[-1]])''')
    stub("ditto",'''from pathlib import Path
import os,sys,zipfile
src,dest=map(Path,sys.argv[-2:])
if sys.argv[1]=="-c":
    with zipfile.ZipFile(dest,"w") as z:
        for item in src.rglob("*"):
            if item.is_file():z.write(item,item.relative_to(src.parent))
else:
    with zipfile.ZipFile(src) as z:z.extractall(dest)
    if os.getenv("BROKEN_COPY")=="yes":
        (dest/"Ath9kMac.kext/Contents/MacOS/Ath9kMac").write_bytes(b"broken")
''')
    def invoke(script,corrupt=False):
        env=dict(os.environ,PATH=str(root)+os.pathsep+os.environ["PATH"],BROKEN_COPY="yes" if corrupt else "")
        return subprocess.run(["sh",str(scripts/script)],env=env,capture_output=True,text=True)
    out=invoke("package-macos.sh")
    assert out.returncode==0,(out.stdout,out.stderr)
    archive=root/"build"/("Ath9kMac-"+version+"-kext.zip")
    with zipfile.ZipFile(archive) as z:
        assert z.read("Ath9kMac.kext/Contents/MacOS/Ath9kMac")==binary.read_bytes()
    previous=archive.read_bytes()
    assert invoke("package-macos.sh",True).returncode!=0
    assert previous==archive.read_bytes() and not list((root/"build").glob("package.*"))
    plist.write_bytes(plistlib.dumps(dict(info,CFBundleVersion="0.0.1")))
    assert invoke("package-macos.sh").returncode!=0
    assert invoke("load-built-kext.sh").returncode==1
    assert not (root/"build/Ath9kMac-0.0.1-kext.zip").exists()
print("b6: simulated Release archive, extraction verification, stale version and previous output protection passed")
