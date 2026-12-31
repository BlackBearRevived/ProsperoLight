/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include "client.h"
#include "../../include/console_name.h"
#include "../../include/one_time_pin.h"
#include "../../include/server_endpoint.h"
#include "gs_errors.h"
#include "gs_http.h"
#include "gs_log.h"
#include "runtime_bitrate.h"
#include "server_commands.h"

#include <mbedtls/aes.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha1.h>
#include <mbedtls/sha256.h>

#include <arpa/inet.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RSA_SIGNATURE_LENGTH 256u

static void hash_data(int use_sha256, const unsigned char *input, size_t length,
                      unsigned char output[32])
{
    memset(output, 0, 32);
    if (use_sha256)
        (void)mbedtls_sha256(input, length, output, 0);
    else
        (void)mbedtls_sha1(input, length, output);
}

static int aes_ecb(int encrypt, const unsigned char key[16], const unsigned char *input,
                   size_t length, unsigned char *output)
{
    mbedtls_aes_context aes;
    int result;

    if ((length & 15) != 0)
        return GS_INVALID;
    mbedtls_aes_init(&aes);
    result =
        encrypt ? mbedtls_aes_setkey_enc(&aes, key, 128) : mbedtls_aes_setkey_dec(&aes, key, 128);
    for (size_t offset = 0; result == 0 && offset < length; offset += 16)
        result = mbedtls_aes_crypt_ecb(&aes, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT,
                                       input + offset, output + offset);
    mbedtls_aes_free(&aes);
    return result == 0 ? GS_OK : GS_FAILED;
}

static int sign_message(client_identity_t *identity, const unsigned char *message, size_t length,
                        unsigned char *signature, size_t capacity, size_t *signature_length)
{
    unsigned char hash[32];
    (void)mbedtls_sha256(message, length, hash, 0);
    return mbedtls_pk_sign(&identity->key, MBEDTLS_MD_SHA256, hash, sizeof(hash), signature,
                           capacity, signature_length, mbedtls_ctr_drbg_random, &identity->rng) == 0
               ? GS_OK
               : GS_FAILED;
}

static bool verify_signature(const unsigned char *data, size_t data_length,
                             const unsigned char *signature, size_t signature_length,
                             const char *certificate_pem, const unsigned char challenge[16],
                             const unsigned char *response, int sha256)
{
    mbedtls_x509_crt certificate;
    unsigned char hash[32];
    bool valid = false;

    mbedtls_x509_crt_init(&certificate);
    if (mbedtls_x509_crt_parse(&certificate, (const unsigned char *)certificate_pem,
                               strlen(certificate_pem) + 1) == 0)
    {
        (void)mbedtls_sha256(data, data_length, hash, 0);
        valid = mbedtls_pk_verify(&certificate.pk, MBEDTLS_MD_SHA256, hash, sizeof(hash), signature,
                                  signature_length) == 0 &&
                host_challenge_matches(&certificate, challenge, data, response, sha256);
    }
    mbedtls_x509_crt_free(&certificate);
    return valid;
}

__attribute__((format(printf, 4, 5))) static int
api_get(gs_server_t *server, int https, http_response_t *response, const char *format, ...)
{
    // Leave room for the full hex certificate, escaped name and other /pair fields.
    char path[sizeof(server->identity->cert_hex) + 512];
    va_list arguments;
    int length;
    int result;

    va_start(arguments, format);
    length = vsnprintf(path, sizeof(path), format, arguments);
    va_end(arguments);
    if (length <= 0 || length >= (int)sizeof(path))
    {
        gs_error = "NVHTTP request path is too long";
        return GS_INVALID;
    }
    result = http_get(server->address, https ? server->https_port : server->http_port, https,
                      server->server_certificate_pem, path, response);
    // The stream looks the name up again; keep it on the address that works.
    if (result == GS_OK)
        snprintf(server->route, sizeof(server->route), "%s",
                 http_last_ipv6()[0] ? http_last_ipv6() : server->address);
    return result;
}

static int response_field(http_response_t *response, const char *field, char **output)
{
    *output = NULL;
    if (xml_status(response->body, response->length) != 200)
    {
        gs_error = "Sunshine returned an NVHTTP error status";
        return GS_ERROR;
    }
    return xml_search(response->body, response->length, field, output);
}

