/*
 * ps5-native-app-boilerplate - How much PyroWave video fits on the console's link.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <cstdint>
namespace prosperolight
{
// The PS5's Ethernet port is gigabit, and its Wi-Fi carries less than that, so 1000 Mbps
// bounds every LAN route. Vibepollo paces PyroWave to the slower of its own link and the
// client's x-ss-video[0].pyrowaveLinkMbps.
inline constexpr uint32_t kConsoleLinkMbps = 1000;

// Bytes a video datagram adds on an Ethernet wire beyond its packetSize: UDP 8, IPv4 20,
// Ethernet header 14, FCS 4, preamble 8 and inter-frame gap 12.
inline constexpr uint32_t kWireOverheadBytes = 66;
// A PyroWave packet carries packetSize - 16 bytes of frame data (RTP and NV headers).
inline constexpr uint32_t kPyroWaveHeaderBytes = 16;
// Vibepollo reserves this for up to eight high-quality audio channels, audio parity and
// control (docs/pyrowave-protocol.md).
inline constexpr uint32_t kPyroWaveReservedKbps = 3572;
// Critical FEC sends at least two parity packets with every frame.
inline constexpr uint32_t kPyroWaveMinParityPackets = 2;

// The most PyroWave video, in kbps, that `link_mbps` carries with `packet_size` datagrams
// at `fps`. PyroWave spends bitrate / fps on every frame, so a request above this cannot
// leave the host in time and turns into loss or growing delay. 0 when nothing fits.
constexpr uint32_t pyrowave_wire_budget_kbps(uint32_t link_mbps, uint32_t packet_size, uint32_t fps)
{
    if (!link_mbps || packet_size <= kPyroWaveHeaderBytes + 24 || !fps)
        return 0;
    const uint64_t wire = packet_size + kWireOverheadBytes;
    const uint64_t payload = packet_size - kPyroWaveHeaderBytes;
    const uint64_t carried = uint64_t(link_mbps) * 1000u * payload / wire;
    const uint64_t parity = uint64_t(kPyroWaveMinParityPackets) * wire * 8u * fps / 1000u;
    const uint64_t reserved = kPyroWaveReservedKbps + parity;
    return carried > reserved ? uint32_t(carried - reserved) : 0;
}
} // namespace prosperolight
