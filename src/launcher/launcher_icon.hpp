/*
 * ps5-native-app-boilerplate - Packaged launcher icon.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "core/save_file.hpp"
#include "gfx/gl_batch.hpp"
#include "launcher/launcher_artwork.hpp"
#include "launcher/launcher_model.hpp"

namespace launcher
{
inline std::uint32_t LoadAppIcon(hui::gfx::GlBatch &batch, const std::string &app_root)
{
    std::string png;
    ArtworkImage image;
    if (!hui::save::read_file(app_root + "/sce_sys/icon0.png", &png) ||
        !DecodePoster(reinterpret_cast<const unsigned char *>(png.data()), png.size(), &image))
        return 0;
    return batch.create_texture(image.width, image.height, image.rgba.data());
}
} // namespace launcher
