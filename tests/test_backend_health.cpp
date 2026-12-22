/*
 * ps5-native-app-boilerplate - Host status and app-list transport regression.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "moonlight_backend.hpp"
#include "gamestream/client.h"
#include "gamestream/gs_errors.h"
#include "gamestream/gs_http.h"
#include <cassert>
#include <string>

static bool reachable = true, list_available = false, paired = true;
static int status_requests, list_requests;
// The connection check: what each port does, and every how many requests one is lost.
static bool https_open = true, pinned = true, https_fails = false;
static int plain_requests, lost_every;
static int claim_result = GS_OK;
static void *(*pair_worker)(void *);
static std::string paired_name;
static std::string paired_secret;

const char *gs_error = "timeout";
extern "C"
{
    int identity_init(client_identity_t *, const char *, bool)
    {
        return GS_OK;
    }
    void identity_free(client_identity_t *)
    {
    }
    void http_init(client_identity_t *, int)
    {
    }
    void http_set_timeout_ms(unsigned)
    {
    }
    int gs_init(gs_server_t *server, client_identity_t *, const char *, unsigned short)
    {
        ++status_requests;
        std::snprintf(server->address, sizeof(server->address), "%s", "192.0.2.1");
        server->http_port = 47989;
        server->https_port = reachable ? 47984 : 0;
        if (pinned)
            std::snprintf(server->server_certificate_pem, sizeof(server->server_certificate_pem),
                          "%s", "pin");
        if (reachable && https_fails)
            return GS_IO_ERROR;
        server->paired = paired;
        server->current_game = paired ? 42 : 0;
        return reachable ? GS_OK : GS_IO_ERROR;
    }
    int http_get(const char *, unsigned short port, int use_tls, const char *, const char *path,
                 http_response_t *)
    {
        assert(port == 47989 && !use_tls && std::strncmp(path, "/serverinfo", 11) == 0);
        ++plain_requests;
        return lost_every && plain_requests % lost_every == 0 ? GS_IO_ERROR : GS_OK;
    }
    int http_probe(const char *, unsigned short port)
    {
        assert(port == 47984);
        return https_open ? GS_OK : GS_IO_ERROR;
    }
    void http_response_free(http_response_t *)
    {
    }
    int gs_claim_endpoint(client_identity_t *, const char *, unsigned short, const char *,
                          unsigned short, unsigned short)
    {
        return claim_result;
    }
    int gs_applist(gs_server_t *, app_entry_t **list)
    {
        ++list_requests;
        *list = nullptr;
        return list_available ? GS_OK : GS_IO_ERROR;
    }
    void xml_applist_free(app_entry_t *)
    {
    }
    int scePthreadCreate(void **, const void *, void *(*entry)(void *), void *, const char *)
    {
        pair_worker = entry;
        return 0;
    }
    int scePthreadDetach(void *)
    {
        return 0;
    }
    int rng_fill(client_identity_t *, unsigned char *bytes, size_t size)
    {
        std::memset(bytes, 0, size);
        return GS_OK;
    }
    int gs_pair(gs_server_t *, const char pin[4], const char *name, const char *passphrase)
    {
        paired_secret = passphrase ? std::string(pin) + "/" + passphrase : "";
        paired_name = name;
        paired = true;
        return GS_OK;
    }
}

int main()
{
    const char *host = "192.0.2.1";
    moonlight_backend_snapshot_t state{};
    assert(moonlight_backend_health(host, 47989, &state) == GS_OK);
    assert(status_requests == 1 && list_requests == 0);
    assert(state.online && state.paired && state.current_app_id == 42 && !state.library_loaded);

    assert(moonlight_backend_refresh(host, 47989, &state) == GS_OK);
    assert(list_requests == 1 && state.online && state.paired && !state.library_loaded);
    assert(std::strstr(state.error, "timeout"));

    list_available = true;
    assert(moonlight_backend_refresh(host, 47989, &state) == GS_OK);
    assert(list_requests == 2 && state.library_loaded && state.apps.empty() && !state.error[0]);

    reachable = false;
    assert(moonlight_backend_refresh(host, 47989, &state) == GS_IO_ERROR);
    assert(!state.online && !state.library_loaded && list_requests == 2);

    // Only the certificate makes it the saved PC; silence is not proof.
    const auto check = [&](int result)
    {
        claim_result = result;
        return moonlight_backend_check_identity("desk.local", 47989, host, 47989, 47984);
    };
    assert(check(GS_OK) == MOONLIGHT_BACKEND_IDENTITY_VERIFIED);
    assert(check(GS_WRONG_STATE) == MOONLIGHT_BACKEND_IDENTITY_UNPAIRED);
    assert(check(GS_HOST_CERT_CHANGED) == MOONLIGHT_BACKEND_IDENTITY_REFUSED);
    assert(check(GS_IO_ERROR) == MOONLIGHT_BACKEND_IDENTITY_REFUSED);

    // The worker may start long after the launcher has released its input.
    reachable = true;
    paired = false;
    assert(moonlight_backend_pair_start(host, 47989, "Bad&name", nullptr, nullptr) == GS_INVALID);
    const std::string too_long(65, 'a');
    for (const char *pin : {"", "123", "12345", "12a4"})
        assert(moonlight_backend_pair_start(host, 47989, "PS5", pin, "pass") == GS_INVALID);
    for (const char *passphrase : {"", "abc", too_long.c_str()})
        assert(moonlight_backend_pair_start(host, 47989, "PS5", "1234", passphrase) == GS_INVALID);
    assert(moonlight_backend_pair_start(host, 47989, "PS5", "1234", nullptr) == GS_INVALID);
    assert(moonlight_backend_pair_start(host, 47989, "PS5", nullptr, "pass") == GS_INVALID);
    assert(!pair_worker);
    char name[] = "Living Room_1";
    assert(moonlight_backend_pair_start(host, 47989, name, nullptr, nullptr) == GS_OK);
    assert(moonlight_backend_pair_start(host, 47989, "Other PC", nullptr, nullptr) ==
           GS_WRONG_STATE);
    name[0] = '\0';
    assert(pair_worker);
    pair_worker(nullptr);
    assert(paired_name == "Living Room_1");
    assert(moonlight_backend_pair_poll(&state, nullptr) == MOONLIGHT_BACKEND_PAIR_SUCCEEDED);
    assert(state.paired && state.online && paired_secret.empty());

    // A one-time PIN from the PC: nothing to show, and both reach the handshake.
    paired = false;
    char pin[] = "0427", passphrase[] = "couch";
    assert(moonlight_backend_pair_start(host, 47989, "PS5", pin, passphrase) == GS_OK);
    pin[0] = passphrase[0] = '\0';
    char shown[5] = "x";
    assert(moonlight_backend_pair_poll(&state, shown) == MOONLIGHT_BACKEND_PAIR_PREPARING);
    assert(!shown[0]);
    pair_worker(nullptr);
    assert(paired_secret == "0427/couch");
    assert(moonlight_backend_pair_poll(&state, shown) == MOONLIGHT_BACKEND_PAIR_SUCCEEDED);
    assert(!shown[0]);

    // The connection check asks for the PC's status only: no app list, no launch.
    const int lists = list_requests;
    moonlight_connection_check_t connection{};
    assert(moonlight_backend_check(host, 0, &connection) == GS_OK);
    assert(connection.http_port == 47989 && connection.https_port == 47984);
    assert(connection.http_answers && connection.https_answers);
    assert(connection.pairing == MOONLIGHT_CHECK_PAIRING_VALID);
    assert(connection.requests == 10 && connection.answers == 10 && plain_requests == 10);
    assert(connection.minimum_us <= connection.average_us &&
           connection.average_us <= connection.maximum_us);
    // Paired here, refused by the PC; then never paired.
    paired = false;
    assert(moonlight_backend_check(host, 47989, &connection) == GS_OK);
    assert(connection.pairing == MOONLIGHT_CHECK_PAIRING_INVALID);
    pinned = false;
    assert(moonlight_backend_check(host, 47989, &connection) == GS_OK);
    assert(connection.pairing == MOONLIGHT_CHECK_PAIRING_NONE);
    // A closed HTTPS port leaves the pairing unknown; lost answers are counted.
    pinned = https_fails = true;
    https_open = false;
    lost_every = 5;
    plain_requests = 0;
    assert(moonlight_backend_check(host, 47989, &connection) != GS_OK);
    assert(connection.http_answers && !connection.https_answers);
    assert(connection.pairing == MOONLIGHT_CHECK_PAIRING_UNKNOWN);
    assert(connection.requests == 10 && connection.answers == 8);
    // A PC that is off is not asked ten more times.
    reachable = false;
    plain_requests = 0;
    assert(moonlight_backend_check(host, 47989, &connection) != GS_OK);
    assert(!connection.http_answers && !connection.answers && plain_requests == 0);
    assert(list_requests == lists);
}
