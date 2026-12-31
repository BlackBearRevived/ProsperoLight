// ProsperoLight - PyroWave fixed-refresh presentation experiment (#189).
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>

#include "app_storage.hpp"
#include "common.hpp"
#include "lan_http_report.hpp"
#include "pyrowave_probe.hpp"
#include "video/pan_prediction.hpp"
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "video/regional_motion.hpp"
#endif
#include "video/ps5_presentation_stats.hpp"
#include <bit>
#include <cerrno>
#include <cinttypes>
#include <memory>
#include <new>
#include <string_view>

namespace prosperolight::pyrowave::probe
{
inline const char *name(Mode mode)
{
    switch (mode)
    {
#if PROSPEROLIGHT_LSFG
    case Mode::Lsfg:
        return "lsfg";
#endif
    case Mode::Control:
        return "control";
    case Mode::Hold:
        return "hold";
    case Mode::Redraw:
        return "redraw";
    case Mode::Shadow:
        return "shadow";
    case Mode::Predict:
        return "predict";
    default:
        return "off";
    }
}

struct Flip
{
    uint64_t argument{}, submit_us{}, gpu_us{}, render_us{};
    // CPU observations bracket the transition. Never treat the Vulkan fence
    // or the time we got around to polling as a hardware display timestamp.
    uint64_t after_us{}, by_us{}, vblank{};

    void observe(const PresentationStats &output, uint64_t before, uint64_t after,
                 uint64_t period_us)
    {
        if (by_us || !output.available || output.failed)
            return;
        if (output.shown < argument)
            after_us = before;
        else if (output.shown == argument)
        {
            by_us = after;
            // A poll after a long interruption may see the right picture
            // several refreshes late. Keep its time bounds only.
            if (output.vblank_available && after - after_us < period_us)
                vblank = output.vblanks;
        }
    }
};

// Keep r7's adaptive cap as a telemetry reference. In fixed 120 Hz probes
// even a small optional wait can move a real frame across a refresh edge.
struct ArrivalWindow
{
    static constexpr uint64_t source_cap_us = 0;
    uint64_t last{}, jitter_us{}, interval_us{};
    uint64_t update(uint64_t arrival, bool queued)
    {
        interval_us = last && arrival > last ? arrival - last : 0;
        last = arrival;
        if (interval_us < 12500 || interval_us > 20834 || queued)
        {
            jitter_us = 0;
            return 0;
        }
        constexpr uint64_t nominal = 16667;
        const auto error = interval_us > nominal ? interval_us - nominal : nominal - interval_us;
        jitter_us = (7 * jitter_us + error) / 8;
        return std::clamp<uint64_t>(2 * jitter_us, 125, 750);
    }
};

struct Sample
{
    int frame{};
    uint64_t arrival_us{}, dequeue_us{}, ready_us{};
    Flip real{}, redraw{};
    uint64_t start_us{}, end_us{}, deadline_us{};
    unsigned measured_x100{};
    const char *decision{"hold"};
    uint64_t pts_us{};
    bool partial{};
    Estimate motion{};
    uint64_t receive_us{}, enqueue_us{}, callback_us{}, host_us{}, decode_us{};
    // Telemetry only. entered_us shares the Li clock with callback_us.
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    // Local VideoDec2 completion time and Vulkan NV12 conversion cost.
    uint64_t decoded_us{}, unpack_gpu_us{};
#endif
    // copied_us and before_acquire_us use the local arrival/ready clock.
    uint64_t entered_us{}, copied_us{}, before_acquire_us{};
    uint64_t acquire_us{}, record_us{}, submit_cost_us{}, fence_us{};
    unsigned payload_bytes{};
    bool reused_snapshot{}, reused_decode{};
    // Receiver clock. Zero denotes an unobserved tail or unused idle work.
    uint64_t packet_tail_us{}, prefix_last_us{};
    unsigned prefix_batches{}, prefix_bytes{};
    bool prefix_applied{};
#if PROSPEROLIGHT_LSFG
    bool lsfg_bridged{}, lsfg_drain{}, lsfg_polled{};
    int lsfg_tiles{-1};
#endif
    uint64_t interval_us{}, jitter_us{}, cap_us{}, target_us{};
    unsigned pending_streak{};
    bool recovered{}, jitter_hold{};
    bool phase_trim{}, timing_resumed{};
    uint64_t planned_real{}, planned_extra{}, reserved_real{}, phase_width_us{};
    bool phase_locked{}, late_real{}, fallback{}, protected_slot{};
    unsigned caught_lead_us{}, missed_lead_us{}, margin_us{}, protected_run{};
    bool calibrated{}, released{}, continuity{};
    uint64_t forecast_submit_us{};
    unsigned edge_samples{}, edge_hits{}, fine_polls{};
    bool edge_risk{}, forecast_spare{}, forecast_release{}, fast_resume{};
    bool pan_resume{};
    unsigned fit_span{};
    bool steady_return{}, settling{}, run_release{};
    bool gap_fill{};
    bool fresh_resume{}, sustained{}, bound_release{};
    unsigned bound_slack_us{};
    bool pair_recovery{}, pair_resume{};
    bool trend_draw{}, trend_resume{}, spatial_draw{};
    bool spatial_opportunity{};
    bool cycle_draw{}, cycle_resume{}, change_recovery{};
    bool projects() const
    {
        bool pan = motion.accepted;
        return trend_draw || pan || gap_fill || pair_recovery || cycle_draw || change_recovery;
    }
};

constexpr bool matches(Mode mode, unsigned hz_x100)
{
    return high_refresh(mode) ? hz_x100 >= 11500 && hz_x100 <= 12500
                              : mode == Mode::Control && hz_x100 >= 5750 && hz_x100 <= 6250;
}

constexpr uint64_t display_period(unsigned hz_x100)
{
    return UINT64_C(100000000) / std::max(5750u, hz_x100);
}

// Learn the effective submit cutoff without injecting calibration frames.
// Latest successful edge bounds the required lead from above. Two misses
// of a free edge supply supporting evidence, never permission to spend a
// still reachable refresh. Expire both extremes within 128 observations.
struct SubmitCutoff
{
    struct Block
    {
        unsigned count{}, hits{}, caught{1000}, missed{}, second{};
    } current{}, previous{};

    unsigned caught() const
    {
        return std::min(current.caught, previous.caught);
    }
    unsigned missed() const
    {
        return std::max(
            {current.second, previous.second, std::min(current.missed, previous.missed)});
    }
    bool ready() const
    {
        return current.hits + previous.hits >= 8 && caught() <= 500 && missed() < caught();
    }
    unsigned margin() const
    {
        // Retain a quarter of the observed uncertainty as extra padding.
        // The phase bracket and drift allowance remain in force in full.
        return ready() ? std::clamp((caught() - missed() + 3) / 4, 4u, 32u) : 32;
    }
    void observe(uint64_t submit, uint64_t low, uint64_t high, uint64_t longest, bool free_edge)
    {
        if (current.count == 64)
        {
            previous = current;
            current = {};
        }
        ++current.count;
        if (submit && submit <= high && high - submit < 1000)
        {
            ++current.hits;
            current.caught = std::min(current.caught, unsigned(high - submit));
        }
        // Ignore occupied edges, unconfirmed flips and stalls spanning a full refresh.
        if (free_edge && submit && low > submit + longest + 4 && low - submit - longest < 1000)
        {
            const auto lead = unsigned(low - submit - longest - 4);
            current.second = std::max(current.second, std::min(current.missed, lead));
            current.missed = std::max(current.missed, lead);
        }
    }
};

// Learn stream phase passively from real pictures. The startup window
// ignores idle-desktop cadence. A rolling window follows later drift.
// Forecasts guide observation precision, never the real submission target.
struct StreamPhase
{
    uint64_t expected{}, service{}, forecast{};
    unsigned count{}, hits{}, recent{};
    bool risk() const
    {
        return count >= 4 && recent >= 3;
    }

    void learn(const Sample &s, uint64_t period)
    {
        if (!period || !s.real.vblank || s.partial || s.interval_us < 12500 ||
            s.interval_us > 20834 || !s.arrival_us || s.ready_us < s.arrival_us ||
            s.ready_us - s.arrival_us > 4000 || s.real.by_us < s.real.submit_us ||
            s.real.after_us < s.real.submit_us)
        {
            *this = {};
            return;
        }
        const auto cost = s.ready_us - s.arrival_us;
        // Correct the phase gradually, so a single packet burst does not
        // shift the entire forecast. Re-anchor immediately on a large jump.
        if (!expected || expected + 3000 < s.arrival_us || s.arrival_us + 3000 < expected)
        {
            expected = s.arrival_us;
            service = cost;
        }
        else
        {
            expected = (3 * expected + s.arrival_us) / 4;
            service = (7 * service + cost) / 8;
        }
        expected += 2 * period;
        forecast = std::max(expected + service, s.real.submit_us + period * 2 * 98 / 100);
        const bool near = s.real.by_us - s.real.submit_us <= 1000 ||
                          s.real.after_us - s.real.submit_us + 1000 >= period;
        if (count < 32)
        {
            ++count;
            hits += near;
        }
        recent = near ? std::min(8u, recent + 2) : recent ? recent - 1 : 0;
    }
};

// Keep a bounded interval for the observed refresh edge. Propagate both
// endpoints by the nominal display period, allowing for rounding and drift,
// then intersect with the latest actual not-shown/shown observation.
// A discontinuity immediately discards the old clock. Never learn from a
// projection or treat a CPU poll as an exact scanout timestamp.
struct SlotClock
{
    uint64_t blank{}, earliest{}, latest{};
    unsigned rate{}, samples{};
    SubmitCutoff cutoff{};
    StreamPhase stream{};
    // A counter read is an upper bound on its edge, even between real
    // flips. Keep the earliest observation, expire after eight ticks and
    // never feed this auxiliary bound into lock, polling or GPU deadlines.
    uint64_t counter{}, upper{};
    unsigned age{};
    void reset_counter()
    {
        counter = upper = age = 0;
    }
    void sample_counter(const PresentationStats &o, uint64_t now,
                        [[maybe_unused]] uint64_t before = 0)
    {
        if (!o.vblank_available || !o.vblanks || !now || !samples || now < upper ||
            (counter && (o.vblanks < counter || o.vblanks > counter + 1)))
        {
            reset_counter();
            return;
        }
        if (counter == o.vblanks)
            return;
        const uint64_t next = upper + display_period(std::min(rate, 11988u)) + 4;
        if (!counter || age >= 8 || now <= next)
        {
            upper = now;
            age = 0;
        }
        else
        {
            upper = next;
            ++age;
        }
        counter = o.vblanks;
    }

