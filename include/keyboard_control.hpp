/*
 * ps5-native-app-boilerplate / ProsperoLight - Controlling the app with a USB keyboard.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What each key does in the launcher and the stream menu, the characters a key types
 * into a text field (US layout), and the shortcuts a stream keeps from the PC. Keys
 * are USB HID usages, as the console reports them. Nothing here calls the console;
 * ps5_keyboard.hpp reads the keyboards.
 */
#pragma once
#include "moonlight_physical_input.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <iterator>
#include <string>

namespace prosperolight::keyboard
{
inline constexpr unsigned kSlots = 12;
inline constexpr uint32_t kShift = physical_input::kLeftShift | physical_input::kRightShift;
inline constexpr uint32_t kControl = physical_input::kLeftControl | physical_input::kRightControl;
inline constexpr uint32_t kAlt = physical_input::kLeftAlt | physical_input::kRightAlt;
inline constexpr uint32_t kMeta = physical_input::kLeftMeta | physical_input::kRightMeta;

// The last key or button came from a keyboard: hints then name keys. Shared by the
// launcher and the stream, so the hints stay the same from one to the other.
inline std::atomic<bool> last_used{false};

struct State
{
    uint32_t modifiers = 0;
    uint16_t keys[16]{};

    bool has(uint16_t key) const
    {
        return key && std::find(std::begin(keys), std::end(keys), key) != std::end(keys);
    }
    bool empty() const
    {
        return !modifiers &&
               std::all_of(std::begin(keys), std::end(keys), [](uint16_t key) { return key == 0; });
    }
};

// Calls action(usage) for every key of `now` that is not down in `before`. Modifiers
// are in State::modifiers, never here, although a keyboard may list them as keys too.
template <typename Action> void EachPressed(const State &before, const State &now, Action action)
{
    for (const uint16_t key : now.keys)
        if (key && (key < 224 || key > 231) && !before.has(key))
            action(key);
}

// ---- keys that control the app ----

enum Control : uint32_t
{
    Up = 1u << 0,
    Down = 1u << 1,
    Left = 1u << 2,
    Right = 1u << 3,
    Confirm = 1u << 4,      // Cross
    Back = 1u << 5,         // Circle
    Triangle = 1u << 6,     // a page's menu
    Square = 1u << 7,       // stop the running app
    PreviousPage = 1u << 8, // L1
    NextPage = 1u << 9,     // R1
    JumpBack = 1u << 10,    // L2
    JumpForward = 1u << 11, // R2
    Options = 1u << 12,     // Settings
};
inline constexpr uint32_t kDirections = Up | Down | Left | Right;

constexpr uint32_t ControlFor(uint16_t usage, uint32_t modifiers)
{
    if (modifiers & (kControl | kAlt | kMeta))
        return 0;
    switch (usage)
    {
    case 40: // Enter
    case 88: // keypad Enter
        return Confirm;
    case 41: // Esc
        return Back;
    case 43: // Tab
        return modifiers & kShift ? PreviousPage : NextPage;
    case 58: // F1
        return Options;
    case 59: // F2
        return Triangle;
    case 75: // Page Up
        return JumpBack;
    case 76: // Delete
        return Square;
    case 78: // Page Down
        return JumpForward;
    case 79:
        return Right;
    case 80:
        return Left;
    case 81:
        return Down;
    case 82:
        return Up;
    default:
        return 0;
    }
}

inline uint32_t HeldControls(const State &state)
{
    uint32_t held = 0;
    for (const uint16_t key : state.keys)
        held |= ControlFor(key, state.modifiers);
    return held;
}

// ---- text ----

// The character a key types on a US keyboard; '\b' for Backspace, '\n' for Enter, 0
// for a key that types nothing.
constexpr char CharacterFor(uint16_t usage, uint32_t modifiers, bool caps_lock)
{
    if (modifiers & (kControl | kAlt | kMeta))
        return 0;
    const bool shift = (modifiers & kShift) != 0;
    if (usage >= 4 && usage <= 29)
        return static_cast<char>((shift != caps_lock ? 'A' : 'a') + usage - 4);
    if (usage >= 30 && usage <= 39)
        return (shift ? "!@#$%^&*()" : "1234567890")[usage - 30];
    if (usage >= 45 && usage <= 56)
        // Usage 50 is the non-US key beside Enter; it types what 49 does.
        return (shift ? "_+{}||:\"~<>?" : "-=[]\\\\;'`,./")[usage - 45];
    if (usage >= 84 && usage <= 87)
        return "/*-+"[usage - 84];
    if (usage >= 89 && usage <= 99)
        return "1234567890."[usage - 89];
    switch (usage)
    {
    case 40:
    case 88:
        return '\n';
    case 42:
        return '\b';
    case 44:
        return ' ';
    default:
        return 0;
    }
}

// ---- the launcher ----

// Gathers every key change of one launcher frame. While a text field is open the keys
// are text, and only Esc still controls the launcher.
class Tracker
{
  public:
    // The controller's, as hui::InputSettings has them.
    static constexpr uint64_t kRepeatDelayUs = 350000, kRepeatIntervalUs = 110000;

