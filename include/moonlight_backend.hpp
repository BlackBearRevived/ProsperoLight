/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_BACKEND_HPP
#define MOONLIGHT_BACKEND_HPP

#include <stddef.h>
#include <stdint.h>

#include <cstring>
#include <tuple>
#include <vector>

#include "host_sleep.h"
#include "moonlight_wol.hpp"
#include "network_test.hpp"

#ifdef __cplusplus
extern "C"
{
#endif

#define MOONLIGHT_BACKEND_PAIR_TIMEOUT_SECONDS 120
/* host_capabilities: the PC can create a one-time PIN (GS_HOST_ONE_TIME_PIN). */
#define MOONLIGHT_BACKEND_HOST_ONE_TIME_PIN (1u << 5)
/* The PC has a sleep request, can sleep, and lets this console ask (GS_HOST_SLEEP_*). */
#define MOONLIGHT_BACKEND_HOST_SLEEP_KNOWN (1u << 6)
#define MOONLIGHT_BACKEND_HOST_SLEEP_SUPPORTED (1u << 7)
#define MOONLIGHT_BACKEND_HOST_SLEEP_ALLOWED (1u << 8)
/* The PC can send test packets for a network test (GS_HOST_NETWORK_TEST). */
#define MOONLIGHT_BACKEND_HOST_NETWORK_TEST (1u << 9)

    typedef enum moonlight_backend_pair_state
    {
        MOONLIGHT_BACKEND_PAIR_IDLE = 0,
        MOONLIGHT_BACKEND_PAIR_PREPARING,
        MOONLIGHT_BACKEND_PAIR_WAITING,
        MOONLIGHT_BACKEND_PAIR_SUCCEEDED,
        MOONLIGHT_BACKEND_PAIR_FAILED
    } moonlight_backend_pair_state_t;

    typedef struct moonlight_backend_app
    {
        int id;
        uint32_t hdr_supported;
        uint32_t app_collector_game;
        char name[64];

        bool operator==(const moonlight_backend_app &other) const
        {
            return id == other.id && hdr_supported == other.hdr_supported &&
                   app_collector_game == other.app_collector_game &&
                   std::strcmp(name, other.name) == 0;
        }
    } moonlight_backend_app_t;

    // Whether a PC that names itself as one saved at another address is that PC.
    typedef enum moonlight_backend_identity
    {
        MOONLIGHT_BACKEND_IDENTITY_UNCHECKED = 0,
        MOONLIGHT_BACKEND_IDENTITY_UNPAIRED, // the saved PC has no certificate to compare with
        MOONLIGHT_BACKEND_IDENTITY_VERIFIED, // it holds the saved PC's certificate
        MOONLIGHT_BACKEND_IDENTITY_REFUSED,  // another certificate, or no answer
    } moonlight_backend_identity_t;

    typedef struct moonlight_backend_snapshot
    {
        int result;
        uint32_t online;
        uint32_t paired;
        uint16_t https_port;
        uint16_t http_port;
        int current_app_id;
        uint32_t hevc_supported;
        uint32_t main10_supported;
        uint32_t pyrowave_profiles;
        uint32_t host_capabilities;
        uint32_t mac_valid;
        moonlight_backend_identity_t identity;
        bool library_loaded; // This snapshot carries a complete app list, which may be empty.
        uint32_t app_count;
        uint8_t mac[MOONLIGHT_WOL_MAC_BYTES];
        char host[128];
        char name[64];
        char unique_id[48];
        char server_version[32];
        char error[128];
        // The host's library can contain hundreds of titles. Store the whole
        // parsed list; copying a snapshot owns its entries independently.
        std::vector<moonlight_backend_app_t> apps;

        bool same_host_state(const moonlight_backend_snapshot &other) const
        {
            return std::tie(result, online, paired, https_port, http_port, current_app_id,
                            hevc_supported, main10_supported, pyrowave_profiles, host_capabilities,
                            mac_valid, library_loaded, app_count) ==
                       std::tie(other.result, other.online, other.paired, other.https_port,
                                other.http_port, other.current_app_id, other.hevc_supported,
                                other.main10_supported, other.pyrowave_profiles,
                                other.host_capabilities, other.mac_valid, other.library_loaded,
                                other.app_count) &&
                   std::memcmp(mac, other.mac, sizeof(mac)) == 0 &&
                   std::strcmp(host, other.host) == 0 && std::strcmp(name, other.name) == 0 &&
                   std::strcmp(unique_id, other.unique_id) == 0 &&
                   std::strcmp(server_version, other.server_version) == 0 &&
                   std::strcmp(error, other.error) == 0;
        }
        bool operator==(const moonlight_backend_snapshot &other) const
        {
            return same_host_state(other) && apps == other.apps;
        }
    } moonlight_backend_snapshot_t;

    /* What a paired console's certificate is worth to the PC now. */
    typedef enum moonlight_check_pairing
    {
        MOONLIGHT_CHECK_PAIRING_UNKNOWN = 0, /* the PC could not be asked */
        MOONLIGHT_CHECK_PAIRING_NONE,        /* never paired, or unpaired here */
        MOONLIGHT_CHECK_PAIRING_INVALID,     /* paired once; the PC no longer accepts it */
        MOONLIGHT_CHECK_PAIRING_VALID
    } moonlight_check_pairing_t;

    typedef struct moonlight_connection_check
    {
        uint16_t http_port;
        uint16_t https_port;
        uint32_t http_answers;
        uint32_t https_answers;
        moonlight_check_pairing_t pairing;
        uint32_t requests; /* short HTTP requests sent, and how many were answered */
        uint32_t answers;
        uint32_t average_us; /* of the answered ones, connecting included */
        uint32_t minimum_us;
        uint32_t maximum_us;
    } moonlight_connection_check_t;

    typedef enum moonlight_network_outcome
    {
        MOONLIGHT_NETWORK_DONE = 0,
        MOONLIGHT_NETWORK_UNRELIABLE, /* packets arrived, but at no bitrate reliably */
        MOONLIGHT_NETWORK_CANCELLED,
        MOONLIGHT_NETWORK_NO_ANSWER,
        MOONLIGHT_NETWORK_BLOCKED, /* the PC answers, its test packets do not arrive */
        MOONLIGHT_NETWORK_BUSY,    /* the PC is streaming, or testing with another device */
        MOONLIGHT_NETWORK_UNSUPPORTED
    } moonlight_network_outcome_t;

    typedef struct moonlight_network_options
    {
        unsigned start_mbps;
        unsigned fps;
        unsigned packet_size;
    } moonlight_network_options_t;

    /* http_port is the PC's Sunshine port; 0 selects the default. */
    int moonlight_backend_refresh(const char *host, uint16_t http_port,
                                  moonlight_backend_snapshot_t *snapshot);
    int moonlight_backend_health(const char *host, uint16_t http_port,
                                 moonlight_backend_snapshot_t *snapshot);
    /* Read-only questions: no stream is started and no app is started or closed. */
    int moonlight_backend_check(const char *host, uint16_t http_port,
                                moonlight_connection_check_t *check);
    /* Compares the PC at `host` with the one saved at `known_host`; when it is the same PC,
       the pairing works at both addresses afterwards. */
    moonlight_backend_identity_t
    moonlight_backend_check_identity(const char *known_host, uint16_t known_port, const char *host,
                                     uint16_t http_port, uint16_t https_port);
    /* one_time_pin and passphrase are null when the PIN is typed on the PC. With them,
       the state stays at PREPARING until the PC has answered: there is no PIN to show. */
    int moonlight_backend_pair_start(const char *host, uint16_t http_port, const char *console_name,
                                     const char *one_time_pin, const char *passphrase);
    moonlight_backend_pair_state_t
    moonlight_backend_pair_poll(moonlight_backend_snapshot_t *snapshot, char pin[5]);
    int moonlight_backend_forget_pin(const char *host, uint16_t http_port);
    int moonlight_backend_unpair(const char *host, uint16_t http_port,
                                 moonlight_backend_snapshot_t *snapshot);
    int moonlight_backend_stop_app(const char *host, uint16_t http_port,
                                   moonlight_backend_snapshot_t *snapshot);
    /* Asks a paired PC to sleep, at most once. A running app is quit first only when it is
       confirmed_app_id. The PC is not refreshed: it may be asleep already. */
    host_sleep_result_t moonlight_backend_sleep(const char *host, uint16_t http_port,
                                                int confirmed_app_id);
    /* Finds the highest PyroWave bitrate the network carries reliably, in about 30 seconds,
       and stores it in *mbps. It starts no stream and changes nothing. */
    moonlight_network_outcome_t
    moonlight_backend_test_network(const char *host, uint16_t http_port,
                                   const moonlight_network_options_t *options,
                                   moonlight::network_test::Control *control, unsigned *mbps);
    /* From another thread: ends the test that uses `control`, and only that one. */
    void moonlight_backend_cancel_network_test(moonlight::network_test::Control *control);
    int moonlight_backend_fetch_app_artwork(const char *host, uint16_t http_port,
                                            uint16_t https_port, int app_id);
    const unsigned char *moonlight_backend_find_app_artwork(int app_id, size_t *size);
    void moonlight_backend_clear_app_artwork(void);

#ifdef __cplusplus
}
#endif

#endif
