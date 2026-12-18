/*
 * ps5-native-app-boilerplate - Apollo server commands from /serverinfo.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

// Apollo's crypto::PERM::server_cmd: _operation (1 << 16) << 4.
#define GS_PERMISSION_SERVER_COMMANDS 0x00100000u

    typedef struct
    {
        bool permission_known; // the reply carried <Permission>
        uint32_t permission;
        unsigned count;
        char (*names)[64]; // capacity rows of 64 bytes
        unsigned capacity;
    } gs_server_commands_t;

    // Reads <Permission> and every <ServerCommand> from a /serverinfo reply. Names
    // keep the host's order, since a command's position is the index the host runs;
    // commands past `capacity` are dropped, never renumbered. A name longer than a
    // row is cut at a UTF-8 character boundary. Returns GS_OK or GS_OUT_OF_MEMORY.
    int gs_parse_server_commands(const char *xml, size_t length, gs_server_commands_t *out);

#ifdef __cplusplus
}
#endif
