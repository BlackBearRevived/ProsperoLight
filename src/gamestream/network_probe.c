/*
 * ps5-native-app-boilerplate - One run of Vibepollo's UDP network probe.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The PC opens a UDP port, names it in the headers of its HTTPS reply and holds the body
 * back. The console answers with the request's token from its own socket, the PC sends
 * two seconds of numbered packets there, and the body says how many it sent. All of it
 * happens on the calling thread: the packets are received between headers and body.
 */

#include "network_probe.h"
#include "gs_errors.h"
#include "gs_http.h"
#include "gs_log.h"
#include "mini_xml.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum
{
    TOKEN_LENGTH = 32,
    SEQUENCE_LENGTH = 4,
    PAYLOAD_OVERHEAD = 48, // what a stream's packet carries besides packetSize
    MAX_PACKET_SIZE = 1392,
    HELLO_PAUSE_US = 100000,
    // The PC waits 1.5 seconds for the token; a moment more for its first packet.
    FIRST_PACKET_US = 1800000,
    // Two seconds of sending, and what is still on its way after that.
    RECEIVE_US = 2150000,
    WAIT_MS = 20,
    // The receive buffer moonlight-common-c asks for in a PyroWave stream, and how it
    // settles for less: the largest size the system accepts, in these steps.
    STREAM_BUFFER_PACKETS = 8192,
    STREAM_PACKET_HEADER = 16,
    BUFFER_STEP = 16384,
};

typedef struct
{
    int socket;
    size_t payload;
    char token[TOKEN_LENGTH + 1];
    uint32_t *arrival_us;
    uint32_t planned;
    uint32_t received;
} probe_receiver_t;

static uint64_t now_us(void)
{
    struct timespec now = {0};
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u;
}

static int open_receiver(int family, unsigned packet_size, uint16_t *port)
{
    struct sockaddr_storage address = {0};
    socklen_t length =
        family == AF_INET6 ? sizeof(struct sockaddr_in6) : sizeof(struct sockaddr_in);
    int buffer = STREAM_BUFFER_PACKETS * (int)(packet_size + STREAM_PACKET_HEADER);
    const int id = socket(family, SOCK_DGRAM, IPPROTO_UDP);

    if (id < 0)
        return -1;
    address.ss_family = (sa_family_t)family;
    if (bind(id, (const struct sockaddr *)&address, length) != 0 ||
        getsockname(id, (struct sockaddr *)&address, &length) != 0 ||
        fcntl(id, F_SETFL, O_NONBLOCK) != 0)
    {
        close(id);
        return -1;
    }
    while (setsockopt(id, SOL_SOCKET, SO_RCVBUF, &buffer, sizeof(buffer)) != 0 &&
           buffer > 2 * BUFFER_STEP)
        buffer -= BUFFER_STEP;
    *port = ntohs(family == AF_INET6 ? ((const struct sockaddr_in6 *)&address)->sin6_port
                                     : ((const struct sockaddr_in *)&address)->sin_port);
    return id;
}

