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
#define HUD_LINE_COUNT 12u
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
inline constexpr unsigned kHudMaxLines = HUD_LINE_COUNT;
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

// Glyphs that fit between HUD_TEXT_X and the right edge of the overlay.
#define HUD_TEXT_COLUMNS ((HUD_WIDTH - HUD_TEXT_X) / HUD_GLYPH_WIDTH)

// Milliseconds from microseconds in at most five glyphs: two decimals below
// 100 ms ("1.23"), whole milliseconds above ("116"), capped at 99999.
inline const char *hud_ms(char (&text)[16], uint64_t us)
{
    if (us >= 100000u)
        snprintf(text, sizeof(text), "%llu",
                 (unsigned long long)std::min<uint64_t>(us / 1000u, 99999u));
    else
        snprintf(text, sizeof(text), "%llu.%02llu", (unsigned long long)(us / 1000u),
                 (unsigned long long)((us % 1000u) / 10u));
    return text;
}

// Session counters in at most six glyphs: "99999", then "100K".."99999K", then "M".
inline const char *hud_count(char (&text)[16], uint64_t count)
{
    if (count < 100000u)
        snprintf(text, sizeof(text), "%llu", (unsigned long long)count);
    else if (count < 100000000u)
        snprintf(text, sizeof(text), "%lluK", (unsigned long long)(count / 1000u));
    else
        snprintf(text, sizeof(text), "%lluM",
                 (unsigned long long)std::min<uint64_t>(count / 1000000u, 99999u));
    return text;
}

inline const char *vrr_profile_name(uint32_t profile)
{
    return profile == 1u   ? " Low Latency"
           : profile == 2u ? " Balanced"
           : profile == 3u ? " Smooth"
                           : "";
}

// Sum of the measured stages from host capture to flip submission. It leaves out
// controller input, the TV's processing and scanout, so it is a lower bound.
// Every term is an average over the last one-second window.
inline uint64_t hud_pipeline_estimate_us(const native_agc_metrics_t *metrics)
{
    uint64_t total = metrics->decode_average_us + metrics->queue_delay_average_us +
                     metrics->present_wait_average_us + metrics->render_average_us;
    if (metrics->host_latency_samples)
        total += uint64_t(metrics->host_average_tenths_ms) * 100u;
    if (metrics->reassembly_samples)
        total += metrics->reassembly_average_us;
    if (metrics->rtt_valid)
        total += uint64_t(metrics->rtt_ms) * 500u;
    return total;
}

// Milliseconds with one decimal from microseconds ("7.3"), for the compact line.
inline const char *hud_ms_short(char (&text)[16], uint64_t us)
{
    snprintf(text, sizeof(text), "%llu.%llu",
             (unsigned long long)std::min<uint64_t>(us / 1000u, 99999u),
             (unsigned long long)((us % 1000u) / 100u));
    return text;
}

/* One line: what a player glances at from the couch. The total is the detailed
 * view's latency estimate; enc is the host's processing time and dec the decode
 * average, so the line names the stages that usually dominate. Kept within about
 * 95 columns so the medium size still fits kHudMaxWidth. */
inline void format_compact_line(char *line, size_t capacity, const native_agc_metrics_t *metrics,
                                uint32_t video_height, int hdr)
{
    char total[16], host[16] = "N/A", decode[16], rtt[16] = "N/A";
    hud_ms_short(total, hud_pipeline_estimate_us(metrics));
    if (metrics->host_latency_samples)
        hud_ms_short(host, uint64_t(metrics->host_average_tenths_ms) * 100u);
    hud_ms_short(decode, metrics->decode_average_us);
    if (metrics->rtt_valid)
        snprintf(rtt, sizeof(rtt), "%u", metrics->rtt_ms);
    snprintf(line, capacity,
             "%u.%u FPS  %up %s%s  %u.%u Mbps  total %s ms: enc %s dec %s RTT %s  loss %u.%02u%%",
             metrics->rendering_fps_x100 / 100u, (metrics->rendering_fps_x100 % 100u) / 10u,
             video_height,
             metrics->video_codec == 2 ? "PyroWave"
             : metrics->video_codec    ? "HEVC"
                                       : "H.264",
             hdr ? " HDR" : "", metrics->bitrate_kbps / 1000u,
             (metrics->bitrate_kbps % 1000u) / 100u, total, host, decode, rtt,
             metrics->network_drop_percent_x100 / 100u, metrics->network_drop_percent_x100 % 100u);
}

inline void refresh_compact_hud(uint8_t *surface, const native_agc_metrics_t *metrics,
                                uint32_t video_height, int hdr, uint8_t ink)
{
    char line[112];
    format_compact_line(line, sizeof(line), metrics, video_height, hdr);
    hud.lines = 0;
    hud_line(surface, 0, ink, line);
    hud_draw(surface, true, ink);
}

typedef char HudLines[HUD_LINE_COUNT][112];

