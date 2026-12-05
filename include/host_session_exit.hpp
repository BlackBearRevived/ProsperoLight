// ps5-native-app-boilerplate - host session exit.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace moonlight
{
enum class HostSessionExit
{
    Interrupted,
    PlayerDisconnect
};

constexpr bool should_quit_host(bool session_started, HostSessionExit reason, bool quit_after,
                                bool lab_owns_session)
{
    return session_started &&
           (lab_owns_session || (reason == HostSessionExit::PlayerDisconnect && quit_after));
}
} // namespace moonlight
