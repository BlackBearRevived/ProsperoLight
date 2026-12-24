# ps5-native-app-boilerplate - Vibepollo runtime bitrate reply parsing tests.
# Copyright (C) 2026 BlackBearReloaded and contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class RuntimeBitrateReplyTests(unittest.TestCase):
    def test_replies_become_an_applied_bitrate_or_a_reason(self):
        code = r"""
#include "runtime_bitrate.h"
#include "gs_errors.h"
#include <assert.h>
#include <string.h>

static int parse(const char *xml, unsigned *kbps) {
    return gs_parse_runtime_bitrate(xml, strlen(xml), kbps);
}

int main(void) {
    unsigned kbps = 1;
    const char head[] = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
    char xml[256];
    strcpy(xml, head);
    strcat(xml, "<root status_code=\"200\"><bitrate>45500</bitrate></root>");
    assert(parse(xml, &kbps) == GS_OK && kbps == 45500u);
    /* A refusal carries <bitrate>0</bitrate> under HTTP 200. */
    assert(parse("<root status_code=\"403\"><bitrate>0</bitrate></root>", &kbps) ==
           GS_NOT_AUTHORIZED && kbps == 0u);
    assert(parse("<root status_code=\"404\"><bitrate>0</bitrate></root>", &kbps) == GS_WRONG_STATE);
    assert(parse("<root status_code=\"400\"><bitrate>0</bitrate></root>", &kbps) == GS_INVALID);
    assert(parse("<root status_code=\"503\"></root>", &kbps) == GS_FAILED);
    /* Nothing usable is never taken for a bitrate. */
    assert(parse("<root status_code=\"200\"></root>", &kbps) == GS_FAILED);
    assert(parse("<root status_code=\"200\"><bitrate>0</bitrate></root>", &kbps) == GS_FAILED);
    assert(parse("<root status_code=\"200\"><bitrate>-5</bitrate></root>", &kbps) == GS_FAILED);
    assert(parse("<root status_code=\"200\"><bitrate>20x</bitrate></root>", &kbps) == GS_FAILED);
    assert(parse("not xml", &kbps) == GS_FAILED && kbps == 0u);

    assert(gs_reply_offers_runtime_bitrate(
        "{\"supported\":false,\"version\":1,\"features\":[\"runtime_bitrate\"]}"));
    assert(!gs_reply_offers_runtime_bitrate("{\"supported\":true,\"features\":[]}"));
    assert(!gs_reply_offers_runtime_bitrate("<root status_code=\"404\"/>"));
    assert(!gs_reply_offers_runtime_bitrate(NULL));
    return 0;
}
"""
        compiler = shutil.which("cc")
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "check.c"
            binary = Path(directory) / "check"
            source.write_text(code)
            subprocess.run(
                [
                    compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(ROOT / "src/gamestream"),
                    str(source), str(ROOT / "src/gamestream/runtime_bitrate.c"),
                    str(ROOT / "src/gamestream/mini_xml.c"),
                    "-o", str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
