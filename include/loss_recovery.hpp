/*
 * ps5-native-app-boilerplate - Recovery from lost H.264/HEVC frames: method and measurements.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "moonlight_performance.hpp"

#include <cstdint>

// Per codec: 0 keyframe, 1 reference-frame invalidation, 2 intra refresh.
#ifndef PROSPEROLIGHT_LOSS_RECOVERY_H264
#define PROSPEROLIGHT_LOSS_RECOVERY_H264 0
#endif
#ifndef PROSPEROLIGHT_LOSS_RECOVERY_HEVC
#define PROSPEROLIGHT_LOSS_RECOVERY_HEVC 0
#endif
// Test aid: one received frame in every N is lost; zero loses none.
#ifndef PROSPEROLIGHT_LOSS_TEST_FRAMES
#define PROSPEROLIGHT_LOSS_TEST_FRAMES 0
#endif

namespace moonlight
{
enum class LossRecovery : uint8_t
{
    Keyframe,
    InvalidateReferences,
    IntraRefresh,
};

static_assert(PROSPEROLIGHT_LOSS_RECOVERY_H264 >= 0 && PROSPEROLIGHT_LOSS_RECOVERY_H264 <= 2 &&
                  PROSPEROLIGHT_LOSS_RECOVERY_HEVC >= 0 && PROSPEROLIGHT_LOSS_RECOVERY_HEVC <= 2,
              "loss recovery is 0 (keyframe), 1 (reference invalidation) or 2 (intra refresh)");
static_assert(PROSPEROLIGHT_LOSS_TEST_FRAMES == 0 || PROSPEROLIGHT_LOSS_TEST_FRAMES >= 30,
              "the loss test needs frames between losses to recover in");

constexpr LossRecovery loss_recovery(bool h264)
{
    return static_cast<LossRecovery>(h264 ? PROSPEROLIGHT_LOSS_RECOVERY_H264
                                          : PROSPEROLIGHT_LOSS_RECOVERY_HEVC);
}

constexpr const char *name(LossRecovery method)
{
    return method == LossRecovery::InvalidateReferences ? "reference-invalidation"
           : method == LossRecovery::IntraRefresh       ? "intra-refresh"
                                                        : "keyframe";
}

// The time without a new decoded picture around each loss, by the kind of frame
// that ended it. Written by the decode worker only.
struct LossRecoveryStats
{
    // A refusal this soon after a recovery without a keyframe is blamed on it.
    static constexpr int kSuspectFrames = 60;

    struct Kind
    {
        TimingHistogram gap;
        uint64_t frames_lost{};
    };

    Kind keyframe, without_keyframe;
    uint32_t refused_after_loss{};

    void decoded(int frame, bool idr, uint64_t now_us, uint32_t epoch)
    {
        // A new epoch means frames were discarded here, not lost on the way,
        // unless the decoder refused what followed a loss.
        if (last_frame_ && frame > last_frame_ + 1 && now_us >= last_us_ &&
            (epoch == epoch_ || fell_back_))
        {
            Kind &kind = idr ? keyframe : without_keyframe;
            kind.gap.add(now_us - last_us_);
            kind.frames_lost += static_cast<uint64_t>(frame - last_frame_ - 1);
            recovered_frame_ = idr ? 0 : frame;
        }
        if (idr)
            recovered_frame_ = 0;
        fell_back_ = false;
        last_frame_ = frame;
        last_us_ = now_us;
        epoch_ = epoch;
    }

    void refused(int frame, bool idr, uint32_t epoch)
    {
        if (idr || !last_frame_ || fell_back_)
            return;
        const bool after_gap = frame > last_frame_ + 1 && epoch == epoch_;
        const bool suspect = recovered_frame_ && frame - recovered_frame_ <= kSuspectFrames;
        if (!after_gap && !suspect)
            return;
        ++refused_after_loss;
        fell_back_ = true;
    }

  private:
    int last_frame_{}, recovered_frame_{};
    uint64_t last_us_{};
    uint32_t epoch_{};
    bool fell_back_{};
};
} // namespace moonlight
