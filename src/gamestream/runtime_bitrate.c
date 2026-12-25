/*
 * ps5-native-app-boilerplate - Vibepollo's replies about a running stream's bitrate.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "runtime_bitrate.h"
#include "gs_errors.h"
#include "mini_xml.h"

#include <stdlib.h>
#include <string.h>

bool gs_reply_offers_runtime_bitrate(const char *json)
{
    return json && strstr(json, "\"runtime_bitrate\"") != NULL;
}

int gs_parse_runtime_bitrate(const char *xml, size_t length, unsigned *applied_kbps)
{
    char *text = NULL;
    char *end = NULL;
    long value;

    *applied_kbps = 0;
    // The host answers HTTP 200 and puts the outcome in the document.
    switch (xml_status(xml, length))
    {
    case 200:
        break;
    case 400:
        return GS_INVALID;
    case 401:
    case 403:
        return GS_NOT_AUTHORIZED;
    case 404:
        return GS_WRONG_STATE;
    default:
        return GS_FAILED;
    }
    if (xml_search(xml, length, "bitrate", &text) != GS_OK || !text)
        return GS_FAILED;
    value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value <= 0 || value > 10000000)
        value = 0;
    free(text);
    if (!value)
        return GS_FAILED;
    *applied_kbps = (unsigned)value;
    return GS_OK;
}
