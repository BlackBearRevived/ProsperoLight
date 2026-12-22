/*
 * ps5-native-app-boilerplate / ProsperoLight - Native socket adapter checks.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <unistd.h>
// Do not interpose Linux libc while exercising the PS5 adapter.
#define socket test_socket
#define bind test_bind
#define listen test_listen
#define accept test_accept
#define connect test_connect
#define send test_send
#define sendto test_sendto
#define recv test_recv
#define recvfrom test_recvfrom
#define setsockopt test_setsockopt
#define getsockopt test_getsockopt
#define getsockname test_getsockname
#define getpeername test_getpeername
#define shutdown test_shutdown
#define getaddrinfo test_getaddrinfo
#define freeaddrinfo test_freeaddrinfo
#define usleep test_usleep
#define perror test_perror
#include "../platform/ps5/ps5_sockets.c"
#include <assert.h>

static int fail_create, fail_control, fail_wait, native_errno = EIO;
static unsigned destroyed;
int *sceNetErrnoLoc(void)
{
    return &native_errno;
}
int sceKernelUsleep(uint32_t us)
{
    (void)us;
    return 0;
}
int sceNetEpollCreate(const char *name, int flags)
{
    (void)name;
    (void)flags;
    return fail_create ? -1 : 42;
}
/* A pretend network: what a responder sends, and what the DNS server knows. */
static uint8_t reply[128];
static size_t reply_length;
static unsigned questions, answer_after, dns_lookups, sockets_open;
static int dns_timeout, reply_pending;
static uint32_t dns_address;
static const char *dns_address6;
static unsigned dns_lookups6;
static int ipv6_routed;
static struct sockaddr_in responder;

int sceNetSocket(const char *name, int domain, int type, int protocol)
{
    (void)name;
    assert(type == SOCK_DGRAM && protocol == IPPROTO_UDP);
    ++sockets_open;
    return domain == AF_INET6 ? 66 : 77;
}
int sceNetSocketClose(int socket_id)
{
    assert(socket_id == 77 || socket_id == 66);
    --sockets_open;
    return 0;
}
int sceNetSendto(int socket_id, const void *buffer, size_t length, int flags,
                 const struct sockaddr *address, socklen_t address_length)
{
    const struct sockaddr_in *group = (const struct sockaddr_in *)address;
    (void)flags;
    assert(socket_id == 77 && buffer && length > 12 && address_length == sizeof(*group));
    assert(group->sin_addr.s_addr == inet_addr("224.0.0.251") && group->sin_port == htons(5353));
    reply_pending = ++questions >= answer_after && reply_length;
    return (int)length;
}
int sceNetPoolCreate(const char *name, int size, int flags)
{
    (void)name;
    (void)size;
    (void)flags;
    return 1;
}
int sceNetPoolDestroy(int pool)
{
    return pool - 1;
}
int sceNetResolverCreate(const char *name, int pool, int flags)
{
    (void)name;
    (void)flags;
    return pool;
}
int sceNetResolverDestroy(int resolver)
{
    return resolver - 1;
}
int sceNetResolverStartNtoa(int resolver, const char *host, uint32_t *address, int timeout,
                            int retries, int flags)
{
    (void)resolver;
    (void)host;
    (void)retries;
    (void)flags;
    ++dns_lookups;
    dns_timeout = timeout;
    *address = dns_address;
    return dns_address ? 0 : -1;
}
int sceNetResolverStartNtoa6(int resolver, const char *host, void *address, int timeout,
                             int retries, int flags)
{
    (void)resolver;
    (void)host;
    (void)retries;
    (void)flags;
    assert(timeout == 1000000);
    ++dns_lookups6;
    return dns_address6 && ipv6_parse(dns_address6, address) ? 0 : -1;
}
/* The console's own IPv6 address, when it has one that leads anywhere. */
int sceNetConnect(int socket_id, const struct sockaddr *address, socklen_t length)
{
    assert(socket_id == 66 && address->sa_family == AF_INET6 &&
           length == sizeof(struct sockaddr_in6));
    return ipv6_routed ? 0 : -1;
}
int sceNetGetsockname(int socket_id, struct sockaddr *address, socklen_t *length)
{
    struct sockaddr_in6 local = {.sin6_family = AF_INET6};
    assert(socket_id == 66 && *length == sizeof(local));
    assert(ipv6_parse("2001:db8::5", (uint8_t *)&local.sin6_addr));
    memcpy(address, &local, sizeof(local));
    return 0;
}
int sceNetEpollControl(int epoll, int operation, int socket_id, struct sce_net_epoll_event *event)
{
    assert(epoll == 42 && operation == SCE_NET_EPOLL_CTL_ADD && socket_id >= 0);
    assert(event->events == SCE_NET_EPOLLIN);
    return fail_control ? -1 : 0;
}
int sceNetEpollWait(int epoll, struct sce_net_epoll_event *events, int count, int timeout)
{
    if (sockets_open)
    {
        assert(epoll == 42 && count == 1 && timeout > 0 && timeout <= MDNS_ATTEMPT_MS * 1000);
        if (!reply_pending)
        {
            /* Time passes only here. */
            const struct timespec wait = {0, timeout * 1000L};
            nanosleep(&wait, NULL);
            return 0;
        }
        events[0].events = SCE_NET_EPOLLIN;
        events[0].data.value = 0;
        return 1;
    }
    assert(epoll == 42 && count > 0 && timeout == 5000);
    if (fail_wait)
        return -1;
    events[0].events = SCE_NET_EPOLLIN;
    events[0].data.value = 0;
    return 1;
}
int sceNetEpollDestroy(int epoll)
{
    assert(epoll == 42);
    ++destroyed;
    return 0;
}
int sceNetRecvfrom(int socket_id, void *buffer, size_t length, int flags, struct sockaddr *address,
                   socklen_t *address_length)
{
    if (socket_id == 77)
    {
        if (!reply_pending)
        {
            native_errno = EAGAIN;
            return -1;
        }
        reply_pending = 0;
        assert(length >= reply_length && *address_length == sizeof(responder));
        memcpy(buffer, reply, reply_length);
        memcpy(address, &responder, sizeof(responder));
        return (int)reply_length;
    }
    (void)flags;
    return length ? (int)length : -1;
}
int sceNetSetsockopt(int socket_id, int level, int option, const void *value, socklen_t length)
{
    (void)socket_id;
    (void)level;
    (void)option;
    (void)length;
    return *(const int *)value ? 0 : -1;
}
int sceNetGetsockopt(int socket_id, int level, int option, void *value, socklen_t *length)
{
    (void)socket_id;
    (void)level;
    (void)option;
    *length = sizeof(int);
    *(int *)value = 65536;
    return 0;
}

