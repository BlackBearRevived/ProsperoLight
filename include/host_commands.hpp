/*
 * ps5-native-app-boilerplate - ProsperoLight PC commands (Apollo server commands).
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * An Apollo host lists its server commands by name in /serverinfo, and runs one
 * when the client sends control packet 0x3000 with its position in that list.
 * The list is read again at every stream start, and a command is only ever run
 * by its position in this stream's list.
 *
 * The player's options for each command are stored per PC by command name, one
 * per line as "FCHA|Name" (Show in Shortcuts, Ask before running, Hide, After
 * running: digits), so commands moved around on the PC keep their own options.
 */
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace prosperolight::host_commands
{
constexpr int kMax = 32;       // commands shown from one PC (GS_SERVER_COMMAND_MAX)
constexpr int kNameMax = 64;   // bytes, with the terminator (GS_SERVER_COMMAND_NAME)
constexpr int kStoredMax = 64; // options kept for one PC
constexpr uint32_t kPermissionServerCommands = 0x00100000u;

/* Why the stream menu has, or lacks, PC commands. */
enum class Availability : uint8_t
{
    Off,        // PC commands are off in this PC's settings
    NotOffered, // the PC does not list commands (Sunshine, or an older host)
    NotAllowed, // the PC does not allow this console to run commands
    NoneSetUp,  // allowed, but the PC has no commands
    Available,
};

/* PC settings -> Ask before PC commands. */
enum Confirm : uint8_t
{
    ConfirmAlways,
    ConfirmMarked,
    ConfirmNever,
    ConfirmCount,
};

/* What the stream does once a command is sent. */
enum After : uint8_t
{
    AfterStay,
    AfterDisconnect,
    AfterClose, // disconnect and close ProsperoLight
    AfterCount,
};

struct Options
{
    bool shortcut = false; // also listed in the stream menu's Shortcuts
    bool confirm = true;   // asks first when the PC asks only for marked commands
    bool hide = false;     // left out of the list unless hidden commands are shown
    uint8_t after = AfterStay;

    bool operator==(const Options &other) const
    {
        return shortcut == other.shortcut && confirm == other.confirm && hide == other.hide &&
               after == other.after;
    }
};

struct Stored
{
    char name[kNameMax];
    Options options;
};

struct Store
{
    Stored items[kStoredMax];
    int count = 0;
};

/* One command of this stream: its name, the index the PC runs and its options. */
struct Command
{
    char name[kNameMax];
    uint8_t index;
    Options options;
};

struct List
{
    Command items[kMax];
    uint8_t count = 0;
    Availability availability = Availability::Off;
};

inline Availability availability(bool enabled, bool permission_known, uint32_t permission,
                                 unsigned count)
{
    if (!enabled)
        return Availability::Off;
    if (!permission_known)
        return count ? Availability::Available : Availability::NotOffered;
    if (!(permission & kPermissionServerCommands))
        return Availability::NotAllowed;
    return count ? Availability::Available : Availability::NoneSetUp;
}

/* Asks before running: always, never, or as the command's own option says. */
inline bool needs_confirmation(uint8_t confirm, const Options &options)
{
    if (confirm == ConfirmNever)
        return false;
    if (confirm == ConfirmMarked)
        return options.confirm;
    return true;
}

/* Copies a name, cut at a UTF-8 character boundary and without line breaks. */
inline void copy_name(char (&out)[kNameMax], const char *name)
{
    size_t length = 0;
    for (const char *c = name; *c && length + 1 < (size_t)kNameMax; ++c)
        out[length++] = (*c == '\r' || *c == '\n') ? ' ' : *c;
    // Cut inside a character: drop its lead and the continuation bytes kept.
    if (((unsigned char)name[length] & 0xC0u) == 0x80u)
    {
        while (length > 0 && ((unsigned char)out[length - 1] & 0xC0u) == 0x80u)
            --length;
        if (length > 0 && ((unsigned char)out[length - 1] & 0xC0u) == 0xC0u)
            --length;
    }
    out[length] = '\0';
}

/* Parses "FCHA|Name". */
inline bool parse(Stored &out, const char *line)
{
    std::memset(&out, 0, sizeof(out));
    if (std::strlen(line) < 6 || line[4] != '|')
        return false;
    for (int i = 0; i < 3; ++i)
        if (line[i] != '0' && line[i] != '1')
            return false;
    if (line[3] < '0' || line[3] >= '0' + AfterCount)
        return false;
    out.options.shortcut = line[0] == '1';
    out.options.confirm = line[1] == '1';
    out.options.hide = line[2] == '1';
    out.options.after = (uint8_t)(line[3] - '0');
    char name[kNameMax * 2] = {};
    size_t length = 0;
    for (const char *c = line + 5; *c && *c != '\n' && *c != '\r' && length + 1 < sizeof(name);
         ++c)
        name[length++] = *c;
    copy_name(out.name, name);
    return out.name[0] != '\0';
}

inline void format(const Stored &stored, char *buffer, size_t size)
{
    std::snprintf(buffer, size, "%c%c%c%c|%s", stored.options.shortcut ? '1' : '0',
                  stored.options.confirm ? '1' : '0', stored.options.hide ? '1' : '0',
                  (char)('0' + (stored.options.after < AfterCount ? stored.options.after : 0)),
                  stored.name);
}

inline int find(const Store &store, const char *name)
{
    for (int i = 0; i < store.count; ++i)
        if (std::strcmp(store.items[i].name, name) == 0)
            return i;
    return -1;
}

inline Options lookup(const Store &store, const char *name)
{
    const int index = find(store, name);
    return index >= 0 ? store.items[index].options : Options{};
}

/* Records a command's options. Defaults are not stored. False when the store is full. */
inline bool set(Store &store, const char *name, const Options &options)
{
    const int index = find(store, name);
    if (options == Options{})
    {
        if (index >= 0)
        {
            for (int i = index + 1; i < store.count; ++i)
                store.items[i - 1] = store.items[i];
            --store.count;
        }
        return true;
    }
    if (index >= 0)
    {
        store.items[index].options = options;
        return true;
    }
    if (store.count >= kStoredMax)
        return false;
    Stored &stored = store.items[store.count++];
    copy_name(stored.name, name);
    stored.options = options;
    return true;
}

inline int load(const char *path, Store &store)
{
    store.count = 0;
    FILE *file = std::fopen(path, "rb");
    if (!file)
        return 0;
    char line[kNameMax * 2 + 16];
    Stored stored;
    while (store.count < kStoredMax && std::fgets(line, sizeof(line), file))
        if (parse(stored, line) && find(store, stored.name) < 0)
            store.items[store.count++] = stored;
    std::fclose(file);
    return store.count;
}

inline bool save(const char *path, const Store &store)
{
    char temporary[512];
    std::snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    if (store.count == 0)
    {
        // Every command is back to its defaults: no file.
        std::remove(path);
        FILE *left = std::fopen(path, "rb");
        if (left)
            std::fclose(left);
        return left == nullptr;
    }
    FILE *file = std::fopen(temporary, "wb");
    if (!file)
        return false;
    bool ok = true;
    char line[kNameMax + 16];
    for (int i = 0; i < store.count; ++i)
    {
        format(store.items[i], line, sizeof(line));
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

/* This stream's commands: the PC's names in the PC's order, with their options. */
inline List build(const char (*names)[kNameMax], unsigned count, Availability availability,
                  const Store &store)
{
    List list;
    list.availability = availability;
    if (availability != Availability::Available)
        return list;
    for (unsigned i = 0; i < count && list.count < kMax; ++i)
    {
        if (!names[i][0])
            continue; // a nameless command cannot be told apart from another
        Command &command = list.items[list.count++];
        copy_name(command.name, names[i]);
        command.index = (uint8_t)i;
        command.options = lookup(store, command.name);
    }
    if (!list.count)
        list.availability = Availability::NoneSetUp;
    return list;
}

/* Position in `list` of the row-th command a list shows (hidden ones only when
 * shown), or -1. */
inline int visible_command(const List &list, uint32_t row, bool show_hidden)
{
    for (int i = 0; i < list.count; ++i)
        if (show_hidden || !list.items[i].options.hide)
        {
            if (row == 0)
                return i;
            --row;
        }
    return -1;
}

inline uint32_t visible_count(const List &list, bool show_hidden)
{
    uint32_t count = 0;
    for (int i = 0; i < list.count; ++i)
        count += show_hidden || !list.items[i].options.hide;
    return count;
}

/* The row-th command marked "Show in Shortcuts" (never a hidden one), or -1. */
inline int shortcut_command(const List &list, uint32_t row)
{
    for (int i = 0; i < list.count; ++i)
        if (list.items[i].options.shortcut && !list.items[i].options.hide)
        {
            if (row == 0)
                return i;
            --row;
        }
    return -1;
}

inline uint32_t shortcut_count(const List &list)
{
    uint32_t count = 0;
    for (int i = 0; i < list.count; ++i)
        count += list.items[i].options.shortcut && !list.items[i].options.hide;
    return count;
}
} // namespace prosperolight::host_commands