    struct Frame
    {
        uint32_t pressed = 0, released = 0, held = 0; // Control bits
        uint32_t direction = 0;                       // the step to move, one Control bit
        bool repeat = false;                          // ... from holding the key
        bool connected = false;
        bool lost = false; // unplugged, or the PS5 took the keyboard while keys were down
        bool used = false; // a key went down
        std::string text;  // in order; '\b' erases and '\n' confirms
    };

    void begin(bool typing)
    {
        frame_ = Frame{};
        if (typing != typing_)
        {
            // A key held while a field opens or closes does not carry over.
            typing_ = typing;
            direction_ = 0;
            typed_ = {};
        }
        held_before_ = held();
    }

    // usable: connected, and not taken by the PS5's own screens.
    void sample(unsigned slot, const State &state, bool connected, bool usable)
    {
        if (slot >= kSlots)
            return;
        Slot &keyboard = slots_[slot];
        const State now = usable ? state : State{};
        if (!usable && !keyboard.state.empty())
            frame_.lost = true;
        keyboard.connected = connected;
        EachPressed(keyboard.state, now,
                    [&](uint16_t key)
                    {
                        frame_.used = true;
                        if (key == kCapsLock)
                            caps_lock_ = !caps_lock_;
                        const uint32_t control = ControlFor(key, now.modifiers);
                        if (typing_)
                        {
                            if (const char character =
                                    CharacterFor(key, now.modifiers, caps_lock_))
                            {
                                frame_.text += character;
                                typed_ = {key, slot, character};
                                repeat_at_ = 0;
                            }
                            frame_.pressed |= control & Back;
                            return;
                        }
                        frame_.pressed |= control;
                        if (control & kDirections)
                        {
                            direction_ = control;
                            frame_.direction = control;
                            repeat_at_ = 0;
                        }
                    });
        keyboard.state = now;
    }

    Frame end(uint64_t now_us)
    {
        frame_.held = held();
        frame_.released = (held_before_ | frame_.pressed) & ~frame_.held;
        for (const Slot &slot : slots_)
            frame_.connected |= slot.connected;
        if (typing_)
        {
            // Enter does not repeat: it would answer the next question too.
            if (typed_.key && typed_.character != '\n' && slots_[typed_.slot].state.has(typed_.key))
            {
                if (repeat_due(now_us))
                    frame_.text += typed_.character;
            }
            else
                typed_ = {};
        }
        else
        {
            if (direction_ && !(frame_.held & direction_))
            {
                // Another arrow that is still down goes on after a pause.
                const uint32_t left = frame_.held & kDirections;
                direction_ = left & (0u - left);
                repeat_at_ = 0;
            }
            if (direction_ && repeat_due(now_us))
            {
                frame_.direction = direction_;
                frame_.repeat = true;
            }
        }
        return frame_;
    }

