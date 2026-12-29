/*
 * ps5-native-app-boilerplate - Recovery from a queue in front of the H.264/HEVC decoder.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Limits how long received frames wait for the decoder. A queue that stays over the
 * limit is discarded and the stream resumes from a keyframe. A stream that needs this
 * again and again is too much for the decoder: the player is told instead.
 */
#pragma once

#include <algorithm>
#include <cstdint>

// The longest a frame may wait for the decoder, in milliseconds; 0 never recovers.
#ifndef DECODER_MAX_QUEUE_MS
#define DECODER_MAX_QUEUE_MS 80
#endif
// Test aid: 0 off, 1 a burst of slow frames every 20 seconds, 2 every frame too slow.
#ifndef DECODER_STALL_TEST
#define DECODER_STALL_TEST 0
#endif

namespace moonlight
{
static_assert(DECODER_MAX_QUEUE_MS == 0 ||
                  (DECODER_MAX_QUEUE_MS >= 40 && DECODER_MAX_QUEUE_MS <= 500),
              "the decoder queue limit is 0 (off) or 40-500 ms");
static_assert(DECODER_STALL_TEST >= 0 && DECODER_STALL_TEST <= 2,
              "the decoder stall test is 0 (off), 1 (bursts) or 2 (every frame)");

struct OverloadGuard
{
    enum class Action : uint8_t
    {
        None,
        Recover, // discard the queue and resume from a keyframe
        Warn,    // too often: tell the player, once per overload
    };

    // Over the limit for this long: with a queue that grows, and with any queue. Frames
    // that arrive together after a network stall are decoded before the second.
    static constexpr uint64_t kGrowingUs = 100000, kSustainedUs = 250000;
    static constexpr uint64_t kCooldownUs = 2000000;
    // Recoveries allowed until the decoder has kept up for kHealthyUs.
    static constexpr uint32_t kBudget = 3;
    static constexpr uint64_t kHealthyUs = 30000000;

    uint32_t growing{}, sustained{}, overflows{}, suppressed{};
    bool overloaded{};
    uint64_t age_max_us{}, recovered{}, recovery_total_us{}, recovery_max_us{};

    uint32_t recoveries() const
    {
        return growing + sustained;
    }

    // Before a frame is decoded: how long it waited, and how many wait behind it.
    Action observe(uint64_t now, uint64_t age_us, int pending, bool keyframe, uint64_t limit_us)
    {
        if (!limit_us)
            return Action::None;
        age_max_us = std::max(age_max_us, age_us);
        if (recovering_since_ && age_us < limit_us / 2u)
        {
            const uint64_t took = now - recovering_since_;
            ++recovered;
            recovery_total_us += took;
            recovery_max_us = std::max(recovery_max_us, took);
            recovering_since_ = 0;
        }
        if (age_us >= limit_us / 2u)
            healthy_since_ = 0;
        else if (!healthy_since_)
            healthy_since_ = now;
        else if (now - healthy_since_ >= kHealthyUs)
        {
            spent_ = 0;
            overloaded = false;
        }
        if (age_us < limit_us || pending < 2)
        {
            over_since_ = 0;
            return Action::None;
        }
        if (!over_since_)
        {
            over_since_ = now;
            pending_ = pending;
            return Action::None;
        }
        const uint64_t over = now - over_since_;
        const bool grows = over >= kGrowingUs && pending > pending_;
        // A keyframe is what a recovery would ask for.
        if (keyframe || (!grows && over < kSustainedUs) ||
            (last_us_ && now - last_us_ < kCooldownUs))
            return Action::None;
        over_since_ = 0;
        if (spent_ >= kBudget)
        {
            ++suppressed;
            return warn();
        }
        ++(grows ? growing : sustained);
        spend(now);
        return Action::Recover;
    }

    // moonlight-common-c discarded a full queue, which costs a keyframe as well.
    Action overflowed(uint64_t now)
    {
        ++overflows;
        over_since_ = 0;
        if (spent_ >= kBudget)
            return warn();
        spend(now);
        return Action::None;
    }

  private:
    uint64_t over_since_{}, last_us_{}, healthy_since_{}, recovering_since_{};
    uint32_t spent_{};
    int pending_{};

    void spend(uint64_t now)
    {
        ++spent_;
        last_us_ = now;
        healthy_since_ = 0;
        if (!recovering_since_)
            recovering_since_ = now;
    }
    Action warn()
    {
        if (overloaded)
            return Action::None;
        overloaded = true;
        return Action::Warn;
    }
};

// Test aid: how much longer this frame should keep the decoder busy.
constexpr uint64_t decoder_stall_us(int test, uint64_t frame, uint32_t fps, uint64_t busy_us)
{
    if (!test || !fps)
        return 0;
    const uint64_t interval = 1000000u / fps;
    if (test == 1) // Sixteen frames that take two intervals, every 20 seconds.
        return frame % (fps * 20u) >= fps * 20u - 16u && busy_us < interval * 2u
                   ? interval * 2u - busy_us
                   : 0;
    return busy_us < interval * 5u / 4u ? interval * 5u / 4u - busy_us : 0;
}
} // namespace moonlight
