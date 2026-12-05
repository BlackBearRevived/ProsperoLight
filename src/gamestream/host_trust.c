// ps5-native-app-boilerplate - host trust.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include "host_trust.h"
#include "gs_errors.h"
#include <mbedtls/constant_time.h>
#include <mbedtls/md.h>
#include <mbedtls/sha256.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

// Scope the pin to the saved endpoint. An unauthenticated serverinfo UUID cannot select a pin.
int host_pin_path(char path[GS_HOST_PIN_PATH], const char *directory, const char *host,
                  uint16_t port)
{
    unsigned char hash[32];
    char hex[65];
    if (!directory || !host || !host[0] || !port ||
        mbedtls_sha256((const unsigned char *)host, strlen(host), hash, 0) != 0)
        return GS_INVALID;
    for (size_t i = 0; i < sizeof(hash); ++i)
        snprintf(hex + i * 2, 3, "%02x", hash[i]);
    int length = snprintf(path, GS_HOST_PIN_PATH, "%s/host-%s-%u.pem", directory, hex, port);
    return length > 0 && length < GS_HOST_PIN_PATH ? GS_OK : GS_INVALID;
}

int host_pin_load(const char *path, char pem[GS_HOST_CERT_CAPACITY])
{
    pem[0] = 0;
    FILE *file = fopen(path, "rb");
    if (!file)
        return errno == ENOENT ? GS_OK : GS_IO_ERROR;
    size_t count = fread(pem, 1, GS_HOST_CERT_CAPACITY - 1, file);
    int extra = fgetc(file);
    int failed = ferror(file);
    if (fclose(file) != 0 || failed)
        return GS_IO_ERROR;
    if (!count || extra != EOF || memchr(pem, 0, count))
        return GS_HOST_CERT_CHANGED;
    pem[count] = 0;
    return GS_OK;
}

int host_pin_forget(const char *path)
{
    if (remove(path) == 0 || errno == ENOENT)
        return GS_OK;
    return GS_IO_ERROR;
}

int host_pin_save(const char *path, const char *pem)
{
    char temp[GS_HOST_PIN_PATH + 5];
    int length = snprintf(temp, sizeof(temp), "%s.tmp", path);
    if (length < 0 || (size_t)length >= sizeof(temp))
        return GS_INVALID;
    FILE *file = fopen(temp, "wb");
    if (!file)
        return GS_IO_ERROR;
    size_t size = strlen(pem);
    size_t written = fwrite(pem, 1, size, file);
    if (fclose(file) != 0 || written != size || rename(temp, path) != 0)
    {
        remove(temp);
        return GS_IO_ERROR;
    }
    return GS_OK;
}

int host_pin_verify(void *expected, mbedtls_x509_crt *presented, int depth, uint32_t *flags)
{
    const mbedtls_x509_crt *pin = expected;
    // A paired self-signed leaf is the trust anchor, including on a renamed PC.
    if (depth == 0 && (pin->raw.len != presented->raw.len ||
                       memcmp(pin->raw.p, presented->raw.p, pin->raw.len) != 0))
    {
        *flags = MBEDTLS_X509_BADCERT_NOT_TRUSTED;
        return 0;
    }
    *flags = 0;
    return 0;
}

int host_challenge_matches(const mbedtls_x509_crt *cert, const unsigned char challenge[16],
                           const unsigned char secret[16], const unsigned char *response,
                           int sha256)
{
    mbedtls_md_context_t ctx;
    unsigned char digest[32];
    const mbedtls_md_info_t *algo =
        mbedtls_md_info_from_type(sha256 ? MBEDTLS_MD_SHA256 : MBEDTLS_MD_SHA1);
    mbedtls_md_init(&ctx);
    int valid = algo && mbedtls_md_setup(&ctx, algo, 0) == 0 && mbedtls_md_starts(&ctx) == 0 &&
                mbedtls_md_update(&ctx, challenge, 16) == 0 &&
                mbedtls_md_update(&ctx, cert->sig.p, cert->sig.len) == 0 &&
                mbedtls_md_update(&ctx, secret, 16) == 0 && mbedtls_md_finish(&ctx, digest) == 0 &&
                mbedtls_ct_memcmp(digest, response, mbedtls_md_get_size(algo)) == 0;
    mbedtls_md_free(&ctx);
    return valid;
}
