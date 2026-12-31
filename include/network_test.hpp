/*
 * ps5-native-app-boilerplate - Finding the highest bitrate a network carries reliably.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The rules behind PCs -> Test network: how one run of Vibepollo's UDP probe is judged,
 * and which bitrate is tried next. No I/O here: moonlight_backend.cpp runs the probes.
 */
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace moonlight::network_test
{
constexpr unsigned kStepMbps = 10; // the bitrate setting's step, and its lowest value
constexpr unsigned kConsoleLinkMbps = 1000;
constexpr uint32_t kMissing = UINT32_MAX;
constexpr uint64_t kProbeUs = 2000000;
constexpr unsigned kLanPacketSize = 1392, kRemotePacketSize = 1024; // stream_network.cpp

// The packets one probe asks the PC for. The arithmetic is the PC's own
// (pyrowave_udp_probe.h), so that a packet's number says when it was sent.
struct Shape
{
    unsigned kbps = 0;
    unsigned packet_size = kLanPacketSize;
    unsigned fps = 0; // 0: spread evenly; else in bursts, one per frame
    unsigned pace_kbps = 0;
    bool ipv6 = false;

    uint32_t packets() const
    {
        return static_cast<uint32_t>(uint64_t(kbps) * 2000u / (8u * (packet_size + 134u)));
    }
    // When the PC sends packet `number`, from the start of the probe.
    uint64_t sent_us(uint32_t number) const
    {
        const uint64_t planned = packets();
        // The first of `parts` equal shares that reaches past this packet.
        const auto share = [&](uint64_t parts)
        { return ((uint64_t(number) + 1u) * parts + planned - 1u) / planned - 1u; };
        if (!fps)
            return share(2000) * 1000u;
        const uint64_t frames = uint64_t(fps) * 2u;
        const uint64_t frame = share(frames);
        const uint64_t wire = packet_size + 48u + 8u + (ipv6 ? 40u : 20u) + 38u;
        const uint64_t group = std::max<uint64_t>(1, pace_kbps / 8u / wire);
        return kProbeUs * frame / frames + (number - planned * frame / frames) / group * 1000u;
    }
};

struct Score
{
    uint32_t received = 0;
    double loss_percent = 100.0;
    double worst_window_percent = 100.0; // of any 100 ms
    double late_ms = 0.0;                // 99 of 100 packets were at most this late
    double growth_ms = 0.0;              // how much later the last packets were than the first
};

inline Score score(const Shape &shape, const std::vector<uint32_t> &arrival_us)
{
    constexpr std::size_t kWindows = 20;
    Score out;
    const uint32_t planned = static_cast<uint32_t>(arrival_us.size());
    std::vector<int64_t> late, first, last;
    late.reserve(planned);
    uint32_t sent[kWindows] = {}, lost[kWindows] = {};
    for (uint32_t i = 0; i < planned; ++i)
    {
        const uint64_t due = shape.sent_us(i);
        const std::size_t window = std::min<uint64_t>(due / (kProbeUs / kWindows), kWindows - 1u);
        ++sent[window];
        if (arrival_us[i] == kMissing)
        {
            ++lost[window];
            continue;
        }
        late.push_back(int64_t(arrival_us[i]) - int64_t(due));
        if (i < planned / 4u)
            first.push_back(late.back());
        else if (i >= planned - planned / 4u)
            last.push_back(late.back());
    }
    out.received = static_cast<uint32_t>(late.size());
    if (late.empty())
        return out;
    out.loss_percent = 100.0 * (planned - out.received) / planned;
    out.worst_window_percent = 0.0;
    for (std::size_t i = 0; i < kWindows; ++i)
        if (sent[i])
            out.worst_window_percent = std::max(out.worst_window_percent, 100.0 * lost[i] / sent[i]);
    const auto rank = [](std::vector<int64_t> &values, std::size_t index)
    {
        std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index),
                         values.end());
        return values[index];
    };
    if (!first.empty() && !last.empty())
        out.growth_ms = double(rank(last, last.size() / 2u) - rank(first, first.size() / 2u)) / 1e3;
    // The two clocks have no common zero: the quickest packet stands for "not late".
    const int64_t quickest = *std::min_element(late.begin(), late.end());
    out.late_ms = double(rank(late, (late.size() - 1u) * 99u / 100u) - quickest) / 1e3;
    return out;
}

enum class Verdict : uint8_t
{
    Pass,
    Doubtful, // a little over a limit: worth asking again, one disturbance does that
    Fail,
};

