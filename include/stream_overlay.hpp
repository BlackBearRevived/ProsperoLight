/*
 * ps5-native-app-boilerplate - ProsperoLight shared native/RADV stream overlays.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "native_agc_present.hpp"
#include "moonlight_stream_keyboard.hpp"
#include "stream_panel.hpp"
#include "stream_panel_font.hpp"
#include "frame_pacing.hpp"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstring>
#define HUD_WIDTH 832u
#define HUD_HEIGHT 220u
#define HUD_X 16u
#define HUD_Y 16u
#define HUD_TEXT_X 16u
#define HUD_GLYPH_WIDTH 10u
#define HUD_GLYPH_HEIGHT 10u
#define HUD_LINE_HEIGHT 13u
#define HUD_Y_BYTES (HUD_WIDTH * HUD_HEIGHT)
#define HUD_UV_BYTES (HUD_WIDTH * (HUD_HEIGHT / 2u))
#define HUD_SURFACE_BYTES (HUD_Y_BYTES + HUD_UV_BYTES)
#define KEYBOARD_WIDTH 1120u
#define KEYBOARD_HEIGHT 400u
#define KEYBOARD_Y 180u
#define KEYBOARD_GLYPH_WIDTH 18u
#define KEYBOARD_GLYPH_HEIGHT 18u
#define KEYBOARD_Y_BYTES (KEYBOARD_WIDTH * KEYBOARD_HEIGHT)
#define KEYBOARD_UV_BYTES (KEYBOARD_WIDTH * (KEYBOARD_HEIGHT / 2u))
#define KEYBOARD_SURFACE_BYTES (KEYBOARD_Y_BYTES + KEYBOARD_UV_BYTES)
namespace stream_overlay
{
struct FrameGraph
{
    std::array<uint32_t, 180> samples{};
    unsigned count{}, next{};
    uint64_t previous{};
    bool active{};
    void record(bool enabled, uint64_t now)
    {
        if (!enabled)
        {
            active = false;
            return;
        }
        if (!active)
        {
            count = next = 0;
            previous = 0;
            active = true;
        }
        if (previous && now >= previous)
        {
            samples[next] = unsigned(std::min<uint64_t>(now - previous, 1000000));
            next = (next + 1) % samples.size();
            count = std::min(count + 1u, unsigned(samples.size()));
        }
        previous = now;
    }
};
// Owned solely by the active presentation worker; launcher never accesses it.
inline FrameGraph graph;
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

inline void overlay_draw_text_scaled(uint8_t *luma, uint32_t width, uint32_t height,
                                     const char *text, uint32_t x, uint32_t y, uint8_t value,
                                     uint32_t glyph_width, uint32_t glyph_height)
{
    while (*text && x + glyph_width <= width && y + glyph_height <= height)
    {
        const uint8_t *glyph = overlay_glyph(overlay_next_codepoint(text));
        for (uint32_t row = 0; row < glyph_height; ++row)
        {
            uint32_t source_row = row * 8u / glyph_height;

            for (uint32_t bit = 0; bit < glyph_width; ++bit)
            {
                uint32_t source_bit = bit * 8u / glyph_width;

                if (glyph[source_row] & (uint8_t)(1u << source_bit))
                    luma[(y + row) * width + x + bit] = value;
            }
        }
        x += glyph_width;
    }
}

inline void overlay_draw_text(uint8_t *luma, uint32_t width, uint32_t height, const char *text,
                              uint32_t x, uint32_t y, uint8_t value)
{
    overlay_draw_text_scaled(luma, width, height, text, x, y, value, HUD_GLYPH_WIDTH,
                             HUD_GLYPH_HEIGHT);
}

/* The statistics overlay comes in two styles, detailed and compact, at three sizes.
 * The text is drawn at the chosen size into a surface sized to fit it, so it stays
 * sharp; both presenters read the surface's width and height with every frame. */
inline constexpr uint32_t kHudDetailedGlyph[stream_panel::StatisticsSizeCount] = {10u, 12u, 15u};
inline constexpr uint32_t kHudCompactGlyph[stream_panel::StatisticsSizeCount] = {12u, 16u, 24u};
inline constexpr uint32_t kHudMaxWidth = 1600u;
inline constexpr unsigned kHudMaxLines = 10u;
inline constexpr const char *kHudGraphLabel = "Unique-frame submit interval (CPU), 0-50 ms";

