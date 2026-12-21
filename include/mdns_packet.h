/*
 * ps5-native-app-boilerplate - Reading and writing mDNS packets.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

/* Shared by the PC search (C++) and the console's name lookup (C). */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define DNS_A 1U
#define DNS_PTR 12U
#define DNS_SRV 33U
#define DNS_CLASS_IN 1U
#define DNS_HEADER_SIZE 12U
#define MDNS_PORT 5353U

static inline uint16_t read_u16(const uint8_t *data)
{
    return (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
}

static inline int ascii_equal(const char *left, const char *right)
{
    while (*left && *right)
    {
        unsigned char a = (unsigned char)*left++;
        unsigned char b = (unsigned char)*right++;
        if (a >= 'A' && a <= 'Z')
            a = (unsigned char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z')
            b = (unsigned char)(b + ('a' - 'A'));
        if (a != b)
            return 0;
    }
    return *left == *right;
}

static inline int read_name(const uint8_t *packet, size_t length, size_t *cursor, char *output,
                     size_t capacity)
{
    size_t position = *cursor;
    size_t return_position = 0;
    size_t written = 0;
    unsigned jumps = 0;

    if (!capacity)
        return 0;
    while (position < length && jumps <= length)
    {
        uint8_t label_length = packet[position++];
        if (label_length == 0)
        {
            if (!return_position)
                return_position = position;
            output[written] = 0;
            *cursor = return_position;
            return 1;
        }
        if ((label_length & 0xc0U) == 0xc0U)
        {
            uint16_t pointer;
            if (position >= length)
                return 0;
            pointer = (uint16_t)(((label_length & 0x3fU) << 8) | packet[position++]);
            if (pointer >= length)
                return 0;
            if (!return_position)
                return_position = position;
            position = pointer;
            ++jumps;
            continue;
        }
        if ((label_length & 0xc0U) != 0 || position + label_length > length)
            return 0;
        if (written && written + 1 < capacity)
            output[written++] = '.';
        while (label_length--)
        {
            if (written + 1 < capacity)
                output[written++] = (char)packet[position];
            ++position;
        }
    }
    return 0;
}

/* A question for the IPv4 addresses of `name`, answered straight to the sender.
   Returns the packet's length, or 0 when the name does not fit. */
static inline size_t mdns_address_query(const char *name, uint8_t *packet, size_t capacity)
{
    static const uint8_t header[DNS_HEADER_SIZE] = {0, 0, 0, 0, 0, 1};
    size_t length = DNS_HEADER_SIZE;

    if (capacity < DNS_HEADER_SIZE + 5)
        return 0;
    memcpy(packet, header, sizeof(header));
    for (;;)
    {
        const char *dot = strchr(name, '.');
        const size_t label = dot ? (size_t)(dot - name) : strlen(name);
        if (!label || label > 63 || length + 1 + label + 5 > capacity)
            return 0;
        packet[length++] = (uint8_t)label;
        memcpy(packet + length, name, label);
        length += label;
        if (!dot)
            break;
        name = dot + 1;
    }
    packet[length++] = 0;
    packet[length++] = 0;
    packet[length++] = DNS_A;
    packet[length++] = 0x80; /* a unicast reply is welcome */
    packet[length++] = DNS_CLASS_IN;
    return length;
}

/* The IPv4 addresses (network byte order) a reply gives for `name`, and the
   shortest time they stay valid. Records for other names are ignored. */
static inline unsigned mdns_read_addresses(const uint8_t *packet, size_t length, const char *name,
                                           uint32_t *addresses, unsigned capacity,
                                           uint32_t *ttl_seconds)
{
    char owner[256];
    size_t cursor = DNS_HEADER_SIZE;
    unsigned count = 0;
    uint32_t records;
    uint32_t index;

    if (length < DNS_HEADER_SIZE || !(read_u16(packet + 2) & 0x8000U))
        return 0;
    for (index = read_u16(packet + 4); index; --index)
    {
        if (!read_name(packet, length, &cursor, owner, sizeof(owner)) || cursor + 4 > length)
            return 0;
        cursor += 4;
    }
    records = (uint32_t)read_u16(packet + 6) + read_u16(packet + 8) + read_u16(packet + 10);
    for (index = 0; index < records && count < capacity; ++index)
    {
        uint16_t type, record_class, data_length;
        uint32_t ttl;

        if (!read_name(packet, length, &cursor, owner, sizeof(owner)) || cursor + 10 > length)
            break;
        type = read_u16(packet + cursor);
        record_class = read_u16(packet + cursor + 2) & 0x7fffU;
        ttl = ((uint32_t)read_u16(packet + cursor + 4) << 16) | read_u16(packet + cursor + 6);
        data_length = read_u16(packet + cursor + 8);
        cursor += 10;
        if (cursor + data_length > length)
            break;
        /* A lifetime of 0 withdraws the record. */
        if (type == DNS_A && record_class == DNS_CLASS_IN && data_length == 4 && ttl &&
            ascii_equal(owner, name))
        {
            if (!count || ttl < *ttl_seconds)
                *ttl_seconds = ttl;
            memcpy(&addresses[count++], packet + cursor, 4);
        }
        cursor += data_length;
    }
    return count;
}
