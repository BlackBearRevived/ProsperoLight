# ps5-native-app-boilerplate / ProsperoLight - Reject unsafe development options.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location(
    "release_settings", ROOT / "tools/check-release-settings.py")
release_settings = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release_settings)


class PerformanceOptions(unittest.TestCase):
    def test_beta_release_is_opt_in_and_not_latest(self):
        workflow = (ROOT / ".github/workflows/tooling.yml").read_text()
        self.assertIn('release_flags=(--prerelease --latest=false)', workflow)
        betas = re.findall(r"^ +(01\.000\.062(?:\|[0-9.]+)+)\)$", workflow, re.MULTILINE)
        self.assertEqual(len(betas), 1)
        self.assertNotIn("01.000.095", betas[0].split("|"))
        # Only the release the run creates takes the flags: an existing one is not edited.
        self.assertEqual(workflow.count('"${release_flags[@]}"'), 1)

    def app_definitions(self, *arguments):
        """The definitions `make app` compiles with, whatever this shell or .env sets."""
        environment = {name: value for name, value in os.environ.items()
                       if name in ("PATH", "HOME")}
        printed = subprocess.run(
            ["make", "-s", "-f", "-", "print-definitions", *arguments], cwd=ROOT,
            input=(ROOT / "Makefile").read_text(encoding="utf-8").replace("-include .env\n", "")
            + "\nprint-definitions:\n\t@printf '%s\\n' $(APP_DEFINITIONS)\n",
            env=environment, text=True, capture_output=True, check=True)
        return printed.stdout.split()

    def test_every_build_defaults_to_the_release_settings(self):
        self.assertEqual(release_settings.problems(self.app_definitions()), [])

    def test_a_setting_can_be_changed_and_the_check_reports_it(self):
        for option, value in (("FEC_SIMD", "0"), ("OPUS_SIMD", "0"), ("FLIP_POLL_US", "500"),
                              ("PERFORMANCE_DETAIL", "0"), ("INPUT_POLL_US", "1000"),
                              ("VIDEO_SLICES_PER_FRAME", "4")):
            with self.subTest(option=option):
                wrong = release_settings.problems(self.app_definitions(f"{option}={value}"))
                self.assertEqual(len(wrong), 1)
                self.assertIn(f"{option}: expected", wrong[0])
                self.assertIn(f"built with {value}", wrong[0])

    def test_test_lab_builds_keep_their_settings(self):
        lab = self.app_definitions("TEST_LAB=1")
        for definition in ("PROSPEROLIGHT_FEC_SIMD=0", "PROSPEROLIGHT_OPUS_SIMD=0",
                           "PROSPEROLIGHT_FLIP_POLL_US=500", "PROSPEROLIGHT_PERFORMANCE_DETAIL=1",
                           "PROSPEROLIGHT_LAN_TELEMETRY=0"):
            self.assertIn(definition, lab)
        self.assertIn("PROSPEROLIGHT_FEC_SIMD=1", self.app_definitions("TEST_LAB=1", "FEC_SIMD=1"))

    def test_check_fails_on_a_missing_or_repeated_setting(self):
        good = [f"{name}={value}" for name, value in release_settings.EXPECTED.items()]
        script = ROOT / "tools/check-release-settings.py"
        for definitions, passes in ((good, True), (good[1:], False), (good + good[:1], False)):
            with self.subTest(definitions=definitions), tempfile.TemporaryDirectory() as folder:
                receipt = Path(folder) / "build-provenance.json"
                receipt.write_text(json.dumps({"definitions": definitions}))
                result = subprocess.run([sys.executable, str(script), str(receipt)],
                                        text=True, capture_output=True)
                self.assertEqual(result.returncode == 0, passes, result.stderr)

    def test_workflow_builds_every_version_the_same_way_and_checks_it(self):
        workflow = (ROOT / ".github/workflows/tooling.yml").read_text()
        build = workflow.index("        run: make app\n")
        check = workflow.index("        run: python3 tools/check-release-settings.py\n")
        self.assertLess(build, check)
        self.assertLess(check, workflow.index("- name: Archive app folder\n"))
        self.assertNotIn("FEC_SIMD", workflow)

    def test_performance_detail_can_be_turned_off(self):
        source = '''#include "moonlight_performance.hpp"
int main()
{
    moonlight::TimingHistogram timing;
    moonlight::record_performance_elapsed(timing, 1u);
    return moonlight::performance_now_us() == 0u && timing.count == 0u ? 0 : 1;
}
'''
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder) / "detail-off"
            subprocess.run([os.environ.get("HOST_CXX", "clang++"), "-std=c++20", "-x", "c++",
                            "-DPROSPEROLIGHT_PERFORMANCE_DETAIL=0", "-Iinclude", "-",
                            "-o", str(program)], cwd=ROOT, input=source, text=True, check=True)
            self.assertEqual(subprocess.run([str(program)]).returncode, 0)

    def test_compile_time_bounds(self):
        cases = {
            "VIDEO_SLICES_PER_FRAME": (16, 17),
            "DECODER_PIPELINE_DEPTH": (3, 4),
            "DECODER_CPU_PRIORITY": (720, 256),
            "INPUT_POLL_US": (1000, 0),
            "DECODER_MAX_QUEUE_MS": (0, 20),
            "DECODER_STALL_TEST": (2, 3),
        }
        for name, values in cases.items():
            for index, value in enumerate(values):
                with self.subTest(option=name, value=value):
                    result = subprocess.run(
                        [os.environ.get("HOST_CXX", "clang++"), "-std=c++20",
                         "-fsyntax-only", "-x", "c++", f"-D{name}={value}",
                         "-Iinclude", "-"], cwd=ROOT,
                        input='#include "moonlight_tuning.hpp"\n#include "decoder_overload.hpp"\n', text=True,
                        capture_output=True,
                    )
                    self.assertEqual(result.returncode == 0, index == 0, result.stderr)
                    if index:
                        self.assertIn("static assertion", result.stderr)


if __name__ == "__main__":
    unittest.main()
