/*
 * ps5-native-app-boilerplate - ProsperoLight shared native/RADV stream overlays.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Everything drawn over a stream: the statistics (a card at the top left, or a bar
 * across the top), and the panel (the stream menu, shortcuts and settings in a dock
 * at the right edge, the keyboard across the bottom). Each is drawn on the CPU into
 * one NV12 surface (stream_canvas.hpp) that the native AGC presenter or the PyroWave
 * renderer blends over the video with a constant alpha, at the place place() gives.
 * Sizes are in pixels of a 1920x1080 output; larger outputs scale them by a whole
 * number.
 */
#pragma once
#include "auto_bitrate.hpp"
#include "native_agc_present.hpp"
#if PROSPEROLIGHT_UPSCALE
#include "pyrowave/video/upscale_profile.hpp"
#endif
#include "moonlight_stream_keyboard.hpp"
#include "stream_canvas.hpp"
#include "stream_panel.hpp"
#include "stream_panel_font.hpp"
#include "frame_pacing.hpp"
#include "statistics_graphs.hpp"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstring>
#define HUD_LINE_COUNT 13u
// The longest a detailed statistics row may be, in characters.
#define HUD_TEXT_COLUMNS 81u
// The keyboard spans the bottom of the screen; the other panels are a dock at the right.
#define KEYBOARD_WIDTH 1920u
#define KEYBOARD_HEIGHT 496u
#define DOCK_WIDTH 576u
#define DOCK_HEIGHT 1080u
#define NOTICE_WIDTH 960u
#define NOTICE_HEIGHT 112u
// One allocation holds whichever overlay is shown, the largest being the keyboard.
#define OVERLAY_SURFACE_BYTES (KEYBOARD_WIDTH * KEYBOARD_HEIGHT * 3u / 2u)
static_assert(DOCK_WIDTH * DOCK_HEIGHT <= KEYBOARD_WIDTH * KEYBOARD_HEIGHT,
              "the dock must fit the overlay allocation");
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

/* ---- Where an overlay goes ---- */

inline constexpr uint32_t kBaseWidth = 1920u, kBaseHeight = 1080u;
// The TV-safe area leaves these margins on each side of a 1920x1080 output.
inline constexpr uint32_t kSafeInsetX = 64u, kSafeInsetY = 36u;
// The statistics card's distance from the corner.
inline constexpr uint32_t kHudMargin = 16u;

enum class Anchor : uint8_t
{
    top_left, // the statistics card, inside the TV-safe area
    top,      // the compact statistics bar
    right,    // the dock
    bottom,   // the keyboard
};

/* A drawn overlay surface: its size, where it goes and how opaque it is. */
struct SurfaceLayout
{
    uint32_t width = 0, height = 0;
    Anchor anchor = Anchor::top_left;
    float alpha = 0.85f;
};

struct Placement
{
    uint32_t x, y, scale;
};

/* Where `surface` goes on an output of out_width x out_height. The dock and the keyboard
 * reach the screen's edges; their content keeps out of the TV-safe margins itself. */
inline Placement place(const SurfaceLayout &surface, uint32_t out_width, uint32_t out_height,
                       bool tv_safe)
{
    const uint32_t scale = std::max(1u, out_width / kBaseWidth);
    const uint32_t width = surface.width * scale, height = surface.height * scale;
    const uint32_t inset_x = tv_safe ? out_width * kSafeInsetX / kBaseWidth : 0u;
    const uint32_t inset_y = tv_safe ? out_height * kSafeInsetY / kBaseHeight : 0u;
    const auto centre = [](uint32_t room, uint32_t size)
    { return room > size ? (room - size) / 2u : 0u; };
    const auto end = [](uint32_t room, uint32_t size) { return room > size ? room - size : 0u; };
    switch (surface.anchor)
    {
    case Anchor::top:
        return {centre(out_width, width), inset_y, scale};
    case Anchor::right:
        return {end(out_width, width), centre(out_height, height), scale};
    case Anchor::bottom:
        return {centre(out_width, width), end(out_height, height), scale};
    case Anchor::top_left:
        break;
    }
    return {inset_x + kHudMargin * scale, inset_y + kHudMargin * scale, scale};
}

/* ---- Colours (Aurora's in-stream palette, PlayStation's button colours) ---- */

namespace palette
{
inline constexpr uint32_t dock = 0x0E1116, keyboard = 0x14171C;
inline constexpr uint32_t card = 0x1C2028, card_focus = 0x2A303B, focus = 0x3B82F6;
inline constexpr uint32_t checked = 0x2563EB, checked_focus = 0xBFDBFE;
inline constexpr uint32_t divider = 0x2A2E37, quit = 0xB3261E;
inline constexpr uint32_t text = 0xF3F4F6, dim = 0x9CA3AF, hint = 0xC8CCD4, note = 0xD1D5DB;
inline constexpr uint32_t accent = 0x60A5FA, warn = 0xF2C318;
inline constexpr uint32_t key = 0x2C2F36, key_close = 0x4B5563, key_marked = 0x1D4ED8;
inline constexpr uint32_t key_selected = 0xE5E7EB, text_selected = 0x111318;
inline constexpr uint32_t switch_off = 0x3A3F4A, scroll_thumb = 0x6B7280;
inline constexpr uint32_t hud = 0x101216, hud_header = 0x08090B, hud_box = 0x23262C;
inline constexpr uint32_t bar = 0x0B0D10;
inline constexpr uint32_t good = 0x4CAF50, fair = 0xFFEB3B, bad = 0xF44336;
inline constexpr uint32_t plate = 0x101C36, plate_edge = 0x2F4470, plate_ink = 0xF2F7F8;
inline constexpr uint32_t cross = 0x70E1DC, circle = 0xFF8793, square = 0xD18BE5;
inline constexpr uint32_t triangle = 0x69D997;
} // namespace palette

/* Panels hide most of the picture behind them; statistics leave more of it. */
inline constexpr float kPanelAlpha = 0.9f, kHudAlpha = 0.85f, kHudBarAlpha = 0.72f;

/* ---- Statistics ---- */

/* Detailed and compact statistics come in three sizes. They are
 * drawn at the chosen size into a surface sized to fit them, so they stay sharp; both
 * presenters read the surface's layout with every frame. */
inline constexpr uint32_t kHudDetailedGlyph[stream_panel::StatisticsSizeCount] = {10u, 12u, 15u};
inline constexpr uint32_t kHudCompactGlyph[stream_panel::StatisticsSizeCount] = {12u, 16u, 24u};
inline constexpr uint32_t kHudMaxWidth = 1600u;
inline constexpr unsigned kHudMaxLines = HUD_LINE_COUNT;
inline constexpr const char *kHudGraphLabel = "Unique-frame submit interval (CPU), 0-50 ms";

struct HudLayout
{
    uint32_t width = 0, height = 0;
    uint32_t glyph = 0;
    unsigned lines = 0;
    bool graph = true;
    Anchor anchor = Anchor::top_left;
    float alpha = kHudAlpha;
    char text[kHudMaxLines][112]{};

    SurfaceLayout surface() const
    {
        return {width, height, anchor, alpha};
    }
};
// Owned solely by the active presentation worker, like the frame graph.
inline HudLayout hud;

/* Queues a row of the detailed statistics; the card lays them out once all are in. */
inline void hud_line(uint8_t *luma, unsigned index, uint8_t value, const char *text)
{
    (void)luma;
    (void)value;
    if (index >= kHudMaxLines)
        return;
    snprintf(hud.text[index], sizeof(hud.text[index]), "%s", text);
    hud.lines = std::max(hud.lines, index + 1u);
}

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

inline const char *output_signal(const native_agc_metrics_t *metrics)
{
    using prosperolight::hdr::Signal;
    switch (metrics->display_signal)
    {
    case Signal::Unknown:
        return " TV ?";
    case Signal::Sdr:
        return " TV SDR";
    case Signal::Hdr:
        return " TV HDR";
    default:
        return "";
    }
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
             hdr && metrics->display_signal == prosperolight::hdr::Signal::Sdr       ? " HDR/TV SDR"
             : hdr && metrics->display_signal == prosperolight::hdr::Signal::Unknown ? " HDR/TV ?"
             : hdr                                                                   ? " HDR"
                                                                                     : "",
             metrics->bitrate_kbps / 1000u, (metrics->bitrate_kbps % 1000u) / 100u, total, host,
             decode, rtt, metrics->network_drop_percent_x100 / 100u,
             metrics->network_drop_percent_x100 % 100u);
}

typedef char HudLines[HUD_LINE_COUNT][112];

// Rows of at most HUD_TEXT_COLUMNS glyphs, grouped as stream and output, network,
// decode, then the presentation path and its total. The last one is empty unless the
// PC sends capture times.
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
    snprintf(lines[1], sizeof(lines[1]), "Output  %u.%02u Hz%s%s | %s%s%s%s",
             output_refresh_x100 / 100u, output_refresh_x100 % 100u, mode,
             hdr ? output_signal(metrics) : "",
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

    char rtt[48] = "RTT N/A";
    if (metrics->rtt_valid)
        snprintf(rtt, sizeof(rtt), "RTT %u ms +-%u", metrics->rtt_ms, metrics->rtt_variance_ms);
    if (address_family[0])
        snprintf(rtt + strlen(rtt), sizeof(rtt) - strlen(rtt), " | %s", address_family);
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
#if PROSPEROLIGHT_PYROWAVE_PROBE
    bool has_probe = pyrowave;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    has_probe |= metrics->post_decode_active != 0;
#endif
    if (has_probe && metrics->pyrowave_probe[0])
        snprintf(lines[10], sizeof(lines[10]), "Present %s", metrics->pyrowave_probe);
#endif

    snprintf(lines[11], sizeof(lines[11]),
             "Latency ~%s ms estimated, host to flip (%s input and TV)",
             hud_ms(a, hud_pipeline_estimate_us(metrics)),
             metrics->rtt_valid ? "incl. RTT/2; excl." : "excl. network,");

    lines[12][0] = '\0';
    const auto &capture = metrics->capture;
    if (capture.samples)
    {
        char f[16];
        snprintf(lines[12], sizeof(lines[12]),
                 "Capture %s ms +-%s | PC %s | network %s | decode %s | wait %s",
                 hud_ms(a, capture.total_us), hud_ms(b, capture.uncertainty_us),
                 hud_ms(c, capture.pc_us), hud_ms(d, capture.network_us),
                 hud_ms(e, capture.decode_us), hud_ms(f, capture.wait_us));
    }
}

/* Lines of `text` no wider than `room` at `glyph`, broken between words (the launcher
 * font's own wrapping). Returns how many it wrote, at most max_lines. */
inline int overlay_wrap(const char *text, float room, float glyph, char (*out)[256], int max_lines)
{
    if (!text[0] || max_lines <= 0)
        return 0;
    if (const hui::gfx::Font *font = stream_panel_font::get())
    {
        int count = 0;
        for (const std::string &line : font->wrap(text, overlay_font_size(glyph), room))
        {
            if (count == max_lines)
                break;
            snprintf(out[count++], sizeof(out[0]), "%s", line.c_str());
        }
        return count;
    }
    snprintf(out[0], sizeof(out[0]), "%s", text);
    return 1;
}

