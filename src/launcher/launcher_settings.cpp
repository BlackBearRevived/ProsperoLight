/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "launcher/launcher_view.hpp"

#include "i18n.hpp"
#include "stream_selection.hpp"
#include "user_profiles.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace launcher
{
using namespace hui;
using gfx::Color;
using gfx::Rect;

const char *hdr_description(unsigned mode)
{
    if (mode == MOONLIGHT_HDR_ON)
        return i18n::tr("For HDR10, set HDR to “On When Supported” in PS5 video output settings.");
    return i18n::tr("10-bit SDR shows less banding and leaves the TV in SDR. On streams HDR10. "
                    "Both need HEVC or PyroWave.");
}

std::string framegen_depth_notice()
{
    return std::string(i18n::tr("120 Hz Shadow")) + " / " + i18n::tr("Predict (experimental)") +
           " · " + i18n::tr("Requires") + " 8-bit SDR";
}

void SettingsMenu::finish(Topic topic, const char *title, const ui::Form &form)
{
    auto &page = pages[topic];
    page.title = title;
    page.first = topic == stream ? 0 : pages[topic - 1].end;
    page.end = form.row_count();
}

void SettingsMenu::remember_host(const moonlight_config_host_t *host)
{
    address_ = host ? host->address : "";
    unique_id_ = host ? host->unique_id : "";
    port_ = host ? moonlight_config_host_port(host) : 0;
}

bool SettingsMenu::matches(const moonlight_config_host_t *host) const
{
    return host ? address_ == host->address && port_ == moonlight_config_host_port(host) &&
                      unique_id_ == host->unique_id
                : address_.empty();
}

void SettingsMenu::filter(ui::Form &form, bool entering)
{
    if (!detail || language_picker)
        return;

    auto &page = pages[tile];
    const bool custom = form.choice_index(kFrameRate) == 4;
    const bool vrr = form.choice_index(kPacing) == 2;
    const bool pyrowave = form.choice_index(kCodec) == MOONLIGHT_VIDEO_CODEC_PYROWAVE;
    const bool extensions = form.choice_index(kHostExtensions) == 1;
    const bool match = form.toggle_value(kMatchPs5Display);
    const bool commands = form.toggle_value(kHostCommands);
    const bool tone_mapping = form.toggle_value(kToneMapping);
    const bool idle = form.choice_index(kHostIdle) > 0;
    const int current = entering ? page.last_id : form.focus_id();
    int target = current;
    for (int i = 0; i < form.row_count(); ++i)
    {
        const int id = form.row_at(i).id;
        bool visible = i >= page.first && i < page.end && id != kHostIdentity;
        if (visible)
        {
            int parent = 0;
            if (id == kCustomFps && !custom)
                parent = kFrameRate;
            if (id == kBitratePreset && !pyrowave)
                parent = kCodec;
            if ((id == kHostVrr || id == kHostDisplay || id == kHostScale) && !extensions)
                parent = kHostExtensions;
            if ((id == kFractionalRefresh && !match) ||
                ((id == kHostDisplay || id == kHostScale) && match))
                parent = kMatchPs5Display;
            if ((id == kHostCommandsConfirm || id == kHostCommandsReset) && !commands)
                parent = kHostCommands;
            if (id == kHostIdleAction && !idle)
                parent = kHostIdle;
            if ((id == kVrrTiming || id == kVrrNearFloor || id == kVrrHostRequest ||
                 id == kVrrImmediateFlips || id == kVrrReflip || id == kVrrStandardRate) &&
                !vrr)
                parent = kPacing;
            if (id == kPeakBrightness && !tone_mapping)
                parent = kToneMapping;
            if (parent)
            {
                visible = false;
                if (current == id)
                    target = parent;
            }
        }
        form.set_visible(id, visible);
    }
    // Do not reset the form's held-repeat counter on each slider change.
    if (!target)
        form.set_focus(page.first);
    else if (entering || target != form.focus_id())
        form.focus_row(target);
    page.last_id = form.focus_id();
}

namespace
{
constexpr float kLeft = 96.0f;
constexpr float kTop = 262.0f;
constexpr float kWidth = 1728.0f;
constexpr float kHeight = 708.0f;
constexpr int kLanguageColumns = 4;
constexpr int kLanguageCount = static_cast<int>(std::size(i18n::languages)) + 1;

int grid_step(int cell, int columns, int cells, Direction direction)
{
    switch (direction)
    {
    case Direction::left:
        return cell % columns > 0 ? cell - 1 : cell;
    case Direction::right:
        return cell % columns < columns - 1 && cell + 1 < cells ? cell + 1 : cell;
    case Direction::up:
        return cell >= columns ? cell - columns : cell;
    case Direction::down:
        return cell + columns < cells ? cell + columns : cell;
    default:
        return cell;
    }
}
} // namespace

void View::open_topic(int tile, bool direct)
{
    menu_.tile = tile;
    menu_.detail = true;
    menu_.direct = direct;
    menu_.language_picker = false;
    if (direct)
        menu_.pages[tile].last_id = kHostNetworkMode;
    menu_.filter(form_, true);
    screen_age_ = 0.0f;
}

void View::confirm_reset(ui::Feedback &feedback)
{
    const bool pc = form_.focus_id() == kHostReset;
    ui::DialogContent content;
    content.icon = ui::StatusKind::question;
    const auto &action = form_.row_at(form_.focus()).label;
    content.title = action;
    if (form_.focus_id() == kHostCommandsReset)
        content.body = form_.row(kHostIdentity)->text + "\n" + form_.help_text();
    else if (pc)
    {
        char question[2048];
        std::snprintf(question, sizeof(question),
                      i18n::tr("Reset settings for %s? Pairing will be kept."),
                      form_.row(kHostIdentity)->text.c_str());
        content.body = question;
    }
    else
        content.body = i18n::tr("Restore the default SDR picture for all PCs?");
    content.buttons = {{i18n::tr("Cancel")}, {action, ui::ButtonKind::primary, true}};
    reset_dialog_.open(std::move(content), feedback);
}

void View::update_settings(const InputFrame &input, ui::Feedback &feedback)
{
    if (input.is_pressed(Action::back))
    {
        feedback.play(audio::Cue::back);
        if (menu_.language_picker)
        {
            menu_.language_picker = false;
            menu_.filter(form_, true);
        }
        else if (!menu_.detail || menu_.direct)
            show(menu_.origin, &feedback);
        else
        {
            menu_.detail = false;
            menu_.language_picker = false;
            screen_age_ = 0.0f;
        }
        return;
    }

    if (!menu_.detail)
    {
        int next = grid_step(menu_.tile, 3, SettingsMenu::count, input.nav);
        // Builds with all native decoder controls disabled leave that slot empty.
        if (menu_.pages[next].empty())
            next = menu_.tile;
        if (next != menu_.tile)
        {
            menu_.tile = next;
            feedback.play(audio::Cue::focus);
        }
        if (input.is_pressed(Action::confirm))
        {
            feedback.play(audio::Cue::select);
            open_topic(menu_.tile);
        }
        return;
    }

    if (menu_.language_picker)
    {
        const int next =
            grid_step(menu_.language_cursor, kLanguageColumns, kLanguageCount, input.nav);
        if (next != menu_.language_cursor)
        {
            menu_.language_cursor = next;
            feedback.play(audio::Cue::focus);
        }
        if (!input.is_pressed(Action::confirm) || model_.session_only())
            return;
        if (next == menu_.saved_language)
        {
            feedback.play(audio::Cue::select);
            return;
        }
        if (i18n::select(next))
        {
            build();
            restyle();
            set_storage(storage_);
            sync();
            tabs_.set_active(screen_, true);
            feedback.play(audio::Cue::saved);
        }
        else
        {
            menu_.language_cursor = menu_.saved_language;
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save language"),
                         i18n::tr("Try again."));
        }
        return;
    }

    if (menu_.tile == SettingsMenu::pc && !model_.selected_host())
    {
        if (input.is_pressed(Action::confirm))
        {
            feedback.play(audio::Cue::select);
            show(0, &feedback);
        }
        return;
    }
    if (model_.session_only() && input.nav != Direction::up && input.nav != Direction::down)
        return;
    const auto event = form_.handle(input, feedback);
    if (event == ui::Event::moved)
        menu_.pages[menu_.tile].last_id = form_.focus_id();
    if (event == ui::Event::changed)
        apply_setting(form_.changed_id());
    if (event != ui::Event::activated)
        return;
    if (form_.changed_id() == kLanguage)
    {
        menu_.language_cursor = menu_.saved_language;
        menu_.language_picker = true;
    }
    else if (form_.changed_id() == kConsoleName)
        console_name_prompt_.open(feedback, model_.console_name());
    else if (form_.changed_id() == kHostReset || form_.changed_id() == kPictureReset ||
             form_.changed_id() == kHostCommandsReset)
        confirm_reset(feedback);
    else if (form_.changed_id() == kCopyFrom)
    {
        // Start on Cancel so opening the picker never commits a copy.
        std::vector<ui::SelectOption> options{{i18n::tr("Cancel")}};
        source_ids_.clear();
        for (const auto &source : profiles::sources())
        {
            options.emplace_back(source.id.empty() ? i18n::tr("Shared profile") : source.name,
                                 source.id);
            source_ids_.push_back(source.id);
        }
        copy_from_.set_options(std::move(options));
        copy_from_.set_index(0);
        copy_from_.set_bounds(
            {kLeft + form_.bounds().w - 440.0f, kTop + 4.0f * 92.0f, 440.0f, 82.0f});
        copy_from_.open(feedback);
    }
}

