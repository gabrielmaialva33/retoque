#!/usr/bin/env python3
"""Compile pure production rules and the real WndProc against minimal host fakes."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent

def body(text, anchor):
    start = text.index(anchor)
    end = text.index('\n}', start) + 2
    return text[start:end]

messages = (ROOT / 'OptiScaler/menu/input/input_system_messages.cpp').read_text()
wndproc = body(messages, 'LRESULT CALLBACK OptiInputWndProc(')
# Regression guard also fails before either new header is available.
assert 'WM_NCDESTROY' in wndproc, 'destroyed HWND retains OriginalWndProcs entry'
overlay = (ROOT / 'OptiScaler/menu/menu_overlay_dx.cpp').read_text()


def overlay_lock_contract(text):
    present = body(text, 'void MenuOverlayDx::Present(')
    try_lock = 'std::unique_lock menuLock(_menuMutex, std::try_to_lock);'
    contested = 'if (!menuLock.owns_lock())'
    overlay_lock = 'std::lock_guard overlayLock(g_dx12OverlayMutex)'
    assert present.index(try_lock) < present.index(contested)
    assert present.index(contested) < present.index('return;', present.index(contested)) < present.index(overlay_lock)
    claim, renewed = 'if (MenuOnOtherWindow(hWnd))', '_lastMenuPresent = std::chrono::steady_clock::now();'
    assert present.index(overlay_lock) < present.index('if (hWnd == nullptr)') < present.index(claim)
    # A refused window returns before it renews the owner's lease or gets near the renderer
    assert present.index(claim) < present.index('return;', present.index(claim)) < present.index(renewed)
    assert present.index(renewed) < present.index('pDevice->QueryInterface')
    assert 'std::scoped_lock menuLock' not in present

    cleanup = body(text, 'void MenuOverlayDx::CleanupRenderTarget(')
    cleanup_lock = 'std::lock_guard menuLock(_menuMutex);'
    assert cleanup.index('fg->Deactivate();') < cleanup.index(cleanup_lock) < cleanup.index(overlay_lock)

    theme = body(text, 'void MenuOverlayDx::ApplyThemeStyle()')
    assert theme.index(cleanup_lock) < theme.index('MenuOverlayBase::ApplyThemeStyle();')


overlay_lock_contract(overlay)
# Reverting either half of the reconciliation must fail: a blocking Present or a cleanup lock across FG deactivation.
for name, mutant in (
        ('blocking Present', overlay.replace('std::unique_lock menuLock(_menuMutex, std::try_to_lock);',
                                             'std::scoped_lock menuLock(_menuMutex);')),
        ('cleanup lock across FG deactivation', overlay)):
    if name.startswith('cleanup'):
        cleanup = body(overlay, 'void MenuOverlayDx::CleanupRenderTarget(')
        lock_line = '    std::lock_guard menuLock(_menuMutex);\n'
        moved = cleanup.replace(lock_line, '')
        moved = moved.replace('    LOG_FUNC();\n', '    LOG_FUNC();\n\n' + lock_line, 1)
        mutant = overlay.replace(cleanup, moved)
    try:
        overlay_lock_contract(mutant)
    except (AssertionError, ValueError):
        print('PASS: DX overlay mutant rejected: ' + name)
    else:
        raise SystemExit('FAIL: DX overlay mutant survived: ' + name)

claim = body(overlay, 'static bool MenuOnOtherWindow(HWND hWnd)')
window = (ROOT / 'OptiScaler/menu/input/input_system_window.cpp').read_text()
install = body(window, 'bool InstallWindowSubclass(HWND hwnd)')
assert install.index('it->second != currentWndProc') < install.index('SetWindowLongPtrW')
menu = (ROOT / 'retoque/dlssnr/DlssNr_Menu.cpp').read_text()
collect = body(menu, 'static DlssNr::StatusPage::Inputs CollectStatusInputs(Config* config)')
assert collect.index('if (!in.enabled)') < collect.index('DlssNr::IsRunningVk()')
for source in ('IsRunningVk()', 'IsRunning()', 'FailureReason()', 'HookStatus()', 'Dx11RouteReport()',
               'NativeDx11SceneStatus()', 'WorkingScale()', 'RRWorkingScale()', 'CadenceStatus()',
               'DlssNrModelFileAtStart()', 'DlssNrPasses.value_or_default()', 'DlssNrCadence.value_or_default()'):
    assert source in collect, source
for forbidden in ('NgxInfo::Describe(', 'ModelFile::Find(', 'RetryAfterFailure(', 'SetEnabled(', 'SettingsContractText('):
    assert forbidden not in collect, forbidden
render = body(menu, 'void RenderStatus(Config* config)')
assert 'StatusPage::Rows(CollectStatusInputs(config))' in render
assert 'TextWrapped' in render and 'Button' not in render and 'Checkbox' not in render
common = (ROOT / 'OptiScaler/menu/menu_common.cpp').read_text()
assert 'ScopedCard::Shows("status_nr")' in common and 'DlssNr::RenderStatus(config)' in common
assert '{ "status_nr", "Status", "Neural Rendering", nullptr, RenderStatusInfo }' in common
status_unit = ((HERE / 'status_fakes.h').read_text() + '\nnamespace DlssNr {\n' + collect + '\n' + render + '\n}\n' + (HERE / 'status_main.h').read_text())
unit = (HERE / 'cases.cpp').read_text() + '\n' + claim + '\n' + (HERE / 'window_cases.h').read_text() + '\n' + body(messages, 'static WNDPROC OriginalWndProcLocked(HWND hwnd)') + '\n' + wndproc + '\n' + status_unit + '\n' + (HERE / 'main.cpp').read_text()
policy = (ROOT / 'retoque/menu/MenuWindowOwnerPolicy.h').read_text()


def run(folder, name, policy):
    # The unit reads the policy from its own folder first, so a mutant replaces only that header
    folder = Path(folder) / name
    (folder / 'menu').mkdir(parents=True)
    (folder / 'menu/MenuWindowOwnerPolicy.h').write_text(policy)
    cpp, binary = folder / 'unit.cpp', folder / 'unit'
    cpp.write_text(unit.replace('#pragma once', ''))
    subprocess.run(['g++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread',
                    '-I', str(folder), '-I', str(ROOT / 'retoque'), '-I', str(HERE), str(cpp), '-o', str(binary)], check=True)
    return subprocess.run([str(binary)], capture_output=True, text=True)


# Each rule on its own: without it, or in another order, a window takes or loses the menu wrongly
MUTANTS = {
    'FG window waits for the lease': ('        if (windows.otherHasFG)\n            return false;\n', ''),
    'parent takes the menu from its FG child': ('        if (leased)\n            return true;\n', ''),
    'child takes the menu': ('    if (windows.otherInsideOwner)\n        return true;\n', ''),
    'parent waits for its child': ('    if (windows.ownerInsideOther)\n        return false;\n', ''),
    'no lease': ('    return leased;', '    return false;'),
}
with tempfile.TemporaryDirectory(prefix='menu-status-owner-') as folder, ThreadPoolExecutor(3) as pool:
    jobs = {None: pool.submit(run, folder, 'production', policy)}
    for index, (name, (rule, replacement)) in enumerate(MUTANTS.items()):
        assert policy.count(rule) == 1, name
        jobs[name] = pool.submit(run, folder, f'mutant{index}', policy.replace(rule, replacement))
    result = jobs.pop(None).result()
    print(result.stdout + result.stderr, end='')
    if result.returncode:
        raise SystemExit('FAIL: menu ownership, WndProc or NR Status')
    for name, job in jobs.items():
        mutant = job.result()
        if mutant.returncode == 0 or 'CheckMenuWindows' not in mutant.stderr:
            raise SystemExit(f'FAIL: menu window mutant survived: {name}\n{mutant.stderr}')
        print('PASS: menu window mutant rejected: ' + name)

# The FG tab's OFF line: the production rule, and the menu that feeds it
fg_rule = (ROOT / 'retoque/menu/FgOffReason.h').read_text()


def run_fg(folder, name, rule):
    folder = Path(folder) / name
    (folder / 'menu').mkdir(parents=True)
    (folder / 'menu/FgOffReason.h').write_text(rule)
    subprocess.run(['g++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-I', str(folder),
                    str(HERE / 'fg_off_reason.cpp'), '-o', str(folder / 'unit')], check=True)
    return subprocess.run([str(folder / 'unit')], capture_output=True, text=True)


FG_MUTANTS = {
    'switch before the upscaler': ('if (facts.needsUpscaler && !facts.upscalerRunning)', 'if (false)'),
    'every input waits for an upscaler': ('facts.needsUpscaler && ', ''),
    'no swapchain unnoticed': ('if (!facts.ownsSwapchain)', 'if (false)'),
    'switch off unnoticed': ('if (!facts.enabled)', 'if (false)'),
    'Nvngx input asked for an output': (' && !inputWorksAlone', ' && (inputWorksAlone || true)'),
}
with tempfile.TemporaryDirectory(prefix='fg-off-reason-') as folder, ThreadPoolExecutor(3) as pool:
    production = pool.submit(run_fg, folder, 'production', fg_rule)
    jobs = {}
    for index, (name, (rule, replacement)) in enumerate(FG_MUTANTS.items()):
        assert fg_rule.count(rule) == 1, name
        jobs[name] = pool.submit(run_fg, folder, f'mutant{index}', fg_rule.replace(rule, replacement))
    result = production.result()
    print(result.stdout + result.stderr, end='')
    if result.returncode:
        raise SystemExit('FAIL: FG off reasons')
    for name, job in jobs.items():
        if job.result().returncode == 0:
            raise SystemExit('FAIL: FG off reason mutant survived: ' + name)
        print('PASS: FG off reason mutant rejected: ' + name)

fg_status = body(common, 'static void RenderFGStatus(State& state, Config* config, IFeature* currentFeature)')
assert fg_status.index('"OFF"') < fg_status.index('if (!gameSends)') < fg_status.index('FgMenu::OffReason(facts)')
skip = fg_status.index('state.fgSettingsChanged || input == FGInput::NoFG || input == FGInput::NvngxFG')
assert skip < fg_status.index('return;', skip) < fg_status.index('FgMenu::OffFacts facts')
for fact in ('ownsSwapchain = state.FGSwapchainExists()', 'needsUpscaler = input == FGInput::Upscaler',
             '!currentFeature->IsFrozen()', 'followsGame = config->FGFollowsGame()',
             'enabled = config->IsFGEnabled()', 'fg->IsActive() || fg->IsPaused()'):
    assert fact in fg_status, fact
selection = body(common, 'void MenuCommon::RenderFrameGenerationSelection(')
assert selection.index('state.fgSettingsChanged =') < selection.index('FgMenu::PairReason(') < selection.index('RenderFGStatus(state, config, ctx.currentFeature)')
print('PASS: menu ownership, WndProc destruction, NR Status and FG off reason rules/wiring')
