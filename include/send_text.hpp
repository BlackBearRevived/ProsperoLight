/*
 * ps5-native-app-boilerplate / ProsperoLight - The text written on the Send text page.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The stream menu's Send text page: the text while it is written, the parts it is typed
 * on the PC in, and what the PC allows. Nothing here logs the text, and every copy is
 * wiped when it is no longer needed: it can be a password.
 */
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace prosperolight::send_text
{
inline constexpr size_t kMaxCharacters = 500;
inline constexpr size_t kMaxBytes = kMaxCharacters * 4u; // UTF-8
// One UTF-8 input packet of moonlight-common-c (UTF8_TEXT_EVENT_MAX_COUNT).
inline constexpr size_t kPartBytes = 32;

/* Overwrites memory in a way the compiler keeps although nothing reads it again. */
inline void wipe(void *memory, size_t size)
{
    volatile unsigned char *bytes = static_cast<volatile unsigned char *>(memory);
    while (size--)
        *bytes++ = 0;
}

/* Bytes of the UTF-8 character that starts with `first`; 0 when none starts with it. */
constexpr size_t character_size(char first)
{
    const auto byte = static_cast<unsigned char>(first);
    return byte < 0x80   ? 1u
           : byte < 0xc2 ? 0u
           : byte < 0xe0 ? 2u
           : byte < 0xf0 ? 3u
           : byte < 0xf5 ? 4u
                         : 0u;
}

/* Bytes of the one whole character `text` starts with; 0 for anything else. */
inline size_t whole_character(const char *text, size_t length)
{
    const size_t size = length ? character_size(text[0]) : 0;
    if (!size || size > length)
        return 0;
    for (size_t i = 1; i < size; ++i)
        if ((static_cast<unsigned char>(text[i]) & 0xc0u) != 0x80u)
            return 0;
    return size;
}

/* Bytes of the next part to type: as many whole characters as fit in `limit`. */
inline size_t part_size(const char *text, size_t length, size_t limit = kPartBytes)
{
    size_t part = 0;
    while (part < length)
    {
        const size_t size = whole_character(text + part, length - part);
        if (!size || part + size > limit)
            break;
        part += size;
    }
    return part;
}

/* A character and the ones the accent button turns it into, in turn. Latin letters
 * that no US key types, and a few signs. */
inline constexpr const char *kVariants[] = {
    "aáàâäãåæāăą", "cçćč",     "dďđð",       "eéèêëēėęě",   "gğģ",    "iíìîïīįı",   "kķ",
    "lłĺľļ",       "nñńňņ",    "oóòôöõøœōő", "rŕř",         "sßśšşș", "tťțþ",       "uúùûüūůűų",
    "wŵ",          "yýÿŷ",     "zžźż",       "AÁÀÂÄÃÅÆĀĂĄ", "CÇĆČ",   "DĎĐÐ",       "EÉÈÊËĒĖĘĚ",
    "GĞĢ",         "IÍÌÎÏĪĮİ", "KĶ",         "LŁĹĽĻ",       "NÑŃŇŅ",  "OÓÒÔÖÕØŒŌŐ", "RŔŘ",
    "SŚŠŞȘ",       "TŤȚÞ",     "UÚÙÛÜŪŮŰŲ",  "WŴ",          "YÝŸŶ",   "ZŽŹŻ",       "?¿",
    "!¡",          "$€£¥",     "*°",
};

/* The ABNT2 keyboard's dead keys: the mark, and the letters it joins with. */
inline constexpr struct
{
    const char *mark, *letters, *joined;
} kDeadKeys[] = {
    {"´", "aeiouycAEIOUYC", "áéíóúýćÁÉÍÓÚÝĆ"},
    {"`", "aeiouAEIOU", "àèìòùÀÈÌÒÙ"},
    {"~", "anoANO", "ãñõÃÑÕ"},
    {"^", "aeiouAEIOU", "âêîôûÂÊÎÔÛ"},
    {"¨", "aeiouyAEIOUY", "äëïöüÿÄËÏÖÜŸ"},
};

inline bool is_dead_key(const char *character)
{
    return std::any_of(std::begin(kDeadKeys), std::end(kDeadKeys),
                       [&](const auto &key) { return std::strcmp(key.mark, character) == 0; });
}

/* The text and where the next character goes. Always whole UTF-8 characters. */
struct Text
{
    char bytes[kMaxBytes + 1] = {};
    uint16_t length = 0, caret = 0; // in bytes
    bool dead = false;              // the mark before the caret waits for its letter

    ~Text()
    {
        clear();
    }
    Text() = default;
    Text(const Text &) = default;
    Text &operator=(const Text &) = default;

    void clear()
    {
        wipe(bytes, sizeof(bytes));
        length = caret = 0;
        dead = false;
    }
    bool empty() const
    {
        return length == 0;
    }
    size_t characters() const
    {
        return (size_t)std::count_if(
            bytes, bytes + length,
            [](char byte) { return (static_cast<unsigned char>(byte) & 0xc0u) != 0x80u; });
    }

    /* Writes one character at the caret. False when it is not one printable character,
     * or the text is full. */
    bool insert(const char *character)
    {
        const size_t size = std::strlen(character);
        if (!size || whole_character(character, size) != size ||
            static_cast<unsigned char>(character[0]) < 0x20 || character[0] == 0x7f ||
            characters() >= kMaxCharacters)
            return false;
        dead = false;
        put(character, size);
        return true;
    }

    /* Writes what a key types. On a keyboard with dead keys an accent joins the letter
     * after it, and a space leaves the accent on its own. */
    bool type(const char *character, bool dead_keys)
    {
        if (dead)
        {
            dead = false;
            if (std::strcmp(character, " ") == 0)
                return true;
            const size_t start = before(caret);
            for (const auto &key : kDeadKeys)
            {
                if (std::strlen(key.mark) != caret - start ||
                    std::memcmp(key.mark, bytes + start, caret - start) != 0)
                    continue;
                const char *joined = key.joined;
                for (const char *letter = key.letters; *letter; ++letter)
                {
                    const size_t size = character_size(*joined);
                    if (character[0] == *letter && !character[1])
                    {
                        erase(start, caret);
                        put(joined, size);
                        return true;
                    }
                    joined += size;
                }
            }
        }
        if (!insert(character))
            return false;
        dead = dead_keys && is_dead_key(character);
        return true;
    }

    /* Changes the character before the caret to its next accented form, and after the
     * last one back to the plain character. False when it has none. */
    bool accent()
    {
        dead = false;
        const size_t start = before(caret), size = caret - start;
        if (!size)
            return false;
        for (const char *variants : kVariants)
            for (const char *at = variants; *at; at += character_size(*at))
            {
                if (character_size(*at) != size || std::memcmp(at, bytes + start, size) != 0)
                    continue;
                const char *next = at + size;
                if (!*next)
                    next = variants;
                const size_t next_size = character_size(*next);
                erase(start, caret);
                put(next, next_size);
                return true;
            }
        return false;
    }

    bool erase_before()
    {
        dead = false;
        const size_t start = before(caret);
        const bool any = start != caret;
        erase(start, caret);
        return any;
    }
    bool erase_after()
    {
        dead = false;
        const size_t end = after(caret);
        const bool any = end != caret;
        erase(caret, end);
        return any;
    }
    void left()
    {
        move(before(caret));
    }
    void right()
    {
        move(after(caret));
    }
    void home()
    {
        move(0);
    }
    void end()
    {
        move(length);
    }

  private:
    size_t before(size_t at) const
    {
        while (at && (static_cast<unsigned char>(bytes[--at]) & 0xc0u) == 0x80u)
        {
        }
        return at;
    }
    size_t after(size_t at) const
    {
        return at < length ? at + character_size(bytes[at]) : at;
    }
    void move(size_t at)
    {
        dead = false;
        caret = (uint16_t)at;
    }
    // Room is certain: kMaxCharacters characters of any size fit in kMaxBytes.
    void put(const char *character, size_t size)
    {
        std::memmove(bytes + caret + size, bytes + caret, length - caret);
        std::memcpy(bytes + caret, character, size);
        length = (uint16_t)(length + size);
        caret = (uint16_t)(caret + size);
    }
    void erase(size_t start, size_t stop)
    {
        std::memmove(bytes + start, bytes + stop, length - stop);
        const size_t left = length - (stop - start);
        wipe(bytes + left, length - left);
        length = (uint16_t)left;
        caret = (uint16_t)start;
    }
};

/* What on-screen keyboard keys do on this page, by Windows virtual key; the others
 * write their label when it is one character. */
enum class Edit : uint8_t
{
    None, // the key does nothing here
    Write,
    Space,
    EraseBefore,
    EraseAfter,
    Left,
    Right,
    Home,
    End,
    Done, // Enter: on to the actions
};

inline Edit edit_for(uint16_t virtual_key, const char *label)
{
    switch (virtual_key)
    {
    case 0x08:
        return Edit::EraseBefore;
    case 0x0d:
        return Edit::Done;
    case 0x20:
        return Edit::Space;
    case 0x23:
        return Edit::End;
    case 0x24:
        return Edit::Home;
    case 0x25:
        return Edit::Left;
    case 0x26: // up and down: their labels are arrows
    case 0x28:
        return Edit::None;
    case 0x27:
        return Edit::Right;
    case 0x2e:
        return Edit::EraseAfter;
    default:
    {
        const size_t size = std::strlen(label);
        return size && whole_character(label, size) == size ? Edit::Write : Edit::None;
    }
    }
}

// ---- the PC's clipboard ----

/* Apollo's permission to set the clipboard (crypto.h, PERM::clipboard_set). */
inline constexpr uint32_t kPermissionClipboardSet = 0x00010000u;

enum class Clipboard : uint8_t
{
    NotOffered, // the PC has no clipboard request (Sunshine), or cannot set it (Linux)
    NotAllowed, // the PC's owner does not let this console set it
    Available,
};

/* Only Apollo and Vibepollo report a permission. Their Windows builds always report a
 * virtual display; on Linux the request exists but always fails. */
constexpr Clipboard clipboard(bool permission_known, uint32_t permission, bool virtual_display)
{
    if (!permission_known || !virtual_display)
        return Clipboard::NotOffered;
    return permission & kPermissionClipboardSet ? Clipboard::Available : Clipboard::NotAllowed;
}

// ---- the page's actions ----

/* They take the place of the keyboard's function row. */
enum Action : uint8_t
{
    ActionType,
    ActionCopy, // only where the PC offers it
    ActionHide,
    ActionCount,
};
} // namespace prosperolight::send_text
