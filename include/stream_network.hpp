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

// Only Auto probes the route. An unknown route delegates detection to common-c.
StreamNetworkProposal configure_stream_network(_STREAM_CONFIGURATION &config, NetworkMode requested,
                                               const char *host, uint16_t port);
} // namespace prosperolight