/* A reply to `name` with these addresses, sent by the second of them. */
static void answer(const char *name, uint32_t ttl, const char *first, const char *second)
{
    const char *addresses[] = {first, second};
    memset(reply, 0, 12);
    reply[2] = 0x84;
    reply[7] = 2;
    reply_length = 12;
    for (unsigned i = 0; i < 2; ++i)
    {
        uint8_t question[128];
        const size_t length = mdns_address_query(name, question, sizeof(question));
        const uint32_t address = inet_addr(addresses[i]);
        assert(length > 16);
        memcpy(reply + reply_length, question + 12, length - 12 - 2); /* name and type */
        reply_length += length - 12 - 2;
        const uint8_t rest[] = {0x80, 1, 0, 0, (uint8_t)(ttl >> 8), (uint8_t)ttl, 0, 4};
        memcpy(reply + reply_length, rest, sizeof(rest));
        memcpy(reply + reply_length + sizeof(rest), &address, 4);
        reply_length += sizeof(rest) + 4;
    }
    responder.sin_family = AF_INET;
    responder.sin_port = htons(5353);
    responder.sin_addr.s_addr = inet_addr(second);
}

static uint32_t first_address(const char *name, unsigned expected_count)
{
    struct addrinfo hints = {0}, *result = NULL;
    uint32_t address = 0;
    unsigned count = 0;
    hints.ai_socktype = SOCK_STREAM;
    const int error = getaddrinfo(name, "47989", &hints, &result);
    assert((error == 0) == (expected_count != 0) && sockets_open == 0);
    if (result)
        address = ((struct sockaddr_in *)result->ai_addr)->sin_addr.s_addr;
    for (struct addrinfo *info = result; info; info = info->ai_next, ++count)
    {
        assert(info->ai_family == AF_INET && info->ai_socktype == SOCK_STREAM);
        assert(((struct sockaddr_in *)info->ai_addr)->sin_port == htons(47989));
    }
    assert(count == expected_count);
    freeaddrinfo(result);
    return address;
}