inline uint32_t round_up(uint32_t value, uint32_t step)
{
    return (value + step - 1u) / step * step;
}

/* The estimate's colour, as Aurora's quality dot: green to 25 ms, yellow to 30 ms,
 * red beyond. */
inline uint32_t hud_quality_color(uint64_t estimate_us)
{
    return estimate_us <= 25000u   ? palette::good
           : estimate_us <= 30000u ? palette::fair
                                   : palette::bad;
}

/* One line: what a player glances at from the couch, after a dot in the estimate's
 * colour, across the top of the screen as Aurora's compact bar. */
inline void refresh_compact_hud(uint8_t *surface, const native_agc_metrics_t *metrics,
                                uint32_t video_height, int hdr, uint8_t ink, bool tv_safe)
{
    char line[112];
    format_compact_line(line, sizeof(line), metrics, video_height, hdr);
    hud.lines = 0;
    hud_line(surface, 0, ink, line);
    const uint8_t size = stream_panel::statistics_size();
    const uint32_t glyph = kHudCompactGlyph[size < stream_panel::StatisticsSizeCount ? size : 0];
    const float g = (float)glyph;
    hud.width = kBaseWidth;
    hud.height = round_up((uint32_t)std::lround(g * 2.1f), 2u);
    hud.glyph = glyph;
    hud.graph = false;
    hud.anchor = Anchor::top;
    hud.alpha = kHudBarAlpha;
    Canvas canvas(surface, hud.width, hud.height, hdr != 0);
    canvas.clear(palette::bar);
    const float left = (tv_safe ? (float)kSafeInsetX : 0.0f) + g;
    canvas.circle(left + g * 0.35f, (float)hud.height * 0.5f, g * 0.32f,
                  hud_quality_color(hud_pipeline_estimate_us(metrics)));
    const float x = left + g * 1.15f;
    canvas.text(line, x, ((float)hud.height - g) * 0.5f, g, palette::text,
                (float)hud.width - left - x);
}

/* The detailed card's rows: the queued statistics under friendlier names. */
struct HudRow
{
    const char *key;   // how the queued row starts
    const char *label; // what the card calls it
};
inline constexpr HudRow kHudRows[HUD_LINE_COUNT] = {
    {"Stream", "Video"}, {"Output", "Display"},     {"Frames", "Frames"},
    {"Net", "Link"},     {"Loss 60s", "Loss 60 s"}, {"Decode", "Decoder"},
    {"Drops", "Drops"},  {"Host", "Host"},          {"Arrive", "Arrival"},
    {"Queue", "Queue"},  {"Present", "Present"},    {"Latency", "Estimate"},
    {"Capture", "Capture to display"},
};
inline constexpr unsigned kHudNetworkRows[] = {3u, 4u, 8u};
inline constexpr unsigned kHudStreamRows[] = {0u, 1u, 2u, 5u, 6u, 7u, 9u, 10u};
inline constexpr unsigned kHudEstimateRow = 11u;
inline constexpr unsigned kHudCaptureRows[] = {12u};
inline constexpr const char *kHudCaptureNote =
    "Capture to display is measured. It does not include the TV's own processing or the "
    "controller's input delay.";
inline constexpr float kHudScale[stream_panel::StatisticsSizeCount] = {1.0f, 1.25f, 1.6f};
inline constexpr float kHudCardWidth = 440.0f;
inline constexpr uint32_t kHudMaxHeight = kBaseHeight - 2u * (kHudMargin + kSafeInsetY);

/* A queued row without its leading name ("Net     RTT 3 ms" -> "RTT 3 ms"). */
inline const char *hud_row_value(unsigned row)
{
    const char *text = hud.text[row];
    const size_t length = strlen(kHudRows[row].key);
    if (strncmp(text, kHudRows[row].key, length) == 0)
        text += length;
    while (*text == ' ')
        ++text;
    return text;
}

/* Splits a row's value at its " | " separators into lines no wider than `room`. */
inline int hud_wrap(const char *value, float room, float glyph, char (*out)[112], int max_lines)
{
    int count = 0;
    while (*value)
    {
        const char *separator = strstr(value, " | ");
        const int length = separator ? (int)(separator - value) : (int)strlen(value);
        char joined[232] = "";
        if (count > 0)
            snprintf(joined, sizeof(joined), "%s | %.*s", out[count - 1], length, value);
        if (count > 0 && strlen(joined) < sizeof(out[0]) && overlay_measure(joined, glyph) <= room)
            snprintf(out[count - 1], sizeof(out[0]), "%s", joined);
        else if (count < max_lines)
            snprintf(out[count++], sizeof(out[0]), "%.*s", length, value);
        else
            break;
        value = separator ? separator + 3 : value + length;
    }
    return count;
}

inline void format_host_mode(char *line, size_t capacity, const HostMode &request)
{
    if (!request.matched || request.fps <= 0)
    {
        if (capacity)
            line[0] = '\0';
        return;
    }
    char rate[20];
    if (request.fps >= 1000)
        snprintf(rate, sizeof(rate), "%d.%02d", request.fps / 1000, request.fps % 1000 / 10);
    else
        snprintf(rate, sizeof(rate), "%d", request.fps);
    snprintf(line, capacity, i18n::tr("Host mode: %dx%d @ %s (matched)"), request.width,
             request.height, rate);
}

/* Aurora's performance card: a title bar, the three numbers a player watches in boxes
 * (frame rate, the latency estimate in its quality colour, ping), the network and
 * stream rows, the estimate's note and the frame graph. With no canvas it only
 * measures. Returns the height. */
inline float hud_card(Canvas *canvas, const native_agc_metrics_t *metrics, int hdr, float k,
                      float width)
{
    const float pad = 14.0f * k, inner = width - pad * 2.0f;
    const float row_glyph = 11.0f * k, line_height = row_glyph * 1.45f;
    const float header = 36.0f * k;
    if (canvas)
    {
        canvas->fill_rect(0.0f, 0.0f, width, header, palette::hud_header);
        canvas->text("Performance", pad, (header - 14.0f * k) * 0.5f, 14.0f * k, palette::text,
                     inner * 0.6f);
        char badge[48];
        snprintf(badge, sizeof(badge), "%s%s",
                 metrics->video_codec == 2 ? "PyroWave"
                 : metrics->video_codec    ? "HEVC"
                                           : "H.264",
                 hdr ? "  HDR" : "");
        canvas->text_right(badge, width - pad, (header - 11.0f * k) * 0.5f, 11.0f * k, palette::dim,
                           inner * 0.38f);
    }
    float y = header + 10.0f * k;

    const uint64_t estimate = hud_pipeline_estimate_us(metrics);
    char fps[16], latency[16], ping[16] = "N/A";
    snprintf(fps, sizeof(fps), "%u.%u", metrics->rendering_fps_x100 / 100u,
             (metrics->rendering_fps_x100 % 100u) / 10u);
    hud_ms_short(latency, estimate);
    if (metrics->rtt_valid)
        snprintf(ping, sizeof(ping), "%u", metrics->rtt_ms);
    const struct
    {
        const char *value, *unit, *caption;
        uint32_t color;
    } boxes[3] = {
        {fps, "(FPS)", "Game", palette::text},
        {latency, "(ms)", "Latency", hud_quality_color(estimate)},
        {ping, "(ms)", "Ping", palette::text},
    };
    const float gap = 8.0f * k, box_width = (inner - gap * 2.0f) / 3.0f, box_height = 80.0f * k;
    for (unsigned i = 0; canvas && i < 3u; ++i)
    {
        const float x = pad + (float)i * (box_width + gap);
        canvas->round_rect(x, y, box_width, box_height, 8.0f * k, palette::hud_box);
        canvas->text_centered(boxes[i].value, x, box_width, y + 8.0f * k, 22.0f * k,
                              boxes[i].color);
        canvas->text_centered(boxes[i].unit, x, box_width, y + 37.0f * k, 10.0f * k, palette::dim);
        canvas->text_centered(boxes[i].caption, x, box_width, y + 55.0f * k, 11.0f * k,
                              palette::note);
    }
    y += box_height + 14.0f * k;

    const auto draw_row = [&](const char *label, const char *value)
    {
        const float room =
            std::max(inner - overlay_measure(label, row_glyph) - 16.0f * k, inner * 0.45f);
        char lines[4][112];
        int n = hud_wrap(value, room, row_glyph, lines, 4);
        if (n == 0)
        {
            lines[0][0] = '\0';
            n = 1;
        }
        if (canvas)
        {
            canvas->text(label, pad, y, row_glyph, palette::dim, inner - room);
            for (int j = 0; j < n; ++j)
                canvas->text_right(lines[j], width - pad, y + (float)j * line_height, row_glyph,
                                   palette::text, room);
        }
        y += (float)n * line_height + 3.0f * k;
    };
    const auto section = [&](const char *title, const unsigned *rows, size_t count)
    {
        if (canvas)
            canvas->text(title, pad, y, 12.0f * k, palette::text, inner);
        y += 12.0f * k * 1.7f;
        for (size_t i = 0; i < count; ++i)
        {
            const unsigned row = rows[i];
            if (row >= hud.lines)
                continue;
            draw_row(kHudRows[row].label, hud_row_value(row));
        }
    };
    section("Network", kHudNetworkRows, std::size(kHudNetworkRows));
    char automatic[112];
    moonlight::auto_bitrate::format_status(automatic, sizeof(automatic),
                                           moonlight::auto_bitrate::status());
    if (automatic[0])
        draw_row("Auto bitrate", automatic);
    y += 4.0f * k;
    if (canvas)
        canvas->fill_rect(pad, y, inner, std::max(1.0f, k), palette::divider);
    y += 10.0f * k;
    section("Stream", kHudStreamRows, std::size(kHudStreamRows));
    if (metrics->capture.samples)
        section("Measured delay", kHudCaptureRows, std::size(kHudCaptureRows));
#if PROSPEROLIGHT_UPSCALE
    const auto &s = metrics->upscale;
    if (s.filter)
    {
        const char *filter = s.filter == UpscaleProfile::Ls1Quality ? i18n::tr("LS1 Quality")
                             : s.filter == UpscaleProfile::Ls1Performance
                                 ? i18n::tr("LS1 Performance")
                             : s.filter == UpscaleProfile::Fsr  ? "AMD FSR 1"
                             : s.filter == UpscaleProfile::Luma ? i18n::tr("Adaptive luma")
                             : s.filter == UpscaleProfile::Cas  ? "AMD CAS"
                                                                : i18n::tr("Bilinear");
        draw_row(i18n::tr("Upscaling"), filter);
        if (s.filter != UpscaleProfile::Cas && s.filter != UpscaleProfile::Linear)
        {
            char level[8];
            snprintf(level, sizeof(level), "%u", s.sharpness);
            draw_row(i18n::tr("Sharpness"), level);
            if (s.deband)
                draw_row(i18n::tr("Debanding"), i18n::tr("On"));
        }
        if (s.preview)
            draw_row(i18n::tr("Split preview"), i18n::tr("On"));
        char value[80];
        snprintf(value, sizeof(value), "%u.%02u fps | GPU %u us", metrics->rendering_fps_x100 / 100,
                 metrics->rendering_fps_x100 % 100, s.real_us);
        draw_row(i18n::tr("Real"), value);
        snprintf(value, sizeof(value), "%u.%02u fps | GPU %u us", s.generated_fps_x100 / 100,
                 s.generated_fps_x100 % 100, s.midpoint_us);
        draw_row(i18n::tr("Generated"), value);
    }
#endif

    if (host_mode.matched)
    {
        char request[256], lines[3][256];
        format_host_mode(request, sizeof(request), host_mode);
        const int n = overlay_wrap(request, inner, row_glyph, lines, 3);
        for (int i = 0; canvas && i < n; ++i)
            canvas->text(lines[i], pad, y + (float)i * line_height, row_glyph, palette::text,
                         inner);
        y += (float)n * line_height;
    }

    const auto draw_note = [&](const char *note)
    {
        const float glyph = 10.0f * k;
        char lines[3][256];
        const int n = overlay_wrap(note, inner, glyph, lines, 3);
        y += 4.0f * k;
        for (int i = 0; canvas && i < n; ++i)
            canvas->text(lines[i], pad, y + (float)i * glyph * 1.4f, glyph, palette::dim, inner);
        y += (float)n * glyph * 1.4f;
    };
    if (kHudEstimateRow < hud.lines)
        draw_note(hud_row_value(kHudEstimateRow));
    if (metrics->capture.samples)
        draw_note(kHudCaptureNote);

    // The frame graph: one bar per unique frame, 0-50 ms tall.
    y += 8.0f * k;
    if (canvas)
        canvas->text(kHudGraphLabel, pad, y, 10.0f * k, palette::dim, inner);
    y += 10.0f * k * 1.6f;
    const float graph_height = 44.0f * k;
    if (canvas)
    {
        const float base = y + graph_height;
        canvas->fill_rect(pad, base, inner, std::max(1.0f, k), palette::divider);
        const float step = inner / (float)graph.samples.size();
        const float bar = std::max(1.0f, step - std::max(1.0f, step * 0.3f));
        for (unsigned i = 0; i < graph.count; ++i)
        {
            const unsigned us =
                graph.samples[(graph.next + graph.samples.size() - graph.count + i) %
                              graph.samples.size()];
            const float height = std::min(50.0f, (float)us / 1000.0f) * graph_height / 50.0f;
            canvas->fill_rect(pad + (float)i * step, base - height, bar, height, palette::accent);
        }
    }
    return y + graph_height + pad;
}