struct HudLayout
{
    uint32_t width = HUD_WIDTH, height = HUD_HEIGHT;
    uint32_t glyph = HUD_GLYPH_WIDTH;
    unsigned lines = 0;
    bool graph = true;
    char text[kHudMaxLines][112]{};
};
// Owned solely by the active presentation worker, like the frame graph.
inline HudLayout hud;

/* Queues a line of the statistics; refresh_hud_surface draws them once measured. */
inline void hud_line(uint8_t *luma, unsigned index, uint8_t value, const char *text)
{
    (void)luma;
    (void)value;
    if (index >= kHudMaxLines)
        return;
    snprintf(hud.text[index], sizeof(hud.text[index]), "%s", text);
    hud.lines = std::max(hud.lines, index + 1u);
}

struct HudMetrics
{
    uint32_t pad, top, line_height, graph_step, graph_height, label_y, graph_base;
};

inline HudMetrics hud_metrics(uint32_t glyph, unsigned lines)
{
    HudMetrics m{};
    m.pad = glyph * 16u / 10u;
    m.top = glyph * 4u / 10u;
    m.line_height = glyph + glyph * 3u / 10u;
    m.graph_step = glyph * 4u / 10u;
    m.graph_height = glyph * 5u;
    m.label_y = m.top + m.line_height * lines + glyph * 8u / 10u;
    m.graph_base = m.label_y + m.line_height + m.graph_height;
    return m;
}

/* The surface size for the queued lines at `glyph`; 0 when it does not fit. */
inline bool hud_measure(uint32_t glyph, bool with_graph, uint32_t &width, uint32_t &height)
{
    const HudMetrics m = hud_metrics(glyph, hud.lines);
    uint32_t columns = with_graph ? overlay_text_columns(kHudGraphLabel) : 0u;
    for (unsigned i = 0; i < hud.lines; ++i)
        columns = std::max(columns, overlay_text_columns(hud.text[i]));
    width = columns * glyph + m.pad * 2u;
    if (with_graph)
        width = std::max(width, (uint32_t)graph.samples.size() * m.graph_step + m.pad * 2u);
    width = (width + 7u) & ~7u;
    height = with_graph ? m.graph_base + glyph : m.top * 2u + m.line_height * hud.lines;
    height = (height + 1u) & ~1u;
    return width <= kHudMaxWidth && (size_t)width * height * 3u / 2u <= KEYBOARD_SURFACE_BYTES;
}

inline void draw_graph(uint8_t *luma, uint8_t ink)
{
    const HudMetrics m = hud_metrics(hud.glyph, hud.lines);
    overlay_draw_text_scaled(luma, hud.width, hud.height, kHudGraphLabel, m.pad, m.label_y, ink,
                             hud.glyph, hud.glyph);
    const uint32_t bar = m.graph_step > 1u ? m.graph_step - 1u : 1u;
    for (unsigned i = 0; i < graph.count; ++i)
    {
        const unsigned us = graph.samples[(graph.next + graph.samples.size() - graph.count + i) %
                                          graph.samples.size()];
        const uint32_t y = m.graph_base - std::min(50u, us / 1000u) * m.graph_height / 50u;
        for (uint32_t x = 0; x < bar; ++x)
            for (uint32_t row = y; row <= m.graph_base && row < hud.height; ++row)
                luma[row * hud.width + m.pad + i * m.graph_step + x] = ink;
    }
}

/* Lays out the queued lines at the chosen size (or the largest smaller one that fits),
 * clears the surface and draws them. */
