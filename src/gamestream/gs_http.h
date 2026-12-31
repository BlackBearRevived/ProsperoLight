/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <sys/socket.h>

#include "certgen.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct
    {
        char *body;
        size_t length;
    } http_response_t;

    /* A header of a 200 reply that has to be acted on before the body is read. */
    typedef struct
    {
        const char *name; /* with its colon */
        void (*found)(void *context, const char *value);
        void *context;
        bool seen;
    } http_header_watch_t;

    void http_init(client_identity_t *identity, int verbose);
    void http_set_timeout_ms(unsigned milliseconds);
    unsigned http_get_timeout_ms(void);
    void http_interrupt(void);
    /* The IPv6 address of the last connection, or "" when it was made over IPv4. */
    const char *http_last_ipv6(void);
    /* The address of the last connection, whose port is the PC's. False before the first. */
    bool http_last_peer(struct sockaddr_storage *address, socklen_t *length);
    bool http_is_interrupted(void);
    void http_clear_interrupt(void);
    int http_get(const char *host, unsigned short port, int use_tls, const char *peer_pem,
                 const char *path, http_response_t *response);
    /* A GET over TLS that calls watch->found once the headers are read, on this thread. GS_OK
     * for any complete answer: *status is its HTTP status. */
    int http_get_watched(const char *host, unsigned short port, const char *peer_pem,
                         const char *path, http_header_watch_t *watch, int *status,
                         http_response_t *response);
    /* Sends `body` over TLS. GS_OK when the PC answered, whatever its `status`; the reply's
     * own body is not read, and neither body is logged. */
    int http_post(const char *host, unsigned short port, const char *peer_pem, const char *path,
                  const char *body, size_t body_length, int *status);
    /* A POST with an empty body, sent once. GS_OK for any complete answer: *status is its
     * HTTP status. Otherwise *status is 0 when the PC may have received the request, and
     * -1 when nothing was sent. */
    int http_post_empty(const char *host, unsigned short port, int use_tls, const char *peer_pem,
                        const char *path, int *status, http_response_t *response);
    /* GS_OK when something accepts a TCP connection there; nothing is sent. */
    int http_probe(const char *host, unsigned short port);
    void http_response_free(http_response_t *response);

#ifdef __cplusplus
}
#endif
