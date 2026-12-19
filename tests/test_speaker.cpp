/* ps5-native-app-boilerplate - DualSense speaker jitter buffer and worker checks.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ps5_speaker.hpp"
#include <ControllerSpeakerPcm.h>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
using namespace prosperolight::speaker;
static std::atomic<bool> fail_open{false}, fail_output{false};
static std::atomic<int> opens{0}, closes{0};
static std::mutex records_mutex;
static std::vector<std::array<int16_t, Grain>> records;
extern "C"
{
    int32_t sceAudioOutInit(void)
    {
        return 0;
    }
    int32_t sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t hz,
                            uint32_t format)
    {
        // Pad speaker port, mono S16 at 48 kHz in 256-frame grains.
        assert(type == 4 && index == 0 && grain == Grain && hz == 48000 && format == 0);
        ++opens;
        return fail_open ? -9 : user + 100;
    }
    int32_t sceAudioOutClose(int32_t)
    {
        ++closes;
        return 0;
    }
    int32_t sceAudioOutOutput(int32_t, const void *pcm)
    {
        if (fail_output)
            return -3;
        std::array<int16_t, Grain> grain{};
        std::memcpy(grain.data(), pcm, sizeof(grain));
        std::lock_guard lock(records_mutex);
        records.push_back(grain);
        return 0;
    }
}
static std::array<uint8_t, PacketFrames * 4> block(int16_t left, int16_t right)
{
    std::array<uint8_t, PacketFrames * 4> pcm{};
    for (unsigned i = 0; i < PacketFrames; ++i)
    {
        std::memcpy(&pcm[i * 4], &left, 2);
        std::memcpy(&pcm[i * 4 + 2], &right, 2);
    }
    return pcm;
}
template <class Predicate> static bool wait_for(Predicate predicate)
{
    for (int i = 0; i < 2000; ++i)
    {
        if (predicate())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}
static void test_stream()
{
    static Stream stream;
    stream.Reset();
    int16_t out[Grain];
    const auto pcm = block(1000, 3000);
    // Not primed: silence and no output.
    assert(stream.Push(7, 0, 0, pcm.data(), PacketFrames));
    assert(!stream.Pop(out) && out[0] == 0);
    uint64_t position = PacketFrames;
    while (stream.count < PrimeFrames)
    {
        assert(stream.Push(7, position, 0, pcm.data(), PacketFrames));
        position += PacketFrames;
    }
    assert(stream.Pop(out) && out[0] == 2000 && out[Grain - 1] == 2000); // mono mix
    // Duplicates and older blocks are dropped.
    assert(!stream.Push(7, 0, 0, pcm.data(), PacketFrames) && stream.duplicate == 1);
    // A short gap keeps the timeline with silence.
    const unsigned before = stream.count;
    assert(stream.Push(7, position + 240, 0, pcm.data(), PacketFrames));
    assert(stream.gaps == 1 && stream.filled == 240 && stream.count == before + 480);
    position += 480;
    // A long gap re-primes.
    position += MaxGapFrames + 1;
    assert(stream.Push(7, position, 0, pcm.data(), PacketFrames));
    assert(stream.gaps == 2 && stream.count == PacketFrames && !stream.primed);
    position += PacketFrames;
    // A new generation or a discontinuity restarts the queue.
    assert(stream.Push(8, 12345, 0, pcm.data(), PacketFrames) && stream.resets == 1);
    assert(stream.Push(8, 99, FlagDiscontinuity, pcm.data(), PacketFrames) && stream.resets == 2);
    assert(stream.count == PacketFrames);
    // Latency stays bounded when the consumer stalls.
    position = 99 + PacketFrames;
    for (unsigned i = 0; i < 40; ++i, position += PacketFrames)
        assert(stream.Push(8, position, 0, pcm.data(), PacketFrames));
    assert(stream.count <= MaxFrames && stream.trimmed > 0);
    // Draining past the end pads one grain and returns to priming.
    while (stream.Pop(out))
    {
    }
    assert(stream.underruns == 1 && stream.count == 0 && !stream.primed);
    // Invalid blocks never enter the queue.
    assert(!stream.Push(0, 0, 0, pcm.data(), PacketFrames));
    assert(!stream.Push(8, position, 0, nullptr, PacketFrames));
    assert(!stream.Push(8, position, 0, pcm.data(), PacketFrames + 1));
}
static void test_worker()
{
    Configure(0, 5);
    assert(wait_for([] { return Ready(0); }) && AnyReady() && opens == 1);
    const auto pcm = block(-400, 400);
    // Nothing plays before the slot is bound to a host allocation.
    Push(0, 1, 3, 0, 0, 0, pcm.data(), PacketFrames);
    assert(GetStatistics(0).rejected == 1);
    const uint64_t owner = Bind(0), next = Bind(1);
    assert(owner && next && owner != next && GetStatistics(0).owner == owner);
    Push(0, owner + 1, 3, 0, 0, 0, pcm.data(), PacketFrames); // other owner
    assert(GetStatistics(0).rejected == 2);
    for (unsigned i = 0; i < 12; ++i)
        Push(0, owner, 3, i, uint64_t(i) * PacketFrames, 0, pcm.data(), PacketFrames);
    assert(wait_for([] { return GetStatistics(0).output_calls >= 4; }));
    {
        std::lock_guard lock(records_mutex);
        assert(!records.empty() && records.front()[0] == 0); // (-400 + 400) / 2
    }
    // Output failure closes the port and retries later on the same epoch.
    fail_output = true;
    for (unsigned i = 12; i < 24; ++i)
        Push(0, owner, 3, i, uint64_t(i) * PacketFrames, 0, pcm.data(), PacketFrames);
    assert(wait_for([] { return GetStatistics(0).output_errors >= 1 && !Ready(0); }));
    fail_output = false;
    assert(wait_for([] { return Ready(0); }) && opens == 2);
    // Disabling closes the port and withdraws readiness.
    Disable(0);
    assert(wait_for([] { return !Ready(0) && !Pending(0); }));
    // A failed open is reported and retried without readiness.
    fail_open = true;
    Configure(1, 6);
    assert(wait_for([] { return GetStatistics(1).open_result < 0; }) && !Ready(1));
    fail_open = false;
    assert(wait_for([] { return Ready(1); }));
    DisableAll();
    assert(wait_for([] { return !AnyReady(); }));
}
static void test_wire()
{
    uint8_t binding[ML_SPEAKER_BIND_SIZE]{};
    assert(MlSpeakerPcmBuildBinding(binding, sizeof(binding), 3, 0x0102030405060708ull));
    assert(binding[3] == 16 && MlSpeakerRead32(binding + 4) == ML_SPEAKER_BIND_MAGIC);
    assert(MlSpeakerRead16(binding + 8) == 3 && MlSpeakerRead16(binding + 10) == 1);
    assert(MlSpeakerRead64(binding + 12) == 0x0102030405060708ull);
    assert(!MlSpeakerPcmBuildBinding(binding, sizeof(binding), 3, 0));
    std::vector<uint8_t> packet(ML_SPEAKER_PCM_HEADER_SIZE + PacketFrames * 4);
    packet[0] = 2;
    packet[1] = 1;
    MlSpeakerWrite16(&packet[2], 1);
    MlSpeakerWrite32(&packet[4], 9);
    MlSpeakerWrite16(&packet[20], PacketFrames);
    MlSpeakerWrite64(&packet[24], 77);
    assert(MlSpeakerPcmValidate(packet.data(), packet.size()));
    MlSpeakerWrite64(&packet[24], 0); // owner is mandatory
    assert(!MlSpeakerPcmValidate(packet.data(), packet.size()));
    MlSpeakerWrite64(&packet[24], 77);
    assert(!MlSpeakerPcmValidate(packet.data(), packet.size() - 4));
    packet[0] = 1; // version 1 is rejected
    assert(!MlSpeakerPcmValidate(packet.data(), packet.size()));
}
static void test_volume()
{
    assert(Mix(1000, 2000, 100) == 1500);
    assert(Mix(1000, 2000, 50) == 750);
    assert(Mix(1000, 1000, 0) == 0);
    // Amplification saturates instead of wrapping.
    assert(Mix(20000, 20000, 200) == 32767);
    assert(Mix(-20000, -20000, 200) == -32768);
    assert(Mix(1000, 1000, 999) == 2000);
    Stream stream;
    stream.volume = 50;
    std::array<uint8_t, PacketFrames * 4> pcm{};
    for (unsigned i = 0; i < PacketFrames; ++i)
    {
        const int16_t left = 4000, right = 2000;
        std::memcpy(&pcm[i * 4], &left, 2);
        std::memcpy(&pcm[i * 4 + 2], &right, 2);
    }
    for (unsigned block = 0; block * PacketFrames < PrimeFrames + Grain; ++block)
        assert(stream.Push(1, uint64_t(block) * PacketFrames, 0, pcm.data(), PacketFrames));
    std::array<int16_t, Grain> out{};
    assert(stream.Pop(out.data()));
    for (int16_t sample : out)
        assert(sample == 1500);
    SetVolume(500);
    assert(Volume() == VolumeMax);
    SetVolume(VolumeDefault);
    assert(Volume() == VolumeDefault);
}

int main()
{
    test_volume();
    test_stream();
    test_wire();
    test_worker();
    printf("DualSense speaker buffer / worker checks PASS\n");
}