/* Lays out the queued rows at the chosen size (or the largest smaller one that fits
 * the screen), then draws the card. */
inline void hud_draw_detailed(uint8_t *surface, const native_agc_metrics_t *metrics, int hdr)
{
    const uint8_t size = stream_panel::statistics_size();
    int level = size < stream_panel::StatisticsSizeCount ? size : 0;
    uint32_t width = 0, height = 0;
    for (; level >= 0; --level)
    {
        const float k = kHudScale[level];
        width = round_up((uint32_t)std::lround(kHudCardWidth * k), 16u);
        height =
            round_up((uint32_t)std::ceil(hud_card(nullptr, metrics, hdr, k, (float)width)), 2u);
        if (level == 0 ||
            (height <= kHudMaxHeight && (size_t)width * height * 3u / 2u <= OVERLAY_SURFACE_BYTES))
            break;
    }
    level = std::max(level, 0);
    hud.width = width;
    hud.height = std::min(height, kHudMaxHeight);
    hud.glyph = kHudDetailedGlyph[level];
    hud.graph = true;
    hud.anchor = Anchor::top_left;
    hud.alpha = kHudAlpha;
    Canvas canvas(surface, hud.width, hud.height, hdr != 0);
    canvas.clear(palette::hud);
    hud_card(&canvas, metrics, hdr, kHudScale[level], (float)width);
}

inline void draw_graphs(uint8_t *surface, int hdr)
{
    using namespace statistics_graphs;
    const auto start = clock_us();
    const uint64_t span = uint64_t(history.seconds) * 1000000;
    hud.width = 544;
    hud.height = 516;
    hud.anchor = Anchor::top_left;
    hud.alpha = kHudAlpha;
    hud.graph = true;
    hud.lines = 0;
    Canvas canvas(surface, hud.width, hud.height, hdr != 0);
    canvas.clear(palette::hud);
    char label[112];
    snprintf(label, sizeof(label), "Graphs   %u s     Budget %.2f ms     Draw %llu us",
             history.seconds, history.budget / 1000.0, (unsigned long long)history.cost);
    canvas.text(label, 16, 14, 13, palette::text, 512);
    canvas.text("Repeat", 16, 40, 12, palette::fair, 80);
    canvas.text("Drop / loss", 115, 40, 12, palette::bad, 120);
    canvas.text("FEC recovery", 252, 40, 12, palette::good, 150);
    canvas.text("Target", 446, 40, 12, palette::dim, 80);
    auto plot = [&](const Plot &series, const char *name, float y, unsigned ceiling, bool target)
    {
        constexpr unsigned width = 512;
        // Preserve the tallest spike in each pixel column even at 120 Hz / 10 s.
        struct Column
        {
            unsigned height, marks;
        };
        std::array<Column, width> bars{};
        auto stats = series.window(
            start, span, history.scratch,
            [&](const Sample &s)
            {
                auto &bar = bars[width - 1 - (start - s.at) * (width - 1) / span];
                bar.height = std::max(
                    bar.height, 1u + unsigned(uint64_t(std::min(s.us, ceiling)) * 69 / ceiling));
                bar.marks |= s.marks;
            });
        canvas.text(name, 16, y, 13, palette::text, 156);
        if (stats.n)
        {
            snprintf(label, sizeof(label), "min %.2f   avg %.2f   p99 %.2f ms",
                     stats.minimum / 1000.0, stats.average / 1000.0, stats.p99 / 1000.0);
            canvas.text_right(label, 528, y, 12, palette::dim, 350);
        }
        const float base = y + 94;
        canvas.fill_rect(16, base - 70, width, 70, palette::hud_box);
        for (unsigned i = 0; i < width; ++i)
        {
            const auto &bar = bars[i];
            if (bar.height)
                canvas.fill_rect(16 + i, base - bar.height, 1, bar.height, palette::accent);
            if (bar.marks & Drop)
                canvas.fill_rect(16 + i, base - 70, 2, 9, palette::bad);
            if (bar.marks & (Repeat | Recovery))
                canvas.fill_rect(16 + i, base - 60, 2, 8,
                                 bar.marks & Repeat ? palette::fair : palette::good);
        }
        if (target)
            canvas.fill_rect(16, base - 70.0f * history.budget / ceiling, width, 1, palette::dim);
    };
    plot(history.frame, "Frame time", 66, history.budget * 3, true);
    plot(history.jitter, "Network jitter", 176, history.budget * 2, false);
    plot(history.decode, "Decode time", 286, history.budget * 3, true);
    plot(history.latency, "Latency estimate", 396, 100000, false);
    history.cost = clock_us() - start;
}

inline void refresh_hud_surface(uint8_t *surface, const native_agc_metrics_t *metrics,
                                uint32_t video_width, uint32_t video_height, uint32_t output_width,
                                uint32_t output_height, uint32_t output_refresh_x100, int hdr,
                                bool tv_safe = false)
{
    uint8_t *luma = surface;
    const uint8_t text_luma = hdr ? 143u : 255u;
    HudLines lines;

    if (statistics_graphs::history.enabled &&
        stream_panel::statistics_style() == stream_panel::StatisticsGraphs)
    {
        draw_graphs(surface, hdr);
        return;
    }
    if (stream_panel::statistics_style() == stream_panel::StatisticsCompact)
    {
        refresh_compact_hud(surface, metrics, video_height, hdr, text_luma, tv_safe);
        return;
    }
    format_hud_lines(lines, metrics, video_width, video_height, output_width, output_height,
                     output_refresh_x100, hdr);
    hud.lines = 0;
    for (unsigned row = 0; row < HUD_LINE_COUNT; ++row)
        hud_line(luma, row, text_luma, lines[row]);
    hud_draw_detailed(surface, metrics, hdr);
}

/* ---- PlayStation buttons ---- */

using stream_panel::Button;

// The panel being drawn names a keyboard's keys instead of the controller's buttons.
// Owned solely by the active presentation worker.
inline bool panel_key_names = false;

/* The key that does what a button does in the panel (keyboard_control.hpp), or null
 * for the arrows. */
inline const char *button_key(Button button)
{
    switch (button)
    {
    case Button::cross:
        return "Enter";
    case Button::circle:
        return "Esc";
    case Button::square:
        return "Del";
    case Button::triangle:
        return "F2";
    case Button::l1:
        return "Shift+Tab";
    case Button::r1:
        return "Tab";
    case Button::options:
        return "F1";
    case Button::menu_keys:
        return "Ctrl+Alt+Shift+O";
    default:
        return nullptr;
    }
}

/* Width of a button drawn `size` tall: a disc, or a wider cap for the shoulder
 * buttons and the touchpad. */
inline float button_width(Button button, float size)
{
    if (const char *key = panel_key_names ? button_key(button) : nullptr)
        return std::max(size, overlay_measure(key, size * 0.38f) + size * 0.5f);
    switch (button)
    {
    case Button::none:
        return 0.0f;
    case Button::l1:
    case Button::r1:
    case Button::touchpad:
        return size * 1.4f;
    default:
        return size;
    }
}

/* Draws a button as docs/images/buttons does (art 40 units tall): the face buttons'
 * symbols in their colours on a dark plate. Returns its width. */