inline void hud_draw(uint8_t *surface, bool compact, uint8_t ink)
{
    const uint8_t size = stream_panel::statistics_size();
    const uint32_t *glyphs = compact ? kHudCompactGlyph : kHudDetailedGlyph;
    hud.graph = !compact;
    for (int level = size < stream_panel::StatisticsSizeCount ? size : 0; level >= 0; --level)
    {
        hud.glyph = glyphs[level];
        if (hud_measure(hud.glyph, hud.graph, hud.width, hud.height))
            break;
    }
    const HudMetrics m = hud_metrics(hud.glyph, hud.lines);
    memset(surface, 76, (size_t)hud.width * hud.height);
    memset(surface + (size_t)hud.width * hud.height, 128, (size_t)hud.width * (hud.height / 2u));
    for (unsigned i = 0; i < hud.lines; ++i)
        overlay_draw_text_scaled(surface, hud.width, hud.height, hud.text[i], m.pad,
                                 m.top + m.line_height * i, ink, hud.glyph, hud.glyph);
    if (hud.graph)
        draw_graph(surface, ink);
}

/* One line: what a player glances at from the couch. */
inline void refresh_compact_hud(uint8_t *surface, const native_agc_metrics_t *metrics,
                                uint32_t video_height, int hdr, uint8_t ink)
{
    char line[112];
    char latency[16];
    const uint64_t decode_us = metrics->decode_average_us;
    if (metrics->rtt_valid)
        snprintf(latency, sizeof(latency), "%u ms", metrics->rtt_ms);
    else
        snprintf(latency, sizeof(latency), "N/A");
    snprintf(line, sizeof(line), "%u.%u FPS  %up %s%s  decode %llu.%llu ms  RTT %s  loss %u.%02u%%",
             metrics->rendering_fps_x100 / 100u, (metrics->rendering_fps_x100 % 100u) / 10u,
             video_height,
             metrics->video_codec == 2 ? "PyroWave"
             : metrics->video_codec    ? "HEVC"
                                       : "H.264",
             hdr ? " HDR" : "", (unsigned long long)(decode_us / 1000u),
             (unsigned long long)((decode_us % 1000u) / 100u), latency,
             metrics->network_drop_percent_x100 / 100u, metrics->network_drop_percent_x100 % 100u);
    hud.lines = 0;
    hud_line(surface, 0, ink, line);
    hud_draw(surface, true, ink);
}

