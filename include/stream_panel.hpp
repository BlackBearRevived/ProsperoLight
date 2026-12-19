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
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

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

/* DualSense buttons the panel draws as their PlayStation symbols. */
enum class Button : uint8_t
{
    none,
    cross,
    circle,
    square,
    triangle,
    l1,
    r1,
    options,
    touchpad,
    left_right, // the D-pad's left and right
};

/* Stream menu entries. */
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

struct MenuCard
{
    stream_text::Id title;
    Button button;        // the direct button for it while the menu is open
    stream_text::Id note; // a line under the title (Count: none)
};
inline constexpr MenuCard kMenuCards[MenuItemCount] = {
    {stream_text::MenuKeyboard, Button::triangle, stream_text::Count},
    {stream_text::MenuMouse, Button::square, stream_text::Count},
    {stream_text::MenuShortcuts, Button::l1, stream_text::Count},
    {stream_text::MenuStatistics, Button::r1, stream_text::Count},
    {stream_text::MenuSettings, Button::options, stream_text::Count},
    {stream_text::MenuResume, Button::circle, stream_text::Count},
    {stream_text::MenuDisconnect, Button::none, stream_text::DisconnectNote},
    {stream_text::MenuQuitGame, Button::none, stream_text::QuitGameNote},
};

/* The menu is a dock at the right edge of the screen. Its rows, top to bottom: two
 * cards, two cards, Settings, Back to game, then Disconnect and Quit game side by
 * side. A row with one entry names it twice. */
inline constexpr uint8_t kMenuRows[][2] = {
    {MenuKeyboard, MenuMouse}, {MenuShortcuts, MenuStatistics}, {MenuSettings, MenuSettings},
    {MenuResume, MenuResume},  {MenuDisconnect, MenuQuitGame},
};
constexpr uint32_t kMenuRowCount = sizeof(kMenuRows) / sizeof(kMenuRows[0]);

/* The entry the D-pad moves to: left and right within a row, up and down to the next
 * row (keeping the side where it can), wrapping at the ends. */
inline uint32_t menu_move(uint32_t selected, int horizontal, int vertical)
{
    uint32_t row = 0, column = 0;
    for (uint32_t r = kMenuRowCount; r-- > 0;)
        for (uint32_t c = 2; c-- > 0;)
            if (kMenuRows[r][c] == selected)
            {
                row = r;
                column = c;
            }
    const auto columns = [](uint32_t r) { return kMenuRows[r][0] == kMenuRows[r][1] ? 1u : 2u; };
    if (horizontal)
        column = (column + 1u) % columns(row);
    if (vertical)
    {
        row = (row + kMenuRowCount + (vertical > 0 ? 1u : kMenuRowCount - 1u)) % kMenuRowCount;
        column = std::min(column, columns(row) - 1u);
    }
    return kMenuRows[row][column];
}

/* In-game settings rows. */
enum SettingItem : uint8_t
{
    SettingStatistics,
    SettingStatisticsStyle,
    SettingStatisticsSize,
    SettingStatisticsAtStart,
    SettingMouseMode,
    SettingMouseSpeed,
    SettingRightStick,
    SettingKeyboardLayout,
    SettingMicrophone,
    SettingMicrophoneVolume,
    SettingItemCount,
};

/* The stream menu's microphone row. Off and On are the saved passthrough setting;
 * Muted keeps it on for later streams and silences only this one. */
enum MicrophoneMode : uint8_t
{
    MicrophoneOff,
    MicrophoneOn,
    MicrophoneMuted,
    MicrophoneModeCount,
};

/* Statistics overlay: graphs, detailed (all counters and the frame graph) or compact (one
 * line), at three sizes for players far from the TV. */
enum StatisticsStyle : uint8_t
{
    StatisticsDetailed,
    StatisticsCompact,
    StatisticsGraphs,
    StatisticsStyleCount,
};
enum StatisticsSize : uint8_t
{
    StatisticsSmall,
    StatisticsMedium,
    StatisticsLarge,
    StatisticsSizeCount,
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
    uint8_t layout;    // moonlight_keyboard_layout_id
    uint32_t selected; // key, card or row
    uint8_t shifted, caps, latches;
    // Settings and menu state shown on the cards.
    uint8_t mouse, statistics, statistics_at_start, mouse_speed;
    uint8_t statistics_style, statistics_size;
    uint8_t right_stick; // moonlight_right_stick_mode
    uint8_t microphone;  // MicrophoneMode
    uint8_t mic_volume;  // percent, 0..200
    // Shortcuts list: built-ins, then the player's own, then "New shortcut".
    uint8_t custom_count;
    uint32_t first_visible;
    // Shortcut editor.
    uint16_t chord[prosperolight::shortcuts::kMaxKeys];
    uint8_t chord_count;
    char status[256]; // UTF-8; translated text can take 3-4 bytes a character
};

inline uint32_t shortcut_row_count(const Snapshot &s)
{
    return (uint32_t)prosperolight::shortcuts::kBuiltinCount + s.custom_count + 1u;
}

namespace detail
{
inline std::atomic<uint8_t> statistics_style{StatisticsDetailed};
inline std::atomic<uint8_t> statistics_size{StatisticsSmall};
// A mutex, not a spinlock: the controller thread and the presenter run at fixed
// priorities, and a spinning waiter could starve a preempted holder.
inline std::mutex lock;
inline Snapshot published{};
inline std::atomic<uint32_t> generation{0};
inline std::atomic<int> visible{0};
// Names of the player's shortcuts, published with the snapshot.
inline prosperolight::shortcuts::CustomList custom{};
} // namespace detail

inline void publish(const Snapshot &snapshot, const prosperolight::shortcuts::CustomList *custom)
{
    {
        const std::lock_guard<std::mutex> guard(detail::lock);
        detail::published = snapshot;
        if (custom)
            detail::custom = *custom;
    }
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
    const std::lock_guard<std::mutex> guard(detail::lock);
    snapshot = detail::published;
    custom = detail::custom;
}

/* The statistics overlay style, read by the presenters whenever they redraw it. */
inline void set_statistics_layout(uint8_t style, uint8_t size)
{
    detail::statistics_style.store(style < StatisticsStyleCount ? style : StatisticsDetailed,
                                   std::memory_order_relaxed);
    detail::statistics_size.store(size < StatisticsSizeCount ? size : StatisticsSmall,
                                  std::memory_order_relaxed);
}
inline uint8_t statistics_style()
{
    return detail::statistics_style.load(std::memory_order_relaxed);
}
inline uint8_t statistics_size()
{
    return detail::statistics_size.load(std::memory_order_relaxed);
}

inline const moonlight_keyboard_layout &layout(const Snapshot &s)
{
    return moonlight_keyboard_layout_for(s.layout);
}

inline const char *text(stream_text::Id id)
{
    return stream_text::get(id);
}

/* The name a row of the shortcuts list shows: built-ins in the launcher's language. */
inline const char *shortcut_name(const prosperolight::shortcuts::CustomList &custom, uint32_t row)
{
    if (row < (uint32_t)prosperolight::shortcuts::kBuiltinCount)
        return text(prosperolight::shortcuts::kBuiltinNames[row]);
    row -= (uint32_t)prosperolight::shortcuts::kBuiltinCount;
    return row < (uint32_t)custom.count ? custom.items[row].name : "";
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
