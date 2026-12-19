/*
 * ps5-native-app-boilerplate - Apollo server commands from /serverinfo.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "server_commands.h"
#include "gs_errors.h"
#include "mini_xml.h"

#include <stdlib.h>
#include <string.h>

typedef struct
{
    gs_server_commands_t *out;
    unsigned seen;
} command_visit_t;

static void copy_name(char *row, const char *text)
{
    size_t length = 0;
    // Line breaks would split a saved settings line; the name keeps the rest.
    for (const char *c = text; *c && length + 1 < 64; ++c)
        row[length++] = (*c == '\r' || *c == '\n' || *c == '\t') ? ' ' : *c;
    // Cut at a character boundary: drop a lead byte whose continuation was cut off.
    if (text[length] != '\0' && length > 0)
    {
        size_t start = length;
        while (start > 0 && ((unsigned char)row[start - 1] & 0xC0u) == 0x80u)
            --start;
        if (start > 0 && ((unsigned char)row[start - 1] & 0x80u))
        {
            const unsigned char lead = (unsigned char)row[start - 1];
            const size_t need = (lead & 0xE0u) == 0xC0u   ? 2u
                                : (lead & 0xF0u) == 0xE0u ? 3u
                                : (lead & 0xF8u) == 0xF0u ? 4u
                                                          : 1u;
            if (length - (start - 1) < need)
                length = start - 1;
        }
    }
    row[length] = '\0';
}

static int visit_command(void *context, const char *text)
{
    command_visit_t *visit = (command_visit_t *)context;
    gs_server_commands_t *out = visit->out;

    if (visit->seen < out->capacity)
    {
        copy_name(out->names[visit->seen], text);
        out->count = visit->seen + 1u;
    }
    ++visit->seen;
    return visit->seen >= out->capacity;
}

int gs_parse_server_commands(const char *xml, size_t length, gs_server_commands_t *out)
{
    command_visit_t visit = {out, 0};
    char *permission = NULL;

    out->permission_known = false;
    out->permission = 0;
    out->count = 0;
    if (!xml)
        return GS_OK;
    if (xml_search(xml, length, "Permission", &permission) == GS_OK && permission && permission[0])
    {
        char *end = NULL;
        const unsigned long value = strtoul(permission, &end, 10);
        if (end && *end == '\0' && value <= 0xFFFFFFFFul)
        {
            out->permission_known = true;
            out->permission = (uint32_t)value;
        }
    }
    free(permission);
    if (!out->capacity || !out->names)
        return GS_OK;
    return xml_each(xml, length, "ServerCommand", visit_command, &visit);
}
