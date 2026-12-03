#!/usr/bin/env python3
"""Barrier-list equivalence for [DlssNr] LeanBarriers against the live sources.

Compiles the verbatim D3D12 BarrierBatch header and the verbatim Vulkan Transition/TransitionBatch
bodies (extracted from DlssNrFeature_Vk.cpp) against host stubs, then checks:

1. lean == false is byte-identical to the legacy single-call path: the D3D12 header's per-transition
   ResourceBarrier(1) equals the extracted legacy Barrier(), and the Vulkan batch's per-item
   Transition() equals the extracted Transition().
2. lean == true merges only adjacent transitions: the flattened barrier list and its order are
   exactly the legacy list, grouped at Flush boundaries, with no-op transitions skipped.
3. Capacity flush: 17 transitions on lean go out as two calls (16 + 1).
4. Source guards: the default Config value is false, the lean-off emission sites are present, and the
   merged-flush call sites are present.

This is a logic test, not a GPU test: the real Windows/Vulkan interfaces are checked by the Release
build, and GPU behavior still requires native Windows validation.
"""
from __future__ import annotations

import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
HERE = pathlib.Path(__file__).resolve().parent


def fail(message: str) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    raise SystemExit(1)


def body(source: str, signature: str, label: str) -> str:
    start = source.find(signature)
    if start < 0:
        fail(f"{signature!r} not found in {label}")
    open_brace = source.index("{", start)
    depth = 0
    i = open_brace
    while i < len(source):
        if source.startswith("//", i):
            newline = source.find("\n", i)
            i = len(source) if newline < 0 else newline + 1
            continue
        c = source[i]
        if c in ("\"", "'"):
            i += 1
            while i < len(source) and source[i] != c:
                i += 2 if source[i] == "\\" else 1
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return source[start : i + 1]
        i += 1
    fail(f"unbalanced braces after {signature!r} in {label}")
    return ""


def struct_body(source: str, signature: str, label: str) -> str:
    start = source.find(signature)
    if start < 0:
        fail(f"{signature!r} not found in {label}")
    open_brace = source.index("{", start)
    depth = 0
    i = open_brace
    while i < len(source):
        c = source[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                end = source.index(";", i)
                return source[start : end + 1]
        i += 1
    fail(f"unbalanced braces after {signature!r} in {label}")
    return ""


# --- Verbatim production snippets -------------------------------------------------------------
dx12_header = (ROOT / "retoque/shaders/dlssnr/DlssNr_Dx12_LeanBarriers.h").read_text(encoding="utf-8")
if "#include <d3d12.h>" not in dx12_header or "class BarrierBatch" not in dx12_header:
    fail("DlssNr_Dx12_LeanBarriers.h no longer holds the BarrierBatch header")

resources_cpp = (ROOT / "retoque/shaders/dlssnr/DlssNr_Dx12_Resources.cpp").read_text(encoding="utf-8")
legacy_barrier = body(resources_cpp,
                      "void Barrier(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* res, "
                      "D3D12_RESOURCE_STATES from,",
                      "DlssNr_Dx12_Resources.cpp")

vk_cpp = (ROOT / "retoque/dlssnr/DlssNrFeature_Vk.cpp").read_text(encoding="utf-8")
owned_image = struct_body(vk_cpp, "struct OwnedImage", "DlssNrFeature_Vk.cpp")
vk_transition = body(vk_cpp, "void Transition(VkCommandBuffer cmd, OwnedImage& img, VkImageLayout to)",
                     "DlssNrFeature_Vk.cpp")
batch_item = struct_body(vk_cpp, "struct TransitionBatchItem", "DlssNrFeature_Vk.cpp")
vk_batch = body(vk_cpp,
                "void TransitionBatch(VkCommandBuffer cmd, bool lean, "
                "std::initializer_list<TransitionBatchItem> items)",
                "DlssNrFeature_Vk.cpp")

# --- Source guards -----------------------------------------------------------------------------
config_h = (ROOT / "OptiScaler/Config.h").read_text(encoding="utf-8-sig")
if re.search(r"DlssNrLeanBarriers\s*\{\s*false\s*\}", config_h) is None:
    fail("DlssNrLeanBarriers default is not false")
for guard, label in (
    ("ResourceBarrier(_count, _pending)", "DlssNr_Dx12_LeanBarriers.h merged flush"),
    ("ResourceBarrier(1, &b)", "DlssNr_Dx12_LeanBarriers.h lean-off path"),
    ("kMaxBarriers = 16", "DlssNr_Dx12_LeanBarriers.h capacity"),
    ("Transition(cmd, *item.image, item.to);", "TransitionBatch lean-off path"),
    ("vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,",
     "TransitionBatch merged flush"),
):
    if guard not in vk_batch and guard not in dx12_header:
        fail(f"source guard {guard!r} missing ({label})")

harness = (HERE / "cases.cpp").read_text(encoding="utf-8")
# The inlined header's include guard would sit in the main translation unit; drop that one line.
dx12_inline = dx12_header.replace("#pragma once\n", "", 1)
replacements = {
    "// @@D3D12_HEADER@@": dx12_inline,
    "// @@LEGACY_BARRIER@@": legacy_barrier,
    "// @@VK_SNIPPETS@@": f"{owned_image}\n\n{vk_transition}\n\n{batch_item}\n\n{vk_batch}",
}
for marker, snippet in replacements.items():
    if marker not in harness:
        fail(f"missing marker {marker} in cases.cpp")
    harness = harness.replace(marker, snippet)

with tempfile.TemporaryDirectory(prefix="nr-lean-barriers-") as temp_dir:
    temp = pathlib.Path(temp_dir)
    (temp / "d3d12.h").write_text((HERE / "d3d12.h").read_text(), encoding="utf-8")
    (temp / "vulkan_stub.h").write_text((HERE / "vulkan_stub.h").read_text(), encoding="utf-8")
    generated = temp / "cases.cpp"
    binary = temp / "test"
    generated.write_text(harness, encoding="utf-8")
    subprocess.run(
        [
            "g++",
            "-std=c++20",
            "-O1",
            "-g",
            "-fsanitize=address,undefined",
            "-fno-omit-frame-pointer",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I",
            str(temp),
            str(generated),
            "-o",
            str(binary),
        ],
        check=True,
    )
    subprocess.run([str(binary)], check=True)

print("PASS: LeanBarriers emits the legacy barrier list byte-for-byte when off, and the same ordered list merged at "
      "flush points when on")
