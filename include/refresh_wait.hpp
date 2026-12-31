// ps5-native-app-boilerplate / ProsperoLight - How long ready pictures wait for the TV's refresh.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include "moonlight_performance.hpp"

namespace moonlight
{
// The PS5's fixed output modes run at 59.94 and 119.88 Hz, also where Vulkan reports 60 or 120.
// Returns the refresh period in nanoseconds, or 0 for any other mode.
inline int64_t fixed_refresh_period_ns(unsigned refresh_x100)
{
    if (refresh_x100 >= 5990 && refresh_x100 <= 6000)
        return 16683333;
    if (refresh_x100 >= 11980 && refresh_x100 <= 12000)
        return 8341667;
    return 0;
}

// Finds when the display refreshes from its refresh counter and the local clock. A read that
// returns n proves that refresh n has begun and n + 1 has not, so each read can only narrow
// the interval that holds the true time. Reads may come at any moment.
class RefreshClock
{
  public:
    static constexpr int64_t kLockedNs = 1000000; // Widest interval that is good enough to use.
    static constexpr int64_t kSettledNs = 300000; // No more extra reads below this.
    static constexpr int64_t kDriftPpm = 200;     // Allowed error of the nominal period.
    static constexpr int64_t kLagNs = 50000;      // The counter may change a little late.
    static constexpr unsigned kMinimumReads = 30;

    void configure(int64_t period_ns)
    {
        *this = RefreshClock{};
        period_ = period_ns;
    }
    // before and after: the local time just before and just after the counter was read.
    void observe(uint64_t count, uint64_t before_us, uint64_t after_us)
    {
        if (!period_ || !count || after_us < before_us)
            return;
        const int64_t low = int64_t(before_us) * 1000 - period_ - kLagNs;
        const int64_t high = int64_t(after_us) * 1000 + 1000;
        if (reads_ && count >= count_ && count - count_ < 100000)
        {
            const int64_t steps = int64_t(count - count_);
            const int64_t drift = steps * period_ / 1000000 * kDriftPpm;
            low_ = std::max(low_ + steps * period_ - drift, low);
            high_ = std::min(high_ + steps * period_ + drift, high);
            count_ = count;
            ++reads_;
            if (low_ <= high_)
                return;
            ++restarts_; // The refreshes did not follow the nominal period.
        }
        low_ = low;
        high_ = high;
        count_ = count;
        reads_ = 1;
    }
    bool locked() const
    {
        return reads_ >= kMinimumReads && high_ - low_ <= kLockedNs;
    }
    // The most useful moment for an extra read: it halves the interval. 0 when none is needed.
    uint64_t next_read(uint64_t now_us) const
    {
        if (!reads_ || (reads_ >= kMinimumReads && high_ - low_ <= kSettledNs))
            return 0;
        return next_refresh(now_us) + 1;
    }
    // The first refresh after a moment, in microseconds.
    uint64_t next_refresh(uint64_t after_us) const
    {
        const int64_t middle = low_ + (high_ - low_) / 2, after = int64_t(after_us) * 1000;
        const int64_t steps = after >= middle ? (after - middle) / period_ + 1
                                              : -((middle - after - 1) / period_);
        return uint64_t(middle + steps * period_) / 1000;
    }
    uint64_t error_us() const
    {
        return uint64_t(high_ - low_) / 2000;
    }
    unsigned restarts() const
    {
        return restarts_;
    }

  private:
    int64_t period_{}, low_{}, high_{};
    uint64_t count_{};
    unsigned reads_{}, restarts_{};
};

// Compares the measured waits with those the same pictures would have had if the PC had moved
// its capture by one constant time in each window (issue #255). The PC, the network and the
// decoder keep their real jitter; only the common part of the wait goes away.
class RefreshWaitStats
{
  public:
    static constexpr size_t kWindow = 64;           // About one second at 60 FPS.
    static constexpr unsigned kOnTimePercent = 95;  // Pictures the moved capture keeps in time.
    static constexpr uint64_t kPauseUs = 250000;    // A static desktop ends the window.

