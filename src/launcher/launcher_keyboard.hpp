/*
 * ps5-native-app-boilerplate / ProsperoLight - The launcher's keyboard and controller as one.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "core/input.hpp"
#include "keyboard_control.hpp"

#include <utility>

namespace launcher
{

// The launcher's actions for keyboard controls.
inline std::uint32_t KeyboardActions(std::uint32_t controls)
{
    using namespace prosperolight::keyboard;
    static constexpr std::pair<std::uint32_t, hui::Action> kActions[] = {
        {Up, hui::Action::up},
        {Down, hui::Action::down},
        {Left, hui::Action::left},
        {Right, hui::Action::right},
        {Confirm, hui::Action::confirm},
        {Back, hui::Action::back},
        {Triangle, hui::Action::north},
        {Square, hui::Action::west},
        {PreviousPage, hui::Action::page_prev},
        {NextPage, hui::Action::page_next},
        {JumpBack, hui::Action::jump_prev},
        {JumpForward, hui::Action::jump_next},
        {Options, hui::Action::menu},
    };
    std::uint32_t actions = 0;
    for (const auto &[control, action] : kActions)
        if (controls & control)
            actions |= hui::action_bit(action);
    return actions;
}

// Adds a frame of the keyboards to the controller's, and notes which of the two was
// used last, for the button hints.
inline void MergeKeyboard(hui::InputFrame &input,
                          const prosperolight::keyboard::Tracker::Frame &keys)
{
    using namespace prosperolight::keyboard;
    if (keys.used)
        last_used = true;
    else if (input.pressed || (input.nav != hui::Direction::none && !input.nav_repeat))
        last_used = false;
    input.pressed |= KeyboardActions(keys.pressed);
    input.held |= KeyboardActions(keys.held);
    input.released = (input.released | KeyboardActions(keys.released)) & ~input.held;
    if (input.nav == hui::Direction::none && keys.direction)
    {
        input.nav = keys.direction == Up     ? hui::Direction::up
                    : keys.direction == Down ? hui::Direction::down
                    : keys.direction == Left ? hui::Direction::left
                                             : hui::Direction::right;
        input.nav_repeat = keys.repeat;
        input.nav_from_stick = false;
    }
    input.connected = input.connected || keys.connected;
    input.focus_lost = input.focus_lost || keys.lost;
    input.text = keys.text;
}

} // namespace launcher