static void check_names(void)
{
    /* An address or a DNS name never asks the local network. */
    dns_address = inet_addr("203.0.113.5");
    assert(first_address("192.168.1.9", 1) == inet_addr("192.168.1.9") && dns_lookups == 0);
    assert(first_address("pc.example.org", 1) == dns_address && dns_timeout == 5000000);
    assert(first_address("notlocal", 1) == dns_address &&
           first_address(".local", 1) == dns_address);
    assert(questions == 0 && dns_lookups == 3);

    /* The address that answered comes first; the next lookups are remembered. */
    answer("My-PC.local", 120, "10.7.0.2", "192.168.1.50");
    assert(first_address("my-pc.local", 2) == inet_addr("192.168.1.50"));
    assert(first_address("MY-PC.local", 2) == inet_addr("192.168.1.50"));
    assert(questions == 1 && dns_lookups == 3);

    /* A lost question is asked again. */
    answer("second.local", 120, "192.168.1.60", "192.168.1.61");
    questions = 0;
    answer_after = 2;
    assert(first_address("second.local", 2) == inet_addr("192.168.1.61") && questions == 2);
    answer_after = 0;

    /* A short lifetime is respected: the PC may have moved. */
    answer("third.local", 1, "192.168.1.70", "192.168.1.71");
    questions = 0;
    assert(first_address("third.local", 2) == inet_addr("192.168.1.71"));
    const struct timespec expiry = {1, 100000000L};
    nanosleep(&expiry, NULL);
    answer("third.local", 1, "192.168.1.80", "192.168.1.81");
    assert(first_address("third.local", 2) == inet_addr("192.168.1.81") && questions == 2);

    /* Replies for another name or from another port are not answers: DNS is
     * asked, briefly. */
    dns_lookups = 0;
    assert(first_address("fourth.local", 1) == dns_address);
    answer("fourth.local", 120, "192.168.1.90", "192.168.1.91");
    responder.sin_port = htons(4000);
    assert(first_address("fourth.local", 1) == dns_address);
    assert(dns_lookups == 2 && dns_timeout == 1000000);

    /* Nobody knows the name: an answer within two seconds, nothing remembered. */
    dns_address = 0;
    reply_length = 0;
    const uint64_t started = monotonic_ms();
    assert(first_address("nobody.local", 0) == 0 && monotonic_ms() - started < 2000);
    answer("nobody.local", 120, "192.168.1.95", "192.168.1.96");
    assert(first_address("nobody.local", 2) == inet_addr("192.168.1.96"));
    puts("Name lookup: mDNS, cache and DNS fallback PASS");
}

/* The addresses in order, as text: "203.0.113.5 2001:db8::10". */
static void check_lookup(const char *name, int family, const char *expected)
{
    struct addrinfo hints = {.ai_family = family, .ai_socktype = SOCK_STREAM}, *result = NULL;
    char list[160] = "", text[IPV6_TEXT_SIZE];
    const int error = getaddrinfo(name, "47989", &hints, &result);
    assert((error != 0) == !expected[0] && sockets_open == 0);
    for (struct addrinfo *info = result; info; info = info->ai_next)
    {
        const int is_ipv6 = info->ai_family == AF_INET6;
        const struct sockaddr_in6 *ipv6 = (const struct sockaddr_in6 *)info->ai_addr;
        const struct sockaddr_in *ipv4 = (const struct sockaddr_in *)info->ai_addr;
        assert(info->ai_addr->sa_family == info->ai_family);
        assert(info->ai_addrlen == (is_ipv6 ? sizeof(*ipv6) : sizeof(*ipv4)));
        assert((is_ipv6 ? ipv6->sin6_port : ipv4->sin_port) == htons(47989));
        assert(__inet_ntop(info->ai_family,
                           is_ipv6 ? (const void *)&ipv6->sin6_addr : (const void *)&ipv4->sin_addr,
                           text, sizeof(text)) == text);
        if (list[0])
            strcat(list, " ");
        strcat(list, text);
    }
    freeaddrinfo(result);
    assert(strcmp(list, expected) == 0);
}

