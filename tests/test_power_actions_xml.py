# ps5-native-app-boilerplate - power actions xml tests.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""What a PC says about sleep, and its answers to the request."""

from __future__ import annotations

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

CODE = r"""
#include "power_actions.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static gs_sleep_offer_t parse(const char *fields)
{
    char xml[1024];
    gs_sleep_offer_t offer;
    snprintf(xml, sizeof(xml), "<root status_code=\"200\">%s</root>", fields);
    gs_parse_sleep_offer(xml, strlen(xml), &offer);
    return offer;
}

#define KNOWN "<PowerActionVersion>1</PowerActionVersion>"
#define READY KNOWN "<SleepSupported>1</SleepSupported><SleepAllowed>1</SleepAllowed>" \
    "<SleepAvailable>1</SleepAvailable>"

int main(void)
{
    gs_sleep_offer_t offer = parse("<hostname>pc</hostname>");
    assert(!offer.known && !offer.supported && !offer.allowed && !offer.token[0]);
    offer = parse("<PowerActionVersion>2</PowerActionVersion><SleepSupported>1</SleepSupported>");
    assert(!offer.known && !offer.supported);
    offer = parse(KNOWN "<SleepSupported>1</SleepSupported><SleepAllowed>0</SleepAllowed>");
    assert(offer.known && offer.supported && !offer.allowed && !offer.token[0]);
    offer = parse(READY "<SleepToken>0123abCD-_</SleepToken>");
    assert(offer.allowed && !strcmp(offer.token, "0123abCD-_"));
    /* A busy PC sends no token; one that comes anyway is not used. */
    offer = parse(KNOWN "<SleepSupported>1</SleepSupported><SleepAllowed>1</SleepAllowed>"
                        "<SleepAvailable>0</SleepAvailable><SleepToken>ab</SleepToken>");
    assert(offer.allowed && !offer.token[0]);
    /* Nothing that could change the request's path or headers. */
    assert(!parse(READY "<SleepToken>ab&amp;x=1</SleepToken>").token[0]);
    assert(!parse(READY "<SleepToken>ab cd</SleepToken>").token[0]);
    assert(!parse(READY "<SleepToken></SleepToken>").token[0]);
    char field[256], token[GS_SLEEP_TOKEN_CAPACITY + 1];
    memset(token, 'a', sizeof(token));
    token[GS_SLEEP_TOKEN_CAPACITY] = 0;
    snprintf(field, sizeof(field), "<SleepToken>%s</SleepToken>", token);
    char full[512];
    snprintf(full, sizeof(full), "%s%s", READY, field);
    assert(!parse(full).token[0]);

    assert(gs_sleep_answer(202) == HOST_SLEEP_ACCEPTED);
    assert(gs_sleep_answer(200) == HOST_SLEEP_FAILED);
    assert(gs_sleep_answer(400) == HOST_SLEEP_FAILED);
    assert(gs_sleep_answer(401) == HOST_SLEEP_NOT_ALLOWED);
    assert(gs_sleep_answer(403) == HOST_SLEEP_NOT_ALLOWED);
    assert(gs_sleep_answer(409) == HOST_SLEEP_BUSY);
    assert(gs_sleep_answer(501) == HOST_SLEEP_NOT_SUPPORTED);
    assert(gs_sleep_answer(503) == HOST_SLEEP_FAILED);
    return 0;
}
"""


class PowerActionsXmlTests(unittest.TestCase):
    def test_offers_and_answers(self):
        compiler = shutil.which("cc")
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "power_actions_test.c"
            binary = Path(directory) / "power_actions_test"
            source.write_text(CODE)
            subprocess.run(
                [
                    compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(ROOT / "src/gamestream"),
                    str(source), str(ROOT / "src/gamestream/power_actions.c"),
                    str(ROOT / "src/gamestream/mini_xml.c"),
                    "-o", str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