// ---- the settings of one game ----------------------------------------------

namespace
{
using GameSettings = prosperolight::game_settings::Settings;

constexpr std::uint32_t kGameResolutions[] = {
    MOONLIGHT_STREAM_RESOLUTION_720P, MOONLIGHT_STREAM_RESOLUTION_1080P,
    MOONLIGHT_STREAM_RESOLUTION_1440P, MOONLIGHT_STREAM_RESOLUTION_2160P};
constexpr unsigned kGameRates[] = {30, 60, 90, 120};
constexpr int kGameCustomRate = static_cast<int>(std::size(kGameRates)) + 1;

// The place of a value in a list, or -1.
template <typename Values> int position(const Values &values, unsigned wanted)
{
    const auto at = std::find(std::begin(values), std::end(values), wanted);
    return at == std::end(values) ? -1 : static_cast<int>(at - std::begin(values));
}

std::string default_text(const std::string &value)
{
    return std::string(i18n::tr("Use default")) + " (" + value + ")";
}
} // namespace

void View::build_game_form()
{
    game_form_.clear();
    game_form_.style.description_inline = false;
    game_form_.set_bounds({kLeft, kTop, 1036.0f, kHeight});
    const auto choice = [this](int id, const char *label, const char *description)
    { game_form_.add_choice(id, label, {""}, 0).description = description; };
    choice(kGameResolution, i18n::tr("Stream resolution"),
           i18n::tr("The picture Sunshine encodes. Set the TV output in Video."));
    choice(kGameFrameRate, i18n::tr("Frame rate"),
           i18n::tr("30–120 FPS. Custom adjusts one frame at a time."));
    ui::FormRow &custom = game_form_.add_slider(kGameCustomFps, i18n::tr("Custom frame rate"),
                                                60.0f, 30.0f, 120.0f, 1.0f);
    custom.unit = " FPS";
    custom.description = i18n::tr("30–120 FPS. Custom adjusts one frame at a time.");
    choice(kGameCodec, i18n::tr("Video codec"),
           i18n::tr("PyroWave needs a compatible host, high bitrate and wired LAN."));
    choice(kGameHdr, "HDR", hdr_description(MOONLIGHT_HDR_OFF));
    choice(kGameChroma, i18n::tr("Chroma sampling"),
           i18n::tr("4:4:4 is available with PyroWave; native codecs use 4:2:0."));
    // One step below the lowest bitrate is the default.
    constexpr float step = static_cast<float>(prosperolight::game_settings::kBitrateMinimum);
    ui::FormRow &bitrate =
        game_form_.add_slider(kGameBitrate, i18n::tr("Bitrate"), 0.0f, 0.0f, step, step);
    bitrate.format = [this](float value)
    {
        const long mbps = std::lround(value);
        return mbps ? std::to_string(mbps) + " Mbps"
                    : default_text(std::to_string(game_default_mbps_) + " Mbps");
    };
    bitrate.description = i18n::tr("Higher is not always better: the decoder sets the limit.");
    choice(kGamePacing, i18n::tr("Frame pacing"),
           i18n::tr("Smooth frame timing; VRR uses fixed refresh if unavailable."));
    choice(kGameMouseMode, i18n::tr("Start in mouse mode"),
           i18n::tr("The controller moves the pointer from the start. Touchpad + Square switches "
                    "back."));
    choice(kGameGyro, i18n::tr("Gyro aiming"),
           i18n::tr("Aim by turning the controller. Once set here, a change in the stream menu is "
                    "kept for this game."));
    game_form_.add_action(kGameReset, i18n::tr("Reset game settings")).description =
        i18n::tr("Every setting of this game goes back to Use default.");
}

void View::sync_selected_stream()
{
    std::string error;
    if (!model_.ResolveStreamOptions(selected_stream_, error))
        selected_stream_ = moonlight::saved_stream_options(model_.config());
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    // A game can override global SDR. Explain the effective choice on its
    // card without locking the PC setting for other games.
    framegen_notice_.clear();
    if (selected_stream_.hdr_enabled != MOONLIGHT_HDR_OFF &&
        needs_eight_bit(
            prosperolight::host_preferences(model_.selected_host(), false).frame_generation))
    {
        const auto *source =
            model_.GameSettings().hdr ? i18n::tr("Game settings") : i18n::tr("Stream quality");
        framegen_notice_ = std::string(source) + " · " + framegen_depth_notice();
    }
#endif
}

