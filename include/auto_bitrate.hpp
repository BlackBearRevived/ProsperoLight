/*
 * ps5-native-app-boilerplate - Automatic bitrate for a running stream.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Lowers the bitrate while frames are lost or decoding falls behind, and raises it
 * slowly afterwards, never above the player's own. The stream's decode owner publishes
 * one measurement a second; the controller thread decides, and live_bitrate.hpp sends.
 */
#pragma once
#include "bitrate_suggestion.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace moonlight::auto_bitrate
{
// One second of the stream.
struct Second
{
    uint64_t frames = 0, lost = 0;
    bool slow = false; // decoding took longer than the frame rate allows
    uint32_t kbps = 0; // video received
    bool overloaded = false; // the decoder's queue had to be discarded
};

/* From the decode owner to the controller thread: running totals, so a reader that
 * misses a second loses nothing. `seconds` is written last. */
struct Feed
{
    std::atomic<uint64_t> frames{0}, lost{0};
    std::atomic<uint32_t> slow{0}, kbps{0}, seconds{0};
    std::atomic<uint32_t> overloads{0}; // counted at once by the decode owner

    void reset()
    {
        frames = lost = 0;
        slow = kbps = seconds = overloads = 0;
    }
    void publish(const StreamTally &stream)
    {
        const auto &tally = stream.tally;
        if (tally.seconds == seconds.load(std::memory_order_relaxed))
            return;
        frames.store(tally.frames, std::memory_order_relaxed);
        lost.store(tally.lost_frames, std::memory_order_relaxed);
        slow.store(tally.slow_decode_seconds, std::memory_order_relaxed);
        kbps.store(static_cast<uint32_t>(stream.last_kbps()), std::memory_order_relaxed);
        seconds.store(tally.seconds, std::memory_order_release);
    }
};
inline Feed feed;

// The controller thread's place in the feed.
struct Reader
{
    uint64_t frames = 0, lost = 0;
    uint32_t slow = 0, seconds = 0, overloads = 0;

    bool next(const Feed &from, Second &out)
    {
        const uint32_t now = from.seconds.load(std::memory_order_acquire);
        if (now == seconds)
            return false;
        const uint64_t all = from.frames.load(std::memory_order_relaxed);
        const uint64_t missing = from.lost.load(std::memory_order_relaxed);
        const uint32_t late = from.slow.load(std::memory_order_relaxed);
        const uint32_t discarded = from.overloads.load(std::memory_order_relaxed);
        out = {all - frames, missing - lost, late != slow,
               from.kbps.load(std::memory_order_relaxed), discarded != overloads};
        overloads = discarded;
        frames = all;
        lost = missing;
        slow = late;
        seconds = now;
        return true;
    }
};

enum class Reason : uint8_t
{
    None,
    Network, // lowered: frames were lost
    Decoder, // lowered: decoding fell behind
    Clean,   // raised
};

struct Automatic
{
    static constexpr unsigned kMinimumMbps = 5;
    static constexpr std::size_t kWindow = 5; // seconds looked at
    static constexpr unsigned kLossySeconds = 2, kSlowSeconds = 3;
    // Left out after a change: frames sent before it are still arriving.
    static constexpr unsigned kSettleSeconds = 3;
    static constexpr unsigned kRetrySeconds = 10; // after a request that failed
    // Clean seconds before a raise. One that brings trouble back is undone and doubles
    // the wait, so a steady limit is tested ever less often.
    static constexpr unsigned kCleanSeconds = 20, kMaxCleanSeconds = 320;

    Reason reason = Reason::None; // of the last change

    /* The Mbps to use after this second: `current`, or a new value from kMinimumMbps up
     * to `chosen`, which is then taken to be on its way. */
    unsigned decide(const Second &second, unsigned current, unsigned chosen)
    {
        if (settle)
        {
            --settle;
            return current;
        }
        window[count++ % kWindow] = second;
        uint64_t frames = 0, lost = 0;
        unsigned lossy = 0, slow = 0;
        uint32_t kbps = 0;
        for (const Second &each : window)
        {
            frames += each.frames;
            lost += each.lost;
            lossy += each.lost ? 1u : 0u;
            slow += each.slow ? 1u : 0u;
            kbps = std::max(kbps, each.kbps);
        }
        const bool network = lossy >= kLossySeconds;
        // A discarded queue is proof enough.
        if (network || slow >= kSlowSeconds || second.overloaded)
        {
            // A quiet stream that loses a frame now and then has another problem. Heavy
            // loss is one of too much data, however little of it arrives.
            const bool heavy = network && lost * 10u >= frames + lost;
            if (!heavy && setting_mbps(kbps) * 10u < current * 3u)
            {
                clean = 0;
                return current;
            }
            const unsigned three_quarters = current * 3u / 4u;
            unsigned lower = three_quarters;
            if (testing && before < current)
            {
                lower = before;
                wait = std::min(wait * 2u, kMaxCleanSeconds);
            }
            else if (heavy)
                lower = std::clamp(setting_mbps(kbps), current / 2u, three_quarters);
            lower = std::max(lower, std::min(kMinimumMbps, current));
            if (lower < current)
                change(network ? Reason::Network : Reason::Decoder, false);
            return lower;
        }
        if (second.lost || second.slow)
            clean -= std::min(clean, 5u);
        // A quiet scene says nothing about what a higher bitrate would do.
        else if (setting_mbps(second.kbps) * 2u >= current)
            ++clean;
        if (testing && clean >= kCleanSeconds)
        {
            testing = false;
            wait = std::max(wait / 2u, kCleanSeconds);
        }
        if (testing || current >= chosen || clean < wait)
            return current;
        before = current;
        change(Reason::Clean, true);
        return std::min(chosen, current + std::max(std::min(chosen / 10u, current / 4u), 1u));
    }

    // The PC did not take the change: the bitrate is what it was.
    void failed()
    {
        change(reason, false);
        settle = kRetrySeconds;
    }

  private:
    std::array<Second, kWindow> window{};
    std::size_t count = 0;
    unsigned settle = 0, clean = 0, wait = kCleanSeconds;
    unsigned before = 0; // the bitrate that worked, while a higher one is being tested
    bool testing = false;

    // The bitrate setting that sends this much video: the host keeps about a fifth for
    // packet overhead and error correction.
    static unsigned setting_mbps(uint32_t kbps)
    {
        return static_cast<unsigned>(uint64_t(kbps) * 5u / 4u / 1000u);
    }
    void change(Reason why, bool test)
    {
        reason = why;
        window = {};
        settle = kSettleSeconds;
        clean = 0;
        testing = test;
    }
};

/* What the detailed statistics show; from the controller thread to the presenter. */
struct Status
{
    unsigned current = 0; // Mbps; 0: automatic bitrate is not at work
    unsigned chosen = 0;
    Reason reason = Reason::None;
};
namespace detail
{
inline std::atomic<uint64_t> status{0};
}
inline void publish(const Status &status)
{
    detail::status.store(uint64_t(status.current & 0xffffu) |
                             uint64_t(status.chosen & 0xffffu) << 16 |
                             uint64_t(status.reason) << 32,
                         std::memory_order_relaxed);
}
inline Status status()
{
    const uint64_t all = detail::status.load(std::memory_order_relaxed);
    return {unsigned(all & 0xffffu), unsigned(all >> 16 & 0xffffu),
            static_cast<Reason>(all >> 32 & 3u)};
}
// "60 of 80 Mbps | lowered: frames lost"; empty while it is not at work.
inline void format_status(char *line, std::size_t capacity, const Status &status)
{
    static constexpr const char *kReasons[] = {
        "", " | lowered: frames lost", " | lowered: slow decoding", " | raised: clean stream"};
    if (status.current)
        std::snprintf(line, capacity, "%u of %u Mbps%s", status.current, status.chosen,
                      kReasons[static_cast<unsigned>(status.reason)]);
    else if (capacity)
        line[0] = 0;
}
} // namespace moonlight::auto_bitrate
