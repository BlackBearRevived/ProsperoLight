/*
 * ps5-native-app-boilerplate / ProsperoLight - Stream measurements and catch-up policy.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ctime>

#ifndef PROSPEROLIGHT_PERFORMANCE_DETAIL
#define PROSPEROLIGHT_PERFORMANCE_DETAIL 0
#endif
static_assert(PROSPEROLIGHT_PERFORMANCE_DETAIL == 0 || PROSPEROLIGHT_PERFORMANCE_DETAIL == 1);

namespace moonlight
{
// Diagnostic-only. The decode worker appends; a sample then follows its
// picture to the presentation worker. Stop recording when full; never
// allocate or write files while streaming.
struct FrameTrace
{
    struct Sample
    {
        uint64_t receive_us{}, enqueue_us{}, callback_network_us{}, callback_us{}, pts_us{};
        uint64_t decode_us{}, ready_us{}, present_wait_us{}, submit_us{}, completion_us{};
        // 0=incomplete, 1=displayed, 2=superseded before display, 3=refused or abandoned
        uint32_t frame{}, bytes{}, pending{}, outcome{};
        uint32_t host_us{};
    };
    static constexpr size_t capacity = 32768; // About 273 seconds at 120 FPS.
    std::array<Sample, capacity> samples{};
    size_t count{}, omitted{};

    Sample *append()
    {
        if (count == capacity)
        {
            ++omitted;
            return nullptr;
        }
        samples[count] = {};
        return &samples[count++];
    }
};

// Single-writer; read only after that stream worker has joined. Percentiles are
// 0.5 ms bucket upper bounds, with an exact maximum for the overflow bucket.
struct TimingHistogram
{
    std::array<uint64_t, 256> buckets{};
    uint64_t count{}, total_us{}, max_us{};

    void add(uint64_t us)
    {
        ++buckets[us / 500u < buckets.size() ? us / 500u : buckets.size() - 1u];
        ++count;
        total_us += us;
        if (us > max_us)
            max_us = us;
    }

    uint64_t percentile(unsigned percent) const
    {
        if (!count || !percent || percent > 100u)
            return 0;
        const uint64_t rank = (count * percent + 99u) / 100u;
        uint64_t cumulative = 0;
        for (std::size_t i = 0; i < buckets.size(); ++i)
        {
            cumulative += buckets[i];
            if (cumulative >= rank)
            {
                const uint64_t upper = (i + 1u) * 500u - 1u;
                return i == buckets.size() - 1u || upper > max_us ? max_us : upper;
            }
        }
        return max_us;
    }
};

// Optional host-clock measurements only; never call these GPU timestamps.
inline uint64_t performance_now_us()
{
    if (!PROSPEROLIGHT_PERFORMANCE_DETAIL)
        return 0;
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;
    return static_cast<uint64_t>(now.tv_sec) * 1000000u +
           static_cast<uint64_t>(now.tv_nsec) / 1000u;
}

inline void record_performance_elapsed(TimingHistogram &timing, uint64_t start_us)
{
    if (!PROSPEROLIGHT_PERFORMANCE_DETAIL)
        return;
    const uint64_t end_us = performance_now_us();
    if (start_us && end_us >= start_us)
        timing.add(end_us - start_us);
}

inline bool record_reassembly(TimingHistogram &timing, uint64_t receive_us, uint64_t enqueue_us,
                              uint64_t callback_us)
{
    // These are all upstream local-clock timestamps, not host PTS. Missing or
    // inconsistent samples must not become zero-latency measurements.
    if (!receive_us || !enqueue_us || receive_us > enqueue_us || enqueue_us > callback_us)
        return false;
    timing.add(enqueue_us - receive_us);
    return true;
}

inline uint32_t client_refresh_x100(uint32_t fps, uint32_t output_refresh_x100)
{
    const uint32_t requested = fps == 90u || fps == 120u ? fps : 60u;
    const uint32_t output_fps = output_refresh_x100 == 5994u || output_refresh_x100 == 6000u   ? 60u
                                : output_refresh_x100 == 8991u || output_refresh_x100 == 9000u ? 90u
                                : output_refresh_x100 == 11988u || output_refresh_x100 == 12000u
                                    ? 120u
                                    : 0u;
    // Preserve the requested rate on unknown/slower/non-integral outputs,
    // especially 90 FPS on 119.88 Hz. Do not advertise 120 FPS for that stream.
    if (output_fps >= requested && output_fps % requested == 0u)
        return output_refresh_x100 / (output_fps / requested);
    return requested * 100u;
}

// Sample cumulative counters on the local clock, not host PTS or queued packet
// timestamps: draining old frames in a burst must not masquerade as network FPS.
struct RateWindow
{
    uint64_t start_us{}, previous_count{};
    uint32_t fps_x100{};
    bool initialized{};

    bool update(uint64_t now_us, uint64_t count)
    {
        if (!initialized || now_us < start_us || count < previous_count)
        {
            start_us = now_us;
            previous_count = count;
            fps_x100 = 0;
            initialized = true;
            return false;
        }
        const uint64_t elapsed = now_us - start_us;
        if (elapsed < 1000000u)
            return false;
        fps_x100 = static_cast<uint32_t>((count - previous_count) * 100000000u / elapsed);
        start_us = now_us;
        previous_count = count;
        return true;
    }
};

// part as a share of whole, times 100 percent, capped at 100%: a frame counted
// in part can belong to the window before the one it was counted in.
inline uint32_t share_percent_x100(uint64_t part, uint64_t whole)
{
    if (!whole)
        return 0;
    return part >= whole ? 10000u : static_cast<uint32_t>(part * 10000u / whole);
}

/**
 * @brief Minimum, average and maximum of the samples in the last full second.
 *
 * Samples arrive at any rate; once a second has passed since the window opened,
 * the next sample closes it and its figures replace the published ones.
 */