static int load_server_info(gs_server_t *server, bool https)
{
    char uuid[37];
    http_response_t response = {0};
    char *paired = NULL;
    char *current_game = NULL;
    char *state = NULL;
    char *https_port = NULL;
    char *app_version = NULL;
    char *gfe_version = NULL;
    char *codec_mode = NULL;
    char *hostname = NULL;
    char *unique_id = NULL;
    char *mac = NULL;
    int result;

    uuid_v4(server->identity, uuid);
    result = api_get(server, https, &response, "/serverinfo?uniqueid=%s&uuid=%s",
                     server->identity->client_id, uuid);
    if (result != GS_OK)
        return result;
    result = GS_INVALID;
    int status = xml_status(response.body, response.length);
    if (status != 200)
    {
        if (status == 401 || status == 403)
            result = GS_NOT_AUTHORIZED;
        gs_error = "serverinfo returned an error status";
        goto done;
    }
    if (xml_search(response.body, response.length, "currentgame", &current_game) != GS_OK ||
        xml_search(response.body, response.length, "PairStatus", &paired) != GS_OK ||
        xml_search(response.body, response.length, "appversion", &app_version) != GS_OK ||
        xml_search(response.body, response.length, "state", &state) != GS_OK)
        goto done;
    if (!current_game[0] || !paired[0] || !app_version[0] || !state[0])
        goto done;
    (void)xml_search(response.body, response.length, "HttpsPort", &https_port);
    (void)xml_search(response.body, response.length, "GfeVersion", &gfe_version);
    (void)xml_search(response.body, response.length, "ServerCodecModeSupport", &codec_mode);
    (void)xml_search(response.body, response.length, "hostname", &hostname);
    (void)xml_search(response.body, response.length, "uniqueid", &unique_id);
    (void)xml_search(response.body, response.length, "mac", &mac);
    server->host_capabilities = 0;
    server->host_link_mbps = 0;
    {
        const char *tags[] = {"VirtualDisplayCapable", "VirtualDisplayDriverReady",
                              "VirtualDisplayHDRCapable", "FrameLimiterSupported",
                              "VirtualDisplayFrameLimiterEnabled"};
        for (unsigned i = 0; i < 5; ++i)
        {
            char *value = NULL;
            if (xml_search(response.body, response.length, tags[i], &value) == GS_OK && value &&
                (!strcmp(value, "1") || !strcmp(value, "true")))
                server->host_capabilities |= 1u << i;
            free(value);
        }
    }
    {
        // Apollo and Vibepollo send <Permission>, also before pairing; Sunshine does
        // not. Vibepollo also sends <FrameLimiterSupported> and accepts one-time
        // PINs, but its web interface has no page that creates one.
        char *permission = NULL, *limiter = NULL;
        (void)xml_search(response.body, response.length, "Permission", &permission);
        (void)xml_search(response.body, response.length, "FrameLimiterSupported", &limiter);
        if (permission && permission[0] && !(limiter && limiter[0]))
            server->host_capabilities |= GS_HOST_ONE_TIME_PIN;
        free(permission);
        free(limiter);
    }
    // Apollo lists its server commands only to a paired client that may run them.
    server->permission_known = false;
    server->permission = 0;
    server->server_command_count = 0;
    if (https)
    {
        gs_server_commands_t commands = {false, 0, 0, server->server_commands,
                                         GS_SERVER_COMMAND_MAX};
        if (gs_parse_server_commands(response.body, response.length, &commands) == GS_OK)
        {
            server->permission_known = commands.permission_known;
            server->permission = commands.permission;
            server->server_command_count = commands.count;
        }
        gs_sleep_offer_t sleep;
        gs_parse_sleep_offer(response.body, response.length, &sleep);
        server->host_capabilities |= (sleep.known ? GS_HOST_SLEEP_KNOWN : 0u) |
                                     (sleep.supported ? GS_HOST_SLEEP_SUPPORTED : 0u) |
                                     (sleep.allowed ? GS_HOST_SLEEP_ALLOWED : 0u);
        // Vibepollo with PyroWave (first stable release: 2.0.1).
        const char *versions[] = {"PyroWaveUdpProbeVersion", "PyroWaveUdpHandshakeVersion",
                                  "PyroWaveUdpProbeBurstVersion"};
        unsigned known = 0;
        for (unsigned i = 0; i < 3; ++i)
        {
            char *value = NULL;
            known += xml_search(response.body, response.length, versions[i], &value) == GS_OK &&
                     value && !strcmp(value, "1");
            free(value);
        }
        server->host_capabilities |= known == 3 ? GS_HOST_NETWORK_TEST : 0u;
        char *link = NULL;
        if (xml_search(response.body, response.length, "PyroWaveHostLinkMbps", &link) == GS_OK &&
            link)
            server->host_link_mbps = (unsigned)strtoul(link, NULL, 10);
        free(link);
    }
    server->paired = !strcmp(paired, "1");
    server->current_game = atoi(current_game);
    server->server_major_version = atoi(app_version);
    server->server_codec_mode_support = codec_mode && codec_mode[0] ? atoi(codec_mode) : SCM_H264;
    server->is_nvidia_software = strstr(state, "MJOLNIR") != NULL;
    snprintf(server->app_version, sizeof(server->app_version), "%s", app_version);
    if (gfe_version)
        snprintf(server->gfe_version, sizeof(server->gfe_version), "%s", gfe_version);
    if (hostname)
        snprintf(server->hostname, sizeof(server->hostname), "%s", hostname);
    if (unique_id)
        snprintf(server->unique_id, sizeof(server->unique_id), "%s", unique_id);
    if (mac && moonlight_wol_parse_mac(mac, server->mac))
        server->mac_valid = true;
    /* Older servers omit HttpsPort. Malformed values must not wrap to another port. */
    server->https_port = server->http_port > 5 ? server->http_port - 5 : 47984;
    uint16_t negotiated_https_port;
    if (server_port_parse(https_port, &negotiated_https_port))
        server->https_port = negotiated_https_port;
    if (!strstr(state, "_SERVER_BUSY"))
        server->current_game = 0;
    result = GS_OK;

done:
    free(paired);
    free(current_game);
    free(state);
    free(https_port);
    free(app_version);
    free(gfe_version);
    free(codec_mode);
    free(hostname);
    free(unique_id);
    free(mac);
    http_response_free(&response);
    return result;
}

