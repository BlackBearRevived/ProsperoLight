/*
 * ps5-native-app-boilerplate - ProsperoLight stream shortcuts.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Keyboard shortcuts sent to the PC from the stream menu: a fixed list of
 * Windows shortcuts plus the player's own, picked on the on-screen keyboard
 * and stored one per line as "Name|A2+A0+1B" (hexadecimal Windows virtual
 * keys) in prosperolight-shortcuts.txt.
 */
#pragma once
#include "moonlight_stream_keyboard.hpp"
#include "stream_text.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace prosperolight::shortcuts
{
constexpr int kMaxKeys = 4;
constexpr int kNameMax = 48;
constexpr int kCustomMax = 16;

constexpr uint16_t kCtrl = 0xa2, kShift = 0xa0, kAlt = 0xa4, kWin = 0x5b, kAltGr = 0xa5;

struct Shortcut
{
    char name[kNameMax];
    uint16_t keys[kMaxKeys];
    uint8_t count;
};

/* Built-in shortcuts: their names are panel text, so they follow the language. */
inline constexpr Shortcut kBuiltins[] = {
    {"Task Manager", {kCtrl, kShift, 0x1b}, 3},
    {"Switch window", {kAlt, 0x09}, 2},
    {"Close window", {kAlt, 0x73}, 2},
    {"Full screen (Alt + Enter)", {kAlt, 0x0d}, 2},
    {"Start menu", {kWin}, 1},
    {"Show desktop", {kWin, 'D'}, 2},
    {"File Explorer", {kWin, 'E'}, 2},
    {"Game Bar", {kWin, 'G'}, 2},
    {"Record that", {kWin, kAlt, 'G'}, 3},
    {"Screenshot", {kWin, kAlt, 0x2c}, 3},
};
inline constexpr stream_text::Id kBuiltinNames[] = {
    stream_text::BuiltinTaskManager, stream_text::BuiltinSwitchWindow,
    stream_text::BuiltinCloseWindow, stream_text::BuiltinFullScreen,
    stream_text::BuiltinStart,       stream_text::BuiltinDesktop,
    stream_text::BuiltinExplorer,    stream_text::BuiltinGameBar,
    stream_text::BuiltinRecord,      stream_text::BuiltinScreenshot,
};
static_assert(sizeof(kBuiltins) / sizeof(kBuiltins[0]) ==
                  sizeof(kBuiltinNames) / sizeof(kBuiltinNames[0]),
              "every built-in shortcut has a name");
constexpr int kBuiltinCount = (int)(sizeof(kBuiltins) / sizeof(kBuiltins[0]));

inline bool is_modifier(uint16_t vk)
{
    return vk == kCtrl || vk == kShift || vk == kAlt || vk == kWin || vk == kAltGr;
}

inline int modifier_rank(uint16_t vk)
{
    switch (vk)
    {
    case kCtrl:
        return 0;
    case kShift:
        return 1;
    case kAlt:
        return 2;
    case kAltGr:
        return 3;
    case kWin:
        return 4;
    default:
        return 5;
    }
}

/* Modifiers first (Ctrl, Shift, Alt, AltGr, Win), then the rest in the order picked. */
inline void sort_keys(Shortcut &shortcut)
{
    for (int i = 1; i < shortcut.count; ++i)
    {
        const uint16_t key = shortcut.keys[i];
        int j = i - 1;
        while (j >= 0 && modifier_rank(shortcut.keys[j]) > modifier_rank(key))
        {
            shortcut.keys[j + 1] = shortcut.keys[j];
            --j;
        }
        shortcut.keys[j + 1] = key;
    }
}

/* The cap label of a key on the layout: "Ctrl", "Esc", "F4", "D", "Ç". */
inline const char *key_name(const moonlight_keyboard_layout &layout, uint16_t vk)
{
    switch (vk)
    {
    case kCtrl:
        return "Ctrl";
    case kShift:
        return "Shift";
    case kAlt:
        return "Alt";
    case kAltGr:
        return "AltGr";
    case kWin:
        return "Win";
    default:
        break;
    }
    const int index = moonlight_keyboard_find(layout, vk);
    if (index < 0)
        return "?";
    // Letters read better upper case, symbols as on the cap.
    const moonlight_keyboard_key &key = layout.keys[index];
    return key.action == moonlight_keyboard_action::letter ? key.shifted : key.normal;
}

/* "Ctrl + Shift + Esc". */
inline void chord_text(const moonlight_keyboard_layout &layout, const uint16_t *keys, int count,
                       char *buffer, size_t size)
{
    if (!size)
        return;
    buffer[0] = '\0';
    size_t length = 0;
    for (int i = 0; i < count && length < size; ++i)
    {
        const int written = std::snprintf(buffer + length, size - length, "%s%s", i ? " + " : "",
                                          key_name(layout, keys[i]));
        if (written < 0)
            break;
        length += (size_t)written;
    }
}

/* Adds vk to the chord, or takes it out if it is already there. False when full. */
inline bool toggle_key(uint16_t *keys, uint8_t &count, uint16_t vk)
{
    for (int i = 0; i < count; ++i)
        if (keys[i] == vk)
        {
            for (int j = i + 1; j < count; ++j)
                keys[j - 1] = keys[j];
            --count;
            return true;
        }
    if (count >= kMaxKeys)
        return false;
    keys[count++] = vk;
    return true;
}

/* Parses "Name|A2+A0+1B". An empty name takes the chord text (US key names). */
inline bool parse(Shortcut &out, const char *line)
{
    std::memset(&out, 0, sizeof(out));
    const char *bar = std::strchr(line, '|');
    if (!bar)
        return false;
    size_t name_length = (size_t)(bar - line);
    if (name_length >= (size_t)kNameMax)
        name_length = kNameMax - 1;
    std::memcpy(out.name, line, name_length);
    const char *p = bar + 1;
    while (*p && *p != '\n' && *p != '\r')
    {
        char *end = nullptr;
        const unsigned long vk = std::strtoul(p, &end, 16);
        if (end == p || vk == 0 || vk > 0xff || out.count >= kMaxKeys)
            return false;
        bool duplicate = false;
        for (int i = 0; i < out.count; ++i)
            duplicate = duplicate || out.keys[i] == vk;
        if (!duplicate)
            out.keys[out.count++] = (uint16_t)vk;
        p = end;
        if (*p == '+')
            ++p;
    }
    if (!out.count)
        return false;
    sort_keys(out);
    if (!out.name[0])
        chord_text(moonlight_keyboard_layouts[MOONLIGHT_KEYBOARD_US], out.keys, out.count, out.name,
                   sizeof(out.name));
    return true;
}

/* The file form of a shortcut; '|' and line breaks are dropped from the name. */
inline void format(const Shortcut &shortcut, char *buffer, size_t size)
{
    if (!size)
        return;
    size_t length = 0;
    for (const char *c = shortcut.name; *c && length + 1 < size; ++c)
        if (*c != '|' && *c != '\n' && *c != '\r')
            buffer[length++] = *c;
    buffer[length] = '\0';
    for (int i = 0; i < shortcut.count && length < size; ++i)
    {
        const int written = std::snprintf(buffer + length, size - length, "%c%02X", i ? '+' : '|',
                                          (unsigned)shortcut.keys[i]);
        if (written < 0)
            break;
        length += (size_t)written;
    }
}

struct CustomList
{
    Shortcut items[kCustomMax];
    int count = 0;
};

inline int load(const char *path, CustomList &list)
{
    list.count = 0;
    FILE *file = std::fopen(path, "rb");
    if (!file)
        return 0;
    char line[160];
    while (list.count < kCustomMax && std::fgets(line, sizeof(line), file))
        if (parse(list.items[list.count], line))
            ++list.count;
    std::fclose(file);
    return list.count;
}

inline bool save(const char *path, const CustomList &list)
{
    char temporary[256];
    std::snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    FILE *file = std::fopen(temporary, "wb");
    if (!file)
        return false;
    bool ok = true;
    char line[160];
    for (int i = 0; i < list.count; ++i)
    {
        format(list.items[i], line, sizeof(line));
        ok = ok && std::fprintf(file, "%s\n", line) > 0;
    }
    ok = std::fclose(file) == 0 && ok;
    if (!ok || std::rename(temporary, path) != 0)
    {
        std::remove(temporary);
        return false;
    }
    return true;
}
} // namespace prosperolight::shortcuts
