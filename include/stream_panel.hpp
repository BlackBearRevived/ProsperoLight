/*
 * ps5-native-app-boilerplate - ProsperoLight stream panel.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The panel shown over a running stream: stream menu, on-screen keyboard,
 * shortcuts, in-game settings and the shortcut editor.
 *
 * The controller thread owns the panel and publishes a snapshot of it; the
 * presentation worker (native AGC or the PyroWave renderer) draws the snapshot
 * into the shared overlay surface whenever the generation changes.
 */
#pragma once
#include "stream_shortcuts.hpp"
#include <atomic>
#include <cstring>

namespace stream_panel
{
enum class Kind : uint8_t
{
    none,
    menu,
    keyboard,
    shortcuts,
    settings,
    editor,
};

/* Stream menu cards, in grid order (four per row). */
enum MenuItem : uint8_t
{
    MenuKeyboard,
    MenuMouse,
    MenuShortcuts,
    MenuStatistics,
    MenuSettings,
    MenuResume,
    MenuDisconnect,
    MenuQuitGame,
    MenuItemCount,
};
constexpr uint32_t kMenuColumns = 4;

struct MenuCard
{
    const char *title;
    const char *button; // the direct button for it while the menu is open
};
inline constexpr MenuCard kMenuCards[MenuItemCount] = {
    {"Teclado", "Tri\xc3\xa2ngulo"},
    {"Modo mouse", "Quadrado"},
    {"Atalhos", "L1"},
    {"Estat\xc3\xadsticas", "R1"},
    {"Configura\xc3\xa7\xc3\xb5"
     "es",
     "Options"},
    {"Voltar ao jogo", "C\xc3\xadrculo"},
    {"Desconectar", "jogo segue no PC"},
    {"Encerrar jogo", "fecha o jogo no PC"},
};

/* In-game settings rows. */
enum SettingItem : uint8_t
{
    SettingStatistics,
    SettingStatisticsAtStart,
    SettingMouseMode,
    SettingMouseSpeed,
    SettingItemCount,
};

/* Mouse speed steps, in percent; the default is 100. */
inline constexpr uint16_t kMouseSpeeds[] = {25, 50, 75, 100, 150, 200, 300};
constexpr uint8_t kMouseSpeedCount = (uint8_t)(sizeof(kMouseSpeeds) / sizeof(kMouseSpeeds[0]));
constexpr uint8_t kMouseSpeedDefault = 3;

constexpr uint32_t kListMax =
    prosperolight::shortcuts::kBuiltinCount + prosperolight::shortcuts::kCustomMax + 1;
constexpr uint32_t kListVisible = 9;

struct Snapshot
{
    Kind kind;
    uint32_t selected; // key, card or row
    uint8_t shifted, caps, latches;
    // Settings and menu state shown on the cards.
    uint8_t mouse, statistics, statistics_at_start, mouse_speed;
    // Shortcuts list: built-ins, then the player's own, then "New shortcut".
    uint8_t custom_count;
    uint32_t first_visible;
    // Shortcut editor.
    uint16_t chord[prosperolight::shortcuts::kMaxKeys];
    uint8_t chord_count;
    char status[80];
};

inline uint32_t shortcut_row_count(const Snapshot &s)
{
    return (uint32_t)prosperolight::shortcuts::kBuiltinCount + s.custom_count + 1u;
}

namespace detail
{
inline std::atomic_flag lock; // clear: C++20 value-initializes it
inline Snapshot published{};
inline std::atomic<uint32_t> generation{0};
inline std::atomic<int> visible{0};
// Names of the player's shortcuts, published with the snapshot.
inline prosperolight::shortcuts::CustomList custom{};
} // namespace detail

inline void publish(const Snapshot &snapshot, const prosperolight::shortcuts::CustomList *custom)
{
    while (detail::lock.test_and_set(std::memory_order_acquire))
    {
    }
    detail::published = snapshot;
    if (custom)
        detail::custom = *custom;
    detail::lock.clear(std::memory_order_release);
    detail::visible.store(snapshot.kind != Kind::none, std::memory_order_release);
    detail::generation.fetch_add(1u, std::memory_order_release);
}

inline void hide()
{
    Snapshot none{};
    publish(none, nullptr);
}

inline bool visible()
{
    return detail::visible.load(std::memory_order_acquire) != 0;
}

inline uint32_t generation()
{
    return detail::generation.load(std::memory_order_acquire);
}

/* Copies the snapshot and the custom shortcut names into the caller's storage. */
inline void read(Snapshot &snapshot, prosperolight::shortcuts::CustomList &custom)
{
    while (detail::lock.test_and_set(std::memory_order_acquire))
    {
    }
    snapshot = detail::published;
    custom = detail::custom;
    detail::lock.clear(std::memory_order_release);
}

/* The name and chord of row `row` of the shortcuts list. */
inline const prosperolight::shortcuts::Shortcut *
shortcut_row(const prosperolight::shortcuts::CustomList &custom, uint32_t row)
{
    if (row < (uint32_t)prosperolight::shortcuts::kBuiltinCount)
        return &prosperolight::shortcuts::kBuiltins[row];
    row -= (uint32_t)prosperolight::shortcuts::kBuiltinCount;
    return row < (uint32_t)custom.count ? &custom.items[row] : nullptr;
}

/* Keeps the selected row inside the visible window of a list. */
inline uint32_t scroll_to(uint32_t first, uint32_t selected, uint32_t rows)
{
    if (rows <= kListVisible)
        return 0;
    if (selected < first)
        return selected;
    if (selected >= first + kListVisible)
        return selected - kListVisible + 1;
    return first;
}
} // namespace stream_panel