// Runs once the PC has named its UDP port, before the reply's body is read.
static void receive_packets(void *context, const char *port_text)
{
    probe_receiver_t *receiver = context;
    struct sockaddr_storage peer;
    socklen_t peer_length;
    char *end;
    const unsigned long port = strtoul(port_text, &end, 10);
    unsigned char packet[MAX_PACKET_SIZE + PAYLOAD_OVERHEAD];
    const uint64_t started = now_us();
    uint64_t deadline = started + FIRST_PACKET_US;
    uint64_t next_hello = started;

    if (end == port_text || port < 1024 || port > 65535 || !http_last_peer(&peer, &peer_length))
        return;
    if (peer.ss_family == AF_INET6)
        ((struct sockaddr_in6 *)&peer)->sin6_port = htons((uint16_t)port);
    else
        ((struct sockaddr_in *)&peer)->sin_port = htons((uint16_t)port);

    while (receiver->received < receiver->planned && !http_is_interrupted())
    {
        // As in the stream: take everything that has arrived, and wait only when nothing has.
        const ssize_t length = recvfrom(receiver->socket, packet, sizeof(packet), 0, NULL, NULL);
        const uint64_t now = now_us();
        if (now >= deadline)
            break;
        if (length >= 0)
        {
            // The PC repeats the bare token until ours arrives; those are not measured.
            // Only the PC knows the token, so nothing else can pass for a test packet.
            if ((size_t)length != receiver->payload ||
                memcmp(packet, receiver->token, TOKEN_LENGTH) != 0)
                continue;
            const unsigned char *bytes = packet + TOKEN_LENGTH;
            const uint32_t sequence = (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
                                      (uint32_t)bytes[2] << 8 | bytes[3];
            if (sequence >= receiver->planned || receiver->arrival_us[sequence] != GS_PROBE_MISSING)
                continue;
            if (!receiver->received++)
                deadline = now + RECEIVE_US;
            receiver->arrival_us[sequence] = (uint32_t)(now - started);
            continue;
        }
        if (!receiver->received && now >= next_hello)
        {
            (void)sendto(receiver->socket, receiver->token, TOKEN_LENGTH, 0,
                         (const struct sockaddr *)&peer, peer_length);
            next_hello = now + HELLO_PAUSE_US;
        }
        struct pollfd ready = {.fd = receiver->socket, .events = POLLIN};
        (void)poll(&ready, 1, WAIT_MS);
    }
}

int gs_parse_probe_reply(const char *xml, size_t length, gs_probe_reply_t *reply)
{
    const char *names[] = {"expected", "sent", "elapsedMs"};
    double values[3];

    memset(reply, 0, sizeof(*reply));
    if (xml_status(xml, length) != 200)
        return GS_WRONG_STATE;
    for (unsigned i = 0; i < 3; ++i)
    {
        char *text = NULL;
        char *end = NULL;
        if (xml_search(xml, length, names[i], &text) != GS_OK || !text)
            return GS_FAILED;
        values[i] = strtod(text, &end);
        const bool valid = end != text && *end == '\0' && values[i] >= 0 && values[i] <= 1e8;
        free(text);
        if (!valid)
            return GS_FAILED;
    }
    reply->expected = (uint32_t)values[0];
    reply->sent = (uint32_t)values[1];
    reply->elapsed_ms = values[2];
    return GS_OK;
}

gs_probe_outcome_t gs_network_probe(gs_server_t *server, const gs_probe_request_t *request,
                                    uint32_t *arrival_us, uint32_t capacity,
                                    gs_probe_reply_t *reply)
{
    probe_receiver_t receiver = {.arrival_us = arrival_us, .planned = capacity};
    http_header_watch_t watch = {"X-PyroWave-Udp-Port:", receive_packets, &receiver, false};
    http_response_t response = {0};
    struct sockaddr_storage peer;
    socklen_t peer_length;
    unsigned char random[TOKEN_LENGTH / 2];
    char path[256];
    uint16_t port = 0;
    int status = 0;
    gs_probe_outcome_t outcome;

    memset(reply, 0, sizeof(*reply));
    for (uint32_t i = 0; i < capacity; ++i)
        arrival_us[i] = GS_PROBE_MISSING;
    if (request->packet_size > MAX_PACKET_SIZE)
        return GS_PROBE_REFUSED;
    // The PC sends to where the HTTPS request comes from: the same kind of address as the
    // request before this one.
    if (!http_last_peer(&peer, &peer_length) ||
        rng_fill(server->identity, random, sizeof(random)) != GS_OK)
        return GS_PROBE_NO_ANSWER;
    bytes_to_hex(random, receiver.token, sizeof(random));
    receiver.payload = request->packet_size + PAYLOAD_OVERHEAD;
    receiver.socket = open_receiver(peer.ss_family, request->packet_size, &port);
    if (receiver.socket < 0)
    {
        LOGE("Network probe: no UDP socket (%d)", errno);
        return GS_PROBE_BLOCKED;
    }
    int length = snprintf(path, sizeof(path),
                          "/pyrowave-udp-probe?kbps=%u&port=%u&packetsize=%u&token=%s&handshake=1",
                          request->kbps, port, request->packet_size, receiver.token);
    if (request->fps)
        snprintf(path + length, sizeof(path) - (size_t)length, "&fps=%u&pacekbps=%u", request->fps,
                 request->pace_kbps);
    const int result =
        http_get_watched(server->address, server->https_port, server->server_certificate_pem, path,
                         &watch, &status, &response);
    close(receiver.socket);
    if (http_is_interrupted())
        outcome = GS_PROBE_CANCELLED;
    else if (result != GS_OK)
        outcome = GS_PROBE_NO_ANSWER;
    else if (status != 200)
        outcome = status == 400 ? GS_PROBE_BUSY : GS_PROBE_REFUSED;
    else if (!watch.seen)
        outcome = GS_PROBE_REFUSED;
    else
    {
        // A PC that never got the token reports a failure instead of a count.
        const int parsed = gs_parse_probe_reply(response.body, response.length, reply);
        outcome = parsed == GS_WRONG_STATE || (parsed == GS_OK && !receiver.received)
                      ? GS_PROBE_BLOCKED
                  : parsed == GS_OK ? GS_PROBE_DONE
                                    : GS_PROBE_NO_ANSWER;
    }
    http_response_free(&response);
    return outcome;
}