void View::open_game_page(ui::Feedback &feedback)
{
    if (model_.selected_app() >= model_.backend().app_count)
        return;
    game_page_ = true;
    game_page_name_ = model_.backend().apps[model_.selected_app()].name;
    const auto fps = model_.GameSettings().fps;
    game_custom_fps_ = fps && position(kGameRates, *fps) < 0;
    sync_game_page();
    game_form_.set_focus(0);
    screen_age_ = 0.0f;
    feedback.play(audio::Cue::select);
}

void View::close_game_page()
{
    if (!game_page_)
        return;
    game_page_ = false;
    reset_dialog_.dismiss();
    screen_age_ = 0.0f;
}

void View::sync_game_page()
{
    const GameSettings own = model_.GameSettings();
    // What the game would stream with if it left this value to the PC and the global settings.
    const auto without = [&](std::optional<unsigned> GameSettings::*value)
    {
        GameSettings rest = own;
        (rest.*value).reset();
        return model_.StreamOptionsWith(rest);
    };
    const auto choose =
        [this](int id, const std::string &standard, std::vector<std::string> options, int index)
    {
        options.insert(options.begin(), default_text(standard));
        ui::ChoicePicker &choice = game_form_.row(id)->choice;
        if (choice.options() != options)
            choice.set_options(std::move(options));
        game_form_.set_choice(id, index);
    };
    const auto picked = [](const std::optional<unsigned> &value)
    { return value ? static_cast<int>(*value) + 1 : 0; };
    const std::vector<std::string> on_off{i18n::tr("Off"), i18n::tr("On")};

    const std::vector<std::string> sizes{"720p", "1080p", "1440p", i18n::tr("4K")};
    const int size =
        position(kGameResolutions, without(&GameSettings::resolution).stream_resolution);
    choose(kGameResolution, sizes[static_cast<std::size_t>(std::max(size, 0))], sizes,
           own.resolution ? position(kGameResolutions, *own.resolution) + 1 : 0);

    if (!own.fps)
        game_custom_fps_ = false;
    else if (position(kGameRates, *own.fps) < 0)
        game_custom_fps_ = true;
    choose(kGameFrameRate, std::to_string(without(&GameSettings::fps).stream_fps) + " FPS",
           {"30 FPS", "60 FPS", "90 FPS", "120 FPS", i18n::tr("Custom")},
           !own.fps           ? 0
           : game_custom_fps_ ? kGameCustomRate
                              : position(kGameRates, *own.fps) + 1);
    game_form_.set_visible(kGameCustomFps, game_custom_fps_);
    game_form_.set_slider(kGameCustomFps, static_cast<float>(own.fps.value_or(60)));

    const std::vector<std::string> codecs{"H.264", "HEVC", "PyroWave"};
    choose(kGameCodec, codecs[std::min(without(&GameSettings::codec).video_codec, 2u)], codecs,
           picked(own.codec));
    const std::vector<std::string> hdr_modes{i18n::tr("Off"), i18n::tr("10-bit SDR"),
                                             i18n::tr("On")};
    choose(kGameHdr,
           hdr_modes[static_cast<std::size_t>(
               hdr_choice_index(without(&GameSettings::hdr).hdr_enabled))],
           hdr_modes, own.hdr ? hdr_choice_index(*own.hdr) + 1 : 0);

    const moonlight_stream_options_t final_options = model_.StreamOptionsWith(own);
    game_form_.row(kGameHdr)->description = hdr_description(final_options.hdr_enabled);
    const std::vector<std::string> samplings{"4:2:0", "4:4:4"};
    choose(
        kGameChroma,
        samplings[without(&GameSettings::chroma).chroma_sampling == MOONLIGHT_CHROMA_444 ? 1 : 0],
        samplings, picked(own.chroma));
    game_form_.set_disabled(kGameChroma,
                            final_options.video_codec != MOONLIGHT_VIDEO_CODEC_PYROWAVE);

    game_default_mbps_ = without(&GameSettings::bitrate_mbps).bitrate_kbps / 1000u;
    game_form_.row(kGameBitrate)->maximum = static_cast<float>(
        std::max(prosperolight::game_settings::bitrate_max(final_options.video_codec),
                 own.bitrate_mbps.value_or(0)));
    game_form_.set_slider(kGameBitrate, static_cast<float>(own.bitrate_mbps.value_or(0)));

    const std::vector<std::string> pacings{i18n::tr("Unpaced"), i18n::tr("Paced"),
                                           i18n::tr("Paced+VRR")};
    choose(kGamePacing, pacings[std::min(moonlight::presentation_mode(), 2u)], pacings,
           picked(own.pacing));
    choose(kGameMouseMode, on_off[0], on_off, picked(own.mouse_mode));
    const std::vector<std::string> gyros{i18n::tr("Off"), i18n::tr("While L2 is held"),
                                         i18n::tr("Always")};
    choose(kGameGyro, gyros[prosperolight::game_settings::saved_gyro_mode()], gyros,
           picked(own.gyro_mode));
    game_form_.set_disabled(kGameReset, own.blank());
}

void View::apply_game_setting(int id)
{
    using namespace prosperolight::game_settings;
    const GameSettings before = model_.GameSettings();
    GameSettings own = before;
    const auto pick = [&](std::optional<unsigned> GameSettings::*value)
    {
        const int index = game_form_.choice_index(id);
        if (index > 0)
            own.*value = static_cast<unsigned>(index - 1);
        else
            (own.*value).reset();
    };
    std::optional<unsigned> GameSettings::*changed = nullptr;
    switch (id)
    {
    case kGameResolution:
        pick(&GameSettings::resolution);
        if (own.resolution)
            own.resolution = kGameResolutions[std::min(*own.resolution, 3u)];
        break;
    case kGameFrameRate:
    {
        const int index = game_form_.choice_index(id);
        game_custom_fps_ = index == kGameCustomRate;
        if (game_custom_fps_)
            own.fps = model_.StreamOptionsWith(before).stream_fps;
        else if (index > 0)
            own.fps = kGameRates[index - 1];
        else
            own.fps.reset();
        break;
    }
    case kGameCustomFps:
        own.fps = static_cast<unsigned>(
            std::lround(std::clamp(game_form_.slider_value(id), 30.0f, 120.0f)));
        break;
    case kGameCodec:
        pick(changed = &GameSettings::codec);
        break;
    case kGameHdr:
        pick(changed = &GameSettings::hdr);
        if (own.hdr)
            own.hdr = kHdrChoices[std::min(*own.hdr, 2u)];
        break;
    case kGameChroma:
        pick(&GameSettings::chroma);
        break;
    case kGameBitrate:
    {
        const unsigned mbps = static_cast<unsigned>(std::lround(game_form_.slider_value(id)));
        if (mbps < kBitrateMinimum)
            own.bitrate_mbps.reset();
        else if (before.bitrate_mbps)
            own.bitrate_mbps = mbps;
        else // The first step away from the default starts at its value, not at the lowest.
            own.bitrate_mbps =
                std::max(kBitrateMinimum, game_default_mbps_ / kBitrateMinimum * kBitrateMinimum);
        break;
    }
    case kGamePacing:
        pick(&GameSettings::pacing);
        break;
    case kGameMouseMode:
        pick(&GameSettings::mouse_mode);
        break;
    case kGameGyro:
        pick(&GameSettings::gyro_mode);
        break;
    default:
        return;
    }
    const Correction correction =
        changed ? correct(before, own, changed, moonlight::saved_stream_options(model_.config()))
                : Correction::none;
    if (own == before || model_.SetGameSettings(own))
    {
        if (correction == Correction::hdr_off)
            toast_hdr_off(model_.StreamOptionsWith(before).hdr_enabled);
        else if (correction == Correction::hevc)
            toast_hevc_selected(own.hdr.value_or(MOONLIGHT_HDR_ON));
    }
    sync_game_page();
    sync_selected_stream();
}

