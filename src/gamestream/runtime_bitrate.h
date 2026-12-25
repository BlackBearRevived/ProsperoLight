/*
 * ps5-native-app-boilerplate - Vibepollo's replies about a running stream's bitrate.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    // Whether the text of /api/abr/capabilities lists "runtime_bitrate".
    bool gs_reply_offers_runtime_bitrate(const char *json);

    // Reads the reply to /bitrate. GS_OK stores the kbps the PC applied. Otherwise
    // GS_NOT_AUTHORIZED: this client may not view streams; GS_WRONG_STATE: it has no
    // active stream; GS_INVALID: the PC cannot fit the value; GS_FAILED: anything else.
    int gs_parse_runtime_bitrate(const char *xml, size_t length, unsigned *applied_kbps);

#ifdef __cplusplus
}
#endif
