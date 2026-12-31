// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace pl_lsfg
{
// One word for scene rejection followed by a word per 64x64 tile.
// Keep these dimensions in sync with scene.comp and display.glsl.
constexpr uint32_t choice_words(uint32_t width, uint32_t height)
{
    return 1 + ((width + 63) / 64) * ((height + 63) / 64);
}
static_assert(choice_words(1920, 1080) == 511);
} // namespace pl_lsfg
