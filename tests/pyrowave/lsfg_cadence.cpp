// ps5-native-app-boilerplate / ProsperoLight - LSFG cadence safety and one-refresh drain checks.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pyrowave/lsfg/cadence.hpp"
#include "frame_pacing.hpp"
#include <cassert>
#include <climits>
#include <string_view>

using namespace prosperolight::postdecode::lsfg;

namespace
{
constexpr uint64_t period = 8342;
struct Stream
{
    Cadence clock;
    int32_t frame{};
    uint64_t pts{}, arrival{1000000};
    Admission step(uint64_t source = 16667, uint64_t delivery = 16667, bool partial = false,
                   bool queued = false, uint64_t wait = 100)
    {
        pts += source;
        arrival += delivery;
        return clock.begin(++frame, pts, arrival, arrival + wait, partial, queued, period);
    }
};

Stream playing()
{
    Stream run;
    auto a = run.step();
    assert(a.capture && a.reset && !a.bridged && !a.drain);
    assert(!run.step().reset);
    assert(!run.step().reset);
    return run;
}

void continuity()
{
    Stream s = playing();
    auto a = s.step(29167, 16650);
    assert(!a.reset && a.bridged && !a.drain);
    assert(s.step(29167, 16650).reset);
    assert(playing().step(4167, 10800).reset);
    s = playing();
    assert(!s.step(25000, 21631).reset);
    a = s.step(4167, 10787);
    assert(a.bridged && !a.reset);
    s = playing();
    assert(!s.step(25000, 21631).reset);
    assert(s.step(4167, 19999).reset);
    for (uint64_t delta :
         {0u, 1u, 3999u, 4401u, 7999u, 26001u, 28799u, 29601u, 30001u, 33333u, 1000000u})
        assert(playing().step(delta).reset);
    assert(playing().step(29166, 21000).reset);
    assert(playing().step(29166, 16667, false, true).reset);
    assert(playing().step(16667, 33001).reset);
    s = playing();
    ++s.frame;
    assert(s.step().reset);
    s = playing();
    a = s.step(16667, 16667, true);
    assert(!a.capture && !a.bridged && a.reset);
    assert(s.step().reset);
    s = playing();
    --s.pts;
    assert(s.step(0).reset);
    s = playing();
    s.clock.confirmed(0);
    assert(s.step().reset);
    for (uint64_t p : {0u, 100u, 8199u, 8501u, 16666u})
        assert(!s.clock.begin(0, 1, 10, 100, false, false, p).capture);
    assert(!s.clock.begin(0, 1, 10, 9, false, false, period).capture);
    assert(!s.clock.begin(0, 1, 0, 9, false, false, period).capture);
    assert(s.clock.begin(INT_MAX, 1000, 1000, 1010, false, false, period).reset);
    assert(s.clock.begin(INT_MIN, 17667, 17667, 17677, false, false, period).reset);
}

void pressure()
{
    Stream run = playing();
    for (int i = 1; i <= 203; i++)
    {
        // Six crowded intervals followed by a healthy one cannot accumulate.
        run.clock.confirmed(run.arrival + (i % 7 ? 14000 : 6100));
        auto a = run.step();
        assert(!a.drain && !a.reset);
    }
    for (unsigned i = 0; i < Cadence::pressure_limit; i++)
    {
        run.clock.confirmed(run.arrival + 14000);
        auto a = run.step();
        assert(a.capture && !a.reset && a.drain == (i + 1 == Cadence::pressure_limit));
        if (a.drain)
            assert(std::string_view(a.reason) == "rephase");
    }
    assert(!run.step().drain);
    // Only sustained pressure can rephase, even when the previous
    // midpoint is observed after this picture has already arrived.
    for (uint64_t gap : {uint64_t(0), period / 4 - 1, period / 4, period / 2 - 1, period / 2})
    {
        auto other = playing();
        const unsigned limit = gap < period / 4 ? 4 : 8;
        for (unsigned i = 1; i <= limit; ++i)
        {
            other.clock.confirmed(other.arrival + 16667 - gap);
            auto trial = other.step();
            assert(trial.drain == (gap < period / 2 && i == limit));
        }
        assert(!other.step().drain);
    }
    auto a = run.step(16667, 16667, false, true);
    assert(a.capture && a.drain && !a.reset && std::string_view(a.reason) == "backlog");
    assert(!run.step().drain);
    a = run.step(16667, 16667, false, false, 11000);
    assert(a.capture && a.drain && !a.reset && std::string_view(a.reason) == "late-source");
    assert(!run.step().drain);
}

void completed_decode()
{
    const auto run = [](uint64_t elapsed, uint64_t decoded)
    {
        Cadence c;
        return c.begin(1, 16667, 1000000, 1000000 + elapsed, false, false, period, decoded);
    };
    // Hardware decode work earns at most half a tick. Never subtract time
    // before arrival or a future completion. PyroWave has no such credit.
    assert(run(11000, 0).drain);
    assert(run(11000, 999999).drain);
    assert(run(11000, 1011001).drain);
    assert(!run(11000, 1002500).drain);
    assert(run(15000, 1015000).drain);
    assert(run(16684, 1016684).drain);
    Stream s = playing();
    for (unsigned i = 0; i < 2 * Cadence::pressure_limit; ++i)
    {
        s.clock.confirmed(s.arrival + 14000);
        s.arrival += 16667;
        s.pts += 16667;
        auto a = s.clock.begin(++s.frame, s.pts, s.arrival, s.arrival + 2600, false, false, period,
                               s.arrival + 2500);
        assert(!a.reset && !a.drain);
    }
}

uint64_t delay(unsigned hz, bool drain, uint64_t cap)
{
    moonlight::FramePacing p;
    p.reset(60);
    p.target(1, 16667, 1000000, hz, 0, 0, 1000, cap);
    p.submitted(1000000, 1000000, 0);
    return p.target(2, 33334, 1000100, hz, 0, 0, 1000, cap, drain) - 1000000;
}
} // namespace

int main()
{
    continuity();
    pressure();
    completed_decode();
    assert(delay(11988, true, 0) == 8341);
    assert(delay(12000, true, 0) == 8333);
    assert(delay(11988, false, 0) == 16348);
    assert(delay(11988, false, 10000) == delay(11988, true, 10000));
    for (auto hz : {0u, 5994u, 6000u, 9000u, 14400u})
        assert(delay(hz, false, 0) == delay(hz, true, 0));
}
