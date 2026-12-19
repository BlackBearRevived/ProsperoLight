/*
 * ps5-native-app-boilerplate - ProsperoLight stream panel text.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The text of the panel drawn over a stream. Each entry is the English source
 * string, translated through the launcher's catalogs (assets/locales), so the
 * panel speaks the launcher's language. The panel draws it with the launcher's
 * baked font (stream_panel_font.hpp), which carries every catalog's glyphs.
 */
#pragma once
#include "i18n.hpp"
#include <stdint.h>

namespace stream_text
{
enum Id : uint16_t
{
    // Stream menu
    MenuTitle,
    MenuHint,
    MenuKeyboard,
    MenuMouse,
    MenuShortcuts,
    MenuStatistics,
    MenuSettings,
    MenuResume,
    MenuDisconnect,
    MenuQuitGame,
    ButtonTriangle,
    ButtonSquare,
    ButtonCircle,
    DisconnectNote,
    QuitGameNote,
    On,
    Off,
    QuitArmed,
    // Keyboard
    KeyboardTitle,
    KeyboardHint,
    KeySpace,
    KeyClose,
    LatchHint,
    EditorTitle,
    EditorEmpty,
    EditorHint,
    AtMostFourKeys,
    // Shortcuts
    ShortcutsTitle,
    ShortcutsHint,
    NewShortcut,
    NewShortcutNote,
    PickAKey,
    ShortcutLimit,
    ShortcutSaved,
    ShortcutNotSaved,
    ShortcutDeleted,
    ShortcutDeleteNotSaved,
    BuiltinNotDeletable,
    BuiltinTaskManager,
    BuiltinSwitchWindow,
    BuiltinCloseWindow,
    BuiltinFullScreen,
    BuiltinStart,
    BuiltinDesktop,
    BuiltinExplorer,
    BuiltinGameBar,
    BuiltinRecord,
    BuiltinScreenshot,
    // Settings
    SettingsTitle,
    SettingsHint,
    SettingStatistics,
    SettingStatisticsStyle,
    SettingStatisticsSize,
    StatisticsDetailed,
    StatisticsCompact,
    StatisticsGraphs,
    SizeSmall,
    SizeMedium,
    SizeLarge,
    SettingStatisticsAtStart,
    SettingMouseMode,
    SettingMouseSpeed,
    SettingRightStick,
    RightStickSmoothScroll,
    RightStickNotchScroll,
    RightStickPointer,
    SettingKeyboardLayout,
    SettingMicrophone,
    SettingMicrophoneVolume,
    MicrophoneMuted,
    MicrophoneNextStream,
    SettingsFooter,
    Saved,
    NotSaved,
    // System notifications
    KeyboardSendFailed,
    MouseModeOn,
    ControllerModeOn,
    Count,
};

// clang-format off
inline constexpr const char *kSource[Count] = {
    "Stream menu",
    "Cross: choose   Circle: back to game   Touchpad + Options: open and close this menu",
    "Keyboard",
    "Mouse mode",
    "Shortcuts",
    "Statistics",
    "Settings",
    "Back to game",
    "Disconnect",
    "Quit game",
    "Triangle",
    "Square",
    "Circle",
    "game keeps running",
    "closes it on the PC",
    "On",
    "Off",
    "Press Cross again to quit the game on the PC",
    "Keyboard %s",
    "Cross: type   Square: delete   Triangle: Shift   L1: space   Options: Enter   Circle: close",
    "Space",
    "Close",
    "%s held: next key, or %s again to send it alone",
    "New shortcut: %s",
    "pick up to 4 keys",
    "Cross: mark/unmark   Square: clear   Options: save   Circle: cancel",
    "At most 4 keys",
    "Shortcuts (%u/%u)",
    "Cross: send to the PC   Square: delete one of yours   Circle: back",
    "+ New shortcut",
    "build it on the keyboard",
    "Pick at least one key",
    "At most 16 shortcuts",
    "Shortcut saved",
    "Shortcut added, but it could not be saved",
    "Shortcut deleted",
    "Deleted, but the list could not be saved",
    "Windows shortcuts cannot be deleted",
    "Task Manager",
    "Switch window",
    "Close window",
    "Full screen (Alt + Enter)",
    "Start menu",
    "Show desktop",
    "File Explorer",
    "Game Bar",
    "Record that",
    "Screenshot",
    "Settings",
    "Cross: change   Left/Right: adjust   Circle: back",
    "Performance statistics",
    "Statistics style",
    "Statistics size",
    "Detailed",
    "Compact",
    "Statistics graphs",
    "Small",
    "Medium",
    "Large",
    "Show statistics at start",
    "Mouse mode (the controller moves the pointer)",
    "Mouse speed",
    "Right stick in mouse mode",
    "Smooth scroll",
    "Scroll by notch",
    "Pointer",
    "Keyboard layout (match the PC's)",
    "Microphone passthrough",
    "Microphone volume",
    "Muted",
    "Saved: the microphone turns on from the next stream",
    "Resolution, frame rate, bitrate and codec are in the launcher's Settings.",
    "Saved",
    "Not saved",
    "ProsperoLight: Could not send keyboard input.",
    "ProsperoLight: Mouse mode on. Touchpad + Square switches back to the controller.",
    "ProsperoLight: Controller mode on. Touchpad + Square switches to the mouse.",
};
// clang-format on

/* The panel text in the launcher's language, for the panel's own font. */
inline const char *get(Id id)
{
    return id < Count ? i18n::tr(kSource[id]) : "";
}

/* The same text for the console to draw (system notifications). */
inline const char *plain(Id id)
{
    return id < Count ? i18n::tr_plain(kSource[id]) : "";
}
} // namespace stream_text
