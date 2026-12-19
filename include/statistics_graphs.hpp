/*
 * ps5-native-app-boilerplate - ProsperoLight - rolling statistics for the stream overlay.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace statistics_graphs
{
inline uint64_t clock_us()
{
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

enum Mark : unsigned
{
    None = 0,
    Repeat = 1,
    Drop = 2,
    Recovery = 4
};
struct Sample
{
    uint64_t at;
    uint32_t us;
    unsigned marks;
};

struct Plot
{
    // Ten seconds at 240 Hz, plus headroom for bursts.
    static constexpr unsigned capacity = 2560;
    std::array<Sample, capacity> samples{};
    unsigned next{}, count{};

    void add(uint64_t at, uint64_t us, unsigned marks = None)
    {
        samples[next] = {at, uint32_t(std::min<uint64_t>(us, UINT32_MAX)), marks};
        next = (next + 1) % capacity;
        count = std::min(count + 1, capacity);
    }

    struct Summary
    {
        unsigned n{}, minimum{}, average{}, p99{};
    };
    template <typename Visit>
    Summary window(uint64_t now, uint64_t span, unsigned *scratch, Visit visit) const
    {
        uint64_t sum = 0;
        unsigned n = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            const auto &s = samples[(next + capacity - 1 - i) % capacity];
            if (s.at > now)
                continue;
            if (now - s.at > span)
                break;
            scratch[n++] = s.us;
            sum += s.us;
            visit(s);
        }
        if (!n)
            return {};
        unsigned *rank = scratch + (99 * n - 1) / 100;
        std::nth_element(scratch, rank, scratch + n);
        return {n, *std::min_element(scratch, rank + 1), unsigned(sum / n), *rank};
    }
};

// One producer (native decode or PyroWave receive), one presentation worker.
// A blocked presenter must never make the producer wait.
struct Incoming
{
    struct Event
    {
        uint64_t at, arrival, recovered, failed, decode;
        uint32_t number;
    };
    std::array<Event, 512> queue{};
    std::atomic<unsigned> head{}, tail{};

    void push(Event event)
    {
        const unsigned slot = head.load(std::memory_order_relaxed);
        const unsigned next = (slot + 1) % queue.size();
        if (next == tail.load(std::memory_order_acquire))
            return;
        queue[slot] = event;
        head.store(next, std::memory_order_release);
    }
};

struct History
{
    Incoming incoming;
    Plot frame, jitter, decode, latency;
    unsigned scratch[Plot::capacity]{};
    Incoming::Event previous{};
    uint64_t submitted{}, dropped{}, cost{};
    unsigned budget{}, seconds{};
    bool enabled{}, repeated{};

    // Called before either worker starts.
    void reset(bool on, unsigned window, unsigned fps)
    {
        enabled = on;
        seconds = window;
        budget = 1000000 / std::max(1u, fps);
        submitted = dropped = cost = 0;
        repeated = false;
        previous = {};
        incoming.head = incoming.tail = 0;
        for (auto *plot : {&frame, &jitter, &decode, &latency})
            plot->next = plot->count = 0;
    }

    void drain()
    {
        unsigned slot = incoming.tail.load(std::memory_order_relaxed);
        const unsigned end = incoming.head.load(std::memory_order_acquire);
        while (slot != end)
        {
            const auto &e = incoming.queue[slot];
            if (previous.arrival && e.arrival >= previous.arrival)
            {
                const uint64_t delta = e.arrival - previous.arrival;
                unsigned marks =
                    e.failed > previous.failed || e.number - previous.number > 1 ? Drop : None;
                if (e.recovered > previous.recovered)
                    marks |= Recovery;
                jitter.add(e.at, delta > budget ? delta - budget : budget - delta, marks);
            }
            if (e.decode)
                decode.add(e.at, e.decode);
            previous = e;
            slot = (slot + 1) % incoming.queue.size();
        }
        incoming.tail.store(slot, std::memory_order_release);
    }

    void present(uint64_t submit, uint64_t drops, uint64_t pyro_decode = 0, uint64_t estimate = 0)
    {
        if (!enabled)
            return;
        drain();
        const auto now = clock_us();
        if (submitted && submit >= submitted)
            frame.add(now, submit - submitted,
                      (repeated ? Repeat : None) | (drops > dropped ? Drop : None));
        if (estimate)
            latency.add(now, estimate);
        if (pyro_decode)
            decode.add(now, pyro_decode);
        repeated = false;
        submitted = submit;
        dropped = drops;
    }
};
inline History history;
} // namespace statistics_graphs