inline void refresh_hud_surface(uint8_t *surface, const native_agc_metrics_t *metrics,
                                uint32_t video_width, uint32_t video_height, uint32_t output_width,
                                uint32_t output_height, uint32_t output_refresh_x100, int hdr)
{
    uint8_t *luma = surface;
    char line[112];
    const uint8_t text_luma = hdr ? 143u : 255u;
    const uint64_t decode_us = metrics->decode_average_us;
    const uint64_t p95_us = metrics->decode_p95_us;

    if (stream_panel::statistics_style() == stream_panel::StatisticsCompact)
    {
        refresh_compact_hud(surface, metrics, video_height, hdr, text_luma);
        return;
    }
    hud.lines = 0;

    snprintf(line, sizeof(line), "Video stream: %ux%u %u.%02u FPS (Codec: %s%s) / slices %u of %u",
             video_width, video_height, metrics->incoming_fps_x100 / 100u,
             metrics->incoming_fps_x100 % 100u,
             metrics->video_codec == 2 ? "PyroWave"
             : metrics->video_codec    ? "HEVC"
                                       : "H.264",
             hdr ? " / HDR" : "", metrics->slices_observed, metrics->slices_requested);
    hud_line(luma, 0, text_luma, line);
    snprintf(line, sizeof(line), "Output %ux%u %u.%02u Hz / %s / VSync %s / reserve %llu us%s",
             output_width, output_height, output_refresh_x100 / 100u, output_refresh_x100 % 100u,
             moonlight::effective_pacing_name(metrics->pacing_mode, metrics->vrr_api_active != 0),
             metrics->vsync_enabled ? "on" : "off", (unsigned long long)metrics->pacing_reserve_us,
             metrics->pacing_mode == 2 && !metrics->vrr_api_active ? " / fixed fallback" : "");
    hud_line(luma, 1, text_luma, line);
    if (metrics->video_codec == 2)
        snprintf(line, sizeof(line), "Decoder: PyroWave / RADV GPU");
    else if (metrics->pipeline_depth > 1u)
        snprintf(line, sizeof(line), "Decoder: Videodec2 adaptive x%u / %u cores (mask 0x%llx)",
                 metrics->pipeline_depth, metrics->decoder_cores,
                 (unsigned long long)metrics->decoder_cpu_mask);
    else
        snprintf(line, sizeof(line), "Decoder: Videodec2 classic / %u cores (mask 0x%llx)",
                 metrics->decoder_cores, (unsigned long long)metrics->decoder_cpu_mask);
    hud_line(luma, 2, text_luma, line);
    if (metrics->video_codec == 2)
        snprintf(
            line, sizeof(line), "GPU decode avg: %llu.%02llu ms / GPU render avg: %llu.%02llu ms",
            (unsigned long long)(decode_us / 1000), (unsigned long long)((decode_us % 1000) / 10),
            (unsigned long long)(metrics->gpu_render_average_us / 1000),
            (unsigned long long)((metrics->gpu_render_average_us % 1000) / 10));
    else
        snprintf(line, sizeof(line),
                 "Decode (last second): %llu.%02llu ms avg / %llu.%02llu ms p95 / "
                 "load %u%%",
                 (unsigned long long)(decode_us / 1000u),
                 (unsigned long long)((decode_us % 1000u) / 10u),
                 (unsigned long long)(p95_us / 1000u), (unsigned long long)((p95_us % 1000u) / 10u),
                 metrics->decoder_load_permille / 10u);
    hud_line(luma, 3, text_luma, line);
    snprintf(line, sizeof(line),
             "Frame rate: network %u.%02u / decoded %u.%02u / displayed %u.%02u FPS",
             metrics->incoming_fps_x100 / 100u, metrics->incoming_fps_x100 % 100u,
             metrics->decoded_fps_x100 / 100u, metrics->decoded_fps_x100 % 100u,
             metrics->rendering_fps_x100 / 100u, metrics->rendering_fps_x100 % 100u);
    hud_line(luma, 4, text_luma, line);
    if (metrics->video_codec == 2)
        snprintf(line, sizeof(line), "Network: rejected %u / partial %u / lost packets %llu",
                 metrics->rejected_frames, metrics->partial_frames,
                 (unsigned long long)metrics->lost_packets);
    else
        snprintf(line, sizeof(line), "Frames dropped by your network connection: %u.%02u%%",
                 metrics->network_drop_percent_x100 / 100u,
                 metrics->network_drop_percent_x100 % 100u);
    hud_line(luma, 5, text_luma, line);
    snprintf(line, sizeof(line), "Frames dropped by decoder backlog: %u.%02u%% / not displayed: %u",
             metrics->decoder_drop_percent_x100 / 100u, metrics->decoder_drop_percent_x100 % 100u,
             metrics->not_displayed);
    hud_line(luma, 6, text_luma, line);
    if (metrics->rtt_valid)
        snprintf(line, sizeof(line), "Average network latency: %u ms (variance: %u ms)",
                 metrics->rtt_ms, metrics->rtt_variance_ms);
    else
        snprintf(line, sizeof(line), "Average network latency: N/A");
    hud_line(luma, 7, text_luma, line);
    snprintf(line, sizeof(line),
             metrics->video_codec == 2
                 ? "Host processing latency: N/A"
                 : "Host processing latency min/max/average: %u.%u/%u.%u/%u.%u ms",
             metrics->host_min_tenths_ms / 10u, metrics->host_min_tenths_ms % 10u,
             metrics->host_max_tenths_ms / 10u, metrics->host_max_tenths_ms % 10u,
             metrics->host_average_tenths_ms / 10u, metrics->host_average_tenths_ms % 10u);
    hud_line(luma, 8, text_luma, line);
    snprintf(line, sizeof(line),
             metrics->video_codec == 2
                 ? "Queue: %u frames now / delay: N/A"
                 : "Queue: %u frames now / avg %llu.%02llu ms / max %llu.%02llu ms",
             metrics->pending_frames, (unsigned long long)(metrics->queue_delay_average_us / 1000u),
             (unsigned long long)((metrics->queue_delay_average_us % 1000u) / 10u),
             (unsigned long long)(metrics->queue_delay_max_us / 1000u),
             (unsigned long long)((metrics->queue_delay_max_us % 1000u) / 10u));
    hud_line(luma, 9, text_luma, line);
    hud_draw(surface, false, text_luma);
}

