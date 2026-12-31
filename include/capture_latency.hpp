/*
 * ps5-native-app-boilerplate / ProsperoLight - Delay from capture on the PC to the display.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "moonlight_performance.hpp"
#include <algorithm>
#include <array>
#include <cstdint>

namespace moonlight
{
// The delay cannot include the TV's own processing or the controller's input delay.
// All times below are on moonlight-common-c's clock unless a name says otherwise.

// A longer delay means that the clocks were matched wrongly.
inline constexpr uint64_t kCaptureMaxAgeUs = 5000000;
// Above this the clocks are too uncertain to show a number: more than one 60 FPS frame.
inline constexpr uint64_t kCaptureMaxUncertaintyUs = 20000;

// When the PC started to capture a frame, translated to the console's clock.
struct CaptureOrigin
{
    uint64_t captured_us{}; // 0: unknown
    uint64_t host_us{};     // the PC's own share, measured on its clock
    uint64_t uncertainty_us{}, generation{};
};

// host_tenths_ms is the host processing latency of the same frame. Without it the PC and
// the network cannot be told apart, so the frame is not measured.
inline CaptureOrigin capture_origin(uint64_t capture_host_us, uint32_t host_tenths_ms,
                                    int64_t offset_us, uint64_t uncertainty_us, uint64_t generation)
{
    const int64_t captured = static_cast<int64_t>(capture_host_us) + offset_us;
    if (!capture_host_us || !host_tenths_ms || captured <= 0 ||
        uncertainty_us > kCaptureMaxUncertaintyUs)
        return {};
    return {static_cast<uint64_t>(captured), uint64_t(host_tenths_ms) * 100u, uncertainty_us,
            generation};
}

// Averages of the last full one-second window; samples is 0 when there is nothing to show.
struct CaptureDelay
{
    uint32_t samples{};
    uint64_t total_us{}, uncertainty_us{};
    // The parts of total_us, in order.
    uint64_t pc_us{}, network_us{}, decode_us{}, wait_us{};
};

// Owned by the thread that presents; read elsewhere only after it has joined.
class CaptureLatency
{
  public:
    // arrived: the whole frame is there. ready: its picture is decoded. shown: its flip was
    // seen, known within shown_error_us. False when the times do not fit together.
    bool add(const CaptureOrigin &origin, uint64_t arrived_us, uint64_t ready_us, uint64_t shown_us,
             uint64_t shown_error_us = 0)
    {
        if (!origin.captured_us)
            return false;
        const uint64_t uncertainty = origin.uncertainty_us + shown_error_us;
        const uint64_t sent_us = origin.captured_us + origin.host_us;
        // The PC's share is on another clock: the two may overlap by the uncertainty, and by
        // the 0.1 ms the PC rounds to.
        if (arrived_us <= origin.captured_us || ready_us < arrived_us || shown_us < ready_us ||
            shown_us - origin.captured_us > kCaptureMaxAgeUs ||
            sent_us > arrived_us + uncertainty + 100u || uncertainty > kCaptureMaxUncertaintyUs)
        {
            ++rejected;
            return false;
        }
        CaptureDelay sample;
        sample.samples = 1;
        sample.total_us = shown_us - origin.captured_us;
        sample.uncertainty_us = uncertainty;
        sample.pc_us = std::min(origin.host_us, arrived_us - origin.captured_us);
        sample.network_us = arrived_us - origin.captured_us - sample.pc_us;
        sample.decode_us = ready_us - arrived_us;
        sample.wait_us = shown_us - ready_us;

        total.add(sample.total_us);
        this->uncertainty.add(sample.uncertainty_us);
        pc.add(sample.pc_us);
        network.add(sample.network_us);
        decode.add(sample.decode_us);
        wait.add(sample.wait_us);

        // Frames from before and after a clock step do not share an average.
        if (!open_.samples || origin.generation != generation_ || shown_us < start_us_ ||
            shown_us - start_us_ > 2u * kWindowUs)
        {
            open_ = {};
            start_us_ = shown_us;
            if (origin.generation != generation_)
                last_ = {};
            generation_ = origin.generation;
        }
        ++open_.samples;
        open_.total_us += sample.total_us;
        open_.uncertainty_us += sample.uncertainty_us;
        open_.pc_us += sample.pc_us;
        open_.network_us += sample.network_us;
        open_.decode_us += sample.decode_us;
        open_.wait_us += sample.wait_us;
        if (shown_us - start_us_ >= kWindowUs)
        {
            last_ = open_;
            for (auto *sum : {&last_.total_us, &last_.uncertainty_us, &last_.pc_us,
                              &last_.network_us, &last_.decode_us, &last_.wait_us})
                *sum /= open_.samples;
            last_end_us_ = shown_us;
            open_ = {};
        }
        return true;
    }

    // Empty once measurements stop, so an old number never stays on screen.
    CaptureDelay current(uint64_t now_us) const
    {
        return last_.samples && now_us >= last_end_us_ && now_us - last_end_us_ <= 2u * kWindowUs
                   ? last_
                   : CaptureDelay{};
    }

    // The whole session, for the report.
    TimingHistogram total, uncertainty, pc, network, decode, wait;
    uint64_t rejected{};
    bool negotiated{};

  private:
    static constexpr uint64_t kWindowUs = 1000000;
    CaptureDelay open_, last_;
    uint64_t start_us_{}, last_end_us_{}, generation_{};
};

// PyroWave learns of a flip only by asking VideoOut. Each question narrows down when a
// picture appeared: after the last answer without it and before the first one with it.
class CaptureFlips
{
  public:
    struct Picture
    {
        CaptureOrigin origin;
        int frame{};
        uint64_t arrived_us{};
        uint64_t image_wait_us{}; // spent waiting for a display image, decode submitted
        uint64_t argument{};      // the flip that shows it
        uint64_t after_us{};      // not shown at this time
        uint64_t limit_us{};      // set by submitted(): stop asking for it
        uint64_t ready_us{};      // set by ready(); 0: the GPU has not finished it yet
    };

    void submitted(const Picture &picture)
    {
        if (!picture.origin.captured_us)
            return;
        if (count_ == pictures_.size())
            drop(0);
        pictures_[count_] = picture;
        pictures_[count_++].limit_us = picture.after_us + 50000u;
    }

    // The GPU finished the picture, whose decode alone took decode_us. A wait for a display
    // image beyond that decode held the picture back, so it counts as waiting, not decoding.
    void ready(int frame, uint64_t ready_us, uint64_t decode_us)
    {
        for (unsigned i = 0; i < count_; ++i)
        {
            Picture &picture = pictures_[i];
            if (picture.frame != frame)
                continue;
            const uint64_t held =
                picture.image_wait_us > decode_us ? picture.image_wait_us - decode_us : 0;
            picture.ready_us = ready_us > held ? ready_us - held : ready_us;
        }
    }

    // VideoOut shows flip `argument` at now_us.
    void observe(uint64_t argument, uint64_t now_us, CaptureLatency &latency)
    {
        for (unsigned i = 0; i < count_;)
        {
            Picture &picture = pictures_[i];
            if (argument == UINT64_MAX || argument < picture.argument)
            {
                picture.after_us = now_us;
                ++i;
                continue;
            }
            const uint64_t earliest =
                std::min(std::max(picture.after_us, picture.ready_us), now_us);
            const uint64_t half = (now_us - earliest) / 2u;
            if (picture.ready_us)
                (void)latency.add(picture.origin, picture.arrived_us, picture.ready_us,
                                  earliest + half, (now_us - earliest) - half);
            drop(i);
        }
    }

    // Worth asking VideoOut again, unless a flip never came.
    bool waiting(uint64_t now_us) const
    {
        return count_ && now_us < pictures_[count_ - 1u].limit_us;
    }

  private:
    void drop(unsigned index)
    {
        for (; index + 1u < count_; ++index)
            pictures_[index] = pictures_[index + 1u];
        --count_;
    }

    std::array<Picture, 4> pictures_{};
    unsigned count_{};
};
} // namespace moonlight
