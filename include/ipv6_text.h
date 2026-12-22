/*
 * ps5-native-app-boilerplate - IPv6 addresses as text.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum
{
    IPV6_BYTES = 16,
    IPV6_TEXT_SIZE = 40, /* eight groups of four digits, and the terminator */
};

static inline int ipv6_hex_digit(char c)
{
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

/* The dotted IPv4 address that may end an IPv6 one ("64:ff9b::192.0.2.1"). */
static inline int ipv6_parse_dotted(const char *text, size_t length, uint8_t bytes[4])
{
    const char *end = text + length;
    for (unsigned part = 0; part < 4; ++part)
    {
        unsigned value = 0, digits = 0;
        for (; text < end && *text >= '0' && *text <= '9'; ++text)
        {
            value = value * 10 + (unsigned)(*text - '0');
            if (++digits > 3 || value > 255)
                return 0;
        }
        if (!digits || (part < 3 && (text == end || *text++ != '.')))
            return 0;
        bytes[part] = (uint8_t)value;
    }
    return text == end;
}

/* Reads exactly `length` characters. No brackets, port or zone ("%eth0"). */
static inline int ipv6_parse_span(const char *text, size_t length, uint8_t address[IPV6_BYTES])
{
    uint8_t bytes[IPV6_BYTES] = {0};
    size_t at = 0, used = 0, gap = IPV6_BYTES + 1;

    if (length >= 2 && text[0] == ':' && text[1] == ':')
    {
        gap = 0;
        at = 2;
    }
    while (at < length)
    {
        const size_t start = at;
        unsigned value = 0;
        while (at < length && ipv6_hex_digit(text[at]) >= 0)
            value = value * 16 + (unsigned)ipv6_hex_digit(text[at++]);
        if (at < length && text[at] == '.')
        {
            if (used + 4 > IPV6_BYTES ||
                !ipv6_parse_dotted(text + start, length - start, bytes + used))
                return 0;
            used += 4;
            break;
        }
        if (at == start || at - start > 4 || used + 2 > IPV6_BYTES)
            return 0;
        bytes[used++] = (uint8_t)(value >> 8);
        bytes[used++] = (uint8_t)value;
        if (at == length)
            break;
        if (text[at++] != ':')
            return 0;
        if (at < length && text[at] == ':')
        {
            if (gap <= IPV6_BYTES)
                return 0;
            gap = used;
            ++at;
        }
        else if (at == length)
            return 0;
    }
    if (gap <= IPV6_BYTES)
    {
        if (used == IPV6_BYTES)
            return 0;
        memmove(bytes + IPV6_BYTES - (used - gap), bytes + gap, used - gap);
        memset(bytes + gap, 0, IPV6_BYTES - used);
    }
    else if (used != IPV6_BYTES)
        return 0;
    memcpy(address, bytes, IPV6_BYTES);
    return 1;
}

static inline int ipv6_parse(const char *text, uint8_t address[IPV6_BYTES])
{
    return ipv6_parse_span(text, strlen(text), address);
}

/* The one canonical spelling (RFC 5952), so an address is saved once. */
static inline void ipv6_format(const uint8_t address[IPV6_BYTES], char text[IPV6_TEXT_SIZE])
{
    unsigned best = 8, best_length = 1;
    size_t used = 0;
    for (unsigned i = 0; i < 8; ++i)
    {
        unsigned length = 0;
        while (i + length < 8 && !address[(i + length) * 2] && !address[(i + length) * 2 + 1])
            ++length;
        if (length > best_length)
        {
            best = i;
            best_length = length;
        }
        i += length;
    }
    text[0] = '\0';
    for (unsigned i = 0; i < 8; ++i)
    {
        if (i == best)
        {
            used += (size_t)snprintf(text + used, IPV6_TEXT_SIZE - used, "::");
            i += best_length - 1;
            continue;
        }
        used += (size_t)snprintf(text + used, IPV6_TEXT_SIZE - used, "%s%x",
                                 used && text[used - 1] != ':' ? ":" : "",
                                 (unsigned)address[i * 2] << 8 | address[i * 2 + 1]);
    }
}

/* An address that means the same PC from anywhere on its network: not loopback,
 * IPv4-mapped, multicast, or link-local (which needs a zone). */
static inline int ipv6_is_usable(const uint8_t address[IPV6_BYTES])
{
    return (address[0] || address[1]) && address[0] != 0xff &&
           !(address[0] == 0xfe && (address[1] & 0xc0) == 0x80);
}

/* The address at the start of "2001:db8::10", "[2001:db8::10]" or
 * "[2001:db8::10]:47989". Returns what follows it, or NULL when `text` does not
 * start with one. Only the bracketed form can be followed by a port. */
static inline const char *ipv6_endpoint(const char *text, uint8_t address[IPV6_BYTES])
{
    const int bracketed = *text == '[';
    const char *start = text + bracketed;
    const size_t length = strspn(start, "0123456789abcdefABCDEF:.");
    const char *end = start + length;
    if (!ipv6_parse_span(start, length, address) || (bracketed && *end != ']'))
        return NULL;
    return end + bracketed;
}

/* Around a host before ":port": printf("%s%s%s:%u", open, host, close, port). */
static inline const char *ipv6_open(const char *host)
{
    return strchr(host, ':') ? "[" : "";
}

static inline const char *ipv6_close(const char *host)
{
    return strchr(host, ':') ? "]" : "";
}