    bool locked() const
    {
        return samples >= 4 && latest - earliest <= 200;
    }
    void observe(const Flip &f, unsigned hz)
    {
        if (hz < 11900 || hz > 12100 || !f.vblank || !f.after_us || f.by_us < f.after_us ||
            f.by_us - f.after_us > 750)
        {
            *this = {};
            return;
        }
        const uint64_t ticks = f.vblank - blank;
        if (rate == hz && ticks >= 1 && ticks <= 3)
        {
            // A fixed 120 Hz mode may actually run at 119.88 Hz. Keep
            // both endpoints feasible across successive observations.
            const auto fast = ticks * UINT64_C(100000000) / std::max(12000u, hz);
            const auto slow = ticks * UINT64_C(100000000) / std::min(11988u, hz);
            const auto tolerance = 1 + ticks * 3;
            const auto low = std::max(f.after_us, earliest + fast - tolerance);
            const auto high = std::min(f.by_us, latest + slow + tolerance);
            if (low <= high)
            {
                earliest = low;
                latest = high;
                blank = f.vblank;
                samples = std::min(samples + 1, 255u);
                return;
            }
        }
        if (rate != hz || !ticks || ticks > 3)
            stream = {};
        cutoff = {};
        reset_counter();
        blank = f.vblank;
        earliest = f.after_us;
        latest = f.by_us;
        samples = 1;
        rate = hz;
    }

    // First refresh that could accept a real submission. Rounding this
    // toward the earlier slot intentionally gives the real picture priority.
    uint64_t first_possible(uint64_t submit, uint64_t longest) const
    {
        if (!locked() || submit < earliest || submit > latest + 4 * longest)
            return 0;
        for (unsigned tick = 1; tick <= 4; ++tick)
            if (submit <= latest + tick * (longest + 4) + cutoff.margin())
                return blank + tick;
        return 0;
    }

    // Shorten only an existing, interruptible real-flip poll. Bound the
    // number of extra observations even when the display clock jumps.
    unsigned poll_delay(uint64_t now, unsigned us, Sample &s) const
    {
        if (us < 4 || s.fine_polls >= 12 || !samples || !rate || !stream.risk())
            return us;
        const auto period = display_period(rate);
        for (unsigned i = 1; i <= 3; ++i)
        {
            const auto edge = latest + i * period;
            if (now > edge + 16 || now + us + 180 < earliest + i * period)
                continue;
            ++s.fine_polls;
            return std::min<uint64_t>(
                us, now + 170 < earliest + i * period ? earliest + i * period - now - 170 : 1);
        }
        return us;
    }
};

// Start after presenting the real picture. While the worker observes its
// flip, the GPU can already be preparing the next estimate. Never reuse an
// estimate across a missing, damaged, skipped or interrupted picture.
class MotionRun
{
  public:
    template <typename GPU, typename Clock, typename Idle>
    void start(Sample &s, unsigned refresh, bool available, GPU &gpu, Clock now, Idle idle)
    {
        auto &e = s.motion;
        const auto skip = [&](const char *reason)
        {
            reset_motion();
            e.state = reason;
        };
        if (!available)
            return skip("unavailable");
        if (s.partial)
            return skip("partial");
        if (refresh < 11900 || refresh > 12100 || !matches(Mode::Predict, s.measured_x100))
            return skip("unverified");
        if (now() < cooldown_until_)
            return skip("cooldown");
        if (!idle(0))
            return skip("superseded");
        if (now() + budget_us + 1000 >= s.arrival_us + 1000000 / 60)
            return skip("late");
        predictor_.begin(e, uint32_t(s.frame), s.pts_us, s.interval_us);
        e.start_us = now();
        if (!gpu.submit(e))
            return skip("busy");
        e.submit_us = now();
    }

    template <typename GPU, typename Clock, typename Idle>
    void finish(Sample &s, unsigned refresh, uint64_t cutoff, GPU &gpu, Clock now, Idle idle)
    {
        auto &e = s.motion;
        if (!e.submit_us)
            return;
        while (!gpu.collect(e))
        {
            // Only sleep on the queue condition variable. A new picture or
            // stop wakes this wait, even while GPU work is still in flight.
            if (!idle(0) || now() + 100 >= cutoff || now() >= e.start_us + budget_us || !idle(100))
            {
                e.state = "unfinished";
                reset_motion();
                if (cutoff && now() >= e.start_us + budget_us)
                    cooldown_until_ = now() + 500000;
                return;
            }
        }
        e.observed_us = now();
        if (e.history_us + e.search_us > budget_us || e.submit_us - e.start_us > budget_us)
        {
            reset_motion();
            e.state = "overrun";
            cooldown_until_ = now() + 500000;
            return;
        }
        if (!cutoff || !idle(0))
        {
            e.state = "interrupted";
            reset_motion();
            return;
        }
        predictor_.finish(e, gpu.tiles(), display_period(refresh));
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        if (now() + 100 < cutoff)
            regional_.update(e.regions, uint32_t(s.frame), e, gpu.vectors(),
                             display_period(refresh));
        else
            regional_ = {};
#endif
        e.fit_us = now() - e.observed_us;
    }

    void feedback(const Sample &s)
    {
        if (s.redraw.argument && (s.end_us >= s.deadline_us || s.end_us - s.start_us > 2000 ||
                                  (s.redraw.vblank && s.redraw.vblank != s.real.vblank + 1)))
        {
            reset_motion();
            cooldown_until_ = s.end_us + 500000;
        }
    }

  private:
    void reset_motion()
    {
        predictor_.reset();
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        regional_ = {};
#endif
    }
    static constexpr uint64_t budget_us = 1500;
    PanPredictor predictor_{};
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    postdecode::RegionalMotion regional_;
#endif
    uint64_t cooldown_until_{};
};

// Remember only a direction and speed for comparison. Never project the
// anchor. Every draw still requires a fresh, GPU-validated estimate.
struct PanContinuity
{
    Shift anchor{};
    unsigned misses{};
    int tick_error{};

    static int ticks(uint32_t interval)
    {
        if (interval >= 16655 && interval <= 16678)
            return 0;
        if (interval == 12500)
            return -1;
        return interval == 20833 || interval == 20834 ? 1 : 9;
    }

    static bool agrees(Shift a, Shift b, float tolerance)
    {
        const float aa = a.x * a.x + a.y * a.y;
        const float bb = b.x * b.x + b.y * b.y;
        const float dot = a.x * b.x + a.y * b.y;
        const float x = a.x - b.x, y = a.y - b.y;
        return aa >= 0.81f && dot > 0 && dot * dot >= 0.99f * aa * bb &&
               x * x + y * y <= tolerance * tolerance * aa;
    }

    // A short/long pair can cancel in source time even when scaling the
    // previous displacement by either interval gives a bad forecast. Keep
    // holding through the anomaly. Turns, cuts and repeated skew reset it.
    PanContinuity hold(const Estimate &prior, const Estimate &e, unsigned streak) const
    {
        if (misses >= 2 || std::string_view(e.state) != "change" || !e.tested || !e.scored ||
            e.normalized || !e.useful || e.inliers * 100 < e.useful * 65 ||
            e.forecast_mae >= e.hold_mae || e.forecast_mae >= 0.075f)
            return {};
        if (!misses &&
            (streak < 3 || !prior.accepted || !prior.confident() || ticks(prior.interval_us) != 0))
            return {};
        const auto reference = misses ? anchor : prior.measured;
        const int error = tick_error + ticks(e.interval_us);
        if (std::abs(error) > 1 || !agrees(reference, e.measured, 0.35f))
            return {};
        return {reference, misses + 1, error};
    }