int gs_init(gs_server_t *server, client_identity_t *identity, const char *address,
            unsigned short http_port)
{
    int result;

    gs_error = "";
    memset(server, 0, sizeof(*server));
    server->identity = identity;
    if (!server_endpoint_parse(address, server->address, sizeof(server->address), http_port,
                               &server->http_port))
    {
        gs_error = "Invalid server address or HTTP port";
        return GS_INVALID;
    }
    result = load_server_info(server, false);
    if (result != GS_OK)
        return result;
    LOGI("HTTP serverinfo paired=%d https=%u app=%s codecs=0x%x", server->paired,
         server->https_port, server->app_version, server->server_codec_mode_support);
    server->paired = false;
    result =
        host_pin_path(server->pin_path, identity->directory, server->address, server->http_port);
    if (result == GS_OK)
        result = host_pin_load(server->pin_path, server->server_certificate_pem);
    if (result == GS_OK && server->server_certificate_pem[0])
        result = load_server_info(server, true);
    // A missing legacy pin or a rotated certificate requires a new PIN exchange.
    if (result == GS_HOST_CERT_CHANGED || result == GS_NOT_AUTHORIZED)
    {
        server->certificate_changed = result == GS_HOST_CERT_CHANGED;
        server->paired = false;
    }
    else if (result != GS_OK)
        return result;
    if (!server->paired)
        gs_error = "";
    LiInitializeServerInformation(&server->server_info);
    server->server_info.address = server->route;
    server->server_info.serverInfoAppVersion = server->app_version;
    server->server_info.serverInfoGfeVersion = server->gfe_version;
    server->server_info.serverCodecModeSupport = server->server_codec_mode_support;
    return GS_OK;
}

int gs_claim_endpoint(client_identity_t *identity, const char *known_address,
                      unsigned short known_port, const char *address, unsigned short http_port,
                      unsigned short https_port)
{
    char known_path[GS_HOST_PIN_PATH], path[GS_HOST_PIN_PATH], uuid[37], request[128];
    char known_pem[GS_HOST_CERT_CAPACITY], pem[GS_HOST_CERT_CAPACITY];
    http_response_t response = {0};
    int result = host_pin_path(known_path, identity->directory, known_address, known_port);

    if (result == GS_OK)
        result = host_pin_path(path, identity->directory, address, http_port);
    if (result == GS_OK)
        result = host_pin_load(known_path, known_pem);
    if (result != GS_OK)
        return result;
    if (!known_pem[0])
        return GS_WRONG_STATE;
    result = host_pin_load(path, pem);
    if (result != GS_OK)
        return result;
    // Paired here on its own: with the same certificate, or as another PC.
    if (pem[0] && strcmp(pem, known_pem) != 0)
        return GS_HOST_CERT_CHANGED;
    uuid_v4(identity, uuid);
    snprintf(request, sizeof(request), "/serverinfo?uniqueid=%s&uuid=%s", identity->client_id,
             uuid);
    result = http_get(address, https_port, 1, known_pem, request, &response);
    http_response_free(&response);
    // The certificate was verified before the PC could refuse this client.
    if (result == GS_NOT_AUTHORIZED)
        result = GS_OK;
    if (result == GS_OK && !pem[0])
        result = host_pin_save(path, known_pem);
    return result;
}

static int check_paired(http_response_t *response)
{
    char *paired = NULL;
    int result = response_field(response, "paired", &paired);
    if (result == GS_OK && (!paired || strcmp(paired, "1")))
    {
        gs_error = "Sunshine rejected pairing";
        result = GS_FAILED;
    }
    free(paired);
    http_response_free(response);
    return result;
}

static int valid_pin(const char pin[4])
{
    return pin && pin[0] >= '0' && pin[0] <= '9' && pin[1] >= '0' && pin[1] <= '9' &&
           pin[2] >= '0' && pin[2] <= '9' && pin[3] >= '0' && pin[3] <= '9' && pin[4] == '\0';
}

// Of the characters allowed in a console name, only space is not unreserved
// in a URL. Encode once for the entire handshake, including HTTPS confirmation.
static bool encode_console_name(const char *name, char encoded[3 * CONSOLE_NAME_MAX_LENGTH + 1])
{
    if (!console_name_valid(name))
        return false;
    while (*name)
    {
        if (*name == ' ')
        {
            memcpy(encoded, "%20", 3);
            encoded += 3;
        }
        else
            *encoded++ = *name;
        ++name;
    }
    *encoded = '\0';
    return true;
}

#define PAIR_PATH "/pair?uniqueid=%s&uuid=%s&devicename=%s&updateState=1"

