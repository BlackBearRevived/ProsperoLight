/*
 * ps5-native-app-boilerplate - Per-PC streaming network policy.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "stream_network.hpp"
#include "lan_http_report.hpp"
#include "pyrowave_wire_budget.hpp"
#include <Limelight.h>

#include <arpa/inet.h>
#include <cstring>
#include <initializer_list>
#include <net/if.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __FreeBSD__
extern "C" int ps5_socket_close(int);
#endif

namespace prosperolight
{
static NetworkMode classify_route(const ifaddrs *interfaces, in_addr local, in_addr peer)
{
    NetworkMode route = NetworkMode::Auto;
    for (auto *it = interfaces; it; it = it->ifa_next)
    {
        if (!(it->ifa_flags & IFF_UP) || !it->ifa_addr || it->ifa_addr->sa_family != AF_INET ||
            reinterpret_cast<const sockaddr_in *>(it->ifa_addr)->sin_addr.s_addr != local.s_addr)
            continue;

        // Some layer-2 VPN adapters advertise broadcast and a LAN-like netmask.
        if (it->ifa_flags & IFF_POINTOPOINT)
            return NetworkMode::Remote;
        for (const char *prefix : {"tun", "utun", "tap", "wg", "tailscale", "zt"})
            if (it->ifa_name && std::strncmp(it->ifa_name, prefix, std::strlen(prefix)) == 0)
                return NetworkMode::Remote;
        if (!it->ifa_netmask || it->ifa_netmask->sa_family != AF_INET)
            continue;
        const auto mask = reinterpret_cast<const sockaddr_in *>(it->ifa_netmask)->sin_addr.s_addr;
        const uint32_t host_bits = ~ntohl(mask);
        if (!mask || (host_bits & (host_bits + 1)))
            continue;
        if ((local.s_addr & mask) == (peer.s_addr & mask))
            route = NetworkMode::Lan;
        else if (route == NetworkMode::Auto)
            route = NetworkMode::Remote;
    }
    return route;
}

static NetworkMode stream_network_route(const char *host, uint16_t port)
{
    addrinfo hints{}, *addresses = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, nullptr, &hints, &addresses) != 0)
        return NetworkMode::Auto;
    auto peer = *reinterpret_cast<const sockaddr_in *>(addresses->ai_addr);
    freeaddrinfo(addresses);
    peer.sin_port = htons(port);
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0)
        return NetworkMode::Auto;
    // A UDP connect selects an egress address without sending a datagram.
    sockaddr_in local{};
    socklen_t size = sizeof(local);
    const bool selected =
        connect(fd, reinterpret_cast<const sockaddr *>(&peer), sizeof(peer)) == 0 &&
        getsockname(fd, reinterpret_cast<sockaddr *>(&local), &size) == 0 &&
        local.sin_family == AF_INET;
#ifdef __FreeBSD__
    ps5_socket_close(fd);
#else
    close(fd);
#endif
    ifaddrs *interfaces = nullptr;
    if (!selected || getifaddrs(&interfaces) != 0)
        return NetworkMode::Auto;
    const auto route = classify_route(interfaces, local.sin_addr, peer.sin_addr);
    freeifaddrs(interfaces);
    return route;
}

static void set_network_mode(STREAM_CONFIGURATION &config, NetworkMode mode)
{
    config.streamingRemotely = mode == NetworkMode::Lan      ? STREAM_CFG_LOCAL
                               : mode == NetworkMode::Remote ? STREAM_CFG_REMOTE
                                                             : STREAM_CFG_AUTO;
    config.packetSize = mode == NetworkMode::Remote ? 1024 : 1392;
}

PyroWaveLink apply_pyrowave_link(STREAM_CONFIGURATION &config)
{
    PyroWaveLink link{};
    if (!(config.supportedVideoFormats & VIDEO_FORMAT_MASK_PYROWAVE))
        return link;
    // No route from the console is faster than its own port, so the bound holds for a
    // remote stream too; only a LAN stream tells the host about it.
    if (config.streamingRemotely != STREAM_CFG_REMOTE)
        config.pyrowaveLinkMbps = static_cast<int>(kConsoleLinkMbps);
    link.link_mbps = static_cast<uint32_t>(config.pyrowaveLinkMbps);
    link.budget_kbps = pyrowave_wire_budget_kbps(
        kConsoleLinkMbps, static_cast<uint32_t>(config.packetSize > 0 ? config.packetSize : 0),
        static_cast<uint32_t>(config.fps > 0 ? config.fps : 0));
    link.requested_kbps = static_cast<uint32_t>(config.bitrate > 0 ? config.bitrate : 0);
    if (link.budget_kbps && link.requested_kbps > link.budget_kbps)
    {
        config.bitrate = static_cast<int>(link.budget_kbps);
        link.capped = true;
    }
    return link;
}

StreamNetworkProposal configure_stream_network(STREAM_CONFIGURATION &config, NetworkMode requested,
                                               const char *host, uint16_t port)
{
    NetworkMode mode = requested;
    const char *probe = "skipped";
    if (requested == NetworkMode::Auto)
    {
        mode = stream_network_route(host, port);
        probe = mode == NetworkMode::Auto ? "unknown" : network_mode_name(mode);
    }
    set_network_mode(config, mode);
    const PyroWaveLink link = apply_pyrowave_link(config);
    if (link.budget_kbps)
        prosperolight_debug_line(
            "network", "pyrowave link=%u Mbps wire_budget=%u kbps requested=%u kbps%s",
            link.link_mbps, link.budget_kbps, link.requested_kbps, link.capped ? " capped" : "");
    StreamNetworkProposal proposal{network_mode_name(requested), probe, config.packetSize};
    prosperolight_debug_line(
        "network", "pre-handshake requested=%s route_probe=%s proposed_video_packet_size=%d bytes",
        proposal.requested_mode, proposal.route_probe, proposal.packet_size);
    return proposal;
}
} // namespace prosperolight
