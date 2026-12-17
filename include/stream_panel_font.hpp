/*
 * ps5-native-app-boilerplate - ProsperoLight stream panel font.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The stream panel draws its text with the launcher's baked distance-field font
 * (assets/fonts/inter-regular.huifont), which carries the glyphs of all 31
 * launcher languages, including the pre-shaped runs of the rendered catalogs.
 * The panel surface is drawn on the CPU, so glyphs are sampled from the font's
 * atlas here rather than by the launcher's shader.
 */
#pragma once
#include "gfx/font.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace stream_panel_font
{
namespace detail
{
inline hui::gfx::Font font;
inline std::once_flag once;
inline std::atomic<const hui::gfx::Font *> ready{nullptr};
} // namespace detail

/* The loaded font, or null before load() succeeded. */
inline const hui::gfx::Font *get()
{
    return detail::ready.load(std::memory_order_acquire);
}

/* Loads the font from `path` the first time it is called. The font stays loaded for
 * later streams (a few megabytes). Returns false when it is missing or invalid; the
 * panel then falls back to the overlay's bitmap font. */
inline bool load(const char *path)
{
    std::call_once(detail::once,
                   [path]
                   {
                       FILE *file = std::fopen(path, "rb");
                       if (!file)
                           return;
                       std::string data;
                       char block[65536];
                       size_t n;
                       while ((n = std::fread(block, 1, sizeof(block), file)) > 0 &&
                              data.size() < (32u << 20))
                           data.append(block, n);
                       const bool ok = !std::ferror(file);
                       std::fclose(file);
                       if (ok && detail::font.load(data))
                           detail::ready.store(&detail::font, std::memory_order_release);
                   });
    return get() != nullptr;
}

/* One atlas sample with bilinear filtering, in 0..1. */
inline float sample(const hui::gfx::Font &font, float u, float v)
{
    const int width = font.atlas_width(), height = font.atlas_height();
    const std::vector<std::uint8_t> &atlas = font.atlas();
    u = std::clamp(u - 0.5f, 0.0f, (float)(width - 1));
    v = std::clamp(v - 0.5f, 0.0f, (float)(height - 1));
    const int x0 = (int)u, y0 = (int)v;
    const int x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
    const float fx = u - (float)x0, fy = v - (float)y0;
    const auto at = [&](int x, int y) { return (float)atlas[(size_t)y * (size_t)width + x]; };
    const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * fx;
    const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * fx;
    return (top + (bottom - top) * fy) / 255.0f;
}

/* Rasterizes one line: `y` is the baseline and `size` the font's pixel size. Calls
 * plot(x, y, coverage) for every pixel the text covers, coverage in (0, 1], inside
 * `width` x `height`; glyphs past `clip_right` are not drawn. */
template <typename Plot>
inline void rasterize(const hui::gfx::Font &font, uint32_t width, uint32_t height, const char *text,
                      float x, float y, float size, float clip_right, Plot &&plot)
{
    std::vector<hui::gfx::GlyphQuad> quads;
    quads.reserve(64);
    font.layout(text, x, y, size, hui::gfx::Align::left, quads);
    const float right_edge = std::min(clip_right, (float)width);
    for (const hui::gfx::GlyphQuad &quad : quads)
    {
        if (quad.texture != 0 || quad.x1 <= quad.x0 || quad.y1 <= quad.y0)
            continue; // the baked fonts carry every glyph; no fallback faces here
        const float atlas_w = (float)font.atlas_width(), atlas_h = (float)font.atlas_height();
        const float du = (quad.u1 - quad.u0) * atlas_w / (quad.x1 - quad.x0);
        const float dv = (quad.v1 - quad.v0) * atlas_h / (quad.y1 - quad.y0);
        const int left = std::max(0, (int)std::floor(quad.x0));
        const int right = std::min((int)std::ceil(quad.x1), (int)std::floor(right_edge));
        const int top = std::max(0, (int)std::floor(quad.y0));
        const int bottom = std::min((int)std::ceil(quad.y1), (int)height);
        for (int py = top; py < bottom; ++py)
        {
            const float v = quad.v0 * atlas_h + ((float)py + 0.5f - quad.y0) * dv;
            for (int px = left; px < right; ++px)
            {
                const float u = quad.u0 * atlas_w + ((float)px + 0.5f - quad.x0) * du;
                // The same edge test as the launcher's text shader.
                const float distance = (sample(font, u, v) - 0.5f) * 2.0f * quad.range;
                const float coverage = std::clamp(distance + 0.5f, 0.0f, 1.0f);
                if (coverage > 0.0f)
                    plot(px, py, coverage);
            }
        }
    }
}

/* Draws one line into an 8-bit surface: `y` is the baseline, `size` the font's pixel
 * size, `ink` the value text blends toward. Glyphs past `clip_right` are not drawn. */
inline void draw(const hui::gfx::Font &font, uint8_t *luma, uint32_t width, uint32_t height,
                 const char *text, float x, float y, float size, uint8_t ink, float clip_right)
{
    rasterize(font, width, height, text, x, y, size, clip_right,
              [&](int px, int py, float coverage)
              {
                  uint8_t &pixel = luma[(size_t)py * width + px];
                  const float base = (float)pixel;
                  pixel = (uint8_t)std::lround(base + ((float)ink - base) * coverage);
              });
}
} // namespace stream_panel_font
