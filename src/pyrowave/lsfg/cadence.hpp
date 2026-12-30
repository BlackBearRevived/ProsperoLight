// ProsperoLight - Admission of LSFG midpoints on a fixed 120 Hz output.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>

namespace prosperolight::postdecode::lsfg
{
struct Admission
{
    const char *reason{"warmup"};
    bool reset{}, capture{}, drain{}, bridged{};
};

// A and B have already arrived. Never wait for evidence from the next picture.
// Source and monotonic clocks have different epochs. Compare intervals only.
class Cadence
{
  public:
    static constexpr unsigned pressure_limit = 8;

    Admission begin(int32_t frame, uint64_t pts, uint64_t arrival, uint64_t now, bool broken,
                    bool queued, uint64_t period, uint64_t decoded = 0)
    {
        if (broken || !arrival || now < arrival || period < 8200 || period > 8500)
        {
            *this = {};
            return {"discontinuity", true};
        }
        const bool next = last_arrival_ && int64_t(frame) == int64_t(last_frame_) + 1 &&
                          pts > last_pts_ && arrival > last_arrival_;
        const auto source = next ? pts - last_pts_ : 0;
        const auto delivery = next ? arrival - last_arrival_ : 0;
        const bool normal = source >= 8000 && source <= 26000;
        // The host can quantize a step to one or seven 240 Hz ticks. Require
        // two consecutive deliveries, with compensation on short source steps.
        // Never bridge a restart, a missing picture or a series of outliers.
        const bool long_step = source >= 28800 && source <= 29600 && delivery >= 12500 &&
                               last_source_ >= 8000 && last_source_ <= 17500 &&
                               last_delivery_ >= 11000 && last_delivery_ <= 22000;
        const bool short_step = source >= 4000 && source <= 4400 && last_source_ >= 21000 &&
                                last_source_ <= 26000 && last_delivery_ <= 25000 &&
                                delivery + last_delivery_ >= 27000 &&
                                delivery + last_delivery_ <= 39000;
        const bool bridge =
            next && !queued && delivery >= 9000 && delivery <= 20000 && (long_step || short_step);
        const bool reset = !next || (!normal && !bridge) || delivery > 33000;
        last_frame_ = frame;
        last_pts_ = pts;
        last_arrival_ = arrival;
        last_source_ = reset ? 0 : source;
        last_delivery_ = reset ? 0 : delivery;

        // A confirmed midpoint close to the next arrival leaves its real
        // picture in the queue. Ignore isolated jitter. When this persists
        // for a full run, yield one slot and keep the optical-flow state.
        // For hardware codecs, a fraction of this interval belongs to
        // VideoDec2 itself. Account for its completed work once, bounded by
        // part of a tick. The absolute age check still uses source arrival.
        const auto decode = decoded > arrival && decoded <= now ? decoded - arrival : 0;
        const auto credit = std::min(decode, period / 2);
        const auto basis = arrival + credit;
        const auto room = basis > midpoint_ ? basis - midpoint_ : 0;
        const bool crowded = !reset && midpoint_ && room < period / 2;
        pressure_ = crowded ? pressure_ + 1 : 0;
        // With less than a quarter refresh between that observation and
        // the next source, four crowded pairs are sufficient. A single
        // late poll can never cause a phase change on its own.
        const unsigned limit = room < period / 4 ? pressure_limit / 2 : pressure_limit;
        midpoint_ = 0;
        const bool old = now - basis >= period + period / 4 || now - arrival >= period * 2;
        if (queued || old || pressure_ >= limit)
        {
            pressure_ = 0;
            return {queued ? "backlog" : old ? "late-source" : "rephase", reset, true, true};
        }
        return {reset ? "restart" : "warmup", reset, true, false, bridge};
    }

    // A timestamp belongs to the indicated midpoint only, never to its
    // successor. Lost evidence invalidates the entire interpolation history.
    void confirmed(uint64_t observed)
    {
        if (observed)
            midpoint_ = observed;
        else
            *this = {};
    }

  private:
    int32_t last_frame_{};
    uint64_t last_pts_{}, last_arrival_{}, last_source_{}, last_delivery_{}, midpoint_{};
    unsigned pressure_{};
};
} // namespace prosperolight::postdecode::lsfg
