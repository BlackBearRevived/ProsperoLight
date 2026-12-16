/* ps5-native-app-boilerplate - DualSense speaker playback for Vibepollo speaker PCM.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace prosperolight::speaker
{
// Vibepollo sends 240 stereo frames (5 ms) of 48 kHz S16LE per packet: the
// controller endpoint's channels 1/2. The DualSense speaker is mono, so the
// worker mixes them and renders 256-frame grains on AudioOut's pad speaker port.
constexpr unsigned Slots = 4, Grain = 256, PacketFrames = 240;
// 40 ms of priming absorbs network jitter; past 100 ms the oldest audio is
// discarded so a stalled port never builds up a growing delay.
constexpr unsigned PrimeFrames = 1920, MaxFrames = 4800, Capacity = 9600;
// Short gaps are filled with silence to keep the timeline; longer ones re-prime.
constexpr unsigned MaxGapFrames = 960;
constexpr uint16_t FlagDiscontinuity = 1;
// Speaker volume in percent of the host's level: 0 mutes, above 100 amplifies with
// saturation (the controller speaker is quiet next to a TV).
constexpr unsigned VolumeMax = 200, VolumeDefault = 100;

// The mono mix of one stereo frame at `volume` percent, saturated to 16 bits.
inline int16_t Mix(int16_t left, int16_t right, unsigned volume)
{
    const int32_t mono = (int32_t(left) + int32_t(right)) / 2;
    if (volume == 100)
        return static_cast<int16_t>(mono);
    const int32_t scaled = mono * int32_t(volume > VolumeMax ? VolumeMax : volume) / 100;
    return static_cast<int16_t>(scaled > 32767 ? 32767 : scaled < -32768 ? -32768 : scaled);
}

// Pure jitter buffer shared by the native worker and the host tests. Positions
// count stereo frames within one host generation.
struct Stream
{
    int16_t samples[Capacity]{};
    unsigned head = 0, count = 0;
    uint32_t generation = 0;
    uint64_t next_position = 0;
    unsigned volume = VolumeDefault; // applied as blocks arrive
    bool started = false, primed = false;
    uint64_t received = 0, duplicate = 0, gaps = 0, filled = 0, trimmed = 0, underruns = 0,
             resets = 0;

    void Clear()
    {
        head = count = 0;
        primed = false;
    }
    void Reset()
    {
        Clear();
        started = false;
        generation = 0;
        next_position = 0;
    }
    void Append(int16_t value)
    {
        samples[(head + count) % Capacity] = value;
        if (count < Capacity)
            ++count;
        else
            head = (head + 1) % Capacity;
    }
    void Silence(unsigned frames)
    {
        for (unsigned i = 0; i < frames; ++i)
            Append(0);
    }
    // Returns false for a duplicate or out-of-date block.
    bool Push(uint32_t block_generation, uint64_t position, uint16_t flags, const uint8_t *pcm,
              unsigned frames)
    {
        if (!pcm || !frames || frames > PacketFrames || !block_generation)
            return false;
        if (!started || block_generation != generation || (flags & FlagDiscontinuity))
        {
            if (started)
                ++resets;
            Clear();
            started = true;
            generation = block_generation;
            next_position = position;
        }
        if (position < next_position)
        {
            ++duplicate;
            return false;
        }
        if (position > next_position)
        {
            const uint64_t missing = position - next_position;
            ++gaps;
            if (missing <= MaxGapFrames && primed)
            {
                Silence(static_cast<unsigned>(missing));
                filled += missing;
            }
            else
                Clear();
        }
        for (unsigned i = 0; i < frames; ++i)
        {
            int16_t left, right;
            std::memcpy(&left, pcm + i * 4, 2);
            std::memcpy(&right, pcm + i * 4 + 2, 2);
            Append(Mix(left, right, volume));
        }
        next_position = position + frames;
        ++received;
        if (count > MaxFrames)
        {
            const unsigned drop = count - PrimeFrames;
            head = (head + drop) % Capacity;
            count -= drop;
            trimmed += drop;
        }
        return true;
    }
    // Fills one grain. Returns false (and silence) while not primed: the worker
    // then stays idle instead of feeding the port zeros.
    bool Pop(int16_t *output)
    {
        if (!primed)
        {
            if (count < PrimeFrames)
            {
                std::memset(output, 0, Grain * sizeof(int16_t));
                return false;
            }
            primed = true;
        }
        const unsigned take = count < Grain ? count : Grain;
        for (unsigned i = 0; i < take; ++i)
            output[i] = samples[(head + i) % Capacity];
        if (take < Grain)
        {
            std::memset(output + take, 0, (Grain - take) * sizeof(int16_t));
            ++underruns;
            primed = false;
        }
        head = (head + take) % Capacity;
        count -= take;
        return true;
    }
};

struct Statistics
{
    uint64_t received, rejected, duplicate, gaps, filled, trimmed, underruns, resets;
    uint64_t output_calls, output_errors, owner;
    int open_result, output_result;
    bool ready, playing;
};
// Configure/Disable change the desired port owner; AudioOut I/O stays on the
// per-slot worker, never on input or network threads.
void Configure(unsigned slot, int32_t user);
void Disable(unsigned slot);
void DisableAll();
bool Ready(unsigned slot);
bool AnyReady();
// True while a configured port has not reported its open result yet.
bool Pending(unsigned slot);
// Starts a new host allocation for the slot and returns its nonzero owner.
uint64_t Bind(unsigned slot);
void Push(unsigned slot, uint64_t owner, uint32_t generation, uint32_t sequence, uint64_t position,
          uint16_t flags, const uint8_t *pcm, unsigned frames);
Statistics GetStatistics(unsigned slot);
// Applies to every controller from the next block; clamped to VolumeMax.
void SetVolume(unsigned percent);
unsigned Volume();
} // namespace prosperolight::speaker
