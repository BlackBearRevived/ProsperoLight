# ps5-native-app-boilerplate / ProsperoLight - post-decode frame generation
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import csv
from io import BytesIO
import json
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools/pyrowave"
PYRO = ROOT / ".deps/pyrowave"
GRANITE = PYRO / "Granite/third_party"
CLANG = shutil.which("clang++-18") or shutil.which("clang++")
CC = shutil.which("clang-18") or shutil.which("clang")
CAN_COMPILE = CC and CLANG and all(header.is_file() for header in (
    PYRO / "pyrowave/pyrowave.h", GRANITE / "volk/volk.h",
    GRANITE / "khronos/vulkan-headers/include/vulkan/vulkan.h"))
ANALYSIS = runpy.run_path(str(TOOLS / "analyze-probe.py"))
SCORE = runpy.run_path(str(TOOLS / "post-decode.py"))


class PostDecodeTest(unittest.TestCase):
    def test_confirmed_runs_need_the_successor(self):
        sequence = [dict(frame=i, partial=0, measured_x100=12000, real_arg=2*i+1,
                         real_by_us=1000+i*16667, redraw_by_us=9000+i*16667, redraw_arg=2*i+2,
                         real_vblank=2*i+10, redraw_vblank=2*i+11) for i in range(34)]
        count = ANALYSIS["observed_runs"]
        self.assertEqual(count(sequence)["in_half_second_runs"], 33)
        for key in ("redraw_by_us", "redraw_arg", "redraw_vblank"):
            seq = [*sequence]
            seq[1] = dict(sequence[1], **{key: 0})
            self.assertEqual(count(seq), dict(intervals=33, confirmed=32, runs=2,
                                              longest=31, isolated=1, in_half_second_runs=31))
        for key in ("real_by_us", "real_arg", "real_vblank", "frame", "partial", "measured_x100"):
            seq = [*sequence]
            seq[15] = dict(sequence[15], **{key: 1 if key == "partial" else 0})
            self.assertEqual(count(seq)["confirmed"], 31)
            self.assertEqual(count(seq)["in_half_second_runs"], 0)
        self.assertEqual(count(sequence[:1])["confirmed"], 0)

    def test_two_frame_delay_is_a_counterfactual(self):
        cost = runpy.run_path(str(TOOLS / "interpolation-room.py"))["delay_cost"]
        self.assertEqual(cost(1001, 12000, 1000), 0)
        self.assertEqual(cost(1000, 12000, 1000), 1)
        self.assertEqual(cost(-3300, 12000, 1500), 1)
        self.assertEqual(cost(-8333, 12000, 0), 1)
        self.assertEqual(cost(-8334, 12000, 0), 2)
        self.assertEqual(cost(-8334, 11988, 0), 1)
        self.assertEqual(cost(-25000, 12000, 0), 4)

    def test_two_frame_room(self):
        bounds = runpy.run_path(str(TOOLS / "interpolation-room.py"))["bounds"]
        a = dict(frame=42, measured_x100=12000, partial=0, arrival_us=1000, ready_us=3000,
                 real_submit_us=3100, real_after_us=5100, real_by_us=5300, real_vblank=55)
        b = dict(a, frame=43, arrival_us=11700, ready_us=13480, real_submit_us=20000,
                 real_after_us=21700, real_by_us=21900, real_vblank=57)
        # B is ready during the projected refresh bracket. Neither end
        # is evidence of meeting a 250 us processing budget.
        self.assertEqual(bounds(a, b, 12000), (-47, 154, 1934, 2))
        self.assertEqual(bounds(a, dict(b, ready_us=14000), 12000)[1], -366)
        self.assertEqual(bounds(a, dict(b, real_vblank=56), 12000), "occupied")
        self.assertEqual(bounds(a, dict(b, partial=1), 12000), "discontinuous")
        self.assertEqual(bounds(a, dict(b, frame=44), 12000), "discontinuous")
        self.assertEqual(bounds(a, dict(b, real_after_us=0), 12000), "missing")
        self.assertEqual(bounds(a, dict(b, measured_x100=6000), 12000), "unverified")

    def test_forecast_room_reserves_real_time(self):
        room = runpy.run_path(str(TOOLS / "interpolation-room.py"))["history_room"]
        a = dict(measured_x100=12000, arrival_us=1000, real_submit_us=3100,
                 real_after_us=5100, real_by_us=5300)
        b = dict(arrival_us=11700)
        # 13,433 us early refresh minus a 2,500 us reserve. An earlier
        # successor tightens the audit only. The live cutoff cannot change.
        self.assertEqual(room(a, b, 12000), (7833, 6100))
        self.assertEqual(room(a, dict(arrival_us=7800), 12000), (7833, 0))
        self.assertIsNone(room(dict(a, real_after_us=11100, real_by_us=11300), b, 12000))

    def test_withheld_alignment(self):
        with tempfile.TemporaryDirectory() as directory:
            raw = Path(directory) / "master"
            source = Path(directory) / "decoded"
            frame = SCORE["FRAME"]
            raw.write_bytes(b"".join(bytes([n]) * frame for n in range(4)))
            source.write_bytes(b"A" * frame + b"B" * frame)
            output = BytesIO()
            SCORE["interleave"](raw, source, output)
            self.assertEqual(output.getvalue()[::frame], b"A\x01B\x03")
            output = BytesIO()
            SCORE["interleave"](raw, raw, output)
            self.assertEqual(output.getvalue(), raw.read_bytes())

    def test_score_keeps_skips_in_denominator(self):
        hold = dict(projected="0", held_rgb_abs="120", shown_rgb_abs="120",
                    control="0", control_rgb_abs="120", regions="0", regional="0",
                    source_us="100", real_us="50", history_us="20", search_us="30", extra_us="0")
        draw = dict(hold, projected="1", shown_rgb_abs="80", regions="6", regional="1", extra_us="61")
        score = SCORE["summarize"]([hold, draw, dict(draw, shown_rgb_abs="140")])
        self.assertEqual((score["pairs"], score["held"], score["shown"]), (3, 360, 340))
        self.assertEqual((score["improved"], score["worse"], score["regional"]), (1, 1, 2))
        self.assertEqual(score["extra_us"]["median"], 61)
        for bad in (dict(hold, shown_rgb_abs="0"), dict(draw, regions="1"),
                    dict(hold, control_rgb_abs="0"), dict(draw, extra_us="nan")):
            with self.assertRaises(ValueError):
                SCORE["summarize"]([bad])

    def test_step_magnitudes_do_not_replace_picture_error(self):
        report = SCORE["step_report"]
        # A, target and B are spaced by 6. X has the right step length
        # on both sides, but went via the wrong point in RGB space.
        point = dict(frame=1, projected=1, held_rgb_abs=6, shown_rgb_abs=12)
        bad = dict(frame=1, ab=12, ax=6, xb=6, at=6, tb=6, xt=12, stable_pixels=20,
                   changed_stable_pixels=0, changed_pixels=0)
        last = dict(point, frame=2)
        wrong = report([point, last], [bad])
        self.assertEqual(wrong["better_steps"], 1)
        self.assertEqual(wrong["better_steps_and_picture"], 0)
        same = dict(bad, ax=0, xb=12, xt=6)
        hold = dict(point, projected=0, shown_rgb_abs=6)
        self.assertEqual(report([hold, last], [same])["change_error_reduction_pct"], 0)
        better = report([dict(point, shown_rgb_abs=0), last], [dict(bad, xt=0)])
        self.assertEqual(better["better_steps_and_picture"], 1)
        self.assertEqual(better["change_error_reduction_pct"], 100)
        for rows in ([], [bad], [dict(same, frame=2)], [dict(same, tb=90)],
                     [dict(same, changed_stable_pixels=21)], [dict(same, ax=1)]):
            with self.assertRaises(ValueError):
                report([hold, last], rows)

    def test_audit_regional_proof(self):
        r = dict(frame=4, real_arg=9, partial=0, regional_draw=1, regional_opportunity=1, regional_cells=8,
                 motion="ambiguous", normalized_pts=0, interval_us=16667, hold_ppm=20000,
                 planned_extra=8, real_vblank=7, reserved_real=9)
        trusted = ANALYSIS["trusted_projection"]
        self.assertTrue(trusted(r))
        narrow = dict(r, regional_cells=5)
        prior = dict(r, frame=3, real_vblank=5, redraw_vblank=6, redraw_arg=8)
        self.assertFalse(trusted(narrow))
        self.assertTrue(trusted(narrow, prior))
        self.assertFalse(trusted(narrow, dict(prior, redraw_vblank=0)))
        self.assertFalse(trusted(narrow, dict(prior, frame=2)))
        for name, value in [("partial", 1), ("regional_cells", 4), ("regional_cells", 25),
                            ("motion", "static"), ("regional_opportunity", 0),
                            ("normalized_pts", 1), ("interval_us", 25000), ("reserved_real", 8)]:
            self.assertFalse(trusted(dict(r, **{name: value})))

    @unittest.skipUnless(CAN_COMPILE and sys.platform.startswith("linux"), "requires Clang and pinned graphics headers")
    def test_native_presentation_worker(self):
        self.native_worker(False)

    @unittest.skipUnless(CAN_COMPILE and sys.platform.startswith("linux"), "requires Clang and pinned graphics headers")
    def test_lsfg_native_presentation_worker(self):
        self.native_worker(True)

    @unittest.skipUnless(CAN_COMPILE and sys.platform.startswith("linux"), "requires Clang and pinned graphics headers")
    def test_upscale_native_presentation_worker(self):
        self.native_worker(True, True)

    def native_worker(self, lsfg, upscale=False):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            fake = output / "fake.o"
            worker = output / "worker"
            subprocess.run([CC, "-std=c11", "-D_DEFAULT_SOURCE", "-DUSE_MBEDTLS", "-O2",
                            "-c", "third_party/moonlight-common-c/src/FakeCallbacks.c",
                            "-Ithird_party/moonlight-common-c/src", "-Ithird_party/moonlight-common-c/enet/include",
                            "-Ithird_party/mbedtls/include", "-o", fake], cwd=ROOT, check=True)
            # Discard the PS5-only imports in unused sections of moonlight_stream.
            # ASan global registration would pin those sections in a host build.
            subprocess.run([
                CLANG, "-std=c++20", "-O1", "-ffunction-sections", "-fdata-sections",
                "-fsanitize=address,undefined", "-mllvm", "-asan-globals=0",
                "-fno-sanitize-recover=all", "-DPROSPEROLIGHT_PYROWAVE_PROBE=1",
                f"-DPROSPEROLIGHT_LSFG={int(lsfg)}",
                f"-DPROSPEROLIGHT_UPSCALE={3 if upscale else 0}",
                "-DPROSPEROLIGHT_POST_DECODE_FRAMEGEN=1", "-Iinclude", "-Isrc", "-Iplatform/ps5",
                "-Ithird_party/opus/include", "-Ithird_party/mbedtls/include",
                "-Ithird_party/moonlight-common-c/src", "-Ithird_party/ps5-homebrew-ui/src",
                f"-I{PYRO}/pyrowave", f"-I{GRANITE}/volk", f"-I{GRANITE}/khronos/vulkan-headers/include",
                "tests/test_decoder_pipeline.cpp", fake, "src/pyrowave/native_session.cpp",
                "third_party/ps5-homebrew-ui/src/gfx/font.cpp", "-pthread", "-Wl,--gc-sections",
                "-o", worker], cwd=ROOT, check=True)
            subprocess.run([worker], cwd=output, check=True, timeout=90)
            for codec in ("h264", "hevc"):
                if lsfg:
                    files = [output / f"{codec}-{part}-lsfg.csv" for part in ("probe", "previous", "older")]
                    self.assertEqual(len({path.read_bytes() for path in files}), 1)
                    result = json.loads(subprocess.check_output(
                        [sys.executable, TOOLS / "analyze-lsfg.py", files[0]]))
                    self.assertEqual(result["submitted"], 141)
                    self.assertEqual(result["observed"], 141)
                    self.assertEqual(result["history_and_flow_us"]["p95"], 208)
                    self.assertEqual(result["composition_us"]["p95"], 42)
                    self.assertEqual(result["alignment"]["samples"], 3)
                    self.assertEqual(result["alignment"]["accepted_tiles"]["p50"], 211)
                    # The first pair and three resumptions follow a real-only
                    # interval. Each spans three refreshes in this fake WSI.
                    self.assertEqual(result["confirmed_pairs"], 137)
                    self.assertEqual(result["real_observations"], 150)
                    self.assertEqual(result["decisions"]["backlog"], 1)
                    self.assertEqual(result["decisions"]["discontinuity"], 2)
                data = subprocess.check_output([sys.executable, TOOLS / "analyze-probe.py",
                                                "--json", "--codec", codec, "--warmup", "1.1", output])
                runs = json.loads(data)
                self.assertEqual(len(runs), 5)
                self.assertEqual({run["metadata"]["mode"] for run in runs},
                                 {"control", "hold", "redraw", "shadow", "predict"})
                for run in runs:
                    self.assertEqual(run["metadata"]["codec"], codec)
                    self.assertFalse(run["warnings"])
                    self.assertEqual(run["confirmed"], run["real"])
                    self.assertEqual(run["diagnostics"]["nv12"]["unpack_gpu_us"]["p50"], 100)
                    self.assertEqual(run["redraws"] > 0, run["metadata"]["mode"] in ("redraw", "predict"))
                    self.assertEqual(run["long_real_intervals"] + run["short_real_intervals"], 0)
                    self.assertEqual(run["redraws"], run["next_vblank"])
                    if run["redraws"]:
                        observed = run["observed_runs"]
                        self.assertGreater(observed["longest"], 30)
                        self.assertLessEqual(observed["confirmed"], run["redraws"])
                        self.assertEqual(observed["intervals"], run["real"]-1)
                    else:
                        self.assertIsNone(run["observed_runs"])
                with (output / f"{codec}-probe-predict.csv").open() as f:
                    next(f)
                    rows = {int(r["frame"]): r for r in csv.DictReader(f)}
                for frame in [*range(1, 61), 105, 120, 130, 140]:
                    self.assertEqual(rows[frame]["redraw_arg"], "0")
            shadow = ANALYSIS["read"](output / "h264-probe-shadow.csv", 1.1)
            self.assertEqual(shadow["redraws"], 0)
            self.assertGreater(shadow["regional"]["shadow_admitted"], 60)
            self.assertEqual(shadow["regional"]["shadow_admitted"], shadow["decisions"]["shadow"])
            local = ANALYSIS["read"](output / "h264-previous-predict.csv", 1.1)
            self.assertFalse(local["warnings"])
            self.assertGreater(local["regional"]["draws"], 60)
            self.assertEqual(local["regional"]["draws"], local["redraws"])

    @unittest.skipUnless(CAN_COMPILE, "requires Clang and pinned graphics headers")
    def test_offscreen_import_and_prediction(self):
        drivers = list(Path("/usr/share/vulkan/icd.d").glob("lvp_icd*.json"))
        if not drivers:
            self.skipTest("requires the lavapipe Vulkan driver")
        env = dict(os.environ, VK_ICD_FILENAMES=str(drivers[0]), VK_DRIVER_FILES=str(drivers[0]),
                   LP_NUM_THREADS="4")
        with tempfile.TemporaryDirectory() as directory:
            program = Path(directory) / "nv12"
            runpy.run_path(str(TOOLS / "footage.py"))["build"](program, nv12=True)
            for test, message in [("--nv12", "NV12 matched 16 real pictures"),
                                  ("--nv12-split", "Split motion matched"),
                                  ("--nv12-wide", "Test 40 pixels")]:
                result = subprocess.run([program, test], env=env, check=True, capture_output=True,
                                        text=True, timeout=120)
                self.assertIn(message, result.stdout)
                self.assertNotIn("VUID-", result.stderr + result.stdout)
            # Constant black then white. There are three decisions and
            # only two real-to-real intervals. A cut and a duplicate hold.
            p = Path(directory)
            y = bytes([16]) * (1920 * 1080)
            uv = bytes([128]) * (1920 * 540)
            white = bytes([235]) * len(y) + uv
            path = p / "test.csv"
            subprocess.run([program, "--post-steps", path], input=y+uv+white*5,
                           env=env, check=True, capture_output=True, timeout=120)
            with path.open(newline="") as f:
                data = list(csv.DictReader(f))
            with (p / "test.csv.steps.csv").open(newline="") as f:
                steps = list(csv.DictReader(f))
            values = SCORE["step_report"](data, steps)
            self.assertEqual((len(data), values["intervals"]), (3, 2))
            self.assertEqual(values["changed_stable_pixels"], 0)
            self.assertEqual(values["stable_pixels"], 1920*1080)
            self.assertGreater(int(steps[0]["at"]), 0)
            self.assertEqual(int(steps[1]["ab"]), 0)


if __name__ == "__main__":
    unittest.main()
