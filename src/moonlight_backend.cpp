/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "moonlight_backend.hpp"
#include "moonlight_config.hpp"
#include "console_name.h"
#include "one_time_pin.h"
#if PROSPEROLIGHT_TEST_LAB
#include "test_lab_profile.hpp"
#endif
#include "server_endpoint.h"

#include "app_storage.hpp"
#include "user_profiles.hpp"

#include "gamestream/certgen.h"
#include "gamestream/client.h"
#include "gamestream/gs_errors.h"
#include "gamestream/gs_http.h"
#include "gamestream/mini_xml.h"
#include "gamestream/network_probe.h"
#include "lan_http_report.hpp"

#include <algorithm>
#include <chrono>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MOONLIGHT_IDENTITY_DIRECTORY (storage::paths().pairing)
#define MOONLIGHT_ARTWORK_SLOTS 6

static_assert(MOONLIGHT_BACKEND_HOST_ONE_TIME_PIN == GS_HOST_ONE_TIME_PIN);
static_assert(MOONLIGHT_BACKEND_HOST_NETWORK_TEST == GS_HOST_NETWORK_TEST);
static_assert(moonlight::network_test::kMissing == GS_PROBE_MISSING);

typedef struct artwork_slot
{
    int app_id;
    unsigned char *data;
    size_t size;
} artwork_slot_t;

static artwork_slot_t artwork_slots[MOONLIGHT_ARTWORK_SLOTS];

extern "C"
{
    int scePthreadCreate(void **thread, const void *attributes, void *(*entry)(void *),
                         void *argument, const char *name);
    int scePthreadDetach(void *thread);
}

typedef struct pairing_job
{
    volatile int state;
    char host[128];
    uint16_t http_port;
    char console_name[CONSOLE_NAME_MAX_LENGTH + 1];
    char pin[5];
    char passphrase[ONE_TIME_PASSPHRASE_MAX_LENGTH + 1]; // empty: the PIN is typed on the PC
    moonlight_backend_snapshot_t snapshot;
    client_identity_t identity;
    gs_server_t server;
} pairing_job_t;

static pairing_job_t pairing_job;

static int session_identity_init(client_identity_t *identity, const char *directory)
{
#if PROSPEROLIGHT_TEST_LAB
    if (prosperolight::test_lab::active())
        return identity_init_existing(identity, directory, profiles::using_own_identity());
#endif
    return identity_init(identity, directory, profiles::using_own_identity());
}

