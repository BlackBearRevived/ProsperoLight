# ps5-native-app-boilerplate - Persistent client launch preferences.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class ClientPreferencesTests(unittest.TestCase):
    def test_defaults_save_reload_and_legacy_settings(self):
        compiler = shutil.which("clang++") or shutil.which("g++")
        self.assertIsNotNone(compiler)
        code = r'''
#include "client_preferences.hpp"
#include <cassert>
#include <string_view>

int main(int argc, char **argv) {
    assert(argc == 3);
    std::snprintf(storage::g_paths.config, sizeof(storage::g_paths.config), "%s/config.bin", argv[1]);
    auto p = prosperolight::client_preferences();
    const std::string_view mode = argv[2];
    if (mode == "short") {
        assert(!p.statistics_graphs && p.graph_seconds == 2);
        p.statistics_graphs = true;
        p.graph_seconds = 10;
        assert(prosperolight::client_preferences_save(p));
        return 0;
    }
    if (mode == "long") {
        assert(p.statistics_graphs && p.graph_seconds == 10);
        assert(p.decoder_level_for_fps && p.decoder_four_pictures);
        return 0;
    }
    if (mode == "suggestions-off") {
        assert(p.bitrate_suggestions && p.graph_seconds == 10);
        p.bitrate_suggestions = false;
        assert(prosperolight::client_preferences_save(p));
        return 0;
    }
    if (mode == "suggestions-stay-off") {
        assert(!p.bitrate_suggestions && p.statistics_graphs && p.graph_seconds == 10);
        return 0;
    }
    using namespace moonlight::bitrate_preset;
    if (mode == "preset-custom") {
        assert(!p.bitrate_suggestions && p.bitrate_preset == Custom);
        p.bitrate_preset = BestQuality;
        assert(prosperolight::client_preferences_save(p));
        return 0;
    }
    if (mode == "preset-kept") {
        assert(!p.bitrate_suggestions && p.bitrate_preset == BestQuality);
        return 0;
    }
    assert(p.bitrate_preset == Custom);
    assert(p.statistics_graphs && p.graph_seconds == 5 && p.bitrate_suggestions);
    if (mode == "default") {
        assert(!p.custom_fps && p.optimize && p.mute_host && !p.show_statistics_at_start);
        p = {true, false, false, true};
        assert(prosperolight::client_preferences_save(p));
    } else {
        assert(p.custom_fps && !p.optimize && !p.mute_host);
        if (mode == "hide" || mode == "failed-save") {
            assert(p.show_statistics_at_start);
            p.show_statistics_at_start = false;
            assert(prosperolight::client_preferences_save(p) == (mode == "hide"));
            assert(prosperolight::client_preferences().show_statistics_at_start == (mode == "failed-save"));
        } else if (mode == "statistics-only") {
            // An eight-byte file from 1.000.250 keeps statistics and leaves the decoder options off.
            assert(p.show_statistics_at_start && !p.decoder_level_for_fps &&
                   !p.decoder_four_pictures);
            p.decoder_level_for_fps = true;
            assert(prosperolight::client_preferences_save(p));
        } else if (mode == "graphs") {
            assert(p.show_statistics_at_start && p.decoder_level_for_fps && p.decoder_four_pictures);
            p.statistics_graphs = false;
            p.graph_seconds = 2;
            assert(prosperolight::client_preferences_save(p));
        } else if (mode == "decoder-level") {
            assert(p.show_statistics_at_start && p.decoder_level_for_fps &&
                   !p.decoder_four_pictures);
        } else {
            assert(mode == "hidden" && !p.show_statistics_at_start);
            assert(!p.decoder_level_for_fps && !p.decoder_four_pictures);
        }
    }
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            source, exe = folder / "test.cpp", folder / "test"
            source.write_text(code)
            subprocess.run([compiler, "-std=c++20", "-I" + str(ROOT / "include"),
                            str(source), "-o", str(exe)], check=True)

            def run(mode):
                subprocess.run([str(exe), tmp, mode], check=True)

            run("default")
            # A failed write keeps the selected default in memory and on the next run.
            staging = folder / "prosperolight-client.bin.tmp"
            staging.mkdir()
            run("failed-save")
            staging.rmdir()
            run("hide")
            run("hidden")

            # A seven-byte file from an older release retains its existing choices.
            (folder / "prosperolight-client.bin").write_bytes(b"PLC\x01\x01\x00\x00")
            run("hidden")

            (folder / "prosperolight-client.bin").write_bytes(b"PLC\x01\x01\x00\x00\x01")
            run("statistics-only")
            run("decoder-level")

            # Settings from before graphs, and a malformed graph window, use 5 seconds.
            path = folder / "prosperolight-client.bin"
            legacy = b"PLC\x01\x01\x00\x00\x01\x01\x01"
            for data in (legacy, legacy + b"\x01\xff"):
                path.write_bytes(data)
                run("graphs")
                run("short")
                run("long")
            # Settings from before the bitrate suggestions switch keep them on.
            path.write_bytes(legacy + b"\x01\x0a")
            run("suggestions-off")
            run("suggestions-stay-off")
            # Settings from before the presets, and an unknown one, keep the saved bitrate.
            for data in (legacy + b"\x01\x0a\x00", legacy + b"\x01\x0a\x00\x04"):
                path.write_bytes(data)
                run("preset-custom")
                run("preset-kept")
