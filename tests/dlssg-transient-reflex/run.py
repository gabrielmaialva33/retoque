#!/usr/bin/env python3
"""[DLSSG] HideTransientReflexStatus (docs/dlssnr/design/dlssg-transient-reflex-status.md): source contract, the rule
under ASan/UBSan, and mutants of the rule that the test must catch."""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
HEADER = ROOT / 'retoque/hooks/Streamline_DlssgTransientStatus.h'

config_h = (ROOT / 'OptiScaler/Config.h').read_text()
config_cpp = (ROOT / 'OptiScaler/Config.cpp').read_text()
ini = (ROOT / 'OptiScaler.ini').read_text()
hook = (ROOT / 'OptiScaler/hooks/Streamline_Hooks.cpp').read_text()
sl_header = (ROOT / 'external/streamline/sl_dlss_g.h')


def body(source, signature):
    start = source.index(signature)
    open_brace = source.index('{', start)
    depth = 0
    for i in range(open_brace, len(source)):
        depth += {'{': 1, '}': -1}.get(source[i], 0)
        if depth == 0:
            return source[open_brace:i + 1]
    raise AssertionError(signature)


# Config round trip: declaration (on by default), read, save, shipped INI.
assert 'CustomOptional<bool> FGDLSSGHideTransientReflexStatus { true };' in config_h
assert 'readBool("DLSSG", "HideTransientReflexStatus")' in config_cpp
assert re.search(r'ini\.SetValue\("DLSSG", "HideTransientReflexStatus",\s*GetBoolValue\(Instance\(\)->'
                 r'FGDLSSGHideTransientReflexStatus\.value_for_config\(\)\)', config_cpp)
dlssg_ini = ini[ini.index('[DLSSG]'):ini.index('[OptiFG]')]
assert re.search(r'^HideTransientReflexStatus=auto\r?$', dlssg_ini, re.MULTILINE)

# The bit is Streamline's (when its header is checked out; host CI does not fetch it).
if sl_header.exists():
    assert re.search(r'eFailReflexNotDetectedAtRuntime\s*=\s*1\s*<<\s*1,', sl_header.read_text())

# The hook: filtered once, after the game's struct holds the status, only for an accepted query, and the decision is
# taken under a lock with logging outside it.
getter = body(hook, 'sl::Result StreamlineHooks::hkslDLSSGGetState(')
assert getter.count('FilterTransientReflexStatus(state);') == 1
call = getter.index('FilterTransientReflexStatus(state);')
assert re.search(r'if \(result == sl::Result::eOk\)\s*FilterTransientReflexStatus\(state\);', getter)
assert getter.index('memcpy(&state, &newState, 56);') < call      # old structs: after the copy back
assert getter.rindex('result = getter(viewport, state, options);') < call
assert call < getter.index('return result;')
assert '#include <hooks/Streamline_DlssgTransientStatus.h>' in hook
rule = body(hook, 'static void FilterTransientReflexStatus(sl::DLSSGState& state)')
assert 'FGDLSSGHideTransientReflexStatus.value_or_default()' in rule
assert 'dlssgGameRequestsFg.load(' in rule                           # the game's own request, pre-policy
assert 'steady_clock' in rule
locked = rule[rule.index('std::lock_guard'):rule.index('state.status =')]
assert 'gate.Filter(' in locked and 'LOG_' not in locked
assert rule.count('state.status =') == 1
print('PASS: HideTransientReflexStatus config round trip, hook placement and locking')


def build_and_run(header_text, folder, name):
    include = Path(folder) / name / 'hooks'
    include.mkdir(parents=True)
    (include / HEADER.name).write_text(header_text)
    binary = str(Path(folder) / name / 'gate')
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                    '-I', str(include.parent), str(HERE / 'gate.cpp'), '-o', binary], check=True)
    return subprocess.run([binary], capture_output=True, text=True, check=False)


MUTANTS = [
    ('window boundary', 'nowMs - startMs > GraceMs', 'nowMs - startMs >= GraceMs'),
    ('hides every bit', 'status & ~ReflexBit, Event::Began', '0u, Event::Began'),
    ('ignores the game request', 'if (!enabled || !gameWantsFg)', 'if (!enabled || (!gameWantsFg && false))'),
    ('ignores the switch mid-episode', 'if (!enabled || nowMs - startMs > GraceMs)', 'if (nowMs - startMs > GraceMs)'),
    ('never expires', 'nowMs - startMs > GraceMs', 'false'),
    ('expiry not latched', '        if (expired)\n            return { status, Event::None, nowMs - startMs, hidden };\n',
     ''),
    ('clear keeps the latch', '            expired = false;\n            hidden = 0;\n', '            hidden = 0;\n'),
]

if shutil.which('g++') is None:
    print('SKIP: no g++ for the rule')
    sys.exit(0)

source = HEADER.read_text()
with tempfile.TemporaryDirectory(prefix='retoque-dlssg-transient-reflex-') as folder:
    result = build_and_run(source, folder, 'real')
    sys.stdout.write(result.stdout)
    if result.returncode != 0:
        sys.exit(f'FAIL: the rule ({result.returncode})\n{result.stderr}')
    for i, (name, old, new) in enumerate(MUTANTS):
        assert source.count(old) >= 1, f'mutant {name!r} does not apply'
        mutated = build_and_run(source.replace(old, new, 1), folder, f'mutant{i}')
        if mutated.returncode == 0:
            sys.exit(f'FAIL: mutant survived: {name}')
        print(f'KILLED: {name}')
print('PASS: transient Reflex rule and its mutants')
