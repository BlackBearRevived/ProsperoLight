// ps5-native-app-boilerplate / ProsperoLight - Validate local flow against consecutive real pairs.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "pan_prediction.hpp"
#include <string_view>

namespace prosperolight::postdecode
{
// Reduce the bidirectionally checked flow to a region permission mask.
// Never supply a motion from an earlier pair to the renderer. A missing,
// weak or contradictory region has no authority to move pixels.
class RegionalMotion
{
    using Shift = pyrowave::probe::Shift;
    using Estimate = pyrowave::probe::Estimate;
    static constexpr unsigned columns = 6, rows = 4, count = columns * rows;
    static constexpr unsigned w = pyrowave::probe::flow_columns, h = pyrowave::probe::flow_rows;
    struct Area
    {
        Shift v{};
        float speed{};
        unsigned n{};
    };
    std::array<Shift, count> prior_{};
    uint32_t last_{};

    static float length2(Shift v)
    {
        return v.x * v.x + v.y * v.y;
    }

  public:
    void update(pyrowave::probe::RegionalGrid &out, uint32_t frame, const Estimate &e,
                const uint32_t *vectors, uint64_t period)
    {
        out = {};
        if (!e.scored || !e.paired || !vectors || e.normalized || e.clock_hold ||
            e.interval_us < 15500 || e.interval_us > 17834 || e.hold_mae < .004f ||
            (std::string_view(e.state) != "local" && std::string_view(e.state) != "ambiguous"))
        {
            *this = {};
            return;
        }
        out.fraction = std::min(.5f, float(period) / float(e.interval_us));
        const bool adjacent = frame == last_ + 1;
        last_ = frame;
        std::array<Area, count> cells{};
        for (unsigned i = 0; i < w * h; ++i)
        {
            // Zero means no two-way correspondence. The GPU encoded
            // valid vectors using packSnorm2x16 on a 32-texel range.
            const uint32_t bits = vectors[i];
            if (!bits)
                continue;
            const Shift v{float(int16_t(bits & 65535u)) * (32.f / 32767.f),
                          float(int16_t(bits >> 16)) * (32.f / 32767.f)};
            const unsigned x = ((i % w) * 2 + 1) * columns / (2 * w);
            const unsigned y = ((i / w) * 2 + 1) * rows / (2 * h);
            auto &c = cells[y * columns + x];
            c.v.x += v.x;
            c.v.y += v.y;
            c.speed += length2(v);
            ++c.n;
        }
        for (unsigned i = 0; i < count; ++i)
        {
            const auto &c = cells[i];
            const auto previous = prior_[i];
            prior_[i] = {};
            // At least nine independent grid points in this part of
            // the image. Opposing motion must not average into a pan.
            if (c.n < 9)
                continue;
            const float k = 1.f / float(c.n);
            const Shift v{c.v.x * k, c.v.y * k};
            const float speed = length2(v);
            if (speed < .1225f || c.speed * k > 2.25f * speed + .6f)
                continue;
            prior_[i] = v;
            if (!adjacent || previous.x * v.x + previous.y * v.y <= 0 ||
                length2({v.x - previous.x, v.y - previous.y}) > .8f + .32f * speed)
                continue;
            out.mask |= 1u << i;
            ++out.cells;
        }
    }
};
} // namespace prosperolight::postdecode
#endif
