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
        server->paired = paired;
        server->current_game = paired ? 42 : 0;
        return reachable ? GS_OK : GS_IO_ERROR;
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
}
