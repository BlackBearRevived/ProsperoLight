/*
 * ps5-native-app-boilerplate - Bitrate suggestion from a finished stream.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "moonlight_config.hpp"
#include "moonlight_stream.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
namespace moonlight
{
/**
 * @brief Counts the troubled seconds of a stream, in one-second windows.
 *
 * One thread feeds it session totals as often as convenient. The first seconds
 * are left out: the decoder is being created and the host's encoder settles.
 */
struct StreamTally
{
    static constexpr uint64_t kWarmupUs = 5000000;
    static constexpr std::size_t kSustainedSeconds = 10;
    struct Totals
    {
        uint64_t bytes{};   // video received
        uint64_t frames{};  // frames received
        uint64_t lost{};    // frames the network lost or damaged
        uint64_t backlog{}; // frames discarded because decoding fell behind
    };
    moonlight_stream_tally_t tally{};
    Totals previous{};
    std::array<uint64_t, kSustainedSeconds> rates{};
    uint64_t start_us{}, window_us{}, windows{};
    bool initialized{};

    // decode_us stands for the last second's decoding, budget_us for one frame's period.
    void update(uint64_t now_us, const Totals &now, uint64_t decode_us, uint64_t budget_us)
    {
        if (!initialized)
        {
            start_us = window_us = now_us;
            previous = now;
            initialized = true;
            return;
        }
        if (now_us < window_us || now_us - window_us < 1000000u)
            return;
        const uint64_t elapsed = now_us - window_us;
        const Totals step{grown(now.bytes, previous.bytes), grown(now.frames, previous.frames),
                          grown(now.lost, previous.lost), grown(now.backlog, previous.backlog)};
        window_us = now_us;
        previous = now;
        if (now_us - start_us < kWarmupUs)
            return;
        ++tally.seconds;
        tally.frames += step.frames;
        tally.lost_frames += step.lost;
        tally.lossy_seconds += step.lost ? 1u : 0u;
        tally.slow_decode_seconds += step.backlog || (budget_us && decode_us > budget_us) ? 1u : 0u;
        rates[windows++ % kSustainedSeconds] = step.bytes * 8000u / elapsed;
        if (windows < kSustainedSeconds)
            return;
        uint64_t sum = 0;
        for (const uint64_t rate : rates)
            sum += rate;
        tally.sustained_kbps =
            std::max(tally.sustained_kbps, static_cast<uint32_t>(sum / kSustainedSeconds));
    }

    // The video received in the last counted second.
    uint64_t last_kbps() const
    {
        return windows ? rates[(windows - 1u) % kSustainedSeconds] : 0;
    }

  private:
    static uint64_t grown(uint64_t now, uint64_t before)
    {
        return now > before ? now - before : 0;
    }
};

enum class BitrateReason : uint8_t
{
    TooShort,     // no suggestion: not enough of a stream to judge
    TooIdle,      // no suggestion: it sent far less than the setting
    Unclear,      // no suggestion: some trouble, but not regularly
    BelowSetting, // no suggestion: it ran well without reaching the setting
    AtLimit,      // no suggestion: nothing higher (or lower) is known to help
    Network,      // suggest less
    Decoder,      // suggest less
    Headroom,     // suggest more
    Changed,      // no suggestion: the bitrate was changed while streaming
};
inline const char *bitrate_reason_name(BitrateReason reason)
{
    static constexpr const char *kNames[] = {"too-short",     "too-idle", "unclear",
                                             "below-setting", "at-limit", "network",
                                             "decoder",       "headroom", "changed"};
    return kNames[static_cast<unsigned>(reason)];
}

struct BitrateSuggestion
{
    BitrateReason reason = BitrateReason::TooShort;
    unsigned codec = MOONLIGHT_VIDEO_CODEC_H264; // the codec that was streamed
    unsigned current_mbps = 0;
    unsigned suggested_mbps = 0; // 0: no suggestion
};

// The codec a stream really uses: HDR and 10-bit SDR have no H.264 form and are sent as HEVC.
inline unsigned streamed_codec(unsigned video_codec, bool ten_bit)
{
    if (video_codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE)
        return MOONLIGHT_VIDEO_CODEC_PYROWAVE;
    return ten_bit || video_codec == MOONLIGHT_VIDEO_CODEC_HEVC ? MOONLIGHT_VIDEO_CODEC_HEVC
                                                            : MOONLIGHT_VIDEO_CODEC_H264;
}