static int read_host(const char *host, uint16_t http_port, moonlight_backend_snapshot_t *snapshot,
                     bool fetch_library)
{
    client_identity_t identity;
    gs_server_t server;
    app_entry_t *apps = NULL;
    app_entry_t *app;
    int result;

    if (!snapshot || !host || !host[0])
        return GS_INVALID;

    *snapshot = {};
    memset(&identity, 0, sizeof(identity));
    memset(&server, 0, sizeof(server));
    snprintf(snapshot->host, sizeof(snapshot->host), "%s", host);
    snapshot->http_port = http_port;

    result = session_identity_init(&identity, MOONLIGHT_IDENTITY_DIRECTORY);
    if (result != GS_OK)
        goto done;

    http_init(&identity, 0);
    http_set_timeout_ms(3000);
    result = gs_init(&server, &identity, host, http_port);
    if (result != GS_OK)
        goto done;

    snapshot->online = 1;
    snapshot->paired = server.paired ? 1u : 0u;
    snapshot->https_port = server.https_port;
    snapshot->current_app_id = server.current_game;
    snapshot->hevc_supported = (server.server_codec_mode_support & SCM_MASK_HEVC) != 0;
    snapshot->pyrowave_profiles =
        server.server_codec_mode_support &
        (SCM_PYROWAVE | SCM_PYROWAVE_444 | SCM_PYROWAVE_HDR10 | SCM_PYROWAVE_HDR10_444);
    snapshot->host_capabilities = server.host_capabilities;
    memcpy(snapshot->mac, server.mac, sizeof(snapshot->mac));
    snapshot->mac_valid = server.mac_valid ? 1u : 0u;
    snapshot->main10_supported = (server.server_codec_mode_support & SCM_HEVC_MAIN10) != 0;
    snprintf(snapshot->server_version, sizeof(snapshot->server_version), "%s", server.app_version);
    snprintf(snapshot->name, sizeof(snapshot->name), "%s",
             server.hostname[0] ? server.hostname : "Sunshine PC");
    snprintf(snapshot->unique_id, sizeof(snapshot->unique_id), "%s", server.unique_id);
    if (!server.paired)
    {
        if (server.certificate_changed)
            snprintf(snapshot->error, sizeof(snapshot->error), "%s",
                     "PC certificate changed. Verify the PC and pair again.");
        goto done;
    }

    if (!fetch_library)
        goto done;
    if (gs_applist(&server, &apps) != GS_OK)
    {
        snprintf(snapshot->error, sizeof(snapshot->error), "Could not refresh app list: %s",
                 gs_error ? gs_error : "Unknown error");
        goto done;
    }
    snapshot->library_loaded = true;
    for (app = apps; app; app = app->next)
    {
        moonlight_backend_app_t output = {};
        output.id = app->id;
        output.hdr_supported = app->hdr_supported ? 1u : 0u;
        output.app_collector_game = app->app_collector_game ? 1u : 0u;
        snprintf(output.name, sizeof(output.name), "%s", app->name ? app->name : "Unnamed app");
        snapshot->apps.push_back(output);
    }
    snapshot->app_count = static_cast<uint32_t>(snapshot->apps.size());

done:
    snapshot->result = result;
    if (result != GS_OK)
        snprintf(snapshot->error, sizeof(snapshot->error), "%s",
                 gs_error ? gs_error : "Unknown error");
    xml_applist_free(apps);
    http_set_timeout_ms(0);
    identity_free(&identity);
    return result;
}

int moonlight_backend_refresh(const char *host, uint16_t http_port,
                              moonlight_backend_snapshot_t *snapshot)
{
    return read_host(host, http_port, snapshot, true);
}

int moonlight_backend_health(const char *host, uint16_t http_port,
                             moonlight_backend_snapshot_t *snapshot)
{
    return read_host(host, http_port, snapshot, false);
}