    // margin_us: the time a picture still arrives before its refresh.
    void configure(int64_t period_ns, uint64_t margin_us)
    {
        *this = RefreshWaitStats{};
        period_us_ = uint64_t(period_ns + 500) / 1000;
        margin_us_ = margin_us;
    }
    void add(uint64_t ready_us, uint64_t shown_us)
    {
        if (!period_us_ || shown_us < ready_us || shown_us - ready_us > kPauseUs)
            return;
        if (size_ && (ready_us < last_ready_ || ready_us - last_ready_ > kPauseUs))
            size_ = 0;
        last_ready_ = ready_us;
        waits_.add(shown_us - ready_us);
        window_[size_++] = shown_us - ready_us;
        if (size_ == kWindow)
            finish_window();
    }
    const TimingHistogram &waits() const
    {
        return waits_;
    }
    uint64_t margin_us() const
    {
        return margin_us_;
    }
    uint64_t windows() const
    {
        return windows_;
    }
    // Both means cover the pictures of complete windows only, so they can be compared.
    uint64_t window_mean_us() const
    {
        return windows_ ? measured_total_ / (windows_ * kWindow) : 0;
    }
    uint64_t synced_mean_us() const
    {
        return windows_ ? synced_total_ / (windows_ * kWindow) : 0;
    }

  private:
    void finish_window()
    {
        std::array<uint64_t, kWindow> phase{};
        uint64_t measured = 0, synced = 0;
        for (size_t i = 0; i < kWindow; ++i)
        {
            measured += window_[i];
            phase[i] = window_[i] % period_us_;
        }
        std::sort(phase.begin(), phase.end());
        // The shortest part of a refresh period, wrapping around, that holds enough pictures.
        constexpr size_t enough = (kWindow * kOnTimePercent + 99) / 100;
        uint64_t first = 0, shortest = UINT64_MAX;
        for (size_t i = 0; i < kWindow; ++i)
        {
            const uint64_t last = phase[(i + enough - 1) % kWindow];
            const uint64_t length = (last + period_us_ - phase[i]) % period_us_;
            if (length < shortest)
            {
                shortest = length;
                first = phase[i];
            }
        }
        // Its latest picture moves to the margin; pictures outside it may miss a refresh.
        for (const uint64_t wait : phase)
            synced += (wait + period_us_ - first + margin_us_) % period_us_;
        measured_total_ += measured;
        // A PC with nothing to gain would leave its capture alone.
        synced_total_ += std::min(measured, synced);
        ++windows_;
        size_ = 0;
    }
    uint64_t period_us_{}, margin_us_{}, last_ready_{};
    uint64_t measured_total_{}, synced_total_{}, windows_{};
    std::array<uint64_t, kWindow> window_{};
    size_t size_{};
    TimingHistogram waits_{};
};

// One presentation worker's measurement. Only that worker calls it.
class RefreshWait
{
  public:
    // Active for a fixed refresh rate that is the stream's frame rate or a multiple of it.
    bool configure(bool enabled, unsigned fps, unsigned refresh_x100, uint64_t margin_us)
    {
        *this = RefreshWait{};
        const int64_t period = fixed_refresh_period_ns(refresh_x100);
        if (!enabled || !period || !fps || (refresh_x100 > 9000 ? 120 : 60) % fps)
            return false;
        fps_ = fps;
        refresh_x100_ = refresh_x100;
        clock_.configure(period);
        stats_.configure(period, margin_us);
        return active_ = true;
    }
    bool active() const
    {
        return active_;
    }
    // For an output that reports when a picture is shown.
    void shown(uint64_t ready_us, uint64_t shown_us)
    {
        if (active_)
            stats_.add(ready_us, shown_us);
    }

