/* ps5-native-app-boilerplate - DualSense microphone passthrough to Vibepollo.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <cstdint>
#include <cstdlib>
namespace prosperolight::mic
{
// AudioIn gives the signed-in user's microphone (the DualSense's own, or a headset on
// it) as 16 kHz mono S16 in 256-frame (16 ms) blocks. Opus frames are 20 ms: 320
// samples here, which the host decodes as 960 samples at 48 kHz.
constexpr unsigned CaptureRate = 16000, CaptureBlock = 256;
constexpr unsigned FrameSamples = 320, WireSamples = 960;
// Opus SILK wideband voice; the host's limit is 512 bytes a packet.
constexpr unsigned Bitrate = 32000, MaxPacket = 512;
// Volume in percent of the console's level: 0 sends silence, above 100 amplifies
// and the limiter bends peaks instead of clipping them.
constexpr unsigned VolumeMax = 200, VolumeDefault = 100, VolumeStep = 10;
// Above this level the limiter starts to compress, approaching full scale smoothly.
constexpr int32_t LimitKnee = 24576;

/* One sample at `volume` percent. Up to the knee the gain is linear; above it the
 * excess is compressed with x / (1 + x) so it never reaches full scale. */
inline int16_t Gain(int16_t sample, unsigned volume)
{
    if (volume == 100)
        return sample;
    if (volume > VolumeMax)
        volume = VolumeMax;
    const int32_t scaled = int32_t(sample) * int32_t(volume) / 100;
    const int32_t magnitude = std::abs(scaled);
    if (magnitude <= LimitKnee)
        return static_cast<int16_t>(scaled);
    constexpr int32_t room = 32767 - LimitKnee;
    const int32_t over = magnitude - LimitKnee;
    // over * room / (over + room) < room, so the result stays below 32767.
    const int32_t limited =
        LimitKnee + static_cast<int32_t>(int64_t(over) * room / (int64_t(over) + room));
    return static_cast<int16_t>(scaled < 0 ? -limited : limited);
}

/* Collects capture blocks into 20 ms frames with the volume applied, and tracks the
 * level. Pure, so the host tests drive it with any block sizes. */
struct Framer
{
    int16_t frame[FrameSamples]{};
    unsigned count = 0;
    unsigned peak = 0; // the loudest sample of the last full frame, after the gain

    void Reset()
    {
        count = 0;
        peak = 0;
    }
    // Calls emit(frame) for every frame completed by this block.
    template <typename Emit>
    void Push(const int16_t *block, unsigned samples, unsigned volume, Emit &&emit)
    {
        unsigned running = 0;
        for (unsigned i = 0; i < samples; ++i)
        {
            const int16_t value = Gain(block[i], volume);
            frame[count++] = value;
            const unsigned magnitude = static_cast<unsigned>(std::abs(int32_t(value)));
            if (magnitude > running)
                running = magnitude;
            if (count == FrameSamples)
            {
                peak = running;
                running = 0;
                emit(static_cast<const int16_t *>(frame));
                count = 0;
            }
        }
    }
};

/* What the microphone is doing, for the statistics and the stream menu. */
enum class State : uint8_t
{
    Off,         // not enabled for this stream
    Opening,     // waiting for the console's audio input
    Sending,     // capturing and sending
    Muted,       // muted from the stream menu: nothing is captured or sent
    Unsupported, // the PC's connection cannot carry it (not Sunshine, or not encrypted)
    Failed,      // the audio input or the encoder could not be opened
};

struct Statistics
{
    State state;
    uint64_t blocks, frames, sent, send_errors, encode_errors, bytes;
    int open_result, input_result, send_result;
    unsigned peak, volume;
};

// Starts capture for `user` (the signed-in player) as host controller `controller`.
// Call after the connection is up; packets go out through moonlight-common-c.
void Start(int32_t user, uint8_t controller);
// Stops capture and joins the worker. Safe to call when not started.
void Stop();
bool Active();
// Mute keeps the worker but discards every block and tells the host.
void SetMuted(bool muted);
bool Muted();
void SetVolume(unsigned percent);
unsigned Volume();
Statistics GetStatistics();
const char *StateName(State state);
} // namespace prosperolight::mic
