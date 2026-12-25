/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "power_actions.h"
#include "gs_errors.h"
#include "mini_xml.h"

#include <stdlib.h>
#include <string.h>

static bool flag(const char *xml, size_t length, const char *name)
{
    char *value = NULL;
    const bool set = xml_search(xml, length, name, &value) == GS_OK && value && !strcmp(value, "1");
    free(value);
    return set;
}

/* The token goes into a URL: anything but letters, digits, '-' and '_' is refused. */
static bool valid_token(const char *token)
{
    const size_t length = strlen(token);
    return length > 0 && length < GS_SLEEP_TOKEN_CAPACITY &&
           strspn(token, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") ==
               length;
}

void gs_parse_sleep_offer(const char *xml, size_t length, gs_sleep_offer_t *offer)
{
    char *token = NULL;

    memset(offer, 0, sizeof(*offer));
    if (!xml || !flag(xml, length, "PowerActionVersion"))
        return;
    offer->known = true;
    offer->supported = flag(xml, length, "SleepSupported");
    offer->allowed = flag(xml, length, "SleepAllowed");
    if (offer->supported && offer->allowed && flag(xml, length, "SleepAvailable") &&
        xml_search(xml, length, "SleepToken", &token) == GS_OK && token && valid_token(token))
        memcpy(offer->token, token, strlen(token) + 1);
    free(token);
}

host_sleep_result_t gs_sleep_answer(int status)
{
    switch (status)
    {
    case 202:
        return HOST_SLEEP_ACCEPTED;
    case 401:
    case 403:
        return HOST_SLEEP_NOT_ALLOWED;
    case 404:
    case 501:
        return HOST_SLEEP_NOT_SUPPORTED;
    case 409:
        return HOST_SLEEP_BUSY;
    default:
        return HOST_SLEEP_FAILED;
    }
}