// The highest setting known to play smoothly (docs/PERFORMANCE_GUIDE.md), 0 when none is.
// Decoding time follows the size of a frame's data, so the 4K limits, the only ones
// measured, are safe for smaller pictures too.
inline unsigned smooth_bitrate_limit(unsigned codec, unsigned resolution, unsigned fps)
{
    if (codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE)
        return 500;
    if (codec == MOONLIGHT_VIDEO_CODEC_HEVC)
        return fps > 90 ? 80 : 110;
    return resolution == MOONLIGHT_STREAM_RESOLUTION_2160P && fps > 60 ? 0 : 80;
}

// `preset`: a bitrate preset set the bitrate. More of it would undo that choice.
inline BitrateSuggestion suggest_bitrate(const moonlight_stream_tally_t &t,
                                         const moonlight_stream_options_t &options,
                                         bool preset = false)
{
    constexpr unsigned kStep = 10; // the slider's step, and its lowest value
    constexpr unsigned kMinimumSeconds = 60;
    BitrateSuggestion out;
    out.codec = streamed_codec(options.video_codec, options.hdr_enabled != 0);
    const unsigned current = out.current_mbps = options.bitrate_kbps / 1000u;
    if (t.bitrate_changed)
    {
        // The counts mix several bitrates, and the player has already picked one.
        out.reason = BitrateReason::Changed;
        return out;
    }
    if (t.seconds < kMinimumSeconds || !current)
        return out;
    // The host keeps about a fifth of the setting for packet overhead and error
    // correction: this is the setting the busiest ten seconds needed.
    const unsigned used = static_cast<unsigned>(uint64_t(t.sustained_kbps) * 5u / 4u / 1000u);
    const unsigned limit =
        smooth_bitrate_limit(out.codec, options.stream_resolution, options.stream_fps);
    const auto rounded = [](unsigned mbps) { return mbps / kStep * kStep; };

    // Trouble in a tenth of the seconds, or a hundredth of the frames lost across several.
    const bool network = t.lossy_seconds >= 3 && (uint64_t(t.lossy_seconds) * 10u >= t.seconds ||
                                                  t.lost_frames * 100u >= t.frames + t.lost_frames);
    const bool decoder = uint64_t(t.slow_decode_seconds) * 10u >= t.seconds;
    if (network || decoder)
    {
        // A stream that hardly sent anything did not fail because of its bitrate.
        if (used * 10u < current * 3u)
        {
            out.reason = BitrateReason::TooIdle;
            return out;
        }
        unsigned lower = rounded(std::min(current, used) * 3u / 4u);
        if (!network && limit)
            lower = std::min(lower, limit);
        lower = std::max(lower, kStep);
        out.reason = lower >= current ? BitrateReason::AtLimit
                     : network        ? BitrateReason::Network
                                      : BitrateReason::Decoder;
        if (lower < current)
            out.suggested_mbps = lower;
        return out;
    }
    if (uint64_t(t.lossy_seconds) * 50u > t.seconds ||
        uint64_t(t.slow_decode_seconds) * 50u > t.seconds)
    {
        out.reason = BitrateReason::Unclear;
        return out;
    }
    if (used * 10u < current * 9u)
    {
        out.reason = BitrateReason::BelowSetting;
        return out;
    }
    const unsigned higher = std::min(rounded(std::max(current * 5u / 4u, current + kStep)), limit);
    const bool raise = !preset && higher > current;
    out.reason = raise ? BitrateReason::Headroom : BitrateReason::AtLimit;
    if (raise)
        out.suggested_mbps = higher;
    return out;
}

// Decoding fell behind and the PC's encoder sent every frame as one slice, which the
// PS5 cannot decode in parallel: about six times the time per kilobyte of eight slices
// (docs/PERFORMANCE_ROUND_4.md). Needs less of a stream than a suggestion, because such
// a stream is often given up early.
inline bool slowed_by_single_slice(const moonlight_stream_tally_t &t)
{
    constexpr unsigned kMinimumSeconds = 10;
    return t.slices == 1 && t.seconds >= kMinimumSeconds &&
           uint64_t(t.slow_decode_seconds) * 10u >= t.seconds;
}

// A suggestion and the saved PC it is about, for the launcher to ask about once.
struct BitrateOffer
{
    std::string host;
    uint16_t port = 0;
    BitrateSuggestion suggestion;
    // The game, when its own bitrate was streamed: the suggestion is then for it alone.
    int app_id = 0;
    std::string app_name;
    bool single_slice = false; // slowed_by_single_slice: explained, also without a suggestion
    bool pending() const
    {
        return suggestion.suggested_mbps || single_slice;
    }
};
} // namespace moonlight
