#!/usr/bin/env bash
# ps5-native-app-boilerplate - Host test dependency bootstrapper.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Places the GoogleTest source pinned in deps.json and prints its directory.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source=$(python3 "$root/tools/deps.py" fetch --print googletest)
[[ -f $source/googletest/src/gtest-all.cc &&
    -f $source/googletest/src/gtest_main.cc ]] || {
    echo "the pinned GoogleTest source tree is incomplete: $source" >&2
    exit 2
}
printf '%s\n' "$source"