inline void overlay_fill_rect(uint8_t *luma, uint32_t width, uint32_t height, uint32_t x,
                              uint32_t y, uint32_t rect_width, uint32_t rect_height, uint8_t value)
{
    if (x >= width || y >= height)
        return;
    if (rect_width > width - x)
        rect_width = width - x;
    if (rect_height > height - y)
        rect_height = height - y;
    for (uint32_t row = 0; row < rect_height; ++row)
        memset(luma + (size_t)(y + row) * width + x, value, rect_width);
}

/* ---- Stream panel (menu, keyboard, shortcuts, settings, shortcut editor) ---- */

/* PQ-coded HDR output needs lower code values for the same apparent brightness. */
inline uint8_t panel_shade(uint32_t value, int hdr)
{
    return (uint8_t)(hdr ? value * 143u / 245u : value);
}

/* Panel text is laid out in "glyph" units: the cell height of the bitmap font. With the
 * launcher's font, a glyph of g pixels is drawn at a pixel size whose capitals are as
 * tall as the bitmap's, on a baseline 7/8 of the cell down. */
inline float panel_font_size(uint32_t glyph)
{
    return (float)glyph * 1.2f;
}

/* Width of `text` in pixels at `glyph`. */
inline uint32_t panel_measure(const char *text, uint32_t glyph)
{
    if (const hui::gfx::Font *font = stream_panel_font::get())
        return (uint32_t)std::ceil(font->measure(text, panel_font_size(glyph)));
    return overlay_text_columns(text) * glyph;
}

/* Draws `text` with its cell's top at y. Text wider than `max_width` is drawn smaller,
 * down to 70% of `glyph`, and anything still past the edge is cut off. */
inline void panel_text(uint8_t *luma, const char *text, uint32_t x, uint32_t y, uint32_t glyph,
                       uint8_t value, uint32_t max_width = KEYBOARD_WIDTH)
{
    const hui::gfx::Font *font = stream_panel_font::get();
    if (!font)
    {
        overlay_draw_text_scaled(luma, KEYBOARD_WIDTH, KEYBOARD_HEIGHT, text, x, y, value, glyph,
                                 glyph);
        return;
    }
    float size = panel_font_size(glyph);
    const float width = font->measure(text, size);
    if (width > (float)max_width && width > 0.0f)
        size = std::max(size * (float)max_width / width, size * 0.7f);
    const float baseline = (float)y + (float)glyph * 0.875f;
    stream_panel_font::draw(*font, luma, KEYBOARD_WIDTH, KEYBOARD_HEIGHT, text, (float)x, baseline,
                            size, value, (float)x + (float)max_width);
}

inline void panel_text_centered(uint8_t *luma, const char *text, uint32_t x, uint32_t width,
                                uint32_t y, uint32_t glyph, uint8_t value)
{
    const uint32_t text_width = panel_measure(text, glyph);
    panel_text(luma, text, x + (text_width < width ? (width - text_width) / 2u : 0u), y, glyph,
               value, width);
}

/* The biggest glyph, at most `largest`, that fits `text` in `width` pixels. */
inline uint32_t panel_fit_glyph(const char *text, uint32_t width, uint32_t largest)
{
    static const uint32_t sizes[] = {18u, 16u, 14u, 12u, 10u, 8u};
    for (uint32_t size : sizes)
        if (size <= largest && panel_measure(text, size) <= width)
            return size;
    return 8u;
}

inline void panel_header(uint8_t *luma, const char *title, const char *hint, const char *status,
                         int hdr)
{
    static const uint32_t margin = 14u;
    const uint32_t span = KEYBOARD_WIDTH - margin * 2u;
    uint32_t status_width = 0;
    if (status && status[0])
    {
        status_width = std::min(panel_measure(status, 10u), span / 2u);
        panel_text(luma, status, KEYBOARD_WIDTH - margin - status_width, 11u, 10u,
                   panel_shade(200u, hdr), status_width);
    }
    panel_text(luma, title, margin, 8u, 16u, panel_shade(245u, hdr),
               status_width ? span - status_width - 16u : span);
    panel_text(luma, hint, margin, 30u, 10u, panel_shade(190u, hdr), span);
}