void View::reset_game_settings()
{
    (void)model_.SetGameSettings({});
    sync_game_page();
    sync_selected_stream();
}

void View::update_game_page(const InputFrame &input, ui::Feedback &feedback)
{
    if (input.is_pressed(Action::back))
    {
        feedback.play(audio::Cue::back);
        close_game_page();
        return;
    }
    if (model_.session_only() && input.nav != Direction::up && input.nav != Direction::down)
        return;
    const auto event = game_form_.handle(input, feedback);
    if (event == ui::Event::changed)
        apply_game_setting(game_form_.changed_id());
    if (event != ui::Event::activated || game_form_.changed_id() != kGameReset)
        return;
    char question[512];
    std::snprintf(question, sizeof(question), i18n::tr("%s will use the default settings again."),
                  game_page_name_.c_str());
    const char *action = i18n::tr("Reset game settings");
    ui::DialogContent content;
    content.icon = ui::StatusKind::question;
    content.title = action;
    content.body = question;
    content.buttons = {{i18n::tr("Cancel")}, {action, ui::ButtonKind::primary, true}};
    reset_dialog_.open(std::move(content), feedback);
}

namespace
{
void highlight(gfx::DrawList &list, const ui::Theme &t, Rect box, float radius)
{
    list.glow(box, radius, 22.0f, t.primary.with_alpha(0.16f));
    list.bordered_rect(box.inset(-5.0f), radius + 5.0f, t.on_primary, 2.5f, t.text);
    list.gradient_rect_h(box, radius, gfx::mix(t.primary, t.text, 0.26f), t.primary);
}

void chevron(gfx::DrawList &list, float x, float y, Color color, float direction = 1.0f)
{
    list.line(x - 4.0f * direction, y - 8.0f, x + 4.0f * direction, y, 2.6f, color);
    list.line(x + 4.0f * direction, y, x - 4.0f * direction, y + 8.0f, 2.6f, color);
}

void check(gfx::DrawList &list, float x, float y, Color color)
{
    list.ring(x, y, 12.0f, 2.2f, color);
    list.line(x - 5.0f, y, x - 1.5f, y + 4.0f, 2.2f, color);
    list.line(x - 1.5f, y + 4.0f, x + 6.0f, y - 4.0f, 2.2f, color);
}

// The launcher already draws its button glyphs in virtual pixels. Use the
// same primitives for the nine icons so they scale with the rest of the UI.
void icon(gfx::DrawList &list, int topic, float x, float y, Color ink)
{
    const auto line = [&](float a, float b, float c, float d)
    { list.line(x + a, y + b, x + c, y + d, 3.5f, ink); };
    const auto box = [&](float a, float b, float w, float h, float r)
    { list.bordered_rect({x + a, y + b, w, h}, r, ink.with_alpha(0.0f), 3.5f, ink); };
    switch (topic)
    {
    case SettingsMenu::stream:
        box(-23, -18, 46, 33, 6);
        list.triangle({x - 6, y - 9, 15, 14}, ink, 0, 1.5708f);
        line(-6, 20, 6, 20);
        break;
    case SettingsMenu::display:
        box(-23, -18, 46, 35, 6);
        line(-15, 0, -10, 0);
        line(-10, 0, -5, -8);
        line(-5, -8, 3, 7);
        line(3, 7, 8, -2);
        line(8, -2, 15, -2);
        line(-13, 16, -15, 20);
        line(13, 16, 15, 20);
        break;
    case SettingsMenu::picture:
        list.ring(x, y, 15, 3.5f, ink);
        list.arc(x, y, 14, 14, 0, 3.14159f, ink, false);
        for (int i = 0; i < 8; ++i)
        {
            const float angle = static_cast<float>(i) * 0.785398f;
            const float dx = std::cos(angle), dy = std::sin(angle);
            line(dx * 20, dy * 20, dx * 23, dy * 23);
        }
        break;
    case SettingsMenu::audio:
        line(-20, -7, -10, -7);
        line(-20, 7, -10, 7);
        line(-20, -7, -20, 7);
        line(-10, -7, 0, -16);
        line(-10, 7, 0, 16);
        line(0, -16, 0, 16);
        list.arc(x + 1, y, 12, 3.5f, 0.84f, 1.46f, ink);
        list.arc(x + 1, y, 21, 3.5f, 0.84f, 1.46f, ink);
        break;
    case SettingsMenu::controller:
        for (float s : {-1.0f, 1.0f})
        {
            line(0, -14, 12 * s, -14);
            line(12 * s, -14, 18 * s, -9);
            line(18 * s, -9, 23 * s, 11);
            line(23 * s, 11, 20 * s, 16);
            line(20 * s, 16, 16 * s, 15);
            line(16 * s, 15, 8 * s, 7);
            line(8 * s, 7, 0, 7);
        }
        line(-14, -3, -6, -3);
        line(-10, -7, -10, 1);
        list.circle(x + 8, y, 2.2f, ink);
        list.circle(x + 13, y - 5, 2.2f, ink);
        break;
    case SettingsMenu::pc:
        box(-24, -16, 32, 26, 4);
        line(-8, 9, -8, 17);
        line(-15, 17, -1, 17);
        box(11, -21, 14, 40, 4);
        list.circle(x + 18, y + 12, 2.0f, ink);
        line(17, -13, 19, -13);
        break;
    case SettingsMenu::decoder:
        box(-17, -17, 34, 34, 6);
        box(-9, -9, 18, 18, 4);
        for (float p : {-8.0f, 0.0f, 8.0f})
            for (float s : {-1.0f, 1.0f})
            {
                line(p, 16 * s, p, 22 * s);
                line(16 * s, p, 22 * s, p);
            }
        break;
    case SettingsMenu::diagnostics:
        line(-20, -19, -20, 18);
        line(-20, 18, 21, 18);
        line(-11, 6, -11, -4);
        line(-2, 6, -2, -15);
        line(7, 6, 7, -8);
        line(16, 6, 16, -18);
        break;
    case SettingsMenu::general:
        list.ring(x, y, 22, 3.5f, ink);
        box(-10, -22, 20, 44, 10);
        line(-18, -9, 18, -9);
        line(-18, 9, 18, 9);
        break;
    }
}

const char *on_off(bool on)
{
    return on ? i18n::tr("On") : i18n::tr("Off");
}

std::string summary(const ui::Form &form, const SettingsMenu &menu, int tile, bool host)
{
    const auto toggle = [&](int id) { return on_off(form.toggle_value(id)); };
    const auto slider = [&](int id) { return form.slider_text(*form.row(id)); };
    const auto &codec = form.choice_text(kCodec);
    const std::string sep = " · ";
    switch (tile)
    {
    case SettingsMenu::stream:
        return codec + sep + slider(kBitrate) + sep +
               (form.choice_index(kHdr) == 0   ? "SDR"
                : form.choice_index(kHdr) == 1 ? i18n::tr("10-bit SDR")
                                               : "HDR");
    case SettingsMenu::display:
    {
        const char *outputs[] = {i18n::tr("Match stream"), "1080p", "1440p", i18n::tr("4K")};
        return outputs[form.choice_index(kOutput)] + sep + form.choice_text(kPacing);
    }
    case SettingsMenu::picture:
    {
#if PROSPEROLIGHT_UPSCALE
        if (!form.row(kUpscale)->disabled && form.choice_index(kUpscale) != 0)
            return "4K" + sep + form.choice_text(kUpscale);
#endif
        const bool custom =
            form.slider_value(kBrightness) != 0 || form.slider_value(kContrast) != 0 ||
            form.slider_value(kSaturation) != 0 || form.slider_value(kTemperature) != 0;
        return (custom ? i18n::tr("Custom") : i18n::tr("Standard")) + sep + "SDR";
    }
    case SettingsMenu::audio:
        return form.choice_text(kAudio) + sep + i18n::tr("Menu sounds") + " " + toggle(kUiSound);
    case SettingsMenu::controller:
        return std::string(i18n::tr("Speaker")) + " " + slider(kSpeakerVolume) + sep +
               i18n::tr("Battery") + " " +
               (form.row(kBatteryToPc)->disabled ? i18n::tr("Unknown") : toggle(kBatteryToPc));
    case SettingsMenu::pc:
        return host ? form.row(kHostIdentity)->text + sep + form.choice_text(kHostNetworkMode)
                    : i18n::tr("Select a PC first");
    case SettingsMenu::decoder:
        if (form.row(kPipeline) && form.row(kPipeline)->disabled)
            return codec + sep + i18n::tr("H.264 / HEVC only");
        if (form.row(kCores))
            return form.choice_text(kPipeline) + sep + std::to_string(form.stepper_value(kCores)) +
                   " " + i18n::tr("CPU cores");
        return form.choice_text(kPipeline);
    case SettingsMenu::diagnostics:
        return std::string(i18n::tr("Statistics")) + " " + toggle(kStatisticsAtStart) + sep +
               i18n::tr("Logs") + " " + toggle(kLogging);
    case SettingsMenu::general:
        if (form.row(kProfiles))
            return form.row(kLanguage)->text + sep + form.choice_text(kProfiles);
        return (menu.saved_language == 0 ? i18n::tr("Auto") + sep : "") + form.row(kLanguage)->text;
    default:
        return {};
    }
}
} // namespace

