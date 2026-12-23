/*
 * ps5-native-app-boilerplate - ProsperoLight idle disconnect.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Decides when a stream has had no input for the time set in PC settings, and
 * what counts as input. Each controller, keyboard and mouse sample passes
 * through the monitor before anything else reads it: resent states, stick
 * drift, controller motion and a finger at rest are not input, and the input
 * that cancels the countdown is taken out of the sample until it is released.
 *
 * Owned by the stream's input loop; nothing here is shared between threads.
 */
#pragma once
#include "ps5_dualsense.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>

namespace prosperolight::idle
{
// "Disconnect when idle", in minutes; the preference keeps the index.
inline constexpr unsigned kMinutes[] = {0, 10, 20, 30, 60, 120};
inline constexpr unsigned kTimeoutCount = static_cast<unsigned>(std::size(kMinutes));
inline constexpr std::uint64_t kSecondUs = 1000000;
inline constexpr std::uint64_t kCountdownUs = 60 * kSecondUs;

// How far a stick or trigger (0..255) and a finger (touchpad units, about 1920
// across) move from where they last counted before they count again.
inline constexpr int kAnalogThreshold = 24;
inline constexpr int kTouchThreshold = 100;
// Mouse counts within one second; a desk that shakes stays below it.
inline constexpr int kMouseThreshold = 8;
// The PS5 system interface has the controller or the mouse.
inline constexpr std::uint32_t kIntercepted = 0x80000000u;

class Monitor
{
  public:
    // Starts counting, from `now`; 0 minutes leaves everything off.
    void start(unsigned minutes, std::uint64_t now)
    {
        *this = Monitor{};
        limit_us_ = std::uint64_t{minutes} * 60 * kSecondUs;
        now_ = last_input_ = now;
    }
    void stop()
    {
        *this = Monitor{};
    }
    bool enabled() const
    {
        return limit_us_ != 0;
    }
    // The countdown is up.
    bool warning() const
    {
        return warning_;
    }
    // The countdown ran out.
    bool expired() const
    {
        return expired_;
    }

    // The input that cancelled the countdown is still down on this controller. Whatever
    // reads samples before pad() must not act on them.
    bool holding(unsigned index) const
    {
        return index < dualsense::MaxControllers && pads_[index].swallow;
    }

    // Call once per input poll, before the samples. Returns the seconds the
    // countdown shows, or 0 without one. The countdown starts when it can be
    // shown, so a loop that stalled still gives the player all of it.
    unsigned tick(std::uint64_t now)
    {
        now_ = now;
        if (!enabled() || expired_ || now < last_input_ || now - last_input_ < limit_us_)
            return 0;
        if (!warning_)
        {
            warning_ = true;
            warning_since_ = now;
        }
        const std::uint64_t shown = now - warning_since_;
        if (shown >= kCountdownUs)
        {
            expired_ = true;
            return 0;
        }
        return static_cast<unsigned>((kCountdownUs - shown + kSecondUs - 1) / kSecondUs);
    }

    void pad(unsigned index, dualsense::PadSample &sample)
    {
        if (!enabled() || index >= dualsense::MaxControllers)
            return;
        Pad &pad = pads_[index];
        if (!sample.connected)
        {
            pad = Pad{};
            return;
        }
        // The console's own interface has the controller: nothing here is for the stream.
        if (sample.buttons & kIntercepted)
            return;
        PadState current = read(sample);
        if (!pad.known || pad.generation != sample.connected_count)
        {
            pad = Pad{};
            pad.known = true;
            pad.generation = sample.connected_count;
            pad.anchor = current;
            return;
        }
        const PadState before = pad.anchor;
        int moved_finger = -1;
        bool active = current.buttons != before.buttons;
        for (unsigned i = 0; i < kAnalogs; ++i)
            active |= std::abs(current.analog[i] - before.analog[i]) > kAnalogThreshold;
        for (Finger &finger : current.fingers)
        {
            if (!finger.down)
                continue;
            for (const Finger &old : before.fingers)
            {
                if (!old.down || old.id != finger.id)
                    continue;
                if (std::abs(finger.x - old.x) > kTouchThreshold ||
                    std::abs(finger.y - old.y) > kTouchThreshold)
                {
                    active = true;
                    moved_finger = finger.id;
                }
                else
                    finger = old; // still measured from where it last counted
            }
        }
        const bool hide_touch = warning_;
        if (active)
        {
            if (warning_)
            {
                pad.swallow = true;
                pad.rest = before;
                pad.finger = moved_finger;
            }
            pad.anchor = current;
            input();
        }
        else
            for (unsigned i = 0; i < 2; ++i)
                pad.anchor.fingers[i] = current.fingers[i];
        if (pad.swallow && released(pad, current))
            pad.swallow = false;
        if (pad.swallow)
        {
            sample.buttons = 0;
            sample.left_x = sample.left_y = sample.right_x = sample.right_y = 128;
            sample.left_trigger = sample.right_trigger = 0;
            sample.touch_count = 0;
        }
        // A finger only shows whether it means to cancel once it moves.
        else if (hide_touch)
            sample.touch_count = 0;
    }