    // A camera moving steadily can cover less distance in one capture
    // and make it up in the next. Fit only real displacements. This is a
    // draw-time estimate, never feedback into full-step GPU validation.
    unsigned fit(const Estimate &prior, Estimate &e, unsigned streak, uint64_t period) const
    {
        if (e.accepted || e.inliers < 32 || e.inliers * 4 < e.useful * 3 ||
            e.forecast_mae >= 0.060f || e.forecast_mae >= e.hold_mae * 0.82f)
            return 0;
        const auto track = hold(prior, e, streak);
        if (!track.misses || track.tick_error != 0)
            return 0;
        const Shift mean{(prior.measured.x + e.measured.x) * 0.5f,
                         (prior.measured.y + e.measured.y) * 0.5f};
        if (misses == 0)
        {
            // Never guess the partner of an irregular timestamp. Allow
            // a small, well-supported speed change at normal cadence.
            if (!e.confident() || !agrees(prior.measured, e.measured, 0.30f))
                return 0;
        }
        else
        {
            const auto a = prior.measured;
            const auto b = e.measured;
            const float residual =
                (a.x - anchor.x) * (b.x - anchor.x) + (a.y - anchor.y) * (b.y - anchor.y);
            if (residual >= 0 || !agrees(anchor, mean, 0.08f))
                return 0;
        }
        const auto fraction = std::min(0.5f, float(period) / 16667.0f);
        e.step = {mean.x * fraction, mean.y * fraction};
        e.accepted = true;
        e.state = "ready";
        return track.misses;
    }

    bool resumes(const Estimate &e) const
    {
        return misses && e.accepted && e.confident() && !e.normalized &&
               tick_error + ticks(e.interval_us) == 0 && agrees(anchor, e.measured, 0.15f);
    }
};

// Only retain evidence about real motion. No picture, output time or queued
// projection is carried across a gap. An opportunity veto is always final.
struct PredictionRhythm
{
    Shift reference{};
    unsigned good{}, misses{}, history{}, samples{};
    bool settling{};

    // Multiple single-picture recoveries in twelve estimates indicate
    // repeated false starts. Keep measuring while holding the real picture.
    void observe(const Estimate &e)
    {
        const bool valid = e.accepted && e.confident();
        const bool change = std::string_view(e.state) == "change";
        if (!e.accepted && !change)
        {
            *this = {};
            return;
        }
        history = ((history << 1) | unsigned(e.accepted)) & 0xfffu;
        samples = std::min(12u, samples + 1);
        good = valid ? std::min(good + 1, 12u) : 0;
        if (valid)
        {
            reference = e.measured;
            misses = 0;
        }
        else if (++misses > 2)
            reference = {};
        const auto isolated = (~(history >> 2) & (history >> 1) & ~history) & 0x3ffu;
        if (!settling && !e.accepted && samples == 12 && std::popcount(isolated) >= 2)
            settling = true;
        if (settling && (good >= 3 || (history & 15u) == 15u))
        {
            settling = false;
            samples = history = 0;
        }
    }

    bool returns(const Estimate &prior, const Estimate &e) const
    {
        // A lone timestamp disturbance after a sustained run can recover
        // immediately. Recurrent losses must earn stabilization normally.
        return misses == 1 && samples >= 6 && (history & 63u) == 62u && !settling && e.accepted &&
               e.confident() && !e.normalized && PanContinuity::ticks(e.interval_us) == 0 &&
               std::abs(PanContinuity::ticks(prior.interval_us)) == 1 &&
               std::string_view(prior.state) == "change" && prior.tested && prior.scored &&
               prior.useful && prior.inliers * 100 >= prior.useful * 65 &&
               prior.forecast_mae < prior.hold_mae &&
               PanContinuity::agrees(reference, prior.measured, 0.12f) &&
               PanContinuity::agrees(reference, e.measured, 0.12f);
    }

