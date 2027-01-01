#!/usr/bin/env python3
"""DisableOTA clears Streamline OTA flags before every hkslInit return path, including DLSS-G.

Compiles the verbatim StreamlineHooks::hkslInit body, CustomOptional<bool> DisableOTA, FGInput/FGOutput enums
and GameConfigs's DisableOTA setting against the real Streamline SDK headers under ASan/UBSan. Runs the full
DisableOTA x FGInput x FGOutput x PreferenceFlags matrix, then verifies runtime C++ mutants (including moving
the DisableOTA block back after the DLSS-G early return) and source wiring guards. No Streamline DLL, no GPU.
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

SL_HOOKS = ROOT / 'OptiScaler/hooks/Streamline_Hooks.cpp'
SL_PROXY = ROOT / 'OptiScaler/proxies/Streamline_Proxy.h'
CONFIG_H = ROOT / 'OptiScaler/Config.h'
CONFIG_CPP = ROOT / 'OptiScaler/Config.cpp'
GAME_CONFIGS = ROOT / 'OptiScaler/misc/GameConfigs.cpp'
SHIPPED_INI = ROOT / 'OptiScaler.ini'
STATE_H = ROOT / 'OptiScaler/State.h'

CXX_FLAGS = [
    'g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-variable',
    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
    '-isystem', str(ROOT / 'external/streamline'),
    '-I', str(ROOT / 'retoque'),
    '-I', str(HERE),
]


def read_text(path: Path) -> str:
    return path.read_text(encoding='utf-8-sig').replace('\r\n', '\n')


def extract_block(text: str, signature: str) -> str:
    assert text.count(signature) == 1, f'expected one occurrence of {signature!r}'
    start = text.index(signature)
    brace = text.index('{', start)
    depth = 0
    for idx in range(brace, len(text)):
        depth += (text[idx] == '{') - (text[idx] == '}')
        if depth == 0:
            return text[start:idx + 1]
    raise AssertionError(f'unterminated block: {signature}')


def extract_enum(text: str, name: str) -> tuple[str, list[str]]:
    decl = extract_block(text, f'enum class {name} : uint32_t') + ';'
    inner = decl[decl.index('{') + 1:decl.rindex('}')]
    members = [m.group(1) for m in re.finditer(r'^\s*(\w+)\s*,', inner, re.M)]
    assert members, f'no enumerators parsed for {name}'
    return decl, members


def check_sources(sources: dict[str, str]) -> None:
    hooks = sources['hooks']
    init = extract_block(hooks, 'sl::Result StreamlineHooks::hkslInit(const sl::Preferences& pref, uint64_t sdkVersion)')
    live_lines = [line for line in init.splitlines() if not line.lstrip().startswith('//')]
    live = '\n'.join(live_lines)

    # Native NR request is still noted before localPref is copied or edited.
    noted = live.index('DlssNr::SlNativeNr::OnInit(pref.featuresToLoad, pref.numFeaturesToLoad);')
    local_pref = live.index('sl::Preferences localPref = pref;')
    assert noted < local_pref, 'SlNativeNr::OnInit must precede localPref copy'

    # DisableOTA must clear both OTA flags on localPref BEFORE every return statement in hkslInit.
    ota_gate = live.index('if (Config::Instance()->DisableOTA.value_or_default())')
    allow_ota = live.index('eAllowOTA', ota_gate)
    load_downloaded = live.index('eLoadDownloadedPlugins', ota_gate)
    dlssg_gate = live.index(
        'if (State::Instance().activeFgInput == FGInput::DLSSG || State::Instance().activeFgOutput == FGOutput::DLSSG)'
    )

    returns = [m.start() for m in re.finditer(r'\breturn\b', live)]
    init_returns = [m.start() for m in re.finditer(r'return\s+o_slInit\(localPref,\s*sdkVersion\);', live)]
    assert len(returns) == 2 and returns == init_returns, f'unexpected return statements in hkslInit: {len(returns)}'

    first_return = returns[0]
    assert local_pref < ota_gate, 'DisableOTA block must follow localPref initialization'
    assert ota_gate < first_return and allow_ota < first_return and load_downloaded < first_return, (
        'DisableOTA flag clearing must run before the early return on the DLSS-G path'
    )
    assert dlssg_gate < returns[1], 'DLSS-G branch must precede final return'

    # StreamlineProxy::InitStreamline (used by InitWithD3D12 and InitWithVulkan) clears both OTA flags before slInit.
    proxy = sources['proxy']
    proxy_init = extract_block(proxy, 'static bool InitStreamline(sl::RenderAPI renderApi)')
    proxy_call = proxy_init.index('StreamlineProxy::Init()(pref, sl::kSDKVersion)')
    assert proxy_init.index('pref.flags &= ~sl::PreferenceFlags::eAllowOTA;') < proxy_call
    assert proxy_init.index('pref.flags &= ~sl::PreferenceFlags::eLoadDownloadedPlugins;') < proxy_call

    # Four-point config + GameConfigs round-trip for DisableOTA.
    assert 'CustomOptional<bool> DisableOTA { false };' in sources['config_h']
    assert 'DisableOTA.set_from_config(readBool("NvApi", "DisableOTA"));' in sources['config_cpp']
    assert 'ini.SetValue("NvApi", "DisableOTA", GetBoolValue(Instance()->DisableOTA.value_for_config()).c_str());' in (
        sources['config_cpp']
    )
    assert re.search(r'^\[NvApi\][\s\S]*?^DisableOTA=auto\b', sources['ini'], re.M), 'DisableOTA=auto missing in [NvApi]'
    assert 'GAME_SETTING(DisableOTA);' in sources['game_configs']


def assemble_unit(hooks_text: str, config_h_text: str, game_configs_text: str, state_text: str) -> str:
    has_default = extract_block(config_h_text, 'enum HasDefaultValue') + ';'
    custom_opt = extract_block(
        config_h_text, 'template <class T, HasDefaultValue defaultState = WithDefault> class CustomOptional'
    ) + ';'
    disable_ota_line = next(
        line.strip() for line in config_h_text.splitlines() if 'CustomOptional<bool> DisableOTA' in line
    )

    setting_struct = extract_block(game_configs_text, 'template <auto Member> struct Setting') + ';'
    game_macro_start = game_configs_text.index('#define GAME_SETTING(member)')
    game_macro_end = game_configs_text.index('\n\n', game_macro_start)
    game_macro = game_configs_text[game_macro_start:game_macro_end]
    game_slice = setting_struct + '\n' + game_macro + '\nGAME_SETTING(DisableOTA);\n#undef GAME_SETTING'

    fg_in_decl, fg_inputs = extract_enum(state_text, 'FGInput')
    fg_out_decl, fg_outputs = extract_enum(state_text, 'FGOutput')
    assert {'NoFG', 'DLSSG', 'NvngxFG', 'Upscaler'} <= set(fg_inputs)
    assert {'NoFG', 'DLSSG', 'FSRFG', 'XeFG'} <= set(fg_outputs)

    enum_arrays = (
        'const FGInput kAllInputs[] = { ' + ', '.join(f'FGInput::{x}' for x in fg_inputs) + ' };\n    '
        'const FGOutput kAllOutputs[] = { ' + ', '.join(f'FGOutput::{x}' for x in fg_outputs) + ' };'
    )

    hkslinit = ''.join(extract_block(hooks_text, 'static bool ' + name) + '\n' for name in (
        'RefusesNewerPlugins(uint32_t applicationId)',
        'InterposerHasHook(const std::wstring& interposerPath, std::string_view hookName)')) + extract_block(
        hooks_text, 'sl::Result StreamlineHooks::hkslInit(const sl::Preferences& pref, uint64_t sdkVersion)'
    )

    fakes = read_text(HERE / 'fakes.h')
    fakes = fakes.replace('// @CUSTOM_OPTIONAL@', has_default + '\n\n' + custom_opt)
    fakes = fakes.replace('// @FG_ENUMS@', fg_in_decl + '\n\n' + fg_out_decl)
    fakes = fakes.replace('// @DISABLE_OTA_MEMBER@', disable_ota_line)

    cases = read_text(HERE / 'cases.cpp')
    cases = cases.replace('// @GAME_CONFIG_SETTING@', game_slice)
    cases = cases.replace('// @HKSLINIT_BODY@', hkslinit)
    cases = cases.replace('// @ENUM_ARRAYS@', enum_arrays)
    return fakes, cases


def build_and_run(hooks_text: str, config_h_text: str, game_configs_text: str, state_text: str, work: Path) -> tuple[int, int, str]:
    fakes_out, cases_out = assemble_unit(hooks_text, config_h_text, game_configs_text, state_text)
    work.mkdir(parents=True, exist_ok=True)
    (work / 'pch.h').write_text(read_text(HERE / 'pch.h'))
    (work / 'fakes.h').write_text(fakes_out)
    cpp = work / 'cases.cpp'
    binary = work / 'cases'
    cpp.write_text(cases_out)

    flags = [f if f != str(HERE) else str(work) for f in CXX_FLAGS]
    built = subprocess.run(flags + [str(cpp), '-o', str(binary)], capture_output=True, text=True)
    if built.returncode != 0:
        return built.returncode, -1, built.stderr
    ran = subprocess.run([str(binary), str(work / 'fs')], capture_output=True, text=True)
    return 0, ran.returncode, ran.stdout + ran.stderr


def move_ota_after_dlssg_return(hooks_text: str) -> str:
    """Re-plant the 883633be ordering bug: move the DisableOTA block after the DLSS-G early return."""
    init = extract_block(hooks_text, 'sl::Result StreamlineHooks::hkslInit(const sl::Preferences& pref, uint64_t sdkVersion)')
    ota_sig = 'if (Config::Instance()->DisableOTA.value_or_default())'
    assert init.count(ota_sig) == 1, 'expected one DisableOTA block in hkslInit'

    ota_start = init.index(ota_sig)
    # Match balanced parentheses of the `if (...)` condition, then capture a braced block or single statement.
    paren_open = init.index('(', ota_start)
    p_depth = 0
    after_cond = paren_open
    for i in range(paren_open, len(init)):
        p_depth += (init[i] == '(') - (init[i] == ')')
        if p_depth == 0:
            after_cond = i
            break
    tail = init[after_cond + 1:]
    stripped = tail.lstrip()
    lead_ws = len(tail) - len(stripped)
    body_pos = after_cond + 1 + lead_ws
    if init[body_pos] == '{':
        depth = 0
        end_pos = body_pos
        for i in range(body_pos, len(init)):
            depth += (init[i] == '{') - (init[i] == '}')
            if depth == 0:
                end_pos = i + 1
                break
    else:
        end_pos = init.index(';', body_pos) + 1

    ota_block = init[ota_start:end_pos]
    dlssg_block = extract_block(
        init,
        'if (State::Instance().activeFgInput == FGInput::DLSSG || State::Instance().activeFgOutput == FGOutput::DLSSG)',
    )
    assert init.index(ota_block) < init.index(dlssg_block), 'DisableOTA is already after the DLSS-G block'

    without_ota = init[:ota_start] + init[end_pos:]
    dlssg_end = without_ota.index(dlssg_block) + len(dlssg_block)
    mutated_init = without_ota[:dlssg_end] + '\n\n    ' + ota_block + without_ota[dlssg_end:]
    return hooks_text.replace(init, mutated_init, 1)


def main() -> int:
    sources = {
        'hooks': read_text(SL_HOOKS),
        'proxy': read_text(SL_PROXY),
        'config_h': read_text(CONFIG_H),
        'config_cpp': read_text(CONFIG_CPP),
        'game_configs': read_text(GAME_CONFIGS),
        'ini': read_text(SHIPPED_INI),
        'state': read_text(STATE_H),
    }

    with tempfile.TemporaryDirectory(prefix='retoque-sl-disable-ota-') as tmp:
        tmp_path = Path(tmp)

        # Run the compiled production hkslInit slice FIRST so pre-fix trees report the actual runtime failure too.
        build_rc, run_rc, output = build_and_run(
            sources['hooks'], sources['config_h'], sources['game_configs'], sources['state'], tmp_path / 'prod'
        )
        if build_rc != 0:
            sys.stderr.write(f'FAIL: production hkslInit slice failed to compile:\n{output}\n')
            return 1
        if run_rc != 0:
            sys.stderr.write(output)
            return 1
        print(output.strip())

        # Verify source ordering and Streamline/Config wiring guards.
        check_sources(sources)
        print('PASS: source ordering guards (hkslInit before every return, StreamlineProxy, Config/GameConfigs round-trip)')

        # Runtime C++ mutants: every mutant must compile cleanly and fail the C++ assertions at run time.
        init_body = extract_block(
            sources['hooks'], 'sl::Result StreamlineHooks::hkslInit(const sl::Preferences& pref, uint64_t sdkVersion)'
        )
        cpp_mutants: dict[str, str] = {
            'after-dlssg-return': move_ota_after_dlssg_return(sources['hooks']),
            'only-allow-ota': sources['hooks'].replace(
                init_body,
                re.sub(r'[^\n]*eLoadDownloadedPlugins[^\n]*', lambda m: re.sub(r'sl::PreferenceFlags::eLoadDownloadedPlugins', 'sl::PreferenceFlags::eAllowOTA', m.group(0)), init_body, count=1),
                1,
            ),
            'only-load-downloaded': sources['hooks'].replace(
                init_body,
                re.sub(r'[^\n]*eAllowOTA[^\n]*', lambda m: re.sub(r'sl::PreferenceFlags::eAllowOTA', 'sl::PreferenceFlags::eLoadDownloadedPlugins', m.group(0)), init_body, count=1),
                1,
            ),
            'unconditional-clear': sources['hooks'].replace(
                init_body,
                init_body.replace('if (Config::Instance()->DisableOTA.value_or_default())', 'if (true)', 1),
                1,
            ),
            'never-clear': sources['hooks'].replace(
                init_body,
                init_body.replace('if (Config::Instance()->DisableOTA.value_or_default())', 'if (false)', 1),
                1,
            ),
            'keep-dlssg-feature': sources['hooks'].replace(
                init_body,
                init_body.replace('std::erase(localFeaturesToLoad, sl::kFeatureDLSS_G);', '(void) localFeaturesToLoad;', 1),
                1,
            ),
            'only-fg-input-dlssg': sources['hooks'].replace(
                init_body,
                init_body.replace(
                    'State::Instance().activeFgInput == FGInput::DLSSG || State::Instance().activeFgOutput == FGOutput::DLSSG',
                    'State::Instance().activeFgInput == FGInput::DLSSG',
                    1,
                ),
                1,
            ),
        }

        for idx, (name, mutated_hooks) in enumerate(cpp_mutants.items()):
            assert mutated_hooks != sources['hooks'], f'C++ mutant {name!r} did not modify hooks'
            b_rc, r_rc, m_out = build_and_run(
                mutated_hooks, sources['config_h'], sources['game_configs'], sources['state'], tmp_path / f'mutant_{idx}'
            )
            assert b_rc == 0, f'C++ mutant {name!r} failed to compile:\n{m_out}'
            assert r_rc != 0, f'C++ mutant {name!r} survived runtime checks'
        print(f'PASS: {len(cpp_mutants)} C++ runtime mutants compiled and failed')

        # Source-guard mutants: including moving DisableOTA after the DLSS-G early return and breaking proxy/config guards.
        source_mutants = {
            'ota-after-dlssg-return': ('hooks', sources['hooks'], cpp_mutants['after-dlssg-return']),
            'proxy-missing-allow-ota': (
                'proxy', 'pref.flags &= ~sl::PreferenceFlags::eAllowOTA;', '// removed eAllowOTA'
            ),
            'proxy-missing-downloaded': (
                'proxy', 'pref.flags &= ~sl::PreferenceFlags::eLoadDownloadedPlugins;', '// removed eLoadDownloadedPlugins'
            ),
            'config-read-missing': (
                'config_cpp', 'DisableOTA.set_from_config(readBool("NvApi", "DisableOTA"));', ''
            ),
            'config-save-missing': (
                'config_cpp',
                'ini.SetValue("NvApi", "DisableOTA", GetBoolValue(Instance()->DisableOTA.value_for_config()).c_str());',
                '',
            ),
            'ini-missing': ('ini', 'DisableOTA=auto', ''),
            'game-configs-missing': ('game_configs', 'GAME_SETTING(DisableOTA);', ''),
        }
        for name, spec in source_mutants.items():
            mutated = dict(sources)
            key, old, new = spec
            assert old in mutated[key], f'source mutant {name!r} anchor missing'
            mutated[key] = mutated[key].replace(old, new, 1)
            assert mutated[key] != sources[key], f'source mutant {name!r} made no change'
            try:
                check_sources(mutated)
            except (AssertionError, ValueError):
                continue
            raise SystemExit(f'FAIL: source mutant {name!r} escaped check_sources')
        print(f'PASS: {len(source_mutants)} source wiring mutants rejected')

    return 0


if __name__ == '__main__':
    raise SystemExit(main())