    void keyboard(unsigned index, std::uint32_t &modifiers, std::uint16_t (&keys)[16])
    {
        if (!enabled() || index >= kKeyboards)
            return;
        Keyboard &keyboard = keyboards_[index];
        Keys current{modifiers, {}};
        std::copy(std::begin(keys), std::end(keys), current.keys);
        if (current.modifiers != keyboard.last.modifiers || !within(current, keyboard.last) ||
            !within(keyboard.last, current))
        {
            if (warning_)
            {
                keyboard.swallow = true;
                keyboard.rest = keyboard.last;
            }
            keyboard.last = current;
            input();
        }
        if (keyboard.swallow && !(current.modifiers & ~keyboard.rest.modifiers) &&
            within(current, keyboard.rest))
            keyboard.swallow = false;
        if (keyboard.swallow)
        {
            modifiers = 0;
            std::fill(std::begin(keys), std::end(keys), std::uint16_t{0});
        }
    }

    void mouse(unsigned index, std::uint32_t &buttons, std::int32_t &x, std::int32_t &y,
               std::int32_t &wheel, std::int32_t &tilt)
    {
        if (!enabled() || index >= kMice || (buttons & kIntercepted))
            return;
        Mouse &mouse = mice_[index];
        if (now_ - mouse.window >= kSecondUs)
        {
            mouse.window = now_;
            mouse.travel = 0;
        }
        mouse.travel += std::llabs(std::int64_t{x}) + std::llabs(std::int64_t{y});
        const bool hide_motion = warning_;
        const std::uint32_t before = mouse.last;
        if (buttons != before || wheel || tilt || mouse.travel >= kMouseThreshold)
        {
            if (warning_)
            {
                mouse.swallow = true;
                mouse.rest = before;
            }
            mouse.last = buttons;
            mouse.travel = 0;
            input();
        }
        if (mouse.swallow && !(buttons & ~mouse.rest))
            mouse.swallow = false;
        if (mouse.swallow)
            buttons = 0;
        if (hide_motion)
            x = y = wheel = tilt = 0;
    }

  private:
    static constexpr unsigned kAnalogs = 6, kSticks = 4, kKeyboards = 12, kMice = 8;
    struct Finger
    {
        bool down = false;
        int id = 0, x = 0, y = 0;
    };
    struct PadState
    {
        std::uint32_t buttons = 0;
        int analog[kAnalogs]{}; // four stick axes, then the triggers
        Finger fingers[2];
    };
    struct Pad
    {
        bool known = false, swallow = false;
        std::uint8_t generation = 0;
        int finger = -1; // the finger whose movement cancelled the countdown
        // What later samples are measured from, and the state before the countdown
        // was cancelled: back there, the controller is let through again.
        PadState anchor, rest;
    };
    struct Keys
    {
        std::uint32_t modifiers = 0;
        std::uint16_t keys[16]{};
    };
    struct Keyboard
    {
        bool swallow = false;
        Keys last, rest;
    };
    struct Mouse
    {
        bool swallow = false;
        std::uint32_t last = 0, rest = 0;
        std::uint64_t window = 0;
        std::int64_t travel = 0;
    };

    void input()
    {
        last_input_ = now_;
        warning_ = false;
    }
    static PadState read(const dualsense::PadSample &sample)
    {
        PadState state;
        state.buttons = sample.buttons;
        const std::uint8_t analog[kAnalogs] = {sample.left_x,       sample.left_y,
                                               sample.right_x,      sample.right_y,
                                               sample.left_trigger, sample.right_trigger};
        std::copy(std::begin(analog), std::end(analog), state.analog);
        for (unsigned i = 0; i < 2 && i < sample.touch_count; ++i)
            state.fingers[i] = {true, sample.touches[i].id, sample.touches[i].x,
                                sample.touches[i].y};
        return state;
    }
    // Every button let go, the sticks and triggers back where they rested or at
    // their centre, and the finger that moved lifted.
    static bool released(const Pad &pad, const PadState &current)
    {
        if (current.buttons & ~pad.rest.buttons)
            return false;
        for (unsigned i = 0; i < kAnalogs; ++i)
            if (std::abs(current.analog[i] - pad.rest.analog[i]) > kAnalogThreshold &&
                std::abs(current.analog[i] - (i < kSticks ? 128 : 0)) > kAnalogThreshold)
                return false;
        for (const Finger &finger : current.fingers)
            if (finger.down && finger.id == pad.finger)
                return false;
        return true;
    }
    // Every key of `keys` is also down in `other`.
    static bool within(const Keys &keys, const Keys &other)
    {
        for (const std::uint16_t key : keys.keys)
            if (key && std::find(std::begin(other.keys), std::end(other.keys), key) ==
                           std::end(other.keys))
                return false;
        return true;
    }

    std::uint64_t limit_us_ = 0, now_ = 0, last_input_ = 0, warning_since_ = 0;
    bool warning_ = false, expired_ = false;
    Pad pads_[dualsense::MaxControllers];
    Keyboard keyboards_[kKeyboards];
    Mouse mice_[kMice];
};

// The running stream's monitor: the input loop starts it at the first picture.
inline Monitor monitor;
} // namespace prosperolight::idle