static void check_ipv6(void)
{
    uint8_t bytes[16];
    char text[IPV6_TEXT_SIZE];

    /* libcurl takes every name for an address unless this says 0. */
    assert(__inet_pton(AF_INET6, "prosperostore.net", bytes) == 0);
    assert(__inet_pton(AF_INET6, "192.168.1.9", bytes) == 0);
    assert(__inet_pton(AF_INET6, "2001:DB8:0::10", bytes) == 1 && bytes[15] == 0x10);
    assert(__inet_ntop(AF_INET6, bytes, text, 5) == NULL && errno == ENOSPC);

    /* Typed addresses need no lookup and stay in their family. */
    dns_lookups = dns_lookups6 = 0;
    check_lookup("2001:db8::10", AF_UNSPEC, "2001:db8::10");
    check_lookup("2001:db8::10", AF_INET, "");
    check_lookup("192.168.1.9", AF_INET6, "");
    assert(dns_lookups == 0 && dns_lookups6 == 0);

    /* Without IPv6 on the console, nothing changes. */
    dns_address = inet_addr("203.0.113.5");
    dns_address6 = "2001:db8::10";
    check_lookup("pc.example.org", AF_UNSPEC, "203.0.113.5");
    assert(dns_lookups == 1 && dns_lookups6 == 0);

    ipv6_routed = 1;
    check_lookup("pc.example.org", AF_UNSPEC, "203.0.113.5 2001:db8::10");
    check_lookup("pc.example.org", AF_INET, "203.0.113.5");
    assert(dns_lookups6 == 1);
    check_lookup("pc.example.org", AF_INET6, "2001:db8::10");
    dns_address = 0;
    check_lookup("pc.example.org", AF_UNSPEC, "2001:db8::10");
    dns_address6 = "fe80::1"; /* useless without a zone */
    check_lookup("pc.example.org", AF_UNSPEC, "");
    puts("IPv6 text, lookup and address order PASS");
}

int main(void)
{
    native_errno = EIO;
    struct pollfd fds[9];
    for (unsigned i = 0; i < 9; ++i)
        fds[i] = (struct pollfd){(int)i, POLLIN, 0};
    ps5_network_metrics_begin(1);
    assert(ps5_socket_poll(NULL, 1, 5) == -1 && errno == EINVAL);
    assert(ps5_socket_poll(NULL, 0, 5) == 0);
    assert(ps5_socket_poll(fds, 1, 5) == 1 && fds[0].revents == POLLIN);
    assert(ps5_socket_poll(fds, 8, 5) == 1);
    assert(ps5_socket_poll(fds, 9, 5) == 1);
    fail_create = 1;
    assert(ps5_socket_poll(fds, 1, 5) == -1);
    fail_create = 0;
    fail_control = 1;
    assert(ps5_socket_poll(fds, 9, 5) == -1);
    fail_control = 0;
    fail_wait = 1;
    assert(ps5_socket_poll(fds, 1, 5) == -1);
    assert(destroyed == 5);
    char buffer[100];
    assert(recvfrom(1, buffer, sizeof(buffer), 0, NULL, NULL) == 100);
    native_errno = EAGAIN;
    assert(recvfrom(1, buffer, 0, 0, NULL, NULL) == -1);
    native_errno = EIO;
    assert(recvfrom(1, buffer, 0, 0, NULL, NULL) == -1);
    int size = 32768;
    assert(setsockopt(1, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size)) == 0);
    ps5_network_metrics_t m = ps5_network_metrics_read();
    assert(m.poll_calls == 6 && m.heap_polls == 2);
    assert(m.packets == 1 && m.bytes == 100 && m.receive_errors == 1);
    assert(m.last_buffer_requested == 32768 && m.last_buffer_actual == 65536);
    size = 0;
    assert(setsockopt(1, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size)) == -1);
    m = ps5_network_metrics_read();
    assert(m.buffer_requests == 2 && m.buffer_failures == 1 && m.last_buffer_actual == 0);
    ps5_network_metrics_begin(0);
    assert(recvfrom(1, buffer, sizeof(buffer), 0, NULL, NULL) == 100);
    assert(ps5_network_metrics_read().packets == 0);
    puts("Socket stack/heap paths, cleanup and telemetry PASS");
    check_names();
    check_ipv6();
}