// Hosts keep a failed pairing session and refuse the next attempt as out of
// order; Apollo even spends a correct one-time PIN on that refusal. A phase the
// session does not expect makes the host drop it. The second request covers the
// one state in which the first is expected. Without a session both are refused.
static void drop_stale_pairing(gs_server_t *server, const char *encoded_name)
{
    static const char *const phases[] = {"serverchallengeresp", "clientchallenge"};
    for (size_t i = 0; i < sizeof(phases) / sizeof(phases[0]); ++i)
    {
        char uuid[37];
        http_response_t response = {0};
        uuid_v4(server->identity, uuid);
        if (api_get(server, 0, &response, PAIR_PATH "&%s=%032d", server->identity->client_id, uuid,
                    encoded_name, phases[i], 0) == GS_OK)
            http_response_free(&response);
    }
    gs_error = "";
}

// Apollo's proof that the player knows the one-time PIN and its passphrase:
// uppercase hex of SHA-256(PIN, salt as sent, passphrase).
static void one_time_pin_proof(const char *pin, const char *salt_hex, const char *passphrase,
                               char proof[65])
{
    char text[ONE_TIME_PIN_LENGTH + 32 + ONE_TIME_PASSPHRASE_MAX_LENGTH + 1];
    unsigned char hash[32];
    const int length = snprintf(text, sizeof(text), "%s%s%s", pin, salt_hex, passphrase);
    hash_data(1, (const unsigned char *)text, (size_t)length, hash);
    for (size_t i = 0; i < sizeof(hash); ++i)
        snprintf(proof + 2 * i, 3, "%02X", hash[i]);
    mbedtls_platform_zeroize(text, sizeof(text));
}

