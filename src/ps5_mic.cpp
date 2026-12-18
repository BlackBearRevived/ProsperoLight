/* ps5-native-app-boilerplate - DualSense microphone passthrough to Vibepollo.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * One worker captures the player's microphone through AudioIn, encodes 20 ms Opus
 * frames and sends them as Vibepollo's controller microphone packets (0x5603). The
 * host plays them on its virtual DualSense's microphone, so the PC sees the sound on
 * "DualSense Wireless Controller", as with a DualSense plugged into it.
 */
#include "ps5_mic.hpp"
#include "ControllerDualSenseAudio.h"
#include "Limelight.h"
#include <atomic>
#include <opus.h>
#include <pthread.h>
#include <time.h>
extern "C"
{
    int32_t sceAudioInInit(void);
    int32_t sceAudioInOpen(int32_t user, uint32_t type, uint32_t index, uint32_t frames,
                           uint32_t frequency, uint32_t format);
    int32_t sceAudioInInput(int32_t handle, void *samples);
    int32_t sceAudioInClose(int32_t handle);
}
namespace prosperolight::mic
{
namespace
{
// AudioIn purpose 1 ("general") and format 0 (S16 mono); see docs/DUALSENSE.md.
// The call blocks for each 16 ms block.
constexpr uint32_t InputGeneral = 1, MonoS16 = 0;
constexpr uint64_t RetryUs = 1000000, StopPollUs = 10000;

pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_t thread{};
bool running = false;
std::atomic<bool> stop{false}, muted{false};
std::atomic<unsigned> volume{VolumeDefault};
int32_t user = -1;
uint8_t controller = 0;
Statistics statistics{};

uint64_t Now()
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000000 + t.tv_nsec / 1000;
}
void Sleep(uint64_t us)
{
    timespec t{static_cast<time_t>(us / 1000000), static_cast<long>((us % 1000000) * 1000)};
    nanosleep(&t, nullptr);
}
template <typename Change> void Update(Change &&change)
{
    pthread_mutex_lock(&lock);
    change(statistics);
    pthread_mutex_unlock(&lock);
}
void SetState(State state)
{
    Update([state](Statistics &s) { s.state = state; });
}
// Waits up to `us`, returning early when asked to stop.
bool WaitUnlessStopped(uint64_t us)
{
    const uint64_t until = Now() + us;
    while (!stop.load(std::memory_order_acquire))
    {
        const uint64_t now = Now();
        if (now >= until)
            return true;
        Sleep(until - now < StopPollUs ? until - now : StopPollUs);
    }
    return false;
}

void *Worker(void *)
{
    int error = OPUS_OK;
    OpusEncoder *encoder = opus_encoder_create(CaptureRate, 1, OPUS_APPLICATION_VOIP, &error);
    if (!encoder || error != OPUS_OK)
    {
        Update(
            [error](Statistics &s)
            {
                s.state = State::Failed;
                s.encode_errors = 1;
                s.open_result = error;
            });
        return nullptr;
    }
    opus_encoder_ctl(encoder, OPUS_SET_BITRATE(Bitrate));
    opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(5));

    Framer framer;
    uint32_t sequence = 0;
    int handle = -1;
    int reported_mute = -1; // the mute state the host was last told
    alignas(64) int16_t block[CaptureBlock];
    unsigned char packet[MaxPacket];

