/*
 * ps5-native-app-boilerplate / ProsperoLight - Adaptive stream audio buffer.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace moonlight
{
// Decoded 48 kHz S16 PCM between the network and AudioOut. The output side always gets a
// full grain, so the hardware clock never stops. All times are counted in output frames.
//
// "Reserve" is the PCM still queued at the emptiest point between two arrivals. It starts
// at 5 ms, grows only when dropouts repeat, and shrinks again once they stop. PCM beyond
// it is latency nobody needs: a stall's leftovers are skipped once, inside the dropout the
// player already heard, and slower build-up is trimmed a few milliseconds at a time.
//
// Hosts also stop sending while nothing plays on the PC. That empties the buffer too, but
// no reserve could have filled the gap: a gap grows it only if its audio arrived late.
//
// Not thread-safe: the caller locks around push() and take().
class AudioBuffer
{
  public:
    static constexpr uint32_t kMaxChannels = 8;
    static constexpr uint32_t kCapacity = 24000;             // 500 ms
    static constexpr uint32_t kMinReserve = 240;             // 5 ms
    static constexpr uint32_t kMaxReserve = 7200;            // 150 ms
    static constexpr uint32_t kMaxGrowth = 1920;             // 40 ms per dropout
    static constexpr uint32_t kBurst = 480;                  // hosts send 10 ms at a time
    static constexpr uint32_t kFade = 128;                   // 2.7 ms
    static constexpr uint32_t kSettle = 1200;                // a stall's late packets land in this
    static constexpr uint32_t kMissing = 960;                // 20 ms: the coarsest host packet
    static constexpr uint32_t kTrimWindow = 24000;           // look for unused PCM every 500 ms
    static constexpr uint32_t kTrimSlack = 120;              // leave this much alone
    static constexpr uint32_t kTrimMax = 480;                // most removed per window
    static constexpr uint64_t kRepeatWindow = 48000ull * 10; // dropouts this close grow it
    static constexpr uint64_t kCalm = 48000ull * 30;         // quiet time before shrinking
    static constexpr uint64_t kRelaxEvery = 48000ull * 10;   // then 5 ms per step

    struct Stats
    {
        uint64_t silent_frames{};  // played as silence after the first sound
        uint64_t trimmed_frames{}; // skipped to remove latency
        uint64_t paused_frames{};  // the part of silent_frames that was never sent, or lost
        uint32_t underruns{}, pauses{}, trims{}, overruns{};
        uint32_t depth_high_water{}, reserve_high_water{kMinReserve};
    };

    void reset(uint32_t channels)
    {
        // Field by field: a temporary would put the whole ring on the stack.
        last_.fill(0);
        clock_ = last_gap_ = last_relax_ = 0;
        channels_ = std::clamp<uint32_t>(channels, 1, kMaxChannels);
        head_ = count_ = gap_ = settle_ = 0;
        reserve_ = kMinReserve;
        playing_ = started_ = judging_ = false;
        blend_in_ = true; // the first sound fades in from silence
        stats_ = Stats{};
        restart_window();
    }

    uint32_t depth() const
    {
        return count_;
    }
    uint32_t reserve() const
    {
        return reserve_;
    }
    const Stats &stats() const
    {
        return stats_;
    }

    void push(const int16_t *pcm, uint32_t frames)
    {
        if (frames > kCapacity)
        {
            pcm += size_t(frames - kCapacity) * channels_;
            frames = kCapacity;
        }
        if (count_ + frames > kCapacity)
        {
            const uint32_t lost = count_ + frames - kCapacity;
            discard(lost);
            stats_.trimmed_frames += lost;
            ++stats_.overruns;
            blend_in_ = true;
        }
        for (uint32_t i = 0; i < frames; ++i)
            std::memcpy(at(count_ + i), &pcm[size_t(i) * channels_], frame_bytes());
        count_ += frames;
        stats_.depth_high_water = std::max(stats_.depth_high_water, count_);
    }

    // Writes exactly `frames` frames and returns how many came from the stream.
    uint32_t take(int16_t *out, uint32_t frames)
    {
        clock_ += frames;
        relax();
        if (!playing_)
        {
            if (count_ < std::max(reserve_ + kBurst, frames))
            {
                silence(out, 0, frames);
                return 0;
            }
            resume();
        }
        if (count_ < frames)
        {
            // Leave room to fade out inside this grain.
            const uint32_t available = std::min(count_, frames - std::min(frames, kFade));
            copy_out(out, available);
            judge_gap(); // it ran dry again before the last gap was judged
            playing_ = false;
            gap_ = 0;
            ++stats_.underruns;
            silence(out, available, frames);
            return available;
        }
        if (settle_ > 0)
        {
            settle_ -= std::min(settle_, frames);
            if (settle_ == 0)
            {
                judge_gap();
                const uint32_t wanted = std::max(reserve_ + kBurst, frames + kFade);
                if (count_ > wanted + kTrimSlack)
                    skip(count_ - wanted);
                restart_window();
            }
        }
        copy_out(out, frames);
        trim_unused(frames);
        return frames;
    }

  private:
    size_t frame_bytes() const
    {
        return channels_ * sizeof(int16_t);
    }
    int16_t *at(uint32_t offset)
    {
        return &ring_[size_t((head_ + offset) % kCapacity) * channels_];
    }
    void discard(uint32_t frames)
    {
        head_ = (head_ + frames) % kCapacity;
        count_ -= frames;
    }
    static int16_t mix(int32_t from, int32_t to, uint32_t step, uint32_t steps)
    {
        return static_cast<int16_t>(
            (from * int32_t(steps - step) + to * int32_t(step)) / int32_t(steps));
    }

    // Jump ahead, crossfading the PCM being left into the PCM being joined.
    void skip(uint32_t frames)
    {
        const uint32_t fade = std::min(kFade, count_ - frames);
        for (uint32_t i = 0; i < fade; ++i)
        {
            const int16_t *from = at(i);
            int16_t *to = at(frames + i);
            for (uint32_t c = 0; c < channels_; ++c)
                to[c] = mix(from[c], to[c], i + 1, fade + 1);
        }
        discard(frames);
        stats_.trimmed_frames += frames;
        ++stats_.trims;
    }

    void copy_out(int16_t *out, uint32_t frames)
    {
        for (uint32_t i = 0; i < frames; ++i)
            std::memcpy(&out[size_t(i) * channels_], at(i), frame_bytes());
        if (frames == 0)
            return;
        discard(frames);
        if (blend_in_)
        {
            const uint32_t fade = std::min(kFade, frames);
            for (uint32_t i = 0; i < fade; ++i)
                for (uint32_t c = 0; c < channels_; ++c)
                    out[i * channels_ + c] = mix(last_[c], out[i * channels_ + c], i + 1, fade + 1);
            blend_in_ = false;
        }
        std::memcpy(last_.data(), &out[size_t(frames - 1) * channels_], frame_bytes());
    }

    // Fill out[from, frames) with silence, ramping down from the last sample played.
    void silence(int16_t *out, uint32_t from, uint32_t frames)
    {
        const uint32_t count = frames - from;
        std::memset(&out[size_t(from) * channels_], 0, count * frame_bytes());
        const uint32_t fade = std::min(kFade, count);
        for (uint32_t i = 0; i < fade; ++i)
            for (uint32_t c = 0; c < channels_; ++c)
                out[(from + i) * channels_ + c] = mix(last_[c], 0, i + 1, fade + 1);
        last_.fill(0);
        blend_in_ = true;
        gap_ += count;
        if (started_)
            stats_.silent_frames += count;
    }

    void resume()
    {
        playing_ = true;
        settle_ = kSettle;
        restart_window();
        judging_ = started_; // the wait for the first sound is not a gap
        started_ = true;
    }

    // Late audio lands together after the gap, so about as much is queued as the gap lasted.
    // After a pause, or when the packets were lost, only new audio is.
    void judge_gap()
    {
        if (!judging_)
            return;
        judging_ = false;
        if (std::min(gap_, kCapacity) > count_ + kMissing)
        {
            ++stats_.pauses;
            stats_.paused_frames += gap_;
            return;
        }
        // One dropout says nothing about the next; two close together do.
        if (last_gap_ != 0 && clock_ - last_gap_ <= kRepeatWindow)
            reserve_ = std::min(kMaxReserve,
                                reserve_ + std::clamp(gap_, kMinReserve, kMaxGrowth));
        stats_.reserve_high_water = std::max(stats_.reserve_high_water, reserve_);
        last_gap_ = clock_;
    }

    void relax()
    {
        if (!playing_ || reserve_ == kMinReserve || clock_ - last_gap_ < kCalm ||
            clock_ - last_relax_ < kRelaxEvery)
            return;
        reserve_ = std::max(kMinReserve, reserve_ - kMinReserve);
        last_relax_ = clock_;
    }

    void restart_window()
    {
        window_left_ = kTrimWindow;
        window_low_ = kCapacity;
    }

    // PCM that stayed queued for a whole window was never needed.
    void trim_unused(uint32_t frames)
    {
        window_low_ = std::min(window_low_, count_);
        window_left_ -= std::min(window_left_, frames);
        if (window_left_ > 0)
            return;
        if (window_low_ > reserve_ + kTrimSlack)
            skip(std::min(window_low_ - reserve_, kTrimMax));
        restart_window();
    }

    std::array<int16_t, size_t(kCapacity) * kMaxChannels> ring_{};
    std::array<int16_t, kMaxChannels> last_{};
    uint64_t clock_{}, last_gap_{}, last_relax_{};
    uint32_t channels_{2}, head_{}, count_{}, reserve_{kMinReserve};
    uint32_t gap_{}, settle_{}, window_left_{kTrimWindow}, window_low_{kCapacity};
    bool playing_{}, started_{}, judging_{}, blend_in_{};
    Stats stats_{};
};
} // namespace moonlight
