/*
 * ps5-native-app-boilerplate - ProsperoLight stream overlay canvas.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The overlays over a stream (statistics, menu, keyboard) are drawn on the CPU into
 * an NV12 surface that both presenters blend over the video with one constant alpha.
 * This canvas draws colour into it: filled and rounded shapes with anti-aliased
 * edges, and text in the launcher's font (stream_panel_font.hpp), falling back to
 * the overlay's 8x8 bitmap font when that font is missing.
 *
 * Luma is written per pixel; chroma, shared by each 2x2 block, follows the share of
 * the block a shape covers.
 */
#pragma once
#include "stream_panel_font.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace stream_overlay
{
static const uint8_t hud_font[96 * 8] = {
#include "../src/native_hud_font.inc"
};

/* Latin-1 letters the Portuguese panels and the ABNT2 caps need, and arrows. */
struct ExtendedGlyph
{
    uint16_t codepoint;
    uint8_t rows[8];
};
static const ExtendedGlyph hud_font_extended[] = {
    {0x00a8, {0x00, 0x36, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {0x00aa, {0x1c, 0x30, 0x3e, 0x3c, 0x00, 0x3e, 0x00, 0x00}},
    {0x00b0, {0x1c, 0x36, 0x1c, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {0x00b4, {0x30, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {0x00ba, {0x1c, 0x36, 0x1c, 0x00, 0x3e, 0x00, 0x00, 0x00}},
    {0x00c0, {0x0c, 0x00, 0x0c, 0x1e, 0x33, 0x3f, 0x33, 0x33}},
    {0x00c1, {0x30, 0x00, 0x0c, 0x1e, 0x33, 0x3f, 0x33, 0x33}},
    {0x00c2, {0x1c, 0x00, 0x0c, 0x1e, 0x33, 0x3f, 0x33, 0x33}},
    {0x00c3, {0x6e, 0x00, 0x0c, 0x1e, 0x33, 0x3f, 0x33, 0x33}},
    {0x00c7, {0x3c, 0x66, 0x03, 0x03, 0x03, 0x66, 0x3c, 0x18}},
    {0x00c9, {0x30, 0x00, 0x7f, 0x46, 0x16, 0x16, 0x46, 0x7f}},
    {0x00ca, {0x1c, 0x00, 0x7f, 0x46, 0x16, 0x16, 0x46, 0x7f}},
    {0x00cd, {0x30, 0x00, 0x1e, 0x0c, 0x0c, 0x0c, 0x0c, 0x1e}},
    {0x00d3, {0x30, 0x00, 0x1c, 0x36, 0x63, 0x63, 0x36, 0x1c}},
    {0x00d4, {0x1c, 0x00, 0x1c, 0x36, 0x63, 0x63, 0x36, 0x1c}},
    {0x00d5, {0x6e, 0x00, 0x1c, 0x36, 0x63, 0x63, 0x36, 0x1c}},
    {0x00da, {0x30, 0x00, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3f}},
    {0x00dc, {0x36, 0x00, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3f}},
    {0x00e0, {0x0c, 0x18, 0x00, 0x1e, 0x30, 0x3e, 0x33, 0x6e}},
    {0x00e1, {0x30, 0x18, 0x00, 0x1e, 0x30, 0x3e, 0x33, 0x6e}},
    {0x00e2, {0x1c, 0x36, 0x00, 0x1e, 0x30, 0x3e, 0x33, 0x6e}},
    {0x00e3, {0x6e, 0x3b, 0x00, 0x1e, 0x30, 0x3e, 0x33, 0x6e}},
    {0x00e7, {0x00, 0x00, 0x1e, 0x33, 0x03, 0x33, 0x1e, 0x18}},
    {0x00e9, {0x30, 0x18, 0x00, 0x1e, 0x33, 0x3f, 0x03, 0x1e}},
    {0x00ea, {0x1c, 0x36, 0x00, 0x1e, 0x33, 0x3f, 0x03, 0x1e}},
    {0x00ed, {0x30, 0x18, 0x00, 0x0e, 0x0c, 0x0c, 0x0c, 0x1e}},
    {0x00f3, {0x30, 0x18, 0x00, 0x1e, 0x33, 0x33, 0x33, 0x1e}},
    {0x00f4, {0x1c, 0x36, 0x00, 0x1e, 0x33, 0x33, 0x33, 0x1e}},
    {0x00f5, {0x6e, 0x3b, 0x00, 0x1e, 0x33, 0x33, 0x33, 0x1e}},
    {0x00fa, {0x30, 0x18, 0x00, 0x33, 0x33, 0x33, 0x33, 0x6e}},
    {0x00fc, {0x00, 0x33, 0x00, 0x33, 0x33, 0x33, 0x33, 0x6e}},
    {0x2190, {0x00, 0x04, 0x06, 0x7f, 0x06, 0x04, 0x00, 0x00}},
    {0x2191, {0x18, 0x3c, 0x7e, 0x18, 0x18, 0x18, 0x18, 0x00}},
    {0x2192, {0x00, 0x10, 0x30, 0x7f, 0x30, 0x10, 0x00, 0x00}},
    {0x2193, {0x18, 0x18, 0x18, 0x18, 0x7e, 0x3c, 0x18, 0x00}},
};

/* Decodes one UTF-8 character and advances text; malformed input reads as '?'. */
inline uint32_t overlay_next_codepoint(const char *&text)
{
    const uint8_t first = (uint8_t)*text++;
    if (first < 0x80u)
        return first;
    int extra = first >= 0xf0u ? 3 : first >= 0xe0u ? 2 : first >= 0xc0u ? 1 : -1;
    if (extra < 0)
        return '?';
    uint32_t codepoint = first & (0x3fu >> extra);
    while (extra--)
    {
        const uint8_t next = (uint8_t)*text;
        if ((next & 0xc0u) != 0x80u)
            return '?';
        ++text;
        codepoint = (codepoint << 6) | (next & 0x3fu);
    }
    return codepoint;
}

inline const uint8_t *overlay_glyph(uint32_t codepoint)
{
    if (codepoint >= 0x20u && codepoint <= 0x7fu)
        return hud_font + (codepoint - 0x20u) * 8u;
    for (const ExtendedGlyph &glyph : hud_font_extended)
        if (glyph.codepoint == codepoint)
            return glyph.rows;
    return hud_font + ('?' - 0x20u) * 8u;
}

/* Characters (not bytes) in a UTF-8 string. */
inline uint32_t overlay_text_columns(const char *text)
{
    uint32_t columns = 0;
    while (*text)
    {
        (void)overlay_next_codepoint(text);
        ++columns;
    }
    return columns;
}

/* Calls plot(x, y) for every set pixel of `text` in the bitmap font, scaled to
 * `glyph_width` x `glyph_height` cells, inside `width` x `height`. */
template <typename Plot>
inline void overlay_bitmap_text(uint32_t width, uint32_t height, const char *text, uint32_t x,
                                uint32_t y, uint32_t glyph_width, uint32_t glyph_height,
                                Plot &&plot)
{
    while (*text && x + glyph_width <= width && y + glyph_height <= height)
    {
        const uint8_t *glyph = overlay_glyph(overlay_next_codepoint(text));
        for (uint32_t row = 0; row < glyph_height; ++row)
        {
            const uint32_t source_row = row * 8u / glyph_height;
            for (uint32_t bit = 0; bit < glyph_width; ++bit)
                if (glyph[source_row] & (uint8_t)(1u << (bit * 8u / glyph_width)))
                    plot(x + bit, y + row);
        }
        x += glyph_width;
    }
}

inline void overlay_draw_text_scaled(uint8_t *luma, uint32_t width, uint32_t height,
                                     const char *text, uint32_t x, uint32_t y, uint8_t value,
                                     uint32_t glyph_width, uint32_t glyph_height)
{
    overlay_bitmap_text(width, height, text, x, y, glyph_width, glyph_height,
                        [&](uint32_t px, uint32_t py) { luma[py * width + px] = value; });
}

/* ---- Colour ---- */

struct Yuv
{
    uint8_t y, u, v;
};

/* BT.709 limited-range Y'CbCr of an sRGB colour (0xRRGGBB). Both presenters decode
 * the overlay with the SDR matrix even when the output is PQ-coded HDR, where the
 * same code values look far brighter, so HDR scales luma (as the grey overlays
 * always did) and chroma down. */
inline Yuv overlay_yuv(uint32_t rgb, bool hdr)
{
    const float r = float((rgb >> 16) & 255u), g = float((rgb >> 8) & 255u), b = float(rgb & 255u);
    float y = 16.0f + (0.2126f * r + 0.7152f * g + 0.0722f * b) * (219.0f / 255.0f);
    float u = (-0.1146f * r - 0.3854f * g + 0.5f * b) * (224.0f / 255.0f);
    float v = (0.5f * r - 0.4542f * g - 0.0458f * b) * (224.0f / 255.0f);
    if (hdr)
    {
        y *= 143.0f / 245.0f;
        u *= 0.6f;
        v *= 0.6f;
    }
    const auto code = [](float value)
    { return (uint8_t)std::lround(std::clamp(value, 0.0f, 255.0f)); };
    return {code(y), code(128.0f + u), code(128.0f + v)};
}

/* ---- Canvas ---- */

/* Text sizes are "glyphs": the cell height of the bitmap font. With the launcher's
 * font, a glyph of g pixels is drawn at a pixel size whose capitals are as tall as
 * the bitmap's, on a baseline 7/8 of the cell down. */
inline float overlay_font_size(float glyph)
{
    return glyph * 1.2f;
}

/* Width of `text` in pixels at `glyph`. */
inline float overlay_measure(const char *text, float glyph)
{
    if (const hui::gfx::Font *font = stream_panel_font::get())
        return font->measure(text, overlay_font_size(glyph));
    const uint32_t cell = std::max(1u, (uint32_t)std::lround(glyph));
    return (float)(overlay_text_columns(text) * cell);
}

struct Canvas
{
    uint8_t *luma;
    uint8_t *chroma;        // interleaved U, V for each 2x2 block, after the luma plane
    uint32_t width, height; // both even
    bool hdr;

    Canvas(uint8_t *surface, uint32_t surface_width, uint32_t surface_height, bool hdr_output)
        : luma(surface), chroma(surface + (size_t)surface_width * surface_height),
          width(surface_width), height(surface_height), hdr(hdr_output)
    {
    }

    Yuv color(uint32_t rgb) const
    {
        return overlay_yuv(rgb, hdr);
    }

    void clear(uint32_t rgb)
    {
        const Yuv c = color(rgb);
        memset(luma, c.y, (size_t)width * height);
        for (size_t i = 0, n = (size_t)width * (height / 2u); i < n; i += 2)
        {
            chroma[i] = c.u;
            chroma[i + 1] = c.v;
        }
    }

    /* Calls coverage(px + 0.5, py + 0.5) for each pixel of the box, a share in 0..1,
     * and blends `rgb` over it by that share times `opacity`. */
    template <typename Coverage>
    void paint(float x0, float y0, float x1, float y1, uint32_t rgb, Coverage &&coverage,
               float opacity = 1.0f)
    {
        const Yuv c = color(rgb);
        const int left = std::max(0, (int)std::floor(x0)) & ~1;
        const int top = std::max(0, (int)std::floor(y0)) & ~1;
        const int right = std::min((int)width, (int)std::ceil(x1));
        const int bottom = std::min((int)height, (int)std::ceil(y1));
        for (int by = top; by < bottom; by += 2)
            for (int bx = left; bx < right; bx += 2)
            {
                float share = 0.0f;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx)
                    {
                        const int px = bx + dx, py = by + dy;
                        if (px >= right || py >= bottom)
                            continue;
                        const float a =
                            std::clamp(coverage((float)px + 0.5f, (float)py + 0.5f), 0.0f, 1.0f) *
                            opacity;
                        if (a <= 0.0f)
                            continue;
                        uint8_t &pixel = luma[(size_t)py * width + px];
                        pixel = a >= 1.0f ? c.y : (uint8_t)std::lround(pixel + (c.y - pixel) * a);
                        share += a;
                    }
                if (share > 0.0f)
                    blend_chroma(bx, by, c, share * 0.25f);
            }
    }

    void blend_chroma(int x, int y, Yuv c, float a)
    {
        uint8_t *uv = chroma + (size_t)(y / 2) * width + (size_t)(x / 2) * 2u;
        if (a >= 1.0f)
        {
            uv[0] = c.u;
            uv[1] = c.v;
            return;
        }
        uv[0] = (uint8_t)std::lround(uv[0] + (c.u - uv[0]) * a);
        uv[1] = (uint8_t)std::lround(uv[1] + (c.v - uv[1]) * a);
    }

    void fill_rect(float x, float y, float w, float h, uint32_t rgb, float opacity = 1.0f)
    {
        paint(
            x, y, x + w, y + h, rgb,
            [&](float px, float py)
            {
                return std::min({px - x + 0.5f, x + w - px + 0.5f, 1.0f}) *
                       std::min({py - y + 0.5f, y + h - py + 0.5f, 1.0f});
            },
            opacity);
    }

    /* A box with corners of radius r. */
    void round_rect(float x, float y, float w, float h, float r, uint32_t rgb, float opacity = 1.0f)
    {
        r = std::clamp(r, 0.0f, std::min(w, h) * 0.5f);
        const float cx = x + w * 0.5f, cy = y + h * 0.5f;
        const float hx = w * 0.5f - r, hy = h * 0.5f - r;
        paint(
            x, y, x + w, y + h, rgb, [&](float px, float py)
            { return 0.5f - round_box_distance(px - cx, py - cy, hx, hy, r); }, opacity);
    }

    /* The outline of a rounded box, `thickness` wide inside its edge. */
    void round_rect_outline(float x, float y, float w, float h, float r, float thickness,
                            uint32_t rgb, float opacity = 1.0f)
    {
        r = std::clamp(r, 0.0f, std::min(w, h) * 0.5f);
        const float cx = x + w * 0.5f, cy = y + h * 0.5f;
        const float hx = w * 0.5f - r, hy = h * 0.5f - r;
        paint(
            x, y, x + w, y + h, rgb,
            [&](float px, float py)
            {
                const float d = round_box_distance(px - cx, py - cy, hx, hy, r);
                return 0.5f - std::max(d, -d - thickness);
            },
            opacity);
    }

    void circle(float cx, float cy, float r, uint32_t rgb, float opacity = 1.0f)
    {
        paint(
            cx - r - 1.0f, cy - r - 1.0f, cx + r + 1.0f, cy + r + 1.0f, rgb,
            [&](float px, float py) { return 0.5f - (std::hypot(px - cx, py - cy) - r); }, opacity);
    }

    /* A ring of radius r (to the middle of its stroke). */
    void ring(float cx, float cy, float r, float thickness, uint32_t rgb, float opacity = 1.0f)
    {
        const float outer = r + thickness * 0.5f + 1.0f;
        paint(
            cx - outer, cy - outer, cx + outer, cy + outer, rgb, [&](float px, float py)
            { return 0.5f - (std::fabs(std::hypot(px - cx, py - cy) - r) - thickness * 0.5f); },
            opacity);
    }

    /* A ring with a gap of `gap` radians centred straight up (a power symbol). */
    void arc(float cx, float cy, float r, float thickness, float gap, uint32_t rgb)
    {
        const float outer = r + thickness * 0.5f + 1.0f;
        paint(cx - outer, cy - outer, cx + outer, cy + outer, rgb,
              [&](float px, float py)
              {
                  const float dx = px - cx, dy = py - cy;
                  if (std::fabs(std::atan2(dx, -dy)) < gap * 0.5f)
                      return 0.0f;
                  return 0.5f - (std::fabs(std::hypot(dx, dy) - r) - thickness * 0.5f);
              });
    }

    /* A line with round ends. */
    void line(float ax, float ay, float bx, float by, float thickness, uint32_t rgb,
              float opacity = 1.0f)
    {
        const float pad = thickness * 0.5f + 1.0f;
        paint(
            std::min(ax, bx) - pad, std::min(ay, by) - pad, std::max(ax, bx) + pad,
            std::max(ay, by) + pad, rgb, [&](float px, float py)
            { return 0.5f - (segment_distance(px, py, ax, ay, bx, by) - thickness * 0.5f); },
            opacity);
    }

    /* A filled convex or concave polygon, anti-aliased by 4x4 supersampling. */
    void polygon(const float *points, int count, uint32_t rgb, float opacity = 1.0f)
    {
        float x0 = points[0], y0 = points[1], x1 = x0, y1 = y0;
        for (int i = 1; i < count; ++i)
        {
            x0 = std::min(x0, points[i * 2]);
            x1 = std::max(x1, points[i * 2]);
            y0 = std::min(y0, points[i * 2 + 1]);
            y1 = std::max(y1, points[i * 2 + 1]);
        }
        paint(
            x0 - 1.0f, y0 - 1.0f, x1 + 1.0f, y1 + 1.0f, rgb,
            [&](float px, float py)
            {
                int inside = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx)
                        inside += point_in_polygon(px - 0.5f + (sx + 0.5f) * 0.25f,
                                                   py - 0.5f + (sy + 0.5f) * 0.25f, points, count);
                return (float)inside / 16.0f;
            },
            opacity);
    }

    /* Draws `text` with its cell's top at y. Text wider than `max_width` is drawn
     * smaller, down to 70% of `glyph`, and anything still past the edge is cut off.
     * Returns the drawn width. */
    float text(const char *s, float x, float y, float glyph, uint32_t rgb, float max_width = 1e9f,
               float opacity = 1.0f)
    {
        const Yuv c = color(rgb);
        const auto plot = [&](int px, int py, float coverage)
        {
            const float a = coverage * opacity;
            uint8_t &pixel = luma[(size_t)py * width + px];
            pixel = (uint8_t)std::lround(pixel + (c.y - pixel) * a);
            // Thin strokes cover little of a block: pull its colour in harder.
            blend_chroma(px & ~1, py & ~1, c, std::min(1.0f, a * 0.5f));
        };
        const hui::gfx::Font *font = stream_panel_font::get();
        if (!font)
        {
            const uint32_t cell = std::max(4u, (uint32_t)std::lround(glyph));
            const uint32_t fit = std::max(1u, (uint32_t)(max_width / (float)cell));
            char clipped[512];
            snprintf(clipped, sizeof(clipped), "%s", s);
            // Cut at a character boundary past the columns that fit.
            const char *cursor = clipped;
            for (uint32_t i = 0; *cursor && i < fit; ++i)
                (void)overlay_next_codepoint(cursor);
            clipped[cursor - clipped] = '\0';
            overlay_bitmap_text(width, height, clipped, (uint32_t)std::max(0.0f, x),
                                (uint32_t)std::max(0.0f, y), cell, cell,
                                [&](uint32_t px, uint32_t py) { plot((int)px, (int)py, 1.0f); });
            return (float)(overlay_text_columns(clipped) * cell);
        }
        float size = overlay_font_size(glyph);
        float drawn = font->measure(s, size);
        if (drawn > max_width && drawn > 0.0f)
        {
            size = std::max(size * max_width / drawn, size * 0.7f);
            drawn = std::min(font->measure(s, size), max_width);
        }
        stream_panel_font::rasterize(*font, width, height, s, x, y + glyph * 0.875f, size,
                                     x + max_width, plot);
        return drawn;
    }

    float text_centered(const char *s, float x, float w, float y, float glyph, uint32_t rgb,
                        float opacity = 1.0f)
    {
        const float measured = overlay_measure(s, glyph);
        return text(s, measured < w ? x + (w - measured) * 0.5f : x, y, glyph, rgb, w, opacity);
    }

    /* Text whose right edge is `right`, at most `max_width` wide. */
    float text_right(const char *s, float right, float y, float glyph, uint32_t rgb,
                     float max_width, float opacity = 1.0f)
    {
        const float measured = std::min(overlay_measure(s, glyph), max_width);
        return text(s, right - measured, y, glyph, rgb, max_width, opacity);
    }

    static float round_box_distance(float px, float py, float hx, float hy, float r)
    {
        const float qx = std::fabs(px) - hx, qy = std::fabs(py) - hy;
        if (qx <= 0.0f && qy <= 0.0f)
            return std::max(qx, qy) - r;
        if (qx <= 0.0f)
            return qy - r;
        if (qy <= 0.0f)
            return qx - r;
        return std::hypot(qx, qy) - r;
    }

    static float segment_distance(float px, float py, float ax, float ay, float bx, float by)
    {
        const float dx = bx - ax, dy = by - ay;
        const float length = dx * dx + dy * dy;
        const float t = length > 0.0f
                            ? std::clamp(((px - ax) * dx + (py - ay) * dy) / length, 0.0f, 1.0f)
                            : 0.0f;
        return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
    }

    static int point_in_polygon(float x, float y, const float *points, int count)
    {
        int inside = 0;
        for (int i = 0, j = count - 1; i < count; j = i++)
        {
            const float xi = points[i * 2], yi = points[i * 2 + 1];
            const float xj = points[j * 2], yj = points[j * 2 + 1];
            if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
                inside ^= 1;
        }
        return inside;
    }
};
} // namespace stream_overlay
