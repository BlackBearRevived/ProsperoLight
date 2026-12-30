/* ps5-native-app-boilerplate - Adaptive stream audio buffer regressions.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "audio_buffer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using moonlight::AudioBuffer;

#define CHECK(condition)                                                                           \
    do                                                                                             \
    {                                                                                              \
        if (!(condition))                                                                          \
        {                                                                                          \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

namespace
{
constexpr uint32_t kGrain = 256;
constexpr uint32_t kSecond = 48000;

struct Stall
{
    uint64_t at, length; // frames
};

struct Result
{
    AudioBuffer::Stats stats;
    uint32_t reserve;
    double late_depth; // mean depth over the last five seconds, frames
};

// A host sending `burst` frames every `burst` frames. During a stall nothing arrives, and
// everything held up lands together when it ends.
// During a pause the host sends nothing, and goes on with new audio afterwards.
Result play(uint32_t seconds, const std::vector<Stall> &stalls, uint32_t burst = 480,
            uint32_t jitter = 0, double drift = 0.0, const std::vector<Stall> &pauses = {})
{
    static AudioBuffer buffer;
    buffer.reset(2);
    std::mt19937 random(68);
    const std::vector<int16_t> packet(size_t(burst) * 2, 1000);
    std::vector<int16_t> grain(size_t(kGrain) * 2);
    const uint64_t end = uint64_t(seconds) * kSecond;
    uint64_t sent = 0, depth_sum = 0, depth_count = 0, previous = 0;
    uint64_t paused = 0;
    size_t stall = 0, pause = 0;
    const auto arrival = [&](uint64_t index)
    {
        uint64_t at = uint64_t(double(index * burst) * (1.0 - drift)) + paused;
        if (pause < pauses.size() && at >= pauses[pause].at)
        {
            at += pauses[pause].length;
            paused += pauses[pause++].length;
        }
        if (jitter)
            at += random() % jitter;
        while (stall < stalls.size() && at >= stalls[stall].at + stalls[stall].length)
            ++stall;
        if (stall < stalls.size() && at >= stalls[stall].at)
            at = stalls[stall].at + stalls[stall].length;
        previous = std::max(previous, at); // packets stay in order
        return previous;
    };
    uint64_t next = arrival(0);
    for (uint64_t now = 0; now < end; now += kGrain)
    {
        while (next <= now)
        {
            buffer.push(packet.data(), burst);
            next = arrival(++sent);
        }
        buffer.take(grain.data(), kGrain);
        if (now + 5 * kSecond >= end)
        {
            depth_sum += buffer.depth();
            ++depth_count;
        }
    }
    return {buffer.stats(), buffer.reserve(), double(depth_sum) / double(depth_count)};
}

void clean_links_add_no_latency_or_dropouts()
{
    for (const uint32_t burst : {240u, 480u})
    {
        const Result r = play(60, {}, burst);
        CHECK(r.stats.underruns == 0);
        CHECK(r.reserve == AudioBuffer::kMinReserve);
        CHECK(r.late_depth < 720); // 15 ms, what the wired console measured before
    }
    // No known host sends 20 ms at a time, but the reserve learns even that.
    const Result coarse = play(60, {}, 960);
    CHECK(coarse.stats.underruns <= 4);
    CHECK(coarse.late_depth < 1440);
    // Wired jitter of up to 3 ms never empties it.
    CHECK(play(60, {}, 480, 144).stats.underruns == 0);
}

void one_stall_costs_one_gap_and_no_lasting_latency()
{
    const Result r = play(30, {{5 * kSecond, 5760}}); // 120 ms
    CHECK(r.stats.underruns == 1);
    CHECK(r.stats.silent_frames < 5760 + 480);
    CHECK(r.reserve == AudioBuffer::kMinReserve); // once is not a pattern
    CHECK(r.late_depth < 720);
}

void repeated_stalls_grow_the_reserve_and_calm_shrinks_it()
{
    std::vector<Stall> stalls;
    for (uint64_t i = 1; i <= 20; ++i)
        stalls.push_back({i * 2 * kSecond, 1920}); // 40 ms, every 2 s
    const Result busy = play(44, stalls);
    CHECK(busy.stats.underruns < 6); // later ones play straight through
    CHECK(busy.stats.reserve_high_water >= 1440);
    CHECK(busy.stats.reserve_high_water <= AudioBuffer::kMaxReserve);
    const Result calm = play(300, stalls);
    CHECK(calm.reserve == AudioBuffer::kMinReserve);
    CHECK(calm.late_depth < 960);
    CHECK(calm.stats.underruns == busy.stats.underruns);
}

// Menus and quiet scenes: Sunshine stops sending while nothing plays on the PC.
void a_quiet_pc_does_not_grow_the_reserve()
{
    for (const uint32_t burst : {240u, 480u})
        for (const uint32_t length : {1920u, 4800u, 24000u, 144000u}) // 40 ms to 3 s
            for (const uint32_t jitter : {0u, 144u})
            {
                std::vector<Stall> pauses;
                for (uint64_t i = 1; i <= 8; ++i)
                    pauses.push_back({i * 5 * kSecond, length});
                const Result r = play(60, {}, burst, jitter, 0.0, pauses);
                CHECK(r.stats.underruns == 8 && r.stats.pauses == 8);
                CHECK(r.stats.paused_frames == r.stats.silent_frames);
                CHECK(r.stats.reserve_high_water == AudioBuffer::kMinReserve);
                CHECK(r.late_depth < 720);
            }
}

void pauses_do_not_hide_a_bad_link()
{
    std::vector<Stall> stalls, pauses;
    for (uint64_t i = 1; i <= 8; ++i)
    {
        stalls.push_back({i * 5 * kSecond, 3840}); // 80 ms
        pauses.push_back({i * 5 * kSecond + 2 * kSecond, 24000});
    }
    const Result r = play(50, stalls, 480, 0, 0.0, pauses);
    CHECK(r.stats.pauses == 8);
    CHECK(r.stats.reserve_high_water >= 2880);
    // Longer than the whole buffer is still late audio.
    stalls.clear();
    for (uint64_t i = 1; i <= 4; ++i)
        stalls.push_back({i * 5 * kSecond, 48000});
    const Result longer = play(30, stalls);
    CHECK(longer.stats.pauses == 0);
    CHECK(longer.stats.reserve_high_water > AudioBuffer::kMinReserve);
}

// The link from #68: stalls of 60-300 ms, half a second apart on average.
void a_bad_link_beats_the_old_flush()
{
    std::mt19937 random(1);
    std::uniform_int_distribution<uint64_t> length(2880, 14400);
    std::exponential_distribution<double> apart(1.0 / (0.5 * kSecond));
    std::vector<Stall> stalls;
    uint64_t at = kSecond, stalled = 0;
    while (at < 60 * uint64_t(kSecond))
    {
        const uint64_t n = length(random);
        stalls.push_back({at, n});
        stalled += n;
        at += n + uint64_t(apart(random)) + 1;
    }
    const Result r = play(60, stalls);
    CHECK(r.stats.reserve_high_water == AudioBuffer::kMaxReserve);
    CHECK(r.stats.silent_frames < stalled / 2); // the reserve hides part of each stall
    CHECK(r.stats.overruns == 0);
    std::printf("bad link: %u stalls, %.1f s stalled, %u gaps, %.1f s silent, reserve %u ms\n",
                unsigned(stalls.size()), double(stalled) / kSecond, r.stats.underruns,
                double(r.stats.silent_frames) / kSecond, r.reserve / 48);
}

void clock_drift_never_accumulates()
{
    const Result fast = play(600, {}, 480, 0, 0.0002); // 200 ppm: 120 ms in 10 minutes
    CHECK(fast.stats.underruns == 0);
    CHECK(fast.stats.trims > 0);
    CHECK(fast.late_depth < 960);
}

// A trim must be smaller than a click: no step larger than the signal's own.
void trims_and_gaps_are_smooth()
{
    static AudioBuffer buffer;
    buffer.reset(1);
    std::vector<int16_t> loud(480, 20000), grain(kGrain);
    int32_t last = 0, step = 0;
    const auto run = [&](unsigned grains)
    {
        for (unsigned g = 0; g < grains; ++g)
        {
            buffer.take(grain.data(), kGrain);
            for (const int16_t sample : grain)
            {
                step = std::max(step, std::abs(sample - last));
                last = sample;
            }
        }
    };
    for (unsigned i = 0; i < 20; ++i)
        buffer.push(loud.data(), 480);
    run(60); // start, skip the excess, drain, fade out
    CHECK(buffer.stats().trims >= 1);
    CHECK(buffer.stats().underruns == 1);
    CHECK(last == 0);
    for (unsigned i = 0; i < 4; ++i)
        buffer.push(loud.data(), 480);
    run(2);
    CHECK(last == 20000);
    CHECK(step <= 20000 / 100);
}

void overflow_keeps_the_newest_audio()
{
    static AudioBuffer buffer;
    buffer.reset(8);
    std::vector<int16_t> pcm(size_t(480) * 8);
    for (int16_t n = 1; n <= 60; ++n) // 600 ms into 500 ms
    {
        std::fill(pcm.begin(), pcm.end(), n);
        buffer.push(pcm.data(), 480);
    }
    CHECK(buffer.depth() == AudioBuffer::kCapacity);
    CHECK(buffer.stats().overruns == 10);
    std::vector<int16_t> grain(size_t(kGrain) * 8);
    CHECK(buffer.take(grain.data(), kGrain) == kGrain);
    for (unsigned c = 0; c < 8; ++c)
        CHECK(grain[size_t(kGrain - 1) * 8 + c] == 11);
}
} // namespace

int main()
{
    clean_links_add_no_latency_or_dropouts();
    one_stall_costs_one_gap_and_no_lasting_latency();
    repeated_stalls_grow_the_reserve_and_calm_shrinks_it();
    a_quiet_pc_does_not_grow_the_reserve();
    pauses_do_not_hide_a_bad_link();
    a_bad_link_beats_the_old_flush();
    clock_drift_never_accumulates();
    trims_and_gaps_are_smooth();
    overflow_keeps_the_newest_audio();
    std::puts("Audio buffer checks PASS");
}