struct SampleWindow
{
    uint64_t start_us{}, total{};
    uint32_t count{}, min{}, max{};
    uint32_t last_count{}, last_min{}, last_max{}, last_average{};

    void add(uint64_t now_us, uint32_t value)
    {
        if (!start_us || now_us < start_us)
        {
            start_us = now_us ? now_us : 1u;
            total = count = min = max = 0;
        }
        if (!count || value < min)
            min = value;
        if (value > max)
            max = value;
        total += value;
        ++count;
        if (now_us - start_us < 1000000u)
            return;
        last_count = count;
        last_min = min;
        last_max = max;
        last_average = static_cast<uint32_t>(total / count);
        start_us = now_us;
        total = count = min = max = 0;
    }
};

// The share of one cumulative counter's growth in another's over the last full
// one-second window, e.g. frames never shown out of frames decoded.
struct ShareWindow
{
    uint64_t start_us{}, previous_part{}, previous_whole{};
    uint32_t percent_x100{};
    bool initialized{};

    bool update(uint64_t now_us, uint64_t part, uint64_t whole)
    {
        if (!initialized || now_us < start_us || part < previous_part || whole < previous_whole)
        {
            start_us = now_us;
            previous_part = part;
            previous_whole = whole;
            percent_x100 = 0;
            initialized = true;
            return false;
        }
        if (now_us - start_us < 1000000u)
            return false;
        percent_x100 = share_percent_x100(part - previous_part, whole - previous_whole);
        start_us = now_us;
        previous_part = part;
        previous_whole = whole;
        return true;
    }
};

/**
 * @brief Growth of a cumulative counter over the last minute, in one-second steps.
 *
 * Feed it the session total as often as convenient; total() is what the counter
 * gained in the last 60 whole seconds, so a past burst leaves it once a minute
 * passes. A counter that goes backwards (a new session) starts it over.
 */
struct RecentCount
{
    static constexpr std::size_t kSeconds = 60;
    std::array<uint64_t, kSeconds> steps{};
    std::size_t next{};
    uint64_t start_us{}, previous{}, sum{};
    bool initialized{};

    void update(uint64_t now_us, uint64_t count)
    {
        if (!initialized || now_us < start_us || count < previous)
        {
            steps.fill(0);
            next = 0;
            sum = 0;
            start_us = now_us;
            previous = count;
            initialized = true;
            return;
        }
        const uint64_t seconds = (now_us - start_us) / 1000000u;
        if (!seconds)
            return;
        // The growth goes in the first step; seconds without an update add nothing.
        uint64_t step = count - previous;
        for (uint64_t i = 0; i < std::min<uint64_t>(seconds, kSeconds); ++i)
        {
            sum = sum - steps[next] + step;
            steps[next] = step;
            next = (next + 1) % kSeconds;
            step = 0;
        }
        start_us += seconds * 1000000u;
        previous = count;
    }
    uint64_t total() const
    {
        return sum;
    }
};

/**
 * @brief One-second payload rates over a rolling ten-second window.
 *
 * Matches the average/peak bitrate figures Moonlight clients show. Callers
 * supply cumulative byte counts, so the window is independent of frame or
 * packet boundaries.
 */
struct BandwidthWindow
{
    static constexpr std::size_t kSeconds = 10;
    std::array<uint32_t, kSeconds> history{};
    std::size_t count{}, next{};
    uint64_t start_us{}, previous_bytes{};
    uint32_t current_kbps{}, average_kbps{}, peak_kbps{};
    bool initialized{};

    bool update(uint64_t now_us, uint64_t total_bytes)
    {
        if (!initialized || now_us < start_us || total_bytes < previous_bytes)
        {
            history = {};
            count = next = 0;
            current_kbps = average_kbps = peak_kbps = 0;
            start_us = now_us;
            previous_bytes = total_bytes;
            initialized = true;
            return false;
        }
        const uint64_t elapsed_us = now_us - start_us;
        if (elapsed_us < 1000000u)
            return false;
        const uint64_t bytes = total_bytes - previous_bytes;
        const uint64_t kbps = bytes * 8000u / elapsed_us;
        current_kbps = static_cast<uint32_t>(std::min<uint64_t>(kbps, 0xffffffffu));
        history[next] = current_kbps;
        next = (next + 1u) % history.size();
        if (count < history.size())
            ++count;
        uint64_t total = 0, peak = 0;
        for (std::size_t i = 0; i < count; ++i)
        {
            total += history[i];
            peak = std::max<uint64_t>(peak, history[i]);
        }
        average_kbps = static_cast<uint32_t>(total / count);
        peak_kbps = static_cast<uint32_t>(peak);
        start_us = now_us;
        previous_bytes = total_bytes;
        return true;
    }
};

inline bool discard_audio_backlog(int pending_ms, uint32_t limit_ms)
{
    // Zero disables this A/B experiment. Apply AFTER Opus decoding, before PCM
    // enters AudioOut; never skip compressed packets or reset decoder history.
    return limit_ms != 0u && pending_ms > 0 && static_cast<uint32_t>(pending_ms) > limit_ms;
}
} // namespace moonlight
