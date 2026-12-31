// ps5-native-app-boilerplate - Monitor the PS5 output independently of the stream signal.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace prosperolight::hdr
{
enum class Signal
{
    Unchecked,
    Unknown,
    Sdr,
    Hdr
};

struct OutputStatus
{
    int handle = -1, rc = -1;
    uint32_t resolution{}, range{};
    uint64_t refresh{}, flags{};
    uint32_t mode{};

    constexpr Signal signal() const
    {
        if (handle < 0 || rc != 0)
            return Signal::Unknown;
        if (range == 2 || (flags & 1u))
            return Signal::Hdr;
        return range == 1 ? Signal::Sdr : Signal::Unknown;
    }
    bool operator==(const OutputStatus &) const = default;
};

// One instance per presenter. A mode/handle transition, unavailable
// query or contradictory observation breaks the SDR confirmation streak.
class OutputMonitor
{
  public:
    enum class Action
    {
        None,
        Retry,
        Continue,
        Recovered
    };
    bool due(uint64_t now) const
    {
        return now >= next_;
    }
    Signal signal() const
    {
        return signal_;
    }
    const OutputStatus &last() const
    {
        return last_;
    }
    Action observe(uint64_t now, OutputStatus sample)
    {
        if (!due(now))
            return Action::None;
        if (!next_ || sample.handle != last_.handle || sample.refresh != last_.refresh ||
            sample.resolution != last_.resolution)
        {
            settled_ = now + 3000000;
            streak_ = 0;
        }
        next_ = now + 1000000;
        last_ = sample;
        const auto current = sample.signal();
        if (current != Signal::Sdr)
        {
            streak_ = 0;
            signal_ = current;
            if (current == Signal::Hdr && degraded_)
            {
                degraded_ = false;
                return Action::Recovered;
            }
            return Action::None;
        }
        if (now < settled_ || ++streak_ < 2)
        {
            signal_ = Signal::Unknown;
            return Action::None;
        }
        signal_ = Signal::Sdr;
        if (!retried_)
        {
            retried_ = true;
            degraded_ = true;
            streak_ = 0;
            return Action::Retry;
        }
        if (streak_ == 2)
        {
            degraded_ = true;
            return Action::Continue;
        }
        return Action::None;
    }

  private:
    OutputStatus last_{};
    Signal signal_ = Signal::Unchecked;
    uint64_t next_{}, settled_{};
    unsigned streak_{};
    bool retried_{}, degraded_{};
};
} // namespace prosperolight::hdr
