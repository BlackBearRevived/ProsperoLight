/*
 * ps5-native-app-boilerplate - Per-PC streaming network policy.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Exercise the stream entry point with the route and interfaces a console would see.
#include <arpa/inet.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <cassert>
#include <cstring>

static sockaddr_in local{}, peer{}, mask{};
static ifaddrs selected{}, unrelated{};
static int probes;
static bool probe_fails;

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
    auto check = [](NetworkMode request, const char *host, int expected, int bytes)
    {
        STREAM_CONFIGURATION config{};
        const int before = probes;
        prosperolight::configure_stream_network(config, request, host, 48989);
        assert(probes == before + (request == NetworkMode::Auto ? 1 : 0));
        assert(config.streamingRemotely == expected && config.packetSize == bytes);
    };
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_LOCAL, 1392);
    assert(peer.sin_port == htons(48989));
    check(NetworkMode::Auto, "192.168.5.22", STREAM_CFG_REMOTE, 1024);
    selected.ifa_flags |= IFF_POINTOPOINT;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_REMOTE, 1024);
    selected.ifa_flags = IFF_UP | IFF_BROADCAST;
    selected.ifa_name = tunnel;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_REMOTE, 1024);
    check(NetworkMode::Lan, "10.7.0.9", STREAM_CFG_LOCAL, 1392);
    selected.ifa_name = ethernet;
    check(NetworkMode::Remote, "10.7.0.9", STREAM_CFG_REMOTE, 1024);
    selected.ifa_netmask = nullptr;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_AUTO, 1392);
    selected.ifa_flags = 0;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_AUTO, 1392);
    probe_fails = true;
    check(NetworkMode::Auto, "10.7.0.9", STREAM_CFG_AUTO, 1392);
}