    while (!stop.load(std::memory_order_acquire))
    {
        const bool is_muted = muted.load(std::memory_order_acquire);
        if (int(is_muted) != reported_mute)
        {
            // The host returns silence while muted and drops what it buffered.
            if (LiSendDualSenseAudioStatusEvent(controller, is_muted ? ML_DS_AUDIO_MIC_MUTED : 0) ==
                0)
                reported_mute = is_muted;
        }
        if (is_muted)
        {
            // Release the input while muted: the console shows no capture and the
            // next unmute starts from fresh audio.
            if (handle >= 0)
            {
                (void)sceAudioInClose(handle);
                handle = -1;
            }
            framer.Reset();
            opus_encoder_ctl(encoder, OPUS_RESET_STATE);
            SetState(State::Muted);
            WaitUnlessStopped(StopPollUs * 2);
            continue;
        }
        if (handle < 0)
        {
            SetState(State::Opening);
            (void)sceAudioInInit(); // another component may have initialized it already
            handle = sceAudioInOpen(user, InputGeneral, 0, CaptureBlock, CaptureRate, MonoS16);
            Update([handle](Statistics &s) { s.open_result = handle; });
            if (handle < 0)
            {
                SetState(State::Failed);
                WaitUnlessStopped(RetryUs);
                continue;
            }
            framer.Reset();
            SetState(State::Sending);
        }
        const int result = sceAudioInInput(handle, block);
        if (result < 0)
        {
            // The input can go away with the controller or a change of device: reopen.
            Update([result](Statistics &s) { s.input_result = result; });
            (void)sceAudioInClose(handle);
            handle = -1;
            SetState(State::Failed);
            WaitUnlessStopped(RetryUs);
            continue;
        }
        Update([](Statistics &s) { ++s.blocks; });
        if (muted.load(std::memory_order_acquire))
            continue; // muted during the read: never send that block
        framer.Push(block, CaptureBlock, volume.load(std::memory_order_relaxed),
                    [&](const int16_t *frame)
                    {
                        const opus_int32 bytes =
                            opus_encode(encoder, frame, FrameSamples, packet, MaxPacket);
                        if (bytes <= 0)
                        {
                            Update([](Statistics &s) { ++s.encode_errors; });
                            return;
                        }
                        const int sent =
                            LiSendControllerMicAudio(controller, sequence++, WireSamples, packet,
                                                     static_cast<uint16_t>(bytes));
                        Update(
                            [&](Statistics &s)
                            {
                                ++s.frames;
                                s.peak = framer.peak;
                                s.send_result = sent;
                                if (sent == 0)
                                {
                                    ++s.sent;
                                    s.bytes += static_cast<uint64_t>(bytes);
                                }
                                else
                                    ++s.send_errors;
                                if (sent == LI_ERR_UNSUPPORTED)
                                    s.state = State::Unsupported;
                            });
                    });
    }
    if (handle >= 0)
        (void)sceAudioInClose(handle);
    opus_encoder_destroy(encoder);
    return nullptr;
}
} // namespace

void Start(int32_t player, uint8_t host_controller)
{
    Stop();
    pthread_mutex_lock(&lock);
    user = player;
    controller = host_controller;
    statistics = Statistics{};
    statistics.state = State::Opening;
    statistics.volume = volume.load();
    stop.store(false, std::memory_order_release);
    // New threads inherit the creator's CPU mask: the stream's "other" cores.
    running = player >= 0 && pthread_create(&thread, nullptr, Worker, nullptr) == 0;
    if (!running)
        statistics.state = State::Failed;
    pthread_mutex_unlock(&lock);
}

void Stop()
{
    pthread_mutex_lock(&lock);
    const bool join = running;
    running = false;
    pthread_mutex_unlock(&lock);
    if (!join)
        return;
    stop.store(true, std::memory_order_release);
    // AudioIn returns each block within 16 ms, so the worker notices promptly.
    pthread_join(thread, nullptr);
    Update([](Statistics &s) { s.state = State::Off; });
}

bool Active()
{
    pthread_mutex_lock(&lock);
    const bool active = running;
    pthread_mutex_unlock(&lock);
    return active;
}

void SetMuted(bool value)
{
    muted.store(value, std::memory_order_release);
}

bool Muted()
{
    return muted.load(std::memory_order_acquire);
}

void SetVolume(unsigned percent)
{
    const unsigned value = percent > VolumeMax ? VolumeMax : percent;
    volume.store(value, std::memory_order_relaxed);
    Update([value](Statistics &s) { s.volume = value; });
}

unsigned Volume()
{
    return volume.load(std::memory_order_relaxed);
}

Statistics GetStatistics()
{
    pthread_mutex_lock(&lock);
    const Statistics copy = statistics;
    pthread_mutex_unlock(&lock);
    return copy;
}

const char *StateName(State state)
{
    switch (state)
    {
    case State::Off:
        return "off";
    case State::Opening:
        return "opening";
    case State::Sending:
        return "sending";
    case State::Muted:
        return "muted";
    case State::Unsupported:
        return "unsupported";
    case State::Failed:
        return "failed";
    }
    return "unknown";
}
} // namespace prosperolight::mic
