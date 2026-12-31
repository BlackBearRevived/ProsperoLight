#!/usr/bin/env python3
# ps5-native-app-boilerplate / ProsperoLight - Fail when a build lacks the release settings.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare the settings a build was compiled with to those of a release.

Reads the receipt tools/build.sh writes (build/build-provenance.json), so it checks
the finished build and not the Makefile's text.
"""
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]

# The defaults in the Makefile: change both together.
EXPECTED = {
    "PROSPEROLIGHT_FEC_SIMD": "1",
    "PROSPEROLIGHT_OPUS_SIMD": "1",
    "PROSPEROLIGHT_FLIP_POLL_US": "200",
    "PROSPEROLIGHT_PERFORMANCE_DETAIL": "1",
    "INPUT_POLL_US": "2000",
    "VIDEO_SLICES_PER_FRAME": "8",
}


def problems(definitions):
    """One line for each setting that is missing, repeated or not the release's."""
    found = {}
    for definition in definitions:
        name, _, value = definition.partition("=")
        found.setdefault(name, []).append(value)
    return [f"{name}: expected {value}, built with {', '.join(found.get(name, ['nothing']))}"
            for name, value in EXPECTED.items() if found.get(name) != [value]]


def main():
    if len(sys.argv) > 2:
        sys.exit("usage: tools/check-release-settings.py [build-provenance.json]")
    receipt = Path(sys.argv[1]) if len(sys.argv) == 2 else ROOT / "build/build-provenance.json"
    wrong = problems(json.loads(receipt.read_text(encoding="utf-8"))["definitions"])
    if wrong:
        sys.exit("This build does not use the release settings:\n  " + "\n  ".join(wrong))
    print("Release settings: " + " ".join(f"{name}={value}" for name, value in EXPECTED.items()))


if __name__ == "__main__":
    main()