void View::draw_settings_grid(ui::Canvas &canvas, ui::Painter &paint) const
{
    auto &list = canvas.list;
    const auto &t = theme_;
    paint.bounded_heading(i18n::tr("Settings"), kLeft, 211.0f, 52.0f, t.text, 784.0f);
    if (!model_.session_only())
    {
        const char *saved = i18n::tr("Changes are saved as you make them");
        const float width = std::min(836.0f, paint.body_width(saved, 25.0f));
        check(list, kLeft + kWidth - width - 30.0f, 192.0f, t.primary);
        paint.bounded_body(saved, kLeft + kWidth, 201.0f, 25.0f, t.text_muted, width,
                           gfx::Align::right);
    }

    for (int i = 0; i < SettingsMenu::count; ++i)
    {
        const auto &page = menu_.pages[i];
        if (page.empty())
            continue;
        const Rect box{kLeft + static_cast<float>(i % 3) * 584.0f,
                       kTop + static_cast<float>(i / 3) * 244.0f, 560.0f, 220.0f};
        const bool focus = i == menu_.tile;
        if (focus)
            highlight(list, t, box, 20.0f);
        else
            paint.panel(box);
        const auto main = focus ? t.on_primary : t.text;
        const auto secondary = focus ? t.on_primary : t.text_muted;
        icon(list, i, box.x + 60.0f, box.y + 54.0f, focus ? t.on_primary : t.primary);
        chevron(list, box.x + box.w - 48.0f, box.y + 54.0f, secondary);
        const float lane = box.w - 72.0f;
        const float size = std::clamp(
            36.0f * lane / std::max(1.0f, paint.label_width(page.title, 36.0f)), 27.0f, 36.0f);
        paint.bounded_label(page.title, box.x + 36.0f, box.y + 145.0f, size, main, lane);
        const auto value = summary(form_, menu_, i, model_.selected_host() != nullptr);
        paint.bounded_body(value, box.x + 36.0f, box.y + 185.0f, 25.0f, secondary, lane);
    }
}

void View::draw_page_title(ui::Canvas &canvas, ui::Painter &paint, const char *parent,
                           const char *title, const std::string &scope, Color scope_color,
                           int glyph) const
{
    auto &list = canvas.list;
    const auto &t = theme_;
    const float prefix = std::min(342.0f, paint.heading_width(parent, 38.0f));
    paint.bounded_heading(parent, kLeft, 205.0f, 38.0f, t.text_muted, prefix);
    const float x = kLeft + prefix + 32.0f;
    list.line(x, 182.0f, x + 10.0f, 192.0f, 3.0f, t.text_muted);
    list.line(x + 10.0f, 192.0f, x, 202.0f, 3.0f, t.text_muted);
    const float scope_width = std::min(448.0f, paint.label_width(scope, 25.0f));
    const float available = (kLeft + kWidth) - scope_width - x - 112.0f;
    const float title_size = std::clamp(
        52.0f * available / std::max(1.0f, paint.heading_width(title, 52.0f)), 36.0f, 52.0f);
    paint.bounded_heading(title, x + 42.0f, 192.0f + title_size * 0.37f, title_size, t.text,
                          available);
    const float glyph_x = kLeft + kWidth - scope_width - 32.0f;
    list.push_transform(0.60f, glyph_x, 192.0f, 0, 0);
    icon(list, glyph, glyph_x, 192.0f, t.primary);
    list.pop_transform();
    paint.bounded_label(scope, kLeft + kWidth, 201.0f, 25.0f, scope_color, scope_width,
                        gfx::Align::right);
}