    // For an output with only counters: submitted() for each picture, observe() at any time.
    void submitted(uint64_t argument, uint64_t ready_us, uint64_t submit_us)
    {
        if (!active_)
            return;
        if (pending_count_ == pending_.size())
        {
            drop_oldest();
            ++unknown_;
        }
        pending_[pending_count_++] = {argument, ready_us, submit_us};
    }
    // shown: the last picture VideoOut has put on screen; refreshes: its refresh counter.
    void observe(uint64_t shown, uint64_t refreshes, uint64_t before_us, uint64_t after_us)
    {
        if (!active_)
            return;
        clock_.observe(refreshes, before_us, after_us);
        if (shown == UINT64_MAX)
            return; // Nothing has been shown yet.
        while (pending_count_ && pending_[0].argument <= shown)
        {
            const Pending picture = pending_[0];
            drop_oldest();
            // Two pictures never share a refresh.
            const uint64_t after = std::max(picture.not_before_us, last_shown_ + kLateUs);
            const uint64_t refresh = clock_.locked() ? clock_.next_refresh(after) : 0;
            if (!refresh || refresh > after_us + clock_.error_us())
            {
                ++unknown_;
                continue;
            }
            last_shown_ = refresh;
            stats_.add(picture.ready_us, refresh);
        }
        // Not on screen yet, so its refresh is still to come. The status may lag behind it.
        for (size_t i = 0; i < pending_count_; ++i)
            pending_[i].not_before_us =
                std::max(pending_[i].not_before_us, before_us - std::min(before_us, kLateUs));
    }
    uint64_t next_read(uint64_t now_us) const
    {
        return active_ ? clock_.next_read(now_us) : 0;
    }
    const RefreshWaitStats &stats() const
    {
        return stats_;
    }
    uint64_t unknown() const
    {
        return unknown_;
    }
    // One line for the diagnostic log. False when there is nothing to report.
    bool describe(char *text, size_t capacity, const char *backend, unsigned mode) const
    {
        if (!active_)
            return false;
        const auto &waits = stats_.waits();
        const uint64_t mean = stats_.window_mean_us(), synced = stats_.synced_mean_us();
        const int length = std::snprintf(
            text, capacity,
            "Refresh wait: backend=%s mode=%u fps=%u refresh_x100=%u frames=%llu unknown=%llu "
            "mean_us=%llu p50_us=%llu p95_us=%llu p99_us=%llu max_us=%llu windows=%llu "
            "window_mean_us=%llu synced_mean_us=%llu possible_gain_us=%llu margin_us=%llu "
            "clock_restarts=%u",
            backend, mode, fps_, refresh_x100_, (unsigned long long)waits.count,
            (unsigned long long)unknown_,
            (unsigned long long)(waits.count ? waits.total_us / waits.count : 0),
            (unsigned long long)waits.percentile(50), (unsigned long long)waits.percentile(95),
            (unsigned long long)waits.percentile(99), (unsigned long long)waits.max_us,
            (unsigned long long)stats_.windows(), (unsigned long long)mean,
            (unsigned long long)synced, (unsigned long long)(mean - synced),
            (unsigned long long)stats_.margin_us(), clock_.restarts());
        return length > 0 && size_t(length) < capacity;
    }

  private:
    static constexpr uint64_t kLateUs = 1000;
    struct Pending
    {
        uint64_t argument, ready_us, not_before_us;
    };
    void drop_oldest()
    {
        std::copy(pending_.begin() + 1, pending_.begin() + pending_count_, pending_.begin());
        --pending_count_;
    }
    RefreshClock clock_{};
    RefreshWaitStats stats_{};
    std::array<Pending, 4> pending_{};
    size_t pending_count_{};
    uint64_t last_shown_{}, unknown_{};
    unsigned fps_{}, refresh_x100_{};
    bool active_{};
};
} // namespace moonlight
