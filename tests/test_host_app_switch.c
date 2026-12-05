// ps5-native-app-boilerplate - test host app switch.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "client.h"
#include "gs_errors.h"
#include <assert.h>

const char *gs_error;
static int polls, quits, next_app, final_app, failed_poll;

int gs_refresh_paired_status(gs_server_t *server)
{
    ++polls;
    if (polls == failed_poll)
        return GS_IO_ERROR;
    server->current_game = polls == 1 ? next_app : final_app;
    return GS_OK;
}

int gs_quit_app(gs_server_t *server)
{
    ++quits;
    server->current_game = 0;
    return GS_OK;
}

static void check(int running, int confirmed, int before, int after, int failure, int expected,
                  int expected_quits)
{
    gs_server_t server = {.current_game = running};
    next_app = before;
    final_app = after;
    failed_poll = failure;
    quits = polls = 0;
    assert(gs_prepare_app_switch(&server, 9, confirmed) == expected);
    assert(quits == expected_quits);
}

int main(void)
{
    check(0, 0, 0, 0, 0, GS_OK, 0);
    check(9, 0, 0, 0, 0, GS_OK, 0);
    check(5, 0, 5, 0, 0, GS_WRONG_STATE, 0);
    check(5, 5, 7, 0, 0, GS_WRONG_STATE, 0);
    check(5, 5, 0, 0, 0, GS_OK, 0);
    check(5, 5, 9, 0, 0, GS_OK, 0);
    check(5, 5, 5, 0, 1, GS_IO_ERROR, 0);
    check(5, 5, 5, 0, 2, GS_IO_ERROR, 1);
    check(5, 5, 5, 5, 0, GS_WRONG_STATE, 1);
    check(5, 5, 5, 0, 0, GS_OK, 1);
}