// Twelve rows of at most HUD_TEXT_COLUMNS glyphs, grouped as stream and output,
// network, decode, then the presentation path and its total.
inline void format_hud_lines(HudLines &lines, const native_agc_metrics_t *metrics,
                             uint32_t video_width, uint32_t video_height, uint32_t output_width,
                             uint32_t output_height, uint32_t output_refresh_x100, int hdr)
{
    char a[16], b[16], c[16], d[16], e[16];
    const bool pyrowave = metrics->video_codec == 2;
    const bool vrr = metrics->vrr_api_active && metrics->pacing_mode != 0u;

    char slices[32] = "";
    if (!pyrowave)
        snprintf(slices, sizeof(slices), " | slices %u/%u", metrics->slices_observed,
                 metrics->slices_requested);
    char scaled[32] = "";
    if (output_width != video_width || output_height != video_height)
        snprintf(scaled, sizeof(scaled), " -> %ux%u", output_width, output_height);
    // Codec as Moonlight names it: "HEVC 10-bit HDR", "PyroWave 4:4:4 10-bit SDR".
    char depth[24] = "";
    if (metrics->bit_depth > 8u)
        snprintf(depth, sizeof(depth), " %u-bit%s", metrics->bit_depth, hdr ? "" : " SDR");
    snprintf(lines[0], sizeof(lines[0]), "Stream  %ux%u%s %s%s%s%s | host %u.%02u fps%s",
             video_width, video_height, scaled,
             pyrowave               ? "PyroWave"
             : metrics->video_codec ? "HEVC"
                                    : "H.264",
             metrics->chroma_444 ? " 4:4:4" : "", depth, hdr ? " HDR" : "",
             metrics->incoming_fps_x100 / 100u, metrics->incoming_fps_x100 % 100u, slices);

    // Under VRR the measured rate follows the frames; name the HDMI mode beside it
    // when the two differ by more than 1 Hz.
    char mode[24] = "";
    const uint32_t mode_x100 = metrics->mode_refresh_x100;
    if (mode_x100 && (mode_x100 > output_refresh_x100 ? mode_x100 - output_refresh_x100
                                                      : output_refresh_x100 - mode_x100) > 100u)
        snprintf(mode, sizeof(mode), " (mode %u.%02u)", mode_x100 / 100u, mode_x100 % 100u);
    char cadence[32] = "";
    if (vrr && metrics->vrr_repeat_factor && metrics->vrr_target_x100)
        snprintf(cadence, sizeof(cadence), " | %ux %u.%02u Hz", metrics->vrr_repeat_factor,
                 metrics->vrr_target_x100 / 100u, metrics->vrr_target_x100 % 100u);
    snprintf(lines[1], sizeof(lines[1]), "Output  %u.%02u Hz%s | %s%s%s%s",
             output_refresh_x100 / 100u, output_refresh_x100 % 100u, mode,
             moonlight::effective_pacing_name(metrics->pacing_mode, metrics->vrr_api_active != 0),
             metrics->pacing_mode == 2u && vrr ? vrr_profile_name(metrics->vrr_profile)
             : metrics->pacing_mode == 2u      ? " (VRR refused)"
                                               : "",
             // Active VRR always flips with VSync, so the row leaves it out for room.
             cadence,
             vrr                      ? ""
             : metrics->vsync_enabled ? " | VSync on"
                                      : " | VSync off");

    char flips[32] = "";
    if (metrics->scanout_fps_x100)
        snprintf(flips, sizeof(flips), " | flips %u.%02u", metrics->scanout_fps_x100 / 100u,
                 metrics->scanout_fps_x100 % 100u);
    snprintf(lines[2], sizeof(lines[2]),
             "Frames  net %u.%02u | decoded %u.%02u | new %u.%02u%s fps",
             metrics->received_fps_x100 / 100u, metrics->received_fps_x100 % 100u,
             metrics->decoded_fps_x100 / 100u, metrics->decoded_fps_x100 % 100u,
             metrics->rendering_fps_x100 / 100u, metrics->rendering_fps_x100 % 100u, flips);

    char rtt[32] = "RTT N/A";
    if (metrics->rtt_valid)
        snprintf(rtt, sizeof(rtt), "RTT %u ms +-%u", metrics->rtt_ms, metrics->rtt_variance_ms);
    snprintf(lines[3], sizeof(lines[3]), "Net     %s | %u.%u Mbps (peak %u.%u) | %u.%02uK pkt/s",
             rtt, metrics->bitrate_kbps / 1000u, (metrics->bitrate_kbps % 1000u) / 100u,
             metrics->peak_bitrate_kbps / 1000u, (metrics->peak_bitrate_kbps % 1000u) / 100u,
             metrics->packets_per_second_x100 / 100000u,
             (metrics->packets_per_second_x100 % 100000u) / 1000u);

    char lost[40];
    if (pyrowave)
        snprintf(lost, sizeof(lost), "packets lost %s", hud_count(a, metrics->lost_packets));
    else
        snprintf(lost, sizeof(lost), "frames lost %u.%02u%%",
                 metrics->network_drop_percent_x100 / 100u,
                 metrics->network_drop_percent_x100 % 100u);
    // Everything on this row covers the last 60 seconds; session totals are in the logs.
    snprintf(lines[4], sizeof(lines[4]), "Loss 60s %s | FEC fixed %s failed %s | invalid %s", lost,
             hud_count(b, metrics->fec_recovered_packets),
             hud_count(c, metrics->fec_failed_packets), hud_count(d, metrics->invalid_packets));

    if (pyrowave)
        snprintf(lines[5], sizeof(lines[5]), "Decode  PyroWave RADV GPU | %s ms avg | load %u%%",
                 hud_ms(a, metrics->decode_average_us), metrics->decoder_load_permille / 10u);
    else
        snprintf(lines[5], sizeof(lines[5]),
                 "Decode  Videodec2 %s x%u/%u cores | %s avg %s p95 ms | load %u%%",
                 metrics->pipeline_depth > 1u ? "adaptive" : "classic",
                 metrics->pipeline_depth ? metrics->pipeline_depth : 1u, metrics->decoder_cores,
                 hud_ms(a, metrics->decode_average_us), hud_ms(b, metrics->decode_p95_us),
                 metrics->decoder_load_permille / 10u);

    // Shares cover the last second, like Moonlight's network jitter drops; PyroWave's
    // counts cover the last minute, like the Loss row.
    const uint32_t unshown = std::min(metrics->not_displayed_percent_x100, 10000u);
    if (pyrowave)
        snprintf(lines[6], sizeof(lines[6]),
                 "Drops   never shown %u.%02u%% | 60s rejected %s partial %s bad flips %s",
                 unshown / 100u, unshown % 100u, hud_count(a, metrics->rejected_frames),
                 hud_count(b, metrics->partial_frames), hud_count(c, metrics->flip_errors));
    else
        snprintf(lines[6], sizeof(lines[6]),
                 "Drops   never shown %u.%02u%% | decoder backlog %u.%02u%%", unshown / 100u,
                 unshown % 100u, metrics->decoder_drop_percent_x100 / 100u,
                 metrics->decoder_drop_percent_x100 % 100u);

    if (!metrics->host_latency_samples)
        snprintf(lines[7], sizeof(lines[7]), "Host    processing N/A");
    else
        snprintf(lines[7], sizeof(lines[7]),
                 "Host    processing %u.%u ms avg | %u.%u min | %u.%u max",
                 metrics->host_average_tenths_ms / 10u, metrics->host_average_tenths_ms % 10u,
                 metrics->host_min_tenths_ms / 10u, metrics->host_min_tenths_ms % 10u,
                 metrics->host_max_tenths_ms / 10u, metrics->host_max_tenths_ms % 10u);

    if (metrics->reassembly_samples)
        snprintf(lines[8], sizeof(lines[8]), "Arrive  reassembly %s ms avg | %s max",
                 hud_ms(a, metrics->reassembly_average_us), hud_ms(b, metrics->reassembly_max_us));
    else
        snprintf(lines[8], sizeof(lines[8]), "Arrive  reassembly N/A");

    snprintf(lines[9], sizeof(lines[9]), "Queue   %u frames | %s ms avg | %s max",
             metrics->pending_frames, hud_ms(a, metrics->queue_delay_average_us),
             hud_ms(b, metrics->queue_delay_max_us));

    snprintf(lines[10], sizeof(lines[10]),
             "Present %s %s/%s ms | wait %s/%s ms (avg/max) | reserve %s ms",
             pyrowave ? "render" : "submit", hud_ms(a, metrics->render_average_us),
             hud_ms(b, metrics->render_max_us), hud_ms(c, metrics->present_wait_average_us),
             hud_ms(d, metrics->present_wait_max_us), hud_ms(e, metrics->pacing_reserve_us));

    snprintf(lines[11], sizeof(lines[11]),
             "Latency ~%s ms estimated, host to flip (%s input and TV)",
             hud_ms(a, hud_pipeline_estimate_us(metrics)),
             metrics->rtt_valid ? "incl. RTT/2; excl." : "excl. network,");
}

inline void refresh_hud_surface(uint8_t *surface, const native_agc_metrics_t *metrics,
                                uint32_t video_width, uint32_t video_height, uint32_t output_width,
                                uint32_t output_height, uint32_t output_refresh_x100, int hdr)
{
    uint8_t *luma = surface;
    const uint8_t text_luma = hdr ? 143u : 255u;
    HudLines lines;

    if (stream_panel::statistics_style() == stream_panel::StatisticsCompact)
    {
        refresh_compact_hud(surface, metrics, video_height, hdr, text_luma);
        return;
    }
    format_hud_lines(lines, metrics, video_width, video_height, output_width, output_height,
                     output_refresh_x100, hdr);
    hud.lines = 0;
    for (unsigned row = 0; row < HUD_LINE_COUNT; ++row)
        hud_line(luma, row, text_luma, lines[row]);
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