inline float draw_button(Canvas &c, Button button, float x, float cy, float size)
{
    const float k = size / 40.0f, top = cy - size * 0.5f, width = button_width(button, size);
    const auto X = [&](float u) { return x + u * k; };
    const auto Y = [&](float v) { return top + v * k; };
    if (button == Button::none)
        return 0.0f;
    if (const char *key = panel_key_names ? button_key(button) : nullptr)
    {
        const float glyph = size * 0.38f, height = size * 0.8f;
        c.round_rect(x, cy - height * 0.5f, width, height, 6.0f * k, palette::plate);
        c.round_rect_outline(x, cy - height * 0.5f, width, height, 6.0f * k, 1.5f * k,
                             palette::plate_edge);
        c.text_centered(key, x, width, cy - glyph * 0.5f, glyph, palette::plate_ink);
        return width;
    }
    if (width > size)
    {
        c.round_rect(X(2.75f), Y(6.75f), 50.5f * k, 26.5f * k, 9.0f * k, palette::plate);
        c.round_rect_outline(X(2.75f), Y(6.75f), 50.5f * k, 26.5f * k, 9.0f * k, 1.5f * k,
                             palette::plate_edge);
    }
    else
    {
        c.circle(X(20.0f), Y(20.0f), 19.0f * k, palette::plate);
        c.ring(X(20.0f), Y(20.0f), 18.25f * k, 1.5f * k, palette::plate_edge);
    }
    switch (button)
    {
    case Button::cross:
        c.line(X(13.5f), Y(13.5f), X(26.5f), Y(26.5f), 3.2f * k, palette::cross);
        c.line(X(26.5f), Y(13.5f), X(13.5f), Y(26.5f), 3.2f * k, palette::cross);
        break;
    case Button::circle:
        c.ring(X(20.0f), Y(20.0f), 7.5f * k, 3.0f * k, palette::circle);
        break;
    case Button::square:
        c.round_rect_outline(X(11.5f), Y(11.5f), 17.0f * k, 17.0f * k, 2.5f * k, 3.0f * k,
                             palette::square);
        break;
    case Button::triangle:
        c.line(X(20.0f), Y(11.6f), X(28.4f), Y(26.2f), 3.0f * k, palette::triangle);
        c.line(X(28.4f), Y(26.2f), X(11.6f), Y(26.2f), 3.0f * k, palette::triangle);
        c.line(X(11.6f), Y(26.2f), X(20.0f), Y(11.6f), 3.0f * k, palette::triangle);
        break;
    case Button::options:
        for (float v : {14.5f, 20.0f, 25.5f})
            c.line(X(13.5f), Y(v), X(26.5f), Y(v), 2.6f * k, palette::plate_ink);
        break;
    case Button::l1:
    case Button::r1:
    {
        const float glyph = 13.0f * k;
        c.text_centered(button == Button::l1 ? "L1" : "R1", x, width, cy - glyph * 0.5f, glyph,
                        palette::plate_ink);
        break;
    }
    case Button::touchpad:
        c.round_rect_outline(X(9.8f), Y(11.3f), 36.4f * k, 17.4f * k, 6.2f * k, 2.4f * k,
                             palette::plate_ink);
        c.line(X(28.0f), Y(12.5f), X(28.0f), Y(27.5f), 2.0f * k, palette::plate_ink);
        break;
    case Button::left_right:
    {
        const float left[] = {X(9.5f), Y(20.0f), X(17.0f), Y(14.0f), X(17.0f), Y(26.0f)};
        const float right[] = {X(30.5f), Y(20.0f), X(23.0f), Y(14.0f), X(23.0f), Y(26.0f)};
        c.polygon(left, 3, palette::plate_ink);
        c.polygon(right, 3, palette::plate_ink);
        break;
    }
    case Button::menu_keys: // only as a key
    case Button::none:
        break;
    }
    return width;
}

/* ---- Menu icons (Material-style, on a 24-unit grid) ---- */

enum class Icon : uint8_t
{
    keyboard,
    mouse,
    bolt,
    chart,
    gear,
    play,
    logout,
    power,
    chevron,
    terminal,
    text,
};

inline void draw_icon(Canvas &c, Icon icon, float x, float y, float size, uint32_t rgb)
{
    const float k = size / 24.0f, stroke = 1.9f * k;
    const auto X = [&](float u) { return x + u * k; };
    const auto Y = [&](float v) { return y + v * k; };
    switch (icon)
    {
    case Icon::keyboard:
        c.round_rect_outline(X(1.5f), Y(5.0f), 21.0f * k, 14.0f * k, 2.5f * k, stroke, rgb);
        for (int row = 0; row < 2; ++row)
            for (int column = 0; column < 5; ++column)
                c.circle(X(5.5f + (float)column * 3.25f), Y(9.0f + (float)row * 3.2f), 1.05f * k,
                         rgb);
        c.line(X(8.0f), Y(15.6f), X(16.0f), Y(15.6f), stroke, rgb);
        break;
    case Icon::mouse:
        c.round_rect_outline(X(5.5f), Y(2.0f), 13.0f * k, 20.0f * k, 6.5f * k, stroke, rgb);
        c.line(X(12.0f), Y(5.5f), X(12.0f), Y(9.5f), stroke, rgb);
        break;
    case Icon::bolt:
    {
        const float points[] = {X(14.0f), Y(1.5f),  X(4.5f),  Y(13.5f), X(11.0f), Y(13.5f),
                                X(9.5f),  Y(22.5f), X(19.5f), Y(9.5f),  X(13.0f), Y(9.5f)};
        c.polygon(points, 6, rgb);
        break;
    }
    case Icon::chart:
        c.round_rect(X(3.5f), Y(12.0f), 4.5f * k, 8.5f * k, k, rgb);
        c.round_rect(X(9.75f), Y(7.0f), 4.5f * k, 13.5f * k, k, rgb);
        c.round_rect(X(16.0f), Y(3.0f), 4.5f * k, 17.5f * k, k, rgb);
        break;
    case Icon::gear:
        for (int i = 0; i < 8; ++i)
        {
            const float angle = (float)i * 0.785398f;
            c.line(X(12.0f + std::cos(angle) * 6.5f), Y(12.0f + std::sin(angle) * 6.5f),
                   X(12.0f + std::cos(angle) * 9.2f), Y(12.0f + std::sin(angle) * 9.2f), 3.2f * k,
                   rgb);
        }
        c.ring(X(12.0f), Y(12.0f), 5.6f * k, 3.4f * k, rgb);
        break;
    case Icon::play:
    {
        const float points[] = {X(7.0f), Y(4.5f), X(19.5f), Y(12.0f), X(7.0f), Y(19.5f)};
        c.polygon(points, 3, rgb);
        break;
    }
    case Icon::logout:
        c.line(X(10.0f), Y(4.0f), X(5.0f), Y(4.0f), stroke, rgb);
        c.line(X(5.0f), Y(4.0f), X(5.0f), Y(20.0f), stroke, rgb);
        c.line(X(5.0f), Y(20.0f), X(10.0f), Y(20.0f), stroke, rgb);
        c.line(X(10.0f), Y(12.0f), X(20.5f), Y(12.0f), stroke, rgb);
        c.line(X(16.5f), Y(8.0f), X(20.5f), Y(12.0f), stroke, rgb);
        c.line(X(16.5f), Y(16.0f), X(20.5f), Y(12.0f), stroke, rgb);
        break;
    case Icon::power:
        c.arc(X(12.0f), Y(13.0f), 7.5f * k, 2.1f * k, 1.3f, rgb);
        c.line(X(12.0f), Y(2.5f), X(12.0f), Y(11.0f), 2.1f * k, rgb);
        break;
    case Icon::chevron:
        c.line(X(9.0f), Y(5.5f), X(15.5f), Y(12.0f), stroke, rgb);
        c.line(X(15.5f), Y(12.0f), X(9.0f), Y(18.5f), stroke, rgb);
        break;
    case Icon::terminal:
        // A command prompt: a window with ">_".
        c.round_rect_outline(X(1.5f), Y(3.5f), 21.0f * k, 17.0f * k, 2.5f * k, stroke, rgb);
        c.line(X(6.0f), Y(8.5f), X(10.0f), Y(12.0f), stroke, rgb);
        c.line(X(10.0f), Y(12.0f), X(6.0f), Y(15.5f), stroke, rgb);
        c.line(X(12.0f), Y(16.0f), X(18.0f), Y(16.0f), stroke, rgb);
        break;
    case Icon::text:
        // A letter T and the cursor after it.
        c.line(X(3.0f), Y(5.5f), X(14.0f), Y(5.5f), stroke, rgb);
        c.line(X(8.5f), Y(5.5f), X(8.5f), Y(19.0f), stroke, rgb);
        c.line(X(19.0f), Y(3.5f), X(19.0f), Y(20.5f), stroke, rgb);
        break;
    }
}

/* ---- Button hints ---- */

struct HintItem
{
    Button buttons[2];
    uint8_t count;
    char label[160];
};
struct Hints
{
    HintItem items[8];
    uint8_t count;
};

/* The buttons a hint names in English ("Touchpad + Options" is two). */
inline bool hint_buttons(const char *name, size_t length, HintItem &item)
{
    static const struct
    {
        const char *name;
        Button first, second;
    } known[] = {
        {"Cross", Button::cross, Button::none},
        {"Circle", Button::circle, Button::none},
        {"Square", Button::square, Button::none},
        {"Triangle", Button::triangle, Button::none},
        {"L1", Button::l1, Button::none},
        {"R1", Button::r1, Button::none},
        {"Options", Button::options, Button::none},
        {"Touchpad + Options", Button::touchpad, Button::options},
        {"Left/Right", Button::left_right, Button::none},
    };
    for (const auto &entry : known)
        if (strlen(entry.name) == length && strncmp(name, entry.name, length) == 0)
        {
            item.buttons[0] = entry.first;
            item.buttons[1] = entry.second;
            item.count = entry.second == Button::none ? 1u : 2u;
            return true;
        }
    return false;
}

/* Reads a panel hint ("Cross: type   Square: delete") as buttons and actions: the
 * buttons from the English text, the actions from the translation, which keeps the
 * same shape. False when it does not, or when the language is drawn right to left
 * (its runs are stored in visual order); the hint is then shown as written. */
inline bool parse_hints(stream_text::Id id, Hints &hints)
{
    hints.count = 0;
    const unsigned language = i18n::active.load();
    const char *code = language < std::size(i18n::languages) ? i18n::languages[language].code : "";
    if (strcmp(code, "he") == 0 || strcmp(code, "ckb") == 0)
        return false;
    const char *source = stream_text::kSource[id];
    const char *translated = stream_panel::text(id);
    while (*source)
    {
        if (hints.count == std::size(hints.items) || !*translated)
            return false;
        const char *source_end = strstr(source, "   ");
        const char *translated_end = strstr(translated, "   ");
        if (!source_end != !translated_end)
            return false;
        if (!source_end)
        {
            source_end = source + strlen(source);
            translated_end = translated + strlen(translated);
        }
        const char *colon = strstr(source, ": ");
        const char *action = strstr(translated, ": ");
        HintItem &item = hints.items[hints.count];
        if (!colon || colon > source_end || !action || action > translated_end ||
            !hint_buttons(source, (size_t)(colon - source), item))
            return false;
        if (panel_key_names && item.count == 2)
        {
            item.buttons[0] = Button::menu_keys;
            item.count = 1;
        }
        action += 2;
        snprintf(item.label, sizeof(item.label), "%.*s", (int)(translated_end - action), action);
        ++hints.count;
        source = source_end;
        translated = translated_end;
        while (*source == ' ')
            ++source;
        while (*translated == ' ')
            ++translated;
    }
    return !*translated && hints.count > 0;
}

/* Lays out a hint as Aurora's button bar, each button's symbol before its action,
 * wrapping within `width`; draws it when given a canvas. Returns the height. */
