// ps5-native-app-boilerplate - host trust client.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include "gs_errors.h"
#include "client.h"
#include "gs_http.h"
#include "host_trust.h"
#include "network_probe.h"
#include <assert.h>
#include <psa/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Only gs_init() needs these two; the test host sends no MAC address.
int moonlight_wol_parse_mac(const char *text, uint8_t out_mac[MOONLIGHT_WOL_MAC_BYTES])
{
    (void)text;
    (void)out_mac;
    return 0;
}

void LiInitializeServerInformation(PSERVER_INFORMATION information)
{
    memset(information, 0, sizeof(*information));
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    assert(psa_crypto_init() == PSA_SUCCESS);
    client_identity_t identity;
    bool private_pair = strcmp(argv[3], "private-pair") == 0;
    bool own = private_pair || strcmp(argv[3], "private") == 0;
    assert(identity_init(&identity, argv[1], own) == GS_OK);
    if (own && !private_pair)
    {
        assert(strlen(identity.client_id) == 16);
        assert(strcmp(identity.client_id, "0123456789ABCDEF") != 0);
        char id[17];
        strcpy(id, identity.client_id);
        identity_free(&identity);
        assert(identity_init_existing(&identity, argv[1], true) == GS_OK);
        assert(strcmp(identity.client_id, id) == 0);
        puts(id);
        identity_free(&identity);
        return 0;
    }
    if (!own)
        assert(strcmp(identity.client_id, "0123456789ABCDEF") == 0);
    uint16_t port = (uint16_t)strtoul(argv[2], NULL, 10);
    char path[GS_HOST_PIN_PATH], pem[GS_HOST_CERT_CAPACITY];
    assert(host_pin_path(path, argv[1], "127.0.0.1", port) == GS_OK);
    assert(host_pin_load(path, pem) == GS_OK);
    if (strcmp(argv[3], "save") == 0)
    {
        assert(host_pin_load(argv[4], pem) == GS_OK && pem[0]);
        assert(host_pin_save(path, pem) == GS_OK);
    }
    else if (private_pair || strcmp(argv[3], "pair") == 0)
    {
        gs_server_t server = {0};
        server.identity = &identity;
        server.http_port = port;
        strcpy(server.address, "127.0.0.1");
        http_init(&identity, 0);
        http_set_timeout_ms(2000);
        assert(gs_pair(&server, "1234", "Den&updateState=0", NULL) == GS_INVALID);
        // Exercise the largest supported PEM together with an escaped name.
        // Padding only the in-memory copy leaves the saved identity untouched.
        size_t length = strlen(identity.cert_pem);
        memset(identity.cert_pem + length, '\n', sizeof(identity.cert_pem) - 1 - length);
        bytes_to_hex((const unsigned char *)identity.cert_pem, identity.cert_hex,
                     sizeof(identity.cert_pem) - 1);
        // The test host records the initial request and declines the PIN.
        assert(gs_pair(&server, "1234", argv[4], NULL) == GS_NOT_AUTHORIZED);
        assert(!server.paired);
    }
    else if (strcmp(argv[3], "handshake") == 0)
    {
        // "PIN" or "PIN:passphrase". Reports whether the host offers one-time
        // PINs, then the outcome, for the test host to compare.
        char pin[5];
        const char *passphrase = strchr(argv[4], ':');
        snprintf(pin, sizeof(pin), "%.4s", argv[4]);
        gs_server_t server;
        http_init(&identity, 0);
        http_set_timeout_ms(5000);
        assert(gs_init(&server, &identity, "127.0.0.1", port) == GS_OK);
        printf("one-time=%d\n", (server.host_capabilities & GS_HOST_ONE_TIME_PIN) != 0);
        int result = gs_pair(&server, pin, "Living Room", passphrase ? passphrase + 1 : NULL);
        assert((result == GS_OK) == server.paired);
        printf("%s\n", server.paired ? "paired" : gs_error);
    }
    else if (strcmp(argv[3], "unpair") == 0)
    {
        gs_server_t server = {0};
        server.identity = &identity;
        server.paired = true;
        server.http_port = port;
        strcpy(server.address, "127.0.0.1");
        strcpy(server.pin_path, path);
        http_init(&identity, 0);
        int result = gs_unpair_selected_host(&server);
        assert(host_pin_load(path, pem) == GS_OK);
        if (strcmp(argv[4], "reject") == 0)
            assert(result != GS_OK && pem[0]);
        else
            assert(result == GS_OK && !pem[0] && !server.paired);
    }
    else if (strncmp(argv[3], "claim", 5) == 0)
    {
        // A saved PC ("desk.local") seems to answer at 127.0.0.1.
        char known[GS_HOST_PIN_PATH], before[GS_HOST_CERT_CAPACITY];
        assert(host_pin_path(known, argv[1], "desk.local", 47989) == GS_OK);
        http_init(&identity, 0);
        http_set_timeout_ms(2000);
        assert(host_pin_forget(known) == GS_OK);
        assert(gs_claim_endpoint(&identity, "desk.local", 47989, "127.0.0.1", port, port) ==
               GS_WRONG_STATE);
        assert(host_pin_load(argv[4], before) == GS_OK && before[0]);
        assert(host_pin_save(known, before) == GS_OK);
        const bool own_pin = strcmp(argv[3], "claim-pinned") == 0;
        if (!own_pin)
            assert(host_pin_forget(path) == GS_OK);
        const bool same = strcmp(argv[3], "claim-same") == 0;
        const int result =
            gs_claim_endpoint(&identity, "desk.local", 47989, "127.0.0.1", port, port);
        assert(result == (same ? GS_OK : GS_HOST_CERT_CHANGED));
        assert(host_pin_load(path, pem) == GS_OK);
        assert(same ? strcmp(pem, before) == 0 : own_pin == (pem[0] != 0));
        // The saved PC keeps its certificate until the launcher drops the old address.
        assert(host_pin_load(known, pem) == GS_OK && strcmp(pem, before) == 0);
    }
    else if (strcmp(argv[3], "clipboard") == 0)
    {
        // The text comes in a file: the test host compares the output with it.
        static gs_server_t server;
        char text[4096];
        FILE *file = fopen(argv[4], "rb");
        assert(file);
        const size_t length = fread(text, 1, sizeof(text), file);
        fclose(file);
        http_init(&identity, 0);
        http_set_timeout_ms(2000);
        server.identity = &identity;
        server.https_port = port;
        strcpy(server.address, "127.0.0.1");
        strcpy(server.server_certificate_pem, pem);
        printf("result=%d\n", gs_set_clipboard(&server, text, length));
    }
    else if (strcmp(argv[3], "bitrate") == 0)
    {
        // "offered" or "missing", then the kbps to ask for and the kbps to expect.
        char kind[16];
        unsigned kbps, expected, applied = 1;
        gs_server_t server = {0};
        assert(sscanf(argv[4], "%15s %u %u", kind, &kbps, &expected) == 3);
        server.identity = &identity;
        server.https_port = port;
        strcpy(server.address, "127.0.0.1");
        strcpy(server.server_certificate_pem, pem);
        http_init(&identity, 0);
        http_set_timeout_ms(2000);
        const bool offered = strcmp(kind, "offered") == 0;
        assert(gs_runtime_bitrate_offered(&server) == (offered ? GS_OK : GS_HTTP_NOT_FOUND));
        assert(gs_set_runtime_bitrate(&server, kbps, &applied) ==
               (offered ? GS_OK : GS_HTTP_NOT_FOUND));
        assert(applied == expected);
        // An interrupted request ends as an error, without an answer.
        http_interrupt();
        assert(gs_set_runtime_bitrate(&server, kbps, &applied) == GS_IO_ERROR && applied == 0);
        http_clear_interrupt();
    }
    else if (strcmp(argv[3], "ipv6") == 0)
    {
        http_response_t response = {0};
        assert(host_pin_load(argv[4], pem) == GS_OK && pem[0]);
        http_init(&identity, 0);
        http_set_timeout_ms(2000);
        assert(http_get("::1", port, 1, pem, "/", &response) == GS_OK && response.length == 2);
        assert(strcmp(http_last_ipv6(), "::1") == 0);
        http_response_free(&response);
    }
    else if (strcmp(argv[3], "sleep") == 0)
    {
        // The argument is the running app the player agreed to quit. Reports what the
        // PC offers and what became of the request.
        gs_server_t server;
        http_init(&identity, 0);
        http_set_timeout_ms(3000);
        assert(gs_init(&server, &identity, "127.0.0.1", port) == GS_OK && server.paired);
        const unsigned offered = server.host_capabilities / GS_HOST_SLEEP_KNOWN & 7u;
        const int result = gs_put_to_sleep(&server, atoi(argv[4]));
        printf("offered=%u result=%d\n", offered, result);
    }
    else if (strcmp(argv[3], "probe") == 0)
    {
        // "kbps packetsize fps pacekbps". Reports whether the PC offers the test, its link,
        // the outcome, and the packets sent and received.
        gs_probe_request_t request;
        gs_probe_reply_t reply;
        gs_server_t server;
        static uint32_t arrivals[4096];
        uint32_t received = 0, last = 0;
        assert(sscanf(argv[4], "%u %u %u %u", &request.kbps, &request.packet_size, &request.fps,
                      &request.pace_kbps) == 4);
        const uint32_t planned = request.kbps * 2000u / (8u * (request.packet_size + 134u));
        assert(planned <= sizeof(arrivals) / sizeof(arrivals[0]));
        http_init(&identity, 0);
        http_set_timeout_ms(4000);
        assert(gs_init(&server, &identity, "127.0.0.1", port) == GS_OK && server.paired);
        const int outcome = gs_network_probe(&server, &request, arrivals, planned, &reply);
        for (uint32_t i = 0; i < planned; ++i)
        {
            if (arrivals[i] == GS_PROBE_MISSING)
                continue;
            ++received;
            assert(arrivals[i] >= last || i == 1); // the first two are sent swapped
            last = arrivals[i];
        }
        printf("offered=%d link=%u outcome=%d sent=%u/%u received=%u\n",
               (server.host_capabilities & GS_HOST_NETWORK_TEST) != 0, server.host_link_mbps,
               outcome, reply.sent, reply.expected, received);
    }
    else if (strcmp(argv[3], "proof") == 0)
    {
        // Independent SHA-1 and SHA-256 vectors over challenge || signature || secret.
        unsigned char challenge[16] = {1}, secret[16] = {2}, sig[] = {3, 4, 5}, response[32];
        size_t length;
        mbedtls_x509_crt cert = {0};
        cert.sig.p = sig;
        cert.sig.len = sizeof(sig);
        hex_to_bytes(argv[4], response, &length);
        assert(host_challenge_matches(&cert, challenge, secret, response, length == 32));
        ++challenge[0];
        assert(!host_challenge_matches(&cert, challenge, secret, response, length == 32));
    }
    else
    {
        http_init(&identity, 0);
        http_set_timeout_ms(2000);
        http_response_t response = {0};
        int result = http_get("127.0.0.1", port, 1, pem, "/", &response);
        if (strcmp(argv[4], "trusted") == 0)
            assert(result == GS_OK && response.length == 2);
        else
            assert(result == GS_HOST_CERT_CHANGED);
        http_response_free(&response);
    }
    identity_free(&identity);
}
