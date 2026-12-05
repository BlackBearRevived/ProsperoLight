// ps5-native-app-boilerplate - host trust.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <mbedtls/x509_crt.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define GS_HOST_CERT_CAPACITY 8192
#define GS_HOST_PIN_PATH 384
    int host_pin_path(char path[GS_HOST_PIN_PATH], const char *directory, const char *host,
                      uint16_t port);
    int host_pin_forget(const char *path);
    int host_pin_load(const char *path, char pem[GS_HOST_CERT_CAPACITY]);
    int host_pin_save(const char *path, const char *pem);
    int host_pin_verify(void *expected, mbedtls_x509_crt *presented, int depth, uint32_t *flags);
    int host_challenge_matches(const mbedtls_x509_crt *cert, const unsigned char challenge[16],
                               const unsigned char secret[16], const unsigned char *response,
                               int sha256);
#ifdef __cplusplus
}
#endif