  private:
    static constexpr uint16_t kCapsLock = 57;
    struct Slot
    {
        State state;
        bool connected = false;
    };
    struct Typed
    {
        uint16_t key = 0;
        unsigned slot = 0;
        char character = 0;
    };

    uint32_t held() const
    {
        uint32_t controls = 0;
        for (const Slot &slot : slots_)
            controls |= HeldControls(slot.state);
        return typing_ ? controls & Back : controls;
    }
    // Starts the pause on the frame of the press, then is true once per interval.
    bool repeat_due(uint64_t now_us)
    {
        if (!repeat_at_)
        {
            repeat_at_ = now_us + kRepeatDelayUs;
            return false;
        }
        if (now_us < repeat_at_)
            return false;
        repeat_at_ = now_us + kRepeatIntervalUs;
        return true;
    }

    Slot slots_[kSlots];
    Frame frame_;
    bool typing_ = false, caps_lock_ = false;
    uint32_t held_before_ = 0, direction_ = 0;
    Typed typed_;
    uint64_t repeat_at_ = 0;
};

// ---- the stream ----

enum class Shortcut : uint8_t
{
    None,
    Menu,       // Ctrl+Alt+Shift+O
    Statistics, // Ctrl+Alt+Shift+S
    Disconnect, // Ctrl+Alt+Shift+Q
};

constexpr Shortcut ShortcutFor(uint16_t usage, uint32_t modifiers)
{
    if (!(modifiers & kControl) || !(modifiers & kAlt) || !(modifiers & kShift) ||
        (modifiers & kMeta))
        return Shortcut::None;
    switch (usage)
    {
    case 18:
        return Shortcut::Menu;
    case 22:
        return Shortcut::Statistics;
    case 20:
        return Shortcut::Disconnect;
    default:
        return Shortcut::None;
    }
}

// One keyboard during a stream: what is down on it, and which of those keys the PC
// must not see. A withheld key stays withheld until it is let go.
class StreamKeys
{
  public:
    // Takes the next sample. Returns the shortcut it completes, whose key the PC does
    // not get; the modifiers have already reached it.
    Shortcut update(const State &now)
    {
        const State before = down_;
        pressed_ = 0;
        used_ = false;
        withheld_.modifiers &= now.modifiers;
        for (uint16_t &key : withheld_.keys)
            if (!now.has(key))
                key = 0;
        down_ = now;
        Shortcut found = Shortcut::None;
        EachPressed(before, down_,
                    [&](uint16_t key)
                    {
                        used_ = true;
                        pressed_ |= ControlFor(key, now.modifiers);
                        const Shortcut shortcut = ShortcutFor(key, now.modifiers);
                        if (shortcut == Shortcut::None)
                            return;
                        found = shortcut;
                        withhold(key);
                    });
        return found;
    }
    // Everything that is down now: the PC sees it released.
    void withhold_all()
    {
        withheld_ = down_;
    }
    State for_pc() const
    {
        return without(down_, withheld_);
    }
    // For the stream menu: the controls that are down, those the last update pressed,
    // and whether it pressed any key.
    uint32_t held() const
    {
        return HeldControls(without_keys(down_, withheld_));
    }
    uint32_t pressed() const
    {
        return pressed_;
    }
    bool used() const
    {
        return used_;
    }
    // Everything that is down, the keys withheld from the PC included.
    const State &down() const
    {
        return down_;
    }

  private:
    void withhold(uint16_t key)
    {
        if (withheld_.has(key))
            return;
        for (uint16_t &free : withheld_.keys)
            if (!free)
            {
                free = key;
                return;
            }
    }
    // Shift still counts for Shift+Tab when only the PC must not see it.
    static State without_keys(State state, const State &other)
    {
        for (uint16_t &key : state.keys)
            if (other.has(key))
                key = 0;
        return state;
    }
    static State without(State state, const State &other)
    {
        state.modifiers &= ~other.modifiers;
        return without_keys(state, other);
    }

    State down_, withheld_;
    uint32_t pressed_ = 0;
    bool used_ = false;
};
} // namespace prosperolight::keyboard