// The limits are those of Vibepollo's own client (its docs/pyrowave-protocol.md).
inline Verdict judge(const Shape &shape, const Score &score, uint32_t sent, double elapsed_ms)
{
    const uint32_t planned = shape.packets();
    const bool pc_kept_up = sent >= planned && std::fabs(elapsed_ms - 2000.0) <= 40.0;
    // A burst's last packets wait for its first ones by design.
    const bool on_time = score.growth_ms <= 2.0 && (shape.fps || score.late_ms <= 4.0);
    if (pc_kept_up && on_time && score.loss_percent <= 0.1 && score.worst_window_percent <= 1.0)
        return Verdict::Pass;
    return score.loss_percent > 1.0 || score.growth_ms > 10.0 ? Verdict::Fail : Verdict::Doubtful;
}

// The highest bitrate worth trying: a link cannot be filled to the last bit.
// host_link_mbps is 0 when the PC does not know it.
inline unsigned highest_mbps(unsigned host_link_mbps)
{
    const unsigned link = std::min(host_link_mbps ? host_link_mbps : kConsoleLinkMbps, 1000u);
    return std::max(link * 95u / 100u / kStepMbps * kStepMbps, kStepMbps);
}

// How fast the PC sends each frame of a stream: 80% of the slower link, or as fast as the
// bitrate needs (Vibepollo's pacing_packets_per_ms).
inline unsigned pace_kbps(unsigned mbps, unsigned host_link_mbps)
{
    const unsigned link =
        host_link_mbps ? std::min(host_link_mbps, kConsoleLinkMbps) : kConsoleLinkMbps;
    return std::max(link * 800u, mbps * 1000u);
}

// Which bitrate to try next. First evenly spread packets: three times as much while they
// arrive, a third while they do not, then narrow the gap. Then the best, a little lower, as a
// stream would send it: it counts once it has passed twice in a row.
class Search
{
  public:
    static constexpr unsigned kSpreadProbes = 8;
    static constexpr unsigned kProbes = 14; // about 30 seconds

    Search(unsigned start_mbps, unsigned highest)
        : highest_(highest), failed_(highest + kStepMbps),
          mbps_(std::clamp(down(start_mbps), kStepMbps, highest))
    {
    }
    // The bitrate to try now, and how; 0: finished.
    unsigned mbps() const
    {
        return mbps_;
    }
    bool bursts() const
    {
        return bursts_;
    }
    // The answer once finished; 0: nothing passed.
    unsigned result() const
    {
        return result_;
    }

    void report(Verdict verdict)
    {
        ++probes_;
        if (bursts_)
            confirm(verdict == Verdict::Pass);
        else
            narrow(verdict);
        if (probes_ >= kProbes)
            mbps_ = 0;
    }

  private:
    static unsigned down(unsigned mbps)
    {
        return mbps / kStepMbps * kStepMbps;
    }
    void narrow(Verdict verdict)
    {
        if (verdict == Verdict::Doubtful && !repeated_ && probes_ < kSpreadProbes)
        {
            repeated_ = true;
            return;
        }
        repeated_ = false;
        (verdict == Verdict::Pass ? passed_ : failed_) = mbps_;
        if (!passed_)
        {
            // Down to the lowest setting before giving up, whatever the count.
            mbps_ = mbps_ == kStepMbps ? 0 : std::max(down(mbps_ / 3u), kStepMbps);
            if (mbps_ && probes_ >= kSpreadProbes)
                mbps_ = kStepMbps;
            return;
        }
        const unsigned gap = failed_ - passed_;
        if (passed_ == highest_ || gap <= std::max(kStepMbps, passed_ / 20u) ||
            probes_ >= kSpreadProbes)
        {
            bursts_ = true;
            mbps_ = std::max(down(passed_ * 95u / 100u), kStepMbps);
        }
        else if (failed_ > highest_)
            mbps_ = std::min(passed_ * 3u, highest_);
        else
            mbps_ = std::clamp(down(static_cast<unsigned>(std::sqrt(double(passed_) * failed_))),
                               passed_ + kStepMbps, failed_ - kStepMbps);
    }
    void confirm(bool passed)
    {
        if (!passed)
        {
            confirmed_ = 0;
            mbps_ = down(mbps_ * 4u / 5u);
        }
        else if (++confirmed_ == 2)
        {
            result_ = mbps_;
            mbps_ = 0;
        }
    }

    unsigned highest_;
    unsigned passed_ = 0; // the highest that did
    unsigned failed_;     // the lowest that did
    unsigned mbps_;
    unsigned result_ = 0;
    unsigned probes_ = 0, confirmed_ = 0;
    bool repeated_ = false, bursts_ = false;
};

// Shared by the thread that tests and the screen that shows it.
struct Control
{
    std::atomic<bool> cancel{false};
    std::atomic<unsigned> mbps{0}; // being tried; 0: not yet
    std::atomic<bool> confirming{false};
};
} // namespace moonlight::network_test
