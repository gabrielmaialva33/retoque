#!/usr/bin/env python3
"""Compile the XeFG foreign-present policy and check its production hook placement."""
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

with tempfile.TemporaryDirectory(prefix="retoque-xefg-foreign-present-") as folder:
    cpp = Path(folder) / "cases.cpp"
    binary = Path(folder) / "cases"
    subprocess.run([
        "g++", "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer",
        "-I", str(ROOT / "retoque"), str(HERE / "cases.cpp"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)

hooks = (ROOT / "OptiScaler/hooks/FG_Hooks.cpp").read_text()
if "#include <hooks/FgForeignPresentPolicy.h>" not in hooks:
    raise SystemExit("FAIL: FG_Hooks.cpp does not include the fork-owned policy")
start = hooks.index("HRESULT FGHooks::FGPresent(IDXGISwapChain* This")
end = hooks.index("ULONG FGHooks::hkFGRelease(", start)
body = hooks[start:end]

xefg = body.index("const bool xefgOutput = state.activeFgOutput == FGOutput::XeFG;")
gate = body.index("if (xefgOutput && !state.isShuttingDown)")
cache = body.index("static thread_local FgForeignPresentPolicy::AliasCache aliasCache;")
same = body.index("FgForeignPresentPolicy::SameObject(")
query = body.index("QueryInterface(IID_PPV_ARGS(&identity))")
release = body.index("identity->Release();")
log = body.index("if (newAlias)")
check = body.index("FgForeignPresentPolicy::PassThrough(state.isShuttingDown, xefgOutput, registeredSwapchain)")
if not xefg < gate < cache < same < query < release < log < check:
    raise SystemExit("FAIL: COM identity is not resolved only for live XeFG output before the pass-through decision")
if "if (state.isShuttingDown)" in body:
    raise SystemExit("FAIL: the old shutdown-only block bypasses the policy")
for original in (
    "return o_FGSCPresent(This, SyncInterval, Flags);",
    "return o_FGSCPresent1((IDXGISwapChain1*) This, SyncInterval, Flags, pPresentParameters);",
):
    if original not in body[check:]:
        raise SystemExit("FAIL: foreign presents no longer retain the caller's interval and flags")

last_flags = body.index("_lastPresentFlags = Flags;")
borderless = body.index("if (_borderlessPending)")
if not check < last_flags < borderless:
    raise SystemExit("FAIL: flags or borderless work happens before the foreign-present return")
for later in (
    "state.fgLastFrame++;",
    "fg->Mutex.lock(2);",
    "fg->Present();",
    "ApplyForcedVsync(This, SyncInterval, Flags);",
    "FrameLimit::sleep(",
    "SynthMotion::Handoff::BeginBaseFrame();",
    "FeedSynthD3D12(This, state.currentFG);",
    "FinishSynthD3D12(This, state.currentFG);",
    "DlssNr::RunPresentPass(",
    "InputCommon::fg_game_present(",
):
    at = body.index(later)
    if at < check:
        raise SystemExit("FAIL: FG/NR/pacing work precedes the foreign-present return: " + later)

for entry, skip in (("HRESULT FGHooks::hkFGPresent(IDXGISwapChain* This", "_skipPresent"),
                    ("HRESULT FGHooks::hkFGPresent1(IDXGISwapChain1* This", "_skipPresent1")):
    position = hooks.index(entry)
    if f"if ({skip})" not in hooks[position:position + 500]:
        raise SystemExit("FAIL: XeFG's internal-present skip changed: " + skip)
print("PASS: FGPresent wiring keeps every FG/NR/V-Sync/limiter action after foreign-present pass-through")
