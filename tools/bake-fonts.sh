#!/usr/bin/env bash
# ps5-native-app-boilerplate - ProsperoLight launcher fonts.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Rebuilds the distance-field fonts in assets/fonts from the typefaces the UI
# kit carries (third_party/ps5-homebrew-ui/third_party/fonts, pinned in
# deps.json) and the Noto subsets in third_party/fonts/i18n. Each line of the
# table is: source file, output name, pixel size, distance-field range.

set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
kit=$(python3 "$root/tools/deps.py" fetch --print ps5-homebrew-ui)
fonts="$kit/third_party/fonts"
cxx=$(command -v "${HOST_CXX:-clang++}")
mkdir -p "$root/build/host" "$root/assets/fonts"
"$cxx" -std=c++20 -O2 -w -I"$kit/third_party/stb" -I"$kit/src" \
    "$root/tools/font-baker/bake_font.cpp" -o "$root/build/host/bake_font"
fallback=("$root"/third_party/fonts/i18n/NotoSans{,Arabic,Hebrew,Devanagari,Tamil,Thai,SC,TC,JP,KR}.ttf)
while read -r source output size range; do
    [[ -n $source ]] || continue
    "$root/build/host/bake_font" "$fonts/$source" \
        "$root/assets/fonts/$output.huifont" "$size" "$range" 4096 "$root/tools/i18n/codepoints.txt" "$root/tools/i18n/glyphs.tsv" "${fallback[@]}"
done <<'FONTS'
Inter-Regular.ttf inter-regular 56 8
Inter-SemiBold.ttf inter-semibold 56 8
Montserrat-Medium.ttf montserrat-medium 56 8
DejaVuSansMono.ttf dejavu-sans-mono 52 8
FONTS
# The licence texts ship with the app; trailing blanks are dropped as they are copied.
for license in "$fonts"/*-LICENSE.txt "$root"/third_party/fonts/i18n/*-LICENSE.txt; do
    sed 's/[[:space:]]*$//' "$license" > "$root/assets/fonts/${license##*/}"
done
