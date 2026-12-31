// ps5-native-app-boilerplate / ProsperoLight - Waiting for a display image with a decoded picture.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace moonlight
{
enum class DisplayWait
{
    acquired,   // a display image is held: render the picture
    superseded, // a newer frame arrived first: decode that one instead
    stopped,    // the stream ends; no display image is held
};
struct DisplayPause
{
    bool running, newer_frame;
};
// Waits for a display image after the picture's decode was submitted.
// try_acquire() returns whether an image is held now. pause() runs after each
// refusal, waits a little if try_acquire() did not, and reports what happened
// meanwhile. Every picture asks for an image at least once, so a run of newer
// frames cannot keep the display from being updated. With newest_only off, the
// pacing policy chooses which pictures to skip and none is skipped here.
template <class TryAcquire, class Pause>
DisplayWait wait_for_display(bool newest_only, TryAcquire &&try_acquire, Pause &&pause)
{
    while (!try_acquire())
    {
        const DisplayPause state = pause();
        if (!state.running)
            return DisplayWait::stopped;
        if (newest_only && state.newer_frame)
            return DisplayWait::superseded;
    }
    return DisplayWait::acquired;
}
} // namespace moonlight
