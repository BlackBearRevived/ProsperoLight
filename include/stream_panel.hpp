/*
 * ps5-native-app-boilerplate - ProsperoLight stream panel.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The panel shown over a running stream: stream menu, on-screen keyboard,
 * shortcuts, in-game settings, the shortcut editor, the PC's commands and Send text. The idle
 * countdown uses the same surface and stands in for an open panel while it runs.
 *
 * The controller thread owns the panel and publishes a snapshot of it; the
 * presentation worker (native AGC or the PyroWave renderer) draws the snapshot
 * into the shared overlay surface whenever the generation changes.
 */
#pragma once
#include "host_commands.hpp"
#include "live_bitrate.hpp"
#include "moonlight_gyro_mouse.hpp"
#include "send_text.hpp"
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
    commands,        // the PC's commands (Apollo server commands)
    command_options, // one command's options
    send_text,       // a text to type on the PC or put on its clipboard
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
    menu_keys,  // Ctrl+Alt+Shift+O, where a hint shows Touchpad + Options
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
    MenuCommands, // only while PC commands are on for this PC
    MenuSendText,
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
    {stream_text::MenuCommands, Button::none, stream_text::Count},
    {stream_text::SendTextTitle, Button::none, stream_text::Count},
};

/* The menu is a dock at the right edge of the screen. Its rows, top to bottom: two
 * cards, two cards, Send text, Settings, PC commands (when on), Back to game, then
 * Disconnect and Quit game side by side. A row with one entry names it twice. */
inline constexpr uint8_t kMenuRows[][2] = {
    {MenuKeyboard, MenuMouse},      {MenuShortcuts, MenuStatistics}, {MenuSendText, MenuSendText},
    {MenuSettings, MenuSettings},   {MenuCommands, MenuCommands},    {MenuResume, MenuResume},
    {MenuDisconnect, MenuQuitGame},
};
constexpr uint32_t kMenuRowCount = sizeof(kMenuRows) / sizeof(kMenuRows[0]);

/* The entry the D-pad moves to: left and right within a row, up and down to the next
 * row (keeping the side where it can), wrapping at the ends. The PC commands row is
 * skipped when the menu does not show it. */
inline uint32_t menu_move(uint32_t selected, int horizontal, int vertical, bool commands = true)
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
        do
            row = (row + kMenuRowCount + (vertical > 0 ? 1u : kMenuRowCount - 1u)) % kMenuRowCount;
        while (!commands && kMenuRows[row][0] == MenuCommands);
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
    SettingGyroAiming,
    SettingGyroSensitivity,
    SettingGyroInvert,
    SettingKeyboardLayout,
    SettingMicrophone,
    SettingMicrophoneVolume,
    SettingBitrate,
    SettingBitrateSave,
    SettingBitrateAuto,
    SettingItemCount,
};

/* One command's options, in the order the page lists them. */
enum CommandOption : uint8_t
{
    OptionShortcut,
    OptionConfirm,
    OptionHide,
    OptionAfter,
    CommandOptionCount,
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
    uint8_t gyro_mode;   // gyro_mouse::Mode
    uint8_t gyro_sensitivity, gyro_invert;
    uint8_t microphone; // MicrophoneMode
    uint8_t mic_volume; // percent, 0..200
    // The running stream's bitrate: whether the PC takes a new one
    // (live_bitrate::Support), and whether one is on its way there.
    uint16_t bitrate; // Mbps
    uint8_t bitrate_support, bitrate_sending;
    uint8_t bitrate_can_save; // not in a session with its own settings
    uint8_t bitrate_of_game;  // the game has its own bitrate: saved for it, not the PC
    uint8_t bitrate_auto;     // automatic bitrate is on
    uint16_t bitrate_now;     // Mbps the PC uses; automatic bitrate can keep it lower
    // Shortcuts list: built-ins, then the player's own, then "New shortcut".
    uint8_t custom_count;
    uint32_t first_visible;
    // Shortcut editor.
    uint16_t chord[prosperolight::shortcuts::kMaxKeys];
    uint8_t chord_count;
    // PC commands: whether the PC offers them (host_commands::Availability), how
    // this PC asks before one runs, the rows the commands page and the Shortcuts
    // list show, and the command whose options are open.
    uint8_t commands, commands_confirm, show_hidden;
    uint8_t command_rows, command_shortcuts, command_open;
    // Seconds left before an idle stream ends (0: no countdown), and whether that
    // quits the game.
    uint8_t countdown, countdown_quits;
    // Send text: the text itself is published apart (publish_text), and text_edits
    // changes with it. Its Caps Lock is its own; the PC's is not touched.
    uint8_t clipboard; // send_text::Clipboard
    uint8_t text_hidden, text_caps;
    uint32_t text_edits;
    uint8_t key_names; // hints name a keyboard's keys: the last input came from one
    char status[512];  // UTF-8; translated text can take 3-4 bytes a character
};

/* Shortcuts list: the PC commands marked for it, then the built-ins, the player's
 * own and "New shortcut". */
