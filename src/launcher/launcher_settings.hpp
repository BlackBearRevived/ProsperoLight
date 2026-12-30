/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "moonlight_config.hpp"
#include "ui/components/form.hpp"

#include <array>
#include <string>

namespace launcher
{

// The detail panel shows every mode. Only available entries enter the picker.
std::array<const char *, 5> frame_generation_labels();

enum FormId
{
    kResolution = 1,
    kFrameRate,
    kCodec,
    kHdr,
    kBitrate,
    kBitrateSuggestions,
    kAudio,
    kArea,
    kVsync,
    kPipeline,
    kCores,
    kChroma,
    kPacing,
    kVrrTiming,
    kLogging,
    kUiSound,
    kHostQuit,
    kLanguage,
    kProfiles,
    kClientIdentity,
    kCopyFrom,
    kCustomFps,
    kOptimizeHost,
    kMuteHost,
    kHostExtensions,
    kMatchPs5Display,
    kFractionalRefresh,
    kHostVrr,
    kHostDisplay,
    kHostScale,
    kHostIdentity,
    kHostReset,
    kHostNetworkMode,
    kStatisticsAtStart,
    kStatisticsGraphs,
    kGraphWindow,
    kVrrReflip,
    kVrrNearFloor,
    kVrrHostRequest,
    kVrrImmediateFlips,
    kVrrStandardRate,
    kDecoderLevel,
    kDecoderPictures,
    kOutput,
    kSpeakerVolume,
    kBrightness,
    kContrast,
    kSaturation,
    kTemperature,
    kPictureReset,
    kBatteryToPc,
    kMicPassthrough,
    kMicVolume,
    kConsoleName,
    kHostCommands,
    kHostCommandsConfirm,
    kHostCommandsReset,
    kHostWake,
    kToneMapping,
    kPeakBrightness,
    kHostBitrate,
    kHostIdle,
    kHostIdleAction,
    kHostReconnect,
    kHostAutoBitrate,
    kFrameGeneration,
    kFrameTest,
    // The rows of one game's settings, in a form of their own.
    kGameResolution,
    kGameFrameRate,
    kGameCustomFps,
    kGameCodec,
    kGameHdr,
    kGameChroma,
    kGameBitrate,
    kGamePacing,
    kGameMouseMode,
    kGameGyro,
    kGameReset,
};

// The HDR row: Off, 10-bit SDR, On. The saved numbers are in another order.
inline constexpr unsigned kHdrChoices[] = {MOONLIGHT_HDR_OFF, MOONLIGHT_HDR_SDR10,
                                           MOONLIGHT_HDR_ON};
constexpr int hdr_choice_index(unsigned mode)
{
    return mode == MOONLIGHT_HDR_SDR10 ? 1 : mode == MOONLIGHT_HDR_ON ? 2 : 0;
}

// A page is a range of rows in the same form. The language picker uses its
// own cursor so moving the highlight never changes the saved language.
struct SettingsMenu
{
    enum Topic
    {
        stream,
        display,
        picture,
        audio,
        controller,
        pc,
        decoder,
        diagnostics,
        general,
        count
    };
    struct Page
    {
        const char *title = "";
        int first = 0;
        int end = 0;
        int last_id = 0;

        bool empty() const
        {
            return first == end;
        }
    };

    std::array<Page, count> pages{};
    int tile = stream;
    bool detail = false;
    bool direct = false;
    int origin = 0;
    bool language_picker = false;
    int language_cursor = 0;
    int saved_language = 0;

    void finish(Topic topic, const char *title, const hui::ui::Form &form);
    void filter(hui::ui::Form &form, bool entering = false);
    void remember_host(const moonlight_config_host_t *host);
    bool matches(const moonlight_config_host_t *host) const;

  private:
    std::string address_;
    std::string unique_id_;
    std::uint32_t port_ = 0;
};

} // namespace launcher
