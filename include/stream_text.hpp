/*
 * ps5-native-app-boilerplate - ProsperoLight stream panel text.
 * Copyright (C) 2026 BlackBearReloaded and contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The text of the panel drawn over a stream. The overlay's bitmap font holds
 * ASCII and the Latin-1 letters Portuguese needs, not the launcher's fonts, so
 * this table carries English and Portuguese and every other language reads
 * English. The language follows the launcher's (i18n::active).
 */
#pragma once
#include <stdint.h>
#include <string.h>

namespace stream_text
{
enum Language : uint8_t
{
    English,
    Portuguese,
};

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
    SizeSmall,
    SizeMedium,
    SizeLarge,
    SettingStatisticsAtStart,
    SettingMouseMode,
    SettingMouseSpeed,
    SettingKeyboardLayout,
    SettingsFooter,
    Saved,
    NotSaved,
    // Notifications
    KeyboardSendFailed,
    Count,
};

struct Entry
{
    const char *english;
    const char *portuguese;
};

// clang-format off
inline constexpr Entry kTexts[Count] = {
    {"Stream menu", "Menu do stream"},
    {"Cross: choose   Circle: back to game   Touchpad + Options: open and close this menu",
     "Cruz: escolher   C\xc3\xadrculo: voltar ao jogo   Touchpad + Options: abrir e fechar este menu"},
    {"Keyboard", "Teclado"},
    {"Mouse mode", "Modo mouse"},
    {"Shortcuts", "Atalhos"},
    {"Statistics", "Estat\xc3\xadsticas"},
    {"Settings", "Configura\xc3\xa7\xc3\xb5" "es"},
    {"Back to game", "Voltar ao jogo"},
    {"Disconnect", "Desconectar"},
    {"Quit game", "Encerrar jogo"},
    {"Triangle", "Tri\xc3\xa2ngulo"},
    {"Square", "Quadrado"},
    {"Circle", "C\xc3\xadrculo"},
    {"game keeps running", "jogo segue no PC"},
    {"closes it on the PC", "fecha o jogo no PC"},
    {"On", "Ligado"},
    {"Off", "Desligado"},
    {"Press Cross again to quit the game on the PC", "Cruz de novo encerra o jogo no PC"},
    {"Keyboard %s", "Teclado %s"},
    {"Cross: type   Square: delete   Triangle: Shift   L1: space   Options: Enter   Circle: close",
     "Cruz: digitar   Quadrado: apagar   Tri\xc3\xa2ngulo: Shift   L1: espa\xc3\xa7o   Options: Enter   C\xc3\xadrculo: fechar"},
    {"Space", "Espa\xc3\xa7o"},
    {"Close", "Fechar"},
    {"%s held: next key, or %s again to send it alone",
     "%s preso: pr\xc3\xb3xima tecla, ou %s de novo sozinho"},
    {"New shortcut: %s", "Novo atalho: %s"},
    {"pick up to 4 keys", "escolha at\xc3\xa9 4 teclas"},
    {"Cross: mark/unmark   Square: clear   Options: save   Circle: cancel",
     "Cruz: marcar/desmarcar   Quadrado: limpar   Options: salvar   C\xc3\xadrculo: cancelar"},
    {"At most 4 keys", "No m\xc3\xa1ximo 4 teclas"},
    {"Shortcuts (%u/%u)", "Atalhos (%u/%u)"},
    {"Cross: send to the PC   Square: delete one of yours   Circle: back",
     "Cruz: enviar ao PC   Quadrado: apagar atalho seu   C\xc3\xadrculo: voltar"},
    {"+ New shortcut", "+ Novo atalho"},
    {"build it on the keyboard", "monte no teclado"},
    {"Pick at least one key", "Escolha ao menos uma tecla"},
    {"At most 16 shortcuts", "Limite de 16 atalhos"},
    {"Shortcut saved", "Atalho salvo"},
    {"Shortcut added, but it could not be saved", "Atalho criado, mas n\xc3\xa3o foi salvo"},
    {"Shortcut deleted", "Atalho apagado"},
    {"Deleted, but the list could not be saved", "Apagado, mas n\xc3\xa3o foi salvo"},
    {"Windows shortcuts cannot be deleted", "Os atalhos do Windows n\xc3\xa3o podem ser apagados"},
    {"Task Manager", "Gerenciador de Tarefas"},
    {"Switch window", "Alternar janela"},
    {"Close window", "Fechar janela"},
    {"Full screen (Alt + Enter)", "Tela cheia (Alt + Enter)"},
    {"Start menu", "Menu Iniciar"},
    {"Show desktop", "Mostrar \xc3\xa1rea de trabalho"},
    {"File Explorer", "Explorador de Arquivos"},
    {"Game Bar", "Barra de Jogo"},
    {"Record that", "Gravar \xc3\xbaltimos momentos"},
    {"Screenshot", "Captura de tela"},
    {"Settings", "Configura\xc3\xa7\xc3\xb5" "es"},
    {"Cross: change   Left/Right: adjust   Circle: back",
     "Cruz: alterar   Esquerda/Direita: ajustar   C\xc3\xadrculo: voltar"},
    {"Performance statistics", "Estat\xc3\xadsticas de desempenho"},
    {"Statistics style", "Estilo das estat\xc3\xadsticas"},
    {"Statistics size", "Tamanho das estat\xc3\xadsticas"},
    {"Detailed", "Detalhado"},
    {"Compact", "Compacto"},
    {"Small", "Pequeno"},
    {"Medium", "M\xc3\xa9" "dio"},
    {"Large", "Grande"},
    {"Show statistics at start", "Mostrar estat\xc3\xadsticas ao iniciar"},
    {"Mouse mode (the controller moves the pointer)", "Modo mouse (controle vira mouse)"},
    {"Mouse speed", "Velocidade do mouse"},
    {"Keyboard layout (match the PC's)", "Layout do teclado (igual ao do PC)"},
    {"Resolution, frame rate, bitrate and codec are in the launcher's Settings.",
     "Resolu\xc3\xa7\xc3\xa3o, FPS, bitrate e codec ficam nas Configura\xc3\xa7\xc3\xb5" "es do launcher."},
    {"Saved", "Salvo"},
    {"Not saved", "N\xc3\xa3o foi salvo"},
    {"ProsperoLight: Could not send keyboard input.",
     "ProsperoLight: n\xc3\xa3o foi poss\xc3\xadvel enviar o teclado ao PC."},
};
// clang-format on

inline const char *get(Id id, uint8_t language)
{
    if (id >= Count)
        return "";
    return language == Portuguese ? kTexts[id].portuguese : kTexts[id].english;
}

/* The panel language for a launcher language code ("pt_BR", "en", ...). */
inline uint8_t language_for(const char *code)
{
    return code && (strcmp(code, "pt") == 0 || strcmp(code, "pt_BR") == 0) ? Portuguese : English;
}
} // namespace stream_text
