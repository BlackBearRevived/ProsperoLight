// ProsperoLight - PyroWave fixed-refresh local redraw evidence (#189).
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace prosperolight::pyrowave::probe
{
// An auxiliary confidence test only. It cannot move a deadline, change the real
// pacer, modify the pan clock, or release a reserved refresh. Real and counter
// timestamps are observations, never an estimate of physical screen latency.
class LocalClock
{
    struct Range
    {
        uint64_t lo{}, hi{};
    };
    // Preserve EVERY feasible rate from 119.88 through 120 Hz. One wide
    // envelope implicitly lets the nominal frequency jump from one endpoint
    // to the other on every refresh. Instead, intersect each fixed-rate band
    // separately, with the same 3 us per tick drift and rounding allowance.
    static constexpr unsigned bands = 4;
    std::array<Range, bands> times_{};
    uint64_t blank_{}, last_count_{}, last_read_{}, spare_{};
    Range edge_{};
    unsigned rate_{}, reals_{}, width_{};
    bool used_{}, receipt_{};

    static constexpr uint64_t period(unsigned band)
    {
        return UINT64_C(100000000000) / (11988 + 3 * band);
    }
    bool advance(uint64_t blank, Range observed)
    {
        if (blank <= blank_ || blank - blank_ > 3)
            return false;
        const auto ticks = blank - blank_;
        const auto drift = ticks * 3 + 1;
        uint64_t low = observed.hi, high = 0;
        for (unsigned i = 0; i < bands; ++i)
        {
            auto &r = times_[i];
            if (!r.hi)
                continue;
            const auto fast = ticks * period(i + 1) / 1000;
            const auto slow = (ticks * (period(i) + 1) + 999) / 1000;
            r.lo = std::max(observed.lo, r.lo + fast - drift);
            r.hi = std::min(observed.hi, r.hi + slow + drift);
            if (r.lo > r.hi)
            {
                r = {};
                continue;
            }
            low = std::min(low, r.lo);
            high = std::max(high, r.hi);
        }
        if (!high)
            return false;
        blank_ = blank;
        width_ = unsigned(high - low);
        return true;
    }

  public:
    static constexpr unsigned minimum_reals = 4, lock_width_us = 200;

    // The driver marks the instant between the normal flip and counter
    // queries. A change of count is bracketed by the previous pre-read
    // and this post-read. Never infer an edge from a synthetic flip ID.
    void counter(uint64_t count, uint64_t before, uint64_t after)
    {
        if (!count || !before || before > after || before < last_read_ ||
            (last_count_ && (count < last_count_ || count - last_count_ > 1)))
        {
            last_count_ = last_read_ = spare_ = 0;
            return;
        }
        if (blank_ && last_count_ == blank_ && count == blank_ + 1 && after - last_read_ <= 750)
        {
            spare_ = count;
            receipt_ = false;
            edge_ = {last_read_, after};
        }
        last_count_ = count;
        last_read_ = before;
    }

    // A previously observed flip is a fallback for captures/drivers without
    // a usable split. Never count the same edge twice. A missing or stale
    // observation provides no evidence.
    void receipt(uint64_t blank, uint64_t lo, uint64_t hi)
    {
        if (blank_ && !spare_ && blank == blank_ + 1 && lo && hi >= lo && hi - lo <= 750)
        {
            spare_ = blank;
            edge_ = {lo, hi};
            receipt_ = true;
        }
    }

    void real(uint64_t blank, uint64_t lo, uint64_t hi, unsigned hz, bool use_extra = true)
    {
        used_ = false;
        if (!blank || !lo || hi < lo || hi - lo > 750 || (hz != 11988 && hz != 12000))
        {
            *this = {};
            return;
        }
        // An intermediate counter transition sharpens the interval, but
        // cannot count toward the four independent real observations.
        // A one-off reclaimed draw must not narrow a later field's rate
        // bands. Keep the new real observation and the raw counter state.
        const bool middle = use_extra && blank_ && blank == blank_ + 2 && spare_ == blank_ + 1;
        if (rate_ == hz && (!middle || advance(spare_, edge_)) && advance(blank, {lo, hi}))
        {
            reals_ = std::min(reals_ + 1, 255u);
            used_ = middle;
            receipt_ = middle && receipt_;
            spare_ = 0;
            return;
        }
        *this = {};
        times_.fill({lo, hi});
        rate_ = hz;
        blank_ = blank;
        reals_ = 1;
        width_ = unsigned(hi - lo);
    }
    bool locked() const
    {
        return reals_ >= minimum_reals && width_ <= lock_width_us;
    }
    unsigned observations() const
    {
        return reals_;
    }
    bool counter_used() const
    {
        return used_ && !receipt_;
    }
    bool receipt_used() const
    {
        return used_ && receipt_;
    }
    uint64_t edge_lo() const
    {
        return used_ ? edge_.lo : 0;
    }
    uint64_t edge_hi() const
    {
        return used_ ? edge_.hi : 0;
    }
    unsigned width() const
    {
        return width_;
    }
};
} // namespace prosperolight::pyrowave::probe
