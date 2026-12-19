# ps5-native-app-boilerplate - Profile regression.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

CHECK = r"""
#include "profile_storage.hpp"
#include "forwarded_launch.hpp"
#include <cassert>
#include <fcntl.h>
#include <unistd.h>

extern "C" {
int sceKernelOpen(const char *path, int flags, uint16_t mode) {
    return open(path, flags ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY, mode);
}
int sceKernelClose(int fd) { return close(fd); }
int64_t sceKernelRead(int fd, void *p, size_t n) { return read(fd,p,n); }
int64_t sceKernelWrite(int fd, const void *p, size_t n) { return write(fd,p,n); }
int sceKernelRename(const char *a, const char *b) { return rename(a,b); }
int sceKernelUnlink(const char *path) { return unlink(path); }
int moonlight_wol_mac_is_valid(const uint8_t *) { return 0; }
}

bool launch(int user) {
    auto &paths = storage::g_paths;
    paths = {};
    strcpy(paths.config, "config/prosperolight-config.bin");
    strcpy(paths.config_temporary, "config/prosperolight-config.tmp");
    strcpy(paths.pairing, "pairing");
    return profiles::detail::select_profile(".", user, user == 11 ? "A" : "B");
}

int main() {
    using namespace profiles;
    assert(detail::directory("config"));
    assert(launch(11) && !enabled() && available());
    moonlight_config_t c{};
    moonlight_config_defaults(&c);
    assert(moonlight_config_upsert_host(&c,"pc1",0,"Office",nullptr,nullptr,true)==0);
    c.bitrate_mbps = 30;
    assert(moonlight_config_save(&c));
    const char *side = "prosperolight-client.bin";
    assert(detail::write(storage::setting_file(side), "shared"));
    std::string label;
    assert(prosperolight::save_console_name("Living room"));
    assert(set_enabled(true) && !active());
    assert(!launch(-1));
    assert(launch(11) && active() && !using_own_identity());
    assert(storage::console_setting_file("x") == "./config/x");
    assert(detail::read(storage::setting_file(side)) == "shared");
    assert(detail::write(storage::setting_file(side), "A"));
    assert(moonlight_config_load(&c) && c.host_count==1);
    assert(moonlight_config_remove_host(&c,0));
    assert(moonlight_config_upsert_host(&c,"pc2",0,"Den",nullptr,nullptr,true)==0);
    c.bitrate_mbps = 45;
    assert(moonlight_config_save(&c));
    assert(set_own_identity(true) && !using_own_identity());
    assert(prosperolight::read_console_name(label) && label=="Living room");
    assert(launch(11) && using_own_identity());
    assert(prosperolight::read_console_name(label) && label.empty());
    assert(prosperolight::save_console_name("Player A"));
    assert(launch(22) && !using_own_identity());
    assert(prosperolight::read_console_name(label) && label=="Living room");
    assert(moonlight_config_load(&c) && c.bitrate_mbps==30);
    assert(prosperolight::forwarded_host(c,"Den")==-1);
    assert(sources().size()==2 && sources()[1].name=="A");
    assert(!copy_settings("../11") && copy_settings("11"));
    assert(launch(22) && moonlight_config_load(&c) && c.bitrate_mbps==45);
    assert(detail::read(storage::setting_file(side)) == "A");
    assert(prosperolight::forwarded_host(c,"Office")==0 && c.host_count==1);
    assert(copy_settings(""));
    assert(launch(22) && moonlight_config_load(&c) && c.bitrate_mbps==30);
    assert(launch(11) && using_own_identity());
    assert(std::string(storage::paths().pairing)=="./users/11/pairing");
    assert(moonlight_config_load(&c) && prosperolight::forwarded_host(c,"Den")==0);
    assert(copy_settings("") && launch(11));
    assert(prosperolight::read_console_name(label) && label=="Player A");
    assert(set_enabled(false));
    assert(launch(11) && !active() && moonlight_config_load(&c) && c.bitrate_mbps==30);
    assert(detail::read(storage::setting_file(side)) == "shared");
    assert(set_enabled(true) && launch(11) && using_own_identity());
    assert(detail::write("./users/11/identity",""));
    assert(!launch(11));
}
"""


class UserProfiles(unittest.TestCase):
    def test_two_users_restart_and_forwarders(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "profiles"
            subprocess.run(
                ["c++", "-std=c++17", "-Iinclude", "src/moonlight_config.cpp",
                 "-x", "c++", "-", "-o", binary],
                cwd=ROOT, input=CHECK, text=True, check=True,
            )
            subprocess.run([binary], cwd=directory, check=True)