int gs_pair(gs_server_t *server, const char pin[4], const char *console_name,
            const char *passphrase)
{
    char one_time_query[sizeof("&otpauth=") + 64] = "";
    char uuid[37];
    char encoded_name[3 * CONSOLE_NAME_MAX_LENGTH + 1];
    http_response_t response = {0};
    char *field = NULL;
    client_identity_t *identity = server->identity;
    unsigned char salt[16];
    char salt_hex[33];
    unsigned char salt_pin[20];
    unsigned char aes_key[32];
    int use_sha256;
    int hash_length;
    int result;

    gs_error = "";
    if (!valid_pin(pin))
    {
        gs_error = "Pairing PIN must contain exactly four digits";
        return GS_INVALID;
    }
    if (!encode_console_name(console_name, encoded_name))
    {
        gs_error = "Invalid console name";
        return GS_INVALID;
    }
    if (passphrase && !one_time_passphrase_valid(passphrase))
    {
        gs_error = "Invalid passphrase";
        return GS_INVALID;
    }
    if (server->paired)
    {
        gs_error = "Client is already paired";
        return GS_WRONG_STATE;
    }
    if (server->current_game)
    {
        gs_error = "Close the active Sunshine session before pairing";
        return GS_WRONG_STATE;
    }
    if (rng_fill(identity, salt, sizeof(salt)) != GS_OK)
        return GS_FAILED;
    bytes_to_hex(salt, salt_hex, sizeof(salt));
    if (passphrase)
    {
        char proof[65];
        one_time_pin_proof(pin, salt_hex, passphrase, proof);
        snprintf(one_time_query, sizeof(one_time_query), "&otpauth=%s", proof);
    }
    drop_stale_pairing(server, encoded_name);
    uuid_v4(identity, uuid);
    LOGI("pair phase 1: %s", passphrase ? "one-time PIN" : "waiting for Sunshine PIN entry");
    result = api_get(server, 0, &response,
                     PAIR_PATH "&phrase=getservercert&salt=%s&clientcert=%s%s", identity->client_id,
                     uuid, encoded_name, salt_hex, identity->cert_hex, one_time_query);
    if (result != GS_OK)
        return result;
    if (passphrase)
    {
        // Without a PIN waiting, Apollo sets 503 and then overwrites it with the
        // 200 and certificate of a normal reply. Only its message stays.
        char message[64];
        if (xml_root_attribute(response.body, response.length, "status_message", message,
                               sizeof(message)) == GS_OK &&
            !strncmp(message, "OTP auth not available", 22))
        {
            gs_error = "No one-time PIN is ready. Create one in Apollo first.";
            result = GS_FAILED;
            goto response_failed;
        }
    }
    if (response_field(&response, "paired", &field) != GS_OK || !field || strcmp(field, "1"))
    {
        gs_error = "Sunshine rejected pairing phase 1";
        result = GS_FAILED;
        goto response_failed;
    }
    free(field);
    field = NULL;
    if (xml_search(response.body, response.length, "plaincert", &field) != GS_OK || !field ||
        !field[0])
    {
        gs_error = "Sunshine did not return its pairing certificate";
        result = GS_FAILED;
        goto response_failed;
    }
    {
        size_t certificate_length = 0;
        if ((strlen(field) & 1) || strlen(field) / 2 >= sizeof(server->server_certificate_pem))
        {
            gs_error = "Sunshine pairing certificate is invalid";
            result = GS_INVALID;
            goto response_failed;
        }
        hex_to_bytes(field, (unsigned char *)server->server_certificate_pem, &certificate_length);
        server->server_certificate_pem[certificate_length] = '\0';
    }
    free(field);
    field = NULL;
    http_response_free(&response);

    use_sha256 = server->server_major_version >= 7;
    hash_length = use_sha256 ? 32 : 20;
    memcpy(salt_pin, salt, sizeof(salt));
    memcpy(salt_pin + sizeof(salt), pin, 4);
    hash_data(use_sha256, salt_pin, sizeof(salt_pin), aes_key);

    {
        unsigned char challenge[16];
        unsigned char encrypted[16];
        char challenge_hex[33];
        unsigned char response_encrypted[64];
        unsigned char challenge_response[64];
        size_t response_length = 0;
        unsigned char client_secret[16];
        const unsigned char *certificate_signature;
        size_t certificate_signature_length;
        unsigned char proof[16 + RSA_SIGNATURE_LENGTH + 16];
        size_t proof_length = 0;
        unsigned char proof_hash[32];
        unsigned char proof_encrypted[32];
        char proof_hex[65];
        unsigned char pairing_secret[16 + RSA_SIGNATURE_LENGTH];
        size_t pairing_secret_length = 0;
        unsigned char client_signature[RSA_SIGNATURE_LENGTH];
        size_t client_signature_length = 0;
        unsigned char client_pairing_secret[16 + RSA_SIGNATURE_LENGTH];
        char client_pairing_secret_hex[(16 + RSA_SIGNATURE_LENGTH) * 2 + 1];

        if (rng_fill(identity, challenge, sizeof(challenge)) != GS_OK ||
            aes_ecb(1, aes_key, challenge, sizeof(challenge), encrypted) != GS_OK)
            goto pairing_failed;
        bytes_to_hex(encrypted, challenge_hex, sizeof(encrypted));
        uuid_v4(identity, uuid);
        LOGI("pair phase 2: client challenge");
        result = api_get(server, 0, &response, PAIR_PATH "&clientchallenge=%s", identity->client_id,
                         uuid, encoded_name, challenge_hex);
        if (result != GS_OK)
            goto pairing_failed;
        if (response_field(&response, "paired", &field) != GS_OK || !field || strcmp(field, "1"))
        {
            gs_error = "Sunshine rejected pairing phase 2";
            result = GS_FAILED;
            goto response_failed;
        }
        free(field);
        field = NULL;
        if (xml_search(response.body, response.length, "challengeresponse", &field) != GS_OK ||
            !field || (strlen(field) & 1) || strlen(field) / 2 > sizeof(response_encrypted))
        {
            gs_error = "Sunshine challenge response is invalid";
            result = GS_INVALID;
            goto response_failed;
        }
        hex_to_bytes(field, response_encrypted, &response_length);
        if (response_length < (size_t)hash_length + 16 ||
            aes_ecb(0, aes_key, response_encrypted, response_length, challenge_response) != GS_OK)
        {
            gs_error = "Sunshine challenge response is malformed";
            result = GS_INVALID;
            goto response_failed;
        }
        free(field);
        field = NULL;
        http_response_free(&response);

        if (rng_fill(identity, client_secret, sizeof(client_secret)) != GS_OK)
            goto pairing_failed;
        certificate_signature = identity->cert.sig.p;
        certificate_signature_length = identity->cert.sig.len;
        if (certificate_signature_length != RSA_SIGNATURE_LENGTH)
        {
            gs_error = "Client certificate is not RSA-2048";
            result = GS_INVALID;
            goto pairing_failed;
        }
        memcpy(proof, challenge_response + hash_length, 16);
        proof_length += 16;
        memcpy(proof + proof_length, certificate_signature, certificate_signature_length);
        proof_length += certificate_signature_length;
        memcpy(proof + proof_length, client_secret, sizeof(client_secret));
        proof_length += sizeof(client_secret);
        hash_data(use_sha256, proof, proof_length, proof_hash);
        if (aes_ecb(1, aes_key, proof_hash, sizeof(proof_hash), proof_encrypted) != GS_OK)
            goto pairing_failed;
        bytes_to_hex(proof_encrypted, proof_hex, sizeof(proof_encrypted));
        uuid_v4(identity, uuid);
        LOGI("pair phase 3: server challenge response");
        result = api_get(server, 0, &response, PAIR_PATH "&serverchallengeresp=%s",
                         identity->client_id, uuid, encoded_name, proof_hex);
        if (result != GS_OK)
            goto pairing_failed;
        if (response_field(&response, "paired", &field) != GS_OK || !field || strcmp(field, "1"))
        {
            gs_error = "Sunshine rejected pairing phase 3 (wrong PIN?)";
            result = GS_FAILED;
            goto response_failed;
        }
        free(field);
        field = NULL;
        if (xml_search(response.body, response.length, "pairingsecret", &field) != GS_OK ||
            !field || (strlen(field) & 1) || strlen(field) / 2 != sizeof(pairing_secret))
        {
            gs_error = "Sunshine pairing secret is malformed";
            result = GS_INVALID;
            goto response_failed;
        }
        hex_to_bytes(field, pairing_secret, &pairing_secret_length);
        free(field);
        field = NULL;
        http_response_free(&response);
        if (!verify_signature(pairing_secret, 16, pairing_secret + 16, pairing_secret_length - 16,
                              server->server_certificate_pem, challenge, challenge_response,
                              use_sha256))
        {
            // Apollo answers a wrong one-time PIN like a right one, up to here.
            gs_error = passphrase ? "The PIN or passphrase did not match."
                                  : "Sunshine pairing proof is invalid. Check the PIN and PC.";
            result = GS_FAILED;
            goto pairing_failed;
        }
        if (sign_message(identity, client_secret, sizeof(client_secret), client_signature,
                         sizeof(client_signature), &client_signature_length) != GS_OK ||
            client_signature_length != RSA_SIGNATURE_LENGTH)
        {
            gs_error = "Could not sign the client pairing secret";
            result = GS_FAILED;
            goto pairing_failed;
        }
        memcpy(client_pairing_secret, client_secret, sizeof(client_secret));
        memcpy(client_pairing_secret + sizeof(client_secret), client_signature,
               client_signature_length);
        bytes_to_hex(client_pairing_secret, client_pairing_secret_hex,
                     sizeof(client_pairing_secret));
        uuid_v4(identity, uuid);
        LOGI("pair phase 4: signed client secret");
        result = api_get(server, 0, &response, PAIR_PATH "&clientpairingsecret=%s",
                         identity->client_id, uuid, encoded_name, client_pairing_secret_hex);
        if (result != GS_OK || check_paired(&response) != GS_OK)
            goto pairing_failed;
    }

    uuid_v4(identity, uuid);
    LOGI("pair confirmation: HTTPS client certificate");
    result = api_get(server, 1, &response, PAIR_PATH "&phrase=pairchallenge", identity->client_id,
                     uuid, encoded_name);
    if (result != GS_OK || check_paired(&response) != GS_OK)
        goto pairing_failed;
    result = host_pin_save(server->pin_path, server->server_certificate_pem);
    if (result != GS_OK)
    {
        gs_error = "Could not save the paired PC certificate";
        return result;
    }
    server->paired = true;
    LOGI("pairing completed");
    return GS_OK;

response_failed:
    free(field);
    http_response_free(&response);
pairing_failed:
{
    // Most hosts have no /unpair; its error must not replace the reason.
    const char *reason = gs_error;
    (void)gs_unpair(server);
    gs_error = reason;
}
    return result == GS_OK ? GS_FAILED : result;
}

