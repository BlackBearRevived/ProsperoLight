/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>

#include <Limelight.h>

#include "../../include/moonlight_wol.hpp"
#include "certgen.h"
#include "host_launch_options.h"
#include "host_trust.h"
#include "mini_xml.h"
#include "power_actions.h"
#include "server_commands.h"

#ifdef __cplusplus
extern "C"
{
#endif

// Apollo server commands kept from /serverinfo: a command's position in this
// list is the index the host runs, so the list is never reordered.
#define GS_SERVER_COMMAND_MAX 32
#define GS_SERVER_COMMAND_NAME 64

// The host answers /launch only once the app has started, after it has made a
// virtual display and applied its display settings; that can take well over the
// default HTTP timeout (issue #194). Same limits as Moonlight-Qt.
#define GS_LAUNCH_TIMEOUT_MS 120000u
#define GS_RESUME_TIMEOUT_MS 30000u

// host_capabilities: bits 0-4 are flags the host sends by name, in the order
// load_server_info() reads them. This one is derived: the PC runs Apollo, whose
// web interface can create a one-time PIN.
#define GS_HOST_ONE_TIME_PIN (1u << 5)
// From the paired reply of a host with power actions (Vibepollo): it has the sleep
// request, the PC can sleep, and this console may ask for it.
#define GS_HOST_SLEEP_KNOWN (1u << 6)
#define GS_HOST_SLEEP_SUPPORTED (1u << 7)
#define GS_HOST_SLEEP_ALLOWED (1u << 8)
// From the same reply: every part of the UDP network probe that network_probe.c uses.
#define GS_HOST_NETWORK_TEST (1u << 9)

    typedef struct
    {
        SERVER_INFORMATION server_info;
        char address[128];
        // Where to stream: `address`, or the IPv6 address it last answered on.
        char route[128];
        unsigned short http_port;
        unsigned short https_port;
        bool paired;
        bool certificate_changed;
        int current_game;
        int server_major_version;
        int server_codec_mode_support;
        bool is_nvidia_software;
        unsigned host_capabilities;
        unsigned host_link_mbps; // the PC's network link, 0 when it does not say
        gs_host_mode_t requested_mode;
        uint8_t mac[MOONLIGHT_WOL_MAC_BYTES];
        bool mac_valid;
        char hostname[64];
        char unique_id[48];
        char app_version[32];
        char gfe_version[32];
        char server_certificate_pem[GS_HOST_CERT_CAPACITY];
        char pin_path[GS_HOST_PIN_PATH];
        char rtsp_session_url[256];
        // From the paired (HTTPS) /serverinfo reply. Apollo sends <Permission> and,
        // when this client may run them, one <ServerCommand> per command.
        bool permission_known;
        uint32_t permission;
        unsigned server_command_count;
        char server_commands[GS_SERVER_COMMAND_MAX][GS_SERVER_COMMAND_NAME];
        client_identity_t *identity;
    } gs_server_t;

    int gs_init(gs_server_t *server, client_identity_t *identity, const char *address,
                unsigned short http_port);
    /* Whether the PC at `address` is the one paired at `known_address`: it must hold the
     * pinned certificate, since any device can repeat a PC's identity. If it is, the pin is
     * copied to the new endpoint. GS_OK: the same PC. GS_WRONG_STATE: no pin to compare with.
     * GS_HOST_CERT_CHANGED: another device. Anything else: no answer. */
    int gs_claim_endpoint(client_identity_t *identity, const char *known_address,
                          unsigned short known_port, const char *address, unsigned short http_port,
                          unsigned short https_port);
    // passphrase is null when the player types the PIN on the PC. Otherwise pin is
    // a one-time PIN the PC created for that passphrase (Apollo).
    int gs_pair(gs_server_t *server, const char pin[4], const char *console_name,
                const char *passphrase);
    int gs_unpair(gs_server_t *server);
    int gs_unpair_selected_host(gs_server_t *server);
    int gs_applist(gs_server_t *server, app_entry_t **list);
    int gs_start_app(gs_server_t *server, STREAM_CONFIGURATION *configuration, int app_id,
                     bool sops, bool local_audio, int gamepad_mask,
                     const gs_host_options_t *options);
    int gs_quit_app(gs_server_t *server);
    /* Puts UTF-8 text on the PC's clipboard (Apollo and Vibepollo on Windows, during this
     * client's stream). GS_NOT_AUTHORIZED: the PC does not allow it. GS_WRONG_STATE: the PC
     * sees no stream of this client. GS_FAILED: it could not. GS_HTTP_NOT_FOUND: it has no
     * clipboard request. Anything else: no answer. The text is never logged. */
    int gs_set_clipboard(const gs_server_t *server, const char *text, size_t length);
    /* Asks the PC to sleep, at most once. A running app is quit first only when it is
     * confirmed_running_id; the PC then gets some seconds to close it. */
    host_sleep_result_t gs_put_to_sleep(gs_server_t *server, int confirmed_running_id);
    /* Whether the PC can change the bitrate of a running stream (Vibepollo). GS_OK: it
     * can; GS_HTTP_NOT_FOUND: it cannot; GS_NOT_AUTHORIZED: not for this client. */
    int gs_runtime_bitrate_offered(gs_server_t *server);
    /* Changes the bitrate of this client's running stream and stores what the PC
     * applied, which may be less. Errors: gs_parse_runtime_bitrate(). */
    int gs_set_runtime_bitrate(gs_server_t *server, unsigned kbps, unsigned *applied_kbps);
    int gs_prepare_app_switch(gs_server_t *server, int target_id, int confirmed_running_id);
    int gs_refresh_status(gs_server_t *server);
    /* No discovery fallback: test cleanup requires authenticated host status. */
    int gs_refresh_paired_status(gs_server_t *server);

#ifdef __cplusplus
}
#endif