inline void panel_draw_keyboard(uint8_t *luma, const stream_panel::Snapshot &s, int hdr)
{
    static const uint32_t margin = 14u;
    static const uint32_t gap = 4u;
    const uint32_t span = KEYBOARD_WIDTH - margin * 2u;
    const bool editor = s.kind == stream_panel::Kind::editor;
    const moonlight_keyboard_layout &layout = stream_panel::layout(s);
    char title[256];
    char hint[256];

    if (editor)
    {
        char chord[64];
        prosperolight::shortcuts::chord_text(layout, s.chord, s.chord_count, chord, sizeof(chord));
        snprintf(title, sizeof(title), stream_panel::text(stream_text::EditorTitle),
                 s.chord_count ? chord : stream_panel::text(stream_text::EditorEmpty));
        panel_header(luma, title, stream_panel::text(stream_text::EditorHint), s.status, hdr);
    }
    else
    {
        snprintf(title, sizeof(title), stream_panel::text(stream_text::KeyboardTitle), layout.name);
        const char *status = s.status;
        if (!status[0] && s.latches)
        {
            // Name the held modifier and how to send it on its own.
            const char *held = (s.latches & MOONLIGHT_KEYBOARD_LATCH_WIN)     ? "Win"
                               : (s.latches & MOONLIGHT_KEYBOARD_LATCH_CTRL)  ? "Ctrl"
                               : (s.latches & MOONLIGHT_KEYBOARD_LATCH_ALT)   ? "Alt"
                               : (s.latches & MOONLIGHT_KEYBOARD_LATCH_ALTGR) ? "AltGr"
                                                                              : "Shift";
            snprintf(hint, sizeof(hint), stream_panel::text(stream_text::LatchHint), held, held);
            status = hint;
        }
        panel_header(luma, title, stream_panel::text(stream_text::KeyboardHint), status, hdr);
    }

    for (uint32_t index = 0; index < layout.key_count; ++index)
    {
        const moonlight_keyboard_key &key = layout.keys[index];
        const uint32_t x = margin + key.x * span / moonlight_keyboard_units;
        const uint32_t right = margin + (key.x + key.width) * span / moonlight_keyboard_units;
        const uint32_t width = right - x - gap;
        const uint32_t y = key.row == 0 ? 48u : 102u + (key.row - 1u) * 58u;
        const uint32_t height = key.row == 0 ? 44u : 52u;
        const uint8_t latch = moonlight_keyboard_latch(key.action);
        bool marked = (latch && (s.latches & latch)) ||
                      (key.action == moonlight_keyboard_action::caps && s.caps);
        if (editor)
        {
            marked = false;
            for (int i = 0; i < s.chord_count; ++i)
                marked = marked || s.chord[i] == key.virtual_key;
        }
        const bool selected = index == s.selected;
        uint32_t fill = selected ? 225u : marked ? 140u : 70u;
        if (key.action == moonlight_keyboard_action::close && !selected)
            fill = 96u;
        overlay_fill_rect(luma, KEYBOARD_WIDTH, KEYBOARD_HEIGHT, x, y, width, height,
                          panel_shade(fill, hdr));
        const char *label =
            key.action == moonlight_keyboard_action::close
                ? stream_panel::text(stream_text::KeyClose)
            : key.virtual_key == 0x20
                ? stream_panel::text(stream_text::KeySpace)
                : moonlight_keyboard_label(layout, index, s.shifted != 0, s.caps != 0);
        const uint32_t glyph = panel_fit_glyph(label, width - 6u, 16u);
        panel_text_centered(luma, label, x, width, y + (height - glyph) / 2u, glyph,
                            panel_shade(selected ? 20u : 240u, hdr));
    }
}

