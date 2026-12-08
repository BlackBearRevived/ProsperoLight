/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <cstddef>
#include <cstdint>

struct NativeAgcOutputGeometry
{
    std::uint32_t width;
    std::uint32_t height;
    std::size_t framebuffer_bytes;
};

// AGC sampler word recovered and hardware-validated by the native texture probe.
// Its 0x09500000 filtered variant performs bilinear image scaling; the probe's
// 0x08000000 variant is nearest-neighbour and must not be used for 1440p output.
constexpr std::uint32_t kNativeAgcBilinearSamplerWord = 0x09500000u;

// A chosen output size (Output resolution setting). The framebuffer sizes keep
// the 2 MiB granularity the direct-memory pool needs.
constexpr NativeAgcOutputGeometry native_agc_output_geometry_for_size(std::uint32_t width,
                                                                      std::uint32_t height)
{
    return width == 2560u && height == 1440u   ? NativeAgcOutputGeometry{2560u, 1440u, 0x1000000u}
           : width == 1920u && height == 1080u ? NativeAgcOutputGeometry{1920u, 1080u, 0x0a00000u}
                                               : NativeAgcOutputGeometry{3840u, 2160u, 0x2000000u};
}

// requested_width/height of 0 keep the automatic choice below: 4K for a source
// larger than 1080p, else 1080p.
constexpr NativeAgcOutputGeometry native_agc_output_geometry(std::uint32_t source_width,
                                                             std::uint32_t source_height,
                                                             std::uint32_t /*requested_fps*/ = 60u,
                                                             std::uint32_t requested_width = 0u,
                                                             std::uint32_t requested_height = 0u)
{
    if (requested_width != 0u && requested_height != 0u)
        return native_agc_output_geometry_for_size(requested_width, requested_height);
    return source_width > 1920u || source_height > 1080u
               ? NativeAgcOutputGeometry{3840u, 2160u, 0x2000000u}
               : NativeAgcOutputGeometry{1920u, 1080u, 0x0a00000u};
}