void View::draw_topic_title(ui::Canvas &canvas, ui::Painter &paint) const
{
    const bool per_pc = menu_.tile == SettingsMenu::pc || form_.focus_id() == kFrameGeneration;
    const bool language = menu_.language_picker;
    const bool local = menu_.tile == SettingsMenu::general ||
                       menu_.tile == SettingsMenu::controller ||
                       menu_.tile == SettingsMenu::audio || menu_.tile == SettingsMenu::diagnostics;
    const std::string scope = per_pc     ? form_.row(kHostIdentity)->text
                              : language ? form_.row(kLanguage)->text
                              : local    ? i18n::tr("This PS5")
                                         : i18n::tr("All PCs");
    draw_page_title(canvas, paint, i18n::tr("Settings"),
                    language ? i18n::tr("Language") : menu_.pages[menu_.tile].title, scope,
                    per_pc ? theme_.primary : theme_.text_muted,
                    language ? SettingsMenu::general
                    : local  ? SettingsMenu::controller
                             : SettingsMenu::pc);
}

void View::draw_settings_rows(ui::Canvas &canvas, ui::Painter &paint) const
{
    auto &list = canvas.list;
    const auto &t = theme_;
    if (menu_.tile == SettingsMenu::pc && !model_.selected_host())
    {
        const Rect panel{kLeft, kTop, kWidth, kHeight};
        paint.panel(panel);
        icon(list, SettingsMenu::pc, panel.cx(), panel.cy() - 126.0f, t.primary);
        paint.bounded_heading(i18n::tr("Select a PC first"), panel.cx(), panel.cy() - 28.0f, 40.0f,
                              t.text, 1000.0f, gfx::Align::center);
        highlight(list, t, {panel.cx() - 252.0f, panel.cy() + 28.0f, 504.0f, 80.0f}, 12.0f);
        paint.bounded_label(i18n::tr("Go to PCs"), panel.cx(), panel.cy() + 78.0f, 28.0f,
                            t.on_primary, 460.0f, gfx::Align::center);
        return;
    }

    const auto &page = menu_.pages[menu_.tile];
    draw_form_rows(canvas, paint, form_, page.first, page.end, menu_.tile != SettingsMenu::decoder,
                   menu_.tile == SettingsMenu::general);
}

void View::draw_form_rows(ui::Canvas &canvas, ui::Painter &paint, const ui::Form &form, int first,
                          int end, bool explain_pairs, bool plain_actions) const
{
    auto &list = canvas.list;
    const auto &t = theme_;
    int count = 0;
    for (int i = first; i < end; ++i)
        if (form.row_at(i).visible)
            ++count;
    const bool explain = count == 2 && explain_pairs;
    const float pitch =
        explain ? 246.0f
                : std::min(92.0f, (kHeight + 10.0f) / static_cast<float>(std::max(1, count)));
    float y = kTop;
    for (int i = first; i < end; ++i)
    {
        const auto &row = form.row_at(i);
        if (!row.visible)
            continue;
        const bool focus = i == form.focus();
        const bool locked = row.disabled || model_.session_only();
        const Rect box{kLeft, y, form.bounds().w, explain ? 106.0f : pitch - 10.0f};
        y += pitch;
        if (focus)
            highlight(list, t, box, 11.0f);
        else
            list.rounded_rect(box, 11.0f, t.text.with_alpha(locked ? 0.038f : 0.078f));
        const Color label = focus ? t.on_primary : locked ? t.text_muted : t.text;
        const Color ink = focus ? t.on_primary : locked ? t.text_muted : t.primary;
        if (explain)
            ui::paragraph(list, canvas.fonts.regular, row.description, box.x + 26.0f,
                          box.y + 155.0f, 24.0f, box.w - 52.0f, 34.0f, t.text_muted, 3);
        const float right = box.x + box.w - 36.0f;
        const float cy = box.cy();
        const float left = box.x + 26.0f;
        if (row.kind == ui::FormRowKind::action)
        {
            paint.bounded_label(row.label, left, cy + 10.0f, 27.0f,
                                focus || plain_actions ? label : t.warning, box.w - 108.0f);
            if (!locked)
                ui::draw_button(list, canvas.fonts, glyphs(paint), ui::Button::cross,
                                right + 18.0f - ui::button_width(ui::Button::cross, 32.0f), cy,
                                32.0f);
            continue;
        }

        std::string value;
        bool less = true, more = true;
        const bool slider = row.kind == ui::FormRowKind::slider;
        if (slider)
        {
            value = form.slider_text(row);
            less = row.value > row.minimum;
            more = row.value < row.maximum;
        }
        else if (row.kind == ui::FormRowKind::toggle)
        {
            value = on_off(row.on);
            less = row.on;
            more = !row.on;
        }
        else if (row.kind == ui::FormRowKind::stepper)
        {
            value = std::to_string(row.stepper.value());
            less = row.stepper.value() > row.stepper.minimum();
            more = row.stepper.value() < row.stepper.maximum();
        }
        else
            value = form.choice_text(row.id);
        if (row.disabled && (row.id == kChroma || row.id == kGameChroma))
            value = "4:2:0 · " + std::string(i18n::tr("4:4:4 requires PyroWave"));
        else if (row.disabled && (row.id == kVrrImmediateFlips || row.id == kVrrReflip))
            value = i18n::tr("PyroWave only");

        const float size = locked ? 23.0f : 26.0f;
        const float text_width = std::clamp(paint.label_width(value, size), 108.0f, 392.0f);
        const float track = slider ? 244.0f : 0.0f;
        const float value_end = right - (locked ? 0.0f : 24.0f);
        const float arrow = value_end - text_width - 24.0f - track;
        const float label_room = arrow - left - 25.0f;
        const float label_size = std::clamp(
            28.0f * label_room / std::max(1.0f, paint.body_width(row.label, 28.0f)), 22.0f, 28.0f);
        paint.bounded_body(row.label, left, cy + label_size * 0.36f, label_size, label, label_room);
        paint.bounded_label(value, value_end - text_width * 0.5f, cy + size * 0.36f, size, ink,
                            text_width, gfx::Align::center);
        if (locked)
        {
            list.arc(arrow, cy - 3.0f, 6.0f, 2.0f, -1.5708f, 3.14159f, ink);
            list.bordered_rect({arrow - 8.0f, cy - 3.0f, 16.0f, 14.0f}, 3.0f, ink.with_alpha(0.0f),
                               2.0f, ink);
            list.circle(arrow, cy + 4.0f, 1.7f, ink);
        }
        else
        {
            chevron(list, arrow, cy, less ? ink : ink.with_alpha(0.32f), -1.0f);
            chevron(list, right, cy, more ? ink : ink.with_alpha(0.32f));
        }
        if (slider)
        {
            const float ratio = (row.value - row.minimum) / (row.maximum - row.minimum);
            const float start = arrow + 28.0f, width = track - 40.0f;
            list.rounded_rect({start, cy - 3.5f, width, 7.0f}, 3.5f, ink.with_alpha(0.22f));
            if (ratio > 0.0f)
                list.rounded_rect({start, cy - 3.5f, width * ratio, 7.0f}, 3.5f, ink);
            list.circle(start + width * ratio, cy, 7.5f, ink);
        }
    }
}

