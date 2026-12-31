# ps5-native-app-boilerplate / ProsperoLight - LSFG admission and display evidence.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import csv
import math
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TRACE = runpy.run_path(str(ROOT / "tools/pyrowave/analyze-lsfg.py"))
CXX = shutil.which("clang++-18") or shutil.which("clang++")


def sequence(count=8):
    for frame in range(1, count + 1):
        arrival = 100000 + (frame-1)*16666
        yield dict(frame=frame, partial=0, arrival_us=arrival, decision="interpolated",
                   real_arg=2*frame, real_submit_us=arrival+9000,
                   real_after_us=arrival+16416, real_by_us=arrival+16666, real_vblank=2*frame+10,
                   redraw_arg=2*frame-1, redraw_submit_us=arrival+1300, redraw_gpu_us=800,
                   redraw_after_us=arrival+8083, redraw_by_us=arrival+8333, redraw_vblank=2*frame+9,
                   lsfg_bridged=0, lsfg_drain=0, lsfg_recovered_real=0)


class LsfgTest(unittest.TestCase):
    def test_app_assets_reject_private_dll_before_staging(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "sce_sys").mkdir()
            folder = root / "assets" / "nested"
            folder.mkdir(parents=True)
            (folder / "Lossless.DLL").write_bytes(b"fixture")
            result = subprocess.run(["bash", "tools/validate-assets.sh", root / "sce_sys"],
                                    cwd=ROOT, capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("private Lossless.dll", result.stderr)
            (folder / "Lossless.DLL").rename(folder / "ls1.BIN")
            result = subprocess.run(["bash", "tools/validate-assets.sh", root / "sce_sys"],
                                    cwd=ROOT, capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("private LS1.bin", result.stderr)

    @unittest.skipUnless(CXX, "requires Clang")
    def test_upscale_preferences(self):
        source = r"""
#include "upscale_preferences.hpp"
#include <cassert>
#include <cstring>
using namespace prosperolight::upscaling;
int main() {
    std::strcpy(storage::g_paths.config, "./config.bin");
    assert(load() == Profile{});
    assert(load().filter == Profile::Off);
    for (auto mode : choices) {
        const Profile p{mode, 75, true, true};
        assert(save(p) && load() == p);
        assert(session_profile() == p);
        session_blocked = true;
        assert(session_profile().filter == Profile::Off && load() == p);
        session_blocked = false;
        assert(!save({mode, 101}) && load() == p);
        assert(load().effective(true, true).filter == (mode == Profile::Off ? Profile::Off : Profile::Linear));
        assert(!load().effective(true, true).preview);
        if (p.ls1()) {
            assert(p.effective(true,false).filter == Profile::Linear);
            assert((Profile{mode, 63}.effective(false,false).sharpness == 75));
        }
    }
    unsigned char data[] = {'P','L','U',1,2,50,1,1,0};
    auto invalid = [&](unsigned size) {
        auto *f = std::fopen(file, "wb");
        assert(f && std::fwrite(data,1,size,f)==size && !std::fclose(f));
        assert(load() == Profile{});
    };
    for (unsigned i = 0; i < 5; ++i) {
        data[4] = i;
        auto *f = std::fopen(file, "wb");
        assert(f && std::fwrite(data,1,8,f)==8 && !std::fclose(f));
        assert(load().filter == choices[i+1]);
    }
    data[4] = 5;
    invalid(8);
    data[4] = 2;
    invalid(7);
    invalid(9);
    for (auto &byte : data) {
        auto old = byte;
        byte = 255;
        if (&byte != data+8) invalid(8);
        byte = old;
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([CXX, "-std=c++20", "-DPROSPEROLIGHT_UPSCALE=1",
                            "-I", ROOT / "src", "-I", ROOT / "include", "-x", "c++",
                            "-", "-o", "prefs"], cwd=tmp, input=source, text=True, check=True)
            subprocess.run(["./prefs"], cwd=tmp, check=True)

    @unittest.skipUnless(CXX, "requires Clang")
    def test_video_preferences_all_modes(self):
        source = r"""
#include "pyrowave_probe.hpp"
#include <cassert>
#include <initializer_list>
using namespace prosperolight::pyrowave::probe;
int main() {
    static_assert(resolve(0)==Mode::Off);
    static_assert(resolve(1)==Mode::Hold);
    static_assert(resolve(2)==Mode::Predict);
    static_assert(resolve(5)==Mode::Off);
    static_assert(resolve(6)==Mode::Redraw);
    static_assert(resolve(7)==Mode::Shadow);
    static_assert(resolve(8)==Mode::Off);
    static_assert(eligible(60,1,true) && !eligible(60,2,true) && !eligible(60,1,false));
    static_assert(!shared_input(1920,1080,1920,1080,true,false,Mode::Predict));
    static_assert(!shared_input(1920,1080,1920,1080,true,false,Mode::Shadow));
    static_assert(shared_input(1920,1080,1920,1080,true,false,Mode::Hold));
#if PROSPEROLIGHT_LSFG
    static_assert(shared_input(1920,1080,1920,1080,true,false,Mode::Lsfg));
    static_assert(!shared_input(1920,1080,1920,1080,true,true,Mode::Lsfg));
#endif
    static_assert(!shared_input(1920,1080,1920,1080,false,true));
    static_assert(!shared_input(1920,1080,3840,2160,false,false));
    for (unsigned fps : {30u, 59u, 60u, 90u, 120u})
        for (unsigned pacing : {0u, 1u, 2u})
            for (bool vsync : {false, true})
                assert(eligible(fps, pacing, vsync) == (fps == 60 && pacing == 1 && vsync));
    for (unsigned value = 0; value <= 7; ++value) {
        const auto mode = resolve(value);
        assert(high_refresh(mode) == (value != 0 && value != 5));
        assert(estimates_motion(mode) == (value == 2 || value == 7));
        for (bool ten_bit : {false, true}) {
            const bool depth_ok = !ten_bit || (value != 0 && value != 2 && value != 5 && value != 7);
            assert(shared_input(1920,1080,1920,1080,ten_bit,false,mode) == depth_ok);
            assert(!shared_input(1920,1080,1920,1080,ten_bit,true,mode));
            bool scale = false;
#if PROSPEROLIGHT_UPSCALE
            assert(shared_input(1920,1080,3840,2160,ten_bit,false,Mode::Control));
            scale = value == 1 || value == 3 || value == 4;
#endif
            assert(shared_input(1920,1080,3840,2160,ten_bit,false,mode) == scale);
            assert(!shared_input(1920,1080,3840,2160,ten_bit,true,mode));
            assert(!shared_input(1920,1080,2560,1440,ten_bit,false,mode));
            assert(!shared_input(1280,720,3840,2160,ten_bit,false,mode));
            assert(!shared_input(1280,720,1280,720,ten_bit,false,mode));
            assert(!shared_input(3840,2160,3840,2160,ten_bit,false,mode));
        }
        select(value,true);
        assert(selected == Mode::Off);
    }
    for(unsigned value : {3u,4u}) {
        prosperolight::pyrowave::probe::select(value,false);
#if PROSPEROLIGHT_LSFG
        assert(selected==Mode::Lsfg && flow_percent==(value==3?50:100));
#else
        assert(selected==Mode::Hold);
#endif
        prosperolight::pyrowave::probe::select(value,true);
        assert(selected==Mode::Off);
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "selection"
            for enabled, upscale in ((0, 0), (1, 0), (1, 1)):
                subprocess.run([CXX, "-std=c++20", "-Iinclude", "-x", "c++", "-",
                                f"-DPROSPEROLIGHT_LSFG={enabled}",
                                f"-DPROSPEROLIGHT_UPSCALE={upscale}", "-o", exe],
                               input=source, text=True, cwd=ROOT, check=True)
                subprocess.run([exe], check=True)

    def test_midpoint_precedes_its_real(self):
        rows = list(sequence())
        rows[1]["lsfg_recovered_real"] = 1
        rows[2]["lsfg_bridged"] = 1
        data = TRACE["analyze"](rows)
        self.assertEqual(data["observed"], 8)
        self.assertEqual(data["midpoint_intervals"], dict(flips=14, refreshes=14, unused=0))
        self.assertEqual(data["confirmed_pairs"], 7)
        self.assertEqual(data["longest_confirmed_run"], 7)
        self.assertEqual(data["fifo_estimate"]["checked"], 7)
        self.assertEqual(data["fifo_estimate"]["absolute_error_us"]["p95"], 0)
        self.assertEqual(data["arrival_to_midpoint_submit_us"]["p95"], 1300)
        self.assertEqual(data["arrival_to_real_submit_us"]["p95"], 9000)
        self.assertEqual(data["arrival_to_real_observation_us"]["p95"], 16666)
        self.assertEqual(data["telemetry"], dict(lsfg_bridged=1, lsfg_drain=0, lsfg_recovered_real=1))
        self.assertAlmostEqual(data["submitted_per_second"], 120, places=1)

    def test_split_gpu_and_sparse_alignment(self):
        rows = list(sequence())
        self.assertNotIn("alignment", TRACE["analyze"](rows))
        for row in rows:
            row.update(lsfg_tiles=-1, redraw_render_us=122)
        rows[0]["lsfg_tiles"] = 510
        rows[4]["lsfg_tiles"] = 0
        result = TRACE["analyze"](rows)
        self.assertEqual(result["history_and_flow_us"]["p95"], 678)
        self.assertEqual(result["composition_us"]["p95"], 122)
        self.assertEqual(result["alignment"]["samples"], 2)
        self.assertEqual(result["alignment"]["accepted_tiles"]["p50"], 0)
        self.assertEqual(result["alignment"]["accepted_tiles"]["p95"], 510)
        for key, value in [("lsfg_tiles", 511), ("lsfg_tiles", -2),
                           ("redraw_render_us", -1), ("redraw_render_us", 801)]:
            with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                TRACE["analyze"]([dict(rows[0], **{key: value})])

    def test_estimate_never_confirms_a_missing_real(self):
        rows = list(sequence())
        rows[3].update(real_vblank=0, real_by_us=0)
        data = TRACE["analyze"](rows)
        self.assertEqual(data["real_observations"], 7)
        self.assertEqual(data["confirmed_pairs"], 5)
        self.assertEqual(data["longest_confirmed_run"], 3)
        self.assertEqual(data["adjacent_regular"], 7)
        self.assertEqual(data["fifo_estimate"]["checked"], 6)
        self.assertEqual(data["fifo_estimate"]["samples"], 7)

    def test_unconfirmed_and_bypass(self):
        rows = list(sequence())
        rows[3].update(redraw_vblank=0, redraw_by_us=0, decision="unconfirmed")
        rows[4].update(redraw_arg=0, redraw_submit_us=0, redraw_vblank=0, redraw_by_us=0,
                       redraw_after_us=0, redraw_gpu_us=0, decision="late-source", lsfg_drain=1)
        for r in rows[4:]:
            r["real_arg"] -= 1
            if r["redraw_arg"]:
                r["redraw_arg"] -= 1
        data = TRACE["analyze"](rows)
        self.assertEqual((data["submitted"], data["observed"], data["unconfirmed"]), (7, 6, 1))
        self.assertEqual(data["observed_pct"], 75)
        self.assertEqual(data["confirmed_pairs"], 5)
        self.assertEqual(data["midpoint_intervals"]["unused"], 1)
        self.assertEqual(data["submissions"], dict(longest=4, runs=2, isolated=0))

    def test_reject_invalid_observations(self):
        cases = [dict(real_arg=0), dict(redraw_arg=19), dict(real_submit_us=1),
                 dict(real_by_us=1), dict(redraw_submit_us=2), dict(redraw_by_us=0),
                 dict(redraw_vblank=-1), dict(redraw_by_us=999999), dict(partial=1),
                 dict(lsfg_drain=1), dict(lsfg_bridged=2), dict(decision="scene-cut"),
                 dict(frame=8), dict(lsfg_recovered_real=1, real_vblank=0, real_by_us=0)]
        for case in cases:
            with self.subTest(case=case), self.assertRaises(ValueError):
                rows = list(sequence())
                rows[3].update(case)
                TRACE["analyze"](rows)
        with self.assertRaises(ValueError):
            TRACE["analyze"]([])

    def test_window_and_retention(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "probe.csv"

            def write(header):
                with path.open("w", encoding="utf-8-sig", newline="") as out:
                    out.write("# " + header + "\n")
                    table = csv.DictWriter(out, fieldnames=list(next(sequence())))
                    table.writeheader()
                    table.writerows(sequence())

            write("mode=lsfg,offset=2,omitted=2,total=10")
            read = TRACE["read"]
            self.assertEqual(read(path, .016666, .049998)["real_rows"], 3)
            for start, span in [(-1, None), (0, 0), (math.inf, None), (1, 1), (0, math.nan)]:
                with self.assertRaises(ValueError):
                    read(path, start, span)
            for bad in ["mode=hold", "mode=lsfg,total=10", "mode=lsfg,omitted=-1",
                        "mode=lsfg,omitted=2,offset=3,total=10"]:
                write(bad)
                with self.assertRaises(ValueError):
                    read(path)

    @unittest.skipUnless(CXX and sys.platform.startswith("linux"), "requires Clang on Linux")
    def test_cadence(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / "cadence"
            subprocess.run([CXX, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-Iinclude", "-Isrc", "tests/pyrowave/lsfg_cadence.cpp", "-o", target],
                           cwd=ROOT, check=True)
            subprocess.run([target], check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