inline float hint_bar(Canvas *c, stream_text::Id id, float x, float y, float width, float icon,
                      float glyph)
{
    Hints hints;
    if (!parse_hints(id, hints))
    {
        char lines[3][256];
        const int count = overlay_wrap(stream_panel::text(id), width, glyph, lines, 3);
        for (int i = 0; c && i < count; ++i)
            c->text(lines[i], x, y + (float)i * glyph * 1.5f, glyph, palette::hint, width);
        return (float)count * glyph * 1.5f;
    }
    const float line_height = std::max(icon, glyph * 1.3f), row_gap = icon * 0.35f;
    const float item_gap = icon * 0.9f, label_gap = icon * 0.3f;
    const float plus_width = overlay_measure("+", glyph) + icon * 0.3f;
    float cx = x, cy = y;
    for (uint8_t i = 0; i < hints.count; ++i)
    {
        const HintItem &item = hints.items[i];
        float symbols = 0.0f;
        for (uint8_t b = 0; b < item.count; ++b)
            symbols += button_width(item.buttons[b], icon) + (b ? plus_width : 0.0f);
        const float item_width = symbols + label_gap + overlay_measure(item.label, glyph);
        if (cx > x && cx + item_width > x + width)
        {
            cx = x;
            cy += line_height + row_gap;
        }
        if (c)
        {
            float bx = cx;
            const float text_top = cy + (line_height - glyph) * 0.5f;
            for (uint8_t b = 0; b < item.count; ++b)
            {
                if (b)
                {
                    c->text("+", bx + icon * 0.15f, text_top, glyph, palette::hint);
                    bx += plus_width;
                }
                bx += draw_button(*c, item.buttons[b], bx, cy + line_height * 0.5f, icon);
            }
            c->text(item.label, bx + label_gap, text_top, glyph, palette::hint,
                    std::max(1.0f, x + width - bx - label_gap));
        }
        cx += item_width + item_gap;
    }
    return cy - y + line_height;
}

/* ---- Stream panel (menu, keyboard, shortcuts, settings, shortcut editor) ---- */

// The drawn panel's layout. Owned solely by the active presentation worker.
inline SurfaceLayout panel_surface;

inline constexpr Icon kMenuIcons[stream_panel::MenuItemCount] = {
    Icon::keyboard, Icon::mouse,  Icon::bolt,  Icon::chart,    Icon::gear,
    Icon::play,     Icon::logout, Icon::power, Icon::terminal, Icon::text,
};

/* The dock's content box, inside the TV-safe margins when they are on. */
struct DockBox
{
    float left, right, top, bottom;
    float width() const
    {
        return right - left;
    }
};

inline DockBox dock_box(bool tv_safe)
{
    return {32.0f, (float)DOCK_WIDTH - (tv_safe ? (float)kSafeInsetX + 24.0f : 32.0f),
            tv_safe ? (float)kSafeInsetY + 30.0f : 40.0f,
            (float)DOCK_HEIGHT - (tv_safe ? (float)kSafeInsetY + 24.0f : 30.0f)};
}

/* A box the D-pad can select: Aurora marks the selected one with a border. */
inline void focus_box(Canvas &c, float x, float y, float w, float h, float r, bool selected,
                      uint32_t fill, uint32_t border = palette::focus)
{
    c.round_rect(x, y, w, h, r, fill);
    if (selected)
        c.round_rect_outline(x, y, w, h, r, 3.0f, border);
}

/* A page's title and any status under it. Returns where its content starts. */
inline float dock_header(Canvas &c, const DockBox &box, const char *title, const char *status)
{
    c.text(title, box.left, box.top, 24.0f, palette::text, box.width());
    float y = box.top + 24.0f * 1.5f;
    if (status && status[0])
    {
        char lines[3][256];
        const int count = overlay_wrap(status, box.width(), 12.0f, lines, 3);
        for (int i = 0; i < count; ++i)
            c.text(lines[i], box.left, y + (float)i * 18.0f, 12.0f, palette::warn, box.width());
        y += (float)count * 18.0f;
    }
    return y + 18.0f;
}

/* A page's button bar at the foot of the dock. Returns the space left above it. */
inline float dock_hints(Canvas &c, const DockBox &box, stream_text::Id id)
{
    static const float icon = 26.0f, glyph = 11.0f;
    const float top = box.bottom - hint_bar(nullptr, id, box.left, 0.0f, box.width(), icon, glyph);
    c.fill_rect(box.left, top - 16.0f, box.width(), 1.0f, palette::divider);
    hint_bar(&c, id, box.left, top, box.width(), icon, glyph);
    return top - 16.0f;
}

inline void panel_draw_menu(Canvas &c, const stream_panel::Snapshot &s, bool tv_safe)
{
    using namespace stream_panel;
    const DockBox box = dock_box(tv_safe);
    float y = dock_header(c, box, text(stream_text::MenuTitle), s.status);
    const float gap = 14.0f, half = (box.width() - gap) * 0.5f;

    // Two rows of cards: icon, button and title, and On or Off for the modes.
    const float card_height = 132.0f;
    for (uint32_t row = 0; row < 2u; ++row)
        for (uint32_t column = 0; column < 2u; ++column)
        {
            const uint32_t item = kMenuRows[row][column];
            const MenuCard &card = kMenuCards[item];
            const float x = box.left + (float)column * (half + gap);
            const float top = y + (float)row * (card_height + gap);
            const bool selected = item == s.selected;
            const int state = item == MenuMouse        ? s.mouse
                              : item == MenuStatistics ? s.statistics
                                                       : -1;
            const bool checked = state > 0;
            focus_box(c, x, top, half, card_height, 16.0f, selected,
                      checked    ? palette::checked
                      : selected ? palette::card_focus
                                 : palette::card,
                      checked ? palette::checked_focus : palette::focus);
            draw_icon(c, kMenuIcons[item], x + 18.0f, top + 18.0f, 34.0f, palette::text);
            draw_button(c, card.button, x + half - 16.0f - button_width(card.button, 30.0f),
                        top + 35.0f, 30.0f);
            if (state >= 0)
            {
                c.text(text(card.title), x + 18.0f, top + card_height - 56.0f, 15.0f, palette::text,
                       half - 36.0f);
                c.text(text(state ? stream_text::On : stream_text::Off), x + 18.0f,
                       top + card_height - 30.0f, 11.0f, checked ? 0xDBEAFEu : palette::dim,
                       half - 36.0f);
            }
            else
                c.text(text(card.title), x + 18.0f, top + card_height - 40.0f, 15.0f, palette::text,
                       half - 36.0f);
        }
    y += (card_height + gap) * 2.0f;

    // Send text, Settings, PC commands when on, and Back to game, as full-width rows.
    const float row_height = 64.0f;
    for (uint32_t item : {(uint32_t)MenuSendText, (uint32_t)MenuSettings, (uint32_t)MenuCommands,
                          (uint32_t)MenuResume})
    {
        if (item == MenuCommands && !menu_has_commands(s))
            continue;
        const MenuCard &card = kMenuCards[item];
        const bool selected = item == s.selected;
        focus_box(c, box.left, y, box.width(), row_height, 14.0f, selected,
                  selected ? palette::card_focus : palette::card);
        draw_icon(c, kMenuIcons[item], box.left + 18.0f, y + (row_height - 26.0f) * 0.5f, 26.0f,
                  palette::text);
        float right = box.right - 16.0f;
        if (item != MenuResume)
        {
            draw_icon(c, Icon::chevron, right - 22.0f, y + (row_height - 22.0f) * 0.5f, 22.0f,
                      palette::dim);
            right -= 30.0f;
        }
        right -= draw_button(c, card.button, right - button_width(card.button, 28.0f),
                             y + row_height * 0.5f, 28.0f) +
                 12.0f;
        c.text(text(card.title), box.left + 58.0f, y + (row_height - 15.0f) * 0.5f, 15.0f,
               palette::text, right - box.left - 58.0f);
        y += row_height + 10.0f;
    }

    // Disconnect and Quit game as pills above the button bar, as Aurora's session row.
    const float pill_height = 80.0f;
    const float pill_top = dock_hints(c, box, stream_text::MenuHint) - 18.0f - pill_height;
    static constexpr uint32_t pills[2] = {MenuDisconnect, MenuQuitGame};
    for (uint32_t i = 0; i < 2u; ++i)
    {
        const uint32_t item = pills[i];
        const MenuCard &card = kMenuCards[item];
        const float x = box.left + (float)i * (half + gap);
        const bool selected = item == s.selected;
        const uint32_t fill = item == MenuQuitGame ? palette::quit
                              : selected           ? palette::card_focus
                                                   : palette::divider;
        focus_box(c, x, pill_top, half, pill_height, pill_height * 0.5f, selected, fill, 0xFFFFFF);
        const char *title = text(card.title);
        const float icon = 22.0f, glyph = 14.0f;
        const float title_width = std::min(overlay_measure(title, glyph), half - 56.0f - icon);
        const float start = x + (half - (icon + 8.0f + title_width)) * 0.5f;
        draw_icon(c, kMenuIcons[item], start, pill_top + 15.0f, icon, palette::text);
        c.text(title, start + icon + 8.0f, pill_top + 18.0f, glyph, palette::text, title_width);
        c.text_centered(text(card.note), x + 24.0f, half - 48.0f, pill_top + 47.0f, 10.0f,
                        palette::note);
    }
}

inline void panel_draw_shortcuts(Canvas &c, const stream_panel::Snapshot &s,
                                 const prosperolight::shortcuts::CustomList &custom,
                                 const prosperolight::host_commands::List &commands, bool tv_safe)
{
    using namespace stream_panel;
    const DockBox box = dock_box(tv_safe);
    const uint32_t rows = shortcut_row_count(s);
    char title[256];
    snprintf(title, sizeof(title), text(stream_text::ShortcutsTitle), s.selected + 1u, rows);
    const float y = dock_header(c, box, title, s.status);
    const float bottom = dock_hints(c, box, stream_text::ShortcutsHint) - 18.0f;
    const bool scrolls = rows > kListVisible;
    const float width = box.width() - (scrolls ? 16.0f : 0.0f), gap = 8.0f;
    const float row_height =
        std::min(72.0f, (bottom - y - gap * (float)(kListVisible - 1u)) / (float)kListVisible);
    for (uint32_t i = 0; i < kListVisible && s.first_visible + i < rows; ++i)
    {
        const uint32_t row = s.first_visible + i;
        const float top = y + (float)i * (row_height + gap);
        const bool selected = row == s.selected;
        focus_box(c, box.left, top, width, row_height, 12.0f, selected,
                  selected ? palette::card_focus : palette::card);
        const float name_top = top + row_height * 0.17f, keys_top = top + row_height * 0.56f;
        if (row < s.command_shortcuts)
        {
            const int index = prosperolight::host_commands::shortcut_command(commands, row);
            c.text(index >= 0 ? commands.items[index].name : "", box.left + 16.0f, name_top, 15.0f,
                   palette::text, width - 32.0f);
            c.text(text(stream_text::ShortcutCommand), box.left + 16.0f, keys_top, 12.0f,
                   palette::accent, width - 32.0f);
        }
        else if (const prosperolight::shortcuts::Shortcut *shortcut =
                     shortcut_row(custom, row - s.command_shortcuts))
        {
            char chord[64];
            prosperolight::shortcuts::chord_text(layout(s), shortcut->keys, shortcut->count, chord,
                                                 sizeof(chord));
            const bool own =
                row - s.command_shortcuts >= (uint32_t)prosperolight::shortcuts::kBuiltinCount;
            c.text(shortcut_name(custom, row - s.command_shortcuts), box.left + 16.0f, name_top,
                   15.0f, palette::text, width - 32.0f);
            c.text(chord, box.left + 16.0f, keys_top, 12.0f, own ? palette::warn : palette::dim,
                   width - 32.0f);
        }
        else
        {
            c.text(text(stream_text::NewShortcut), box.left + 16.0f, name_top, 15.0f,
                   palette::accent, width - 32.0f);
            c.text(text(stream_text::NewShortcutNote), box.left + 16.0f, keys_top, 12.0f,
                   palette::dim, width - 32.0f);
        }
    }
    if (scrolls)
    {
        const float track = (float)kListVisible * (row_height + gap) - gap;
        const float thumb = std::max(28.0f, track * (float)kListVisible / (float)rows);
        const float offset =
            (track - thumb) * (float)s.first_visible / (float)(rows - kListVisible);
        c.round_rect(box.right - 6.0f, y, 6.0f, track, 3.0f, palette::divider);
        c.round_rect(box.right - 6.0f, y + offset, 6.0f, thumb, 3.0f, palette::scroll_thumb);
    }
}

