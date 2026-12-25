/*
 * ps5-native-app-boilerplate - ProsperoLight: reconnecting after a network drop (#228).
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Why a stream ended, whether to resume it, and for how long. Nothing here
 * touches the console or the network: the stream says what happened, main.cpp
 * asks what to do next, and the same code runs in the PC tests.
 */
#pragma once

#include "Limelight.h"

#include <cstdint>

namespace moonlight::reconnect
{
constexpr std::uint64_t kSecondUs = 1000000;
constexpr std::uint64_t kWindowUs = 60 * kSecondUs; // how long one drop is worked on
constexpr std::uint64_t kDropPeriodUs = 300 * kSecondUs;
constexpr unsigned kDropsMax = 3;                         // reconnected in that period, then stop
constexpr std::uint64_t kCommandGraceUs = 30 * kSecondUs; // a PC command may have ended it
constexpr std::uint64_t kCancelHoldUs = 600000;           // Circle, held this long, gives up

enum class End : std::uint32_t
{
    Finished,     // the PC ended the stream normally, or nothing went wrong
    Player,       // disconnect, quit, idle timer, cancel
    Lost,         // the network failed while a stream was playing
    ResumeFailed, // resuming did not work this time; it may on the next try
    GameClosed,   // the PC answers, but the game is not the running app any more
    HostError,    // the PC refused, or stopped for a reason of its own
    Local,        // the decoder, the display or another part of this console failed
    NeverStarted, // a first connection that never showed a picture
};

struct Facts
{
    bool resuming = false;       // this run was to resume a dropped stream
    bool player_stopped = false; // by any of the player's ways out
    bool local_failure = false;
    bool game_closed = false;
    bool refused = false;      // the PC answered, and trying again cannot help
    bool host_reached = false; // set-up got as far as talking to the PC
    bool had_picture = false;
    bool command_ran = false; // a PC command within kCommandGraceUs
    bool terminated = false;  // the connection ended by itself, with this error
    int error = 0;
};

// moonlight-common-c gives -1 or the socket's errno for a lost connection. The
// PC's own reasons are the ML_ERROR_* values and large NVST codes.
constexpr bool network_error(int error)
{
    return error == -1 || error == ML_ERROR_NO_VIDEO_FRAME || (error > 0 && error < 1000);
}

constexpr End classify(const Facts &f)
{
    if (f.player_stopped)
        return End::Player;
    if (f.game_closed)
        return End::GameClosed;
    if (f.local_failure)
        return End::Local;
    if (f.refused)
        return End::HostError;
    if (!f.had_picture)
    {
        if (!f.resuming)
            return End::NeverStarted;
        if (!f.host_reached)
            return End::Local;
        if (f.terminated &&
            (f.error == ML_ERROR_PROTECTED_CONTENT || f.error == ML_ERROR_FRAME_CONVERSION))
            return End::HostError;
        return End::ResumeFailed;
    }
    if (!f.terminated || f.error == ML_ERROR_GRACEFUL_TERMINATION)
        return End::Finished;
    // A command such as sleep takes the PC away on purpose.
    return network_error(f.error) && !f.command_ran ? End::Lost : End::HostError;
}

// One game, from the launcher until it is back: which ends to resume from.
class Tracker
{
  public:
    // True when the stream is to be resumed, until deadline_us().
    constexpr bool next(End end, bool enabled, std::uint64_t now_us)
    {
        if (end == End::ResumeFailed)
            return deadline_us_ != 0 && now_us < deadline_us_;
        if (end != End::Lost || !enabled)
            return false;
        unsigned recent = 0;
        for (unsigned i = 0; i < count_; ++i)
            if (now_us - drops_[i] < kDropPeriodUs)
                drops_[recent++] = drops_[i];
        count_ = recent;
        if (count_ == kDropsMax)
            return false;
        drops_[count_++] = now_us;
        deadline_us_ = now_us + kWindowUs;
        return true;
    }
    constexpr std::uint64_t deadline_us() const
    {
        return deadline_us_;
    }

  private:
    std::uint64_t drops_[kDropsMax] = {};
    unsigned count_ = 0;
    std::uint64_t deadline_us_ = 0;
};

// The part of the time that is left, for the bar: 1 to 0.
constexpr float remaining(std::uint64_t now_us, std::uint64_t deadline_us)
{
    if (now_us >= deadline_us)
        return 0.0f;
    const float left = static_cast<float>(deadline_us - now_us) / static_cast<float>(kWindowUs);
    return left > 1.0f ? 1.0f : left;
}

// Circle gives up only when it is pressed anew and held: the player may have been
// holding or tapping it in the game when the picture stopped.
class HoldToCancel
{
  public:
    constexpr bool update(bool down, std::uint64_t now_us)
    {
        if (!down)
        {
            released_ = true;
            since_us_ = 0;
            return false;
        }
        if (!released_)
            return false;
        if (!since_us_)
            since_us_ = now_us ? now_us : 1;
        return now_us - since_us_ >= kCancelHoldUs;
    }

  private:
    bool released_ = false;
    std::uint64_t since_us_ = 0;
};
} // namespace moonlight::reconnect
