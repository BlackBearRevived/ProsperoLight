/*
 * ps5-native-app-boilerplate - Connect to whichever of a PC's addresses answers.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <netdb.h>

typedef struct tcp_connect_result
{
    const struct addrinfo *address; /* the one that answered */
    const char *stage;              /* what the last failure was */
    int error;
} tcp_connect_result_t;

/*
 * Tries the addresses in order, each a moment after the one before or as soon as
 * one fails, and keeps the first connection. An address that never answers costs
 * a fraction of a second instead of a whole timeout. Returns a blocking socket,
 * or -1. `cancelled` is asked about every 50 ms.
 */
int tcp_connect_first(const struct addrinfo *addresses, unsigned timeout_ms, int (*cancelled)(void),
                      tcp_connect_result_t *result);