/* Aurora's on/off switch. */
inline void panel_switch(Canvas &c, float x, float y, bool on)
{
    const float width = 48.0f, height = 28.0f;
    c.round_rect(x, y, width, height, height * 0.5f, on ? palette::checked : palette::switch_off);
    c.circle(on ? x + width - height * 0.5f : x + height * 0.5f, y + height * 0.5f,
             height * 0.5f - 4.0f, on ? 0xFFFFFFu : palette::dim);
}

inline void panel_draw_settings(Canvas &c, const stream_panel::Snapshot &s, bool tv_safe)
{
    using namespace stream_panel;
    const DockBox box = dock_box(tv_safe);
    const float top = dock_header(c, box, text(stream_text::SettingsTitle), s.status);
    const float bottom = dock_hints(c, box, stream_text::SettingsHint) - 18.0f;

    char speed[24];
    snprintf(
        speed, sizeof(speed), "%u%%",
        (unsigned)
            kMouseSpeeds[s.mouse_speed < kMouseSpeedCount ? s.mouse_speed : kMouseSpeedDefault]);
    static const stream_text::Id right_sticks[] = {stream_text::RightStickSmoothScroll,
                                                   stream_text::RightStickNotchScroll,
                                                   stream_text::RightStickPointer};
    static const stream_text::Id gyro_modes[prosperolight::gyro_mouse::ModeCount] = {
        stream_text::Off, stream_text::GyroWhileL2, stream_text::GyroAlways};
    char gyro_sensitivity[24];
    snprintf(gyro_sensitivity, sizeof(gyro_sensitivity), "%u%%",
             (unsigned)prosperolight::gyro_mouse::kSensitivities
                 [s.gyro_sensitivity < prosperolight::gyro_mouse::kSensitivityCount
                      ? s.gyro_sensitivity
                      : prosperolight::gyro_mouse::kSensitivityDefault]);
    static const stream_text::Id sizes[StatisticsSizeCount] = {
        stream_text::SizeSmall, stream_text::SizeMedium, stream_text::SizeLarge};
    static const stream_text::Id microphones[MicrophoneModeCount] = {
        stream_text::Off, stream_text::On, stream_text::MicrophoneMuted};
    char mic_volume[24];
    snprintf(mic_volume, sizeof(mic_volume), "%u%%", (unsigned)s.mic_volume);
    using Bitrate = moonlight::live_bitrate::Support;
    const Bitrate support = (Bitrate)s.bitrate_support;
    const bool bitrate_offered = support == Bitrate::Offered;
    const stream_text::Id bitrate_note =
        support == Bitrate::Asking       ? stream_text::BitrateAsking
        : support == Bitrate::NotOffered ? stream_text::BitrateNeedsVibepollo
        : support == Bitrate::Refused    ? stream_text::BitrateNotAllowed
        : support == Bitrate::NoAnswer   ? stream_text::BitrateNoAnswer
        : s.bitrate_sending              ? stream_text::BitrateSending
                                         : stream_text::Count;
    char bitrate[256];
    snprintf(bitrate, sizeof(bitrate), "%u Mbps%s%s", (unsigned)s.bitrate,
             bitrate_note != stream_text::Count ? "  \xC2\xB7  " : "", text(bitrate_note));
    char automatic[256];
    if (s.bitrate_auto && bitrate_offered)
        snprintf(automatic, sizeof(automatic), "%s  \xC2\xB7  %u Mbps", text(stream_text::On),
                 (unsigned)s.bitrate_now);
    else
        snprintf(automatic, sizeof(automatic), "%s",
                 text(s.bitrate_auto ? stream_text::On : stream_text::Off));
    const stream_text::Id names[SettingItemCount] = {
        stream_text::SettingStatistics,
        stream_text::SettingStatisticsStyle,
        stream_text::SettingStatisticsSize,
        stream_text::SettingStatisticsAtStart,
        stream_text::SettingMouseMode,
        stream_text::SettingMouseSpeed,
        stream_text::SettingRightStick,
        stream_text::SettingGyroAiming,
        stream_text::SettingGyroSensitivity,
        stream_text::SettingGyroInvert,
        stream_text::SettingKeyboardLayout,
        stream_text::SettingMicrophone,
        stream_text::SettingMicrophoneVolume,
        stream_text::SettingBitrate,
        s.bitrate_of_game ? stream_text::SettingBitrateSaveGame : stream_text::SettingBitrateSave,
        stream_text::SettingBitrateAuto,
    };
    // A switch for each on/off setting; the others step through values.
    const int switches[SettingItemCount] = {s.statistics, -1,
                                            -1,           s.statistics_at_start,
                                            s.mouse,      -1,
                                            -1,           -1,
                                            -1,           s.gyro_invert,
                                            -1,           -1,
                                            -1,           -1,
                                            -1,           -1};
    const char *values[SettingItemCount] = {
        nullptr,
        s.statistics_style == StatisticsGraphs
            ? text(stream_text::StatisticsGraphs)
            : text(s.statistics_style == StatisticsCompact ? stream_text::StatisticsCompact
                                                           : stream_text::StatisticsDetailed),
        text(sizes[s.statistics_size < StatisticsSizeCount ? s.statistics_size : 0]),
        nullptr,
        nullptr,
        speed,
        text(right_sticks[s.right_stick < std::size(right_sticks) ? s.right_stick : 0]),
        text(gyro_modes[s.gyro_mode < std::size(gyro_modes) ? s.gyro_mode : 0]),
        gyro_sensitivity,
        nullptr,
        layout(s).name,
        text(microphones[s.microphone < MicrophoneModeCount ? s.microphone : 0]),
        mic_volume,
        bitrate,
        nullptr, // an action: no switch and no value
        automatic,
    };

    char footer[3][256];
    const int footer_lines =
        overlay_wrap(text(stream_text::SettingsFooter), box.width(), 11.0f, footer, 3);
    const float gap = 8.0f;
    const float room = bottom - top - (float)footer_lines * 17.0f - 12.0f;
    const float row_height =
        std::min(70.0f, (room - gap * (float)(SettingItemCount - 1u)) / (float)SettingItemCount);
    float y = top;
    for (uint32_t i = 0; i < SettingItemCount; ++i)
    {
        const bool selected = i == s.selected;
        focus_box(c, box.left, y, box.width(), row_height, 12.0f, selected,
                  selected ? palette::card_focus : palette::card);
        const char *name = text(names[i]);
        const bool enabled = i == SettingBitrate || i == SettingBitrateAuto ? bitrate_offered
                             : i == SettingBitrateSave ? bitrate_offered && s.bitrate_can_save
                                                       : true;
        const uint32_t name_color = enabled ? palette::text : palette::dim;
        const uint32_t value_color = enabled ? palette::accent : palette::dim;
        if (switches[i] < 0 && !values[i])
            c.text(name, box.left + 16.0f, y + (row_height - 14.0f) * 0.5f, 14.0f, name_color,
                   box.width() - 32.0f);
        else if (switches[i] >= 0)
        {
            c.text(name, box.left + 16.0f, y + (row_height - 14.0f) * 0.5f, 14.0f, palette::text,
                   box.width() - 96.0f);
            panel_switch(c, box.right - 64.0f, y + (row_height - 28.0f) * 0.5f, switches[i] > 0);
        }
        else
        {
            // < value >, the D-pad's left and right: at the row's end, or under a name that
            // leaves no room for it.
            const float value_width = overlay_measure(values[i], 13.0f) + 32.0f;
            const bool beside = overlay_measure(name, 14.0f) + value_width + 48.0f <= box.width();
            c.text(name, box.left + 16.0f,
                   beside ? y + (row_height - 14.0f) * 0.5f : y + row_height * 0.14f,
                   beside ? 14.0f : 12.0f, name_color, box.width() - 32.0f);
            const float value_top =
                beside ? y + (row_height - 13.0f) * 0.5f : y + row_height * 0.56f;
            const float middle = value_top + (beside ? 6.5f : 5.5f);
            const float x = beside ? box.right - 16.0f - value_width : box.left + 16.0f;
            c.line(x + 6.0f, middle - 5.0f, x + 1.0f, middle, 2.0f, value_color);
            c.line(x + 1.0f, middle, x + 6.0f, middle + 5.0f, 2.0f, value_color);
            const float drawn = c.text(values[i], x + 16.0f, value_top, beside ? 13.0f : 11.0f,
                                       value_color, box.width() - 64.0f);
            const float after = x + 16.0f + drawn + 10.0f;
            c.line(after, middle - 5.0f, after + 5.0f, middle, 2.0f, value_color);
            c.line(after + 5.0f, middle, after, middle + 5.0f, 2.0f, value_color);
        }
        y += row_height + gap;
    }
    for (int i = 0; i < footer_lines; ++i)
        c.text(footer[i], box.left, y + 4.0f + (float)i * 17.0f, 11.0f, palette::dim, box.width());
}

/* A list's scroll bar, at the dock's right edge. */
inline void panel_scroll_bar(Canvas &c, const DockBox &box, float y, float row_height, float gap,
                             uint32_t first, uint32_t rows)
{
    using stream_panel::kListVisible;
    if (rows <= kListVisible)
        return;
    const float track = (float)kListVisible * (row_height + gap) - gap;
    const float thumb = std::max(28.0f, track * (float)kListVisible / (float)rows);
    const float offset = (track - thumb) * (float)first / (float)(rows - kListVisible);
    c.round_rect(box.right - 6.0f, y, 6.0f, track, 3.0f, palette::divider);
    c.round_rect(box.right - 6.0f, y + offset, 6.0f, thumb, 3.0f, palette::scroll_thumb);
}

