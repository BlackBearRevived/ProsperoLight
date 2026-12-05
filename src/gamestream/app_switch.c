// ps5-native-app-boilerplate - app switch.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "client.h"
#include "gs_errors.h"

int gs_prepare_app_switch(gs_server_t *server, int target_id, int confirmed_running_id)
{
    if (!server->current_game || server->current_game == target_id)
        return GS_OK;
    if (server->current_game != confirmed_running_id)
    {
        gs_error = "HOST_BUSY: another host app is active";
        return GS_WRONG_STATE;
    }
    int result = gs_refresh_paired_status(server);
    if (result != GS_OK)
        return result;
    if (!server->current_game || server->current_game == target_id)
        return GS_OK;
    if (server->current_game != confirmed_running_id)
    {
        gs_error = "The running app changed. Select the app again.";
        return GS_WRONG_STATE;
    }
    result = gs_quit_app(server);
    if (result != GS_OK)
        return result;
    result = gs_refresh_paired_status(server);
    if (result != GS_OK)
        return result;
    if (server->current_game)
    {
        gs_error = "The PC kept its running app; close it on the PC or restart Sunshine";
        return GS_WRONG_STATE;
    }
    return GS_OK;
}