inline void panel_draw_menu(uint8_t *luma, const stream_panel::Snapshot &s, int hdr)
{
    static const uint32_t margin = 14u;
    static const uint32_t gap = 12u;
    const uint32_t card_width = (KEYBOARD_WIDTH - margin * 2u - gap * 3u) / 4u;
    static const uint32_t card_height = 150u;

    panel_header(luma, stream_panel::text(stream_text::MenuTitle),
                 stream_panel::text(stream_text::MenuHint), s.status, hdr);
    for (uint32_t item = 0; item < stream_panel::MenuItemCount; ++item)
    {
        const stream_panel::MenuCard &card = stream_panel::kMenuCards[item];
        const uint32_t column = item % stream_panel::kMenuColumns;
        const uint32_t row = item / stream_panel::kMenuColumns;
        const uint32_t x = margin + column * (card_width + gap);
        const uint32_t y = 72u + row * (card_height + gap);
        const bool selected = item == s.selected;
        const uint8_t ink = panel_shade(selected ? 20u : 240u, hdr);
        const char *state = nullptr;

        overlay_fill_rect(luma, KEYBOARD_WIDTH, KEYBOARD_HEIGHT, x, y, card_width, card_height,
                          panel_shade(selected ? 225u : 70u, hdr));
        const char *title = stream_panel::text(card.title);
        panel_text_centered(luma, title, x, card_width, y + 34u,
                            panel_fit_glyph(title, card_width - 16u, 18u), ink);
        if (item == stream_panel::MenuMouse)
            state = stream_panel::text(s.mouse ? stream_text::On : stream_text::Off);
        else if (item == stream_panel::MenuStatistics)
            state = stream_panel::text(s.statistics ? stream_text::On : stream_text::Off);
        if (state)
            panel_text_centered(luma, state, x, card_width, y + 72u, 12u, ink);
        char button[128];
        snprintf(button, sizeof(button), "[%s]",
                 card.button_name ? card.button_name : stream_panel::text(card.button));
        panel_text_centered(luma, button, x, card_width, y + 110u,
                            panel_fit_glyph(button, card_width - 16u, 12u),
                            panel_shade(selected ? 60u : 180u, hdr));
    }
}

inline void panel_draw_row(uint8_t *luma, uint32_t row, bool selected, const char *name,
                           const char *detail, int hdr)
{
    static const uint32_t margin = 14u;
    const uint32_t y = 52u + row * 37u;
    const uint8_t ink = panel_shade(selected ? 20u : 240u, hdr);
    overlay_fill_rect(luma, KEYBOARD_WIDTH, KEYBOARD_HEIGHT, margin, y,
                      KEYBOARD_WIDTH - margin * 2u, 33u, panel_shade(selected ? 225u : 64u, hdr));
    const uint32_t inner = KEYBOARD_WIDTH - margin * 2u - 28u;
    uint32_t detail_width = 0;
    if (detail && detail[0])
    {
        const uint32_t glyph = 12u;
        detail_width = std::min(panel_measure(detail, glyph), 520u);
        panel_text(luma, detail, KEYBOARD_WIDTH - margin - 14u - detail_width, y + 11u, glyph, ink,
                   detail_width);
    }
    panel_text(luma, name, margin + 14u, y + 9u, 14u, ink,
               detail_width ? inner - detail_width - 24u : inner);
}

inline void panel_draw_shortcuts(uint8_t *luma, const stream_panel::Snapshot &s,
                                 const prosperolight::shortcuts::CustomList &custom, int hdr)
{
    const uint32_t rows = stream_panel::shortcut_row_count(s);
    char title[256];
    snprintf(title, sizeof(title), stream_panel::text(stream_text::ShortcutsTitle), s.selected + 1u,
             rows);
    panel_header(luma, title, stream_panel::text(stream_text::ShortcutsHint), s.status, hdr);
    for (uint32_t i = 0; i < stream_panel::kListVisible && s.first_visible + i < rows; ++i)
    {
        const uint32_t row = s.first_visible + i;
        const prosperolight::shortcuts::Shortcut *shortcut =
            stream_panel::shortcut_row(custom, row);
        char chord[64];
        if (shortcut)
        {
            prosperolight::shortcuts::chord_text(stream_panel::layout(s), shortcut->keys,
                                                 shortcut->count, chord, sizeof(chord));
            panel_draw_row(luma, i, row == s.selected, stream_panel::shortcut_name(custom, row),
                           chord, hdr);
        }
        else
            panel_draw_row(luma, i, row == s.selected, stream_panel::text(stream_text::NewShortcut),
                           stream_panel::text(stream_text::NewShortcutNote), hdr);
    }
}