/* What a command does when chosen: "asks first · Shortcuts · Disconnect". */
inline void command_note(const prosperolight::host_commands::Command &command, uint8_t confirm,
                         char *note, size_t size)
{
    using namespace prosperolight::host_commands;
    const char *after =
        command.options.after == AfterDisconnect ? stream_panel::text(stream_text::MenuDisconnect)
        : command.options.after == AfterClose    ? stream_panel::text(stream_text::AfterClose)
                                                 : nullptr;
    snprintf(note, size, "%s%s%s%s%s%s%s",
             stream_panel::text(needs_confirmation(confirm, command.options)
                                    ? stream_text::CommandAsks
                                    : stream_text::CommandRuns),
             command.options.shortcut ? ", " : "",
             command.options.shortcut ? stream_panel::text(stream_text::MenuShortcuts) : "",
             command.options.hide ? ", " : "",
             command.options.hide ? stream_panel::text(stream_text::CommandHidden) : "",
             after ? ", " : "", after ? after : "");
}

inline void panel_draw_commands(Canvas &c, const stream_panel::Snapshot &s,
                                const prosperolight::host_commands::List &commands, bool tv_safe)
{
    using namespace stream_panel;
    using prosperolight::host_commands::Availability;
    const DockBox box = dock_box(tv_safe);
    const uint32_t rows = s.command_rows;
    char title[256];
    snprintf(title, sizeof(title), text(stream_text::CommandsTitle), rows ? s.selected + 1u : 0u,
             rows);
    const float y = dock_header(c, box, title, s.status);
    const float bottom = dock_hints(c, box, stream_text::CommandsHint) - 18.0f;
    if (!rows)
    {
        const auto availability = (Availability)s.commands;
        const stream_text::Id why =
            availability == Availability::NotAllowed  ? stream_text::CommandsNotAllowed
            : availability == Availability::NoneSetUp ? stream_text::CommandsNoneSetUp
            : availability == Availability::Available
                ? s.key_names ? stream_text::CommandsAllHiddenKey : stream_text::CommandsAllHidden
                : stream_text::CommandsNotOffered;
        char lines[6][256];
        const int count = overlay_wrap(text(why), box.width(), 15.0f, lines, 6);
        for (int i = 0; i < count; ++i)
            c.text(lines[i], box.left, y + (float)i * 24.0f, 15.0f, palette::note, box.width());
        return;
    }
    const bool scrolls = rows > kListVisible;
    const float width = box.width() - (scrolls ? 16.0f : 0.0f), gap = 8.0f;
    const float row_height =
        std::min(72.0f, (bottom - y - gap * (float)(kListVisible - 1u)) / (float)kListVisible);
    for (uint32_t i = 0; i < kListVisible && s.first_visible + i < rows; ++i)
    {
        const uint32_t row = s.first_visible + i;
        const int index =
            prosperolight::host_commands::visible_command(commands, row, s.show_hidden != 0);
        if (index < 0)
            break;
        const prosperolight::host_commands::Command &command = commands.items[index];
        const float top = y + (float)i * (row_height + gap);
        const bool selected = row == s.selected;
        focus_box(c, box.left, top, width, row_height, 12.0f, selected,
                  selected ? palette::card_focus : palette::card);
        char note[256];
        command_note(command, s.commands_confirm, note, sizeof(note));
        c.text(command.name, box.left + 16.0f, top + row_height * 0.17f, 15.0f,
               command.options.hide ? palette::dim : palette::text, width - 32.0f);
        c.text(note, box.left + 16.0f, top + row_height * 0.56f, 12.0f, palette::dim,
               width - 32.0f);
    }
    panel_scroll_bar(c, box, y, row_height, gap, s.first_visible, rows);
}

inline void panel_draw_command_options(Canvas &c, const stream_panel::Snapshot &s,
                                       const prosperolight::host_commands::List &commands,
                                       bool tv_safe)
{
    using namespace stream_panel;
    using namespace prosperolight::host_commands;
    const DockBox box = dock_box(tv_safe);
    const Command *command =
        s.command_open < commands.count ? &commands.items[s.command_open] : nullptr;
    const float top = dock_header(c, box, command ? command->name : "", s.status);
    const float bottom = dock_hints(c, box, stream_text::SettingsHint) - 18.0f;
    if (!command)
        return;
    const stream_text::Id names[CommandOptionCount] = {
        stream_text::OptionShortcut, stream_text::OptionConfirm, stream_text::OptionHide,
        stream_text::OptionAfter};
    const int switches[CommandOptionCount] = {command->options.shortcut, command->options.confirm,
                                              command->options.hide, -1};
    const stream_text::Id afters[AfterCount] = {stream_text::AfterStay, stream_text::MenuDisconnect,
                                                stream_text::AfterClose};
    char footer[4][256];
    const int footer_lines =
        overlay_wrap(text(stream_text::OptionsFooter), box.width(), 11.0f, footer, 4);
    const float gap = 8.0f, row_height = std::min(70.0f, (bottom - top) / 6.0f);
    float y = top;
    for (uint32_t i = 0; i < CommandOptionCount; ++i)
    {
        const bool selected = i == s.selected;
        focus_box(c, box.left, y, box.width(), row_height, 12.0f, selected,
                  selected ? palette::card_focus : palette::card);
        const char *name = text(names[i]);
        if (switches[i] >= 0)
        {
            c.text(name, box.left + 16.0f, y + (row_height - 14.0f) * 0.5f, 14.0f, palette::text,
                   box.width() - 96.0f);
            panel_switch(c, box.right - 64.0f, y + (row_height - 28.0f) * 0.5f, switches[i] > 0);
        }
        else
        {
            c.text(name, box.left + 16.0f, y + row_height * 0.16f, 14.0f, palette::text,
                   box.width() - 32.0f);
            const float value_top = y + row_height * 0.56f, middle = value_top + 6.5f;
            const float x = box.left + 16.0f;
            c.line(x + 6.0f, middle - 5.0f, x + 1.0f, middle, 2.0f, palette::accent);
            c.line(x + 1.0f, middle, x + 6.0f, middle + 5.0f, 2.0f, palette::accent);
            const char *value =
                text(afters[command->options.after < AfterCount ? command->options.after : 0]);
            const float drawn =
                c.text(value, x + 16.0f, value_top, 13.0f, palette::accent, box.width() - 64.0f);
            const float after = x + 16.0f + drawn + 10.0f;
            c.line(after, middle - 5.0f, after + 5.0f, middle, 2.0f, palette::accent);
            c.line(after + 5.0f, middle, after, middle + 5.0f, 2.0f, palette::accent);
        }
        y += row_height + gap;
    }
    for (int i = 0; i < footer_lines; ++i)
        c.text(footer[i], box.left, y + 4.0f + (float)i * 17.0f, 11.0f, palette::dim, box.width());
}

/* The biggest glyph, at most `largest`, that fits `text` in `width` pixels. */
inline float panel_fit_glyph(const char *text, float width, float largest)
{
    static const float sizes[] = {20.0f, 18.0f, 16.0f, 14.0f, 13.0f, 12.0f, 11.0f, 10.0f};
    for (float size : sizes)
        if (size <= largest && overlay_measure(text, size) <= width)
            return size;
    return 10.0f;
}

/* The written text, or a dot for each character when it is hidden, on as many lines as
 * fit; the lines around the caret when there are more. */
inline void panel_draw_text(Canvas &c, const stream_panel::Snapshot &s,
                            const prosperolight::send_text::Text &text, float x, float y,
                            float width, float height)
{
    using namespace prosperolight::send_text;
    const float glyph = 17.0f, line_height = 25.0f, left = x + 14.0f, room = width - 28.0f;
    const float dot = glyph * 0.6f, top = y + 8.0f;
    const uint32_t shown = std::max(1u, (uint32_t)((height - 10.0f) / line_height));
    const auto advance = [&](size_t at)
    {
        if (s.text_hidden)
            return dot;
        char character[5] = {};
        std::memcpy(character, text.bytes + at, character_size(text.bytes[at]));
        return overlay_measure(character, glyph);
    };
    c.round_rect(x, y, width, height, 10.0f, palette::card);
    c.round_rect_outline(x, y, width, height, 10.0f, 1.0f, palette::key_close);

    // Where each line starts, and the caret's place.
    uint16_t starts[64] = {};
    uint32_t lines = 1, caret_line = 0;
    float at_x = 0.0f, caret_x = 0.0f;
    for (size_t at = 0; at < text.length; at += character_size(text.bytes[at]))
    {
        const float wide = advance(at);
        if (at_x + wide > room && lines < std::size(starts))
        {
            starts[lines++] = (uint16_t)at;
            at_x = 0.0f;
        }
        if (at == text.caret)
        {
            caret_line = lines - 1u;
            caret_x = at_x;
        }
        at_x += wide;
    }
    if (text.caret == text.length)
    {
        caret_line = lines - 1u;
        caret_x = at_x;
    }
    const uint32_t first = caret_line >= shown ? caret_line - shown + 1u : 0u;
    for (uint32_t i = 0; i < shown && first + i < lines; ++i)
    {
        const uint32_t line = first + i;
        const size_t start = starts[line],
                     stop = line + 1u < lines ? starts[line + 1u] : text.length;
        const float line_top = top + (float)i * line_height;
        if (s.text_hidden)
        {
            float dot_x = left + dot * 0.5f;
            for (size_t at = start; at < stop; at += character_size(text.bytes[at]), dot_x += dot)
                c.circle(dot_x, line_top + line_height * 0.45f, 3.5f, palette::text);
            continue;
        }
        char part[kMaxBytes + 1];
        std::memcpy(part, text.bytes + start, stop - start);
        part[stop - start] = '\0';
        c.text(part, left, line_top, glyph, palette::text, room + glyph);
        wipe(part, stop - start);
    }
    if (text.empty())
        c.text(stream_panel::text(stream_text::SendTextEmpty), left + 8.0f, top, glyph,
               palette::dim, room - 8.0f);
    c.fill_rect(left + caret_x, top + (float)(caret_line - first) * line_height - 1.0f, 2.0f, 22.0f,
                palette::accent);
}

/* The Send text page's actions, where the keyboard has its function row. */
inline void panel_draw_text_actions(Canvas &c, const stream_panel::Snapshot &s, float x, float y,
                                    float width, float height)
{
    using namespace prosperolight::send_text;
    uint8_t actions[ActionCount];
    const uint32_t count = stream_panel::text_actions(s, actions);
    const float gap = 10.0f, each = (width + gap) / (float)count - gap;
    for (uint32_t i = 0; i < count; ++i)
    {
        const float left = x + (float)i * (each + gap);
        const bool selected = s.selected == stream_panel::text_selection((Action)actions[i]);
        const bool marked = actions[i] == ActionHide && s.text_hidden;
        const uint32_t fill = selected ? palette::key_selected
                              : marked ? palette::key_marked
                                       : palette::key_close;
        const char *label =
            stream_panel::text(actions[i] == ActionType   ? stream_text::SendTextType
                               : actions[i] == ActionCopy ? stream_text::SendTextCopy
                                                          : stream_text::SendTextHide);
        const float room = each - (actions[i] == ActionHide ? 100.0f : 24.0f);
        const float glyph = panel_fit_glyph(label, room, 16.0f);
        c.round_rect(left, y, each, height, 8.0f, fill);
        c.text_centered(label, left + 12.0f, room, y + (height - glyph) * 0.5f, glyph,
                        selected ? palette::text_selected : palette::text);
        if (actions[i] == ActionHide)
            panel_switch(c, left + each - 64.0f, y + (height - 28.0f) * 0.5f, s.text_hidden != 0);
    }
}

