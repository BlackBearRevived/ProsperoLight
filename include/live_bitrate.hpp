/*
 * ps5-native-app-boilerplate - Changing the bitrate of a running stream.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The rules behind the stream menu's Bitrate row. Vibepollo accepts a new bitrate
 * during a stream; Sunshine and Apollo do not. No I/O here: the controller thread
 * owns a Control, and moonlight_stream.cpp sends its requests from another thread.
 */
#pragma once
#include "moonlight_config.hpp"
#include <algorithm>
#include <cstdint>

namespace moonlight::live_bitrate
{
constexpr unsigned kStepMbps = 10; // the launcher's steps, and its lowest value
constexpr unsigned kMaxMbps = 300;
constexpr unsigned kPyroWaveMaxMbps = 1000;
// Vibepollo applies at most this much to a running stream, also when the stream
// started higher.
constexpr unsigned kRuntimeMaxMbps = 500;
// A value is sent once it has been left alone for this long.
constexpr uint64_t kSettleUs = 600000;

enum class Support : uint8_t
{
    Asking,      // the PC has not said yet
    Offered,
    NotOffered,  // Sunshine, Apollo or an older Vibepollo
    Refused,     // this console may not view streams
    NoAnswer,
};

enum class Reply : uint8_t
{
    Applied,
    Refused,    // 403
    NoStream,   // 404: no active stream for this console
    DoesNotFit, // 400: over the PC's pacing limit
    NoAnswer,
};

// What a press leads to, for the menu to explain.
enum class Notice : uint8_t
{
    None,
    NotReady,     // the PC does not take a bitrate now: see support
    ConfirmLower, // once under 500 Mbps there is no way back: asks for a second press
    RuntimeLimit, // 500 Mbps
    PcLimit,      // the PC's own limit, pc_limit
};

struct Control
{
    Support support = Support::Asking;
    unsigned shown = 0;    // Mbps in the row
    unsigned applied = 0;  // Mbps the PC uses
    unsigned maximum = kMaxMbps;
    unsigned pc_limit = 0; // the most the PC applied when asked for more; 0: unknown
    unsigned held = 0;     // automatic bitrate keeps the stream under `shown`, here; 0: no
    unsigned sent = 0;     // Mbps in the request being answered; 0: none
    bool by_auto = false;  // the next request is automatic bitrate's, not the player's
    bool sent_auto = false;
    bool changed = false;  // the bitrate may differ from the one the stream started with
    bool save = false;     // to be saved for this PC once the PC has applied it
    bool armed = false;    // ConfirmLower was shown
    uint64_t send_at = 0;

    void start(unsigned kbps, unsigned codec)
    {
        *this = Control{};
        shown = applied = std::max(kbps / 1000u, 1u);
        maximum = codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE ? kPyroWaveMaxMbps : kMaxMbps;
    }

    bool sending() const
    {
        return sent != 0;
    }
    // The Mbps the PC should use.
    unsigned target() const
    {
        return held ? held : shown;
    }
    // The player's value is on its way to the PC, or waiting to settle.
    bool busy() const
    {
        return (sending() && !sent_auto) || (!by_auto && target() != applied);
    }
    // The most the PC gives a running stream, up to the player's value.
    unsigned chosen() const
    {
        return std::min(shown, highest());
    }

    // Automatic bitrate: use this much, up to the player's value, which stays as it is.
    void hold(unsigned mbps, uint64_t now)
    {
        held = mbps < shown ? mbps : 0;
        by_auto = true;
        send_at = now;
    }
    // Automatic bitrate was turned off: back to the player's value.
    void release(uint64_t now)
    {
        held = 0;
        by_auto = false;
        send_at = now;
    }

    // One step up or down. `repeated`: a held D-pad, which never confirms anything.
    Notice adjust(int direction, uint64_t now, bool repeated = false)
    {
        if (support != Support::Offered)
            return Notice::NotReady;
        if (direction > 0)
        {
            armed = false;
            // Back to a start over 500 Mbps, while the lower value is still unsent.
            if (shown == kRuntimeMaxMbps && applied > shown && !sending())
            {
                shown = applied;
                return Notice::None;
            }
            const unsigned limit = highest();
            if (shown >= limit)
                return pc_limit && limit == pc_limit                     ? Notice::PcLimit
                       : shown > limit || limit == kRuntimeMaxMbps ? Notice::RuntimeLimit
                                                                         : Notice::None;
            shown = std::min(shown / kStepMbps * kStepMbps + kStepMbps, limit);
        }
        else
        {
            if (shown > kRuntimeMaxMbps)
            {
                if (!armed || repeated)
                {
                    armed = true;
                    return Notice::ConfirmLower;
                }
                armed = false;
                shown = kRuntimeMaxMbps;
            }
            else if (shown > kStepMbps)
                shown = (shown - 1u) / kStepMbps * kStepMbps;
        }
        save = false;
        by_auto = false;
        held = held < shown ? held : 0;
        send_at = now + kSettleUs;
        return Notice::None;
    }

    // The Mbps to ask the PC for now; 0: nothing to send yet.
    unsigned take(uint64_t now)
    {
        if (support != Support::Offered || sending() || target() == applied || now < send_at)
            return 0;
        sent_auto = by_auto;
        return sent = target();
    }

    void finish(Reply reply, unsigned applied_kbps)
    {
        if (sent_auto)
        {
            finish_auto(reply, applied_kbps);
            return;
        }
        // Pressed again while the PC was answering: that value is sent next.
        const bool newer = shown != sent;
        if (reply == Reply::Applied && applied_kbps)
        {
            applied = std::max(applied_kbps / 1000u, 1u);
            changed = true;
            pc_limit = applied < sent ? applied : pc_limit;
            shown = newer ? std::min(shown, highest()) : applied;
        }
        else
        {
            // Without an answer the PC may have applied it all the same.
            changed = changed || reply == Reply::NoAnswer;
            if (reply == Reply::Refused)
                support = Support::Refused;
            if (!newer || reply == Reply::Refused)
                shown = applied;
            save = false;
        }
        sent = 0;
    }

    // Save the row's value for this PC: once the PC has applied it, when it has yet to.
    void request_save(uint64_t now)
    {
        save = support == Support::Offered;
        send_at = std::min(send_at, now);
    }
    // The Mbps to save now, once; 0: nothing.
    unsigned take_save()
    {
        if (!save || busy())
            return 0;
        save = false;
        return shown;
    }

  private:
    // The player's value only changes when the PC cannot go back to it.
    void finish_auto(Reply reply, unsigned applied_kbps)
    {
        const bool newer = target() != sent;
        const unsigned before = applied;
        if (reply == Reply::Applied && applied_kbps)
        {
            applied = std::max((applied_kbps + 500u) / 1000u, 1u);
            changed = true;
            // Only a raise can meet the PC's limit.
            pc_limit = sent > before && applied < sent ? applied : pc_limit;
            shown = std::min(shown, highest());
        }
        else
        {
            changed = changed || reply == Reply::NoAnswer;
            if (reply == Reply::Refused)
            {
                support = Support::Refused;
                save = false;
            }
        }
        // Turned off meanwhile: the player's value is sent next, if it differs.
        if (!newer && by_auto)
            held = applied;
        held = held < shown ? held : 0;
        sent = 0;
        sent_auto = false;
    }
    unsigned highest() const
    {
        const unsigned limit = std::min(maximum, kRuntimeMaxMbps);
        return pc_limit ? std::min(limit, pc_limit) : limit;
    }
};
} // namespace moonlight::live_bitrate
