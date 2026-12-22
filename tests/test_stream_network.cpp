/*
 * ps5-native-app-boilerplate - Per-PC streaming network policy.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Exercise the stream entry point with the route and interfaces a console would see.
#include "lan_http_report.hpp"
#include <arpa/inet.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>

static sockaddr_in local{}, peer{}, mask{};
static ifaddrs selected{}, unrelated{};
static int probes;
static bool probe_fails;
static char network_log[256];

extern "C" void prosperolight_debug_line(const char *tag, const char *format, ...)
{
    assert(std::strcmp(tag, "network") == 0);
    va_list args;
    va_start(args, format);
    std::vsnprintf(network_log, sizeof(network_log), format, args);
    va_end(args);
}

static int select_peer(int, const sockaddr *address, socklen_t)
{
    ++probes;
    peer = *reinterpret_cast<const sockaddr_in *>(address);
    return probe_fails ? -1 : 0;
}
static int selected_address(int, sockaddr *address, socklen_t *)
{
    std::memcpy(address, &local, sizeof(local));
    return 0;
}
static int interface_list(ifaddrs **out)
{
    *out = &unrelated;
    return 0;
}
static void release_list(ifaddrs *)
{
}
#define connect select_peer
#define getsockname selected_address
#define getifaddrs interface_list
#define freeifaddrs release_list
#include "../src/stream_network.cpp"
#undef connect
#undef getsockname
#undef getifaddrs
#undef freeifaddrs

int main()
{
    using prosperolight::NetworkMode;
    local.sin_family = mask.sin_family = AF_INET;
    assert(inet_pton(AF_INET, "10.7.0.2", &local.sin_addr) == 1);
    assert(inet_pton(AF_INET, "255.255.255.0", &mask.sin_addr) == 1);
    selected.ifa_addr = reinterpret_cast<sockaddr *>(&local);
    selected.ifa_netmask = reinterpret_cast<sockaddr *>(&mask);
    char ethernet[] = "eth0", tunnel[] = "tun0";
    selected.ifa_name = ethernet;
    selected.ifa_flags = IFF_UP | IFF_BROADCAST;
    unrelated.ifa_flags = IFF_UP | IFF_POINTOPOINT;
    unrelated.ifa_addr = reinterpret_cast<sockaddr *>(&peer);
    unrelated.ifa_next = &selected;
    auto check = [](NetworkMode request, const char *host, int expected, int bytes,
                    const char *expected_probe)
    {
        STREAM_CONFIGURATION config{};
        const int before = probes;
        network_log[0] = '\0';
        const auto proposal = prosperolight::configure_stream_network(config, request, host, 48989);
        assert(std::strcmp(proposal.requested_mode, prosperolight::network_mode_name(request)) ==
               0);
        assert(std::strcmp(proposal.route_probe, expected_probe) == 0);
        assert(proposal.packet_size == bytes);
        char expected_log[256];
        std::snprintf(
            expected_log, sizeof(expected_log),
            "pre-handshake requested=%s route_probe=%s proposed_video_packet_size=%d bytes",
            prosperolight::network_mode_name(request), expected_probe, bytes);
        assert(std::strcmp(network_log, expected_log) == 0);
        assert(probes == before + (request == NetworkMode::Auto ? 1 : 0));
        assert(config.streamingRemotely == expected && config.packetSize == bytes);
    };
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_LOCAL, 1392, "LAN");
    assert(peer.sin_port == htons(48989));
    check(NetworkMode::Auto, "192.168.5.22", STREAM_CFG_REMOTE, 1024, "Remote");
    selected.ifa_flags |= IFF_POINTOPOINT;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_REMOTE, 1024, "Remote");
    selected.ifa_flags = IFF_UP | IFF_BROADCAST;
    selected.ifa_name = tunnel;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_REMOTE, 1024, "Remote");
    check(NetworkMode::Lan, "10.7.0.9", STREAM_CFG_LOCAL, 1392, "skipped");
    selected.ifa_name = ethernet;
    check(NetworkMode::Remote, "10.7.0.9", STREAM_CFG_REMOTE, 1024, "skipped");
    selected.ifa_netmask = nullptr;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_AUTO, 1392, "unknown");
    selected.ifa_flags = 0;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_AUTO, 1392, "unknown");
    probe_fails = true;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_AUTO, 1392, "unknown");

    // An IPv6 address is left to common-c, which caps remote packets; manual modes hold.
    const int before_ipv6 = probes;
    auto ipv6 = [](NetworkMode request, int expected, int bytes, const char *probe)
    {
        STREAM_CONFIGURATION config{};
        const auto proposal =
            prosperolight::configure_stream_network(config, request, "2001:db8::10", 47989);
        assert(std::strcmp(proposal.route_probe, probe) == 0);
        assert(config.streamingRemotely == expected && config.packetSize == bytes);
    };
    ipv6(NetworkMode::Auto, STREAM_CFG_AUTO, 1392, "IPv6");
    ipv6(NetworkMode::Lan, STREAM_CFG_LOCAL, 1392, "skipped");
    ipv6(NetworkMode::Remote, STREAM_CFG_REMOTE, 1024, "skipped");
    assert(probes == before_ipv6);

    // PyroWave on a LAN tells the host the console's gigabit link. The bitrate is never
    // changed: the host fits its overhead within it. H.264/HEVC are left alone.
    auto pyrowave = [](NetworkMode request, int bitrate)
    {
        STREAM_CONFIGURATION config{};
        config.supportedVideoFormats = VIDEO_FORMAT_PYROWAVE | VIDEO_FORMAT_H264;
        config.fps = 120;
        config.bitrate = bitrate;
        prosperolight::configure_stream_network(config, request, "10.7.0.9", 48989);
        return config;
    };
    auto lan = pyrowave(NetworkMode::Lan, 1000000);
    assert(lan.pyrowaveLinkMbps == 1000 && lan.bitrate == 1000000);
    lan = pyrowave(NetworkMode::Lan, 800000);
    assert(lan.pyrowaveLinkMbps == 1000 && lan.bitrate == 800000);
    const auto remote = pyrowave(NetworkMode::Remote, 1000000);
    assert(remote.pyrowaveLinkMbps == 0 && remote.bitrate == 1000000);
    STREAM_CONFIGURATION hevc{};
    hevc.supportedVideoFormats = VIDEO_FORMAT_H265;
    hevc.fps = 120;
    hevc.bitrate = 1000000;
    assert(prosperolight::apply_pyrowave_link(hevc) == 0);
    assert(hevc.bitrate == 1000000 && !hevc.pyrowaveLinkMbps);
    std::puts("stream network checks PASS");
}
