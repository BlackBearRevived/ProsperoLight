# ps5-native-app-boilerplate - Apollo server command list parsing tests.
# Copyright (C) 2026 BlackBearReloaded and contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class ServerCommandXmlTests(unittest.TestCase):
    def test_permission_and_commands_keep_the_host_order(self):
        code = r"""
#include "server_commands.h"
#include "gs_errors.h"
#include <assert.h>
#include <string.h>

int main(void) {
    char rows[3][64];
    char long_name[71];
    char xml[512];
    memset(long_name, 'b', 70);
    long_name[70] = '\0';
    strcpy(xml, "<root status_code=\"200\"><Permission>1114111</Permission>"
                "<ServerCommand>Sleep &amp; lock</ServerCommand><ServerCommand/>"
                "<ServerCommand>");
    strcat(xml, long_name);
    strcat(xml, "</ServerCommand><ServerCommand>Fourth</ServerCommand></root>");
    gs_server_commands_t parsed = {false, 0, 0, rows, 3};
    assert(gs_parse_server_commands(xml, strlen(xml), &parsed) == GS_OK);
    assert(parsed.permission_known);
    assert(parsed.permission == 1114111u);
    assert(parsed.permission & GS_PERMISSION_SERVER_COMMANDS);
    /* Capped at the capacity; the fourth would be index 3 and is dropped. */
    assert(parsed.count == 3u);
    assert(strcmp(rows[0], "Sleep & lock") == 0);
    assert(rows[1][0] == '\0');
    assert(strlen(rows[2]) == 63u);

    /* A name cut inside a multibyte character keeps whole characters only. */
    char utf8[256] = "<root><ServerCommand>";
    char *end = utf8 + strlen(utf8);
    memset(end, 'a', 62);
    strcpy(end + 62, "\xe2\x82\xac</ServerCommand></root>");
    assert(gs_parse_server_commands(utf8, strlen(utf8), &parsed) == GS_OK);
    assert(parsed.count == 1u && strlen(rows[0]) == 62u);

    const char tabs[] = "<root><ServerCommand>a\r\nb\tc</ServerCommand></root>";
    assert(gs_parse_server_commands(tabs, strlen(tabs), &parsed) == GS_OK);
    assert(strcmp(rows[0], "a  b c") == 0);

    const char denied[] = "<root><Permission>130816</Permission></root>";
    assert(gs_parse_server_commands(denied, strlen(denied), &parsed) == GS_OK);
    assert(parsed.permission_known && !(parsed.permission & GS_PERMISSION_SERVER_COMMANDS));
    assert(parsed.count == 0u);

    const char sunshine[] = "<root status_code=\"200\"><hostname>pc</hostname></root>";
    assert(gs_parse_server_commands(sunshine, strlen(sunshine), &parsed) == GS_OK);
    assert(!parsed.permission_known && parsed.count == 0u);
    return 0;
}
"""
        compiler = shutil.which("cc")
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "server_commands.c"
            binary = Path(directory) / "server_commands"
            source.write_text(code)
            subprocess.run(
                [
                    compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(ROOT / "src/gamestream"),
                    str(source), str(ROOT / "src/gamestream/server_commands.c"),
                    str(ROOT / "src/gamestream/mini_xml.c"),
                    "-o", str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