int gs_unpair(gs_server_t *server)
{
    char uuid[37];
    http_response_t response = {0};
    int status;
    int result;

    uuid_v4(server->identity, uuid);
    result = api_get(server, 0, &response, "/unpair?uniqueid=%s&uuid=%s",
                     server->identity->client_id, uuid);
    if (result == GS_OK)
    {
        status = xml_status(response.body, response.length);
        if (status == 200)
        {
            server->paired = false;
        }
        else if (status == 404)
        {
            gs_error = "Sunshine does not support client-side unpair";
            result = GS_UNSUPPORTED_VERSION;
        }
        else
        {
            gs_error = "Sunshine rejected the unpair request";
            result = GS_ERROR;
        }
        http_response_free(&response);
    }
    return result;
}

// Pairing failure cleanup calls gs_unpair() directly. Only an explicit player
// action may remove a previously verified pin.
int gs_unpair_selected_host(gs_server_t *server)
{
    int result = gs_unpair(server);
    if (result != GS_OK && result != GS_UNSUPPORTED_VERSION && result != GS_HTTP_NOT_FOUND)
        return result;
    result = host_pin_forget(server->pin_path);
    if (result != GS_OK)
    {
        gs_error = "Could not remove this PC's saved certificate";
        return result;
    }
    server->paired = false;
    server->server_certificate_pem[0] = 0;
    return GS_OK;
}

int gs_applist(gs_server_t *server, app_entry_t **list)
{
    char uuid[37];
    http_response_t response = {0};
    int result;

    gs_error = "";
    uuid_v4(server->identity, uuid);
    result = api_get(server, 1, &response, "/applist?uniqueid=%s&uuid=%s",
                     server->identity->client_id, uuid);
    if (result != GS_OK)
        return result;
    if (xml_status(response.body, response.length) != 200)
    {
        gs_error = "applist returned an error status";
        result = GS_ERROR;
    }
    else
    {
        result = xml_applist(response.body, response.length, list);
    }
    http_response_free(&response);
    return result;
}

static void report_launch_status_error(const http_response_t *response, const char *action,
                                       int status)
{
    static char error[320];
    char host_message[192] = {0};
    int has_message = xml_root_attribute(response->body, response->length, "status_message",
                                         host_message, sizeof(host_message)) == GS_OK;

    if (has_message && host_message[0])
    {
        // The host controls this attribute; keep it on one bounded log/UI line.
        for (size_t i = 0; host_message[i]; ++i)
        {
            unsigned char c = (unsigned char)host_message[i];
            if (c < 0x20 || c == 0x7f)
                host_message[i] = ' ';
        }
        snprintf(error, sizeof(error), "Host rejected %s (NVHTTP %d): %s", action, status,
                 host_message);
    }
    else if (status >= 0)
        snprintf(error, sizeof(error), "Host rejected %s (NVHTTP %d)", action, status);
    else
        snprintf(error, sizeof(error), "Host returned an invalid %s response", action);

    gs_error = error;
    LOGW("%s", error);
}

