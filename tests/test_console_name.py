# ps5-native-app-boilerplate - Console name storage and launcher pairing.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ConsoleNameTests(unittest.TestCase):
    def test_preference_and_pairing(self):
        source = r'''
#include "console_name_preferences.hpp"
#include "fake_world.hpp"
#include "launcher/launcher_model.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;
using launcher::Model;

static bool is_default(const std::string &name)
{
    return name.size() == 8 && name.starts_with("PS5-") &&
           name.find_first_not_of("0123456789ABCDEF", 4) == std::string::npos;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    std::snprintf(storage::g_paths.config, sizeof(storage::g_paths.config), "%s/config.bin", argv[1]);
    const auto path = storage::setting_file(prosperolight::kConsoleNameFile);
    const auto staging = path + ".tmp";
    const std::string longest = "Large TV_" + std::string(23, '9');
    assert(console_name_valid("-") && console_name_valid(longest.c_str()));
    assert(!console_name_valid(nullptr));

    {
        Model lab;
        lab.set_session_only(true);
        lab.Initialize(0);
        assert(!lab.SetConsoleName("No writes"));
        assert(!fs::exists(path));
    }
    std::string generated;
    {
        Model first;
        first.Initialize(0);
        generated = first.console_name();
        assert(is_default(generated));
    }
    {
        Model next;
        next.Initialize(0);
        assert(next.console_name() == generated);
        assert(next.SetConsoleName(longest.c_str()));
        auto too_long = longest + "A";
        for (const char *bad : {"", "   ", "a+b", "AB&x=y", "A%20B", "a/b", "é", "\n",
                                "A\tB", too_long.c_str()})
            assert(!next.SetConsoleName(bad));
        fs::create_directory(staging);
        assert(!next.SetConsoleName("Cannot write"));
        fs::remove(staging);
        assert(next.console_name() == longest);
    }
    {
        Model restarted;
        restarted.Initialize(0);
        assert(restarted.console_name() == longest);
    }
    for (const auto &bad : {std::string("Name\0Suffix", 11), longest + "X", std::string("Bad?")})
    {
        std::ofstream(path, std::ios::binary) << bad;
        Model recovered;
        recovered.Initialize(0);
        assert(is_default(recovered.console_name()));
        assert(fs::file_size(path) == 8);
    }

    // An I/O error must not be mistaken for a missing file or a successful save.
    fs::remove(path);
    fs::create_directory(path);
    {
        Model unreadable;
        unreadable.Initialize(0);
        assert(!unreadable.TakeNotices().empty());
        assert(!unreadable.SetConsoleName(unreadable.console_name()));
        assert(fs::is_directory(path) && !fs::exists(staging));
    }
    fs::remove(path);

    // Keep a failed first save in memory, then retry with the same name at pairing.
    fs::create_directory(staging);
    fake::Pc pc;
    pc.address = "192.0.2.1";
    pc.name = "Office";
    pc.paired = false;
    fake::world().push_back(pc);
    Model model;
    model.Initialize(0);
    const std::string initial = model.console_name();
    assert(is_default(initial) && !fs::exists(path));
    assert(!model.TakeNotices().empty());
    fs::remove(staging);
    for (unsigned tick = 0; tick < 2000 && !model.backend_valid(); ++tick)
    {
        model.Poll(tick);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(model.backend_valid() && model.backend().online);
    model.StartPairing();
    model.Poll(2000);
    assert(model.pairing_pin()[0]);
    std::string saved;
    assert(prosperolight::read_console_name(saved) && saved == initial);
    fake::finish_pairing(true);
    model.Poll(2010);
    assert(model.backend().paired && fake::world().front().paired_console_name == initial);
    assert(model.SetConsoleName("New Room_2"));
    assert(model.backend().paired && fake::world().front().paired_console_name == initial);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            test, binary = Path(tmp) / "test.cpp", Path(tmp) / "test"
            test.write_text(source, encoding="utf-8")
            kit, utf8proc = "third_party/ps5-homebrew-ui/src", Path(tmp) / "utf8proc.o"
            subprocess.run([
                os.environ.get("HOST_CC", "clang"), "-std=c11", "-w", "-I" + kit, "-c",
                kit + "/third_party/utf8proc/utf8proc.c", "-o", str(utf8proc),
            ], cwd=ROOT, check=True)
            subprocess.run([
                os.environ.get("HOST_CXX", "clang++"), "-std=c++20", "-pthread",
                "-Iinclude", "-Isrc", "-Itools/launcher-host", "-Ithird_party/moonlight-common-c/src",
                "-I" + kit, str(utf8proc), str(test), "src/launcher/launcher_model.cpp", "tools/launcher-host/fake_world.cpp",
                "src/moonlight_config.cpp", "src/moonlight_wol.cpp", "src/lan_http_report.cpp",
                "-o", str(binary),
            ], cwd=ROOT, check=True)
            subprocess.run([str(binary), tmp], cwd=ROOT, check=True)
