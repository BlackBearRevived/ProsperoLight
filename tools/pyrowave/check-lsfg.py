#!/usr/bin/env python3
# ProsperoLight - Repeatable Linux checks for the opt-in native Vulkan 2x path.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run from a prepared checkout after make test. Supply a private DLL, never bundle it."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
GRANITE = Path(".deps/pyrowave/Granite/third_party")
CRYPTO = Path("build/tests/host-mbedtls/library/libmbedcrypto.a")
CHECKS = ["lsfg_modules", "lsfg", "lsfg_display", "lsfg_present"]


def build(name, cxx, upscale=None):
    exe = ROOT / "build/tests" / name
    flags = ["-O2", "-std=c++20", "-Ithird_party/mbedtls/include", "-Iinclude", "-Isrc",
             "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
    if upscale is not None:
        flags.extend([f"-DPROSPEROLIGHT_UPSCALE={int(bool(upscale))}",
                      f"-DPROSPEROLIGHT_UPSCALE_DEFAULT={upscale}"])
        exe = exe.with_name(f"{name}-{upscale}")
    sources = [f"tests/pyrowave/{name}.cpp"]
    libs = [CRYPTO]
    if name == "lsfg_modules":
        flags.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"])
    elif name == "lsfg":
        libs.append("-lvulkan")
    else:
        flags.extend(["-DPROSPEROLIGHT_PYROWAVE_PROBE=1", "-DPROSPEROLIGHT_POST_DECODE_FRAMEGEN=1",
                      "-DPROSPEROLIGHT_LSFG=1", "-Ithird_party/ps5-homebrew-ui/src",
                      "-Ithird_party/moonlight-common-c/src", "-I.deps/pyrowave/pyrowave",
                      f"-I{GRANITE}/volk", f"-I{GRANITE}/khronos/vulkan-headers/include"])
        sources.extend(["src/pyrowave/vulkan/vulkan_context.cpp",
                        "src/pyrowave/video/nv12_source.cpp", "src/pyrowave/video/pan_gpu.cpp",
                        "src/pyrowave/video/pyrowave_renderer.cpp", "third_party/ps5-homebrew-ui/src/gfx/font.cpp"])
        if name == "lsfg_present":
            flags.extend(["-Isrc/pyrowave/video", "-Wl,--wrap=fopen,--wrap=clock_gettime"])
            sources.append("src/pyrowave/video/pyrowave_video_backend.cpp")
        libs.extend(["-ldl", "-pthread"])
    subprocess.run([cxx, *flags, *sources, *libs, "-o", exe], cwd=ROOT, check=True)
    return exe


def check_loader(exe, dll):
    subprocess.run([exe, dll], check=True)
    with tempfile.TemporaryDirectory(prefix="lsfg-reader-") as work:
        sample = Path(work) / "invalid.bin"
        for n in (None, 0, dll.stat().st_size-1, dll.stat().st_size+1, dll.stat().st_size):
            if n is not None:
                with sample.open("wb") as dst:
                    dst.truncate(n)
            bad = subprocess.run([exe, sample], capture_output=True)
            if bad.returncode != 1 or b"Sanitizer" in bad.stderr:
                raise RuntimeError(f"Resource reader accepted or crashed on invalid input of size {n}")
        # The size check alone must never admit a file that changed after launch.
        modified = bytearray(dll.read_bytes())
        modified[len(modified)//2] ^= 1
        sample.write_bytes(modified)
        bad = subprocess.run([exe, sample], capture_output=True)
        if bad.returncode != 1 or b"Sanitizer" in bad.stderr:
            raise RuntimeError("Resource reader failed the one-bit mutation check")
    print("Missing file, invalid length, wrong digest and one-bit mutation rejected", flush=True)


def run(exe, args, env):
    proc = subprocess.run([exe, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          env=env, text=True, timeout=480)
    print(proc.stdout.rstrip(), flush=True)
    proc.check_returncode()
    if re.search(r"VUID-|Validation (?:Warning|Error)|SYNC-HAZARD", proc.stdout, re.I):
        raise RuntimeError(f"Vulkan validation diagnostics from {exe.name}")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--luma-pairs", type=Path, help="optional file of 2160p reference and 1080p decoded Y pairs")
    cli.add_argument("--ls1-cache", type=Path, help="also check both LS1 networks with a personal cache")
    cli.add_argument("--upscale", action="store_true", help="compare 4K SDR filters with the 1080p presenter")
    cli.add_argument("--dll", required=True, type=Path, help="path to your own Steam Lossless.dll")
    cli.add_argument("--archive", type=Path, help="local pinned Eden archive for offline builds")
    cli.add_argument("--validation", action="store_true", help="require Vulkan validation and sync checks")
    cli.add_argument("--build-replay", action="store_true", help="also build the paired-frame scoring fixture")
    args = cli.parse_args()
    cxx = shutil.which("clang++-18") or shutil.which("clang++")
    if not cxx or not sys.platform.startswith("linux"):
        cli.error("run with Clang on Linux or WSL")
    if not (ROOT / CRYPTO).is_file():
        cli.error("run make test first to build the host crypto library")
    dll = args.dll.resolve(strict=True)
    prepare = [sys.executable, ROOT / "tools/pyrowave/prepare-lsfg.py"]
    if args.archive:
        prepare.append(args.archive.resolve(strict=True))
    subprocess.run(prepare, cwd=ROOT, check=True)
    for name in ("scene", "display"):
        subprocess.run(["spirv-val", "--target-env", "vulkan1.3", ROOT / f"build/lsfg/{name}.spv"],
                       check=True)
    env = os.environ.copy()
    if args.validation:
        env.update(VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation", VK_LAYER_VALIDATE_SYNC="1")
    env.pop("PL_TEST_LS1", None)
    if args.ls1_cache:
        if not args.upscale:
            cli.error("--ls1-cache requires --upscale")
        env["PL_TEST_LS1"] = str(args.ls1_cache.resolve(strict=True))
    if args.luma_pairs:
        if not args.upscale:
            cli.error("--luma-pairs requires --upscale")
        env["PL_TEST_LUMA_PAIRS"] = str(args.luma_pairs.resolve(strict=True))
    if args.upscale:
        subprocess.run(["make", "UPSCALE=fsr", "upscale-source"], cwd=ROOT, check=True)
        with tempfile.TemporaryDirectory(prefix="pl-4k-") as work:
            ref = Path(work) / "frames.bgra"
            programs = [build("lsfg_present", cxx, mode) for mode in range(7 if args.ls1_cache else 5)]
            run(programs[3], [dll, "--standalone"], env)
            for flow in (100, 50):
                print(f"LSFG flow {flow}%", flush=True)
                env.pop("PL_TEST_PERFORMANCE", None)
                if flow == 50:
                    env["PL_TEST_PERFORMANCE"] = "1"
                run(programs[3], [dll, "--profiles"], env)
                for exe in programs:
                    run(exe, [dll, ref], env)
        return
    for name in CHECKS:
        exe = build(name, cxx)
        if name == "lsfg_modules":
            check_loader(exe, dll)
        else:
            run(exe, [dll, "1080p"] if name == "lsfg" else [dll], env)
            if name == "lsfg":
                run(exe, [dll, "1080p", "performance"], env)
            if name == "lsfg_present":
                run(exe, [dll, "--hdr"], env)
    if args.build_replay:
        print(build("lsfg_replay", cxx))


if __name__ == "__main__":
    main()
