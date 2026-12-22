/*
 * ps5-native-app-boilerplate - Persistent presentation and endpoint policies.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "ipv6_text.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Strict decimal parsing for both user-supplied and negotiated ports. */
static inline int server_port_parse(const char *text, uint16_t *port)
{
    if (!text || !text[0] || !port)
        return 0;
    uint32_t value = 0;
    for (const char *digit = text; *digit; ++digit)
    {
        if (*digit < '0' || *digit > '9')
            return 0;
        value = value * 10 + (unsigned)(*digit - '0');
        if (value > 65535)
            return 0;
    }
    if (!value)
        return 0;
    *port = (uint16_t)value;
    return 1;
}

/* A host name, IPv4 address or IPv6 address, the last in brackets when a port follows.
 * An optional suffix specifies the server HTTP port, not its Web UI port. */
static inline int server_endpoint_parse(const char *input, char *host, size_t capacity,
                                        uint16_t fallback_port, uint16_t *port)
{
    if (!input || !host || !port || !capacity || !input[0])
        return 0;
    uint8_t address[IPV6_BYTES];
    char text[IPV6_TEXT_SIZE];
    uint16_t value = fallback_port ? fallback_port : 47989;
    const char *rest = ipv6_endpoint(input, address);
    if (rest)
    {
        ipv6_format(address, text);
        if (strlen(text) >= capacity ||
            (*rest && (*rest != ':' || !server_port_parse(rest + 1, &value))))
            return 0;
        memcpy(host, text, strlen(text) + 1);
        *port = value;
        return 1;
    }
    const char *colon = strchr(input, ':');
    const size_t length = colon ? (size_t)(colon - input) : strlen(input);
    if (!length || length >= capacity)
        return 0;
    for (size_t i = 0; i < length; ++i)
        if ((unsigned char)input[i] <= 32 || input[i] == '/' || input[i] == '[' || input[i] == ']')
            return 0;
    if (colon && !server_port_parse(colon + 1, &value))
        return 0;
    memcpy(host, input, length);
    host[length] = 0;
    *port = (uint16_t)value;
    return 1;
}