void View::draw_language(ui::Canvas &canvas, ui::Painter &paint) const
{
    const auto &t = theme_;
    auto &list = canvas.list;
    constexpr int rows = (kLanguageCount + kLanguageColumns - 1) / kLanguageColumns;
    constexpr float dx = (kWidth + 16.0f) / kLanguageColumns;
    constexpr float dy = (kHeight + 10.0f) / rows;
    for (int i = 0; i < kLanguageCount; ++i)
    {
        const Rect box{kLeft + static_cast<float>(i % kLanguageColumns) * dx,
                       kTop + static_cast<float>(i / kLanguageColumns) * dy, dx - 16.0f,
                       dy - 10.0f};
        const bool focus = i == menu_.language_cursor;
        const bool saved = i == menu_.saved_language;
        if (focus)
            highlight(list, t, box, 12.0f);
        else
            list.bordered_rect(box, 12.0f, t.text.with_alpha(0.075f), saved ? 2.0f : 0.0f,
                               t.primary);
        const char *name =
            i ? i18n::tr(i18n::languages[i - 1].name) : i18n::tr("Automatic (console language)");
        const float lane = box.w - 76.0f;
        const float size =
            std::clamp(27.0f * lane / std::max(1.0f, paint.body_width(name, 27.0f)), 21.0f, 27.0f);
        paint.bounded_body(name, box.x + 24.0f, box.cy() + size * 0.36f, size,
                           focus ? t.on_primary : t.text, lane);
        if (saved)
            check(list, box.x + box.w - 34.0f, box.cy(), focus ? t.on_primary : t.primary);
    }
}