int gs_start_app(gs_server_t *server, STREAM_CONFIGURATION *configuration, int app_id, bool sops,
                 bool local_audio, int gamepad_mask, const gs_host_options_t *options)
{
    char uuid[37];
    http_response_t response = {0};
    char *field = NULL;
    uint32_t key_id = 0;
    char key_hex[sizeof(configuration->remoteInputAesKey) * 2 + 1];
    char host_query[160];
    const char *hdr_capabilities;
    gs_host_mode_t mode;
    int surround_info;
    unsigned previous_timeout;
    int result;

    gs_error = "";
    gamepad_mask &= 0xffff;
    if (options &&
        gs_virtual_display_requested(options->extensions, options->virtual_display == 1,
                                     options->match_ps5_display, server->host_capabilities) &&
        (server->host_capabilities & 3u) != 3u)
    {
        gs_error = "Host virtual display is unavailable or its driver is not ready";
        return GS_FAILED;
    }
    gs_launch_query(host_query, sizeof(host_query), options, server->host_capabilities,
                    (unsigned)gamepad_mask);
    LOGI("Host launch options: gamepads=%x capabilities=%x extensions=%d optional_query=%s",
         (unsigned)gamepad_mask, server->host_capabilities, options && options->extensions,
         host_query[0] ? host_query : "none");
    if (rng_fill(server->identity, (unsigned char *)configuration->remoteInputAesKey,
                 sizeof(configuration->remoteInputAesKey)) != GS_OK)
        return GS_FAILED;
    memset(configuration->remoteInputAesIv, 0, sizeof(configuration->remoteInputAesIv));
    if (rng_fill(server->identity, (unsigned char *)configuration->remoteInputAesIv, 4) != GS_OK)
        return GS_FAILED;
    memcpy(&key_id, configuration->remoteInputAesIv, sizeof(key_id));
    key_id = htonl(key_id);
    bytes_to_hex((unsigned char *)configuration->remoteInputAesKey, key_hex,
                 sizeof(configuration->remoteInputAesKey));
    mode = gs_host_mode_for_launch(
        options, server->host_capabilities, server->is_nvidia_software, configuration->width,
        configuration->height, configuration->fps,
        // Ten-bit SDR asks for the same formats in Rec.709, and must not turn HDR on.
        (configuration->supportedVideoFormats & VIDEO_FORMAT_MASK_10BIT) != 0 &&
            configuration->colorSpace == COLORSPACE_REC_2020);
    server->requested_mode = mode;
    hdr_capabilities = mode.hdr
                           ? "&hdrMode=1&clientHdrCapVersion=0&clientHdrCapSupportedFlagsInUint32=0"
                             "&clientHdrCapMetaDataId=NV_STATIC_METADATA_TYPE_1"
                             "&clientHdrCapDisplayData=0x0x0x0x0x0x0x0x0x0x0"
                           : "";
    surround_info = SURROUNDAUDIOINFO_FROM_AUDIO_CONFIGURATION(configuration->audioConfiguration);
    uuid_v4(server->identity, uuid);
    previous_timeout = http_get_timeout_ms();
    http_set_timeout_ms(server->current_game ? GS_RESUME_TIMEOUT_MS : GS_LAUNCH_TIMEOUT_MS);
    result = api_get(server, 1, &response,
                     "/%s?uniqueid=%s&uuid=%s&appid=%d&mode=%dx%dx%d"
                     "&additionalStates=1&sops=%d&rikey=%s&rikeyid=%u"
                     "&localAudioPlayMode=%d&surroundAudioInfo=%d"
                     "&remoteControllersBitmap=%d&gcmap=%d%s%s%s",
                     server->current_game ? "resume" : "launch", server->identity->client_id, uuid,
                     app_id, mode.width, mode.height, mode.fps, sops ? 1 : 0, key_hex,
                     (unsigned)key_id, local_audio ? 1 : 0, surround_info, gamepad_mask,
                     gamepad_mask, hdr_capabilities, LiGetLaunchUrlQueryParameters(), host_query);
    http_set_timeout_ms(previous_timeout);
    if (result != GS_OK)
        return result;
    {
        int status = xml_status(response.body, response.length);
        if (status != 200)
        {
            report_launch_status_error(&response, server->current_game ? "resume" : "launch",
                                       status);
            result = GS_ERROR;
            goto done;
        }
    }
    if (xml_search(response.body, response.length, "gamesession", &field) != GS_OK &&
        xml_search(response.body, response.length, "resume", &field) != GS_OK)
    {
        result = GS_INVALID;
        goto done;
    }
    if (!strcmp(field, "0"))
    {
        gs_error = "Sunshine could not start the session";
        result = GS_FAILED;
        goto done;
    }
    free(field);
    field = NULL;
    if (xml_search(response.body, response.length, "sessionUrl0", &field) == GS_OK)
    {
        snprintf(server->rtsp_session_url, sizeof(server->rtsp_session_url), "%s", field);
        server->server_info.rtspSessionUrl = server->rtsp_session_url;
    }
    server->current_game = app_id;
    result = GS_OK;

done:
    free(field);
    http_response_free(&response);
    return result;
}

