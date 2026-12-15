/* ps5-native-app-boilerplate - Per-controller DualSense speaker workers.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ps5_speaker.hpp"
#include <atomic>
#include <pthread.h>
#include <time.h>
extern "C"
{
    int32_t sceAudioOutInit(void);
    int32_t sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t frames,
                            uint32_t frequency, uint32_t format);
    int32_t sceAudioOutOutput(int32_t handle, const void *samples);
    int32_t sceAudioOutClose(int32_t handle);
}
namespace prosperolight::speaker
{
namespace
{
// Public AudioOut ABI: port type 4 is the controller speaker, format 0 is S16 mono.
constexpr int32_t PadSpeakerPort = 4, MonoS16 = 0;
constexpr uint64_t IdleUs = 2000;
// A reconnect disables and reconfigures the same user within milliseconds. The
// system allows one pad speaker port per user and may release a closed one
// asynchronously, so the port lingers after Disable() and is reused by the next
// stream; a failed open is retried quickly, then once a second.
constexpr uint64_t LingerUs = 3000000, FastRetryUs = 50000, SlowRetryUs = 1000000;
constexpr unsigned FastRetries = 20;
struct Sink
{
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    Stream stream{};
    int32_t user = -1;
    uint64_t epoch = 0, owner = 0;
    std::atomic<uint64_t> ready_epoch{0}, rejected{0};
    uint64_t output_calls = 0, output_errors = 0;
    int open_result = -1, output_result = 0;
    bool started = false, playing = false;
};
// Process lifetime storage: a stalled driver call can never leave a dangling queue.
Sink sinks[Slots];
std::atomic<uint64_t> next_owner{0};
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
void *Worker(void *argument)
{
    auto &sink = *static_cast<Sink *>(argument);
    uint64_t owned_epoch = 0, deadline = 0, remainder = 0, retry_at = 0, linger_until = 0;
    unsigned retries = 0;
    int handle = -1;
    int32_t open_user = -1;
    bool open_now = false;
    alignas(64) int16_t output[Grain]{};
    for (;;)
    {
        pthread_mutex_lock(&sink.mutex);
        const uint64_t epoch = sink.epoch;
        const int32_t user = sink.user;
        pthread_mutex_unlock(&sink.mutex);
        const uint64_t now = Now();
        if (owned_epoch != epoch)
        {
            sink.ready_epoch.store(0);
            owned_epoch = epoch;
            deadline = remainder = retry_at = 0;
            retries = 0;
            open_now = false;
            if (user < 0)
                linger_until = handle >= 0 ? now + LingerUs : 0;
            else if (handle >= 0 && user == open_user)
            {
                // Same controller user: keep the open port for the new owner.
                linger_until = 0;
                pthread_mutex_lock(&sink.mutex);
                sink.open_result = handle;
                if (sink.epoch == epoch)
                    sink.ready_epoch.store(epoch);
                pthread_mutex_unlock(&sink.mutex);
            }
            else
            {
                if (handle >= 0)
                    (void)sceAudioOutClose(handle);
                handle = -1;
                linger_until = 0;
                open_now = true;
            }
        }
        if (handle >= 0 && user < 0 && linger_until && now >= linger_until)
        {
            (void)sceAudioOutClose(handle);
            handle = -1;
            open_user = -1;
            linger_until = 0;
        }
        if (handle < 0 && user >= 0 && (open_now || (retry_at && now >= retry_at)))
        {
            open_now = false;
            (void)sceAudioOutInit();
            handle = sceAudioOutOpen(user, PadSpeakerPort, 0, Grain, 48000, MonoS16);
            open_user = handle >= 0 ? user : -1;
            pthread_mutex_lock(&sink.mutex);
            sink.open_result = handle;
            if (sink.epoch == epoch && handle >= 0)
                sink.ready_epoch.store(epoch);
            pthread_mutex_unlock(&sink.mutex);
            retry_at = 0;
            if (handle < 0)
                retry_at = Now() + (++retries <= FastRetries ? FastRetryUs : SlowRetryUs);
        }
        if (handle < 0 || sink.ready_epoch.load() != epoch)
        {
            Sleep(IdleUs);
            continue;
        }
        pthread_mutex_lock(&sink.mutex);
        const bool render = sink.epoch == owned_epoch && sink.stream.Pop(output);
        sink.playing = render;
        pthread_mutex_unlock(&sink.mutex);
        if (!render)
        {
            deadline = remainder = 0;
            Sleep(IdleUs);
            continue;
        }
        // Absolute sample clock: a blocking driver call consumes the budget,
        // an immediate return waits for the grain's due time instead.
        const uint64_t before = Now();
        if (deadline && before < deadline)
            Sleep(deadline - before);
        if (!deadline)
            deadline = Now();
        const int result = sceAudioOutOutput(handle, output);
        pthread_mutex_lock(&sink.mutex);
        ++sink.output_calls;
        sink.output_result = result;
        if (result < 0)
        {
            ++sink.output_errors;
            sink.stream.Clear();
            sink.playing = false;
        }
        pthread_mutex_unlock(&sink.mutex);
        if (result < 0)
        {
            // The pad speaker can disappear with the controller or system focus;
            // reopen later on the same epoch instead of failing the stream.
            sink.ready_epoch.store(0);
            (void)sceAudioOutClose(handle);
            handle = -1;
            open_user = -1;
            retries = 0;
            retry_at = Now() + FastRetryUs;
            continue;
        }
        remainder += uint64_t(Grain) * 1000000;
        deadline += remainder / 48000;
        remainder %= 48000;
        // Never burst to catch up after a long stall: restart the clock.
        if (Now() > deadline + 60000)
            deadline = remainder = 0;
    }
    return nullptr;
}
} // namespace
void Configure(unsigned slot, int32_t user)
{
    if (slot >= Slots)
        return;
    Sink &s = sinks[slot];
    pthread_mutex_lock(&s.mutex);
    ++s.epoch;
    s.user = user;
    s.owner = 0;
    s.open_result = user >= 0 ? 0 : -1;
    s.ready_epoch.store(0);
    s.stream.Reset();
    s.playing = false;
    if (!s.started && user >= 0)
    {
        pthread_t thread{};
        if (pthread_create(&thread, nullptr, Worker, &s) == 0)
        {
            pthread_detach(thread);
            s.started = true;
        }
        else
            s.open_result = -1;
    }
    pthread_mutex_unlock(&s.mutex);
}
void Disable(unsigned slot)
{
    Configure(slot, -1);
}
void DisableAll()
{
    for (unsigned i = 0; i < Slots; ++i)
        Disable(i);
}
bool Ready(unsigned slot)
{
    return slot < Slots && sinks[slot].ready_epoch.load() != 0;
}
bool AnyReady()
{
    for (unsigned i = 0; i < Slots; ++i)
        if (Ready(i))
            return true;
    return false;
}
bool Pending(unsigned slot)
{
    if (slot >= Slots || Ready(slot))
        return false;
    Sink &s = sinks[slot];
    pthread_mutex_lock(&s.mutex);
    const bool pending = s.user >= 0 && s.open_result == 0;
    pthread_mutex_unlock(&s.mutex);
    return pending;
}
uint64_t Bind(unsigned slot)
{
    if (slot >= Slots)
        return 0;
    // Seed once from the clock so a restarted app never reuses earlier owners.
    uint64_t unseeded = 0;
    next_owner.compare_exchange_strong(unseeded, Now() << 12);
    uint64_t owner = next_owner.fetch_add(1) + 1;
    if (!owner)
        owner = next_owner.fetch_add(1) + 1;
    Sink &s = sinks[slot];
    pthread_mutex_lock(&s.mutex);
    s.owner = owner;
    s.stream.Reset();
    pthread_mutex_unlock(&s.mutex);
    return owner;
}
void Push(unsigned slot, uint64_t owner, uint32_t generation, uint32_t, uint64_t position,
          uint16_t flags, const uint8_t *pcm, unsigned frames)
{
    if (slot >= Slots)
        return;
    Sink &s = sinks[slot];
    if (!Ready(slot) || !owner)
    {
        ++s.rejected;
        return;
    }
    // Short critical section: the worker only copies one grain under this lock.
    pthread_mutex_lock(&s.mutex);
    if (owner != s.owner || !s.stream.Push(generation, position, flags, pcm, frames))
        ++s.rejected;
    pthread_mutex_unlock(&s.mutex);
}
Statistics GetStatistics(unsigned slot)
{
    if (slot >= Slots)
        return {};
    Sink &s = sinks[slot];
    pthread_mutex_lock(&s.mutex);
    Statistics r{};
    r.received = s.stream.received;
    r.duplicate = s.stream.duplicate;
    r.gaps = s.stream.gaps;
    r.filled = s.stream.filled;
    r.trimmed = s.stream.trimmed;
    r.underruns = s.stream.underruns;
    r.resets = s.stream.resets;
    r.output_calls = s.output_calls;
    r.output_errors = s.output_errors;
    r.owner = s.owner;
    r.open_result = s.open_result;
    r.output_result = s.output_result;
    r.playing = s.playing;
    pthread_mutex_unlock(&s.mutex);
    r.rejected = s.rejected.load();
    r.ready = Ready(slot);
    return r;
}
} // namespace prosperolight::speaker
