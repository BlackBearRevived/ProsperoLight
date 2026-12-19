# ps5-native-app-boilerplate - NVHTTP display matching regression checks.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class HostModeTests(unittest.TestCase):
    def test_launch_and_resume_mode(self):
        code = r'''
#include "host_launch_options.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    char query[160];
    gs_host_options_t opts = {true, 1, 0, 75, 3, false, 0, 2560, 1440, 119880, false};
    gs_host_mode_t mode = gs_host_mode_for_launch(&opts, 3, false, 1920, 1080, 60, true);
    assert(!mode.matched && mode.width == 1920 && mode.height == 1080);
    assert(mode.fps == 60 && mode.hdr);
    gs_launch_query(query, sizeof(query), &opts, 3, 1);
    assert(!strcmp(query, "&psmap=1&clientVrrRequested=1&virtualDisplay=0&scaleFactor=75"));
    assert(gs_host_mode_for_launch(NULL, 0, true, 1920, 1080, 120, false).fps == 0);

    opts.match_ps5_display = true;
    mode = gs_host_mode_for_launch(&opts, 3, false, 1920, 1080, 60, true);
    assert(mode.matched && mode.width == 2560 && mode.height == 1440);
    assert(mode.fps == 119880 && !mode.hdr);
    gs_launch_query(query, sizeof(query), &opts, 3, 1);
    assert(!strcmp(query, "&psmap=1&clientVrrRequested=1&virtualDisplay=1"));
    assert(opts.scale == 75 && opts.virtual_display == 0);
    assert(gs_virtual_display_requested(false, false, true, 1));
    assert(gs_virtual_display_requested(true, true, false, 0));
    assert(!gs_virtual_display_requested(false, false, true, 0));
    assert(!gs_virtual_display_requested(true, true, true, 0));
    for (int display = 0; display <= 1; ++display)
    {
        opts.virtual_display = display;
        gs_launch_query(query, sizeof(query), &opts, 0, 1);
        assert(!strcmp(query, "&psmap=1&clientVrrRequested=1"));
    }
    mode = gs_host_mode_for_launch(&opts, 0, true, 1920, 1080, 120, false);
    assert(mode.fps == 0 && !mode.matched);

    opts.extensions = false;
    gs_launch_query(query, sizeof(query), &opts, 3, 1);
    assert(!strcmp(query, "&virtualDisplay=1"));
    gs_launch_query(query, sizeof(query), &opts, 0, 1);
    assert(!query[0]);
    opts.output_hdr = true;
    mode = gs_host_mode_for_launch(&opts, 0, false, 1920, 1080, 60, true);
    assert(mode.fps == 120 && mode.hdr);
    opts.output_width = opts.output_height = 0;
    opts.output_millihz = 59940;
    mode = gs_host_mode_for_launch(&opts, 3, false, 1920, 1080, 60, false);
    assert(mode.width == 1920 && mode.height == 1080 && mode.fps == 59940 && !mode.hdr);
    opts.fractional_refresh = 2;
    assert(gs_host_mode_for_launch(&opts, 3, false, 1920, 1080, 60, true).fps == 60);
    opts.fractional_refresh = 1;
    assert(gs_host_mode_for_launch(&opts, 0, false, 1920, 1080, 60, true).fps == 59940);
    opts.output_millihz = 120000;
    assert(gs_host_mode_for_launch(&opts, 3, false, 1920, 1080, 60, true).fps == 120);
    opts.output_millihz = 0;
    assert(gs_host_mode_for_launch(&opts, 3, false, 1920, 1080, 60, true).fps == 60);
}
'''
        compiler = shutil.which("clang") or shutil.which("cc")
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "mode.c"
            src.write_text(code)
            exe = Path(tmp) / "mode"
            subprocess.run([compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I" + str(ROOT / "src/gamestream"), str(src), "-o", str(exe)],
                           check=True)
            subprocess.run([str(exe)], check=True)