int moonlight_backend_check(const char *host, uint16_t http_port,
                            moonlight_connection_check_t *check)
{
    constexpr unsigned kRequests = 10;
    constexpr unsigned kPauseUs = 100000;
    client_identity_t identity;
    gs_server_t server;
    uint64_t total_us = 0;
    int result;

    if (!check || !host || !host[0])
        return GS_INVALID;
    *check = {};
    check->http_port = http_port ? http_port : MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT;
    memset(&identity, 0, sizeof(identity));
    memset(&server, 0, sizeof(server));
    result = session_identity_init(&identity, MOONLIGHT_IDENTITY_DIRECTORY);
    if (result != GS_OK)
    {
        identity_free(&identity);
        return result;
    }
    http_init(&identity, 0);
    http_set_timeout_ms(3000);
    result = gs_init(&server, &identity, host, http_port);
    if (server.http_port)
        check->http_port = server.http_port;
    // gs_init learns the HTTPS port from the HTTP answer: without one it stays zero.
    check->http_answers = server.https_port != 0;
    check->https_port = server.https_port      ? server.https_port
                        : check->http_port > 5 ? (uint16_t)(check->http_port - 5)
                                               : 47984;
    if (server.address[0])
        check->https_answers = http_probe(server.address, check->https_port) == GS_OK;
    if (check->http_answers)
    {
        if (result != GS_OK)
            check->pairing = MOONLIGHT_CHECK_PAIRING_UNKNOWN;
        else if (!server.server_certificate_pem[0])
            check->pairing = MOONLIGHT_CHECK_PAIRING_NONE;
        else
            check->pairing =
                server.paired ? MOONLIGHT_CHECK_PAIRING_VALID : MOONLIGHT_CHECK_PAIRING_INVALID;
        http_set_timeout_ms(1000);
        char path[96];
        snprintf(path, sizeof(path), "/serverinfo?uniqueid=%s", identity.client_id);
        for (unsigned i = 0; i < kRequests; ++i)
        {
            http_response_t response = {};
            if (i)
                usleep(kPauseUs);
            const auto started = std::chrono::steady_clock::now();
            const bool answered =
                http_get(server.address, check->http_port, 0, NULL, path, &response) == GS_OK;
            const auto took = (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(
                                  std::chrono::steady_clock::now() - started)
                                  .count();
            http_response_free(&response);
            ++check->requests;
            if (!answered)
                continue;
            check->minimum_us = check->answers ? std::min(check->minimum_us, took) : took;
            check->maximum_us = std::max(check->maximum_us, took);
            total_us += took;
            ++check->answers;
        }
        if (check->answers)
            check->average_us = (uint32_t)(total_us / check->answers);
    }
    http_set_timeout_ms(0);
    identity_free(&identity);
    return result;
}

moonlight_backend_identity_t moonlight_backend_check_identity(const char *known_host,
                                                              uint16_t known_port, const char *host,
                                                              uint16_t http_port,
                                                              uint16_t https_port)
{
    client_identity_t identity;
    int result;

    memset(&identity, 0, sizeof(identity));
    result = session_identity_init(&identity, MOONLIGHT_IDENTITY_DIRECTORY);
    if (result == GS_OK)
    {
        http_init(&identity, 0);
        http_set_timeout_ms(3000);
        result = gs_claim_endpoint(&identity, known_host, known_port, host, http_port, https_port);
        http_set_timeout_ms(0);
    }
    identity_free(&identity);
    return result == GS_OK            ? MOONLIGHT_BACKEND_IDENTITY_VERIFIED
           : result == GS_WRONG_STATE ? MOONLIGHT_BACKEND_IDENTITY_UNPAIRED
                                      : MOONLIGHT_BACKEND_IDENTITY_REFUSED;
}

static void *pairing_thread(void *unused)
{
    client_identity_t *identity = &pairing_job.identity;
    gs_server_t *server = &pairing_job.server;
    unsigned char random[2];
    int result;

    (void)unused;
    result = session_identity_init(identity, MOONLIGHT_IDENTITY_DIRECTORY);
    if (result != GS_OK)
        goto done;
    http_init(identity, 0);
    http_set_timeout_ms(3000);
    result = gs_init(server, identity, pairing_job.host, pairing_job.http_port);
    if (pairing_job.passphrase[0])
    {
        if (result == GS_OK && !server->paired)
        {
            http_set_timeout_ms(10000);
            result =
                gs_pair(server, pairing_job.pin, pairing_job.console_name, pairing_job.passphrase);
        }
        memset(pairing_job.pin, 0, sizeof(pairing_job.pin));
        goto paired;
    }
    if (result == GS_OK && !server->paired)
        result = rng_fill(identity, random, sizeof(random));
    if (result == GS_OK && !server->paired)
    {
        snprintf(pairing_job.pin, sizeof(pairing_job.pin), "%04u",
                 ((unsigned)random[0] << 8 | random[1]) % 10000u);
        __atomic_store_n(&pairing_job.state, MOONLIGHT_BACKEND_PAIR_WAITING, __ATOMIC_RELEASE);
        http_set_timeout_ms(MOONLIGHT_BACKEND_PAIR_TIMEOUT_SECONDS * 1000);
        result = gs_pair(server, pairing_job.pin, pairing_job.console_name, NULL);
    }
paired:
    http_set_timeout_ms(0);

done:
    memset(pairing_job.passphrase, 0, sizeof(pairing_job.passphrase));
    identity_free(identity);
    if (result == GS_OK)
        result = moonlight_backend_refresh(pairing_job.host, pairing_job.http_port,
                                           &pairing_job.snapshot);
    pairing_job.snapshot.result = result;
    if (result != GS_OK)
    {
        snprintf(pairing_job.snapshot.error, sizeof(pairing_job.snapshot.error), "%s",
                 gs_error ? gs_error : "Pairing failed");
    }
    __atomic_store_n(&pairing_job.state,
                     result == GS_OK && pairing_job.snapshot.paired
                         ? MOONLIGHT_BACKEND_PAIR_SUCCEEDED
                         : MOONLIGHT_BACKEND_PAIR_FAILED,
                     __ATOMIC_RELEASE);
    return NULL;
}

int moonlight_backend_pair_start(const char *host, uint16_t http_port, const char *console_name,
                                 const char *one_time_pin, const char *passphrase)
{
    void *thread = NULL;
    int create_result;
    const int state = __atomic_load_n(&pairing_job.state, __ATOMIC_ACQUIRE);

    if (!host || !host[0] || !console_name_valid(console_name))
        return GS_INVALID;
    if ((one_time_pin || passphrase) &&
        (!one_time_pin_valid(one_time_pin) || !one_time_passphrase_valid(passphrase)))
        return GS_INVALID;
    if (state == MOONLIGHT_BACKEND_PAIR_PREPARING || state == MOONLIGHT_BACKEND_PAIR_WAITING)
        return GS_WRONG_STATE;

    pairing_job = {};
    snprintf(pairing_job.host, sizeof(pairing_job.host), "%s", host);
    snprintf(pairing_job.console_name, sizeof(pairing_job.console_name), "%s", console_name);
    if (one_time_pin)
    {
        snprintf(pairing_job.pin, sizeof(pairing_job.pin), "%s", one_time_pin);
        snprintf(pairing_job.passphrase, sizeof(pairing_job.passphrase), "%s", passphrase);
    }
    pairing_job.http_port = http_port;
    snprintf(pairing_job.snapshot.host, sizeof(pairing_job.snapshot.host), "%s", host);
    pairing_job.snapshot.http_port = http_port;
    __atomic_store_n(&pairing_job.state, MOONLIGHT_BACKEND_PAIR_PREPARING, __ATOMIC_RELEASE);

    create_result = scePthreadCreate(&thread, NULL, pairing_thread, NULL, "moonlight-pair");
    if (create_result != 0)
    {
        pairing_job.snapshot.result = GS_FAILED;
        snprintf(pairing_job.snapshot.error, sizeof(pairing_job.snapshot.error),
                 "Pair worker thread create failed (0x%08x)", (unsigned)create_result);
        __atomic_store_n(&pairing_job.state, MOONLIGHT_BACKEND_PAIR_FAILED, __ATOMIC_RELEASE);
        return GS_FAILED;
    }
    scePthreadDetach(thread);
    return GS_OK;
}

moonlight_backend_pair_state_t moonlight_backend_pair_poll(moonlight_backend_snapshot_t *snapshot,
                                                           char pin[5])
{
    const moonlight_backend_pair_state_t state =
        (moonlight_backend_pair_state_t)__atomic_load_n(&pairing_job.state, __ATOMIC_ACQUIRE);

    if (pin)
    {
        if (state >= MOONLIGHT_BACKEND_PAIR_WAITING)
            memcpy(pin, pairing_job.pin, sizeof(pairing_job.pin));
        else
            pin[0] = '\0';
    }
    if (snapshot &&
        (state == MOONLIGHT_BACKEND_PAIR_SUCCEEDED || state == MOONLIGHT_BACKEND_PAIR_FAILED))
        *snapshot = pairing_job.snapshot;
    return state;
}

static int run_paired_action(const char *host, uint16_t http_port,
                             moonlight_backend_snapshot_t *snapshot, int (*action)(gs_server_t *),
                             const char *not_paired_error)
{
    client_identity_t identity;
    gs_server_t server;
    char action_error[sizeof(snapshot->error)];
    int result;

    if (!snapshot || !host || !host[0] || !action)
        return GS_INVALID;

    *snapshot = {};
    memset(&identity, 0, sizeof(identity));
    memset(&server, 0, sizeof(server));
    snprintf(snapshot->host, sizeof(snapshot->host), "%s", host);
    snapshot->http_port = http_port;
    result = session_identity_init(&identity, MOONLIGHT_IDENTITY_DIRECTORY);
    if (result != GS_OK)
    {
        identity_free(&identity);
        goto done;
    }
    http_init(&identity, 0);
    http_set_timeout_ms(3000);
    result = gs_init(&server, &identity, host, http_port);
    if (result == GS_OK && !server.paired)
    {
        gs_error = not_paired_error;
        result = GS_WRONG_STATE;
    }
    if (result == GS_OK)
        result = action(&server);
    snprintf(action_error, sizeof(action_error), "%s",
             result == GS_OK ? "" : (gs_error ? gs_error : "Action failed"));
    http_set_timeout_ms(0);
    identity_free(&identity);
    if (result == GS_OK)
        return moonlight_backend_refresh(host, http_port, snapshot);

    (void)moonlight_backend_refresh(host, http_port, snapshot);
    snapshot->result = result;
    snprintf(snapshot->error, sizeof(snapshot->error), "%s", action_error);
    return result;

done:
    snapshot->result = result;
    snprintf(snapshot->error, sizeof(snapshot->error), "%s", gs_error ? gs_error : "Action failed");
    return result;
}

int moonlight_backend_unpair(const char *host, uint16_t http_port,
                             moonlight_backend_snapshot_t *snapshot)
{
    return run_paired_action(host, http_port, snapshot, gs_unpair_selected_host,
                             "Client is not paired");
}

int moonlight_backend_forget_pin(const char *host, uint16_t http_port)
{
    char hostname[128], path[GS_HOST_PIN_PATH];
    if (!server_endpoint_parse(host, hostname, sizeof(hostname), http_port, &http_port) ||
        host_pin_path(path, MOONLIGHT_IDENTITY_DIRECTORY, hostname, http_port) != GS_OK)
        return GS_INVALID;
    return host_pin_forget(path);
}

int moonlight_backend_stop_app(const char *host, uint16_t http_port,
                               moonlight_backend_snapshot_t *snapshot)
{
    return run_paired_action(host, http_port, snapshot, gs_quit_app,
                             "Pair this client before stopping an app");
}

// The probes of one network test, on a PC that was just asked who it is.
static moonlight_network_outcome_t probe_network(gs_server_t *server,
                                                 const moonlight_network_options_t *options,
                                                 moonlight::network_test::Control *control,
                                                 unsigned *mbps)
{
    using namespace moonlight::network_test;
    Search search(options->start_mbps, highest_mbps(server->host_link_mbps));
    std::vector<uint32_t> arrivals;
    bool arrived = false, waited = false;

    while (search.mbps())
    {
        const unsigned trying = search.mbps();
        control->mbps = trying;
        control->confirming = search.bursts();
        Shape shape;
        shape.kbps = trying * 1000u;
        shape.packet_size = options->packet_size;
        shape.fps = search.bursts() ? std::clamp(options->fps, 10u, 500u) : 0u;
        shape.pace_kbps = search.bursts() ? pace_kbps(trying, server->host_link_mbps) : 0u;
        shape.ipv6 = http_last_ipv6()[0] != 0;
        arrivals.resize(shape.packets());
        const gs_probe_request_t request{shape.kbps, shape.packet_size, shape.fps, shape.pace_kbps};
        gs_probe_reply_t reply{};
        const gs_probe_outcome_t outcome =
            control->cancel ? GS_PROBE_CANCELLED
                            : gs_network_probe(server, &request, arrivals.data(),
                                               static_cast<uint32_t>(arrivals.size()), &reply);
        if (control->cancel || outcome == GS_PROBE_CANCELLED)
            return MOONLIGHT_NETWORK_CANCELLED;
        if (outcome == GS_PROBE_BUSY && !waited)
        {
            // A test cancelled a moment ago: the PC sends its two seconds to the end.
            waited = true;
            for (unsigned i = 0; i < 50 && !control->cancel; ++i)
                usleep(50000);
            continue;
        }
        if (outcome == GS_PROBE_BUSY)
            return MOONLIGHT_NETWORK_BUSY;
        if (outcome == GS_PROBE_REFUSED)
            return MOONLIGHT_NETWORK_UNSUPPORTED;
        if (outcome == GS_PROBE_NO_ANSWER)
            return MOONLIGHT_NETWORK_NO_ANSWER;
        if (outcome == GS_PROBE_BLOCKED && !arrived)
            return MOONLIGHT_NETWORK_BLOCKED;
        // Once packets have arrived, a probe without any was too much for the network.
        arrived = true;
        const Score result = score(shape, arrivals);
        const Verdict verdict = outcome == GS_PROBE_DONE
                                    ? judge(shape, result, reply.sent, reply.elapsed_ms)
                                    : Verdict::Fail;
        prosperolight_debug_line(
            "network-test",
            "mbps=%u fps=%u pace_kbps=%u sent=%u/%u in %.1f ms received=%u loss=%.3f%% "
            "window=%.2f%% late_ms=%.2f growth_ms=%.2f verdict=%u",
            trying, shape.fps, shape.pace_kbps, reply.sent, shape.packets(), reply.elapsed_ms,
            result.received, result.loss_percent, result.worst_window_percent, result.late_ms,
            result.growth_ms, static_cast<unsigned>(verdict));
        search.report(verdict);
    }
    *mbps = search.result();
    return *mbps ? MOONLIGHT_NETWORK_DONE : MOONLIGHT_NETWORK_UNRELIABLE;
}

moonlight_network_outcome_t
moonlight_backend_test_network(const char *host, uint16_t http_port,
                               const moonlight_network_options_t *options,
                               moonlight::network_test::Control *control, unsigned *mbps)
{
    client_identity_t identity;
    gs_server_t server;
    moonlight_network_outcome_t outcome = MOONLIGHT_NETWORK_NO_ANSWER;

    *mbps = 0;
    if (!host || !host[0])
        return outcome;
    memset(&identity, 0, sizeof(identity));
    memset(&server, 0, sizeof(server));
    if (session_identity_init(&identity, MOONLIGHT_IDENTITY_DIRECTORY) == GS_OK)
    {
        http_init(&identity, 0);
        http_set_timeout_ms(4000);
        const int found = gs_init(&server, &identity, host, http_port);
        // http_init() forgets an interruption: the flag still says that it was cancelled.
        if (control->cancel)
            outcome = MOONLIGHT_NETWORK_CANCELLED;
        else if (found == GS_OK)
            outcome = server.paired && (server.host_capabilities & GS_HOST_NETWORK_TEST)
                          ? probe_network(&server, options, control, mbps)
                          : MOONLIGHT_NETWORK_UNSUPPORTED;
        http_set_timeout_ms(0);
    }
    identity_free(&identity);
    return outcome;
}

void moonlight_backend_cancel_network_test(moonlight::network_test::Control *control)
{
    control->cancel = true;
    http_interrupt();
}

host_sleep_result_t moonlight_backend_sleep(const char *host, uint16_t http_port,
                                            int confirmed_app_id)
{
    client_identity_t identity;
    gs_server_t server;
    host_sleep_result_t result = HOST_SLEEP_FAILED;

    if (!host || !host[0])
        return result;
    memset(&identity, 0, sizeof(identity));
    memset(&server, 0, sizeof(server));
    if (session_identity_init(&identity, MOONLIGHT_IDENTITY_DIRECTORY) == GS_OK)
    {
        http_init(&identity, 0);
        http_set_timeout_ms(3000);
        const int found = gs_init(&server, &identity, host, http_port);
        if (found == GS_OK && server.paired)
            result = gs_put_to_sleep(&server, confirmed_app_id);
        http_set_timeout_ms(0);
    }
    identity_free(&identity);
    return result;
}

void moonlight_backend_clear_app_artwork(void)
{
    unsigned index;

    for (index = 0; index < MOONLIGHT_ARTWORK_SLOTS; ++index)
    {
        free(artwork_slots[index].data);
        memset(&artwork_slots[index], 0, sizeof(artwork_slots[index]));
    }
}

const unsigned char *moonlight_backend_find_app_artwork(int app_id, size_t *size)
{
    unsigned index;

    if (size)
        *size = 0;
    for (index = 0; index < MOONLIGHT_ARTWORK_SLOTS; ++index)
    {
        if (artwork_slots[index].app_id == app_id && artwork_slots[index].data)
        {
            if (size)
                *size = artwork_slots[index].size;
            return artwork_slots[index].data;
        }
    }
    return NULL;
}

int moonlight_backend_fetch_app_artwork(const char *host, uint16_t http_port, uint16_t https_port,
                                        int app_id)
{
    client_identity_t identity;
    http_response_t response = {};
    char path[128];
    unsigned slot;
    int result;

    if (!host || !host[0] || !https_port || app_id <= 0)
        return GS_INVALID;
    if (moonlight_backend_find_app_artwork(app_id, NULL))
        return GS_OK;

    memset(&identity, 0, sizeof(identity));
    result = session_identity_init(&identity, MOONLIGHT_IDENTITY_DIRECTORY);
    if (result != GS_OK)
    {
        identity_free(&identity);
        return result;
    }
    http_init(&identity, 0);
    http_set_timeout_ms(1500);
    snprintf(path, sizeof(path), "/appasset?appid=%d&AssetType=2&AssetIdx=0", app_id);
    char hostname[128];
    if (!server_endpoint_parse(host, hostname, sizeof(hostname), http_port, &http_port))
    {
        identity_free(&identity);
        return GS_INVALID;
    }
    char pin_path[GS_HOST_PIN_PATH], peer_pem[GS_HOST_CERT_CAPACITY];
    result = host_pin_path(pin_path, identity.directory, hostname, http_port);
    if (result == GS_OK)
        result = host_pin_load(pin_path, peer_pem);
    if (result == GS_OK && !peer_pem[0])
        result = GS_WRONG_STATE;
    if (result == GS_OK)
        result = http_get(hostname, https_port, 1, peer_pem, path, &response);
    http_set_timeout_ms(0);
    identity_free(&identity);
    if (result != GS_OK)
        return result;
    // Sunshine sends PNG; Punktfunk sends a library's JPEG or WebP as it is.
    const unsigned char *body = (const unsigned char *)response.body;
    if (response.length < 12 ||
        (memcmp(body, "\x89PNG\r\n\x1a\n", 8) != 0 && memcmp(body, "\xff\xd8\xff", 3) != 0 &&
         (memcmp(body, "RIFF", 4) != 0 || memcmp(body + 8, "WEBP", 4) != 0)))
    {
        http_response_free(&response);
        gs_error = "Sunshine app artwork is not a PNG, JPEG or WebP picture";
        return GS_INVALID;
    }

    for (slot = 0; slot < MOONLIGHT_ARTWORK_SLOTS; ++slot)
    {
        if (!artwork_slots[slot].data)
            break;
    }
    if (slot == MOONLIGHT_ARTWORK_SLOTS)
    {
        http_response_free(&response);
        return GS_WRONG_STATE;
    }
    artwork_slots[slot].data = (unsigned char *)response.body;
    artwork_slots[slot].size = response.length;
    artwork_slots[slot].app_id = app_id;
    return GS_OK;
}
