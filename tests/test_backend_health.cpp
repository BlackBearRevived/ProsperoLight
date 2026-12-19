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

static bool reachable = true, list_available = false;
static int status_requests, list_requests;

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
        server->paired = true;
        server->current_game = 42;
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
}
