// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace prosperolight::pyrowave::probe
{
// A vector is always a forward displacement in 480 x 270 history texels.
// Only the draw converts to inverse sampling coordinates.
constexpr unsigned history_width = 480, history_height = 270;
constexpr unsigned tile_columns = 16, tile_rows = 9, tile_count = tile_columns * tile_rows;
struct Shift
{
    float x{}, y{};
};
struct Tile
{
    Shift motion;
    float best{}, alternative{}, stationary{}, texture{};
    float hold_mae{}, forecast_mae{};
};
static_assert(sizeof(Tile) == 32, "pan_match.comp std430 layout");
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
constexpr unsigned flow_columns = 60, flow_rows = 34;
struct RegionalGrid
{
    uint32_t cells{};
    uint32_t mask{};
    float fraction{};
    bool active() const
    {
        return cells >= 5;
    }
    bool admitted(bool continuing) const
    {
        // Start with support across at least a third of the image grid.
        // A confirmed regional run can survive a smaller moving area.
        return cells >= 8 || (continuing && active());
    }
};
#endif
struct Estimate
{
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    RegionalGrid regions{};
#endif
    const char *state{"off"};
    uint64_t start_us{}, submit_us{}, observed_us{}, history_us{}, search_us{}, fit_us{};
    uint32_t interval_us{}, useful{}, inliers{};
    float hold_mae{}, forecast_mae{};
    Shift measured{}, forecast{}, step{};
    bool paired{}, tested{}, scored{}, accepted{};
    bool filtered{}, adaptive{}, recoverable{};
    bool normalized{}, clock_confirmed{}, clock_hold{};
    bool confident() const
    {
        return tested && scored && useful && inliers * 100 >= useful * 65 && forecast_mae < 0.05f &&
               forecast_mae < hold_mae * 0.65f;
    }
};

// A 60 Hz capture clock sampled in 240 Hz ticks can produce a 6-tick
// interval followed by 2 ticks (or the reverse). Never wait for a partner
// or change the original RTP timestamps used by the real-frame pacer.
struct MotionClock
{
    int pending{};
    unsigned age{}, confirmed{};
    void observe(Estimate &e, uint64_t delta, uint64_t arrival, bool contiguous)
    {
        const int offset = delta == 25000 ? 1 : delta == 8333 || delta == 8334 ? -1 : 0;
        if (!contiguous || arrival < 14000 || arrival > 19334 ||
            (!offset && (delta < 16655 || delta > 16678)) || (offset && offset == pending))
        {
            *this = {};
            return;
        }
        if (confirmed)
            --confirmed;
        if (pending && ++age > 6)
            *this = {};
        if (!offset)
            return;
        if (pending)
        {
            confirmed = 8;
            pending = 0;
        }
        else
            pending = offset;
        age = 0;
        e.normalized = true;
        e.clock_confirmed = confirmed != 0;
    }
};

// Keep the last two *real* pictures only. Score the previous estimate against
// the arriving picture before trusting a new extrapolation. This is a one-step
// prediction check, not a measurement of the unseen midpoint.
class PanPredictor
{
  public:
    void reset()
    {
        *this = {};
    }

    void begin(Estimate &e, uint32_t number, uint64_t pts_us, uint64_t arrival_interval_us = 0)
    {
        const bool contiguous = have_frame_ && number == last_number_ + 1 && pts_us > last_pts_;
        const uint64_t raw = pts_us - last_pts_;
        clock_.observe(e, raw, arrival_interval_us, contiguous);
        const uint64_t delta = e.normalized ? 16667 : raw;
        // Five 240 Hz source ticks can round up to 20,834 us.
        e.paired = contiguous && delta >= 12500 && delta <= 20834;
        e.state = e.paired ? "search" : have_frame_ ? "gap" : "prime";
        if (e.paired)
        {
            e.interval_us = uint32_t(delta);
            if (last_interval_)
            {
                const float ratio = float(delta) / float(last_interval_);
                e.forecast = {last_.x * ratio, last_.y * ratio};
                e.tested = true;
            }
        }
        last_interval_ = 0;
        have_frame_ = true;
        last_number_ = number;
        last_pts_ = pts_us;
    }

    void finish(Estimate &e, const Tile *tiles, uint64_t period_us)
    {
        if (!e.paired)
            return;
        e.scored = true;
        std::array<float, tile_count> horizontal{}, vertical{};
        unsigned reliable = 0;
        for (unsigned i = 0; i < tile_count; ++i)
        {
            const auto &t = tiles[i];
            e.hold_mae += t.hold_mae;
            e.forecast_mae += t.forecast_mae;
            if (t.texture >= 0.018f)
                ++e.useful;
            if (!usable(t))
                continue;
            horizontal[reliable] = t.motion.x;
            vertical[reliable++] = t.motion.y;
        }
        e.hold_mae /= float(tile_count);
        e.forecast_mae /= float(tile_count);
        if (e.useful < 20 || e.hold_mae < 0.003f)
        {
            e.state = e.useful < 20 ? "flat" : "static";
            return;
        }
        if (reliable < 18 || reliable * 3 < e.useful)
        {
            e.state = "ambiguous";
            return;
        }
        const auto median = [reliable](auto &values)
        {
            auto mid = values.begin() + reliable / 2;
            std::nth_element(values.begin(), mid, values.begin() + reliable);
            return *mid;
        };
        const Shift center{median(horizontal), median(vertical)};
        unsigned quadrants[4]{};
        Shift sum{};
        for (unsigned i = 0; i < tile_count; ++i)
        {
            const auto &t = tiles[i];
            if (!usable(t) || distance_sq(t.motion, center) > 0.65f * 0.65f ||
                t.best >= t.stationary * 0.88f)
                continue;
            ++e.inliers;
            ++quadrants[(i % tile_columns >= tile_columns / 2 ? 1 : 0) +
                        (i / tile_columns >= tile_rows / 2 ? 2 : 0)];
            sum.x += t.motion.x;
            sum.y += t.motion.y;
        }
        unsigned regions = 0;
        for (auto count : quadrants)
            regions += unsigned(count >= 3);
        if (e.inliers < 16 || e.inliers * 100 < reliable * 58 || e.inliers * 100 < e.useful * 32 ||
            regions < 3)
        {
            e.state = "local";
            return;
        }
        e.measured = {sum.x / float(e.inliers), sum.y / float(e.inliers)};
        const float speed_sq = distance_sq(e.measured, {});
        if (speed_sq < 0.45f * 0.45f || speed_sq > 6.5f * 6.5f)
        {
            e.state = "range";
            return;
        }
        project(e, period_us);
        if (e.normalized && e.accepted && (!e.clock_confirmed || !e.confident()))
        {
            // Keep the real pair for validation, suppress the uncertain draw.
            e.clock_hold = e.confident();
            e.accepted = false;
            e.step = {};
            e.state = "timestamp";
        }
    }

  private:
    // Keep the GPU's full-step validation independent of the filtered draw.
    // Compare all shifts in units of the current source interval.
    void project(Estimate &e, uint64_t period_us)
    {
        const float speed_sq = distance_sq(e.measured, {});
        const float jump = distance_sq(e.measured, e.forecast);
        const bool changed = jump > std::max(0.35f, 0.09f * speed_sq);
        const float scale = float(e.interval_us) / 16667.0f;
        const Shift prior{velocity_.x * scale, velocity_.y * scale};
        const bool history = e.tested && (tracking_ || coasting_);
        const bool can_coast = tracking_;
        tracking_ = false;
        coasting_ = false;
        last_ = e.measured;
        last_interval_ = e.interval_us;
        if (!e.tested)
        {
            e.state = "arming";
            return;
        }
        const bool aligned = same_direction(e.measured, e.forecast);
        if (!aligned || e.forecast_mae >= 0.075f || e.forecast_mae >= e.hold_mae * 0.82f)
        {
            e.state = !aligned || changed ? "change" : "residual";
            return;
        }

        // Allow extra tolerance only for slow, well-supported pans that
        // agree with both the raw forecast and the smoothed velocity.
        const auto slow = [scale](Shift v)
        {
            const float speed = distance_sq(v, {});
            return speed >= 0.9f * 0.9f * scale * scale && speed <= 4.0f * scale * scale;
        };
        const bool steady = history && slow(e.measured) && slow(prior) && slow(e.forecast) &&
                            same_direction(e.measured, prior) && e.inliers * 100 >= e.useful * 65 &&
                            e.forecast_mae < 0.05f;
        const float innovation = distance_sq(e.measured, prior);
        e.filtered = steady && e.forecast_mae < e.hold_mae * 0.65f && innovation <= 0.55f * 0.55f &&
                     jump <= 0.75f * 0.75f && (!changed || can_coast);
        if (changed && !e.filtered)
        {
            e.state = "change";
            // Hold this picture. Only a narrow near-miss can preserve cadence.
            e.recoverable = can_coast && steady && e.forecast_mae < e.hold_mae * 0.75f &&
                            innovation <= 0.8f * 0.8f && jump <= 1.0f;
            coasting_ = e.recoverable;
            return;
        }
        e.adaptive = changed;
        const Shift shift =
            e.filtered ? Shift{(e.measured.x + prior.x) * 0.5f, (e.measured.y + prior.y) * 0.5f}
                       : e.measured;
        velocity_ = {shift.x / scale, shift.y / scale};
        tracking_ = true;
        const float fraction = std::min(0.5f, float(period_us) / float(e.interval_us));
        e.step = {shift.x * fraction, shift.y * fraction};
        e.accepted = true;
        e.state = "ready";
    }

    static bool same_direction(Shift a, Shift b)
    {
        const float dot = a.x * b.x + a.y * b.y;
        // Within about 10 degrees. Squared comparison avoids normalization.
        return dot > 0 && dot * dot >= 0.97f * distance_sq(a, {}) * distance_sq(b, {});
    }
    static bool usable(const Tile &t)
    {
        // Discard clipped searches, low contrast, poor matches and repeated
        // patterns with a second peak outside the refinement neighborhood.
        return t.texture >= 0.018f && t.best < 0.075f && t.alternative > 1.12f * t.best + 0.003f &&
               std::abs(t.motion.x) <= 7.0f && std::abs(t.motion.y) <= 7.0f;
    }
    static float distance_sq(Shift a, Shift b)
    {
        const float x = a.x - b.x, y = a.y - b.y;
        return x * x + y * y;
    }
    MotionClock clock_{};
    bool have_frame_{};
    uint32_t last_number_{}, last_interval_{};
    uint64_t last_pts_{};
    Shift last_{};
    Shift velocity_{};
    bool tracking_{}, coasting_{};
};
} // namespace prosperolight::pyrowave::probe
