/*
 * ps5-native-app-boilerplate - Connect to whichever of a PC's addresses answers.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "tcp_connect.h"

#include <errno.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

enum
{
    MAX_ATTEMPTS = 8,
    NEXT_ATTEMPT_MS = 250,
    POLL_MS = 50,
};

typedef struct
{
    int socket;
    uint64_t deadline_ms;
    const struct addrinfo *address;
} attempt_t;

static uint64_t now_ms(void)
{
    struct timespec now = {0};
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static void failed(tcp_connect_result_t *result, const char *stage, int error)
{
    result->stage = stage;
    result->error = error;
}

/* Returns a socket that is connected or connecting, or -1. */
static int start(const struct addrinfo *address, int *connected, tcp_connect_result_t *result)
{
    int nonblocking = 1;
    const int id = socket(address->ai_family, address->ai_socktype, address->ai_protocol);

    *connected = 0;
    if (id < 0)
    {
        failed(result, "socket", errno);
        return -1;
    }
    if (ioctl(id, FIONBIO, &nonblocking) != 0)
        failed(result, "nonblocking", errno);
    else if (connect(id, address->ai_addr, address->ai_addrlen) == 0)
    {
        *connected = 1;
        return id;
    }
    else if (errno == EINPROGRESS || errno == EWOULDBLOCK)
        return id;
    else
        failed(result, "connect", errno);
    (void)close(id);
    return -1;
}

/* 1 connected, 0 still waiting, -1 failed. */
static int check(const attempt_t *attempt, int writable, tcp_connect_result_t *result)
{
    int error = 0;
    socklen_t size = sizeof(error);

    if (getsockopt(attempt->socket, SOL_SOCKET, SO_ERROR, &error, &size) != 0)
    {
        failed(result, "status", errno);
        return -1;
    }
    if (error)
    {
        failed(result, "connect", error);
        return -1;
    }
    if (writable)
        return 1;
    if (now_ms() < attempt->deadline_ms)
        return 0;
    failed(result, "timeout", 0);
    return -1;
}

int tcp_connect_first(const struct addrinfo *addresses, unsigned timeout_ms, int (*cancelled)(void),
                      tcp_connect_result_t *result)
{
    attempt_t attempts[MAX_ATTEMPTS];
    unsigned count = 0;
    uint64_t next_ms = 0;
    int winner = -1;

    *result = (tcp_connect_result_t){NULL, "address", 0};
    while (winner < 0 && !cancelled())
    {
        fd_set writable, broken;
        struct timeval wait = {0, POLL_MS * 1000};
        int highest = -1;

        if (addresses && count < MAX_ATTEMPTS && (!count || now_ms() >= next_ms))
        {
            const struct addrinfo *address = addresses;
            int connected;
            const int id = start(address, &connected, result);

            addresses = address->ai_next;
            if (connected)
            {
                winner = id;
                result->address = address;
            }
            else if (id >= 0)
            {
                attempts[count++] = (attempt_t){id, now_ms() + timeout_ms, address};
                next_ms = now_ms() + NEXT_ATTEMPT_MS;
            }
            continue;
        }
        if (!count)
            break;

        FD_ZERO(&writable);
        FD_ZERO(&broken);
        for (unsigned i = 0; i < count; ++i)
        {
            FD_SET(attempts[i].socket, &writable);
            FD_SET(attempts[i].socket, &broken);
            if (attempts[i].socket > highest)
                highest = attempts[i].socket;
        }
        if (select(highest + 1, NULL, &writable, &broken, &wait) < 0)
        {
            if (errno == EINTR)
                continue;
            failed(result, "wait", errno);
            break;
        }
        for (unsigned i = 0; i < count && winner < 0;)
        {
            const int state =
                check(&attempts[i], FD_ISSET(attempts[i].socket, &writable) != 0, result);
            if (state == 0)
            {
                ++i;
                continue;
            }
            if (state > 0)
            {
                winner = attempts[i].socket;
                result->address = attempts[i].address;
            }
            else
            {
                (void)close(attempts[i].socket);
                next_ms = 0; /* no reason to wait for this one */
            }
            --count;
            for (unsigned next = i; next < count; ++next)
                attempts[next] = attempts[next + 1];
        }
    }
    for (unsigned i = 0; i < count; ++i)
        (void)close(attempts[i].socket);
    if (winner >= 0)
    {
        int blocking = 0;
        if (ioctl(winner, FIONBIO, &blocking) != 0)
        {
            failed(result, "blocking", errno);
            (void)close(winner);
            winner = -1;
        }
    }
    return winner;
}
