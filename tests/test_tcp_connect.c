/*
 * ps5-native-app-boilerplate - Connection racing over real loopback sockets.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "../src/gamestream/tcp_connect.c"
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>

enum
{
    TIMEOUT_MS = 1500
};
static int cancel_checks_left = -1;
static int cancelled(void)
{
    return cancel_checks_left >= 0 && cancel_checks_left-- == 0;
}

typedef struct
{
    struct sockaddr_in address;
    struct addrinfo info;
    int listener;
} endpoint_t;

/* backlog < 0: a port that refuses. */
static void endpoint(endpoint_t *out, int backlog)
{
    socklen_t size = sizeof(out->address);
    *out = (endpoint_t){0};
    out->address.sin_family = AF_INET;
    out->address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    out->listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(bind(out->listener, (struct sockaddr *)&out->address, size) == 0);
    assert(getsockname(out->listener, (struct sockaddr *)&out->address, &size) == 0);
    if (backlog >= 0)
        assert(listen(out->listener, backlog) == 0);
    out->info.ai_family = AF_INET;
    out->info.ai_socktype = SOCK_STREAM;
    out->info.ai_addr = (struct sockaddr *)&out->address;
    out->info.ai_addrlen = sizeof(out->address);
}

static uint64_t connect_ms(endpoint_t *first, endpoint_t *second, const endpoint_t *expected,
                           const char *stage)
{
    tcp_connect_result_t result;
    const uint64_t started = now_ms();
    first->info.ai_next = second ? &second->info : NULL;
    const int id = tcp_connect_first(&first->info, TIMEOUT_MS, cancelled, &result);
    assert((id >= 0) == (expected != NULL));
    if (expected)
    {
        int flags = 1;
        assert(result.address == &expected->info);
        assert(ioctl(id, FIONREAD, &flags) == 0 && flags == 0);
        close(id);
    }
    else if (stage)
        assert(strcmp(result.stage, stage) == 0);
    return now_ms() - started;
}

int main(void)
{
    endpoint_t good, other, refused, silent;
    int fill[8];

    endpoint(&good, 16);
    endpoint(&other, 16);
    endpoint(&refused, -1);
    /* A listener whose queue is full drops new connections without a word. */
    endpoint(&silent, 0);
    for (unsigned i = 0; i < 8; ++i)
    {
        int on = 1;
        fill[i] = socket(AF_INET, SOCK_STREAM, 0);
        assert(ioctl(fill[i], FIONBIO, &on) == 0);
        (void)connect(fill[i], silent.info.ai_addr, silent.info.ai_addrlen);
    }
    usleep(50000);

    assert(connect_ms(&good, NULL, &good, NULL) < 200);
    assert(connect_ms(&good, &other, &good, NULL) < 200); /* the first is preferred */
    assert(connect_ms(&refused, &good, &good, NULL) < 200);
    assert(connect_ms(&good, &silent, &good, NULL) < 200);
    const uint64_t raced = connect_ms(&silent, &good, &good, NULL);
    assert(raced >= NEXT_ATTEMPT_MS - 10 && raced < TIMEOUT_MS / 2);
    assert(connect_ms(&refused, NULL, NULL, "connect") < 200);
    const uint64_t waited = connect_ms(&silent, &refused, NULL, "timeout");
    assert(waited >= TIMEOUT_MS && waited < TIMEOUT_MS * 2);
    cancel_checks_left = 3;
    assert(connect_ms(&silent, NULL, NULL, NULL) < 500);

    for (unsigned i = 0; i < 8; ++i)
        close(fill[i]);
    puts("Connection racing: preference, refusal, silence and cancel PASS");
}