    // A 3/5 or 5/3 pair of capture ticks totals two real frame intervals.
    // The scaled one-step forecast can fail even when both measured shifts
    // agree. Use their mean only after seeing the complementary timestamp.
    bool balanced(const Sample &prior, Sample &s, uint64_t period) const
    {
        auto &e = s.motion;
        const auto &p = prior.motion;
        const int tick = PanContinuity::ticks(p.interval_us);
        if (settling || good < 3 || prior.fit_span || p.normalized || !p.accepted ||
            !p.confident() || !tick || tick + PanContinuity::ticks(e.interval_us) != 0 ||
            e.normalized || e.accepted || std::string_view(e.state) != "change" || !e.tested ||
            !e.scored || prior.interval_us < 14000 || prior.interval_us > 19334 ||
            s.interval_us < 14000 || s.interval_us > 19334 || e.inliers < 32 || !e.useful ||
            e.inliers * 100 < e.useful * 65 || e.forecast_mae >= 0.05f ||
            e.forecast_mae >= e.hold_mae * 0.95f ||
            !PanContinuity::agrees(p.measured, e.measured, 0.12f))
            return false;
        const float scale =
            std::min(0.5f, float(period) / 16667.0f) * (e.confident() ? 0.5f : 0.4f);
        e.step = {(p.measured.x + e.measured.x) * scale, (p.measured.y + e.measured.y) * scale};
        e.accepted = true;
        e.state = "ready";
        return true;
    }
};

struct Cadence
{
    unsigned streak{};
    bool recovering{};
    unsigned timing_hold{};
    PanContinuity pan{};
    PredictionRhythm rhythm{};
};

// Only work with motion measured on two consecutive real pictures.
// A confirmed run can also bridge a single change away from the edge.
inline bool gap_projection(Sample &s, const Sample &prior, uint64_t period, bool extend = false)
{
    auto &e = s.motion;
    const auto &p = prior.motion;
    const auto supported = [](const Estimate &v)
    {
        return v.tested && v.scored && !v.normalized && v.useful && v.inliers >= 32 &&
               v.inliers * 100 >= v.useful * 70 && v.forecast_mae < 0.055f &&
               v.forecast_mae < v.hold_mae * 0.80f &&
               std::abs(PanContinuity::ticks(v.interval_us)) <= 1;
    };
    const bool shown = (prior.redraw.argument && prior.redraw.vblank == prior.real.vblank + 1) ||
                       std::string_view(prior.decision) == "shadow";
    if (!shown || prior.cycle_resume || prior.pair_resume || prior.gap_fill || prior.fresh_resume ||
        prior.settling || !p.accepted || !p.confident() || s.real.by_us < s.real.submit_us ||
        std::string_view(e.state) != "change" || e.accepted || !supported(p) || !supported(e))
        return false;
    const bool near = s.real.by_us - s.real.submit_us <= period / 2;
    const bool agrees = PanContinuity::agrees(p.measured, e.measured, 0.40f);
    // At normal capture intervals allow the same tolerance relative to
    // the faster measurement in either direction. A shorter timestamp
    // alone must never be interpreted as acceleration.
    if (!agrees && !(extend && PanContinuity::ticks(p.interval_us) == 0 &&
                     PanContinuity::ticks(e.interval_us) == 0 &&
                     PanContinuity::agrees(e.measured, p.measured, 0.40f)))
        return false;
    if (!near && !extend)
        return false;
    // Dampen a single same-direction speed change. Keep the veto in
    // estimator history, so this projection cannot validate its successor.
    constexpr float scale = 0.375f * 0.5f;
    e.step = {(p.measured.x + e.measured.x) * scale, (p.measured.y + e.measured.y) * scale};
    return true;
}

// Recheck a recent speed change using only the two latest real measurements.
// Compare velocity, since a 3/5-tick capture pair can have very different
// displacements at constant speed. Only the newest estimate drives the draw.
inline bool fresh_motion(const Sample &prior, const Estimate &e)
{
    const auto &p = prior.motion;
    const bool pair = (prior.cycle_resume || prior.pair_resume ||
                       std::string_view(prior.decision) == "stabilizing") &&
                      p.accepted && std::string_view(p.state) == "ready";
    const bool change =
        (prior.change_recovery || prior.cycle_draw || std::string_view(prior.decision) == "hold") &&
        std::string_view(p.state) == "change" && !p.accepted;
    if ((!pair && !change) || prior.gap_fill || prior.fit_span || prior.settling ||
        prior.interval_us < 12500 || prior.interval_us > 20834 || p.normalized || e.normalized ||
        !p.tested || !p.scored || !p.useful || p.inliers < 32 || p.inliers * 100 < p.useful * 60 ||
        !e.accepted || !e.confident() || e.inliers < 32 || e.forecast_mae >= 0.04f ||
        e.forecast_mae >= e.hold_mae * 0.5f || std::abs(PanContinuity::ticks(p.interval_us)) > 1 ||
        std::abs(PanContinuity::ticks(e.interval_us)) > 1)
        return false;
    // One accurate forecast after an abrupt acceleration or turn is
    // insufficient. Apply the same 40% limit as the damped projection,
    // using the previous full-step forecast in its own source interval.
    if (change && !PanContinuity::agrees(p.forecast, p.measured, 0.40f))
        return false;
    // Lower spatial support is only sufficient for two accepted, nearly
    // identical displacements. Never grant this exception after a rejection.
    if (e.inliers * 4 < e.useful * 3 &&
        !(pair && PanContinuity::agrees(p.measured, e.measured, 0.10f)))
        return false;
    const float ratio = float(e.interval_us) / float(p.interval_us);
    const Shift expected{p.measured.x * ratio, p.measured.y * ratio};
    return p.forecast_mae < p.hold_mae * 0.85f &&
           PanContinuity::agrees(expected, e.measured, 0.22f);
}

// Two real displacements can bracket the pre-change speed even when
// neither full-step forecast alone explains the other. Only close the
// pair after observing its second half. Never train the estimator on it.
inline bool close_pair(const Sample &prior, Estimate &e, uint64_t period)
{
    const auto &p = prior.motion;
    const auto supported = [](const Estimate &v)
    {
        return v.tested && v.scored && !v.normalized && !v.clock_hold && v.useful &&
               v.inliers >= 32 && v.inliers * 100 >= v.useful * 70 && v.forecast_mae < 0.060f &&
               v.forecast_mae < v.hold_mae * 0.82f && PanContinuity::ticks(v.interval_us) == 0;
    };
    if (prior.cycle_resume || prior.pair_recovery || prior.pair_resume || prior.settling ||
        prior.fresh_resume || (!p.accepted && !prior.gap_fill) || !supported(p) || !supported(e) ||
        e.accepted || std::string_view(e.state) != "change")
        return false;
    const Shift anchor = p.forecast;
    const Shift a = p.measured, b = e.measured;
    const Shift mean{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
    if (!PanContinuity::agrees(anchor, a, 0.35f) || !PanContinuity::agrees(anchor, b, 0.35f) ||
        !PanContinuity::agrees(anchor, mean, 0.08f) ||
        (a.x - anchor.x) * (b.x - anchor.x) + (a.y - anchor.y) * (b.y - anchor.y) >= 0)
        return false;
    const float scale = 0.75f * std::min(0.5f, float(period) / 16667.0f);
    e.step = {mean.x * scale, mean.y * scale};
    return true;
}

inline bool resume_pair(const Sample &prior, const Estimate &e)
{
    const auto &p = prior.motion;
    if ((!prior.gap_fill && !prior.pair_recovery) || !e.accepted || !e.confident() ||
        e.normalized || e.inliers < 32 || e.inliers * 100 < e.useful * 70 ||
        PanContinuity::ticks(e.interval_us) != 0 || PanContinuity::ticks(p.interval_us) != 0)
        return false;
    const Shift mean{(p.forecast.x + p.measured.x) * 0.5f, (p.forecast.y + p.measured.y) * 0.5f};
    // Repeating a newly changed speed is insufficient. Require a return
    // to the mean across the two preceding real intervals.
    return PanContinuity::agrees(mean, e.measured, 0.08f);
}

inline Shift velocity60(Shift v, unsigned interval)
{
    const float scale = 16667.0f / float(interval);
    return {v.x * scale, v.y * scale};
}

// Two consecutive rejections can be a short redistribution of travel
// during a pan. Use only measured motion, never the last rendered shift.
inline bool consecutive_change(const Sample &prior, Estimate &e, uint64_t period)
{
    const auto &p = prior.motion;
    const auto supported = [](const Estimate &v)
    {
        return !v.accepted && std::string_view(v.state) == "change" && v.tested && v.scored &&
               !v.normalized && !v.clock_hold && v.inliers >= 32 && v.useful &&
               v.inliers * 4 >= v.useful * 3 && v.forecast_mae < 0.070f &&
               v.forecast_mae < v.hold_mae * 0.85f &&
               std::abs(PanContinuity::ticks(v.interval_us)) <= 1;
    };
    if ((!prior.gap_fill && !prior.pair_recovery) || prior.settling || !supported(p) ||
        !supported(e) || p.forecast_mae + e.forecast_mae >= 0.78f * (p.hold_mae + e.hold_mae))
        return false;

    // The older displacement was already rescaled by PanPredictor to
    // p.interval_us. Normalize both changes before comparing speeds.
    const auto a = velocity60(p.forecast, p.interval_us);
    const auto b = velocity60(p.measured, p.interval_us);
    const auto c = velocity60(e.measured, e.interval_us);
    const auto brackets = [](Shift center, Shift x, Shift y)
    {
        const Shift mean{(x.x + y.x) * 0.5f, (x.y + y.y) * 0.5f};
        return PanContinuity::agrees(center, x, 0.35f) && PanContinuity::agrees(center, y, 0.35f) &&
               !PanContinuity::agrees(center, x, 0.12f) &&
               !PanContinuity::agrees(center, y, 0.12f) &&
               PanContinuity::agrees(center, mean, 0.08f) &&
               (x.x - center.x) * (y.x - center.x) + (x.y - center.y) * (y.y - center.y) < 0;
    };
    // Either the last two steps average to the initial speed, or the
    // latest step confirms the mean of the preceding short and long steps.
    if (!brackets(a, b, c) && !brackets(c, a, b))
        return false;
    const auto slower = b.x * b.x + b.y * b.y < c.x * c.x + c.y * c.y ? b : c;
    const float scale = 0.75f * std::min(0.5f, float(period) / 16667.0f);
    e.step = {slower.x * scale, slower.y * scale};
    return true;
}

// Put the three real measurements on a common 60 FPS time base.
// The preceding forecast already scales the oldest displacement to
// the preceding source interval. Never use a rendered shift as evidence.
inline bool repeated_speed(const Sample &prior, Estimate &e, uint64_t period)
{
    const auto &p = prior.motion;
    const auto supported = [](const Estimate &v)
    {
        return v.tested && v.scored && !v.normalized && !v.clock_hold && v.useful &&
               v.inliers >= 32 && v.inliers * 100 >= v.useful * 70 && v.forecast_mae < 0.06f &&
               v.forecast_mae < v.hold_mae * 0.82f &&
               std::abs(PanContinuity::ticks(v.interval_us)) <= 1;
    };
    if (prior.settling || prior.cycle_resume || !supported(p) || !supported(e))
        return false;
    const auto a = velocity60(p.forecast, p.interval_us);
    const auto b = velocity60(p.measured, p.interval_us);
    const auto c = velocity60(e.measured, e.interval_us);
    const bool irregular =
        PanContinuity::ticks(p.interval_us) || PanContinuity::ticks(e.interval_us);
    if (e.accepted)
    {
        // Keep the r18 mean check when returning to an accepted estimate.
        const Shift mean{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        return (prior.cycle_draw || (irregular && (prior.pair_recovery || prior.gap_fill))) &&
               e.confident() && PanContinuity::agrees(mean, c, 0.08f);
    }
    if (prior.cycle_draw || prior.fresh_resume ||
        (!p.accepted && !prior.pair_recovery && !prior.gap_fill) ||
        std::string_view(e.state) != "change")
        return false;
    // Require a speed excursion in the same direction. A change of
    // timestamp alone is insufficient. Bound the ratio to at most 2:1.
    const auto speed = [](Shift v) { return v.x * v.x + v.y * v.y; };
    const auto compatible = [&](Shift x, Shift y)
    {
        return speed(x) > speed(y) ? PanContinuity::agrees(x, y, 0.50f)
                                   : PanContinuity::agrees(y, x, 0.50f);
    };
    const float turn = (a.x - b.x) * (c.x - b.x) + (a.y - b.y) * (c.y - b.y);
    if (turn <= 0 || !compatible(a, b) || !compatible(b, c) ||
        std::min({speed(a), speed(b), speed(c)}) < 0.81f)
        return false;
    // Either return to the earlier speed (A-B-A), or close a short/long
    // capture disturbance around the same speed after time normalization.
    const bool repeated = PanContinuity::agrees(a, c, 0.12f) && !PanContinuity::agrees(a, b, 0.12f);
    const Shift mean{(b.x + c.x) * 0.5f, (b.y + c.y) * 0.5f};
    const bool balanced = irregular && PanContinuity::agrees(a, b, 0.35f) &&
                          PanContinuity::agrees(a, c, 0.35f) &&
                          PanContinuity::agrees(a, mean, 0.08f) &&
                          (b.x - a.x) * (c.x - a.x) + (b.y - a.y) * (c.y - a.y) < 0;
    if (!repeated && !balanced)
        return false;
    // Cap the projection at the slower of the two most recent velocities.
    const auto slow = speed(b) < speed(c) ? b : c;
    const float scale = 0.75f * std::min(0.5f, float(period) / 16667.0f);
    e.step = {slow.x * scale, slow.y * scale};
    return true;
}

// Offline challenger. Fit a constant-acceleration trend over the last
// three measured velocities. High curvature favors the local mean instead
// of extrapolating the acceleration. No synthetic step enters this history.
inline bool trend_projection(const Sample &prior, Estimate &e, uint64_t period)
{
    const auto &p = prior.motion;
    const auto reliable = [](const Estimate &v)
    {
        return v.tested && v.scored && !v.normalized && !v.clock_hold && v.useful &&
               v.inliers >= 32 && v.inliers * 10 >= v.useful * 7 &&
               std::abs(PanContinuity::ticks(v.interval_us)) <= 1 && v.forecast_mae < 0.07f &&
               v.forecast_mae < 0.85f * v.hold_mae;
    };
    if (!reliable(p) || !reliable(e) || prior.settling || prior.trend_draw || prior.trend_resume ||
        (!p.accepted && !prior.gap_fill) ||
        (!e.accepted && std::string_view(e.state) != "change") || (e.accepted && !e.confident()))
        return false;
    const auto a = velocity60(p.forecast, p.interval_us);
    const auto b = velocity60(p.measured, p.interval_us);
    const auto c = velocity60(e.measured, e.interval_us);
    const Shift mean{(a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3};
    for (const auto v : {a, b, c})
        if (!PanContinuity::agrees(mean, v, 0.4f))
            return false;
    const auto norm = [](Shift v) { return v.x * v.x + v.y * v.y; };
    const Shift slope{(c.x - a.x) * 0.5f, (c.y - a.y) * 0.5f};
    const Shift residual{b.x - mean.x, b.y - mean.y};
    const float variance = norm(residual) / norm(mean);
    const float error = (p.forecast_mae + e.forecast_mae) / (p.hold_mae + e.hold_mae);
    const float uncertainty = variance + norm(slope) / norm(mean) + error * error * 0.25f;
    if (uncertainty > 0.28f)
        return false;
    const float gain = 1.0f / (1.0f + 16.0f * variance);
    const Shift estimate{mean.x + gain * 1.5f * slope.x, mean.y + gain * 1.5f * slope.y};
    const float scale = (1.0f - uncertainty) * std::min(0.5f, float(period) / 16667.0f);
    e.step = {estimate.x * scale, estimate.y * scale};
    return true;
}

struct NoAnalysis
{
    void operator()(uint64_t) const
    {
    }
};

// The worker is the only producer. Each call consumes exactly one real
// picture. A skipped opportunity is never retried, even when the host stalls.
template <typename Clock, typename Poll, typename Idle, typename Draw, typename Finish = NoAnalysis,
          typename SpatialReady = bool>
void measure(Sample &s, Mode mode, unsigned selected_x100, unsigned poll_us, Clock now, Poll poll,
             Idle idle, Draw draw, Cadence &cadence, Finish finish = {},
             const Sample *prior = nullptr, SlotClock *slots = nullptr, bool reconnect = true,
             bool fit_motion = true, bool adaptive = true, bool recover = true, bool fresh = true,
             bool sustain = true, bool tighten = true, bool pairs = true, bool cycles = true,
             bool changes = true, bool trend = false,
             [[maybe_unused]] SpatialReady spatial_ready = false)
{
    auto previous = cadence;
    cadence = {};
    const uint64_t period_us = display_period(selected_x100);
    bool interrupted = false;
    const auto observe = [&](Flip &flip)
    {
        flip.after_us = flip.submit_us;
        for (;;)
        {
            const auto before = now();
            const auto output = poll();
            const auto after = now();
            // A refused asynchronous flip breaks requested-to-shown numbering.
            if (!output.available || output.failed || output.shown > flip.argument)
            {
                if (slots)
                    slots->reset_counter();
                return false;
            }
            if (tighten && slots && mode == Mode::Predict)
                slots->sample_counter(output, after, before);
            flip.observe(output, before, after, period_us);
            if (flip.by_us)
                return true;
            if (after >= flip.submit_us + 2 * period_us)
                return false;
            const auto delay = slots && &flip == &s.real && high_refresh(mode)
                                   ? slots->poll_delay(after, poll_us, s)
                                   : poll_us;
            if (!idle(delay))
            {
                interrupted = true;
                return false;
            }
        }
    };
    const bool observed = observe(s.real);
    const bool verified =
        observed && matches(mode, selected_x100) && matches(mode, s.measured_x100) && s.real.vblank;
    if (slots)
    {
        if (prior && (int64_t(s.frame) != int64_t(prior->frame) + 1 ||
                      (s.real.vblank && s.real.vblank < prior->reserved_real)))
            *slots = {};
        if (verified && high_refresh(mode))
            slots->observe(s.real, selected_x100);
        else
            *slots = {};
        if (s.partial || slots->counter != s.real.vblank || slots->upper < slots->earliest)
            slots->reset_counter();
        s.phase_locked = slots->locked();
        s.phase_width_us = slots->latest - slots->earliest;
        if (verified && high_refresh(mode))
        {
            auto &stream = slots->stream;
            stream.learn(s, period_us);
            s.edge_samples = stream.count;
            s.edge_hits = stream.hits;
            s.edge_risk = stream.risk();
            if (stream.count >= 8)
                s.forecast_submit_us = stream.forecast;
        }
        if (!s.phase_locked || s.partial)
            slots->cutoff = {};
        else if (prior && !prior->partial)
        {
            const auto &last = prior->redraw.argument ? prior->redraw : prior->real;
            const bool free_edge = last.vblank && last.vblank + 1 < s.real.vblank &&
                                   last.argument + 1 == s.real.argument;
            auto &cutoff = slots->cutoff;
            cutoff.observe(s.real.submit_us, slots->earliest, slots->latest,
                           std::max(period_us, display_period(s.measured_x100)), free_edge);
            s.calibrated = cutoff.ready();
            s.caught_lead_us = cutoff.caught() < 1000 ? cutoff.caught() : 0;
            s.missed_lead_us = cutoff.missed();
            s.margin_us = cutoff.margin();
        }
    }
    // The polls above may have confirmed the interrupted draw by its exact
    // argument. Only trust a contiguous real / prediction / real sequence.
    if (observed && mode == Mode::Predict && prior && prior->pending_streak &&
        int64_t(s.frame) == int64_t(prior->frame) + 1 && prior->real.vblank &&
        prior->redraw.vblank == prior->real.vblank + 1 &&
        s.real.vblank == prior->redraw.vblank + 1 && s.real.argument == prior->redraw.argument + 1)
    {
        previous.streak = prior->pending_streak;
        s.recovered = true;
    }
    if (!observed)
        s.decision = "unobserved";
    else if (!verified)
        s.decision = "unverified";
    else if (mode == Mode::Redraw || estimates_motion(mode))
    {
        // FIFO + V-Sync targets the very next vblank once this picture is shown.
        // Bound it from the LAST not-shown poll, even if this thread woke late.
        // Also leave room for a real frame that arrives before that vblank.
        const auto measured_period_us = display_period(s.measured_x100);
        const auto shortest = std::min(period_us, measured_period_us);
        // Even when a short rate sample rounds up to 120, a 119.88 Hz
        // display can still reach the candidate a few microseconds later.
        const auto longest = std::max({period_us, measured_period_us, display_period(11988) + 1});
        s.deadline_us = std::min(s.real.after_us + shortest, s.arrival_us + 1000000 / 60);
        constexpr uint64_t reserve_us = 2500; // 2 ms draw budget plus 0.5 ms submit margin
        if (estimates_motion(mode))
            finish(s.deadline_us - reserve_us);
        // Finishing the GPU work in time is only half the constraint. A FIFO
        // redraw also owns a refresh. If the real picture barely missed a
        // vblank, the next real picture may be able to land one refresh later.
        // At 119-121 Hz the fixed 60 FPS pacer allows 98% of two refreshes
        // (at least 16.19 ms). Mirror FramePacing::target's integer floor. Use
        // the LATEST possible flip here, and the earliest for the GPU budget.
        const auto exclusive_us = period_us * 2 * 98 / 100;
        const bool regular = s.interval_us >= 12500 && s.interval_us <= 20834;
        const auto floor = s.real.submit_us + exclusive_us;
        const auto candidate = s.real.vblank + 1;
        const bool contested = s.real.by_us + longest >= floor;
        const auto first = s.phase_locked ? slots->first_possible(floor, longest) : 0;
        const bool adjacent = prior && prior->real.vblank && !prior->partial &&
                              int64_t(s.frame) == int64_t(prior->frame) + 1;
        s.late_real = adjacent && s.real.vblank == prior->real.vblank + 3;
        // A late real picture can leave a hole in the nominal two-slot
        // cadence. Reclaim it only if the next real submission cannot catch
        // that refresh, including phase uncertainty. Never retry a missed
        // draw, extrapolate twice, or wait for the next arrival.
        const bool strong = s.phase_locked && regular && !s.partial && estimates_motion(mode) &&
                            s.motion.accepted && s.motion.confident();
        // A forecast may remove discretionary padding only after the entire
        // phase bracket, the longer refresh period and drift allowance are
        // behind the mandatory real-frame floor. Never bet a FIFO slot on
        // a future arrival. An early real can still use every reachable edge.
        const auto edge_limit = s.phase_locked ? slots->latest + longest + 4 : 0;
        s.forecast_spare = s.phase_locked && s.forecast_submit_us > edge_limit + 32;
        s.forecast_release = contested && strong && adjacent && s.edge_risk && first == candidate &&
                             s.forecast_spare && floor > edge_limit;
        // Continue a confirmed run when only discretionary padding overlaps
        // the reservation. Keep the full clock bracket and drift allowance.
        // A previous draw must have landed exactly between the two reals.
        s.run_release = adaptive && contested && !s.forecast_release && strong && adjacent &&
                        first == candidate && floor > edge_limit && s.phase_width_us <= 100 &&
                        previous.streak >= 2 && prior->phase_locked && !prior->spatial_draw &&
                        prior->motion.confident() &&
                        prior->redraw.vblank == prior->real.vblank + 1 &&
                        s.real.vblank == prior->redraw.vblank + 1 &&
                        s.real.argument == prior->redraw.argument + 1;
        const bool reclaim = contested && strong && adjacent &&
                             (first > candidate || s.forecast_release || s.run_release);
        // Preserve the current motion decision. Discard discretionary
        // padding only when the next real submission cannot reach the
        // candidate refresh, including clock uncertainty and drift.
        const bool confirmed = sustain && estimates_motion(mode) && s.phase_locked && regular &&
                               !s.partial && adjacent && prior->phase_locked &&
                               previous.streak >= 2 && prior->motion.accepted &&
                               !prior->spatial_draw && prior->redraw.argument &&
                               prior->redraw.vblank == prior->real.vblank + 1 &&
                               s.real.vblank == prior->redraw.vblank + 1 &&
                               s.real.argument == prior->redraw.argument + 1;
        const bool safe_run = confirmed && contested && !reclaim && s.motion.accepted &&
                              !previous.rhythm.settling && floor > edge_limit;
        // Only continue an exact real / projection / real sequence. The
        // next edge must be strictly behind the pacer floor even with
        // zero latch lead, the longer period and the full drift guard.
        if (tighten && mode == Mode::Predict && confirmed && contested && !reclaim && !safe_run &&
            s.motion.accepted && !previous.rhythm.settling && slots->counter == s.real.vblank &&
            slots->upper >= slots->earliest && slots->upper < slots->latest)
        {
            const auto limit = slots->upper + longest + 4;
            if (floor > limit)
            {
                s.bound_release = true;
                s.bound_slack_us = unsigned(floor - limit);
            }
        }
        s.released = reclaim || safe_run || s.bound_release;
        const bool blocked = contested && !s.released;
        s.reserved_real = blocked ? candidate : candidate + 1;
        if (!blocked)
            s.planned_extra = candidate;
        const bool bridge = strong && adjacent && prior->motion.accepted &&
                            prior->motion.confident() &&
                            ((prior->protected_slot && s.real.vblank == prior->real.vblank + 1) ||
                             (s.late_real && previous.streak == 1));
        // Keep validating motion on every protected refresh. Consecutive
        // trusted real pairs count toward stabilization even without a draw.
        // No old vector is carried over. Any veto breaks this chain.
        const bool consecutive = strong && adjacent && prior->phase_locked &&
                                 prior->motion.accepted && prior->motion.confident() &&
                                 s.real.vblank > prior->real.vblank &&
                                 s.real.vblank <= prior->real.vblank + 3;
        const bool grace = regular && (previous.timing_hold == 1 ||
                                       (previous.timing_hold == 2 && s.motion.confident()));
        const bool continuity = !grace && !bridge && consecutive && prior->protected_run >= 2;
        // A single protected opportunity between independent strong real
        // estimates can resume immediately, even if the prior lock was
        // still warming up. Never reuse a vector across a cut or input veto.
        const bool resume_edge = !blocked && !grace && !continuity && !bridge && strong &&
                                 adjacent && s.edge_risk && prior->protected_slot &&
                                 prior->motion.accepted && prior->motion.confident() &&
                                 prior->interval_us >= 12500 && prior->interval_us <= 20834 &&
                                 s.real.vblank == prior->real.vblank + 2;
        // Fit only in an uncontested slot after all timing checks. A fit
        // cannot relax the real reservation or manufacture a stronger lock.
        PanContinuity pending{};
        if (fit_motion && reconnect && adjacent && s.phase_locked && regular && !s.partial &&
            estimates_motion(mode) && !contested && !s.motion.accepted &&
            s.real.vblank == prior->real.vblank + 2 && prior->phase_locked)
        {
            pending = previous.pan.hold(prior->motion, s.motion, previous.streak);
            if (pending.misses)
                s.fit_span = previous.pan.fit(prior->motion, s.motion, previous.streak, period_us);
        }
        const bool track = adaptive && estimates_motion(mode) && adjacent && regular &&
                           !s.partial && s.phase_locked && prior->phase_locked &&
                           s.real.vblank == prior->real.vblank + 2;
        if (track && !contested && !s.fit_span)
        {
            if (previous.streak >= 3 && previous.rhythm.balanced(*prior, s, period_us))
                s.fit_span = 3;
            s.steady_return = previous.rhythm.returns(prior->motion, s.motion);
        }
        PredictionRhythm rhythm{};
        if (track && !blocked)
        {
            rhythm = previous.rhythm;
            rhythm.observe(s.motion);
            s.steady_return |= previous.rhythm.settling && !rhythm.settling && strong;
        }
        const bool pan_resume =
            s.fit_span != 0 || s.steady_return ||
            (reconnect && strong && adjacent && !blocked && !bridge && !grace && !continuity &&
             !resume_edge && s.real.vblank == prior->real.vblank + 2 &&
             (previous.pan.resumes(s.motion) ||
              (previous.streak == 1 && consecutive &&
               PanContinuity::ticks(prior->motion.interval_us) == 0 &&
               PanContinuity::ticks(s.motion.interval_us) == 0 &&
               PanContinuity::agrees(prior->motion.measured, s.motion.measured, 0.15f))));
        const bool timing_resume = grace || continuity || resume_edge;
        const bool stabilizing = estimates_motion(mode) && previous.streak < 2 && !timing_resume &&
                                 !bridge && !pan_resume &&
                                 !(previous.recovering && s.motion.filtered);
        // Only shorten stabilization when the next submission is forecast
        // within the last 750 us before its nominal refresh or later.
        // This does not move either deadline or release a contested slot.
        const bool resume = fresh && stabilizing && track && strong && !contested &&
                            !rhythm.settling && !previous.rhythm.settling && s.forecast_submit_us &&
                            s.forecast_submit_us + 750 >= slots->latest + 2 * period_us &&
                            fresh_motion(*prior, s.motion);
        const bool shown =
            track && (mode == Mode::Shadow ? std::string_view(prior->decision) == "shadow"
                                           : !prior->spatial_draw && prior->redraw.argument &&
                                                 prior->redraw.vblank == prior->real.vblank + 1 &&
                                                 s.real.argument == prior->redraw.argument + 1);
        // A recovery draw never advances the estimator or streak. Recheck
        // the live vetoes immediately before using the same draw budget.
        const auto draw_recovery = [&](bool &reason)
        {
            if (!idle(0) || input_veto(now()) || now() + reserve_us >= s.deadline_us)
                return;
            // The renderer must see the projection eligibility during
            // submission. Count it in the trace only if actually submitted.
            reason = true;
            if (mode == Mode::Shadow)
            {
                s.decision = "shadow";
                return;
            }
            s.decision = draw(s, s.deadline_us - reserve_us);
            if (!s.redraw.argument)
                reason = false;
            else
                observe(s.redraw);
        };
        const bool fallback = reclaim || (bridge && previous.streak < 2 && !timing_resume);
        const unsigned next =
            previous.recovering || timing_resume || fallback || pan_resume || resume ? 2 : 3;
        if (!idle(0))
            s.decision = "superseded";
        else if (estimates_motion(mode) && input_veto(now()))
            s.decision = "input";
        else if (const bool late = now() + reserve_us >= s.deadline_us;
                 late || selected_x100 < 11900 || selected_x100 > 12100 || blocked)
        {
            s.decision = late ? "late" : "real-slot";
            s.protected_slot = !late && blocked;
            if (s.protected_slot && strong && adjacent)
                s.protected_run =
                    consecutive
                        ? std::min(255u, std::max(prior->protected_run, previous.streak) + 1)
                        : 1;
            // Keep one trusted timing miss distinct from a loss of motion.
            // Two protected slots often occur together near a refresh edge.
            // Extend grace only on strong motion evidence, never on lateness.
            const bool extend = previous.timing_hold == 1 && !late && s.motion.confident();
            if (estimates_motion(mode) && !s.fit_span && (previous.streak >= 3 || extend) &&
                s.motion.accepted && selected_x100 >= 11900 && selected_x100 <= 12100 && regular)
            {
                cadence.timing_hold = extend ? 2 : 1;
                s.jitter_hold = true;
            }
        }
        else if (rhythm.settling && s.motion.accepted && !strong)
        {
            cadence.rhythm = rhythm;
            s.settling = true;
            s.decision = "settling";
        }
        else if (estimates_motion(mode) && !s.motion.accepted)
        {
            cadence.rhythm = rhythm;
            if (reconnect && adjacent && s.phase_locked && regular && !s.partial &&
                s.real.vblank == prior->real.vblank + 2)
                cadence.pan = previous.pan.hold(prior->motion, s.motion, previous.streak);
            if (s.motion.clock_hold && previous.streak >= 3 && regular)
            {
                cadence.timing_hold = 1;
                s.jitter_hold = true;
                s.decision = "clock-hold";
            }
            else if (s.motion.recoverable && previous.streak >= 3)
            {
                cadence.recovering = true;
                s.decision = "soft-hold";
            }
            else
                s.decision = "hold";
            const bool extend =
                confirmed || (sustain && previous.streak >= 2 && mode == Mode::Shadow);
            if (recover && track && !contested && !rhythm.settling && !s.motion.clock_hold &&
                prior->interval_us >= 12500 && prior->interval_us <= 20834)
            {
                if (gap_projection(s, *prior, period_us, extend))
                {
                    draw_recovery(s.gap_fill);
                    s.sustained = s.gap_fill && (s.real.by_us - s.real.submit_us > period_us / 2 ||
                                                 !PanContinuity::agrees(prior->motion.measured,
                                                                        s.motion.measured, 0.40f));
                }
                else if (pairs && shown && close_pair(*prior, s.motion, period_us))
                    draw_recovery(s.pair_recovery);
                else if (cycles && shown && !previous.rhythm.settling &&
                         repeated_speed(*prior, s.motion, period_us))
                    draw_recovery(s.cycle_draw);
                else if (changes && shown && !previous.rhythm.settling &&
                         std::string_view(s.decision) == "hold" &&
                         consecutive_change(*prior, s.motion, period_us))
                    draw_recovery(s.change_recovery);
                else if (trend && shown && !previous.rhythm.settling &&
                         trend_projection(*prior, s.motion, period_us))
                    draw_recovery(s.trend_draw);
                // A completed local field may fill this spare slot only.
                // Keep the opportunity for one asynchronous completion.
                // Never wait or reuse a local result as global pan evidence.
                else if (!previous.rhythm.settling && !s.motion.normalized &&
                         std::abs(PanContinuity::ticks(s.motion.interval_us)) <= 1 &&
                         (std::string_view(s.motion.state) == "local" ||
                          std::string_view(s.motion.state) == "ambiguous"))
                {
                    s.spatial_opportunity = true;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
                    const bool continuing =
                        prior->spatial_draw &&
                        (mode == Mode::Shadow
                             ? std::string_view(prior->decision) == "shadow"
                             : prior->redraw.argument &&
                                   prior->redraw.vblank == prior->real.vblank + 1 &&
                                   s.real.argument == prior->redraw.argument + 1);
                    if (s.motion.regions.admitted(continuing))
#else
                    if (spatial_ready)
#endif
                        draw_recovery(s.spatial_draw);
                }
            }
        }
        else if (stabilizing && !resume)
        {
            cadence.streak = previous.streak + 1;
            cadence.rhythm = rhythm;
            s.decision = "stabilizing";
            // A fresh accepted measurement after a damped draw can
            // confirm the two-picture average.
            // Preserve normal stabilization history even on success.
            if (shown && !contested && strong && !rhythm.settling && !previous.rhythm.settling)
            {
                if (pairs && resume_pair(*prior, s.motion))
                    draw_recovery(s.pair_resume);
                else if (cycles && repeated_speed(*prior, s.motion, period_us))
                    draw_recovery(s.cycle_resume);
                else if (trend && trend_projection(*prior, s.motion, period_us))
                    draw_recovery(s.trend_resume);
            }
        }
        else if (mode == Mode::Shadow)
        {
            s.fresh_resume = resume;
            s.sustained = safe_run;
            cadence.rhythm = rhythm;
            if (s.fit_span == 1)
                cadence.pan = pending;
            s.pan_resume = pan_resume;
            s.fallback = fallback;
            cadence.streak = next;
            s.timing_resumed = timing_resume;
            s.continuity = continuity;
            s.fast_resume = resume_edge;
            s.decision = "shadow";
        }
        else
        {
            s.decision = draw(s, s.deadline_us - reserve_us);
            if (s.redraw.argument)
            {
                s.fresh_resume = resume;
                s.sustained = safe_run;
                s.pan_resume = pan_resume;
                s.fallback = fallback;
                s.timing_resumed = timing_resume;
                s.continuity = continuity;
                s.fast_resume = resume_edge;
                const bool seen = observe(s.redraw);
                if (seen && s.redraw.vblank == s.real.vblank + 1 && estimates_motion(mode))
                {
                    cadence.streak = next;
                    cadence.rhythm = rhythm;
                    if (s.fit_span == 1)
                        cadence.pan = pending;
                }
                else if (interrupted && mode == Mode::Predict && s.end_us < s.deadline_us &&
                         s.end_us - s.start_us <= 2000)
                    s.pending_streak = next;
            }
        }
    }
    if (estimates_motion(mode) && !s.deadline_us)
        finish(0);
}

// Keep separate files for all runs. No per-picture file I/O, including
// when the ring fills. Allocation failure leaves ordinary playback intact.
class Trace
{
  public:
    Trace(Mode mode, unsigned refresh, unsigned width, unsigned height, unsigned out_width,
          unsigned out_height, bool hdr, bool chroma444, const char *source = "pyrowave",
          bool ten_bit = false)
        : mode_(mode), selected_x100_(refresh), source_(source)
    {
        if (mode == Mode::Off)
            return;
        samples_.reset(new (std::nothrow) Sample[capacity + tail]);
        if (!samples_)
        {
            log_line("Framegen probe disabled: trace allocation failed");
            return;
        }
        snprintf(metadata_, sizeof(metadata_),
                 "mode=%s,selected_x100=%u,source=%ux%u,output=%ux%u,hdr=%u,chroma444=%u,codec=%s,"
                 "bit_depth=%u",
                 name(mode), refresh, width, height, out_width, out_height, unsigned(hdr),
                 unsigned(chroma444), source_, (hdr || ten_bit) ? 10u : 8u);
#if PROSPEROLIGHT_LSFG
        if (mode == Mode::Lsfg)
        {
            const auto length = std::strlen(metadata_);
            snprintf(metadata_ + length, sizeof(metadata_) - length, ",flow_percent=%u",
                     flow_percent);
        }
#endif
        log_line("Framegen probe: %s", metadata_);
    }
    bool enabled() const
    {
        return samples_ != nullptr;
    }
    // An early real arrival may cancel collection. Recover timing only after
    // that real frame's fence, before reusing the analysis timestamps.
    template <typename GPU, typename Clock> void recover_analysis(GPU &gpu, Clock now)
    {
        if (!total_)
            return;
        auto &e = samples_[index(total_ - 1)].motion;
        if (e.submit_us && !e.observed_us && gpu.collect(e))
        {
            e.observed_us = now();
            analysis_gpu_ += e.history_us + e.search_us;
        }
    }
    // An LSFG midpoint may already be visible before we append this
    // picture's sample. Count only extras actually reached by this poll.
    uint64_t real_flips(const PresentationStats &output, uint64_t midpoint = 0) const
    {
        const uint64_t repeats = draws_ - (output.shown < last_draw_ && draws_ ? 1u : 0u) +
                                 unsigned(midpoint > last_draw_ && output.shown >= midpoint);
        return output.flip_count - std::min(output.flip_count, repeats);
    }
    // A new source frame can interrupt observation just before a flip. Reuse
    // the next picture's polls to recover that exact argument without making
    // decode wait. Never infer a missing timestamp from a later flip.
    void observe_previous(const PresentationStats &output, uint64_t before, uint64_t after)
    {
        if (!total_)
            return;
        auto &s = samples_[index(total_ - 1)];
        auto &flip = s.redraw.argument > s.real.argument ? s.redraw : s.real;
        if (flip.by_us)
            return;
        flip.observe(output, before, after, display_period(selected_x100_));
#if PROSPEROLIGHT_LSFG
        if (mode_ == Mode::Lsfg)
            return; // A recovered real flip does not change why LSFG yielded.
#endif
        if (flip.by_us && !s.redraw.argument)
            s.decision = "deferred";
    }
    const Sample *latest() const
    {
        return total_ ? &samples_[index(total_ - 1)] : nullptr;
    }
    Sample *current()
    {
        return total_ ? &samples_[index(total_ - 1)] : nullptr;
    }
    void append(const Sample &sample)
    {
        samples_[index(total_++)] = sample;
        submit_sum_ += sample.real.submit_us - sample.arrival_us;
        analysis_gpu_ += sample.motion.history_us + sample.motion.search_us;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        // Match the scheduler and CSV. A regional decision can be eligible
        // without a global pan, and a pan can lose its slot at the last check.
        eligible_ += unsigned(std::string_view(sample.decision) == "shadow");
#else
        eligible_ += unsigned(sample.projects());
#endif
        note_draw(sample);
    }
    void note_draw(const Sample &sample)
    {
        if (sample.redraw.argument)
        {
            ++draws_;
            last_draw_ = sample.redraw.argument;
            gpu_us_ += sample.redraw.gpu_us;
        }
    }
    void describe(char (&text)[96], double seconds, unsigned measured_x100)
    {
        const size_t count = total_ - previous_total_;
        const size_t draws = draws_ - previous_draws_;
        char detail[56]{};
        if (!matches(mode_, measured_x100) || !matches(mode_, selected_x100_))
            snprintf(detail, sizeof(detail), " | refresh unverified");
        else if (estimates_motion(mode_))
        {
            const double extra = double(analysis_gpu_ + gpu_us_ - previous_gpu_);
            snprintf(detail, sizeof(detail), " %.1f/s | extra %.2f ms",
                     (mode_ == Mode::Shadow ? eligible_ : draws) / seconds,
                     count ? extra / count / 1000.0 : 0.0);
        }
#if PROSPEROLIGHT_LSFG
        else if (mode_ == Mode::Lsfg && latest() &&
                 std::strcmp(latest()->decision, "hold-feedback") == 0)
            snprintf(detail, sizeof(detail), " | Hold (display feedback)");
#endif
        else if (draws)
            snprintf(detail, sizeof(detail), " %.1f/s | GPU %.2f ms", draws / seconds,
                     double(gpu_us_ - previous_gpu_) / draws / 1000.0);
        else if (mode_ == Mode::Redraw)
            snprintf(detail, sizeof(detail), " 0/s");
        snprintf(text, sizeof(text), "%s%s | arrival to submit %.2f ms", name(mode_), detail,
                 count ? double(submit_sum_) / count / 1000.0 : 0.0);
        previous_total_ = total_;
        previous_draws_ = draws_;
        previous_gpu_ = gpu_us_;
        analysis_gpu_ = eligible_ = 0;
        submit_sum_ = 0;
    }
    ~Trace()
    {
        if (!enabled() || !total_ || !prosperolight_logs_enabled())
            return;
        log_line("Framegen probe %s: real=%zu redraw=%zu redraw_gpu_mean_us=%.1f", name(mode_),
                 total_, draws_, draws_ ? double(gpu_us_) / draws_ : 0.0);
        write_window("probe", 0, std::min(total_, capacity));
        write_window("tail", std::max(capacity, total_ - std::min(total_, tail)), total_);
    }

  private:
    static constexpr size_t capacity = 16384, tail = 4096;
    static constexpr size_t index(size_t i)
    {
        return i < capacity ? i : capacity + (i - capacity) % tail;
    }
    void write_window(const char *window, size_t first, size_t end) const
    {
        char path[192], temp[200];
        snprintf(path, sizeof(path), "%s/%s-%s-%s.csv", storage::paths().performance, source_,
                 window, name(mode_));
        if (first >= end)
        {
            remove(path);
            return;
        }
        snprintf(temp, sizeof(temp), "%s.tmp", path);
        FILE *f = fopen(temp, "w");
        if (!f)
        {
            log_line("Framegen probe: cannot open %s", temp);
            return;
        }
        bool ok =
            fprintf(f,
                    "# %s,omitted=%zu,offset=%zu,total=%zu\n"
                    "frame,arrival_us,dequeue_us,ready_us,measured_x100,decision,"
                    "real_arg,real_submit_us,real_gpu_us,real_render_us,real_after_us,"
                    "real_by_us,real_vblank,redraw_start_us,redraw_end_us,deadline_us,"
                    "redraw_arg,redraw_submit_us,redraw_gpu_us,redraw_render_us,"
                    "redraw_after_us,redraw_by_us,redraw_vblank,"
                    "pts_us,partial,motion,interval_us,analysis_start_us,analysis_submit_us,"
                    "analysis_observed_us,history_gpu_us,search_gpu_us,fit_us,useful,inliers,"
                    "dx_milli,dy_milli,step_x_milli,step_y_milli,tested,hold_ppm,forecast_ppm,"
                    "filtered,adaptive,recoverable,receive_us,enqueue_us,callback_us,host_us,"
                    "decode_us,arrival_interval_us,jitter_us,source_cap_us,target_us,"
                    "pending_flip,recovered_flip,jitter_hold,phase_trim,normalized_pts,"
                    "clock_confirmed,timing_resumed,planned_real,planned_extra,reserved_real,"
                    "phase_width_us,phase_locked,late_real,fallback,caught_lead_us,missed_lead_us,"
                    "margin_us,calibrated,released,protected_run,continuity,forecast_submit_us,"
                    "edge_samples,edge_hits,fine_polls,edge_risk,forecast_spare,forecast_release,"
                    "fast_resume,pan_resume,fit_span,steady_return,settling,run_release,gap_fill,"
                    "fresh_resume,sustained,bound_release,bound_slack_us,pair_recovery,pair_resume,"
                    "cycle_draw,cycle_resume,change_recovery"
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
                    ",regional_cells,regional_opportunity,regional_draw,decoded_us,unpack_gpu_us"
#endif
                    ",entered_us,copied_us,before_acquire_us,acquire_us,record_us,"
                    "submit_cost_us,fence_us,payload_bytes,reused_snapshot,reused_decode"
                    ",packet_tail_us,prefix_last_us,prefix_batches,prefix_bytes,prefix_applied"
#if PROSPEROLIGHT_LSFG
                    ",lsfg_bridged,lsfg_drain,lsfg_recovered_real,lsfg_tiles"
#endif
                    "\n",
                    metadata_, total_ - (end - first), first, total_) > 0;
        const auto write_flip = [f](const Flip &v)
        {
            return fprintf(f,
                           ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
                           ",%" PRIu64,
                           v.argument, v.submit_us, v.gpu_us, v.render_us, v.after_us, v.by_us,
                           v.vblank) > 0;
        };
        for (size_t i = first; ok && i < end; ++i)
        {
            const Sample &s = samples_[index(i)];
            const auto &e = s.motion;
            const auto milli = [](float v) { return int(std::round(v * 1000)); };
            ok = fprintf(f, "%d,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u,%s", s.frame, s.arrival_us,
                         s.dequeue_us, s.ready_us, s.measured_x100, s.decision) > 0 &&
                 write_flip(s.real) &&
                 fprintf(f, ",%" PRIu64 ",%" PRIu64 ",%" PRIu64, s.start_us, s.end_us,
                         s.deadline_us) > 0 &&
                 write_flip(s.redraw) &&
                 fprintf(
                     f,
                     ",%" PRIu64 ",%u,%s,%u,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
                     ",%" PRIu64 ",%" PRIu64 ",%u,%u,%d,%d,%d,%d,%u,%d,%d,%u,%u,%u"
                     ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
                     ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u,%u,%u,%u,%u,%u,%u"
                     ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u,%u,%u"
                     ",%u,%u,%u,%u,%u,%u,%u,%" PRIu64
                     ",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
                     s.pts_us, unsigned(s.partial), e.state, e.interval_us, e.start_us, e.submit_us,
                     e.observed_us, e.history_us, e.search_us, e.fit_us, e.useful, e.inliers,
                     milli(e.measured.x), milli(e.measured.y), milli(e.step.x), milli(e.step.y),
                     unsigned(e.tested && e.scored), int(std::round(e.hold_mae * 1000000)),
                     int(std::round(e.forecast_mae * 1000000)), unsigned(e.filtered),
                     unsigned(e.adaptive), unsigned(e.recoverable), s.receive_us, s.enqueue_us,
                     s.callback_us, s.host_us, s.decode_us, s.interval_us, s.jitter_us, s.cap_us,
                     s.target_us, unsigned(s.pending_streak != 0), unsigned(s.recovered),
                     unsigned(s.jitter_hold), unsigned(s.phase_trim), unsigned(e.normalized),
                     unsigned(e.clock_confirmed), unsigned(s.timing_resumed), s.planned_real,
                     s.planned_extra, s.reserved_real, s.phase_width_us, unsigned(s.phase_locked),
                     unsigned(s.late_real), unsigned(s.fallback), s.caught_lead_us,
                     s.missed_lead_us, s.margin_us, unsigned(s.calibrated), unsigned(s.released),
                     s.protected_run, unsigned(s.continuity), s.forecast_submit_us, s.edge_samples,
                     s.edge_hits, s.fine_polls, unsigned(s.edge_risk), unsigned(s.forecast_spare),
                     unsigned(s.forecast_release), unsigned(s.fast_resume), unsigned(s.pan_resume),
                     s.fit_span, unsigned(s.steady_return), unsigned(s.settling),
                     unsigned(s.run_release), unsigned(s.gap_fill), unsigned(s.fresh_resume),
                     unsigned(s.sustained), unsigned(s.bound_release), s.bound_slack_us,
                     unsigned(s.pair_recovery), unsigned(s.pair_resume), unsigned(s.cycle_draw),
                     unsigned(s.cycle_resume), unsigned(s.change_recovery)) > 0;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            ok = ok && fprintf(f, ",%u,%u,%u,%" PRIu64 ",%" PRIu64, s.motion.regions.cells,
                               unsigned(s.spatial_opportunity),
                               unsigned(s.spatial_draw && s.redraw.argument != 0), s.decoded_us,
                               s.unpack_gpu_us) > 0;
#endif
            ok = ok && fprintf(f,
                               ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
                               ",%" PRIu64 ",%" PRIu64 ",%u,%u,%u",
                               s.entered_us, s.copied_us, s.before_acquire_us, s.acquire_us,
                               s.record_us, s.submit_cost_us, s.fence_us, s.payload_bytes,
                               unsigned(s.reused_snapshot), unsigned(s.reused_decode)) > 0;
            ok = ok &&
                 fprintf(f, ",%" PRIu64 ",%" PRIu64 ",%u,%u,%u", s.packet_tail_us, s.prefix_last_us,
                         s.prefix_batches, s.prefix_bytes, unsigned(s.prefix_applied)) > 0;
#if PROSPEROLIGHT_LSFG
            ok = ok && fprintf(f, ",%u,%u,%u,%d", unsigned(s.lsfg_bridged), unsigned(s.lsfg_drain),
                               unsigned(s.lsfg_polled), s.lsfg_tiles) > 0;
#endif
            ok = ok && fputc('\n', f) != EOF;
        }
        ok = !fclose(f) && ok;
        // Keep three starts per codec and generation mode. Only rotate
        // complete opening windows at shutdown, never from the hot path.
        bool archive = mode_ == Mode::Predict;
#if PROSPEROLIGHT_LSFG
        archive |= mode_ == Mode::Lsfg || mode_ == Mode::Hold;
#endif
        char previous[208]{};
        bool rotated = false;
        if (ok && first == 0 && archive)
        {
            char older[208];
            snprintf(previous, sizeof(previous), "%s/%s-previous-%s.csv",
                     storage::paths().performance, source_, name(mode_));
            snprintf(older, sizeof(older), "%s/%s-older-%s.csv", storage::paths().performance,
                     source_, name(mode_));
            if (rename(previous, older) && errno != ENOENT)
                log_line("Framegen probe: could not rotate %s", previous);
            rotated = rename(path, previous) == 0;
            if (!rotated && errno != ENOENT)
                log_line("Framegen probe: could not archive %s", path);
        }
        if (!ok || rename(temp, path))
        {
            if (rotated && rename(previous, path))
                log_line("Framegen probe: last valid trace remains at %s", previous);
            remove(temp);
            log_line("Framegen probe: export failed for %s", path);
        }
    }

    Mode mode_;
    unsigned selected_x100_;
    const char *source_;
    char metadata_[160]{};
    std::unique_ptr<Sample[]> samples_;
    size_t total_{}, draws_{};
    uint64_t gpu_us_{}, last_draw_{};
    size_t previous_total_{}, previous_draws_{};
    uint64_t previous_gpu_{}, submit_sum_{};
    uint64_t analysis_gpu_{}, eligible_{};
};
} // namespace prosperolight::pyrowave::probe