inline uint32_t shortcut_row_count(const Snapshot &s)
{
    return (uint32_t)s.command_shortcuts + (uint32_t)prosperolight::shortcuts::kBuiltinCount +
           s.custom_count + 1u;
}

/* Whether the menu shows its PC commands row. */
inline bool menu_has_commands(const Snapshot &s)
{
    return s.commands != (uint8_t)prosperolight::host_commands::Availability::Off;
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
// This stream's PC commands and their options.
inline prosperolight::host_commands::List commands{};
// What the Send text page shows; empty while it is closed.
inline prosperolight::send_text::Text text;
} // namespace detail

inline void publish(const Snapshot &snapshot, const prosperolight::shortcuts::CustomList *custom)
{
    {
        const std::lock_guard<std::mutex> guard(detail::lock);
        detail::published = snapshot;
        if (custom)
            detail::custom = *custom;
    }
    detail::visible.store(snapshot.kind != Kind::none || snapshot.countdown != 0,
                          std::memory_order_release);
    detail::generation.fetch_add(1u, std::memory_order_release);
}

/* Publishes this stream's PC commands for the presenter; call before publish(). */
inline void publish_commands(const prosperolight::host_commands::List &commands)
{
    const std::lock_guard<std::mutex> guard(detail::lock);
    detail::commands = commands;
}

inline void read_commands(prosperolight::host_commands::List &commands)
{
    const std::lock_guard<std::mutex> guard(detail::lock);
    commands = detail::commands;
}

/* Publishes the text of the Send text page for the presenter; call before publish(). */
inline void publish_text(const prosperolight::send_text::Text &text)
{
    const std::lock_guard<std::mutex> guard(detail::lock);
    detail::text = text;
}

inline void read_text(prosperolight::send_text::Text &text)
{
    const std::lock_guard<std::mutex> guard(detail::lock);
    text = detail::text;
}

inline void clear_text()
{
    const std::lock_guard<std::mutex> guard(detail::lock);
    detail::text.clear();
}

inline void hide()
{
    Snapshot none{};
    clear_text();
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

/* ---- Send text: the actions stand where the keyboard's function row is ---- */

// Selected values from here on are actions, below it keys.
inline constexpr uint32_t kFirstTextAction = 1000;

/* Whether a key of the on-screen keyboard does something on the page. */
inline bool text_key_works(const moonlight_keyboard_key &key)
{
    using prosperolight::send_text::Edit;
    if (key.action == moonlight_keyboard_action::shift ||
        key.action == moonlight_keyboard_action::caps)
        return true;
    return (key.action == moonlight_keyboard_action::key ||
            key.action == moonlight_keyboard_action::letter) &&
           prosperolight::send_text::edit_for(key.virtual_key, key.normal) != Edit::None;
}

/* The actions the page shows, left to right. Returns how many. */
inline uint32_t text_actions(const Snapshot &s,
                             uint8_t (&actions)[prosperolight::send_text::ActionCount])
{
    using namespace prosperolight::send_text;
    uint32_t count = 0;
    actions[count++] = ActionType;
    if (s.clipboard != (uint8_t)Clipboard::NotOffered)
        actions[count++] = ActionCopy;
    actions[count++] = ActionHide;
    return count;
}

inline uint32_t text_selection(prosperolight::send_text::Action action)
{
    return kFirstTextAction + action;
}

/* Where the D-pad goes on the Send text page. Up and down go to what is above or below
 * the middle of the current key or action, and wrap. */
inline uint32_t text_move(const Snapshot &s, int horizontal, int vertical)
{
    const moonlight_keyboard_layout &keys = layout(s);
    uint8_t actions[prosperolight::send_text::ActionCount];
    const uint32_t count = text_actions(s, actions);
    uint32_t selected = s.selected;
    if (selected >= kFirstTextAction)
    {
        uint32_t at = 0;
        for (uint32_t i = 0; i < count; ++i)
            if (text_selection((prosperolight::send_text::Action)actions[i]) == selected)
                at = i;
        if (horizontal)
            at = (at + count + (horizontal > 0 ? 1u : count - 1u)) % count;
        selected = text_selection((prosperolight::send_text::Action)actions[at]);
        if (!vertical)
            return selected;
        // Leave from the function key under the middle of the action.
        const uint32_t middle = (2u * at + 1u) * moonlight_keyboard_units / (2u * count);
        uint32_t from = 0;
        for (uint32_t i = 0; i < keys.row_offsets[1]; ++i)
            if (keys.keys[i].x <= middle)
                from = i;
        return moonlight_keyboard_move(keys, from, 0, vertical);
    }
    selected = moonlight_keyboard_move(keys, selected, horizontal, vertical);
    if (selected >= keys.row_offsets[1])
        return selected;
    const moonlight_keyboard_key &key = keys.keys[selected];
    const uint32_t at = (2u * key.x + key.width) * count / (2u * moonlight_keyboard_units);
    return text_selection((prosperolight::send_text::Action)actions[std::min(at, count - 1u)]);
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