void View::draw_settings_help(ui::Canvas &canvas, ui::Painter &paint, const Rect &inside) const
{
    auto &list = canvas.list;
    const auto &t = theme_;
    const float left = inside.x, top = inside.y, width = inside.w, right = left + width;
    const auto caption = [&](const char *label)
    { paint.bounded_label(ui::upper(label), left, top + 20.0f, 21.0f, t.primary, width); };
    const auto heading = [&](const std::string &title)
    { paint.bounded_heading(title, left, top + 75.0f, 34.0f, t.text, width); };
    const auto fact = [&](int id, float offset, const std::string &value)
    {
        const auto &name = form_.row(id)->label;
        const float lane = std::min(0.55f * width, paint.label_width(value, 24.0f));
        paint.bounded_body(name, left, top + offset, 24.0f, t.text_muted, width - lane - 24.0f);
        paint.bounded_label(value, right, top + offset, 24.0f, t.text, lane, gfx::Align::right);
    };
    const auto note = [&](float offset, std::string_view value, int lines = 4)
    {
        ui::paragraph(list, canvas.fonts.regular, value, left, top + offset, 23.0f, width, 32.0f,
                      t.text_muted, lines);
    };
    const auto shortcut = [&](float offset, ui::Button second, const char *label)
    {
        const auto style = glyphs(paint);
        const float cy = top + offset;
        const bool key_names = ui::key_names();
        const char *const keys = !key_names                      ? nullptr
                                 : second == ui::Button::options ? "Ctrl+Alt+Shift+O"
                                 : second == ui::Button::l1      ? "Ctrl+Alt+Shift+Q"
                                 : second == ui::Button::r1      ? "Ctrl+Alt+Shift+S"
                                                                 : nullptr;
        if (keys)
        {
            ui::draw_key(list, canvas.fonts, style, keys, left, cy, 32.0f);
            paint.bounded_body(label, right, cy + 8.0f, 24.0f, t.text,
                               width - ui::key_width(keys, 32.0f) - 24.0f, gfx::Align::right);
            return;
        }
        // The others only a controller has, so they show its buttons.
        ui::set_key_names(false);
        ui::draw_button(list, canvas.fonts, style, ui::Button::touchpad, left, cy, 32.0f);
        const float x = left + ui::button_width(ui::Button::touchpad, 32.0f) + 12.0f;
        paint.body("+", x, cy + 8.0f, 24.0f, t.text_muted);
        ui::draw_button(list, canvas.fonts, style, second, x + 28.0f, cy, 32.0f);
        ui::set_key_names(key_names);
        paint.bounded_body(label, right, cy + 8.0f, 24.0f, t.text, width - 190.0f,
                           gfx::Align::right);
    };
    const auto divider = [&](float offset)
    { list.line(left, top + offset, right, top + offset, 1.0f, t.text_muted.with_alpha(0.36f)); };

    switch (menu_.tile)
    {
    case SettingsMenu::general:
        if (form_.row(kProfiles))
        {
            caption(i18n::tr("Profiles"));
            heading(user_name_);
            fact(kLanguage, 150.0f, form_.row(kLanguage)->text);
            fact(kConsoleName, 210.0f, model_.console_name());
            fact(kProfiles, 270.0f, form_.choice_text(kProfiles));
            if (form_.row(kClientIdentity))
                fact(kClientIdentity, 330.0f, form_.choice_text(kClientIdentity));
            break;
        }
        caption(i18n::tr("Language"));
        heading(form_.row(kLanguage)->text);
        if (!menu_.saved_language)
            note(128.0f, i18n::tr("Automatic (console language)"));
        divider(230.0f);
        paint.bounded_label(ui::upper(i18n::tr("Console name")), left, top + 300.0f, 21.0f,
                            t.primary, width);
        paint.bounded_body(model_.console_name(), left, top + 355.0f, 28.0f, t.text, width);
        return;
    case SettingsMenu::display:
    {
        if (form_.focus_id() == kFrameGeneration)
        {
            const auto &row = *form_.row(kFrameGeneration);
            const auto selected = menu_.frame_indices[row.choice.index()];
            caption(row.label.c_str());
            for (size_t i = 0; i < std::size(frame_choices); ++i)
            {
                const bool locked = row.disabled || !menu_.frame_enabled[i];
                const auto ink = locked          ? t.text_muted.with_alpha(0.65f)
                                 : i == selected ? t.primary
                                                 : t.text;
                constexpr float size = 24.0f;
                const float cy = top + 53.0f + 32.0f * float(i);
                if (i == selected)
                    list.line(left, cy - 9.0f, left, cy + 9.0f, 4.0f, ink);
                paint.bounded_label(i18n::tr(frame_choices[i].label), left + 18.0f,
                                    cy + size * 0.36f, size, ink, width - 18.0f);
            }
            note(324.0f, i18n::tr(frame_choices[selected].help), 3);
            break;
        }
        caption(i18n::tr("TV output"));
        heading(tv_output_);
        fact(kResolution, 135.0f, profile_.label);
        fact(kPacing, 188.0f, form_.choice_text(kPacing));
        fact(kVsync, 241.0f, on_off(form_.toggle_value(kVsync)));
        note(296.0f, form_.row(kPacing)->description);
        break;
    }
    case SettingsMenu::picture: // The SDR rows show the test pattern instead.
    {
#if PROSPEROLIGHT_UPSCALE
        if (form_.focus_id() >= kUpscale && form_.focus_id() <= kSplitPreview)
        {
            const auto &method = *form_.row(kUpscale);
            caption(i18n::tr("Next stream"));
            heading(method.disabled ? i18n::tr("Off") : form_.choice_text(kUpscale));
            if (form_.focus_id() != kUpscale || !method.disabled)
                note(124.f, method.description, 3);
            if (!form_.row(kSharpness)->disabled)
            {
                fact(kSharpness, 212.f, std::to_string(int(form_.slider_value(kSharpness))));
                fact(kDeband, 258.f, on_off(form_.toggle_value(kDeband)));
                fact(kSplitPreview, 304.f, on_off(form_.toggle_value(kSplitPreview)));
                if (form_.focus_id() != kSplitPreview && form_.toggle_value(kSplitPreview))
                    note(354.f, form_.row(kSplitPreview)->description, 3);
            }
            break;
        }
#endif
        const auto nits = [](float value, int decimals)
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%.*f nits", decimals, double(value));
            return std::string(text);
        };
        const auto measured = [&](float offset, const char *name, const std::string &value)
        {
            const float lane = std::min(0.55f * width, paint.label_width(value, 24.0f));
            paint.bounded_body(name, left, top + offset, 24.0f, t.text_muted, width - lane - 24.0f);
            paint.bounded_label(value, right, top + offset, 24.0f, t.text, lane, gfx::Align::right);
        };
        caption(i18n::tr("PS5 HDR calibration"));
        heading(hdr_display_.known() ? nits(hdr_display_.peak, 0) : i18n::tr("Unknown"));
        if (hdr_display_.known())
        {
            measured(135.0f, i18n::tr("Full screen"), nits(hdr_display_.full_screen, 0));
            measured(188.0f, i18n::tr("Black level"), nits(hdr_display_.black, 3));
        }
        break;
    }
    case SettingsMenu::audio:
    {
        caption(i18n::tr("Speaker layout"));
        heading(form_.choice_text(kAudio));
        const auto channel = [&](float x, float y, const char *name)
        {
            list.rounded_rect({inside.cx() + x - 34.0f, top + y - 29.0f, 68.0f, 58.0f}, 12.0f,
                              t.primary.with_alpha(0.12f));
            paint.label(name, inside.cx() + x, top + y + 8.0f, 22.0f, t.primary,
                        gfx::Align::center);
        };
        channel(-220.0f, 150.0f, "L");
        channel(220.0f, 150.0f, "R");
        const int surround = form_.choice_index(kAudio);
        if (surround)
        {
            channel(0.0f, 150.0f, "C");
            channel(104.0f, 150.0f, "LFE");
            channel(-220.0f, 265.0f, "SL");
            channel(220.0f, 265.0f, "SR");
        }
        if (surround == 2)
        {
            channel(-104.0f, 334.0f, "BL");
            channel(104.0f, 334.0f, "BR");
        }
        list.ring(inside.cx(), top + 241.0f, 9.0f, 3.0f, t.text_muted);
        list.arc(inside.cx(), top + 267.0f, 16.0f, 3.0f, -1.5708f, 3.14159f, t.text_muted);
        if (form_.focus_id() == kMicPassthrough || form_.focus_id() == kMicVolume)
            break; // Use the focused row's microphone guidance below the speaker map.
        divider(406.0f);
        paint.bounded_label("Opus · 48 kHz", left, top + 463.0f, 27.0f, t.text, width);
        note(504.0f,
             i18n::tr("Adjust the DualSense speaker in Controller. Mute the PC in PC settings."));
        return;
    }
    case SettingsMenu::controller:
        caption(i18n::tr("During a stream"));
        heading(i18n::tr("Shortcuts"));
        shortcut(128.0f, ui::Button::options, i18n::tr("Stream menu"));
        shortcut(196.0f, ui::Button::l1, i18n::tr("Leave stream"));
        shortcut(264.0f, ui::Button::r1, i18n::tr("Statistics"));
        shortcut(332.0f, ui::Button::square, i18n::tr("Mouse mode"));
        shortcut(400.0f, ui::Button::triangle, i18n::tr("Keyboard"));
        shortcut(468.0f, ui::Button::left_stick, i18n::tr("Host Back"));
        shortcut(536.0f, ui::Button::right_stick, i18n::tr("Host Guide"));
        return;
    case SettingsMenu::pc:
        caption(i18n::tr("Selected PC"));
        heading(form_.row(kHostIdentity)->text);
        note(120.0f, i18n::tr("These settings apply only to this PC."), 2);
        fact(kHostNetworkMode, 216.0f, form_.choice_text(kHostNetworkMode));
        fact(kHostExtensions, 271.0f, form_.choice_text(kHostExtensions));
        fact(kHostQuit, 326.0f, on_off(form_.toggle_value(kHostQuit)));
        break;
    case SettingsMenu::decoder:
    {
        const bool native = !form_.row(kPipeline) || !form_.row(kPipeline)->disabled;
        caption(i18n::tr("Video codec"));
        heading(form_.choice_text(kCodec));
        if (!native)
            note(116.0f, i18n::tr("Choose H.264 or HEVC in Stream quality to use these controls."));
        else
        {
            if (form_.row(kPipeline))
                fact(kPipeline, 143.0f, form_.choice_text(kPipeline));
            if (form_.row(kCores))
                fact(kCores, 200.0f, std::to_string(form_.stepper_value(kCores)));
            fact(kFrameRate, 257.0f, std::to_string(model_.config().stream_fps) + " FPS");
        }
        break;
    }
    case SettingsMenu::diagnostics:
        caption(i18n::tr("During a stream"));
        heading(i18n::tr("Performance statistics"));
        shortcut(146.0f, ui::Button::r1, i18n::tr("Statistics"));
        shortcut(218.0f, ui::Button::options, i18n::tr("Stream menu"));
        if (form_.focus_id() == kStatisticsGraphs || form_.focus_id() == kGraphWindow)
        {
            divider(353.0f);
            fact(kStatisticsGraphs, 416.0f, on_off(form_.toggle_value(kStatisticsGraphs)));
            fact(kGraphWindow, 474.0f, form_.choice_text(kGraphWindow));
            return;
        }
        divider(353.0f);
        paint.bounded_label(i18n::tr("Logs"), left, top + 416.0f, 27.0f, t.primary, width);
        paint.bounded_body(storage_.logs, left, top + 474.0f, 25.0f, t.text, width);
        note(524.0f,
             i18n::tr("Review logs before sharing. They may include PC addresses and app names."));
        return;
    }

    const auto &row = form_.row_at(form_.focus());
    divider(414.0f);
    paint.bounded_label(row.label, left, top + 465.0f, 27.0f, t.text, width);
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    if (row.id == kHdr && model_.config().hdr_enabled != MOONLIGHT_HDR_OFF)
    {
        float y = top + 512.0f;
        if (model_.config().hdr_enabled == MOONLIGHT_HDR_ON)
            y = ui::paragraph(list, canvas.fonts.regular, form_.help_text(), left, y, 22.0f, width,
                              28.0f, t.text, 3) +
                6.0f;
        ui::paragraph(list, canvas.fonts.regular, framegen_depth_notice(), left, y, 21.0f, width,
                      28.0f, t.warning, 2);
        return;
    }
#endif
    note(512.0f, form_.help_text(), 4);
}

} // namespace launcher