int gs_set_clipboard(const gs_server_t *server, const char *text, size_t length)
{
    int status = 0;
    const int result =
        http_post(server->address, server->https_port, server->server_certificate_pem,
                  "/actions/clipboard?type=text", text, length, &status);

    if (result != GS_OK)
        return result == GS_NOT_AUTHORIZED || result == GS_WRONG_STATE ? GS_IO_ERROR : result;
    switch (status)
    {
    case 200:
        return GS_OK;
    case 401:
        return GS_NOT_AUTHORIZED;
    case 403:
        return GS_WRONG_STATE;
    case 404:
        return GS_HTTP_NOT_FOUND;
    default:
        return GS_FAILED;
    }
}

int gs_quit_app(gs_server_t *server)
{
    char uuid[37];
    http_response_t response = {0};
    char *field = NULL;
    int result;

    uuid_v4(server->identity, uuid);
    result = api_get(server, 1, &response, "/cancel?uniqueid=%s&uuid=%s",
                     server->identity->client_id, uuid);
    if (result != GS_OK)
        return result;
    result = response_field(&response, "cancel", &field);
    if (result == GS_OK && !strcmp(field, "0"))
    {
        gs_error = "Sunshine could not cancel the session";
        result = GS_FAILED;
    }
    if (result == GS_OK)
        server->current_game = 0;
    free(field);
    http_response_free(&response);
    return result;
}

host_sleep_result_t gs_put_to_sleep(gs_server_t *server, int confirmed_running_id)
{
    // After an app is quit, the PC stays busy until its stream has ended too.
    enum
    {
        ASK_AGAIN = 8,
        PAUSE_US = 750000
    };
    int asks_left = 0;
    gs_sleep_offer_t offer;
    http_response_t response = {0};
    char path[sizeof("/power-actions/v1/sleep?token=") + GS_SLEEP_TOKEN_CAPACITY];
    int status;
    int result;

    if (server->current_game)
    {
        if (server->current_game != confirmed_running_id)
            return HOST_SLEEP_BUSY;
        if (gs_quit_app(server) != GS_OK)
            return HOST_SLEEP_QUIT_FAILED;
        asks_left = ASK_AGAIN;
    }
    // A token lasts 30 seconds and works once: it is asked for right before its use.
    for (;;)
    {
        result = api_get(server, 1, &response, "/power-actions/v1");
        if (result != GS_OK)
            return result == GS_NOT_AUTHORIZED   ? HOST_SLEEP_NOT_ALLOWED
                   : result == GS_HTTP_NOT_FOUND ? HOST_SLEEP_NOT_SUPPORTED
                                                 : HOST_SLEEP_FAILED;
        gs_parse_sleep_offer(response.body, response.length, &offer);
        http_response_free(&response);
        if (!offer.known || !offer.supported)
            return HOST_SLEEP_NOT_SUPPORTED;
        if (!offer.allowed)
            return HOST_SLEEP_NOT_ALLOWED;
        if (offer.token[0])
            break;
        if (asks_left-- <= 0)
            return HOST_SLEEP_BUSY;
        usleep(PAUSE_US);
    }
    // Never repeated: the PC may already be going to sleep.
    snprintf(path, sizeof(path), "/power-actions/v1/sleep?token=%s", offer.token);
    result = http_post_empty(server->address, server->https_port, 1, server->server_certificate_pem,
                             path, &status, &response);
    http_response_free(&response);
    mbedtls_platform_zeroize(path, sizeof(path));
    mbedtls_platform_zeroize(&offer, sizeof(offer));
    if (result == GS_OK)
        return gs_sleep_answer(status);
    return status == 0 ? HOST_SLEEP_UNANSWERED : HOST_SLEEP_FAILED;
}

int gs_runtime_bitrate_offered(gs_server_t *server)
{
    http_response_t response = {0};
    int result = api_get(server, 1, &response, "/api/abr/capabilities");

    // Hosts without the call refuse it in their own ways: only silence is an error.
    if (result == GS_OK)
        result = gs_reply_offers_runtime_bitrate(response.body) ? GS_OK : GS_HTTP_NOT_FOUND;
    else if (result == GS_FAILED)
        result = GS_HTTP_NOT_FOUND;
    http_response_free(&response);
    return result;
}

int gs_set_runtime_bitrate(gs_server_t *server, unsigned kbps, unsigned *applied_kbps)
{
    http_response_t response = {0};
    int result = api_get(server, 1, &response, "/bitrate?bitrate=%u", kbps);

    *applied_kbps = 0;
    if (result == GS_OK)
        result = gs_parse_runtime_bitrate(response.body, response.length, applied_kbps);
    http_response_free(&response);
    return result;
}

int gs_refresh_status(gs_server_t *server)
{
    if (!server)
        return GS_INVALID;
    return load_server_info(server, server->paired && server->https_port != 0);
}

int gs_refresh_paired_status(gs_server_t *server)
{
    if (!server || !server->paired || !server->https_port)
        return GS_WRONG_STATE;
    return load_server_info(server, true);
}
