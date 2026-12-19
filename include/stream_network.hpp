/*
 * ps5-native-app-boilerplate - Per-PC streaming network policy.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <cstdint>

struct _STREAM_CONFIGURATION;

namespace prosperolight
{
enum class NetworkMode : uint8_t
{
    Auto,
    Lan,
    Remote
};

inline const char *network_mode_name(NetworkMode mode)
{
    switch (mode)
    {
    case NetworkMode::Lan:
        return "LAN";
    case NetworkMode::Remote:
        return "Remote";
    default:
        return "Auto";
    }
}

struct StreamNetworkProposal
{
    const char *requested_mode;
    const char *route_probe;
    int packet_size;
};

// The PS5's Ethernet port is gigabit, and its Wi-Fi carries less, so no route from the
// console is faster than this.
inline constexpr uint32_t kConsoleLinkMbps = 1000;

// PyroWave on a LAN only: sets x-ss-video[0].pyrowaveLinkMbps to the console's link, so
// Vibepollo paces to the slower of its own link and this one. The bitrate is left alone:
// Vibepollo already fits headers, audio and parity within it. Returns the value sent, or 0.
// Needs the network mode.
uint32_t apply_pyrowave_link(_STREAM_CONFIGURATION &config);

// Only Auto probes the route. An unknown route delegates detection to common-c.
// For PyroWave it also applies apply_pyrowave_link().
StreamNetworkProposal configure_stream_network(_STREAM_CONFIGURATION &config, NetworkMode requested,
                                               const char *host, uint16_t port);
} // namespace prosperolight
