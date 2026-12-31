/*
 * ps5-native-app-boilerplate / ProsperoLight - Bounded source-clock
 * presentation timing. Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include "ps5_vrr_timeline.hpp"
#include "ps5_pacing_feedback.hpp"

namespace moonlight
{
// RTP is a relative 90 kHz source clock; never subtract it from local time.
// Validate forward movement and unwrap rollover before estimating cadence.
class SourceTimestamp
{
  public:
    uint64_t update(uint32_t rtp, uint64_t fallback_us)
    {
        if (!initialized_)
        {
            initialized_ = true;
            last_ = rtp;
            ticks_ = rtp;
            return rtp ? ticks_ * 1000000 / 90000 : fallback_us;
        }
        const uint32_t delta = rtp - last_;
        last_ = rtp;
        if (delta && delta < 900000)
        {
            ticks_ += delta;
            return ticks_ * 1000000 / 90000;
        }
        if (!delta)
            return fallback_us;
        ticks_ = rtp;
        return fallback_us;
    }

  private:
    uint64_t ticks_{};
    uint32_t last_{};
    bool initialized_{};
};

// A target is a submission deadline. GPU completion and physical display
// completion remain distinct measurements owned by the presentation backend.
class FramePacing
{
  public:
    struct Stats
    {
        uint64_t misses{}, resets{}, submissions{}, reserve_us{}, period_us{};
        uint64_t wait_total_us{}, late_max_us{}, spacing_error_max_us{};
    } stats;

    void reset(unsigned fps)
    {
        *this = FramePacing{};
        period_q16_ = (UINT64_C(1000000) << 16) / std::max(1u, fps);
        period_ = period_q16_ >> 16;
        nominal_period_ = period_;
        stats.period_us = period_;
    }

    // Resume from a sparse desktop without losing learned readiness reserve
    // or replacing the confirmed cadence with three noisy source intervals.
    void resume(uint64_t ready_us)
    {
        slot_ = ready_us > reserve_ ? ready_us - reserve_ : ready_us;
        cadence_source_ = 0;
        candidate_count_ = 0;
        fractional_ = fixed_fraction_ = 0;
        resume_pending_ = true;
        ++stats.resets;
    }

    uint64_t admission_limit_us(uint64_t successor_interval, uint64_t legal_wait) const
    {
        return std::max(stale_limit_us(),
                        std::min<uint64_t>(100000, successor_interval + reserve_ + legal_wait));
    }

    uint64_t target(int32_t frame, uint64_t source_us, uint64_t ready_us,
                    uint32_t fixed_refresh_x100 = 0, uint64_t flip_anchor_us = 0,
                    uint32_t display_ceiling_x100 = 0, uint64_t preparation_lead_us = 1000,
                    uint64_t source_wait_cap_us = 10000, bool yield_midpoint = false)
    {
        if (!initialized_)
        {
            initialized_ = true;
            last_frame_ = frame;
            last_source_ = source_us;
            cadence_source_ = source_us;
            cadence_frame_ = frame;
            slot_ = ready_us;
        }
        else if (frame != last_frame_)
        {
            bool rate_changed = false;
            const int64_t frames = int64_t(frame) - last_frame_;
            uint64_t advance = frames > 0 && frames < 240 ? uint64_t(frames) * period_ : 0;
            // Estimate over a source-frame window. Filtering individual deltas
            // rejects short jitter samples but accepts long ones, biasing the
            // period upward until a 60 FPS source is paced at about 40 FPS.
            const int64_t cadence_frames = int64_t(frame) - cadence_frame_;
            if (cadence_frames >= 32 && cadence_frames < 240 && source_us > cadence_source_ &&
                cadence_source_)
            {
                const uint64_t delta = source_us - cadence_source_;
                const uint64_t sample = delta / uint64_t(cadence_frames);
                cadence_source_ = source_us;
                cadence_frame_ = frame;
                if (sample >= 8000 && sample <= 40000)
                {
                    if (sample > period_ * 112 / 100 || sample < period_ * 88 / 100)
                    {
                        if (candidate_ && sample > candidate_ * 95 / 100 &&
                            sample < candidate_ * 105 / 100)
                            ++candidate_count_;
                        else
                        {
                            candidate_ = sample;
                            candidate_count_ = 1;
                        }
                        if (candidate_count_ >= 3)
                        {
                            period_q16_ = (delta << 16) / uint64_t(cadence_frames);
                            candidate_count_ = 0;
                            rate_changed = true;
                        }
                    }
                    else
                    {
                        period_q16_ =
                            (period_q16_ * 7 + (delta << 16) / uint64_t(cadence_frames)) / 8;
                        candidate_count_ = 0;
                    }
                    period_q16_ = std::clamp<uint64_t>(period_q16_, (UINT64_C(1000000) << 16) / 120,
                                                       (UINT64_C(1000000) << 16) / 30);
                    period_ = period_q16_ >> 16;
                }
            }
            else if (cadence_frames <= 0 || cadence_frames >= 240 || source_us < cadence_source_ ||
                     !cadence_source_)
            {
                cadence_source_ = source_us;
                cadence_frame_ = frame;
                candidate_count_ = 0;
            }
            if (advance)
            {
                const uint64_t scaled = uint64_t(frames) * period_q16_ + fractional_;
                advance = scaled >> 16;
                fractional_ = scaled & 65535;
            }
            if (!advance || advance > 1000000 || ready_us > slot_ + advance + 250000)
            {
                slot_ = ready_us;
                reserve_ = 1500;
                ++stats.resets;
            }
            else
            {
                slot_ += advance;
                if (rate_changed)
                {
                    const uint64_t desired = ready_us > reserve_ ? ready_us - reserve_ : ready_us;
                    if (slot_ < desired)
                        slot_ += std::min<uint64_t>(1000, desired - slot_);
                    else
                        slot_ -= std::min<uint64_t>(1000, slot_ - desired);
                }
            }
            last_frame_ = frame;
            last_source_ = source_us;
        }
        if (resume_pending_)
        {
            slot_ = ready_us > reserve_ ? ready_us - reserve_ : ready_us;
            resume_pending_ = false;
        }
        // Initial GPU/decoder setup must not become a permanent playout delay.
        if (stats.submissions < 3)
            slot_ = ready_us;
        const uint64_t cap = std::min<uint64_t>(10000, period_);
        const uint64_t demand = ready_us > slot_ ? ready_us - slot_ : 0;
        if (demand > reserve_)
        {
            reserve_ = std::min(cap, demand + 250);
            ++stats.misses;
            clean_ = 0;
        }
        else if (++clean_ >= 120 && reserve_ > 500)
        {
            reserve_ -= std::min<uint64_t>(reserve_ - 500, 25);
        }
        reserve_ = std::min(reserve_, cap);
        // A client may trim discretionary source-clock delay. Never trim the
        // minimum presentation spacing or the display ceiling below.
        uint64_t deadline = std::min(std::max(ready_us, slot_ + reserve_),
                                     ready_us + std::min(cap, source_wait_cap_us));
        // A bounded interval guard prevents a late frame followed by a rush.
        // If fixed display output is slower, its own interval is the floor.
        uint64_t minimum = period_ * 98 / 100;
        bool display_matches = false;
        if (fixed_refresh_x100)
        {
            const uint64_t display_period = UINT64_C(100000000) / fixed_refresh_x100;
            const uint64_t divisor =
                std::max<uint64_t>(1, (nominal_period_ + display_period / 2) / display_period);
            const uint64_t matched = display_period * divisor;
            const uint64_t error =
                matched > nominal_period_ ? matched - nominal_period_ : nominal_period_ - matched;
            // Divisible rates keep their source interval guard. Non-divisible
            // rates need alternating display intervals (75/90 on 120 Hz).
            display_matches = error <= nominal_period_ / 100;
            // A post-decode interpolator can surrender one refresh to a
            // backed-up real frame. Only in the matched 2:1 fixed mode, and
            // never remove the minimum of one physical display period.
            const bool drain = yield_midpoint && display_matches && divisor == 2 &&
                               !source_wait_cap_us && !display_ceiling_x100;
            minimum =
                drain ? display_period : (display_matches ? matched : display_period) * 98 / 100;
        }
        if (display_ceiling_x100)
            minimum = std::max(minimum, UINT64_C(100000000) / display_ceiling_x100);
        if (submitted_)
            deadline = std::max(deadline, submitted_ + minimum);
        if (fixed_refresh_x100 && flip_anchor_us && display_matches)
        {
            // VSync latches at the next vblank. Waiting until just before it
            // misses that vblank and the output stays at half rate.
            deadline = ready_us;
            if (submitted_)
                deadline = std::max(deadline, submitted_ + minimum);
        }
        else if (fixed_refresh_x100 && flip_anchor_us)
        {
            const uint64_t display_period = UINT64_C(100000000) / fixed_refresh_x100;
            const uint64_t lead = std::min<uint64_t>(preparation_lead_us, display_period / 4);
            // Fractional rates need 1/1/2 refresh slots (90 on 120), not
            // rounding each 11 ms source deadline to two display intervals.
            fixed_fraction_ += period_q16_;
            const uint64_t unit = display_period << 16;
            const uint64_t ticks = std::max<uint64_t>(1, fixed_fraction_ / unit);
            fixed_fraction_ %= unit;
            deadline = std::max(ready_us, flip_anchor_us + (ticks - 1) * display_period + lead);
        }
        stats.reserve_us = reserve_;
        stats.period_us = period_;
        return deadline;
    }

    void submitted(uint64_t planned_us, uint64_t actual_us, uint64_t wait_us)
    {
        if (submitted_)
        {
            const uint64_t spacing = actual_us > submitted_ ? actual_us - submitted_ : 0;
            const uint64_t error = spacing > period_ ? spacing - period_ : period_ - spacing;
            stats.spacing_error_max_us = std::max(stats.spacing_error_max_us, error);
        }
        if (actual_us > planned_us)
        {
            const uint64_t late = actual_us - planned_us;
            stats.late_max_us = std::max(stats.late_max_us, late);
            wake_lead_ = std::clamp<uint64_t>((wake_lead_ * 7 + late) / 8, 50, 250);
        }
        else
            wake_lead_ = std::max<uint64_t>(50, wake_lead_ - 1);
        submitted_ = actual_us;
        stats.wait_total_us += wait_us;
        ++stats.submissions;
    }

    uint64_t wake_lead_us() const
    {
        return wake_lead_;
    }

    uint64_t stale_limit_us() const
    {
        return std::max(period_ * 2, period_ + reserve_);
    }

  private:
    uint64_t period_q16_ = (UINT64_C(1000000) << 16) / 60, fractional_{};
    uint64_t period_ = 16666, nominal_period_ = 16666, slot_{}, submitted_{}, last_source_{},
             cadence_source_{};
    uint64_t reserve_ = 1500, candidate_{}, wake_lead_ = 100, fixed_fraction_{};
    unsigned candidate_count_{}, clean_{};
    int32_t last_frame_{}, cadence_frame_{};
    bool initialized_{}, resume_pending_{};
};

// Both backends classify the same public API result combinations. These
// answers describe the process state, not a measured HDMI refresh rate.
inline bool output_released(uint32_t unpeg)
{
    return unpeg == 0 || unpeg == 0x8029001cu;
}
inline bool variable_after_peg(bool released, uint32_t peg)
{
    return released && peg == 0x8029001cu;
}

// Fixed refresh tolerates two missing source periods before idle repetition.
// VRR repeats are timed from observed scanout completion, never GPU completion.
// Aim near a 60 Hz floor with submission lead, without filling every 120 Hz
// slot.
inline uint64_t idle_scanout_delay_us(unsigned fps, unsigned refresh_x100, bool vrr_active,
                                      bool repeating)
{
    if (vrr_active)
        return 16000u;
    const uint64_t period = UINT64_C(100000000) / (refresh_x100 ? refresh_x100 : 5994u);
    return repeating ? period / 2u
                     : std::max<uint64_t>(period, UINT64_C(2000000) / (fps ? fps : 60u));
}

// A queued real picture takes precedence over an idle repeat. Never enqueue
// a repeat behind a picture still waiting for physical scanout.
inline bool idle_repeat_ready(uint64_t requested, uint64_t shown, bool available)
{
    return available && requested && shown != UINT64_MAX && shown >= requested;
}

// Retry optional repeat failures while the host remains static. A temporary
// error must not disable low-framerate compensation indefinitely.
class RepeatRetryPolicy
{
  public:
    uint64_t deadline(uint64_t requested) const
    {
        return std::max(requested, retry_after_us_);
    }
    void failed(uint64_t now_us)
    {
        const unsigned shift = std::min(failures_, 6u);
        const uint64_t delay = std::min<uint64_t>(250000, UINT64_C(5000) << shift);
        retry_after_us_ = now_us + delay;
        failures_ = std::min(failures_ + 1u, 7u);
    }
    void succeeded()
    {
        retry_after_us_ = 0;
        failures_ = 0;
    }
    unsigned failures() const
    {
        return failures_;
    }

  private:
    uint64_t retry_after_us_{};
    unsigned failures_{};
};

// A PS5-bounded readiness model. Unlike adding a fixed queue delay, this
// reserves time only when source-to-ready intervals show recurring positive
// jitter. The buffer gradually decays when delivery becomes stable. This is
// intentionally simpler than Nonary's full OS-dependent feedback controller.
//
// Each source rate keeps its own samples and buffer, so a game that moves
// between 30 and 110 FPS returns to what worked there instead of learning it
// again. A rate that is new starts from the previous one, scaled to its frame
// interval. A stream that stays at one rate learns exactly as with one buffer.
class VrrReadinessReserve
{
  public:
    void configure(unsigned profile)
    {
        *this = VrrReadinessReserve{};
        profile_ = std::min(profile, 2u);
        cap_ = profile_ == 0 ? 0u : profile_ == 1 ? 8000u : 16000u;
    }
    void observe(uint64_t pts, uint64_t ready, uint32_t frame_number)
    {
        if (!pts || !ready)
            return;
        if (last_pts_)
        {
            const bool numbered = frame_number && last_frame_number_;
            const uint32_t frames = numbered ? frame_number - last_frame_number_ : 1u;
            if (pts <= last_pts_ || ready < last_ready_ || !frames || frames >= 120)
                interrupt();
            else
                observe_interval(pts - last_pts_, ready - last_ready_, frames);
        }
        last_pts_ = pts;
        last_ready_ = ready;
        last_frame_number_ = frame_number;
    }
    // Nothing is held back after an interruption until the rate is known again.
    uint64_t reserve_us() const
    {
        return interrupted_ ? 0 : active_.reserve_us;
    }

  private:
    static constexpr std::size_t kWindow = 32;
    // A rate seen for less than this is not worth a saved buffer.
    static constexpr uint64_t kKnownRateUs = 1000000;

    struct Rate
    {
        std::array<uint64_t, kWindow> samples{};
        std::size_t next{}, count{};
        uint64_t period_us{}, reserve_us{}, seen_us{}, last_used{};
    };

    static bool same_rate(uint64_t a, uint64_t b)
    {
        return std::max(a, b) * 100 <= std::min(a, b) * 115;
    }
    static bool distant_rate(uint64_t a, uint64_t b)
    {
        return std::max(a, b) * 100 > std::min(a, b) * 130;
    }

    void observe_interval(uint64_t source_delta, uint64_t ready_delta, uint32_t frames)
    {
        const uint64_t frame_delta = source_delta / frames;
        if (frame_delta > 50000 || ready_delta > 100000)
        {
            interrupt();
            return;
        }
        if (frames == 1 && source_delta >= 6000)
        {
            if (!interrupted_)
                learn(source_delta, ready_delta);
        }
        else
        {
            // A lost frame or a capture burst says nothing about jitter. Keep the
            // buffer, but let it run out if usable intervals never come back.
            active_.reserve_us -= std::min<uint64_t>(active_.reserve_us, 50);
        }
        intervals_[run_ % intervals_.size()] = frame_delta;
        ++run_;
        if (const uint64_t period = measured_period())
            enter_rate(period);
    }
    void learn(uint64_t source_delta, uint64_t ready_delta)
    {
        const uint64_t late = ready_delta > source_delta ? ready_delta - source_delta : 0;
        active_.samples[active_.next] = std::min<uint64_t>(late, 16000);
        active_.next = (active_.next + 1u) % kWindow;
        active_.count = std::min(active_.count + 1u, kWindow);
        active_.seen_us += source_delta;
        fresh_ = std::min(fresh_ + 1u, kWindow);
        if (active_.count < 12 || !cap_)
            return;
        auto ordered = active_.samples;
        const std::size_t percentile = profile_ == 2 ? 95u : 90u;
        const std::size_t index = (active_.count - 1u) * percentile / 100u;
        std::nth_element(ordered.begin(), ordered.begin() + index, ordered.begin() + active_.count);
        const uint64_t selected = ordered[index];
        const uint64_t target = std::min<uint64_t>(cap_, selected > 500 ? selected - 500 : 0);
        uint64_t &reserve = active_.reserve_us;
        if (target > reserve)
            reserve = std::min(target, reserve + 250);
        else
        {
            // A remembered value that a whole window of new intervals does not
            // support is out of date: drop it as fast as it could have grown.
            const uint64_t step = remembered_ && fresh_ == kWindow ? 250 : 50;
            reserve -= std::min(reserve - target, step);
            if (fresh_ == kWindow && reserve == target)
                remembered_ = false;
        }
    }
    // The frame interval of the latest pictures, or 0 while it is not clear.
    // Four equal intervals settle a large change. Anything closer needs eight:
    // 100 FPS captured on a 120 Hz grid also has runs of four equal intervals.
    uint64_t measured_period() const
    {
        if (run_ < 4)
            return 0;
        const auto recent = [this](std::size_t age) {
            return intervals_[(run_ - 1u - age) % intervals_.size()];
        };
        uint64_t newer = 0, shortest = UINT64_MAX, longest = 0;
        for (std::size_t age = 0; age < 4; ++age)
        {
            newer += recent(age);
            shortest = std::min(shortest, recent(age));
            longest = std::max(longest, recent(age));
        }
        const uint64_t known = active_.period_us;
        if (same_rate(shortest, longest) &&
            (!known || same_rate(newer / 4, known) || distant_rate(newer / 4, known)))
            return newer / 4;
        if (run_ < intervals_.size())
            return 0;
        uint64_t older = 0;
        for (std::size_t age = 4; age < 8; ++age)
            older += recent(age);
        // Uneven delivery after an interruption must not block learning for good.
        if (same_rate(older, newer) || (interrupted_ && run_ >= 12))
            return (older + newer) / 8;
        return 0;
    }
    void enter_rate(uint64_t period)
    {
        if (!period)
            return;
        if (!active_.period_us)
            active_.period_us = period;
        else if (!same_rate(period, active_.period_us))
            change_rate(period);
        else if (!interrupted_)
            return;
        else
            remember();
        interrupted_ = false;
    }
    void change_rate(uint64_t period)
    {
        const Rate previous = active_;
        Rate *known = nullptr;
        for (Rate &rate : saved_)
            if (rate.period_us && same_rate(rate.period_us, period) &&
                (!known || distance(rate.period_us, period) < distance(known->period_us, period)))
                known = &rate;
        if (known)
        {
            active_ = *known;
            *known = Rate{};
        }
        else
        {
            const auto scaled = [&](uint64_t value) { return value * period / previous.period_us; };
            for (uint64_t &sample : active_.samples)
                sample = std::min<uint64_t>(scaled(sample), 16000);
            active_.reserve_us = std::min(scaled(previous.reserve_us), cap_);
            active_.period_us = period;
            active_.seen_us = 0;
        }
        if (previous.seen_us >= kKnownRateUs)
            save(previous);
        run_ = 0;
        remember();
    }
    void save(const Rate &rate)
    {
        // Unused entries have last_used 0, so they go before the oldest rate.
        Rate &slot =
            *std::min_element(saved_.begin(), saved_.end(), [](const Rate &a, const Rate &b) {
                return a.last_used < b.last_used;
            });
        slot = rate;
        slot.last_used = ++uses_;
    }
    void remember()
    {
        remembered_ = true;
        fresh_ = 0;
    }
    void interrupt()
    {
        interrupted_ = true;
        run_ = 0;
    }
    static uint64_t distance(uint64_t a, uint64_t b)
    {
        return a > b ? a - b : b - a;
    }

    Rate active_{};
    std::array<Rate, 4> saved_{};
    std::array<uint64_t, 8> intervals_{};
    std::size_t run_{}, fresh_{};
    uint64_t last_pts_{}, last_ready_{}, uses_{};
    uint32_t last_frame_number_{};
    uint64_t cap_{};
    unsigned profile_{1};
    bool interrupted_{}, remembered_{};
};

// Adaptive preparation lead for PS5 Vulkan; use bounded recent maximum and
// never infer HDMI timing from the GPU completion fence.
class VrrPreparationLead
{
  public:
    void observe(uint64_t cost_us)
    {
        samples_[index_] = std::min<uint64_t>(cost_us + 500, 6000);
        index_ = (index_ + 1) % samples_.size();
        count_ = std::min(count_ + 1u, samples_.size());
    }
    uint64_t lead_us() const
    {
        if (count_ == 0)
            return 1000;
        // React immediately at startup; later use p90 rather than one
        // exceptional GPU stall holding a 6 ms lead for 32 frames.
        if (count_ < 8)
            return std::max<uint64_t>(
                1000, *std::max_element(samples_.begin(), samples_.begin() + count_));
        auto copy = samples_;
        const size_t rank = (count_ - 1) * 90 / 100;
        std::nth_element(copy.begin(), copy.begin() + rank, copy.begin() + count_);
        return std::max<uint64_t>(1000, copy[rank]);
    }

  private:
    std::array<uint64_t, 32> samples_{};
    size_t index_{}, count_{};
};

// PS5 adapter for timestamp-driven VRR playout. Inspired by Nonary's
// separation of source cadence, presentation floors and bounded scheduling:
// https://github.com/Nonary/moonlight-qt/tree/master/app/streaming/video/ffmpeg-renderers/pacer
// No Qt/renderer code is copied. Repeat compensation is PS5-specific.
class VrrRepeatPolicy
{
  public:
    struct Stats
    {
        uint64_t pictures{}, repeats{}, wait_total_us{}, late_max_us{}, gap_max_us{};
    } stats;
    void waited(uint64_t ready, uint64_t planned, uint64_t submitted)
    {
        stats.wait_total_us += submitted > ready ? submitted - ready : 0;
        if (submitted > planned)
            stats.late_max_us = std::max(stats.late_max_us, submitted - planned);
    }
    uint64_t period() const
    {
        return period_;
    }
    void reset(unsigned fps)
    {
        const bool near_floor = near_floor_;
        *this = VrrRepeatPolicy{};
        near_floor_ = near_floor;
        period_ = UINT64_C(1000000) / std::max(1u, fps);
        moving_period_ = nominal_period_ = period_;
        reserve_.configure(profile_);
        update_repeat_policy();
    }
    void configure(unsigned profile, unsigned display_refresh_x100 = 11988)
    {
        profile_ = std::min(profile, 2u);
        reserve_.configure(profile_);
        spacing_feedback_.configure(profile_);
        // The ceiling is the selected output mode: 119.88 Hz, or 59.94 Hz where
        // 120 Hz is refused or the user keeps VRR at 60 Hz. Callers pass the mode,
        // not the momentary scanout rate. WSI may round 119.88 Hz to 120.00:
        // never assume the rounded value allows a faster scanout than the PS5
        // VideoOut HFR mode.
        const unsigned ceiling_x100 = std::min(display_refresh_x100, 11988u);
        if (ceiling_x100 >= 5000)
            display_floor_us_ = (UINT64_C(100000000) + ceiling_x100 - 1) / ceiling_x100;
        else
            display_floor_us_ = 8342; // Unknown mode: conservative PS5 HFR fallback.
        update_repeat_policy();
    }
    void observe_readiness(uint64_t pts, uint64_t ready, uint32_t frame_number = 0)
    {
        reserve_.observe(pts, ready, frame_number);
        // Use a source-referenced local monotonic timeline: adding reserve to
        // each arrival timestamp alone increases latency without smoothing.
        timeline_.observe(pts, ready);
    }
    uint64_t playout_reserve_us() const
    {
        return std::max(reserve_.reserve_us(), spacing_feedback_.reserve_us());
    }
    // Source-vs-output timing is considered feedback only if an actual unique
    // frame (not a retained copy) was submitted in variable-output mode.
    void observe_output_feedback(uint32_t frame_number, uint64_t pts, uint64_t ready_us,
                                 uint64_t observed_us, bool variable_output,
                                 uint64_t requested_us = 0)
    {
        spacing_feedback_.observe(frame_number, pts, ready_us, observed_us,
                                  variable_output && profile_ != 0, requested_us);
    }
    // A flip was overtaken before confirmed display. Do not reuse stale
    // timing history as evidence for additional buffering.
    void invalidate_output_feedback()
    {
        spacing_feedback_.reset_epoch();
    }
    uint64_t feedback_ambiguous() const
    {
        return spacing_feedback_.ambiguous();
    }
    uint64_t feedback_epoch_resets() const
    {
        return spacing_feedback_.epoch_resets();
    }
    uint64_t feedback_misses() const
    {
        return spacing_feedback_.misses();
    }
    uint64_t display_floor_us() const
    {
        return display_floor_us_;
    }
    // Experimental (issue #93): at source rates the display holds by itself
    // (no LFC copies), repeat only to keep scanout above the VRR minimum of
    // about 48 Hz, not as soon as a frame is late by more than the grace.
    // The same switch moves the start of LFC copies from 59.4 FPS down to a
    // 20 ms source gap (50 FPS), so 50--59 FPS is shown once per frame and the
    // TV follows the game rate instead of a doubled 100--118 Hz.
    void set_repeat_near_floor(bool enabled)
    {
        near_floor_ = enabled;
        update_repeat_policy();
    }
    bool repeat_near_floor() const
    {
        return near_floor_ || slow_ceiling();
    }
    // At 59.94 Hz a repeat occupies the display for a whole 60 FPS frame, and
    // two scanouts do not fit in a 50--59 FPS period. Always repeat near the
    // VRR minimum there; the option only matters at 119.88 Hz.
    bool slow_ceiling() const
    {
        return display_floor_us_ > 16000;
    }
    // 48 Hz is 20833 us; leave room for flip polling and submission.
    static constexpr uint64_t kNearFloorRepeatUs = 19000;
    // A late picture gets its arrival grace, but never past this point: the
    // TV refreshes by itself at 20833 us, so the repeat comes just before.
    static constexpr uint64_t kNearFloorLatestRepeatUs = 20500;
    // Longest source period shown once per frame with near-floor repeats.
    static constexpr uint64_t kNearFloorSingleScanoutUs = 20000;
    // A picture that would wait this long for its slot is replaced by the next
    // one. At 60 FPS the replacement then follows the picture on screen by about
    // 19.4 ms, inside the VRR range, so no repeat is needed in between.
    static constexpr uint64_t kReplaceWaitUs = 14000;
    // 60.00 FPS is slightly faster than the 59.94 Hz ceiling, so waiting time
    // builds up there and spacing cannot win it back: only skipping a picture
    // can. Returns 0 to show a picture ready at ready_us as usual, else how long
    // to hold it for a newer one. The holder still shows it when none comes, so
    // the last picture before a pause is never lost.
    uint64_t replacement_deadline(uint64_t ready_us) const
    {
        if (!slow_ceiling() || low_ || !submitted_at_ ||
            display_floor_us_ <= moving_period_ * 98 / 100 ||
            submitted_at_ + display_floor_us_ < ready_us + kReplaceWaitUs)
            return 0;
        return submitted_at_ + kNearFloorLatestRepeatUs;
    }
    void observe_picture(uint64_t pts, uint32_t frame_number = 0)
    {
        if (!pts || !last_pts_ || pts <= last_pts_ || pts - last_pts_ >= 1000000)
        {
            samples_ = fast_samples_ = fast_sum_ = 0;
            candidate_sum_ = candidate_min_ = candidate_max_ = 0;
            slow_candidate_ = slow_confirmation_ = 0;
        }
        else
        {
            // Dropped client frames must not look like a slower host cadence.
            // Frame numbers count transmitted pictures, including ones skipped
            // locally.
            const uint32_t frames = frame_number && last_frame_number_
                                        ? uint32_t(frame_number - last_frame_number_)
                                        : 1;
            const uint64_t delta = (pts - last_pts_) / (frames && frames < 120 ? frames : 1);
            if (delta >= 6000 && delta <= nominal_period_ * 105 / 100)
            {
                ++fast_samples_;
                fast_sum_ += delta;
            }
            else
                fast_samples_ = fast_sum_ = 0;
            // Fast recovery is only for a genuinely sparse source, not integral
            // duplication during normal 30--59 FPS motion.
            if (period_ > nominal_period_ * 125 / 100 && fast_samples_ >= 3)
            {
                gap_ = false;
                period_ =
                    std::clamp<uint64_t>(stable_period(fast_sum_ / fast_samples_), 8333, 250000);
                moving_period_ = period_;
                update_repeat_policy();
                samples_ = candidate_sum_ = candidate_min_ = candidate_max_ = 0;
                fast_samples_ = fast_sum_ = 0;
            }
            // A mixed static/moving segment is not a new source cadence.
            // Allow capture-clock quantization (90 FPS may alternate 8/16 ms).
            // Confirmation requires 200 ms
            // of homogeneous sender time, not a wall-clock timeout or burst.
            const bool quantized = frame_number != 0;
            if (!samples_ ||
                (quantized ? delta * 21 < candidate_max_ * 10 || delta * 10 > candidate_min_ * 21
                           : delta * 4 < candidate_max_ * 3 || delta * 3 > candidate_min_ * 4))
            {
                samples_ = 0;
                candidate_sum_ = 0;
                candidate_min_ = candidate_max_ = delta;
            }
            candidate_min_ = std::min(candidate_min_, delta);
            candidate_max_ = std::max(candidate_max_, delta);
            candidate_sum_ += pts - last_pts_;
            samples_ += frames && frames < 120 ? frames : 1;
            if (samples_ >= 8 && candidate_sum_ >= 200000)
            {
                const uint64_t fitted =
                    std::clamp<uint64_t>(stable_period(candidate_sum_ / samples_), 8333, 250000);
                // A brief 60->55/56 capture timestamp window must not enable
                // doubled scanouts. Confirm modest near-motion slowdowns across
                // several sender-time windows; genuine sparse capture stays fast.
                const bool modest_slowdown = fitted > nominal_period_ * 105 / 100 &&
                                             fitted <= nominal_period_ * 125 / 100 &&
                                             period_ <= nominal_period_ * 105 / 100;
                bool confirmed = true;
                if (modest_slowdown)
                {
                    const uint64_t difference = fitted > slow_candidate_ ? fitted - slow_candidate_
                                                                         : slow_candidate_ - fitted;
                    if (!slow_candidate_ || difference * 100 > slow_candidate_ * 3)
                        slow_confirmation_ = 0;
                    slow_candidate_ = fitted;
                    slow_confirmation_ += candidate_sum_;
                    confirmed = slow_confirmation_ >= 750000;
                }
                else
                    slow_candidate_ = slow_confirmation_ = 0;
                if (confirmed)
                    period_ = fitted;
                update_repeat_policy();
                if (!low_)
                    moving_period_ = period_;
                samples_ = candidate_sum_ = candidate_min_ = candidate_max_ = 0;
            }
        }
        last_pts_ = pts;
        last_frame_number_ = frame_number;
        update_repeat_policy();
    }
    void scanned(uint64_t count, uint64_t observed)
    {
        if (count && count != scanned_count_)
        {
            scanned_count_ = count;
            scanned_at_ = observed;
        }
    }
    bool grid_active() const
    {
        return low_ || gap_;
    }
    // Controlled catch-up: accelerate only if a newer picture really is
    // queued and this frame is already older than one source period.
    // Otherwise keep source cadence; do not chase arrival jitter with bursts.
    uint64_t picture_target(uint64_t ready, bool successor_queued = false,
                            uint64_t queue_age_us = 0) const
    {
        // Only an active VRR profile gains source-referenced intentional
        // reserve. Catch-up cancels it when a newer frame is actually queued.
        const uint64_t reserve = successor_queued ? 0 : playout_reserve_us();
        const uint64_t earliest = timeline_.target(ready, reserve);
        if (!submitted_at_)
            return earliest;
        if (!grid_active())
        {
            uint64_t spacing = std::max(display_floor_us_, moving_period_ * 98 / 100);
            if (successor_queued && queue_age_us > period_ && spacing > display_floor_us_)
            {
                const uint64_t excess = std::min(queue_age_us - period_, period_);
                const uint64_t available = spacing - display_floor_us_;
                const uint64_t recovery = available * excess / std::max<uint64_t>(1, period_);
                spacing -= recovery;
            }
            return std::max(earliest, submitted_at_ + spacing);
        }
        // An idle watchdog repeat must not impose a full 16 ms duplicate
        // slot on resumed motion. Only the actual display ceiling applies.
        if (!low_ && gap_)
            return std::max(earliest, submitted_at_ + display_floor_us_);
        // LFC grid: the current real picture can consume the next repeat
        // slot, but a fresh frame never has to wait through an extra period.
        const uint64_t floor = submitted_at_ + display_floor_us_;
        const uint64_t next_slot = successor_queued && queue_age_us > period_
                                       ? floor
                                       : std::max(next_, submitted_at_ + interval_ * 95 / 100);
        return std::max(earliest, std::max(next_slot, floor));
    }
    void presented(uint64_t submitted)
    {
        ++stats.pictures;
        last_picture_at_ = submitted;
        last_was_picture_ = true;
        advance(submitted);
        if (!low_)
            gap_ = false;
    }
    void picture(uint64_t pts, uint64_t submitted)
    {
        observe_picture(pts);
        presented(submitted);
    }
    uint64_t deadline() const
    {
        return next_;
    }
    // Give the next unique frame a small arrival grace without violating
    // the 60 Hz LFC watchdog. On low rates, select enough repeats to leave
    // some headroom before the last expected source interval (e.g. 30->90).
    uint64_t idle_deadline() const
    {
        if (!last_picture_at_ || !submitted_at_)
            return next_;
        const uint64_t grace = profile_ == 0 ? 750 : profile_ == 1 ? 1500 : 2500;
        const uint64_t expected = last_picture_at_ + period_;
        if (!low_ && repeat_near_floor())
        {
            uint64_t due = submitted_at_ + kNearFloorRepeatUs;
            if (last_was_picture_ && slow_ceiling())
                due = submitted_at_ + kNearFloorLatestRepeatUs;
            else if (last_was_picture_)
                due = std::max(
                    due, std::min(expected + grace, submitted_at_ + kNearFloorLatestRepeatUs));
            return std::max(next_, due);
        }
        if (!low_ && last_was_picture_)
            return std::max(next_, expected + grace);
        if (!low_ || next_ > expected + grace || next_ + grace < expected)
            return next_;
        // Watchdog remains no more than 16 ms after the last repeat;
        // if the source is absent we must eventually send the same surface.
        const uint64_t watchdog =
            submitted_at_ + std::max<uint64_t>(UINT64_C(16000), display_floor_us_);
        return std::min(std::max(next_, expected + grace), watchdog);
    }
    void repeated(uint64_t submitted)
    {
        ++stats.repeats;
        gap_ = true;
        last_was_picture_ = false;
        advance(submitted);
    }
    uint64_t interval() const
    {
        return interval_;
    }
    bool compensating() const
    {
        return low_;
    }
    unsigned repeat_factor() const
    {
        return copies_;
    }
    unsigned target_refresh_x100() const
    {
        return unsigned(std::min<uint64_t>(UINT64_C(100000000) * copies_ / period_,
                                           UINT64_C(100000000) / display_floor_us_));
    }
    unsigned source_rate() const
    {
        return static_cast<unsigned>(
            std::clamp<uint64_t>((1000000 + period_ / 2) / period_, 1, 120));
    }

  private:
    // One decision for initialization, fitted cadence, and sparse recovery.
    // Target >=60 Hz, with 1% clock tolerance so nominal 60/120 FPS does
    // not oscillate between repetition factors due to timestamp rounding.
    static constexpr uint64_t kSingleScanoutLimitUs = 16833;
    uint64_t stable_period(uint64_t measured) const
    {
        // Capture timestamps jitter across the LFC boundary even during motion.
        // Negotiated FPS is an upper bound: short capture bursts cannot speed
        // up the scanout grid. Genuine slower/sparse rates still fit.
        const uint64_t difference =
            measured > nominal_period_ ? measured - nominal_period_ : nominal_period_ - measured;
        return measured < nominal_period_ || difference * 100 <= nominal_period_ * 5
                   ? nominal_period_
                   : measured;
    }
    void update_repeat_policy()
    {
        // Use the same adaptive repeat policy for every negotiated rate.
        // Sparse capture lowers scanout cadence; fresh motion restores it.
        const uint64_t single =
            repeat_near_floor() ? kNearFloorSingleScanoutUs : kSingleScanoutLimitUs;
        copies_ = unsigned((period_ + single - 1) / single);
        low_ = copies_ > 1;
        // Minimum 60 Hz repetition leaves zero slack at exact 30 FPS: a
        // repeat at 33.33 ms would steal a real frame arriving at 33.5 ms.
        // Use an additional LFC copy where the 120 Hz ceiling permits it.
        // 30->90, 35->105, 40->80, 50->100; sparse 16->80.
        while (low_ && copies_ < 32 && period_ / copies_ > 13500 &&
               period_ / (copies_ + 1u) >= display_floor_us_)
            ++copies_;
        // At 59.94 Hz the floor (16684 us) is above 16000: keep clamp's bounds ordered.
        const uint64_t ceiling = std::max<uint64_t>(16000, display_floor_us_);
        interval_ =
            low_ ? std::clamp<uint64_t>(period_ / copies_, display_floor_us_, ceiling) : ceiling;
    }
    void advance(uint64_t submitted)
    {
        // Counter completion authorizes another flip. Its observation time is
        // an upper bound, NOT the time that scanout began. Keep deadlines on
        // the submission grid instead of restarting them when polling is late.
        if (submitted_at_ && submitted > submitted_at_)
            stats.gap_max_us = std::max(stats.gap_max_us, submitted - submitted_at_);
        submitted_at_ = submitted;
        if (grid_active() && next_)
        {
            if (next_ <= submitted)
                next_ += ((submitted - next_) / interval_ + 1) * interval_;
            // A late show must not be followed by a short recovery interval.
            if (next_ < submitted + interval_ * 95 / 100)
                next_ = submitted + interval_;
        }
        else
            next_ = submitted + interval_;
    }
    uint64_t period_{16666}, last_pts_{}, samples_{}, next_{}, interval_{16000};
    uint64_t slow_candidate_{}, slow_confirmation_{};
    uint64_t display_floor_us_{8342};
    unsigned profile_{1};
    VrrReadinessReserve reserve_{};
    VrrSourceTimeline timeline_{};
    Ps5SpacingFeedback spacing_feedback_{};
    uint64_t scanned_count_{}, scanned_at_{}, submitted_at_{}, fast_samples_{}, fast_sum_{},
        moving_period_{16666}, nominal_period_{16666}, last_picture_at_{};
    uint64_t candidate_sum_{}, candidate_min_{}, candidate_max_{};
    uint32_t last_frame_number_{};
    unsigned copies_{1};
    bool low_{}, gap_{}, last_was_picture_{}, near_floor_{};
};

// A rejected VRR request is fixed-refresh pacing. The selected mode stays
// Paced+VRR; the active name does not.
inline const char *effective_pacing_name(unsigned mode, bool vrr_active)
{
    if (vrr_active && mode != 0u)
        return mode == 2u ? "Paced+VRR" : "Paced (variable output)";
    if (mode != 0u)
        return "Paced";
    return "Unpaced";
}
} // namespace moonlight
