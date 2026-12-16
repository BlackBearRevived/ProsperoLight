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

struct PyroWaveLink
{
    uint32_t link_mbps;      // sent as x-ss-video[0].pyrowaveLinkMbps, 0 when not sent
    uint32_t budget_kbps;    // the most video the console's link carries, 0 when not PyroWave
    uint32_t requested_kbps; // the bitrate before the budget applied
    bool capped;             // the bitrate was lowered to the budget
};

// PyroWave only: advertises the console's link and keeps the bitrate within what that
// link carries (pyrowave_wire_budget.hpp). Needs packetSize, fps and the network mode.
PyroWaveLink apply_pyrowave_link(_STREAM_CONFIGURATION &config);

// Only Auto probes the route. An unknown route delegates detection to common-c.
// For PyroWave it also applies apply_pyrowave_link().
StreamNetworkProposal configure_stream_network(_STREAM_CONFIGURATION &config, NetworkMode requested,
                                               const char *host, uint16_t port);
} // namespace prosperolight
