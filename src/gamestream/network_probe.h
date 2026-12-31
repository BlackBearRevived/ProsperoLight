/*
 * ps5-native-app-boilerplate - One run of Vibepollo's UDP network probe.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "client.h"

#ifdef __cplusplus
extern "C"
{
#endif

// What a probe's packet number has in place of an arrival time until it arrives.
#define GS_PROBE_MISSING UINT32_MAX

    typedef struct
    {
        unsigned kbps;        // on the wire, all headers counted
        unsigned packet_size; // the stream's packetSize
        unsigned fps;         // 0: packets spread evenly; else sent as this many frames a second
        unsigned pace_kbps;   // with fps: how fast each frame leaves the PC
    } gs_probe_request_t;

    typedef struct
    {
        uint32_t expected; // packets the PC meant to send, and sent
        uint32_t sent;
        double elapsed_ms; // how long it took the PC
    } gs_probe_reply_t;

    typedef enum
    {
        GS_PROBE_DONE = 0,
        GS_PROBE_CANCELLED,
        GS_PROBE_NO_ANSWER, // the HTTPS request failed
        GS_PROBE_BLOCKED,   // HTTPS works and no test packet got through
        GS_PROBE_BUSY,      // a stream or another probe is running on the PC
        GS_PROBE_REFUSED,   // not offered, or not to this console
    } gs_probe_outcome_t;

    /* Asks the PC for two seconds of test packets and stores when each arrived, in
     * microseconds, at its number in `arrival_us` (`capacity` entries). The packets come
     * to a socket set up like the stream's video socket. http_interrupt() ends it early. */
    gs_probe_outcome_t gs_network_probe(gs_server_t *server, const gs_probe_request_t *request,
                                        uint32_t *arrival_us, uint32_t capacity,
                                        gs_probe_reply_t *reply);

    // Reads the PC's report. GS_WRONG_STATE: the PC gave up after it had accepted the probe.
    int gs_parse_probe_reply(const char *xml, size_t length, gs_probe_reply_t *reply);

#ifdef __cplusplus
}
#endif
