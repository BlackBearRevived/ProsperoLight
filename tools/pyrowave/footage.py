#!/usr/bin/env python3
# ProsperoLight - 120 Hz withheld-picture regression benchmark for PyroWave.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the offscreen Vulkan fixture for test_post_decode.py."""
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]
def build(program, nv12=False):
    granite = ROOT / ".deps/pyrowave/Granite/third_party"
    compiler = shutil.which("clang++-18") or shutil.which("clang++")
    if not compiler:
        raise RuntimeError("Clang with C++20 required")
    extra = []
    if nv12:
        extra.extend(["-DPROSPEROLIGHT_POST_DECODE_FRAMEGEN=1",
                      "src/pyrowave/video/nv12_source.cpp"])
    subprocess.run([
        compiler, "-std=c++20", "-O2", "-ffunction-sections", "-fdata-sections",
        "-Wl,--gc-sections", "-DPROSPEROLIGHT_PYROWAVE_PROBE=1", "-Iinclude", "-Isrc",
        "-Ithird_party/ps5-homebrew-ui/src", "-Ithird_party/moonlight-common-c/src",
        "-I.deps/pyrowave/pyrowave", f"-I{granite}/volk",
        f"-I{granite}/khronos/vulkan-headers/include",
        "tests/pyrowave/pan_vulkan.cpp", "src/pyrowave/vulkan/vulkan_context.cpp",
        "src/pyrowave/video/pan_gpu.cpp", "src/pyrowave/video/pyrowave_renderer.cpp",
        *extra, "third_party/ps5-homebrew-ui/src/gfx/font.cpp", "-ldl", "-pthread", "-o", program,
    ], cwd=ROOT, check=True)