inline void panel_draw_settings(uint8_t *luma, const stream_panel::Snapshot &s, int hdr)
{
    panel_header(luma, stream_panel::text(stream_text::SettingsTitle),
                 stream_panel::text(stream_text::SettingsHint), s.status, hdr);
    char speed[24];
    snprintf(speed, sizeof(speed), "<  %u%%  >",
             (unsigned)stream_panel::kMouseSpeeds[s.mouse_speed < stream_panel::kMouseSpeedCount
                                                      ? s.mouse_speed
                                                      : stream_panel::kMouseSpeedDefault]);
    static const stream_text::Id right_sticks[] = {stream_text::RightStickSmoothScroll,
                                                   stream_text::RightStickNotchScroll,
                                                   stream_text::RightStickPointer};
    char right_stick[128];
    snprintf(right_stick, sizeof(right_stick), "<  %s  >",
             stream_panel::text(
                 right_sticks[s.right_stick < std::size(right_sticks) ? s.right_stick : 0]));
    char layout[24];
    snprintf(layout, sizeof(layout), "<  %s  >", stream_panel::layout(s).name);
    char style[128];
    snprintf(style, sizeof(style), "<  %s  >",
             stream_panel::text(s.statistics_style == stream_panel::StatisticsCompact
                                    ? stream_text::StatisticsCompact
                                    : stream_text::StatisticsDetailed));
    static const stream_text::Id sizes[stream_panel::StatisticsSizeCount] = {
        stream_text::SizeSmall, stream_text::SizeMedium, stream_text::SizeLarge};
    char size[128];
    snprintf(
        size, sizeof(size), "<  %s  >",
        stream_panel::text(
            sizes[s.statistics_size < stream_panel::StatisticsSizeCount ? s.statistics_size : 0]));
    const stream_text::Id names[stream_panel::SettingItemCount] = {
        stream_text::SettingStatistics,     stream_text::SettingStatisticsStyle,
        stream_text::SettingStatisticsSize, stream_text::SettingStatisticsAtStart,
        stream_text::SettingMouseMode,      stream_text::SettingMouseSpeed,
        stream_text::SettingRightStick,     stream_text::SettingKeyboardLayout,
    };
    const char *details[stream_panel::SettingItemCount] = {
        stream_panel::text(s.statistics ? stream_text::On : stream_text::Off),
        style,
        size,
        stream_panel::text(s.statistics_at_start ? stream_text::On : stream_text::Off),
        stream_panel::text(s.mouse ? stream_text::On : stream_text::Off),
        speed,
        right_stick,
        layout,
    };
    for (uint32_t i = 0; i < stream_panel::SettingItemCount; ++i)
        panel_draw_row(luma, i, i == s.selected, stream_panel::text(names[i]), details[i], hdr);
    panel_text(luma, stream_panel::text(stream_text::SettingsFooter), 28u,
               52u + stream_panel::SettingItemCount * 37u + 14u, 10u, panel_shade(170u, hdr),
               KEYBOARD_WIDTH - 56u);
}

/* Draws the published panel into the KEYBOARD_WIDTH x KEYBOARD_HEIGHT surface. */
inline void refresh_panel_surface(uint8_t *surface, const stream_panel::Snapshot &s,
                                  const prosperolight::shortcuts::CustomList &custom, int hdr)
{
    uint8_t *luma = surface;

    memset(luma, panel_shade(40u, hdr), KEYBOARD_Y_BYTES);
    memset(surface + KEYBOARD_Y_BYTES, 128, KEYBOARD_UV_BYTES);
    switch (s.kind)
    {
    case stream_panel::Kind::menu:
        panel_draw_menu(luma, s, hdr);
        break;
    case stream_panel::Kind::keyboard:
    case stream_panel::Kind::editor:
        panel_draw_keyboard(luma, s, hdr);
        break;
    case stream_panel::Kind::shortcuts:
        panel_draw_shortcuts(luma, s, custom, hdr);
        break;
    case stream_panel::Kind::settings:
        panel_draw_settings(luma, s, hdr);
        break;
    case stream_panel::Kind::none:
        break;
    }
}

} // namespace stream_overlay