/* Aurora's keyboard: across the bottom of the screen, its title and any held
 * modifier above the keys and the button bar below them. Send text puts its text
 * between the title and the keys. */
inline void panel_draw_keyboard(Canvas &c, const stream_panel::Snapshot &s, bool tv_safe)
{
    using namespace stream_panel;
    const float pad = tv_safe ? (float)kSafeInsetX + 16.0f : 24.0f, top = 16.0f;
    const float bottom = (float)KEYBOARD_HEIGHT - (tv_safe ? (float)kSafeInsetY + 10.0f : 14.0f);
    const float span = (float)KEYBOARD_WIDTH - pad * 2.0f;
    const bool editor = s.kind == Kind::editor, writing = s.kind == Kind::send_text;
    const bool caps = writing ? s.text_caps != 0 : s.caps != 0;
    prosperolight::send_text::Text written;
    const moonlight_keyboard_layout &keys = layout(s);
    char title[256];
    char hint[256];
    const char *status = s.status;

    if (editor)
    {
        char chord[64];
        prosperolight::shortcuts::chord_text(keys, s.chord, s.chord_count, chord, sizeof(chord));
        snprintf(title, sizeof(title), text(stream_text::EditorTitle),
                 s.chord_count ? chord : text(stream_text::EditorEmpty));
    }
    else if (writing)
    {
        read_text(written);
        snprintf(title, sizeof(title), "%s  %u/%u", text(stream_text::SendTextTitle),
                 (unsigned)written.characters(),
                 (unsigned)prosperolight::send_text::kMaxCharacters);
    }
    else
    {
        snprintf(title, sizeof(title), text(stream_text::KeyboardTitle), keys.name);
        if (!status[0] && s.latches)
        {
            // Name the held modifier and how to send it on its own.
            const char *held = (s.latches & MOONLIGHT_KEYBOARD_LATCH_WIN)     ? "Win"
                               : (s.latches & MOONLIGHT_KEYBOARD_LATCH_CTRL)  ? "Ctrl"
                               : (s.latches & MOONLIGHT_KEYBOARD_LATCH_ALT)   ? "Alt"
                               : (s.latches & MOONLIGHT_KEYBOARD_LATCH_ALTGR) ? "AltGr"
                                                                              : "Shift";
            snprintf(hint, sizeof(hint), text(stream_text::LatchHint), held, held);
            status = hint;
        }
    }
    const float title_glyph = 17.0f;
    const float title_width = c.text(title, pad, top, title_glyph, palette::text, span * 0.5f);
    if (status[0])
        c.text(status, pad + title_width + 24.0f, top + 3.0f, 12.0f, palette::warn,
               span - title_width - 24.0f);

    const stream_text::Id hint_id = editor    ? stream_text::EditorHint
                                    : writing ? stream_text::SendTextHint
                                              : stream_text::KeyboardHint;
    const float hint_top = bottom - hint_bar(nullptr, hint_id, pad, 0.0f, span, 26.0f, 11.0f);
    hint_bar(&c, hint_id, pad, hint_top, span, 26.0f, 11.0f);

    // A short function row, then five rows, as the layout's units say.
    const float text_top = top + title_glyph * 1.6f + 6.0f, text_height = 60.0f;
    const float board_top = writing ? text_top + text_height + 10.0f : text_top + 2.0f;
    const float board_bottom = hint_top - 12.0f;
    const float unit = (board_bottom - board_top) / 338.0f, gap = 6.0f;
    if (writing)
    {
        panel_draw_text(c, s, written, pad, text_top, span, text_height);
        panel_draw_text_actions(c, s, pad, board_top, span, 44.0f * unit);
    }
    for (uint32_t index = 0; index < keys.key_count; ++index)
    {
        const moonlight_keyboard_key &key = keys.keys[index];
        if (writing && key.row == 0)
            continue;
        const float x = pad + (float)key.x * span / (float)moonlight_keyboard_units;
        const float right =
            pad + (float)(key.x + key.width) * span / (float)moonlight_keyboard_units;
        const float width = right - x - gap;
        const float y =
            board_top + (key.row == 0 ? 0.0f : 54.0f + (float)(key.row - 1u) * 58.0f) * unit;
        const float height = (key.row == 0 ? 44.0f : 52.0f) * unit;
        const uint8_t latch = moonlight_keyboard_latch(key.action);
        bool marked = (latch && (s.latches & latch)) ||
                      (key.action == moonlight_keyboard_action::caps && caps) ||
                      (writing && key.action == moonlight_keyboard_action::shift && s.shifted);
        if (editor)
        {
            marked = false;
            for (int i = 0; i < s.chord_count; ++i)
                marked = marked || s.chord[i] == key.virtual_key;
        }
        const bool selected = index == s.selected;
        const uint32_t fill = selected ? palette::key_selected
                              : marked ? palette::key_marked
                              : key.action == moonlight_keyboard_action::close ? palette::key_close
                                                                               : palette::key;
        c.round_rect(x, y, width, height, 8.0f, fill);
        // Keys that write nothing, such as Ctrl, are dimmed while a text is written.
        const bool idle = writing && !text_key_works(key);
        const uint32_t ink = idle       ? palette::scroll_thumb
                             : selected ? palette::text_selected
                                        : palette::text;
        if (key.action == moonlight_keyboard_action::key && key.virtual_key >= 0x25 &&
            key.virtual_key <= 0x28)
        {
            // The arrows as triangles, as Aurora draws them.
            const float cx = x + width * 0.5f, cy = y + height * 0.5f;
            const float r = std::min(width, height) * 0.2f;
            float p[6];
            switch (key.virtual_key)
            {
            case 0x25: // left
                p[0] = cx - r, p[1] = cy, p[2] = cx + r, p[3] = cy - r, p[4] = cx + r,
                p[5] = cy + r;
                break;
            case 0x26: // up
                p[0] = cx, p[1] = cy - r, p[2] = cx + r, p[3] = cy + r, p[4] = cx - r,
                p[5] = cy + r;
                break;
            case 0x27: // right
                p[0] = cx + r, p[1] = cy, p[2] = cx - r, p[3] = cy - r, p[4] = cx - r,
                p[5] = cy + r;
                break;
            default: // down
                p[0] = cx - r, p[1] = cy - r, p[2] = cx + r, p[3] = cy - r, p[4] = cx,
                p[5] = cy + r;
                break;
            }
            c.polygon(p, 3, ink);
            continue;
        }
        const char *label =
            key.action == moonlight_keyboard_action::close ? text(stream_text::KeyClose)
            : key.virtual_key == 0x20                      ? text(stream_text::KeySpace)
                                      : moonlight_keyboard_label(keys, index, s.shifted != 0, caps);
        const float glyph = panel_fit_glyph(label, width - 12.0f,
                                            overlay_text_columns(label) <= 2u ? 20.0f : 14.0f);
        c.text_centered(label, x, width, y + (height - glyph) * 0.5f, glyph, ink);
    }
}

/* The idle countdown: what happens and when, and how to keep the stream. */
inline void panel_draw_countdown(Canvas &c, const stream_panel::Snapshot &s)
{
    const float width = (float)NOTICE_WIDTH, room = width - 48.0f;
    char title[256];
    snprintf(title, sizeof(title),
             stream_panel::text(s.countdown_quits ? stream_text::IdleQuitting
                                                  : stream_text::IdleDisconnecting),
             (unsigned)s.countdown);
    const char *keep = stream_panel::text(stream_text::IdleKeep);
    c.text_centered(title, 24.0f, room, 20.0f, panel_fit_glyph(title, room, 28.0f), palette::warn);
    c.text_centered(keep, 24.0f, room, 68.0f, panel_fit_glyph(keep, room, 20.0f), palette::text);
}

/* Draws the published panel and records its layout in panel_surface: the keyboard
 * across the bottom, the other panels in the dock at the right. The idle countdown
 * takes their place, at the top. */
inline void refresh_panel_surface(uint8_t *surface, const stream_panel::Snapshot &s,
                                  const prosperolight::shortcuts::CustomList &custom, int hdr,
                                  bool tv_safe = false)
{
    panel_key_names = s.key_names != 0;
    if (s.countdown)
    {
        panel_surface = {NOTICE_WIDTH, NOTICE_HEIGHT, Anchor::top, kPanelAlpha};
        Canvas canvas(surface, NOTICE_WIDTH, NOTICE_HEIGHT, hdr != 0);
        canvas.clear(palette::dock);
        panel_draw_countdown(canvas, s);
        return;
    }
    const bool keyboard = s.kind == stream_panel::Kind::keyboard ||
                          s.kind == stream_panel::Kind::editor ||
                          s.kind == stream_panel::Kind::send_text;
    panel_surface =
        keyboard ? SurfaceLayout{KEYBOARD_WIDTH, KEYBOARD_HEIGHT, Anchor::bottom, kPanelAlpha}
                 : SurfaceLayout{DOCK_WIDTH, DOCK_HEIGHT, Anchor::right, kPanelAlpha};
    Canvas canvas(surface, panel_surface.width, panel_surface.height, hdr != 0);
    canvas.clear(keyboard ? palette::keyboard : palette::dock);
    if (keyboard)
        canvas.fill_rect(0.0f, 0.0f, (float)KEYBOARD_WIDTH, 1.0f, palette::divider);
    else
        canvas.fill_rect(0.0f, 0.0f, 1.0f, (float)DOCK_HEIGHT, palette::divider);
    switch (s.kind)
    {
    case stream_panel::Kind::menu:
        panel_draw_menu(canvas, s, tv_safe);
        break;
    case stream_panel::Kind::keyboard:
    case stream_panel::Kind::editor:
    case stream_panel::Kind::send_text:
        panel_draw_keyboard(canvas, s, tv_safe);
        break;
    case stream_panel::Kind::shortcuts:
    case stream_panel::Kind::commands:
    case stream_panel::Kind::command_options:
    {
        prosperolight::host_commands::List commands;
        stream_panel::read_commands(commands);
        if (s.kind == stream_panel::Kind::shortcuts)
            panel_draw_shortcuts(canvas, s, custom, commands, tv_safe);
        else if (s.kind == stream_panel::Kind::commands)
            panel_draw_commands(canvas, s, commands, tv_safe);
        else
            panel_draw_command_options(canvas, s, commands, tv_safe);
        break;
    }
    case stream_panel::Kind::settings:
        panel_draw_settings(canvas, s, tv_safe);
        break;
    case stream_panel::Kind::none:
        break;
    }
}

} // namespace stream_overlay
