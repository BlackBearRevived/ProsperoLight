/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ipv6_text.h"
#include "i18n.hpp"
#include "keyboard_control.hpp"
#include "launcher/launcher_view.hpp"

#include "host_quit_preferences.hpp"
#include "client_preferences.hpp"
#include "console_name.h"
#include "host_commands.hpp"
#include "host_preferences.hpp"
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "pyrowave_probe.hpp"
#include "lsfg_install.hpp"
#endif
#include "lan_http_report.hpp"
#include "presentation_preferences.hpp"
#include "speaker_preferences.hpp"
#include "battery_preferences.hpp"
#include "mic_preferences.hpp"
#include "one_time_pin.h"
#include "stream_profile.hpp"
#include "stream_selection.hpp"
#include "ui/widgets.hpp"
#include "ui/flow_layout.hpp"
#include "ui_sound_preferences.hpp"
#include "hdr_tone_mapping.hpp"
#include "video_calibration.hpp"
#include "upscale_preferences.hpp"
#include "user_profiles.hpp"

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace launcher
{

namespace
{

using namespace hui;
using gfx::Color;
using gfx::Rect;

constexpr float kMargin = 96.0f;
constexpr float kRight = gfx::kVirtualWidth - kMargin;
constexpr float kContentTop = 262.0f;
constexpr Rect kHostPanel{816.0f, kContentTop, kRight - 816.0f, 544.0f};
constexpr Rect kProfilePanel{1168.0f, kContentTop, kRight - 1168.0f, 708.0f};
constexpr Rect kCreditsPanel{kMargin, kContentTop, 852.0f, 708.0f};
constexpr Rect kStartPanel{kMargin + 876.0f, kContentTop, 852.0f, 708.0f};
constexpr int kScreens = 4;
// Posters kept as textures (about 1.2 MB each): ten rows around the selection.
// A large library frees the ones farthest away and fetches them again on return.
constexpr std::size_t kPostersKept = 70;
constexpr Rect kPairPanel{960.0f - 440.0f, 205.0f, 880.0f, 650.0f};
// With a one-time PIN there are no digits or countdown to show.
constexpr Rect kOneTimePairPanel{960.0f - 440.0f, 390.0f, 880.0f, 280.0f};
constexpr Rect kUpdatePanel{960.0f - 440.0f, 230.0f, 880.0f, 600.0f};
constexpr Rect kNotesPanel{960.0f - 560.0f, 120.0f, 1120.0f, 840.0f};
constexpr int kColumns = 7;
// The stream opens the television's output for itself, often in another mode:
// the launcher fades to black first, and the stream shows the connecting
// screen once, from an empty bar.
constexpr float kLaunchFadeSeconds = 0.3f;
constexpr float kLaunchSeconds = 0.6f;
constexpr Rect kConnectBar{kMargin, 974.0f, kRight - kMargin, 10.0f};

// Measured on the console for 4K HEVC: smooth up to / freezes above, in Mbps.
struct BitrateLimit
{
    float smooth;
    float freezes;
};

BitrateLimit limit_for(unsigned fps)
{
    if (fps >= MOONLIGHT_STREAM_FPS_120)
        return {80.0f, 100.0f};
    if (fps >= MOONLIGHT_STREAM_FPS_90)
        return {115.0f, 145.0f};
    return {115.0f, 190.0f};
}

// "+10", "0", "-10": calibration steps are offsets from the standard picture.
std::string signed_steps(float value)
{
    const long steps = std::lround(value);
    char text[16];
    std::snprintf(text, sizeof(text), steps > 0 ? "+%ld" : "%ld", steps);
    return text;
}

// The settings the calibration sliders show right now, for the live preview.
prosperolight::calibration::Settings calibration_from(const ui::Form &form)
{
    prosperolight::calibration::Settings s;
    s.brightness = static_cast<int>(std::lround(form.slider_value(kBrightness)));
    s.contrast = static_cast<int>(std::lround(form.slider_value(kContrast)));
    s.saturation = static_cast<int>(std::lround(form.slider_value(kSaturation)));
    s.temperature = static_cast<int>(std::lround(form.slider_value(kTemperature)));
    return prosperolight::calibration::clamped(s);
}

// A test pattern drawn through the calibration, as the stream would show it: steps just
// above black (brightness), just below white (contrast), a grey ramp and colour bars
// (saturation, temperature).
void draw_calibration_pattern(gfx::DrawList &list, ui::Painter &paint, const ui::Theme &t,
                              const Rect &inside, const prosperolight::calibration::Settings &s)
{
    const auto transform = prosperolight::calibration::transform(s);
    const auto shade = [&](float r, float g, float b)
    {
        float rgb[3] = {r, g, b};
        prosperolight::calibration::apply(transform, rgb);
        return gfx::Color{rgb[0], rgb[1], rgb[2], 1.0f};
    };
    paint.bounded_label(ui::upper(i18n::tr("Picture calibration")), inside.x, inside.y + 20.0f,
                        21.0f, t.primary, inside.w);
    const float gap = 6.0f, label_size = 19.0f;
    float y = inside.y + 44.0f;
    const auto steps = [&](const char *caption, const float *levels, int count)
    {
        paint.bounded_label(caption, inside.x, y + 16.0f, label_size, t.text_muted, inside.w);
        y += 26.0f;
        const float back = levels[0] < 0.5f ? 0.0f : 1.0f;
        list.rounded_rect({inside.x, y, inside.w, 56.0f}, 6.0f, shade(back, back, back));
        const float w = (inside.w - gap * float(count + 1)) / float(count);
        for (int i = 0; i < count; ++i)
            list.rounded_rect({inside.x + gap + float(i) * (w + gap), y + 8.0f, w, 40.0f}, 4.0f,
                              shade(levels[i], levels[i], levels[i]));
        y += 56.0f + 10.0f;
    };
    static const float kBlacks[] = {0.0f, 0.02f, 0.04f, 0.06f, 0.08f, 0.10f, 0.12f};
    static const float kWhites[] = {0.88f, 0.90f, 0.92f, 0.94f, 0.96f, 0.98f, 1.0f};
    steps(i18n::tr("Brightness: all but the first box just visible"), kBlacks, 7);
    steps(i18n::tr("Contrast: all but the last box just visible"), kWhites, 7);
    paint.bounded_label(i18n::tr("Gray ramp and colors"), inside.x, y + 16.0f, label_size,
                        t.text_muted, inside.w);
    y += 26.0f;
    const float ramp_w = inside.w / 11.0f;
    for (int i = 0; i < 11; ++i)
    {
        const float level = float(i) / 10.0f;
        list.rounded_rect({inside.x + float(i) * ramp_w, y, ramp_w + 0.5f, 40.0f}, 0.0f,
                          shade(level, level, level));
    }
    y += 40.0f + gap;
    static const float kBars[][3] = {
        {0.75f, 0.0f, 0.0f},  {0.0f, 0.75f, 0.0f},  {0.0f, 0.0f, 0.75f},  {0.0f, 0.75f, 0.75f},
        {0.75f, 0.0f, 0.75f}, {0.75f, 0.75f, 0.0f}, {0.87f, 0.67f, 0.55f}};
    const float bar_w = inside.w / 7.0f;
    for (int i = 0; i < 7; ++i)
        list.rounded_rect({inside.x + float(i) * bar_w, y, bar_w + 0.5f, 40.0f}, 0.0f,
                          shade(kBars[i][0], kBars[i][1], kBars[i][2]));
}

// The Output resolution rows, in menu order: Automatic, 1080p, 1440p, 4K.
constexpr std::uint32_t kOutputChoices[] = {
    MOONLIGHT_OUTPUT_RESOLUTION_AUTO, MOONLIGHT_OUTPUT_RESOLUTION_1080P,
    MOONLIGHT_OUTPUT_RESOLUTION_1440P, MOONLIGHT_OUTPUT_RESOLUTION_2160P};

int output_choice_index(std::uint32_t output_resolution)
{
    for (int i = 0; i < 4; ++i)
        if (kOutputChoices[i] == output_resolution)
            return i;
    return 3;
}

// The Resolution rows, in menu order: 720p, 1080p, 1440p, 4K. 720p was added
// last, so its saved value is not its row.
constexpr std::uint32_t kResolutionChoices[] = {
    MOONLIGHT_STREAM_RESOLUTION_720P, MOONLIGHT_STREAM_RESOLUTION_1080P,
    MOONLIGHT_STREAM_RESOLUTION_1440P, MOONLIGHT_STREAM_RESOLUTION_2160P};

int resolution_choice_index(std::uint32_t stream_resolution)
{
    for (int i = 0; i < 4; ++i)
        if (kResolutionChoices[i] == stream_resolution)
            return i;
    return 1;
}

constexpr float kBitrateStep = 10.0f;
constexpr float kBitrateMax = 300.0f;
// PyroWave works in the hundreds of Mbps: the slider reaches further for it.
constexpr float kPyroWaveBitrateMax = 1000.0f;
// Above about 600 Mbps the PC's network adapter is what loses PyroWave packets (#143).
// Shown under Video codec and in the bitrate warning; short enough for two banner lines.
constexpr const char *kPyroWaveAdapterAdvice =
    "Over 600 Mbps: PC adapter Transmit Buffers 2048, Energy Efficient Ethernet off.";

constexpr const char *kBitratePresetHelp =
    "PyroWave: a lower bitrate has less delay. The time is what one frame needs on a gigabit "
    "network.";

// The Bitrate preset row, in menu order. Custom was saved before the others existed.
constexpr unsigned char kPresetChoices[] = {
    moonlight::bitrate_preset::LowLatency, moonlight::bitrate_preset::Balanced,
    moonlight::bitrate_preset::BestQuality, moonlight::bitrate_preset::Custom};

int preset_choice_index(unsigned preset)
{
    for (int i = 0; i < 3; ++i)
        if (kPresetChoices[i] == preset)
            return i;
    return 3;
}

// Each preset with the time a frame of its bitrate takes: "Balanced \xC2\xB7 4.2 ms".
std::vector<std::string> preset_choices(const moonlight_config_t &config)
{
    const moonlight_stream_options_t options = moonlight::saved_stream_options(config);
    std::vector<std::string> choices;
    for (const unsigned char preset : kPresetChoices)
    {
        const char *const name =
            preset == moonlight::bitrate_preset::LowLatency    ? i18n::tr("Low Latency")
            : preset == moonlight::bitrate_preset::Balanced    ? i18n::tr("Balanced")
            : preset == moonlight::bitrate_preset::BestQuality ? i18n::tr("Best quality")
                                                               : i18n::tr("Custom");
        const unsigned mbps = moonlight::bitrate_preset::mbps(preset, options);
        char time[32];
        std::snprintf(time, sizeof(time), " \xC2\xB7 %.1f ms",
                      moonlight::bitrate_preset::wire_ms(mbps ? mbps : config.bitrate_mbps,
                                                         config.stream_fps));
        choices.push_back(std::string(name) + time);
    }
    return choices;
}

ui::Theme theme_by_id(const char *id)
{
    for (const ui::Theme &theme : ui::themes())
    {
        if (std::string_view(theme.id) == id)
            return theme;
    }
    return ui::themes()[0];
}

void format_endpoint(char *output, std::size_t capacity, const moonlight_config_host_t &host)
{
    std::snprintf(output, capacity, "%s%s%s:%u", ipv6_open(host.address), host.address,
                  ipv6_close(host.address), moonlight_config_host_port(&host));
}

const char *resolution_name(unsigned resolution)
{
    return resolution == MOONLIGHT_STREAM_RESOLUTION_2160P   ? "3840 \xC3\x97 2160"
           : resolution == MOONLIGHT_STREAM_RESOLUTION_1440P ? "2560 \xC3\x97 1440"
           : resolution == MOONLIGHT_STREAM_RESOLUTION_720P  ? "1280 \xC3\x97 720"
                                                             : "1920 \xC3\x97 1080";
}

const char *short_codec_name(unsigned codec)
{
    return codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE ? "PyroWave"
           : codec == MOONLIGHT_VIDEO_CODEC_HEVC   ? "HEVC"
                                                   : "H.264";
}

// Of the saved settings, or of one stream's options.
template <typename Settings> const char *codec_name(const Settings &config)
{
    if (config.video_codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE)
        return config.hdr_enabled == MOONLIGHT_HDR_ON      ? "PyroWave HDR"
               : config.hdr_enabled == MOONLIGHT_HDR_SDR10 ? "PyroWave 10-bit SDR"
                                                           : "PyroWave SDR";
    return config.hdr_enabled == MOONLIGHT_HDR_ON             ? "HEVC Main10 HDR"
           : config.hdr_enabled == MOONLIGHT_HDR_SDR10        ? "HEVC Main10 SDR"
           : config.video_codec == MOONLIGHT_VIDEO_CODEC_HEVC ? "HEVC"
                                                              : "H.264";
}

ui::StatusKind toast_kind(NoticeKind kind)
{
    switch (kind)
    {
    case NoticeKind::success:
        return ui::StatusKind::success;
    case NoticeKind::warning:
        return ui::StatusKind::warning;
    case NoticeKind::error:
        return ui::StatusKind::danger;
    default:
        return ui::StatusKind::info;
    }
}

ui::KeyboardKey control_key(ui::KeyKind kind, int span)
{
    ui::KeyboardKey key;
    key.kind = kind;
    key.span = span;
    return key;
}

// The last row of an address layout: switch layouts, erase, done.
std::vector<ui::KeyboardKey> address_controls(int layout_span, int erase_span, int done_span)
{
    return {control_key(ui::KeyKind::layout, layout_span),
            control_key(ui::KeyKind::backspace, erase_span),
            control_key(ui::KeyKind::done, done_span)};
}

// An IP address is typed on the number pad. The letters are for a PC with a
// name, such as a dynamic DNS name for a PC outside the home network. The third
// has an IPv6 address's digits, and brackets for one with a port.
std::vector<ui::KeyboardLayout> address_layouts()
{
    ui::KeyboardLayout digits;
    digits.name = "123";
    digits.columns = 3;
    digits.add_row("123").add_row("456").add_row("789").add_row(".0:");
    digits.add_row(address_controls(1, 1, 1));

    ui::KeyboardLayout letters;
    letters.name = "abc";
    letters.columns = 10;
    letters.add_row("1234567890").add_row("qwertyuiop").add_row("asdfghjkl-").add_row("zxcvbnm.:");
    letters.add_row(address_controls(3, 3, 4));

    ui::KeyboardLayout ipv6;
    ipv6.name = "IPv6";
    ipv6.columns = 5;
    ipv6.add_row("12345").add_row("67890").add_row("abcde").add_row("f:[].");
    ipv6.add_row(address_controls(2, 1, 2));
    return {digits, letters, ipv6};
}

// The keyboard offers only characters the host can receive. Shift changes the
// case of letters, leaving both punctuation keys available.
ui::KeyboardLayout console_name_layout()
{
    ui::KeyboardLayout keys;
    keys.add_row("1234567890").add_row("qwertyuiop").add_row("asdfghjkl-").add_row("zxcvbnm_");
    keys.add_row({control_key(ui::KeyKind::shift, 2), control_key(ui::KeyKind::space, 4),
                  control_key(ui::KeyKind::backspace, 2), control_key(ui::KeyKind::done, 2)});
    return keys;
}

// Apollo's form takes letters and digits only.
ui::KeyboardLayout passphrase_layout()
{
    ui::KeyboardLayout keys;
    keys.add_row("1234567890").add_row("qwertyuiop").add_row("asdfghjkl").add_row("zxcvbnm");
    keys.add_row({control_key(ui::KeyKind::shift, 3), control_key(ui::KeyKind::backspace, 3),
                  control_key(ui::KeyKind::done, 4)});
    return keys;
}

// A search ignores case and accents, so there is no shift.
ui::KeyboardLayout search_layout()
{
    ui::KeyboardLayout keys;
    keys.add_row("1234567890").add_row("qwertyuiop").add_row("asdfghjkl'").add_row("zxcvbnm-:.");
    keys.add_row({control_key(ui::KeyKind::space, 5), control_key(ui::KeyKind::backspace, 2),
                  control_key(ui::KeyKind::done, 3)});
    return keys;
}

void draw_console_name(ui::Painter &paint, const char *name, float x, float y, float width,
                       gfx::Align align)
{
    paint.bounded_label(ui::upper(i18n::tr("Console name")), x, y, 19.0f, paint.theme().text_muted,
                        width, align);
    paint.bounded_body(name, x, y + 34.0f, 23.0f, paint.theme().text, width, align);
}

} // namespace

ui::Theme moonlight_theme()
{
    ui::Theme t = theme_by_id("acrylic");
    t.id = "moonlight";
    t.name = "Moonlight";
    t.family = i18n::tr("Frosted glass");
    t.summary = i18n::tr("ProsperoLight's night blue under frosted panels");
    t.backdrop.colors[0] = Color::rgb(0x030816);
    t.backdrop.colors[1] = Color::rgb(0x0a1a4a);
    t.backdrop.colors[2] = Color::rgb(0x1f5fd0);
    t.backdrop.colors[3] = Color::rgb(0x1fa6b8);
    t.page = Color::rgb(0x081029);
    t.surface = Color::rgb(0x0e1a42, 0.5f);
    t.primary = Color::rgb(0x8fd3ff);
    t.on_primary = Color::rgb(0x03203a);
    t.accent = Color::rgb(0x8fd3ff);
    t.success = Color::rgb(0x5fe0a6);
    t.warning = Color::rgb(0xf6c86b);
    t.danger = Color::rgb(0xff6b7a);
    t.sounds = audio::SoundSet::glass;
    return t;
}

View::View(Model &model, const ui::Fonts &fonts)
    : model_(model), fonts_(fonts), theme_(moonlight_theme())
{
    build();
    restyle();
    sync();
    // With one saved PC the player wants its games, not the list of PCs.
    if (model_.config().host_count == 1)
        show(1, nullptr);
}

void View::set_players(int count)
{
    for (int index = 0; index < ui::StatusBar::kPlayers; ++index)
        status_.set_player(index, index < count);
}

void View::set_storage(const Storage &storage)
{
    storage_ = storage;
    storage_access_ = storage.access;
    files_.set_items({{i18n::tr("Settings"), storage.settings},
                      {i18n::tr("Pairing"), storage.pairing},
                      {i18n::tr("Logs"), storage.logs}});
}

void View::show_stream_error(const char *message)
{
    if (message && message[0])
        pending_error_ = message;
}

void View::set_artwork(int app_id, std::uint32_t texture, float aspect, const Palette &palette)
{
    bool known = false;
    for (Artwork &art : artwork_)
    {
        if (art.app_id == app_id)
        {
            released_.push_back(art.texture);
            art = {app_id, texture, aspect, palette};
            known = true;
        }
    }
    if (!known)
        artwork_.push_back({app_id, texture, aspect, palette});
    // The card gets its picture where it stands: the grid is not rebuilt.
    for (int index = 0; index < static_cast<int>(apps_.items().size()); ++index)
    {
        ui::CardItem &item = apps_.item(index);
        if (item.tag == app_id)
        {
            item.texture = texture;
            item.image_aspect = aspect;
            item.accent = palette.accent;
        }
    }
    apply_ambient(false);
}

// The poster's average colour, a darker tone of it, and its most vivid colour.
Palette View::palette_of(const unsigned char *rgba, int width, int height)
{
    double sum[3] = {0.0, 0.0, 0.0};
    double vivid[3] = {0.0, 0.0, 0.0};
    double vivid_weight = 0.0;
    const int step = std::max(1, std::min(width, height) / 48);
    int count = 0;
    for (int y = 0; y < height; y += step)
    {
        for (int x = 0; x < width; x += step)
        {
            const unsigned char *p = rgba + (static_cast<std::size_t>(y) * width + x) * 4;
            const double r = p[0] / 255.0;
            const double g = p[1] / 255.0;
            const double b = p[2] / 255.0;
            const double high = std::max(r, std::max(g, b));
            const double low = std::min(r, std::min(g, b));
            const double weight = (high - low) * high;
            sum[0] += r;
            sum[1] += g;
            sum[2] += b;
            vivid[0] += r * weight;
            vivid[1] += g * weight;
            vivid[2] += b * weight;
            vivid_weight += weight;
            ++count;
        }
    }
    Palette palette;
    if (count == 0)
        return palette;
    const Color mid{static_cast<float>(sum[0] / count), static_cast<float>(sum[1] / count),
                    static_cast<float>(sum[2] / count), 1.0f};
    palette.mid = mid;
    palette.dark = gfx::mix(mid, Color::rgb(0x000000), 0.6f);
    palette.accent = vivid_weight > 1e-4 ? Color{static_cast<float>(vivid[0] / vivid_weight),
                                                 static_cast<float>(vivid[1] / vivid_weight),
                                                 static_cast<float>(vivid[2] / vivid_weight), 1.0f}
                                         : gfx::mix(mid, Color::rgb(0xffffff), 0.4f);
    return palette;
}

std::vector<std::uint32_t> View::take_released_textures()
{
    std::vector<std::uint32_t> taken;
    taken.swap(released_);
    return taken;
}

const View::Artwork *View::artwork(int app_id) const
{
    for (const Artwork &art : artwork_)
    {
        if (art.app_id == app_id)
            return &art;
    }
    return nullptr;
}

bool View::take_start_stream()
{
    const bool start = start_stream_;
    start_stream_ = false;
    if (start && !launch_target_matches())
    {
        launching_ = false;
        end_forwarded();
        loader_.hide();
        return false;
    }
    return start;
}

// ---- building ----------------------------------------------------------

void View::build()
{
    form_.clear();
    tabs_.set_tabs(
        {{i18n::tr("PCs")}, {i18n::tr("Games")}, {i18n::tr("Settings")}, {i18n::tr("About")}});
    tabs_.style.kind = ui::TabKind::pill;
    tabs_.style.width = ui::TabWidth::fill;
    tabs_.style.on_page = true;
    tabs_.style.height = 52.0f;
    tabs_.style.text_size = 25.0f;
    tabs_.style.padding = 18.0f;
    tabs_.set_bounds({470.0f, 62.0f, 840.0f, 52.0f});
    tabs_.set_active(0, true);
    tabs_.set_focused(false);

    status_.style.panel = false;
    status_.style.show_battery = false;
    status_.style.show_signal = false;
    status_.style.show_clock = false;
    status_.style.padding = 0.0f;
    status_.set_player(0, true);
    status_.set_bounds({kRight - 160.0f, 62.0f, 160.0f, 52.0f});

    profile_.style.align = gfx::Align::right;
    profile_.style.height = 38.0f;
    profile_.style.text_size = 19.0f;
    user_name_ = profiles::user_name();
    // Keep the first UTF-8 code point intact for the account badge.
    std::size_t end = 1;
    while (end < user_name_.size() && (user_name_[end] & 0xc0) == 0x80)
        ++end;
    user_initial_ = user_name_.substr(0, end);
    profile_.set_bounds({kRight - 500.0f, user_name_.empty() ? 69.0f : 50.0f, 320.0f, 38.0f});

    // ---- PCs ----
    hosts_.style.cards = true;
    hosts_.style.row_height = 124.0f;
    hosts_.style.gap = 16.0f;
    hosts_.style.padding = 26.0f;
    hosts_.style.leading_width = 80.0f;
    hosts_.style.title_size = 31.0f;
    hosts_.style.subtitle_size = 22.0f;
    hosts_.style.highlight.kind = ui::HighlightKind::ring;
    hosts_.style.focus_shift = 0.0f;
    hosts_.set_bounds({kMargin, kContentTop, 680.0f, 700.0f});
    hosts_.leading = [this](ui::Canvas &canvas, const Rect &row, const ui::ListItem &, int index,
                            float focus) { draw_host_icon(canvas, row, index, focus); };
    hosts_.trailing = [this](ui::Canvas &canvas, const Rect &row, const ui::ListItem &, int index,
                             float) { draw_host_state(canvas, row, index); };

    host_details_.style.panel = false;
    host_details_.style.row_height = 46.0f;
    host_details_.style.label_size = 21.0f;
    host_details_.style.value_size = 23.0f;
    host_details_.style.padding = 4.0f;
    host_details_.style.label_share = 0.34f;

    open_games_.style.role = ui::ButtonRole::primary;
    open_games_.glyph = ui::Button::cross;
    open_games_.style.justify = ui::ButtonJustify::between;

    host_actions_.set_items({{i18n::tr("Change port")},
                             {i18n::tr("Unpair")},
                             {i18n::tr("PC settings")},
                             {i18n::tr("Check connection")}});
    host_actions_.style.exits.left = true;
    host_actions_.style.exits.right = true;

    remove_.label = i18n::tr("Remove");
    remove_.hint = i18n::tr("Hold");
    remove_.style.variant = ui::HoldVariant::fill;
    remove_.style.role = ui::ButtonRole::secondary;
    remove_.style.size = ui::ButtonSize::medium;

    empty_.title = i18n::tr("No PCs yet");
    empty_.body = i18n::tr("Start Sunshine on a PC on this network and it appears here, "
                           "or add it by its "
                           "address.");
    empty_.action = i18n::tr("Add a PC");
    empty_.style.max_text_width = 620.0f;
    empty_.style.title_size = 36.0f;
    empty_.style.body_size = 24.0f;
    empty_.set_bounds({460.0f, 300.0f, 1000.0f, 440.0f});
    searching_.style.kind = ui::SpinnerKind::arc;
    searching_.set_bounds({kMargin, 992.0f, 34.0f, 34.0f});

    // ---- Games ----
    apps_.style.columns = kColumns;
    apps_.style.gap_x = 26.0f;
    apps_.style.gap_y = 30.0f;
    apps_.style.card.art_aspect = 2.0f / 3.0f;
    apps_.style.card.text = ui::CardText::below;
    apps_.style.card.title_size = 23.0f;
    apps_.style.card.subtitle_size = 0.0f;
    apps_.style.card.glow = true;
    apps_.style.card.badge_size = 15.0f;
    apps_.style.exits.up = true;
    apps_.style.scroll_thumb = false;
    apps_.set_bounds({kMargin - 14.0f, 528.0f, kRight - kMargin + 28.0f, 426.0f});
    apps_.art =
        [this](ui::Canvas &canvas, const Rect &art, float radius, const ui::CardItem &item, float)
    {
        draw_app_art(canvas, art, radius, item);
        const auto marked = [&item](const std::vector<int> &apps)
        { return std::find(apps.begin(), apps.end(), item.tag) != apps.end(); };
        const float cx = art.x + art.w - 26.0f;
        float cy = art.y + 26.0f;
        if (marked(favourites_))
        {
            canvas.list.circle(cx, cy, 18.0f, Color::rgb(0x000000, 0.62f));
            canvas.list.star(cx, cy + 0.5f, 12.0f, Color::rgb(0xffcf5c));
            cy += 42.0f;
        }
        if (marked(tuned_))
        {
            // Two sliders: settings of its own.
            const Color ink = Color::rgb(0xffffff);
            canvas.list.circle(cx, cy, 18.0f, Color::rgb(0x000000, 0.62f));
            for (const float side : {-1.0f, 1.0f})
            {
                canvas.list.line(cx - 9.0f, cy + 5.0f * side, cx + 9.0f, cy + 5.0f * side, 2.2f,
                                 ink);
                canvas.list.circle(cx + 4.0f * side, cy + 5.0f * side, 3.8f, ink);
            }
        }
    };
    app_menu_.style.width = 560.0f;
    app_menu_.style.side = ui::MenuSide::right;
    app_menu_.style.close_on_check = true;

    start_.style.role = ui::ButtonRole::primary;
    start_.glyph = ui::Button::cross;
    start_.style.size = ui::ButtonSize::large;
    start_.set_bounds({kMargin, 374.0f, 330.0f, 72.0f});
    stop_.label = i18n::tr("Stop app");
    stop_.glyph = ui::Button::square;
    stop_.style.role = ui::ButtonRole::secondary;
    stop_.style.size = ui::ButtonSize::large;
    stop_.set_bounds({kMargin + 350.0f, 374.0f, 250.0f, 72.0f});
    shelf_.title = i18n::tr("Apps on this PC");
    shelf_.style.rule = ui::SectionRule::trailing;
    shelf_.style.count_max = INT_MAX;
    shelf_.set_bounds({kMargin, 494.0f, kRight - kMargin, 40.0f});
    no_apps_.style.max_text_width = 640.0f;
    no_apps_.style.title_size = 36.0f;
    no_apps_.style.body_size = 24.0f;
    no_apps_.set_bounds({460.0f, 300.0f, 1000.0f, 440.0f});
    loading_apps_.style.kind = ui::SpinnerKind::arc;
    loading_apps_.set_bounds({930.0f, 500.0f, 60.0f, 60.0f});

    // One backing form keeps every preference addressable, including hidden rows.
    form_
        .add_choice(
            kResolution, i18n::tr("Stream resolution"),
            {"1280 \xC3\x97 720", "1920 \xC3\x97 1080", "2560 \xC3\x97 1440", "3840 \xC3\x97 2160"},
            1)
        .description = i18n::tr("The picture Sunshine encodes. Set the TV output in Video.");
    form_
        .add_choice(kFrameRate, i18n::tr("Frame rate"),
                    {"30 FPS", "60 FPS", "90 FPS", "120 FPS", i18n::tr("Custom")}, 1)
        .description = i18n::tr("30–120 FPS. Custom adjusts one frame at a time.");
    form_.add_slider(kCustomFps, i18n::tr("Custom frame rate"), 60.0f, 30.0f, 120.0f, 1.0f).unit =
        " FPS";
    form_.row(kCustomFps)->description = form_.row(kFrameRate)->description;
    form_.add_choice(kCodec, i18n::tr("Video codec"), {"H.264", "HEVC", "PyroWave"}, 0)
        .description = i18n::tr("PyroWave needs a compatible host, high bitrate and wired LAN.");
    form_
        .add_choice(kBitratePreset, i18n::tr("Bitrate preset"), std::vector<std::string>(4),
                    preset_choice_index(moonlight::bitrate_preset::Custom))
        .description = i18n::tr(kBitratePresetHelp);
    ui::FormRow &bitrate = form_.add_slider(kBitrate, i18n::tr("Bitrate"), 20.0f, kBitrateStep,
                                            kBitrateMax, kBitrateStep);
    bitrate.unit = " Mbps";
    bitrate.description = i18n::tr("Higher is not always better: the decoder sets the limit.");
    form_.add_choice(kHdr, "HDR", {i18n::tr("Off"), i18n::tr("10-bit SDR"), i18n::tr("On")}, 0)
        .description = hdr_description(MOONLIGHT_HDR_OFF);
    form_.add_choice(kChroma, i18n::tr("Chroma sampling"), {"4:2:0", "4:4:4"}, 0).description =
        i18n::tr("4:4:4 is available with PyroWave; native codecs use 4:2:0.");
    form_.add_toggle(kBitrateSuggestions, i18n::tr("Bitrate suggestions"), true).description =
        i18n::tr("Suggests another bitrate after a stream.");
    menu_.finish(SettingsMenu::stream, i18n::tr("Stream quality"), form_);

    form_
        .add_choice(kOutput, i18n::tr("Output resolution"),
                    {i18n::tr("Match stream"), "1920 \xC3\x97 1080", "2560 \xC3\x97 1440",
                     "3840 \xC3\x97 2160"},
                    3)
        .description = i18n::tr("What the console sends to the TV. Pick the TV's own mode (for "
                                "example 1440p for 120 Hz) to avoid scaling twice. Applies from "
                                "the next stream. 4K keeps the standard behavior.");
    form_
        .add_choice(kArea, i18n::tr("Picture size"),
                    {i18n::tr("TV safe"), i18n::tr("Edge to edge")}, 0)
        .description = i18n::tr("TV safe keeps a margin for televisions that crop the picture.");
    form_
        .add_choice(kPacing, i18n::tr("Frame pacing"),
                    {i18n::tr("Unpaced"), i18n::tr("Paced"), i18n::tr("Paced+VRR")}, 0)
        .description = i18n::tr("Smooth frame timing; VRR uses fixed refresh if unavailable.");
    form_.add_toggle(kVsync, i18n::tr("V-Sync"), true).description =
        i18n::tr("Off shows each frame at once: lower latency, visible tearing.");
    form_
        .add_choice(kVrrTiming, i18n::tr("VRR timing"),
                    {i18n::tr("Low Latency"), i18n::tr("Balanced"), i18n::tr("Smooth")}, 1)
        .description = i18n::tr("VRR only: latency or smoothness.");
    form_.add_toggle(kVrrStandardRate, i18n::tr("VRR at 60 Hz"), false).description =
        i18n::tr("Up to 60 FPS: for TVs with 4K at 60 Hz but not at 120 Hz.");
    form_.add_toggle(kVrrNearFloor, i18n::tr("VRR repeat near minimum"), false).description =
        i18n::tr("Experimental: repeat only to stay above the TV's VRR minimum.");
    form_.add_toggle(kVrrHostRequest, i18n::tr("Ask PC for VRR"), false).description =
        i18n::tr("Experimental: request host VRR when this PC's Host VRR is left at default.");
    form_.add_toggle(kVrrImmediateFlips, i18n::tr("VRR immediate flips"), true).description =
        i18n::tr("PyroWave: show each frame at once when the TV is idle.");
    form_.add_toggle(kVrrReflip, i18n::tr("VRR re-flip repeats"), false).description =
        i18n::tr("Experimental, PyroWave: repeat the shown picture without drawing it again.");
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    form_.add_choice(kFrameGeneration, i18n::tr("Frame generation"), {i18n::tr("Off")}, 0);
#endif
    menu_.finish(SettingsMenu::display, i18n::tr("Video"), form_);

    {
        using namespace prosperolight::calibration;
        ui::FormRow &brightness =
            form_.add_slider(kBrightness, i18n::tr("Brightness"), 0.0f, float(-kBrightnessLimit),
                             float(kBrightnessLimit), 1.0f);
        brightness.format = signed_steps;
        brightness.description =
            i18n::tr("Black level. Raise it until the dark boxes of the pattern just show.");
        ui::FormRow &contrast =
            form_.add_slider(kContrast, i18n::tr("Contrast"), 0.0f, float(-kContrastLimit),
                             float(kContrastLimit), 1.0f);
        contrast.format = signed_steps;
        contrast.description =
            i18n::tr("White level. Lower it until the bright boxes of the pattern just show.");
        ui::FormRow &saturation =
            form_.add_slider(kSaturation, i18n::tr("Saturation"), 0.0f, float(-kSaturationLimit),
                             float(kSaturationLimit), 5.0f);
        saturation.format = signed_steps;
        saturation.description = i18n::tr("Color intensity. -100 shows black and white.");
        ui::FormRow &temperature =
            form_.add_slider(kTemperature, i18n::tr("Color temperature"), 0.0f,
                             float(-kTemperatureLimit), float(kTemperatureLimit), 1.0f);
        temperature.format = signed_steps;
        temperature.description = i18n::tr("Negative is cooler (bluer), positive warmer (redder).");
        form_.add_action(kPictureReset, i18n::tr("Reset picture")).description =
            i18n::tr("SDR only, for H.264, HEVC and PyroWave, from the next stream.");
    }
    {
        using namespace prosperolight::hdr;
        form_.add_toggle(kToneMapping, i18n::tr("HDR tone mapping"), false).description =
            i18n::tr("Softens HDR highlights the TV cannot show instead of clipping them. HEVC "
                     "and PyroWave, from the next stream.");
        // One step below the lowest peak is Auto.
        ui::FormRow &peak = form_.add_slider(
            kPeakBrightness, i18n::tr("TV peak brightness"), float(kPeakMinimum - kPeakStep),
            float(kPeakMinimum - kPeakStep), float(kPeakMaximum), float(kPeakStep));
        peak.format = [](float value)
        {
            const long nits = std::lround(value);
            return nits < long(kPeakMinimum) ? std::string(i18n::tr("Auto"))
                                             : std::to_string(nits) + " nits";
        };
        peak.description = i18n::tr("Auto uses the PS5's HDR calibration. Set a value by hand if "
                                    "highlights still look wrong.");
    }
#if PROSPEROLIGHT_UPSCALE
    form_.add_choice(
        kUpscale, i18n::tr("Upscaling"),
        {i18n::tr("Off"), i18n::tr("Bilinear"), "AMD FSR 1", i18n::tr("Adaptive luma")}, 0);
    form_.add_slider(kSharpness, i18n::tr("Sharpness"), 50.f, 0.f, 100.f, 5.f);
    form_.add_toggle(kDeband, i18n::tr("Debanding"), false).description =
        i18n::tr("Smooths bands in gradients.");
    form_.add_toggle(kSplitPreview, i18n::tr("Split preview"), false).description =
        i18n::tr("Bilinear on the left, selected filter on the right.");
#endif
    menu_.finish(SettingsMenu::picture, i18n::tr("Picture calibration"), form_);

    form_
        .add_choice(kAudio, i18n::tr("Audio"),
                    {i18n::tr("Stereo"), i18n::tr("5.1 surround"), i18n::tr("7.1 surround")}, 0)
        .description = i18n::tr("48 kHz Opus, decoded on the console.");
    form_.add_toggle(kUiSound, i18n::tr("Menu sounds"), true).description =
        i18n::tr("Menu navigation and confirmation sounds.");
    form_.add_toggle(kMicPassthrough, i18n::tr("Microphone passthrough"), false).description =
        i18n::tr("Sends your microphone (the controller's, or a headset's) to the PC as the "
                 "DualSense microphone. Needs a Vibepollo host.");
    {
        ui::FormRow &mic = form_.add_slider(
            kMicVolume, i18n::tr("Microphone volume"), float(prosperolight::mic::VolumeDefault),
            0.0f, float(prosperolight::mic::VolumeMax), float(prosperolight::mic::VolumeStep));
        mic.unit = "%";
        mic.description = i18n::tr("100 sends the console's level, above it amplifies without "
                                   "clipping, 0 sends silence.");
    }
    menu_.finish(SettingsMenu::audio, i18n::tr("Audio"), form_);

    {
        ui::FormRow &speaker =
            form_.add_slider(kSpeakerVolume, i18n::tr("Controller speaker volume"),
                             float(prosperolight::speaker::VolumeDefault), 0.0f,
                             float(prosperolight::speaker::VolumeMax), 10.0f);
        speaker.unit = "%";
        speaker.description = i18n::tr("Vibepollo sound on the DualSense speaker. 100 is the "
                                       "PC's level, above it amplifies, 0 mutes.");
    }
    form_.add_toggle(kBatteryToPc, i18n::tr("Send battery to PC"), true).description =
        i18n::tr("DualSense battery level and charging, shown on the PC. Starts a small helper "
                 "on the console.");
    menu_.finish(SettingsMenu::controller, i18n::tr("Controller"), form_);

    form_.add_value(kHostIdentity, i18n::tr("Selected PC"), "");
    form_.add_choice(kHostNetworkMode, i18n::tr("Network mode"),
                     {i18n::tr("Auto"), "LAN", i18n::tr("Remote")}, 0);
    form_.row(kHostNetworkMode)->description = i18n::tr("Auto selects LAN or Remote for this PC.");
    ui::FormRow &host_bitrate =
        form_.add_slider(kHostBitrate, i18n::tr("Bitrate"), 0.0f, 0.0f, kBitrateMax, kBitrateStep);
    host_bitrate.format = [](float value)
    {
        const long mbps = std::lround(value);
        return mbps > 0 ? std::to_string(mbps) + " Mbps"
                        : std::string(i18n::tr("Use global setting"));
    };
    host_bitrate.description =
        i18n::tr("This PC's bitrate for the selected codec. Each codec keeps its own.");
    form_.add_toggle(kHostAutoBitrate, i18n::tr("Automatic bitrate"), false);
    form_.add_toggle(kMuteHost, i18n::tr("Mute host audio"), true).description = i18n::tr(
        "Stream audio to PS5 without playing it on the PC. Host audio routing must support this.");
    form_.add_toggle(kOptimizeHost, i18n::tr("Optimize game/display settings"), true).description =
        i18n::tr("GeForce Experience game settings or Sunshine display policy. Vibepollo may "
                 "ignore this flag.");
    form_.add_toggle(kHostQuit, i18n::tr("Quit host app after stream"), false).description =
        i18n::tr("Stop the game or app on the PC when leaving the stream.");
    {
        std::vector<std::string> times{i18n::tr("Off")};
        for (unsigned index = 1; index < prosperolight::idle::kTimeoutCount; ++index)
        {
            char time[48];
            std::snprintf(time, sizeof(time), i18n::tr("%u min"),
                          prosperolight::idle::kMinutes[index]);
            times.emplace_back(time);
        }
        form_.add_choice(kHostIdle, i18n::tr("Disconnect when idle"), times, 0).description =
            i18n::tr("Ends the stream after this long without input. A 60-second warning comes "
                     "first.");
    }
    form_
        .add_choice(kHostIdleAction, i18n::tr("On idle"),
                    {i18n::tr("Disconnect"), i18n::tr("Quit game")}, 0)
        .description =
        i18n::tr("Disconnect keeps the game running on the PC. Quit game closes it.");
    form_.add_toggle(kHostReconnect, i18n::tr("Reconnect automatically"), true).description =
        i18n::tr("After a network drop, tries for up to a minute to resume the game. It never "
                 "starts or closes a game.");
    form_.add_toggle(kHostWake, i18n::tr("Wake PC at start"), false).description =
        i18n::tr("Sends a wake packet once if this PC is offline when ProsperoLight starts.");
    form_
        .add_choice(kHostExtensions, i18n::tr("Host extensions"), {i18n::tr("Off"), "Vibepollo"}, 0)
        .description = i18n::tr("Vibepollo only. Off preserves standard Sunshine requests.");
    form_.add_toggle(kMatchPs5Display, i18n::tr("Match PS5 display"), false).description =
        i18n::tr("Request the PS5 output mode and HDR state.");
    form_
        .add_choice(kFractionalRefresh, i18n::tr("Fractional refresh rates"),
                    {i18n::tr("Auto"), i18n::tr("Always"), i18n::tr("Never")}, 0)
        .description =
        i18n::tr("Auto uses fractional rates on compatible hosts. Select Never for whole Hz.");
    form_
        .add_choice(kHostVrr, i18n::tr("Host VRR"),
                    {i18n::tr("Host default"), i18n::tr("Off"), i18n::tr("On")}, 0)
        .description = i18n::tr(
        "Experimental virtual-display capture. Requires a compatible host; TV VRR is separate.");
    form_
        .add_choice(
            kHostDisplay, i18n::tr("Host display"),
            {i18n::tr("Host default"), i18n::tr("Physical display"), i18n::tr("Virtual display")},
            0)
        .description = i18n::tr("Virtual display requires a ready host driver.");
    form_.add_slider(kHostScale, i18n::tr("Host resolution scale"), 100, 50, 100, 5).unit = "%";
    form_.row(kHostScale)->description = i18n::tr(
        "Full scale keeps the requested resolution. Lower values may reduce picture quality.");
    form_.add_toggle(kHostCommands, i18n::tr("PC commands"), false).description =
        i18n::tr("Run the PC's Apollo server commands from the stream menu. Apollo or Vibepollo "
                 "only.");
    form_
        .add_choice(kHostCommandsConfirm, i18n::tr("Ask before PC commands"),
                    {i18n::tr("Always"), i18n::tr("Marked commands"), i18n::tr("Never")}, 0)
        .description = i18n::tr("Marked: only commands with Ask before running on, set in the "
                                "stream menu.");
    form_.add_action(kHostCommandsReset, i18n::tr("Reset PC command options")).description =
        i18n::tr("Shows hidden commands again and clears every command's options for this PC.");
    form_.add_action(kHostReset, i18n::tr("Reset PC settings")).description =
        i18n::tr("Saved for this PC. DS4/DS5 emulation is selected on the host.");
    menu_.finish(SettingsMenu::pc, i18n::tr("PC settings"), form_);

#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
    form_
        .add_choice(kPipeline, i18n::tr("Pipeline"),
                    {i18n::tr("Classic"), i18n::tr("Adaptive (experimental)")}, 0)
        .description = i18n::tr("Classic decodes one frame at a time. Adaptive overlaps "
                                "frames when decoding falls behind.");
#endif
#if MOONLIGHT_DECODER_CORES_SELECTABLE
    form_
        .add_stepper(kCores, i18n::tr("CPU cores"), MOONLIGHT_DECODER_CORES_DEFAULT,
                     MOONLIGHT_DECODER_CORES_MIN, MOONLIGHT_DECODER_CORES_MAX)
        .description = i18n::tr("Cores reserved for decoding; the stream uses the rest.");
#endif
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
    form_.add_toggle(kDecoderLevel, i18n::tr("Size decoder for frame rate"), false).description =
        i18n::tr("Use the decoder level of the selected resolution and frame rate, not only "
                 "the level the PC reports.");
    form_.add_toggle(kDecoderPictures, i18n::tr("Reserve four decoder pictures"), false)
        .description = i18n::tr("Keep at least four decoded pictures, as in 01.000.090.");
#endif
    menu_.finish(SettingsMenu::decoder, i18n::tr("Decoder"), form_);

    form_.add_toggle(kStatisticsAtStart, i18n::tr("Show statistics at stream start"), false)
        .description = i18n::tr("Open the performance overlay whenever a stream starts.");
    form_.add_toggle(kLogging, i18n::tr("Diagnostic logs"), true).description =
        i18n::tr("Bounded logs and output interval traces saved after the stream.");
    form_.add_toggle(kStatisticsGraphs, i18n::tr("Statistics graphs"), true);
    form_.add_choice(kGraphWindow, i18n::tr("Graph window"), {"2 s", "5 s", "10 s"}, 1);
    menu_.finish(SettingsMenu::diagnostics, i18n::tr("Diagnostics"), form_);

    menu_.saved_language = i18n::selected();
    form_.add_action(kLanguage, i18n::tr("Language")).text =
        i18n::tr(i18n::languages[i18n::active.load()].name);
    form_.row(kLanguage)->description =
        i18n::tr("Language changes immediately. Automatic follows the console language.");
    form_.add_action(kConsoleName, i18n::tr("Console name")).description =
        i18n::tr("Sent to the PC the next time you pair.");
    if (profiles::available())
        form_
            .add_choice(kProfiles, i18n::tr("Profiles"),
                        {i18n::tr("One for everyone"), i18n::tr("One per PS5 user")},
                        profiles::enabled() ? 1 : 0)
            .description = i18n::tr("Restart ProsperoLight to apply.");
    if (profiles::active())
    {
        form_
            .add_choice(kClientIdentity, i18n::tr("Client identity"),
                        {i18n::tr("Shared"), i18n::tr("Own identity")},
                        profiles::own_identity() ? 1 : 0)
            .description = i18n::tr("A separate identity requires pairing again.");
        form_.add_action(kCopyFrom, i18n::tr("Copy settings from")).description =
            i18n::tr("Restart ProsperoLight to apply.");
        copy_from_.set_label(i18n::tr("Copy settings from"));
        copy_from_.style.label = ui::SelectLabel::none;
        copy_from_.style.max_rows = 7;
        copy_from_.style.popover_width = 640.0f;
        copy_from_.set_limits({kMargin, 160.0f, kRight - kMargin, 770.0f});
    }
    menu_.finish(SettingsMenu::general, i18n::tr("General"), form_);

    build_game_form();
    form_.style.description_inline = false;
    form_.set_bounds({kMargin, kContentTop, 1036.0f, 708.0f});
    reset_dialog_.style.width = 832.0f;

    headroom_.label = i18n::tr("Decoder load");
    headroom_.style.shape = ui::MeterShape::linear;
    headroom_.style.height = 18.0f;
    headroom_.style.peak_hold = false;
    headroom_.style.unit = " Mbps";
    profile_details_.style.panel = false;
    profile_details_.style.row_height = 44.0f;
    profile_details_.style.label_size = 21.0f;
    profile_details_.style.value_size = 22.0f;
    profile_details_.style.padding = 4.0f;
    warning_.style.kind = ui::StatusKind::warning;
    warning_.style.look = ui::BannerLook::accent;
    warning_.style.dismissable = false;
    warning_.style.icon_size = 34.0f;
    warning_.style.min_height = 0.0f;
    const Rect profile = profile_inside();
    headroom_.set_bounds({profile.x, profile.y + 104.0f, profile.w, 74.0f});
    warning_.set_bounds({profile.x, profile.y + 196.0f, profile.w, 0.0f});
    profile_details_.set_bounds({profile.x, profile.y + 228.0f, profile.w, 142.0f});

    // ---- About ----
    files_.style.panel = false;
    files_.style.row_height = 44.0f;
    files_.style.label_size = 21.0f;
    files_.style.value_size = 22.0f;
    files_.style.padding = 4.0f;
    files_.style.label_share = 0.2f;
    const Rect start = start_panel_.content_rect(kStartPanel).inset(14.0f);
    files_.set_bounds({start.x, start.y + 458.0f, start.w, 150.0f});

    // ---- overlays ----
    pin_.style.length = 4;
    pin_.style.box_width = 92.0f;
    pin_.style.box_height = 112.0f;
    pin_.style.digit_size = 54.0f;
    pin_.style.gap = 18.0f;
    pin_.style.chevrons = false;
    pin_.style.centered = true;
    pin_.style.spin = false;
    pin_.set_active(false);
    pin_.set_bounds({kPairPanel.x + 60.0f, kPairPanel.y + 214.0f, kPairPanel.w - 120.0f, 130.0f});
    pair_timer_.style.shape = ui::CountdownShape::ring;
    pair_timer_.style.thickness = 8.0f;
    pair_timer_.style.on_panel = true;
    pair_timer_.label = i18n::tr("left");
    pair_timer_.set_bounds({kPairPanel.cx() - 60.0f, kPairPanel.y + 458.0f, 120.0f, 120.0f});

    port_prompt_.style.width = 560.0f;
    port_prompt_.style.max_length = 5;
    port_prompt_.style.auto_capital = false;
    port_prompt_.style.allow_empty = true;
    port_prompt_.style.key_height = 66.0f;
    port_prompt_.style.buttons = false;
    port_prompt_.set_title(i18n::tr("Sunshine port"));
    port_prompt_.field.set_helper(i18n::tr("Sunshine's default is 47989"));
    port_prompt_.keyboard.set_layouts({ui::KeyboardLayout::numeric()});
    // The launcher's glass sound bank has short steps but no typing recordings.
    port_prompt_.keyboard.style.type = audio::Cue::slider;
    port_prompt_.keyboard.style.erase = audio::Cue::toggle;

    // Wide enough for ten letter keys; a name plus ":65535" fits max_length.
    host_prompt_.style.width = 720.0f;
    host_prompt_.style.max_length = static_cast<int>(MOONLIGHT_CONFIG_ADDRESS_SIZE - 1U) + 6;
    host_prompt_.style.auto_capital = false;
    host_prompt_.style.key_height = 62.0f;
    host_prompt_.style.buttons = false;
    host_prompt_.style.empty_error = i18n::tr("Type the PC's address");
    host_prompt_.set_title(i18n::tr("Add a PC"));
    host_prompt_.field.set_label(i18n::tr("Address of the PC"));
    host_prompt_.field.set_helper(
        i18n::tr("For example 192.168.1.50 or my-pc.example.org, with :48989 for another port"));
    host_prompt_.keyboard.set_layouts(address_layouts());
    host_prompt_.keyboard.style.type = audio::Cue::slider;
    host_prompt_.keyboard.style.erase = audio::Cue::toggle;

    console_name_prompt_.style.width = 1020.0f;
    console_name_prompt_.style.max_length = CONSOLE_NAME_MAX_LENGTH;
    console_name_prompt_.style.auto_capital = false;
    console_name_prompt_.style.trim = false;
    console_name_prompt_.style.buttons = false;
    console_name_prompt_.style.empty_error =
        i18n::tr("Use 1–32 characters (A–Z, a–z, 0–9, space, - or _).");
    console_name_prompt_.set_title(i18n::tr("Console name"));
    console_name_prompt_.field.set_label(i18n::tr("Sent to the PC the next time you pair."));
    console_name_prompt_.field.set_helper(console_name_prompt_.style.empty_error);
    console_name_prompt_.keyboard.set_layouts({console_name_layout()});
    console_name_prompt_.keyboard.style.space_label = i18n::tr("Space");
    console_name_prompt_.keyboard.style.done_label.clear();
    console_name_prompt_.keyboard.style.type = audio::Cue::slider;
    console_name_prompt_.keyboard.style.erase = audio::Cue::toggle;
    // The same shortcuts as the in-stream keyboard.
    console_name_prompt_.keyboard.style.bindings = {.backspace = Action::west,
                                                    .space = Action::page_prev,
                                                    .shift = Action::north,
                                                    .done = Action::menu};

    search_prompt_.style.width = 1020.0f;
    search_prompt_.style.max_length = 32;
    search_prompt_.style.auto_capital = false;
    search_prompt_.style.allow_empty = true; // shows every app again
    search_prompt_.style.buttons = false;
    search_prompt_.set_title(i18n::tr("Search"));
    search_prompt_.field.set_helper(i18n::tr("Type any part of the app's name."));
    search_prompt_.keyboard.set_layouts({search_layout()});
    search_prompt_.keyboard.style.space_label = i18n::tr("Space");
    search_prompt_.keyboard.style.done_label.clear();
    search_prompt_.keyboard.style.type = audio::Cue::slider;
    search_prompt_.keyboard.style.erase = audio::Cue::toggle;
    search_prompt_.keyboard.style.bindings = {
        .backspace = Action::west, .space = Action::page_prev, .done = Action::menu};

    one_time_pin_prompt_.style.width = 720.0f;
    one_time_pin_prompt_.style.max_length = ONE_TIME_PIN_LENGTH;
    one_time_pin_prompt_.style.auto_capital = false;
    one_time_pin_prompt_.style.key_height = 66.0f;
    one_time_pin_prompt_.style.buttons = false;
    one_time_pin_prompt_.style.empty_error = i18n::tr("Type the 4 digits");
    one_time_pin_prompt_.set_title(i18n::tr("One-time PIN"));
    one_time_pin_prompt_.field.set_helper(
        i18n::tr("Create it in Apollo's web interface on the PC, under PIN."));
    one_time_pin_prompt_.keyboard.set_layouts({ui::KeyboardLayout::numeric()});
    one_time_pin_prompt_.keyboard.style.type = audio::Cue::slider;
    one_time_pin_prompt_.keyboard.style.erase = audio::Cue::toggle;
    one_time_pin_prompt_.keyboard.style.bindings = {.backspace = Action::west,
                                                    .done = Action::menu};

    passphrase_prompt_.style.width = 1020.0f;
    passphrase_prompt_.style.max_length = ONE_TIME_PASSPHRASE_MAX_LENGTH;
    passphrase_prompt_.style.auto_capital = false;
    passphrase_prompt_.style.trim = false;
    passphrase_prompt_.style.buttons = false;
    passphrase_prompt_.style.empty_error = i18n::tr("Type at least 4 characters");
    passphrase_prompt_.set_title(i18n::tr("Passphrase"));
    passphrase_prompt_.field.set_helper(i18n::tr("The one you chose when creating the PIN."));
    passphrase_prompt_.keyboard.set_layouts({passphrase_layout()});
    passphrase_prompt_.keyboard.style.done_label.clear();
    passphrase_prompt_.keyboard.style.type = audio::Cue::slider;
    passphrase_prompt_.keyboard.style.erase = audio::Cue::toggle;
    passphrase_prompt_.keyboard.style.bindings = {
        .backspace = Action::west, .shift = Action::north, .done = Action::menu};

    unpair_dialog_.style.width = 720.0f;
    switch_dialog_.style.width = 800.0f;
    bitrate_dialog_.style.width = 800.0f;
    bitrate_dialog_.style.body_lines = 8; // the bitrates and why decoding was slow
    check_dialog_.style.width = 800.0f;
    sleep_dialog_.style.width = 800.0f;
    network_dialog_.style.width = 800.0f;
    update_dialog_.style.width = 800.0f;
    update_ring_.style.thickness = 14.0f;
    update_notes_.style.panel = false;
    update_notes_.style.focus_ring = false;
    update_notes_.style.footer = false;
    update_notes_.style.padding = 8.0f;
    update_notes_.style.subheading_size = 27.0f;
    update_notes_.set_bounds({kNotesPanel.x + 56.0f, kNotesPanel.y + 150.0f, kNotesPanel.w - 112.0f,
                              kNotesPanel.h - 270.0f});
    update_notes_.set_active(true);
    update_ring_.set_bounds({kUpdatePanel.cx() - 95.0f, kUpdatePanel.y + 196.0f, 190.0f, 190.0f});

    loader_.style.layout = ui::LoadingLayout::corner;
    loader_.style.veil = 0.62f;
    loader_.style.prompt = "";
    // The bar is drawn here (draw_connect_bar), not by the loading screen:
    // the stream continues the same bar after the launcher has closed.
    loader_.style.indicator = ui::LoadingIndicator::none;
    loader_.style.percent = false;
    loader_.art = [this](ui::Canvas &canvas, const Rect &screen, float)
    {
        const moonlight_backend_snapshot_t &backend = model_.backend();
        if (model_.selected_app() >= backend.app_count)
            return;
        if (const Artwork *art = artwork(backend.apps[model_.selected_app()].id))
        {
            // The poster fills the screen's width; its middle is what shows.
            const float height = screen.w / art->aspect;
            canvas.list.image(art->texture,
                              {screen.x, screen.y + (screen.h - height) * 0.5f, screen.w, height},
                              gfx::kFullUv, Color::rgb(0xffffff));
        }
    };

    toasts_.style.anchor = ui::ToastAnchor::top_right;
    toasts_.style.margin = 96.0f;
    toasts_.style.width = 470.0f;
    toasts_.set_bounds({0.0f, 60.0f, gfx::kVirtualWidth, gfx::kVirtualHeight - 60.0f});

    sync_settings_from_config();
}

void View::restyle()
{
    const ui::Theme &t = theme_;
    tabs_.style.theme = t;
    status_.style.theme = t;
    profile_.style.theme = t;
    hosts_.style.theme = t;
    host_panel_.style.theme = t;
    host_details_.style.theme = t;
    open_games_.style.theme = t;
    host_actions_.style.theme = t;
    remove_.style.theme = t;
    empty_.style.theme = t;
    searching_.style.theme = t;
    apps_.style.theme = t;
    start_.style.theme = t;
    stop_.style.theme = t;
    shelf_.style.theme = t;
    app_menu_.style.theme = t;
    search_prompt_.style.theme = t;
    no_apps_.style.theme = t;
    loading_apps_.style.theme = t;
    form_.style.theme = t;
    game_form_.style.theme = t;
    copy_from_.style.theme = t;
    reset_dialog_.style.theme = t;
    profile_panel_.style.theme = t;
    headroom_.style.theme = t;
    profile_details_.style.theme = t;
    warning_.style.theme = t;
    credits_panel_.style.theme = t;
    start_panel_.style.theme = t;
    files_.style.theme = t;
    pin_.style.theme = t;
    pair_timer_.style.theme = t;
    port_prompt_.style.theme = t;
    host_prompt_.style.theme = t;
    console_name_prompt_.style.theme = t;
    one_time_pin_prompt_.style.theme = t;
    passphrase_prompt_.style.theme = t;
    unpair_dialog_.style.theme = t;
    switch_dialog_.style.theme = t;
    bitrate_dialog_.style.theme = t;
    check_dialog_.style.theme = t;
    sleep_dialog_.style.theme = t;
    network_dialog_.style.theme = t;
    update_dialog_.style.theme = t;
    update_ring_.style.theme = t;
    update_notes_.style.theme = t;
    loader_.style.theme = t;
    toasts_.style.theme = t;
    apply_ambient(true);
}

void View::layout_actions()
{
    gfx::DrawList scratch;
    const ui::Painter paint(scratch, fonts_, theme_, 0);
    const auto m = ui::button_metrics(host_actions_.style.size, host_actions_.style.height,
                                      host_actions_.style.text_size, host_actions_.style.padding);
    std::vector<float> widths{open_games_.preferred_width(fonts_)};
    for (const auto &item : host_actions_.items())
        widths.push_back(paint.label_width(item.label, m.text_size) + 2.0f * m.padding);
    const auto rm = ui::button_metrics(remove_.style.size, remove_.style.height,
                                       remove_.style.text_size, remove_.style.padding);
    const float glyph_size =
        remove_.style.glyph_size > 0.0f ? remove_.style.glyph_size : rm.text_size * 1.3f;
    widths.push_back(2.0f * rm.padding +
                     std::max(paint.label_width(remove_.label, rm.text_size),
                              paint.label_width(remove_.hint, rm.text_size)) +
                     ui::button_width(remove_.style.glyph, glyph_size) + remove_.style.gap);
    host_panel_bounds_ = kHostPanel;
    const Rect inside = host_inside();
    const float row = inside.y + inside.h - 64.0f;
    host_action_rects_ = ui::flow_layout({inside.x, row, inside.w, 0.0f}, widths, 64.0f, 12.0f);
    host_panel_bounds_.h += host_action_rects_.back().y - row;
    host_details_.set_bounds({inside.x, inside.y + 78.0f, inside.w, 300.0f});
    open_games_.set_bounds(host_action_rects_[0]);
    host_actions_.set_item_rects({host_action_rects_.begin() + 1, host_action_rects_.end() - 1});
    remove_.set_bounds(host_action_rects_.back());

    const auto games = ui::flow_layout(
        {kMargin, 374.0f, kRight - kMargin, 0.0f},
        {start_.preferred_width(fonts_), stop_.preferred_width(fonts_)}, 72.0f, 20.0f);
    start_.set_bounds(games[0]);
    stop_.set_bounds(games[1]);
    const float offset = games.back().y - 374.0f;
    shelf_.set_bounds({kMargin, 494.0f + offset, kRight - kMargin, 40.0f});
    apps_.set_bounds({kMargin - 14.0f, 528.0f + offset, kRight - kMargin + 28.0f, 426.0f - offset});
}

Rect View::host_inside() const
{
    return host_panel_.content_rect(host_panel_bounds_).inset(14.0f);
}

Rect View::profile_inside() const
{
    return profile_panel_.content_rect(kProfilePanel).inset(12.0f);
}

// ---- keeping up with the model -------------------------------------------

void View::sync()
{
    seen_revision_ = model_.revision();
    sync_hosts();
    sync_games();
    if (screen_ == 2 && !menu_.matches(model_.selected_host()))
    {
        // Discovery can replace a host while a question is on screen. Never
        // apply an edit or an outstanding reset to the replacement.
        if (menu_.detail && menu_.tile == SettingsMenu::pc)
        {
            reset_dialog_.dismiss();
            menu_.detail = false;
            menu_.direct = false;
        }
        sync_settings_from_config();
    }
    sync_profile(true);
}

int View::host_focus() const
{
    return hosts_.items().empty() ? 0 : hosts_.focus();
}

bool View::on_host() const
{
    return host_focus() < static_cast<int>(model_.config().host_count);
}

void View::sync_hosts()
{
    const moonlight_config_t &config = model_.config();
    const bool on_add = !hosts_.items().empty() && !on_host();
    std::vector<ui::ListItem> items;
    for (unsigned index = 0; index < config.host_count; ++index)
    {
        const moonlight_config_host_t &host = config.hosts[index];
        ui::ListItem item;
        item.title = host.name[0] ? host.name : host.address;
        char endpoint[MOONLIGHT_CONFIG_ADDRESS_SIZE + 8];
        format_endpoint(endpoint, sizeof(endpoint), host);
        item.subtitle = endpoint;
        items.push_back(std::move(item));
    }
    ui::ListItem add;
    add.title = i18n::tr("Add a PC");
    add.subtitle = i18n::tr("By address, with a port if needed");
    items.push_back(std::move(add));
    const int count = static_cast<int>(items.size());
    hosts_.set_items(std::move(items));
    hosts_.set_focus(
        on_add ? count - 1 : std::min(static_cast<int>(config.selected_host), count - 1), true);
    if (!on_host() && host_zone_ != 0)
    {
        host_zone_ = 0;
        hosts_.set_active(true);
        open_games_.set_active(false);
        host_actions_.set_active(false);
        remove_.set_active(false);
    }
    shown_host_ = -2;
    sync_host_panel();
}

void View::sync_host_panel()
{
    const moonlight_config_t &config = model_.config();
    if (!on_host())
        return;
    const unsigned index = static_cast<unsigned>(host_focus());
    const moonlight_config_host_t &host = config.hosts[index];
    const HostStatus status = model_.host_status(index);
    const bool wake_active = model_.wake_state() != WakeState::none;
    const bool sleeping = model_.sleep_state() != SleepState::none;
    const bool wakeable =
        !wake_active && status.known && !status.online && model_.can_wake_selected();
    const unsigned port = moonlight_config_host_port(&host);
    char text[256];
    std::vector<ui::DetailItem> items;
    items.push_back({i18n::tr("Address"), host.address});
    std::snprintf(text, sizeof(text),
                  port == MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT ? i18n::tr("%u (Sunshine's default)")
                                                             : "%u",
                  port);
    items.push_back({i18n::tr("Port"), text});
    items.push_back({i18n::tr("Connection"), sleeping ? i18n::tr("Going to sleep")
                                             : wake_active || !status.known ? i18n::tr("Checking")
                                             : status.online ? i18n::tr("Local network")
                                                             : i18n::tr("Not answering")});
    items.push_back({i18n::tr("Pairing"), !status.known || !status.online ? i18n::tr("Unknown")
                                          : status.paired ? i18n::tr("Paired with this PS5")
                                                          : i18n::tr("Not paired yet")});
    if (status.online && status.paired)
    {
        std::snprintf(text, sizeof(text), i18n::tr("%u available"), status.app_count);
        items.push_back({i18n::tr("Apps"), text});
        items.push_back({i18n::tr("Running now"), status.current_app_id == 0 ? i18n::tr("Nothing")
                                                  : status.running[0]        ? status.running
                                                                             : i18n::tr("An app")});
    }
    host_details_.set_items(std::move(items));
    open_games_.label = sleeping                         ? i18n::tr("Going to sleep")
                        : wake_active                    ? i18n::tr("Checking")
                        : status.online && status.paired ? i18n::tr("Open games")
                        : status.online                  ? i18n::tr("Pair this PC")
                        : wakeable                       ? i18n::tr("Wake PC")
                                                         : i18n::tr("Try again");
    open_games_.set_disabled(wake_active || sleeping);
    host_actions_.item(1).label = status.online && status.paired ? i18n::tr("Unpair")
                                  : status.online && status.one_time_pin
                                      ? i18n::tr("Use one-time PIN")
                                      : i18n::tr("Pair");
    host_actions_.item(1).disabled = !status.online || sleeping;
    // "Test network" and "Sleep" come last, only for a PC whose host has the request.
    const bool network_shown = !sleeping && status.online && status.network_test;
    const bool sleep_shown = sleeping || (status.online && status.sleep_request);
    if (sleep_shown != (sleep_action_ >= 0) || network_shown != (network_action_ >= 0))
    {
        std::vector<ui::GroupItem> actions(host_actions_.items().begin(),
                                           host_actions_.items().begin() + kCommonActions);
        network_action_ = network_shown ? static_cast<int>(actions.size()) : -1;
        if (network_shown)
            actions.push_back({i18n::tr("Test network")});
        sleep_action_ = sleep_shown ? static_cast<int>(actions.size()) : -1;
        if (sleep_shown)
            actions.push_back({i18n::tr("Sleep")});
        host_actions_.set_items(std::move(actions));
    }
    if (network_shown)
        host_actions_.item(network_action_).disabled = !model_.can_test_network();
    if (sleep_shown)
        host_actions_.item(sleep_action_).disabled = !model_.can_sleep_selected();
    layout_actions();
    shown_host_ = static_cast<int>(index);
}

void View::sync_games()
{
    const moonlight_backend_snapshot_t &backend = model_.backend();
    // Box art belongs to one PC: another PC's apps start without it.
    char key[160];
    std::snprintf(key, sizeof(key), "%s:%u", backend.host, backend.http_port);
    const bool art_changed = art_host_ != key;
    if (art_changed)
    {
        art_host_ = key;
        for (const Artwork &art : artwork_)
            released_.push_back(art.texture);
        artwork_.clear();
        app_menu_.dismiss();
        search_prompt_.dismiss();
    }
    std::vector<ui::CardItem> items;
    favourites_.clear();
    tuned_.clear();
    for (unsigned index : model_.shown_apps())
    {
        const moonlight_backend_app_t &app = backend.apps[index];
        ui::CardItem item;
        item.title = app.name;
        item.tag = app.id;
        if (backend.current_app_id == app.id)
            item.badge = i18n::tr("Running");
        else if (model_.is_hidden(index))
            item.badge = i18n::tr("Hidden");
        if (model_.is_favourite(index))
            favourites_.push_back(app.id);
        if (model_.has_game_settings(index))
            tuned_.push_back(app.id);
        if (const Artwork *art = artwork(app.id))
        {
            item.texture = art->texture;
            item.image_aspect = art->aspect;
            item.accent = art->palette.accent;
        }
        items.push_back(std::move(item));
    }
    const bool had_apps = !apps_.items().empty();
    const int count = static_cast<int>(items.size());
    apps_.set_items(std::move(items));
    if (count > 0)
        apps_.set_focus(static_cast<int>(model_.selected_position()), true);
    if (count > 0 && !had_apps)
        apps_.enter();
    shelf_.set_count(count);
    shelf_.title = i18n::tr("Apps on this PC");
    if (!model_.search().empty())
    {
        char title[160];
        std::snprintf(title, sizeof(title), i18n::tr("Search: %s"), model_.search().c_str());
        shelf_.title = title;
    }
    // The menu is about one app: it goes when a new list selects another.
    if (count == 0 || backend.apps[model_.selected_app()].id != app_menu_id_)
        app_menu_.dismiss();
    // So does the page with its settings; a new cover (another id) leaves it open.
    if (count == 0 || art_changed || game_page_name_ != backend.apps[model_.selected_app()].name)
        close_game_page();
    else if (game_page_)
        sync_game_page();
    if (count == 0 && games_zone_ != 0)
    {
        games_zone_ = 0;
        start_.set_active(false);
        stop_.set_active(false);
    }
    const bool running = model_.selected_app() < backend.app_count &&
                         backend.apps[model_.selected_app()].id == backend.current_app_id;
    start_.label = running ? i18n::tr("Resume stream") : i18n::tr("Start stream");
    stop_.set_disabled(backend.current_app_id == 0 || model_.busy() == Busy::stopping);
    layout_actions();
}

void View::sync_settings_from_config()
{
    const moonlight_config_t &config = model_.config();
    form_.set_choice(kResolution, resolution_choice_index(config.stream_resolution));
    form_.set_choice(kOutput, output_choice_index(config.output_resolution));
    const bool custom = prosperolight::client_preferences().custom_fps ||
                        (config.stream_fps != 30 && config.stream_fps != 60 &&
                         config.stream_fps != 90 && config.stream_fps != 120);
    form_.set_choice(kFrameRate, custom                    ? 4
                                 : config.stream_fps == 30 ? 0
                                 : config.stream_fps == 60 ? 1
                                 : config.stream_fps == 90 ? 2
                                                           : 3);
    form_.set_slider(kCustomFps, static_cast<float>(config.stream_fps));
    const auto *host = model_.selected_host();
    menu_.remember_host(host);
    const auto host_settings = prosperolight::host_preferences(host, !model_.session_only());
    form_.row(kHostIdentity)->text =
        host ? (host->name[0] ? host->name : host->address) : i18n::tr("Select a PC first");
    form_.set_toggle(kMuteHost, host_settings.mute_host);
    form_.set_toggle(kOptimizeHost, host_settings.optimize);
    form_.set_choice(kHostNetworkMode, static_cast<int>(host_settings.network_mode));
    form_.set_toggle(kHostQuit, host_settings.quit_host);
    form_.set_choice(kHostIdle, static_cast<int>(host_settings.idle_timeout));
    form_.set_choice(kHostIdleAction, host_settings.idle_quit ? 1 : 0);
    form_.set_toggle(kHostReconnect, host_settings.reconnect);
    form_.set_toggle(kHostWake, host_settings.wake_at_start);
    form_.set_toggle(kHostAutoBitrate, host_settings.auto_bitrate);
    form_.set_choice(kHostExtensions, host_settings.extensions ? 1 : 0);
    form_.set_toggle(kMatchPs5Display, host_settings.match_ps5_display);
    form_.set_choice(kFractionalRefresh, static_cast<int>(host_settings.fractional_refresh));
    form_.set_choice(kHostVrr, static_cast<int>(host_settings.vrr));
    form_.set_choice(kHostDisplay, static_cast<int>(host_settings.display));
    form_.set_slider(kHostScale, static_cast<float>(host_settings.scale));
    form_.set_toggle(kHostCommands, host_settings.commands);
    form_.set_choice(kHostCommandsConfirm,
                     static_cast<int>(std::min(host_settings.commands_confirm, 2u)));
    for (int id :
         {kMuteHost, kOptimizeHost, kHostQuit, kHostWake, kHostExtensions, kMatchPs5Display,
          kHostNetworkMode, kHostBitrate, kHostReset, kHostCommands, kHostCommandsConfirm,
          kHostCommandsReset, kHostIdle, kHostIdleAction, kHostReconnect, kHostAutoBitrate})
        form_.row(id)->disabled = !host;
    form_.row(kFractionalRefresh)->disabled = !host || !host_settings.match_ps5_display;
    form_.row(kHostVrr)->disabled = !host || !host_settings.extensions;
    for (int id : {kHostDisplay, kHostScale})
        form_.row(id)->disabled =
            !host || !host_settings.extensions || host_settings.match_ps5_display;
    form_.set_choice(kCodec, static_cast<int>(std::min(config.video_codec, 2u)));
    form_.row(kCodec)->description =
        config.video_codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE
            ? i18n::tr(kPyroWaveAdapterAdvice)
            : i18n::tr("PyroWave needs a compatible host, high bitrate and wired LAN.");
    form_.set_choice(kChroma, config.chroma_sampling == MOONLIGHT_CHROMA_444 ? 1 : 0);
    form_.row(kChroma)->disabled = config.video_codec != MOONLIGHT_VIDEO_CODEC_PYROWAVE;
    form_.set_choice(kHdr, hdr_choice_index(config.hdr_enabled));
    form_.row(kHdr)->description = hdr_description(config.hdr_enabled);
    const unsigned codec = model_.stream_codec();
    const unsigned host_bitrate = host_settings.bitrate_mbps[codec];
    const float bitrate_max =
        codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE ? kPyroWaveBitrateMax : kBitrateMax;
    {
        ui::ChoicePicker &choice = form_.row(kBitratePreset)->choice;
        std::vector<std::string> choices = preset_choices(config);
        if (choice.options() != choices)
            choice.set_options(std::move(choices));
        form_.set_choice(kBitratePreset, preset_choice_index(model_.bitrate_preset()));
    }
    // With a preset the row shows its bitrate; the saved one comes back with Custom.
    const bool preset = codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE &&
                        model_.bitrate_preset() != moonlight::bitrate_preset::Custom;
    const float global_bitrate = static_cast<float>(model_.global_bitrate_mbps());
    form_.row(kBitrate)->maximum = std::max(bitrate_max, global_bitrate);
    form_.row(kBitrate)->disabled = preset;
    form_.set_slider(kBitrate, global_bitrate);
    const char *const own_bitrate =
        i18n::tr("The selected PC has its own bitrate, set in PC settings.");
    form_.row(kBitratePreset)->description =
        host_bitrate ? own_bitrate : i18n::tr(kBitratePresetHelp);
    form_.row(kBitrate)->description =
        host_bitrate ? own_bitrate
        : preset     ? i18n::tr(kBitratePresetHelp)
                     : i18n::tr("Higher is not always better: the decoder sets the limit.");
    form_.row(kHostBitrate)->label =
        std::string(i18n::tr("Bitrate")) + " \xC2\xB7 " + short_codec_name(codec);
    form_.row(kHostBitrate)->maximum = std::max(bitrate_max, static_cast<float>(host_bitrate));
    form_.set_slider(kHostBitrate, static_cast<float>(host_bitrate));
    form_.row(kHostAutoBitrate)->description =
        i18n::tr("Lowers the bitrate when frames are lost or decoding falls behind, then raises "
                 "it slowly, never above the one you set. Needs Vibepollo on the PC.");
    if (codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE)
        form_.row(kHostAutoBitrate)->description +=
            std::string(" ") + i18n::tr("Once lowered, a stream above 500 Mbps stays at 500 or "
                                        "less until the next stream.");
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    namespace fg = prosperolight::pyrowave::probe;
    auto &generation = *form_.row(kFrameGeneration);
    bool upscale = false;
#if PROSPEROLIGHT_UPSCALE
    upscale = config.output_resolution == MOONLIGHT_OUTPUT_RESOLUTION_2160P;
#endif
    const bool compatible =
        config.stream_resolution == MOONLIGHT_STREAM_RESOLUTION_1080P &&
        (upscale || config.output_resolution == MOONLIGHT_OUTPUT_RESOLUTION_AUTO ||
         config.output_resolution == MOONLIGHT_OUTPUT_RESOLUTION_1080P) &&
        config.chroma_sampling == MOONLIGHT_CHROMA_420 &&
        fg::eligible(config.stream_fps, moonlight::presentation_mode(), config.vsync_enabled);
#if PROSPEROLIGHT_LSFG
    const bool available = prosperolight::postdecode::lsfg::installed();
#else
    const bool available = false;
#endif
    const auto saved = host_settings.frame_generation;
    const unsigned effective = !available && (saved == 3 || saved == 4) ? 1 : saved;
    std::vector<std::string> modes;
    int index = 0;
    menu_.frame_enabled.fill(false);
    const auto count = std::size(frame_choices) - (available ? 0 : 2);
    for (size_t i = 0; i < count; ++i)
    {
        const auto id = frame_choices[i].preference;
        if (upscale && id != 0 && id != 1 && id != 3 && id != 4)
            continue;
        if (config.hdr_enabled != MOONLIGHT_HDR_OFF && needs_eight_bit(id))
            continue;
        menu_.frame_enabled[i] = true;
        menu_.frame_indices[modes.size()] = i;
        if (frame_choices[i].preference == effective)
            index = static_cast<int>(modes.size());
        modes.emplace_back(i18n::tr(frame_choices[i].label));
    }
    if (generation.choice.options() != modes)
        generation.choice.set_options(std::move(modes));
    // Keep the per-PC preference intact while the global profile cannot use it.
    generation.disabled = !host || !compatible;
    form_.set_choice(kFrameGeneration, generation.disabled ? 0 : index);
    const std::string requires_text = std::string(i18n::tr("Requires")) + " ";
#if PROSPEROLIGHT_UPSCALE
    {
        namespace scaling = prosperolight::upscaling;
        const auto saved_filter = scaling::load();
        const bool hdr = config.hdr_enabled == MOONLIGHT_HDR_ON;
        const bool ready = upscale && host && compatible && !host_settings.match_ps5_display;
        auto &method = *form_.row(kUpscale);
        method.disabled = !ready;
        method.description =
            !host ? i18n::tr("Select a PC first")
            : host_settings.match_ps5_display
                ? std::string(i18n::tr("Match PS5 display")) + " · " + i18n::tr("Off")
            : !ready ? requires_text + "1080p60 4:2:0 → 4K · " + i18n::tr("Paced") + " · V-Sync"
                     : std::string(index ? "1080p60 → 4K120" : "1080p60 → 4K60") +
                           (hdr ? " · HDR10" : " · SDR");
        const bool eight_bit = config.hdr_enabled == MOONLIGHT_HDR_OFF;
        const bool ls1 = eight_bit && prosperolight::postdecode::lsfg::ls1_installed();
        std::vector<std::string> filters{i18n::tr("Off"), i18n::tr("Bilinear")};
        if (!hdr)
        {
            filters.emplace_back("AMD FSR 1");
            filters.emplace_back(i18n::tr("Adaptive luma"));
        }
        if (ls1)
        {
            filters.emplace_back(i18n::tr("LS1 Quality"));
            filters.emplace_back(i18n::tr("LS1 Performance"));
        }
        else if (ready && !hdr)
        {
            method.description +=
                "\nLS1 · " + requires_text + (eight_bit ? "Lossless.dll + LS1.bin" : "8-bit SDR");
        }
        if (method.choice.options() != filters)
            method.choice.set_options(std::move(filters));
        const auto choice = saved_filter.ls1() && !ls1
                                ? 1u
                                : scaling::index(saved_filter.effective(!eight_bit, hdr).filter);
        form_.set_choice(kUpscale, choice);
        form_.row(kSharpness)->step = saved_filter.ls1() && ls1 ? 25.f : 5.f;
        form_.set_slider(kSharpness, float(saved_filter.ls1() && ls1
                                               ? saved_filter.effective(false, false).sharpness
                                               : saved_filter.sharpness));
        form_.set_toggle(kDeband, saved_filter.deband);
        form_.set_toggle(kSplitPreview, saved_filter.preview);
        for (auto id : {kSharpness, kDeband, kSplitPreview})
            form_.row(id)->disabled = method.disabled || choice <= 1;
    }
#endif
    if (!host)
        generation.description = i18n::tr("Select a PC first");
    else if (!compatible)
        generation.description = requires_text + "1080p60 4:2:0 · " + i18n::tr("TV output") +
#if PROSPEROLIGHT_UPSCALE
                                 " 1080p / 4K · " + i18n::tr("Paced")
#else
                                 " 1080p · " + i18n::tr("Paced")
#endif
                                 + " · V-Sync";
    else if (config.hdr_enabled != MOONLIGHT_HDR_OFF && needs_eight_bit(saved))
        generation.description = framegen_depth_notice();
    else if (!available)
#if PROSPEROLIGHT_LSFG
        generation.description = "LSFG · " + requires_text + "Lossless.dll 3.2.2.0\n" +
                                 prosperolight::postdecode::lsfg::directory + "/";
#else
        generation.description = std::string("LSFG · ") + i18n::tr("Unavailable in this build");
#endif
    else
        generation.description =
            std::string("LSFG · ") + i18n::tr("Extra delay") + " ~8.3 ms (120 Hz)";
#endif
    form_.set_choice(kPacing, static_cast<int>(moonlight::presentation_mode()));
    form_.set_choice(kVrrTiming, static_cast<int>(moonlight::vrr_profile()));
    form_.row(kVrrTiming)->disabled = moonlight::presentation_mode() != 2;
    {
        const unsigned options = moonlight::vrr_options();
        form_.set_toggle(kVrrReflip, (options & moonlight::kVrrOptionReflipRepeats) != 0);
        form_.set_toggle(kVrrNearFloor, (options & moonlight::kVrrOptionRepeatNearFloor) != 0);
        form_.set_toggle(kVrrHostRequest, (options & moonlight::kVrrOptionRequestHostVrr) != 0);
        form_.set_toggle(kVrrImmediateFlips, (options & moonlight::kVrrOptionImmediateFlips) != 0);
        form_.set_toggle(kVrrStandardRate, (options & moonlight::kVrrOptionStandardRate) != 0);
        const bool vrr = moonlight::presentation_mode() == 2;
        const bool pyrowave_vrr = vrr && config.video_codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE;
        form_.row(kVrrReflip)->disabled = !pyrowave_vrr;
        form_.row(kVrrImmediateFlips)->disabled = !pyrowave_vrr;
        form_.row(kVrrStandardRate)->disabled = !vrr;
        form_.row(kVrrNearFloor)->disabled = !vrr;
        form_.row(kVrrHostRequest)->disabled = !vrr;
    }
    const auto seconds = prosperolight::client_preferences().graph_seconds;
    form_.set_choice(kGraphWindow, seconds == 2 ? 0 : seconds == 10 ? 2 : 1);
    form_.set_toggle(kStatisticsGraphs, prosperolight::client_preferences().statistics_graphs);
    form_.set_toggle(kStatisticsAtStart,
                     prosperolight::client_preferences().show_statistics_at_start);
    form_.set_toggle(kBitrateSuggestions, prosperolight::client_preferences().bitrate_suggestions);
    form_.set_toggle(kLogging, prosperolight_logs_enabled() != 0);
    form_.set_toggle(kUiSound, prosperolight::ui_sound_enabled());
    form_.set_slider(kSpeakerVolume, static_cast<float>(prosperolight::speaker_volume()));
    {
        const prosperolight::MicPreferences mic = prosperolight::mic_preferences();
        form_.set_toggle(kMicPassthrough, mic.enabled);
        form_.set_slider(kMicVolume, static_cast<float>(mic.volume));
        form_.row(kMicVolume)->disabled = !mic.enabled;
    }
    {
        // A helper that failed in the last stream grays the setting out and says
        // so; the next stream tries it again.
        const bool enabled = prosperolight::battery_to_pc_enabled();
        const bool failed = enabled && prosperolight::battery_helper_state ==
                                           prosperolight::BatteryHelperState::Failed;
        form_.set_toggle(kBatteryToPc, enabled);
        form_.row(kBatteryToPc)->disabled = failed;
        form_.row(kBatteryToPc)->description =
            failed ? i18n::tr("Battery helper not working: the PC sees an unknown battery. "
                              "Retried at the next stream.")
                   : i18n::tr("DualSense battery level and charging, shown on the PC. Starts a "
                              "small helper on the console.");
    }
    {
        const auto calibration = prosperolight::calibration::load();
        form_.set_slider(kBrightness, static_cast<float>(calibration.brightness));
        form_.set_slider(kContrast, static_cast<float>(calibration.contrast));
        form_.set_slider(kSaturation, static_cast<float>(calibration.saturation));
        form_.set_slider(kTemperature, static_cast<float>(calibration.temperature));
    }
    {
        using namespace prosperolight::hdr;
        const auto tone = load();
        hdr_display_ = system_luminance();
        form_.set_toggle(kToneMapping, tone.enabled);
        form_.set_slider(kPeakBrightness, float(tone.peak ? tone.peak : kPeakMinimum - kPeakStep));
    }

#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
    const bool native = config.video_codec != MOONLIGHT_VIDEO_CODEC_PYROWAVE;
    form_.row(kPipeline)->disabled = !native;
#endif
#if MOONLIGHT_DECODER_CORES_SELECTABLE
    form_.row(kCores)->disabled = !native;
#endif
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
    form_.row(kDecoderLevel)->disabled = !native;
    form_.row(kDecoderPictures)->disabled = !native;
    form_.set_toggle(kDecoderLevel, prosperolight::client_preferences().decoder_level_for_fps);
    form_.set_toggle(kDecoderPictures, prosperolight::client_preferences().decoder_four_pictures);
#endif
    form_.set_choice(kAudio, config.audio_configuration == MOONLIGHT_AUDIO_71_SURROUND   ? 2
                             : config.audio_configuration == MOONLIGHT_AUDIO_51_SURROUND ? 1
                                                                                         : 0);
    form_.set_choice(kArea, config.display_area == MOONLIGHT_DISPLAY_AREA_FULL ? 1 : 0);
    form_.set_toggle(kVsync, config.vsync_enabled != 0);
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
    form_.set_choice(kPipeline,
                     config.decoder_pipeline == MOONLIGHT_DECODER_PIPELINE_ADAPTIVE ? 1 : 0);
#endif
#if MOONLIGHT_DECODER_CORES_SELECTABLE
    form_.set_stepper(kCores, static_cast<int>(config.decoder_cores));
#endif
    menu_.filter(form_);
}

void View::apply_setting(int id)
{
    if (model_.session_only() ||
        (menu_.tile == SettingsMenu::pc && !menu_.matches(model_.selected_host())))
        return;
    prosperolight_debug_line("setting", "row %d changed", id);
    moonlight_config_t &config = model_.settings();
    switch (id)
    {
    case kResolution:
        config.stream_resolution =
            kResolutionChoices[std::clamp(form_.choice_index(kResolution), 0, 3)];
        break;
    case kOutput:
        config.output_resolution = kOutputChoices[std::clamp(form_.choice_index(kOutput), 0, 3)];
        break;
    case kFrameRate:
    {
        const int selected = std::clamp(form_.choice_index(kFrameRate), 0, 4);
        auto preferences = prosperolight::client_preferences();
        preferences.custom_fps = selected == 4;
        if (!prosperolight::client_preferences_save(preferences))
        {
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
            sync_settings_from_config();
            return;
        }
        if (selected < 4)
        {
            static constexpr unsigned kRates[] = {30, 60, 90, 120};
            config.stream_fps = kRates[selected];
        }
        break;
    }
    case kCustomFps:
        config.stream_fps =
            static_cast<unsigned>(std::clamp(form_.slider_value(kCustomFps), 30.0f, 120.0f));
        break;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    case kFrameGeneration:
        if (!menu_.matches(model_.selected_host()))
            return;
        [[fallthrough]];
#endif
    case kMuteHost:
    case kOptimizeHost:
    case kHostQuit:
    case kHostIdle:
    case kHostIdleAction:
    case kHostReconnect:
    case kHostWake:
    case kHostExtensions:
    case kMatchPs5Display:
    case kFractionalRefresh:
    case kHostVrr:
    case kHostDisplay:
    case kHostScale:
    case kHostBitrate:
    case kHostAutoBitrate:
    case kHostNetworkMode:
    case kHostReset:
    case kHostCommands:
    case kHostCommandsConfirm:
    {
        const auto *host = model_.selected_host();
        if (!host)
            return;
        auto preferences = prosperolight::host_preferences(host, !model_.session_only());
        if (id == kFrameGeneration)
            preferences.frame_generation =
                frame_choices[menu_.frame_indices[form_.choice_index(id)]].preference;
        else if (id == kHostReset)
            preferences = prosperolight::HostPreferences{};
        else if (id == kMuteHost)
            preferences.mute_host = form_.toggle_value(id);
        else if (id == kOptimizeHost)
            preferences.optimize = form_.toggle_value(id);
        else if (id == kHostQuit)
            preferences.quit_host = form_.toggle_value(id);
        else if (id == kHostIdle)
            preferences.idle_timeout = static_cast<unsigned>(
                std::clamp(form_.choice_index(id), 0,
                           static_cast<int>(prosperolight::idle::kTimeoutCount) - 1));
        else if (id == kHostIdleAction)
            preferences.idle_quit = form_.choice_index(id) == 1;
        else if (id == kHostReconnect)
            preferences.reconnect = form_.toggle_value(id);
        else if (id == kHostWake)
            preferences.wake_at_start = form_.toggle_value(id);
        else if (id == kHostAutoBitrate)
            preferences.auto_bitrate = form_.toggle_value(id);
        else if (id == kHostExtensions)
            preferences.extensions = form_.choice_index(id) == 1;
        else if (id == kMatchPs5Display)
            preferences.match_ps5_display = form_.toggle_value(id);
        else if (id == kFractionalRefresh)
            preferences.fractional_refresh = static_cast<unsigned>(form_.choice_index(id));
        else if (id == kHostCommands)
            preferences.commands = form_.toggle_value(id);
        else if (id == kHostCommandsConfirm)
            preferences.commands_confirm =
                static_cast<unsigned>(std::clamp(form_.choice_index(id), 0, 2));
        else if (id == kHostNetworkMode)
            preferences.network_mode =
                static_cast<prosperolight::NetworkMode>(form_.choice_index(id));
        else if (id == kHostBitrate)
            preferences.bitrate_mbps[model_.stream_codec()] =
                static_cast<unsigned>(std::lround(form_.slider_value(id)));
        else if (id == kHostVrr)
            preferences.vrr = static_cast<unsigned>(form_.choice_index(id));
        else if (id == kHostDisplay)
            preferences.display = static_cast<unsigned>(form_.choice_index(id));
        else
            preferences.scale = static_cast<unsigned>(std::lround(form_.slider_value(id)));
        if (!prosperolight::host_preferences_save(*host, preferences))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        sync_profile(false);
        return;
    }
    case kHostCommandsReset:
    {
        const auto *host = model_.selected_host();
        if (!host)
            return;
        // Hidden commands come back and every command is back to its defaults.
        prosperolight::host_commands::Store empty;
        const bool reset = prosperolight::host_commands::save(
                               prosperolight::host_commands_path(*host).c_str(), empty) &&
                           prosperolight::host_commands::save(
                               prosperolight::host_commands_path(*host, false).c_str(), empty);
        if (reset)
            toasts_.push(ui::StatusKind::success, i18n::tr("PC command options reset"), "");
        else
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        return;
    }
    case kCodec:
        config.video_codec = static_cast<std::uint32_t>(form_.choice_index(kCodec));
        if (config.video_codec == MOONLIGHT_VIDEO_CODEC_H264 && config.hdr_enabled)
        {
            toast_hdr_off(config.hdr_enabled);
            config.hdr_enabled = MOONLIGHT_HDR_OFF;
        }
        break;
    case kChroma:
        config.chroma_sampling =
            form_.choice_index(kChroma) == 1 ? MOONLIGHT_CHROMA_444 : MOONLIGHT_CHROMA_420;
        break;
    case kHdr:
        config.hdr_enabled = kHdrChoices[std::clamp(form_.choice_index(kHdr), 0, 2)];
        if (config.hdr_enabled && config.video_codec == MOONLIGHT_VIDEO_CODEC_H264)
        {
            config.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
            toast_hevc_selected(config.hdr_enabled);
        }
        break;
    case kBitrate:
        config.bitrate_mbps = static_cast<std::uint32_t>(std::lround(form_.slider_value(kBitrate)));
        break;
    case kPacing:
        if (!moonlight::save_presentation_mode(static_cast<unsigned>(form_.choice_index(kPacing))))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save frame pacing"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    case kVrrTiming:
        if (!moonlight::save_vrr_profile(static_cast<unsigned>(form_.choice_index(kVrrTiming))))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save VRR timing"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    case kVrrReflip:
    case kVrrNearFloor:
    case kVrrHostRequest:
    case kVrrImmediateFlips:
    case kVrrStandardRate:
    {
        const unsigned option = id == kVrrReflip           ? moonlight::kVrrOptionReflipRepeats
                                : id == kVrrNearFloor      ? moonlight::kVrrOptionRepeatNearFloor
                                : id == kVrrImmediateFlips ? moonlight::kVrrOptionImmediateFlips
                                : id == kVrrStandardRate   ? moonlight::kVrrOptionStandardRate
                                                           : moonlight::kVrrOptionRequestHostVrr;
        unsigned options = moonlight::vrr_options() & ~option;
        if (form_.toggle_value(id))
            options |= option;
        if (!moonlight::save_vrr_options(options))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save VRR timing"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    }
    case kGraphWindow:
    case kStatisticsGraphs:
    case kStatisticsAtStart:
    {
        auto preferences = prosperolight::client_preferences();
        const int window = form_.choice_index(kGraphWindow);
        preferences.graph_seconds = window == 0 ? 2 : window == 2 ? 10 : 5;
        preferences.statistics_graphs = form_.toggle_value(kStatisticsGraphs);
        preferences.show_statistics_at_start = form_.toggle_value(kStatisticsAtStart);
        if (!prosperolight::client_preferences_save(preferences))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    }
    case kBitratePreset:
    case kBitrateSuggestions:
    {
        auto preferences = prosperolight::client_preferences();
        if (id == kBitratePreset)
            preferences.bitrate_preset =
                kPresetChoices[std::clamp(form_.choice_index(kBitratePreset), 0, 3)];
        else
            preferences.bitrate_suggestions = form_.toggle_value(kBitrateSuggestions);
        if (!prosperolight::client_preferences_save(preferences))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        sync_profile(false);
        return;
    }
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
    case kDecoderLevel:
    case kDecoderPictures:
    {
        auto preferences = prosperolight::client_preferences();
        preferences.decoder_level_for_fps = form_.toggle_value(kDecoderLevel);
        preferences.decoder_four_pictures = form_.toggle_value(kDecoderPictures);
        if (!prosperolight::client_preferences_save(preferences))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    }
#endif
    case kLogging:
        if (!prosperolight_logs_set_enabled(form_.toggle_value(kLogging)))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save logging"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    case kSpeakerVolume:
        if (!prosperolight::speaker_volume_save(static_cast<unsigned>(
                std::lround(std::clamp(form_.slider_value(kSpeakerVolume), 0.0f,
                                       float(prosperolight::speaker::VolumeMax))))))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    case kBatteryToPc:
        if (!prosperolight::battery_to_pc_save(form_.toggle_value(kBatteryToPc)))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    case kMicPassthrough:
    case kMicVolume:
    {
        prosperolight::MicPreferences mic = prosperolight::mic_preferences();
        if (id == kMicPassthrough)
            mic.enabled = form_.toggle_value(kMicPassthrough);
        else
            mic.volume = static_cast<unsigned>(std::lround(std::clamp(
                form_.slider_value(kMicVolume), 0.0f, float(prosperolight::mic::VolumeMax))));
        if (!prosperolight::mic_preferences_save(mic))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    }
#if PROSPEROLIGHT_UPSCALE
    case kUpscale:
    case kSharpness:
    case kDeband:
    case kSplitPreview:
    {
        namespace scaling = prosperolight::upscaling;
        const auto choice = form_.choice_index(kUpscale);
        if (!scaling::save({scaling::choices[choice],
                            unsigned(std::lround(form_.slider_value(kSharpness))),
                            form_.toggle_value(kDeband), form_.toggle_value(kSplitPreview)}))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    }
#endif
    case kBrightness:
    case kContrast:
    case kSaturation:
    case kTemperature:
    case kPictureReset:
        if (!prosperolight::calibration::save(id == kPictureReset
                                                  ? prosperolight::calibration::Settings{}
                                                  : calibration_from(form_)))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    case kToneMapping:
    case kPeakBrightness:
    {
        const long peak = std::lround(form_.slider_value(kPeakBrightness));
        if (!prosperolight::hdr::save(
                {form_.toggle_value(kToneMapping),
                 peak < long(prosperolight::hdr::kPeakMinimum) ? 0u : unsigned(peak)}))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    }
    case kProfiles:
        profile_result(profiles::set_enabled(form_.choice_index(id) != 0), i18n::tr("Profiles"));
        form_.set_choice(id, profiles::enabled() ? 1 : 0);
        return;
    case kClientIdentity:
        profile_result(profiles::set_own_identity(form_.choice_index(id) != 0),
                       i18n::tr("Client identity"));
        form_.set_choice(id, profiles::own_identity() ? 1 : 0);
        return;
    case kUiSound:
        if (!prosperolight::ui_sound_set_enabled(form_.toggle_value(kUiSound)))
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save menu sounds"),
                         i18n::tr("Try again."));
        sync_settings_from_config();
        return;
    case kAudio:
        config.audio_configuration = form_.choice_index(kAudio) == 2   ? MOONLIGHT_AUDIO_71_SURROUND
                                     : form_.choice_index(kAudio) == 1 ? MOONLIGHT_AUDIO_51_SURROUND
                                                                       : MOONLIGHT_AUDIO_STEREO;
        break;
    case kArea:
        config.display_area = form_.choice_index(kArea) == 1 ? MOONLIGHT_DISPLAY_AREA_FULL
                                                             : MOONLIGHT_DISPLAY_AREA_TV_SAFE;
        break;
    case kVsync:
        config.vsync_enabled = form_.toggle_value(kVsync) ? 1u : 0u;
        break;
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
    case kPipeline:
        config.decoder_pipeline = form_.choice_index(kPipeline) == 1
                                      ? MOONLIGHT_DECODER_PIPELINE_ADAPTIVE
                                      : MOONLIGHT_DECODER_PIPELINE_CLASSIC;
        break;
#endif
#if MOONLIGHT_DECODER_CORES_SELECTABLE
    case kCores:
        config.decoder_cores = static_cast<std::uint32_t>(form_.stepper_value(kCores));
        break;
#endif
    default:
        return;
    }
    model_.SettingsChanged();
    sync_settings_from_config();
    sync_profile(false);
}

// H.264 was chosen, which has neither; `mode` is what the stream had.
void View::toast_hdr_off(unsigned mode)
{
    toasts_.push(ui::StatusKind::info, "H.264",
                 mode == MOONLIGHT_HDR_SDR10
                     ? std::string(i18n::tr("10-bit SDR")) + ": " + i18n::tr("Off")
                     : std::string(i18n::tr("HDR off")));
}

void View::toast_hevc_selected(unsigned mode)
{
    if (mode == MOONLIGHT_HDR_SDR10)
        toasts_.push(ui::StatusKind::info, i18n::tr("10-bit SDR"), "HEVC");
    else
        toasts_.push(ui::StatusKind::info, "HDR", i18n::tr("HEVC selected for HDR"));
}

void View::sync_profile(bool snap)
{
    const moonlight_config_t &config = model_.config();
    const moonlight_backend_snapshot_t &backend = model_.backend();
    const BitrateLimit limit = limit_for(config.stream_fps);
    bitrate_mbps_ = model_.stream_bitrate_mbps();
    const float bitrate = static_cast<float>(bitrate_mbps_);
    const bool pyro = config.video_codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE;
    const bool hevc =
        !pyro && (config.video_codec == MOONLIGHT_VIDEO_CODEC_HEVC || config.hdr_enabled);
    const bool h264 = !pyro && !hevc;
    const bool h264_4k = h264 && config.stream_resolution == MOONLIGHT_STREAM_RESOLUTION_2160P;
    const bool h264_red = h264_4k && config.stream_fps == 120;
    const bool h264_yellow = h264_4k && config.stream_fps == 90;
    const bool h264_60 = h264_4k && config.stream_fps == 60;
    const bool hevc_limits = config.stream_resolution == MOONLIGHT_STREAM_RESOLUTION_2160P && hevc;
    limits_apply_ = pyro || hevc_limits || h264_red || h264_yellow || h264_60;
    const float scale = hevc_limits ? limit.freezes * 1.3f : 1000.0f;
    headroom_.label = limits_apply_ ? i18n::tr("Decoder load") : i18n::tr("Requested bitrate");
    headroom_.style.value_scale = scale;
    headroom_.style.warning_at = pyro                      ? 0.500001f
                                 : h264_red || h264_yellow ? 0.0f
                                 : h264_60                 ? 0.080001f
                                 : hevc_limits             ? (limit.smooth + 2.0f) / scale
                                                           : 2.0f;
    headroom_.style.danger_at = pyro          ? 0.7f
                                : h264_red    ? 0.0f
                                : h264_60     ? 0.080001f
                                : hevc_limits ? limit.freezes / scale
                                              : 2.0f;
    headroom_.style.zone_strip = limits_apply_;
    headroom_.set_value(std::min(bitrate / scale, 1.0f), snap);

    const bool fast = config.stream_fps > MOONLIGHT_STREAM_FPS_60;
    std::vector<ui::DetailItem> items;
    std::uint32_t output_height = 0;
    moonlight_output_size(config.output_resolution, config.stream_resolution, nullptr,
                          &output_height);
    const char *signal = output_height == 2160   ? i18n::tr("4K")
                         : output_height == 1440 ? "1440p"
                                                 : "1080p";
    tv_output_ = std::string(signal) + (fast ? " · 119.88 Hz" : " · 59.94 Hz");
    items.push_back({i18n::tr("TV output"), tv_output_});
    items.push_back({i18n::tr("Codec"), pyro ? codec_name(config)
                                        : config.hdr_enabled == MOONLIGHT_HDR_ON
                                            ? "HEVC Main10, HDR10"
                                        : config.hdr_enabled ? "HEVC Main10, SDR"
                                        : hevc               ? "HEVC Main"
                                                             : "H.264 High"});
    items.push_back({i18n::tr("Sound"), config.audio_configuration == MOONLIGHT_AUDIO_71_SURROUND
                                            ? i18n::tr("7.1 surround, 48 kHz")
                                        : config.audio_configuration == MOONLIGHT_AUDIO_51_SURROUND
                                            ? i18n::tr("5.1 surround, 48 kHz")
                                            : i18n::tr("Stereo, 48 kHz")});
    profile_details_.set_items(std::move(items));

    const bool online = model_.backend_valid() && backend.online;
    const bool no_hdr = online && !pyro && config.hdr_enabled && !backend.main10_supported;
    const bool no_hevc = online && hevc && !backend.hevc_supported;
    const auto selected_profile = moonlight::resolve_stream_profile(
        config.video_codec, config.chroma_sampling, config.hdr_enabled);
    const bool no_pyro =
        online && pyro && !(backend.pyrowave_profiles & selected_profile.capability);
    char text[2048];
    if (no_hdr || no_hevc || no_pyro)
    {
        warning_.title = no_pyro  ? i18n::tr("PyroWave profile unavailable")
                         : no_hdr ? (config.hdr_enabled == MOONLIGHT_HDR_SDR10
                                         ? i18n::tr("This PC cannot encode 10-bit video")
                                         : i18n::tr("This PC cannot encode HDR"))
                                  : i18n::tr("This PC cannot encode HEVC");
        std::snprintf(text, sizeof(text),
                      i18n::tr("%s does not advertise it. The stream will not start."),
                      backend.name[0] ? backend.name : i18n::tr("The PC"));
    }
    else
    {
        warning_.title = i18n::tr("Decoder load recommendation");
        if (pyro)
            std::snprintf(text, sizeof(text), "%s", i18n::tr(kPyroWaveAdapterAdvice));
        else if (h264_red)
            std::snprintf(
                text, sizeof(text), "%s",
                i18n::tr("H.264 4K120 can drop frames at any bitrate. Lower the frame rate or "
                         "use HEVC/PyroWave."));
        else if (h264_yellow)
            std::snprintf(text, sizeof(text), "%s",
                          i18n::tr("H.264 4K90 may drop frames at any bitrate."));
        else if (h264_60)
            std::snprintf(text, sizeof(text), "%s",
                          i18n::tr("Smooth up to 80 Mbps at 4K60. Above 80 Mbps the picture "
                                   "may stutter."));
        else
            std::snprintf(text, sizeof(text),
                          i18n::tr("Smooth up to %.0f Mbps. Above %.0f Mbps the picture "
                                   "freezes about once a second."),
                          static_cast<double>(limit.smooth), static_cast<double>(limit.freezes));
    }
    warning_.body = text;
    const bool warn = no_pyro || no_hdr || no_hevc || (pyro && bitrate > 500.0f) || h264_red ||
                      h264_yellow || (h264_60 && bitrate > 80.0f) ||
                      (hevc_limits && bitrate > limit.smooth);
    warning_.set_shown(warn, snap);

    const char *const kShort[] = {"720p", "1080p", "1440p", i18n::tr("4K")};
    const std::string range = config.hdr_enabled == MOONLIGHT_HDR_ON ? i18n::tr("  \xC2\xB7  HDR")
                              : config.hdr_enabled == MOONLIGHT_HDR_SDR10
                                  ? std::string("  \xC2\xB7  ") + i18n::tr("10-bit SDR")
                                  : std::string();
    char chip[96];
    std::snprintf(chip, sizeof(chip), "%s  \xC2\xB7  %u FPS%s",
                  kShort[resolution_choice_index(config.stream_resolution)], config.stream_fps,
                  range.c_str());
    profile_.label = chip;
    sync_selected_stream();
}

// The glass page takes its colours from the selected app's poster on the
// Games screen, and from the theme everywhere else.
void View::apply_ambient(bool snap)
{
    Color targets[4] = {theme_.backdrop.colors[0], theme_.backdrop.colors[1],
                        theme_.backdrop.colors[2], theme_.backdrop.colors[3]};
    const moonlight_backend_snapshot_t &backend = model_.backend();
    if (screen_ == 1 && model_.selected_app() < backend.app_count)
    {
        if (const Artwork *art = artwork(backend.apps[model_.selected_app()].id))
        {
            targets[1] = gfx::mix(targets[1], art->palette.dark, 0.5f);
            targets[2] = gfx::mix(targets[2], art->palette.mid, 0.6f);
            targets[3] = gfx::mix(targets[3], art->palette.accent, 0.6f);
        }
    }
    for (int i = 0; i < 4; ++i)
    {
        if (snap)
            ambient_[i].snap(targets[i]);
        else
            ambient_[i].target(targets[i]);
    }
}

// Posters are fetched for the rows on screen and the one after them.
void View::request_artwork()
{
    const moonlight_backend_snapshot_t &backend = model_.backend();
    if (screen_ != 1 || backend.app_count == 0)
        return;
    const std::vector<unsigned> &shown = model_.shown_apps();
    const unsigned shown_count = static_cast<unsigned>(shown.size());
    const unsigned row = model_.selected_position() / kColumns;
    const unsigned first = row * kColumns;
    const unsigned last = std::min(shown_count, first + 2 * kColumns);
    for (unsigned position = first; position < last; ++position)
    {
        const int app_id = backend.apps[shown[position]].id;
        if (!artwork(app_id))
            model_.RequestArtwork(app_id);
    }
    while (artwork_.size() > kPostersKept)
    {
        // The poster whose row is farthest from the selected one goes first; one
        // whose app left the list is farther than any.
        std::size_t farthest = 0;
        unsigned distance = 0;
        for (std::size_t at = 0; at < artwork_.size(); ++at)
        {
            unsigned rows = UINT_MAX;
            for (unsigned position = 0; position < shown_count; ++position)
            {
                if (backend.apps[shown[position]].id == artwork_[at].app_id)
                {
                    const unsigned its_row = position / kColumns;
                    rows = its_row > row ? its_row - row : row - its_row;
                    break;
                }
            }
            if (rows >= distance)
            {
                distance = rows;
                farthest = at;
            }
        }
        const int app_id = artwork_[farthest].app_id;
        released_.push_back(artwork_[farthest].texture);
        artwork_.erase(artwork_.begin() + static_cast<std::ptrdiff_t>(farthest));
        model_.ForgetArtwork(app_id);
        const ui::CardItem plain;
        for (int index = 0; index < static_cast<int>(apps_.items().size()); ++index)
        {
            ui::CardItem &item = apps_.item(index);
            if (item.tag == app_id)
            {
                item.texture = plain.texture;
                item.image_aspect = plain.image_aspect;
                item.accent = plain.accent;
            }
        }
    }
}

void View::show(int screen, ui::Feedback *feedback)
{
    if (screen == screen_)
        return;
    prosperolight_debug_line("screen", "%d -> %d (0 PCs, 1 Games, 2 Settings, 3 About)", screen_,
                             screen);
    if (screen == 2)
    {
        menu_.origin = screen_;
        menu_.language_picker = false;
        menu_.detail = false;
        menu_.direct = false;
        sync_settings_from_config();
    }
    close_game_page();
    screen_ = screen;
    screen_age_ = 0.0f;
    tabs_.set_active(screen, feedback == nullptr);
    if (screen_ == 0)
        hosts_.enter();
    else if (screen_ == 1)
        apps_.enter();
    apply_ambient(false);
}

// ---- input ---------------------------------------------------------------

void View::update(const InputFrame &input, float dt, ui::Feedback &feedback)
{
    age_ += dt;
    clock_ += dt;
    screen_age_ += dt;
    ui::set_key_names(prosperolight::keyboard::last_used);

    if (!welcomed_)
    {
        welcomed_ = true;
        feedback.play(first_start_ ? audio::Cue::welcome : audio::Cue::resume);
    }

    for (const Notice &notice : model_.TakeNotices())
        toasts_.push(toast_kind(notice.kind), notice.title, notice.body,
                     notice.seconds > 0.0f              ? notice.seconds
                     : notice.kind == NoticeKind::error ? 7.0f
                                                        : 4.0f);
    if (!pending_error_.empty() && age_ > 0.6f)
    {
        show(1, nullptr);
        toasts_.push(ui::StatusKind::danger, i18n::tr("The stream ended"), pending_error_, 10.0f);
        pending_error_.clear();
    }
    if (idle_toast_ && (input.pressed != 0 || !input.text.empty() || input.nav != Direction::none))
    {
        toasts_.dismiss(idle_toast_);
        idle_toast_ = 0;
    }
    if (pending_idle_ && age_ > 0.6f)
    {
        char body[128];
        std::snprintf(body, sizeof(body), i18n::tr("No input for %u minutes."), pending_idle_);
        show(1, nullptr);
        idle_toast_ = toasts_.push(ui::StatusKind::info, i18n::tr("The stream ended"), body, -1.0f);
        pending_idle_ = 0;
    }
    if (model_.revision() != seen_revision_)
        sync();

    const bool pairing = model_.pairing();
    if (pairing && !pair_timer_started_)
    {
        pair_timer_.start(static_cast<float>(MOONLIGHT_BACKEND_PAIR_TIMEOUT_SECONDS));
        feedback.play(audio::Cue::modal_open);
    }
    else if (!pairing && pair_timer_started_)
    {
        feedback.play(audio::Cue::modal_close);
    }
    pair_timer_started_ = pairing;
    if (pairing)
    {
        pair_timer_.set_remaining(model_.pairing_seconds_left());
        pin_.set_value(model_.pairing_pin());
    }

    // A newer release waits for a quiet moment: no other question is open.
    UpdateOffer offered;
    ConnectionCheck checked;
    NetworkTest tested;
    if ((quiet() || network_dialog_.is_open()) && model_.TakeNetworkTest(&tested))
        open_network_result(tested, feedback);
    else if (quiet() && bitrate_offer_.pending())
        open_bitrate_offer(feedback);
    else if (quiet() && model_.TakeConnectionCheck(&checked))
        open_connection_check(checked, feedback);
    else if (quiet() && model_.TakeUpdateOffer(&offered))
    {
        update_offer_ = offered;
        // The notes as an article: list items, callouts, headings and text.
        std::vector<ui::TextBlock> blocks;
        std::size_t at = 0;
        const std::string &notes = update_offer_.notes;
        while (at < notes.size())
        {
            std::size_t end = notes.find('\n', at);
            if (end == std::string::npos)
                end = notes.size();
            const std::string line = notes.substr(at, end - at);
            at = end + 1;
            if (line.find_first_not_of(" \t\r") == std::string::npos)
                continue;
            const auto starts = [&line](const char *prefix) { return line.rfind(prefix, 0) == 0; };
            const char last = line.back();
            if (starts("- "))
                blocks.push_back(ui::TextBlock::bullet(line.substr(2)));
            else if (starts(i18n::tr("Warning:")) || starts(i18n::tr("Caution:")) ||
                     starts(i18n::tr("Important:")) || starts(i18n::tr("Note:")) ||
                     starts(i18n::tr("Tip:")))
                blocks.push_back(ui::TextBlock::quote(line));
            else if (line.size() <= 60 && last != '.' && last != ':' && last != '!' &&
                     last != '?' && last != ',' && last != ';')
                blocks.push_back(ui::TextBlock::heading(line, 2));
            else
                blocks.push_back(ui::TextBlock::paragraph(line));
        }
        if (!blocks.empty() && update_offer_.notes_truncated)
            blocks.push_back(ui::TextBlock::paragraph(
                i18n::tr("The rest is on the app's page on prosperostore.net.")));
        update_notes_.set_content(std::move(blocks));
        open_update_offer(feedback, false);
    }

    if (update_ui_ != UpdateUi::hidden)
    {
        update_modal(input, dt, feedback);
    }
    else if (launching_)
    {
        launch_age_ += dt;
        // A forwarded launch hands over the connecting screen itself: only once it is fully there.
        if (launch_age_ >= kLaunchSeconds && (!forwarding_ || loader_.opacity() > 0.99f))
            start_stream_ = true;
    }
    else if (host_prompt_.is_open())
    {
        if (host_prompt_.handle(input, feedback) == ui::Event::activated)
        {
            std::string error;
            const std::string text = host_prompt_.text();
            if (model_.AddHost(text.c_str(), &error))
            {
                feedback.play(audio::Cue::saved);
            }
            else
            {
                host_prompt_.open(feedback, text);
                host_prompt_.field.set_error(error);
            }
        }
    }
    else if (port_prompt_.is_open())
    {
        if (port_prompt_.handle(input, feedback) == ui::Event::activated)
        {
            std::string error;
            const std::string text = port_prompt_.text();
            if (model_.SetPort(text.c_str(), &error))
            {
                feedback.play(audio::Cue::saved);
            }
            else
            {
                port_prompt_.open(feedback, text);
                port_prompt_.field.set_error(error);
            }
        }
    }
    else if (console_name_prompt_.is_open())
    {
        const auto event = console_name_prompt_.handle(input, feedback);
        if (event == ui::Event::activated)
        {
            const std::string text = console_name_prompt_.text();
            const bool valid = console_name_valid(text.c_str());
            if (valid && model_.SetConsoleName(text.c_str()))
            {
                feedback.play(audio::Cue::saved);
            }
            else
            {
                console_name_prompt_.open(feedback, text);
                console_name_prompt_.field.set_error(
                    valid ? i18n::tr("Could not save client settings")
                          : console_name_prompt_.style.empty_error);
            }
        }
        else if (event == ui::Event::refused && console_name_prompt_.field.full() &&
                 input.nav == Direction::none)
            console_name_prompt_.field.set_error(console_name_prompt_.style.empty_error);
    }
    else if (one_time_pin_prompt_.is_open())
    {
        if (one_time_pin_prompt_.handle(input, feedback) == ui::Event::activated)
        {
            const std::string text = one_time_pin_prompt_.text();
            if (one_time_pin_valid(text.c_str()))
            {
                passphrase_prompt_.open(feedback);
            }
            else
            {
                one_time_pin_prompt_.open(feedback, text);
                one_time_pin_prompt_.field.set_error(one_time_pin_prompt_.style.empty_error);
            }
        }
    }
    else if (passphrase_prompt_.is_open())
    {
        const auto event = passphrase_prompt_.handle(input, feedback);
        if (event == ui::Event::activated)
        {
            const std::string text = passphrase_prompt_.text();
            if (one_time_passphrase_valid(text.c_str()))
            {
                model_.StartPairing(one_time_pin_prompt_.text().c_str(), text.c_str());
            }
            else
            {
                passphrase_prompt_.open(feedback, text);
                passphrase_prompt_.field.set_error(passphrase_prompt_.style.empty_error);
            }
        }
        if (!passphrase_prompt_.is_open())
        {
            one_time_pin_prompt_.field.clear();
            passphrase_prompt_.field.clear();
        }
    }
    else if (switch_dialog_.is_open())
    {
        if (switch_dialog_.handle(input, feedback) == ui::Event::activated &&
            launch_target_matches())
        {
            if (switch_dialog_.choice() == 1 && model_.RequestStream())
            {
                confirmed_app_ = running_at_prompt_;
                begin_stream(feedback);
            }
            else if (switch_dialog_.choice() == 2 &&
                     model_.backend().current_app_id == running_at_prompt_)
            {
                const auto &apps = model_.backend().apps;
                for (unsigned i = 0; i < apps.size(); ++i)
                    if (apps[i].id == running_at_prompt_)
                    {
                        model_.SelectApp(i);
                        launch(feedback);
                        break;
                    }
            }
        }
    }
    else if (unpair_dialog_.is_open())
    {
        if (unpair_dialog_.handle(input, feedback) == ui::Event::activated &&
            unpair_dialog_.choice() == 1)
            model_.Unpair();
    }
    else if (bitrate_dialog_.is_open())
    {
        const ui::Event event = bitrate_dialog_.handle(input, feedback);
        const bool accepted = event == ui::Event::activated && bitrate_dialog_.choice() == 1;
        if (accepted && model_.SaveSuggestedBitrate(bitrate_offer_))
        {
            feedback.play(audio::Cue::saved);
            sync_settings_from_config();
        }
        else if (accepted)
            toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                         i18n::tr("Try again."));
        if (!bitrate_dialog_.is_open())
        {
            prosperolight_debug_line("bitrate", "suggestion %s",
                                     accepted ? "accepted" : "declined");
            bitrate_offer_ = {};
        }
    }
    else if (check_dialog_.is_open())
    {
        check_dialog_.handle(input, feedback);
    }
    else if (network_dialog_.is_open())
    {
        ui::DialogContent now = network_progress();
        if (now.body != network_dialog_.content().body)
            network_dialog_.set_content(std::move(now));
        network_dialog_.handle(input, feedback);
        if (!network_dialog_.is_open())
            model_.CancelNetworkTest();
        else if (!model_.testing_network())
            network_dialog_.dismiss(); // the request was dropped: nothing will answer
    }
    else if (sleep_dialog_.is_open())
    {
        const moonlight_config_host_t *host = model_.selected_host();
        // A search can replace the PC while the question is on screen.
        if (sleep_dialog_.handle(input, feedback) == ui::Event::activated &&
            sleep_dialog_.choice() == 1 && host && sleep_host_ == host->address &&
            sleep_port_ == moonlight_config_host_port(host))
            model_.SleepSelectedHost(sleep_app_);
    }
    else if (pairing)
    {
        // Sunshine holds the request until the PIN is typed or it times out.
    }
    else if (copy_from_.is_open())
    {
        if (copy_from_.handle(input, feedback) == ui::Event::changed && copy_from_.index() > 0)
            profile_result(profiles::copy_settings(source_ids_[copy_from_.index() - 1]),
                           i18n::tr("Copy settings from"));
    }
    else if (reset_dialog_.is_open())
    {
        if (reset_dialog_.handle(input, feedback) == ui::Event::activated &&
            reset_dialog_.choice() == 1)
        {
            if (game_page_)
                reset_game_settings();
            else
                apply_setting(form_.focus_id());
        }
    }
    else if (search_prompt_.is_open())
    {
        if (search_prompt_.handle(input, feedback) == ui::Event::activated)
            model_.SetSearch(search_prompt_.text());
    }
    else if (app_menu_.is_open())
    {
        const ui::Event event = app_menu_.handle(input, feedback);
        if (event == ui::Event::activated || event == ui::Event::changed)
            run_app_menu(app_menu_.items()[static_cast<std::size_t>(app_menu_.focus())].tag,
                         feedback);
    }
    else if (input.is_pressed(Action::page_next) || input.is_pressed(Action::page_prev))
    {
        const int direction = input.is_pressed(Action::page_next) ? 1 : -1;
        const int next = (screen_ + direction + kScreens) % kScreens;
        feedback.play(audio::Cue::tab, 1.0f + 0.04f * static_cast<float>(next));
        show(next, &feedback);
    }
    else if (input.is_pressed(Action::menu) && screen_ != 2)
    {
        feedback.play(audio::Cue::tab, 1.08f);
        show(2, &feedback);
    }
    else if (screen_ == 1 && game_page_)
    {
        update_game_page(input, feedback);
    }
    else if (input.is_pressed(Action::north) && screen_ == 1 && !apps_.items().empty())
    {
        open_app_menu(feedback);
    }
    else if (input.is_pressed(Action::north) && screen_ == 1 && no_matches())
    {
        search_prompt_.open(feedback, model_.search());
    }
    else if (input.is_pressed(Action::north))
    {
        feedback.play(audio::Cue::select, 1.1f);
        model_.Refresh(true);
    }
    else if (input.is_pressed(Action::west) && (screen_ == 1 || model_.backend().current_app_id))
    {
        feedback.play(audio::Cue::select, 0.92f);
        model_.StopApp();
    }
    else if (screen_ == 2)
    {
        update_settings(input, feedback);
    }
    else if (input.is_pressed(Action::back) && screen_ == 1 && !model_.search().empty())
    {
        feedback.play(audio::Cue::back);
        model_.SetSearch({});
    }
    else if (input.is_pressed(Action::back) && screen_ != 0)
    {
        feedback.play(audio::Cue::back);
        show(0, &feedback);
    }
    else if (screen_ == 0)
    {
        update_hosts(input, feedback);
    }
    else if (screen_ == 1)
    {
        update_games(input, feedback);
    }
    request_artwork();

    layout_actions();

    // ---- animation ----
    tabs_.update(dt);
    status_.update(dt);
    profile_.update(dt);
    hosts_.update(dt);
    host_details_.update(dt);
    open_games_.update(dt);
    host_actions_.update(dt);
    remove_.update(dt);
    empty_.update(dt);
    searching_.update(dt);
    apps_.update(dt);
    start_.update(dt);
    stop_.update(dt);
    shelf_.update(dt);
    app_menu_.update(dt);
    search_prompt_.update(dt);
    no_apps_.update(dt);
    loading_apps_.update(dt);
    form_.update(dt);
    game_form_.update(dt);
    copy_from_.update(dt);
    reset_dialog_.update(dt);
    files_.update(dt);
    headroom_.update(dt);
    profile_details_.update(dt);
    warning_.update(dt);
    pin_.update(dt);
    pair_timer_.update(dt);
    port_prompt_.update(dt);
    host_prompt_.update(dt);
    console_name_prompt_.update(dt);
    one_time_pin_prompt_.update(dt);
    passphrase_prompt_.update(dt);
    unpair_dialog_.update(dt);
    switch_dialog_.update(dt);
    bitrate_dialog_.update(dt);
    check_dialog_.update(dt);
    sleep_dialog_.update(dt);
    network_dialog_.update(dt);
    update_dialog_.update(dt);
    update_ring_.update(dt);
    update_fade_.target =
        update_ui_ == UpdateUi::working || update_ui_ == UpdateUi::closing ? 1.0f : 0.0f;
    update_fade_.update(dt, 14.0f);
    update_notes_.update(dt);
    update_notes_fade_.target = update_ui_ == UpdateUi::notes ? 1.0f : 0.0f;
    update_notes_fade_.update(dt, 14.0f);
    toasts_.update(dt, feedback);
    pair_fade_.target = pairing ? 1.0f : 0.0f;
    pair_fade_.update(dt, 14.0f);
    loader_.update(dt);
    for (ui::SpringColor &colour : ambient_)
        colour.update(dt, 4.0f);
}

bool View::text_open() const
{
    return host_prompt_.is_open() || port_prompt_.is_open() || console_name_prompt_.is_open() ||
           one_time_pin_prompt_.is_open() || passphrase_prompt_.is_open() ||
           search_prompt_.is_open();
}

bool View::quiet() const
{
    return update_ui_ == UpdateUi::hidden && !launching_ && !forwarding_ && !model_.pairing() &&
           age_ > 0.8f && !text_open() && !unpair_dialog_.is_open() && !switch_dialog_.is_open() &&
           !reset_dialog_.is_open() && !copy_from_.is_open() && !bitrate_dialog_.is_open() &&
           !check_dialog_.is_open() && !sleep_dialog_.is_open() && !network_dialog_.is_open() &&
           !app_menu_.is_open();
}

void View::open_bitrate_offer(ui::Feedback &feedback)
{
    const moonlight::BitrateSuggestion &suggestion = bitrate_offer_.suggestion;
    const moonlight_config_host_t *host = model_.FindHost(bitrate_offer_.host, bitrate_offer_.port);
    const char *single_slice =
        bitrate_offer_.single_slice
            ? i18n::tr("The PC sends each frame as one slice, which is slow to decode. Try a "
                       "lower bitrate or another encoder on the PC, such as NVENC.")
            : nullptr;
    if (!host || model_.session_only() || !suggestion.suggested_mbps ||
        !prosperolight::client_preferences().bitrate_suggestions)
    {
        // Nothing to ask: only say why the stream was slow.
        if (single_slice)
        {
            ui::DialogContent content;
            content.icon = ui::StatusKind::warning;
            content.title = i18n::tr("The PS5's decoder limited this stream.");
            content.body = single_slice;
            content.buttons = {{i18n::tr("Close"), ui::ButtonKind::primary}};
            check_dialog_.open(std::move(content), feedback);
        }
        bitrate_offer_ = {};
        return;
    }
    char current[128], suggested[128];
    std::snprintf(current, sizeof(current), i18n::tr("Current: %u Mbps"), suggestion.current_mbps);
    std::snprintf(suggested, sizeof(suggested), i18n::tr("Suggested: %u Mbps"),
                  suggestion.suggested_mbps);
    ui::DialogContent content;
    content.icon = ui::StatusKind::question;
    content.title = suggestion.reason == moonlight::BitrateReason::Network
                        ? i18n::tr("The network limited this stream.")
                    : suggestion.reason == moonlight::BitrateReason::Decoder
                        ? i18n::tr("The PS5's decoder limited this stream.")
                        : i18n::tr("This stream ran well. A higher bitrate may look better.");
    content.body = (!bitrate_offer_.app_name.empty() ? bitrate_offer_.app_name
                    : host->name[0]                  ? std::string(host->name)
                                                     : std::string(host->address)) +
                   " \xC2\xB7 " + short_codec_name(suggestion.codec) + "\n" + current + "\n" +
                   suggested;
    if (single_slice)
        content.body += std::string("\n") + single_slice;
    content.buttons = {{i18n::tr("Not now")},
                       {bitrate_offer_.app_name.empty() ? i18n::tr("Use for this PC")
                                                        : i18n::tr("Use for this game"),
                        ui::ButtonKind::primary}};
    bitrate_dialog_.open(std::move(content), feedback);
}

void View::open_connection_check(const ConnectionCheck &check, ui::Feedback &feedback)
{
    const moonlight_connection_check_t &result = check.result;
    ui::DialogContent content;
    content.icon = ui::StatusKind::warning;
    if (!result.http_answers)
    {
        content.icon = ui::StatusKind::danger;
        content.title = i18n::tr("The PC is not answering");
    }
    else if (!result.https_answers)
        content.title = i18n::tr("HTTPS is not answering");
    else if (result.pairing == MOONLIGHT_CHECK_PAIRING_INVALID)
        content.title = i18n::tr("The PC no longer accepts this pairing");
    else if (result.pairing == MOONLIGHT_CHECK_PAIRING_NONE)
        content.title = i18n::tr("This PC is not paired");
    else if (result.pairing == MOONLIGHT_CHECK_PAIRING_UNKNOWN)
        content.title = i18n::tr("Pairing could not be checked");
    else
    {
        content.icon = ui::StatusKind::success;
        content.title = i18n::tr("The connection works");
    }
    const auto port = [](const char *name, unsigned number, bool answers)
    {
        return std::string(name) + " " + std::to_string(number) + ": " +
               (answers ? i18n::tr("Answering") : i18n::tr("Not answering")) + "\n";
    };
    content.body = check.name + "\n" + port("HTTP", result.http_port, result.http_answers) +
                   port("HTTPS", result.https_port, result.https_answers) + i18n::tr("Pairing") +
                   ": " +
                   (result.pairing == MOONLIGHT_CHECK_PAIRING_VALID ? i18n::tr("Valid")
                    : result.pairing == MOONLIGHT_CHECK_PAIRING_INVALID
                        ? i18n::tr("Pair again to use this PC.")
                    : result.pairing == MOONLIGHT_CHECK_PAIRING_NONE ? i18n::tr("Not paired yet")
                                                                     : i18n::tr("Unknown"));
    if (result.answers)
    {
        char times[96];
        std::snprintf(times, sizeof(times), ": %.1f ms (%.1f\xE2\x80\x93%.1f ms)",
                      result.average_us / 1000.0, result.minimum_us / 1000.0,
                      result.maximum_us / 1000.0);
        content.body += std::string("\n") + i18n::tr("Response time") + times;
    }
    if (result.answers < result.requests)
        content.body += std::string("\n") + i18n::tr("Requests answered") + ": " +
                        std::to_string(result.answers) + " / " + std::to_string(result.requests);
    content.buttons = {{i18n::tr("Close"), ui::ButtonKind::primary}};
    check_dialog_.open(std::move(content), feedback);
}

ui::DialogContent View::network_progress() const
{
    ui::DialogContent content;
    content.icon = ui::StatusKind::info;
    content.title = i18n::tr("Testing the network");
    char trying[128];
    std::snprintf(trying, sizeof(trying),
                  model_.network_test_confirming() ? i18n::tr("Confirming %u Mbps")
                                                   : i18n::tr("Trying %u Mbps"),
                  model_.network_test_mbps());
    content.body = std::string(model_.network_test_mbps() ? trying : i18n::tr("Checking")) + "\n" +
                   i18n::tr("This takes about 30 seconds and changes nothing.");
    content.buttons = {{i18n::tr("Cancel"), ui::ButtonKind::primary}};
    return content;
}

void View::open_network_result(const NetworkTest &test, ui::Feedback &feedback)
{
    network_dialog_.dismiss();
    ui::DialogContent content;
    content.icon = ui::StatusKind::warning;
    content.title = i18n::tr("The network test did not finish");
    content.buttons = {{i18n::tr("Close"), ui::ButtonKind::primary}};
    switch (test.outcome)
    {
    case MOONLIGHT_NETWORK_DONE:
    {
        char text[256];
        std::snprintf(text, sizeof(text), i18n::tr("%u Mbps is reliable on this network"),
                      test.mbps);
        content.icon = ui::StatusKind::success;
        content.title = text;
        std::snprintf(text, sizeof(text), i18n::tr("Current: %u Mbps"), test.current_mbps);
        content.body = test.name + " \xC2\xB7 " + short_codec_name(MOONLIGHT_VIDEO_CODEC_PYROWAVE) +
                       "\n" + text;
        if (test.mbps > moonlight::smooth_bitrate_limit(MOONLIGHT_VIDEO_CODEC_PYROWAVE, 0, 0))
            content.body +=
                std::string("\n") + i18n::tr("The PS5 may not decode this much smoothly at 4K.");
        if (test.mbps == test.current_mbps)
            break;
        bitrate_offer_ = {};
        bitrate_offer_.host = test.host;
        bitrate_offer_.port = test.port;
        bitrate_offer_.suggestion.codec = MOONLIGHT_VIDEO_CODEC_PYROWAVE;
        bitrate_offer_.suggestion.current_mbps = test.current_mbps;
        bitrate_offer_.suggestion.suggested_mbps = test.mbps;
        content.buttons = {{i18n::tr("Not now")},
                           {i18n::tr("Use for this PC"), ui::ButtonKind::primary}};
        bitrate_dialog_.open(std::move(content), feedback);
        return;
    }
    case MOONLIGHT_NETWORK_UNRELIABLE:
        content.title = i18n::tr("No reliable bitrate was found");
        content.body = i18n::tr("Packets were lost or late at every bitrate. Use a wired "
                                "connection and try again.");
        break;
    case MOONLIGHT_NETWORK_CANCELLED:
        toasts_.push(ui::StatusKind::info, i18n::tr("Network test cancelled"),
                     i18n::tr("Nothing was changed."));
        return;
    case MOONLIGHT_NETWORK_BLOCKED:
        content.body = i18n::tr("The PC answers, but its test packets do not arrive. A firewall or "
                                "router may block UDP.");
        break;
    case MOONLIGHT_NETWORK_BUSY:
        content.body = i18n::tr("The PC is streaming or being tested. Try again when it is free.");
        break;
    case MOONLIGHT_NETWORK_UNSUPPORTED:
        content.body = i18n::tr("This PC does not offer the network test.");
        break;
    default:
        content.body = i18n::tr("The PC stopped answering. Check its connection and try again.");
        break;
    }
    check_dialog_.open(std::move(content), feedback);
}

// Asks before putting the selected PC to sleep, or says why it cannot be done.
void View::ask_sleep(ui::Feedback &feedback)
{
    const moonlight_config_host_t *host = model_.selected_host();
    if (!host || !model_.can_sleep_selected())
        return;
    const moonlight_backend_snapshot_t &backend = model_.backend();
    ui::DialogContent content;
    if (!(backend.host_capabilities & MOONLIGHT_BACKEND_HOST_SLEEP_SUPPORTED))
    {
        content.icon = ui::StatusKind::info;
        content.title = i18n::tr("This PC cannot sleep");
        content.buttons = {{i18n::tr("Close"), ui::ButtonKind::primary}};
    }
    else if (!(backend.host_capabilities & MOONLIGHT_BACKEND_HOST_SLEEP_ALLOWED))
    {
        content.icon = ui::StatusKind::info;
        content.title = i18n::tr("This PS5 may not put the PC to sleep");
        content.body = i18n::tr("In Vibepollo's web page, open Devices, edit this PS5 and turn on "
                                "\"Allow this device to put the PC to sleep\".");
        content.buttons = {{i18n::tr("Close"), ui::ButtonKind::primary}};
    }
    else
    {
        char text[512];
        std::snprintf(text, sizeof(text), i18n::tr("Put %s to sleep?"),
                      backend.name[0] ? backend.name
                      : host->name[0] ? host->name
                                      : host->address);
        content.icon = ui::StatusKind::question;
        content.title = text;
        sleep_host_ = host->address;
        sleep_port_ = moonlight_config_host_port(host);
        sleep_app_ = backend.current_app_id;
        if (sleep_app_)
        {
            const HostStatus status = model_.host_status(static_cast<unsigned>(host_focus()));
            std::snprintf(text, sizeof(text),
                          i18n::tr("%s is running. Quitting it loses unsaved progress."),
                          status.running[0] ? status.running : i18n::tr("An app"));
            content.body = text;
            content.buttons = {{i18n::tr("Cancel")},
                               {i18n::tr("Quit game and sleep"), ui::ButtonKind::primary, true}};
        }
        else
        {
            if (moonlight_wol_mac_is_valid(host->mac))
                content.body = i18n::tr("You can wake it from this page.");
            content.buttons = {{i18n::tr("Cancel")}, {i18n::tr("Sleep"), ui::ButtonKind::primary}};
        }
        sleep_dialog_.open(std::move(content), feedback);
        return;
    }
    check_dialog_.open(std::move(content), feedback);
}

void View::update_hosts(const InputFrame &input, ui::Feedback &feedback)
{
    if (model_.config().host_count == 0 && input.is_pressed(Action::confirm))
    {
        host_prompt_.open(feedback);
        return;
    }
    if (host_zone_ != 0 && (input.nav == Direction::up || input.nav == Direction::down) &&
        !host_action_rects_.empty())
    {
        // Open games, the group's actions, then Remove.
        const int last = static_cast<int>(host_action_rects_.size()) - 1;
        const int current = host_zone_ == 1   ? 0
                            : host_zone_ == 3 ? last
                                              : host_actions_.focus() + 1;
        const Rect from = host_action_rects_[current];
        int target = -1;
        float best = 1e9f;
        for (int i = 0; i <= last; ++i)
        {
            const Rect r = host_action_rects_[i];
            const float dy = r.cy() - from.cy();
            if ((input.nav == Direction::up && dy < -1.0f) ||
                (input.nav == Direction::down && dy > 1.0f))
            {
                const float score = std::abs(dy) * 1000.0f + std::abs(r.cx() - from.cx());
                if (score < best)
                {
                    best = score;
                    target = i;
                }
            }
        }
        if (target >= 0)
        {
            if (target > 0 && target < last)
                host_actions_.set_focus(target - 1, false);
            set_host_zone(target == 0 ? 1 : target == last ? 3 : 2, feedback);
            return;
        }
    }
    switch (host_zone_)
    {
    case 0:
        if (input.nav == Direction::right && on_host())
        {
            set_host_zone(1, feedback);
            break;
        }
        switch (hosts_.handle(input, feedback))
        {
        case ui::Event::moved:
            if (on_host())
                model_.SelectHost(static_cast<unsigned>(host_focus()));
            sync_host_panel();
            break;
        case ui::Event::activated:
            if (on_host())
                primary_host_action(feedback);
            else
                host_prompt_.open(feedback);
            break;
        default:
            break;
        }
        break;
    case 1:
        if (input.nav == Direction::left)
            set_host_zone(0, feedback);
        else if (input.nav == Direction::right)
            set_host_zone(2, feedback);
        else if (open_games_.handle(input, feedback) == ui::Event::activated)
            primary_host_action(feedback);
        break;
    case 2:
    {
        const ui::Event event = host_actions_.handle(input, feedback);
        if (event == ui::Event::activated)
        {
            const moonlight_config_host_t *host = model_.selected_host();
            if (host_actions_.focus() == 0)
            {
                char port[8];
                std::snprintf(port, sizeof(port), "%u", moonlight_config_host_port(host));
                port_prompt_.field.set_label(
                    std::string(i18n::tr("Port of ")) +
                    (host && host->name[0] ? host->name : i18n::tr("this PC")));
                port_prompt_.open(feedback, port);
            }
            else if (host_actions_.focus() == 2)
            {
                show(2, &feedback);
                open_topic(SettingsMenu::pc, true);
            }
            else if (host_actions_.focus() == 3)
            {
                model_.CheckConnection();
            }
            else if (host_actions_.focus() == network_action_)
            {
                model_.TestNetwork();
                if (model_.testing_network())
                    network_dialog_.open(network_progress(), feedback);
            }
            else if (host_actions_.focus() == sleep_action_)
            {
                ask_sleep(feedback);
            }
            else if (model_.backend().paired)
            {
                ui::DialogContent content;
                content.icon = ui::StatusKind::question;
                content.title =
                    std::string(i18n::tr("Unpair ")) +
                    (model_.backend().name[0] ? model_.backend().name : i18n::tr("this PC")) + "?";
                content.body = i18n::tr("This PS5 will need a new PIN to use it again.");
                content.buttons = {{i18n::tr("Cancel")},
                                   {i18n::tr("Unpair"), ui::ButtonKind::primary, true}};
                unpair_dialog_.open(std::move(content), feedback);
            }
            else if (model_.host_status(static_cast<unsigned>(host_focus())).one_time_pin)
            {
                one_time_pin_prompt_.open(feedback);
            }
            else
            {
                model_.StartPairing();
            }
        }
        else if (event == ui::Event::none)
        {
            const Direction exit = host_actions_.exit();
            if (exit == Direction::left)
                set_host_zone(1, feedback);
            else if (exit == Direction::right)
                set_host_zone(3, feedback);
        }
        break;
    }
    default:
        if (input.nav == Direction::left)
        {
            set_host_zone(2, feedback);
        }
        else if (remove_.handle(input, feedback) == ui::Event::activated)
        {
            set_host_zone(0, feedback);
            model_.RemoveHost();
        }
        break;
    }
}

void View::set_host_zone(int zone, ui::Feedback &feedback)
{
    host_zone_ = zone;
    hosts_.set_active(zone == 0);
    open_games_.set_active(zone == 1);
    host_actions_.set_active(zone == 2);
    remove_.set_active(zone == 3);
    if (zone != 3)
        remove_.reset();
    feedback.play(audio::Cue::focus);
}

// What Cross does for the PC in focus: its games, its pairing, or another try.
void View::primary_host_action(ui::Feedback &feedback)
{
    if (model_.wake_state() != WakeState::none)
        return;
    if (model_.sleep_state() != SleepState::none)
        return;
    const moonlight_backend_snapshot_t &backend = model_.backend();
    if (!model_.backend_valid())
    {
        model_.Refresh(false);
        return;
    }
    if (backend.online && backend.paired)
    {
        show(1, &feedback);
    }
    else if (backend.online)
    {
        model_.StartPairing();
    }
    else if (model_.can_wake_selected())
    {
        model_.WakeSelectedHost();
    }
    else
    {
        model_.Refresh(false);
    }
}

void View::set_games_zone(int zone, ui::Feedback &feedback)
{
    games_zone_ = zone;
    apps_.set_active(zone == 0);
    start_.set_active(zone == 1);
    stop_.set_active(zone == 2);
    feedback.play(audio::Cue::focus);
}

void View::update_games(const InputFrame &input, ui::Feedback &feedback)
{
    if (apps_.items().empty())
    {
        // Nothing to choose: Cross does what the message offers.
        if (input.is_pressed(Action::confirm))
        {
            const moonlight_backend_snapshot_t &backend = model_.backend();
            if (no_matches())
                model_.SetSearch({});
            else if (all_hidden())
                model_.SetShowHidden(true);
            else if (!model_.selected_host())
                show(0, &feedback);
            else if (model_.backend_valid() && backend.online && !backend.paired)
                model_.StartPairing();
            else
                model_.Refresh(false);
            feedback.play(audio::Cue::select);
        }
        return;
    }
    if (games_zone_ == 0)
    {
        const ui::Event event = apps_.handle(input, feedback);
        if (event == ui::Event::moved)
        {
            model_.SelectApp(model_.shown_apps()[static_cast<std::size_t>(apps_.focus())]);
            const moonlight_backend_snapshot_t &backend = model_.backend();
            start_.label = backend.apps[model_.selected_app()].id == backend.current_app_id
                               ? i18n::tr("Resume stream")
                               : i18n::tr("Start stream");
            apply_ambient(false);
            sync_selected_stream();
        }
        else if (event == ui::Event::activated)
        {
            launch(feedback);
        }
        else if (event == ui::Event::none && apps_.exit() == Direction::up)
        {
            set_games_zone(1, feedback);
        }
        return;
    }
    if (input.nav == Direction::down)
    {
        set_games_zone(0, feedback);
    }
    else if (input.nav == Direction::right && games_zone_ == 1 && !stop_.disabled())
    {
        set_games_zone(2, feedback);
    }
    else if (input.nav == Direction::left && games_zone_ == 2)
    {
        set_games_zone(1, feedback);
    }
    else if (games_zone_ == 1)
    {
        if (start_.handle(input, feedback) == ui::Event::activated)
            launch(feedback);
    }
    else if (stop_.handle(input, feedback) == ui::Event::activated)
    {
        model_.StopApp();
        set_games_zone(1, feedback);
    }
}

// The PC has apps, and the player hid every one of them.
bool View::all_hidden() const
{
    return model_.backend().app_count != 0 && model_.shown_apps().empty() &&
           model_.search().empty();
}

// The search leaves out every app.
bool View::no_matches() const
{
    return model_.backend().app_count != 0 && model_.shown_apps().empty() &&
           !model_.search().empty();
}

enum AppMenuItem
{
    kMenuFavourite,
    kMenuHide,
    kMenuSettings,
    kMenuSearch,
    kMenuSortHost,
    kMenuSortName,
    kMenuSortRecent,
    kMenuShowHidden,
};

void View::open_app_menu(ui::Feedback &feedback)
{
    using prosperolight::game_library::Sort;
    const unsigned app = model_.selected_app();
    const auto item = [](int tag, const char *label)
    {
        ui::MenuItem made;
        made.tag = tag;
        made.label = label;
        return made;
    };
    const auto choice = [&](int tag, const char *label, bool checked)
    {
        ui::MenuItem made = item(tag, label);
        made.checkable = true;
        made.checked = checked;
        return made;
    };
    ui::MenuItem line;
    line.separator = true;
    app_menu_.set_items({
        item(kMenuFavourite, model_.is_favourite(app) ? i18n::tr("Remove from favourites")
                                                      : i18n::tr("Add to favourites")),
        item(kMenuHide,
             model_.is_hidden(app) ? i18n::tr("Unhide this app") : i18n::tr("Hide this app")),
        item(kMenuSettings, i18n::tr("Game settings")),
        line,
        item(kMenuSearch, i18n::tr("Search")),
        line,
        choice(kMenuSortHost, i18n::tr("Sort in the PC's order"), model_.sort() == Sort::host),
        choice(kMenuSortName, i18n::tr("Sort by name"), model_.sort() == Sort::name),
        choice(kMenuSortRecent, i18n::tr("Sort by recently played"), model_.sort() == Sort::recent),
        line,
        choice(kMenuShowHidden, i18n::tr("Show hidden apps"), model_.show_hidden()),
    });
    app_menu_id_ = model_.backend().apps[app].id;
    app_menu_.open(apps_.cell_rect(apps_.focus()), feedback);
}

void View::run_app_menu(int tag, ui::Feedback &feedback)
{
    using prosperolight::game_library::Sort;
    const unsigned app = model_.selected_app();
    switch (tag)
    {
    case kMenuFavourite:
        model_.SetFavourite(!model_.is_favourite(app));
        break;
    case kMenuHide:
        model_.SetHidden(!model_.is_hidden(app));
        break;
    case kMenuSettings:
        open_game_page(feedback);
        break;
    case kMenuSearch:
        search_prompt_.open(feedback, model_.search());
        break;
    case kMenuSortHost:
        model_.SetSort(Sort::host);
        break;
    case kMenuSortName:
        model_.SetSort(Sort::name);
        break;
    case kMenuSortRecent:
        model_.SetSort(Sort::recent);
        break;
    case kMenuShowHidden:
        model_.SetShowHidden(!model_.show_hidden());
        break;
    default:
        break;
    }
}

void View::begin_forwarded(const std::string &app, const std::string &pc)
{
    forwarding_ = true;
    welcomed_ = true; // no welcome sound: the app is only passing through
    loader_.title = app;
    loader_.subtitle = pc;
    load_progress_ = 0.0f;
    ui::Feedback silent;
    loader_.show(silent);
}

void View::show_forwarded_waking()
{
    if (forwarding_ && !launching_)
        loader_.subtitle = i18n::tr("The PC may still take time to start.");
}

void View::end_forwarded()
{
    if (!forwarding_)
        return;
    forwarding_ = false;
    if (!launching_)
        loader_.hide();
}

void View::start_selected(ui::Feedback &feedback)
{
    // The Games page is where the player lands when the stream ends.
    show(1, nullptr);
    launch(feedback);
    // The connecting screen is already up: no fade to black before the stream.
    if (forwarding_ && launching_)
        launch_age_ = kLaunchSeconds;
    else
        end_forwarded();
}

bool View::launch_target_matches() const
{
    const auto *host = model_.selected_host();
    const auto &backend = model_.backend();
    return host && launch_host_ == host->address &&
           launch_port_ == moonlight_config_host_port(host) &&
           model_.selected_app() < backend.apps.size() &&
           launch_target_ == backend.apps[model_.selected_app()].id;
}

void View::launch(ui::Feedback &feedback)
{
    if (!model_.RequestStream() || !model_.selected_host())
        return;
    const auto &backend = model_.backend();
    launch_host_ = model_.selected_host()->address;
    launch_port_ = moonlight_config_host_port(model_.selected_host());
    launch_target_ = backend.apps[model_.selected_app()].id;
    running_at_prompt_ = backend.current_app_id;
    confirmed_app_ = 0;
    launch_from_forwarder_ = forwarding_;
    if (!model_.session_only() && running_at_prompt_ && running_at_prompt_ != launch_target_)
    {
        const auto running =
            std::find_if(backend.apps.begin(), backend.apps.end(),
                         [&](const auto &app) { return app.id == running_at_prompt_; });
        const auto name = running != backend.apps.end() ? std::string(running->name)
                                                        : std::to_string(running_at_prompt_);
        ui::DialogContent content;
        content.icon = ui::StatusKind::question;
        content.title = std::string(i18n::tr("Stop app")) + " — " + name + "?";
        content.body = std::string(i18n::tr("Unsaved progress may be lost.")) + "\n" +
                       i18n::tr("Start stream") + " — " + backend.apps[model_.selected_app()].name;
        content.buttons = {{i18n::tr("Cancel")},
                           {i18n::tr("Quit and switch"), ui::ButtonKind::primary, true}};
        if (running != backend.apps.end())
            content.buttons.push_back({i18n::tr("Resume stream")});
        end_forwarded();
        switch_dialog_.open(std::move(content), feedback);
        return;
    }
    begin_stream(feedback);
}

void View::begin_stream(ui::Feedback &feedback)
{
    sync_selected_stream();
    const moonlight_stream_options_t &stream = selected_stream_;
    const moonlight_backend_snapshot_t &backend = model_.backend();
    char text[2048];
    std::snprintf(text, sizeof(text),
                  i18n::tr("%s  \xC2\xB7  %s  \xC2\xB7  %u FPS  \xC2\xB7  %s  \xC2\xB7  %u Mbps"),
                  backend.name, resolution_name(stream.stream_resolution), stream.stream_fps,
                  codec_name(stream), stream.bitrate_kbps / 1000u);
    loader_.title = backend.apps[model_.selected_app()].name;
    loader_.subtitle = text;
    load_progress_ = 0.0f;
    if (!forwarding_)
    {
        loader_.show(feedback);
        feedback.play(audio::Cue::launch);
    }
    launching_ = true;
    {
        const auto host_settings =
            prosperolight::host_preferences(model_.selected_host(), !model_.session_only());
        const unsigned codec =
            moonlight::streamed_codec(stream.video_codec, stream.hdr_enabled != 0);
        const unsigned pc_mbps =
            codec < host_settings.bitrate_mbps.size() ? host_settings.bitrate_mbps[codec] : 0;
        prosperolight_debug_line("launch",
                                 "bitrate_mbps global=%u pc=%u game_override=%u effective=%u",
                                 model_.config().bitrate_mbps, pc_mbps,
                                 unsigned((stream.game.own & MOONLIGHT_GAME_OWN_BITRATE) != 0),
                                 stream.bitrate_kbps / 1000u);
        prosperolight_debug_line(
            "launch",
            "pc=\"%s\" server=%s app=\"%s\" id=%d running=%d | %s %u FPS codec=%s hdr=%u chroma=%u "
            "bitrate=%u Mbps audio=%u "
            "area=%u pacing=%u | host: mute=%d optimize=%d quit=%d extensions=%d vrr=%u "
            "display=%u scale=%u",
            backend.name, backend.server_version, backend.apps[model_.selected_app()].name,
            backend.apps[model_.selected_app()].id, backend.current_app_id,
            resolution_name(stream.stream_resolution), stream.stream_fps, codec_name(stream),
            stream.hdr_enabled, stream.chroma_sampling, stream.bitrate_kbps / 1000u,
            stream.audio_configuration, stream.display_area,
            prosperolight::game_settings::stream_pacing(stream), host_settings.mute_host,
            host_settings.optimize, host_settings.quit_host, host_settings.extensions,
            host_settings.vrr, host_settings.display, host_settings.scale);
    }
    launch_age_ = 0.0f;
}

void View::profile_result(bool saved, const char *label)
{
    if (saved)
        toasts_.push(ui::StatusKind::success, label, i18n::tr("Restart ProsperoLight to apply."));
    else
        toasts_.push(ui::StatusKind::danger, i18n::tr("Could not save client settings"),
                     i18n::tr("Try again."));
}

// ---- drawing -------------------------------------------------------------

ui::GlyphStyle View::glyphs(const ui::Painter &paint) const
{
    ui::GlyphStyle style = theme_.dark ? ui::GlyphStyle::dark() : ui::GlyphStyle::light();
    style.label = paint.page_text();
    return style;
}

void View::draw(Frame &frame) const
{
    const ui::Theme &theme = theme_;
    frame.backdrop = theme.backdrop;
    frame.backdrop.time = clock_;
    // Frosted panels need light behind them to blur: slow pools of the page's
    // two brightest colours drift under the widgets.
    for (int i = 0; i < 4; ++i)
        frame.backdrop.colors[i] = ambient_[i].value();
    for (int i = 0; i < 4; ++i)
    {
        const float phase = clock_ * 0.1f + static_cast<float>(i) * 1.9f;
        const float cx = 380.0f + static_cast<float>(i) * 400.0f + std::sin(phase) * 140.0f;
        const float cy = 600.0f + std::cos(phase * 1.3f) * 230.0f;
        frame.scene.shadow(
            {cx - 170.0f, cy - 170.0f, 340.0f, 340.0f}, 170.0f, 190.0f,
            gfx::mix(ambient_[2].value(), ambient_[3].value(), static_cast<float>(i % 2))
                .with_alpha(0.3f));
    }

    gfx::DrawList &list = frame.overlay;
    ui::Canvas canvas{list, fonts_, frame.glass_texture, clock_};
    ui::Painter paint(list, fonts_, theme, frame.glass_texture);

    const float arrive = tween::cubic_out(screen_age_ / 0.28f);
    list.push_opacity(tween::cubic_out(age_ / 0.35f));
    draw_header(canvas, paint);
    list.push_opacity(arrive);
    list.push_transform(1.0f, 0.0f, 0.0f, 0.0f, 18.0f * (1.0f - arrive));
    if (screen_ == 0)
        draw_hosts(canvas, paint);
    else if (screen_ == 1 && game_page_)
        draw_game_page(canvas, paint);
    else if (screen_ == 1)
        draw_games(canvas, paint);
    else if (screen_ == 2)
        draw_settings(canvas, paint);
    else
        draw_about(canvas, paint);
    list.pop_transform();
    list.pop_opacity();
    draw_footer(canvas, paint);
    list.pop_opacity();

    // Modal layers. The blurred copy holds the backdrop only, so they are
    // drawn solid and hide what is under them.
    ui::Canvas above{list, fonts_, 0, clock_};
    app_menu_.draw(above);
    search_prompt_.draw(above);
    toasts_.draw(above);
    draw_pairing(above);
    port_prompt_.draw(above);
    host_prompt_.draw(above);
    console_name_prompt_.draw(above);
    one_time_pin_prompt_.draw(above);
    passphrase_prompt_.draw(above);
    unpair_dialog_.draw(above);
    switch_dialog_.draw(above);
    bitrate_dialog_.draw(above);
    check_dialog_.draw(above);
    sleep_dialog_.draw(above);
    network_dialog_.draw(above);
    draw_update(above);
    draw_update_notes(above);
    update_dialog_.draw(above);
    copy_from_.draw_popover(above);
    reset_dialog_.draw(above);
    // A forwarded launch: black under the connecting screen, never the launcher. The picture
    // the stream keeps showing is taken the same way, or its pages would show through it.
    if (forwarding_)
        list.rounded_rect({0.0f, 0.0f, 1920.0f, 1080.0f}, 0.0f, Color::rgb(0x000000));
    if (launching_ && !plate_ && !forwarding_)
    {
        list.rounded_rect(
            {0.0f, 0.0f, 1920.0f, 1080.0f}, 0.0f,
            Color::rgb(0x000000).with_alpha(std::min(launch_age_ / kLaunchFadeSeconds, 1.0f)));
        return;
    }
    loader_.draw(above);
    draw_loader_tip(above);
    draw_connect_bar(above);
    if (can_hold_to_exit() && exit_progress_ > 0.0f)
    {
        list.rounded_rect({640, 930, 640, 100}, 16, Color::rgb(0x09172c));
        paint.label(i18n::tr("Hold to close app"), 664, 966, 24, theme.text);
        list.rounded_rect({664, 988, 592, 14}, 7, theme.text_muted.with_alpha(.25f));
        list.rounded_rect({664, 988, 592 * exit_progress_, 14}, 7, theme.primary);
    }
}

void View::draw_header(ui::Canvas &canvas, ui::Painter &paint) const
{
    gfx::DrawList &list = canvas.list;
    const Rect plate{kMargin, 62.0f, 52.0f, 52.0f};
    if (app_icon_)
        list.image(app_icon_, plate, {0, 0, 1, 1}, Color::rgb(0xffffff), 10.0f);
    const float title_x = app_icon_ ? kMargin + 70.0f : kMargin;
    paint.heading("ProsperoLight", title_x, version_.empty() ? 98.0f : 86.0f, 31.0f,
                  paint.page_text());
    if (!version_.empty())
        paint.body(version_, title_x, 111.0f, 20.0f, paint.page_text_muted());

    // Tabs between the two shoulder buttons that turn them.
    const ui::GlyphStyle keys = glyphs(paint);
    const Rect first = tabs_.tab_rect(canvas.fonts, 0);
    const Rect last = tabs_.tab_rect(canvas.fonts, kScreens - 1);
    // "Shift+Tab" is much wider than L1: smaller, it stays clear of the title.
    const float turn = ui::key_names() ? 22.0f : 32.0f;
    const float gap = ui::key_names() ? 11.0f : 22.0f;
    ui::draw_button(list, canvas.fonts, keys, ui::Button::l1,
                    first.x - gap - ui::button_width(ui::Button::l1, turn), 88.0f, turn);
    tabs_.draw(canvas);
    ui::draw_button(list, canvas.fonts, keys, ui::Button::r1, last.x + last.w + gap, 88.0f, turn);

    // The localized 10-bit SDR label can otherwise overlap the R1 hint.
    const float chip_right = profile_.bounds().x + profile_.bounds().w;
    const float hint_right = last.x + last.w + gap + ui::button_width(ui::Button::r1, turn);
    const float room = chip_right - hint_right - 12.0f;
    const float scale = std::min(1.0f, room / profile_.width(paint));
    list.push_transform(scale, chip_right, profile_.bounds().cy(), 0.0f, 0.0f);
    profile_.draw(canvas);
    list.pop_transform();
    if (!user_name_.empty())
    {
        const float x = kRight - 196.0f;
        list.circle(x, 108.0f, 15.0f, theme_.primary.with_alpha(0.25f));
        paint.bounded_body(user_initial_, x, 114.0f, 18.0f, paint.page_text(), 26.0f,
                           gfx::Align::center);
        paint.bounded_body(user_name_, x - 24.0f, 115.0f, 20.0f, paint.page_text(), 220.0f,
                           gfx::Align::right);
    }
    status_.draw(canvas);
}

bool View::can_hold_to_exit() const
{
    return screen_ == 0 && update_ui_ == UpdateUi::hidden && !launching_ && !model_.pairing() &&
           !host_prompt_.is_open() && !port_prompt_.is_open() && !console_name_prompt_.is_open() &&
           !one_time_pin_prompt_.is_open() && !passphrase_prompt_.is_open() &&
           !unpair_dialog_.is_open() && !bitrate_dialog_.is_open() && !check_dialog_.is_open() &&
           !sleep_dialog_.is_open() && !network_dialog_.is_open();
}

void View::draw_footer(ui::Canvas &canvas, ui::Painter &paint) const
{
    gfx::DrawList &list = canvas.list;
    const ui::Theme &t = theme_;
    const moonlight_backend_snapshot_t &backend = model_.backend();
    const moonlight_config_host_t *host = model_.selected_host();
    const Busy busy = model_.busy();
    const WakeState wake = model_.wake_state();
    const bool sleeping = model_.sleep_state() != SleepState::none;

    // What the selected PC is doing, at the leading end.
    if (busy == Busy::searching || !host)
    {
        if (busy == Busy::searching)
            searching_.draw(canvas);
        paint.body(busy == Busy::searching ? i18n::tr("Searching this network for Sunshine")
                                           : i18n::tr("No PC selected"),
                   kMargin + (busy == Busy::searching ? 50.0f : 0.0f), 1018.0f, 24.0f,
                   paint.page_text_muted());
    }
    else
    {
        const bool valid = model_.backend_valid();
        const bool ready = valid && backend.online && backend.paired;
        const Color dot = sleeping || wake != WakeState::none ? t.warning
                          : !valid || model_.reconnecting()   ? t.text_muted
                          : ready                             ? t.success
                          : backend.online                    ? t.warning
                                                              : t.danger;
        const char *state = sleeping                   ? i18n::tr("Going to sleep")
                            : wake != WakeState::none  ? i18n::tr("Checking")
                            : busy == Busy::stopping   ? i18n::tr("Stopping the app")
                            : busy == Busy::unpairing  ? i18n::tr("Unpairing")
                            : busy == Busy::refreshing ? i18n::tr("Checking")
                            : busy == Busy::testing    ? i18n::tr("Checking")
                            : !valid                   ? i18n::tr("Checking")
                            : model_.reconnecting()    ? i18n::tr("Reconnecting")
                            : ready                    ? i18n::tr("Host ready")
                            : backend.online           ? i18n::tr("Pairing required")
                                                       : i18n::tr("Not answering");
        list.circle(kMargin + 8.0f, 1009.0f, 7.0f, dot);
        if (ready && !sleeping)
            list.glow({kMargin + 1.0f, 1002.0f, 14.0f, 14.0f}, 7.0f, 10.0f, dot.with_alpha(0.5f));
        const char *name = backend.name[0] ? backend.name
                           : host->name[0] ? host->name
                                           : host->address;
        const float width =
            paint.bounded_label(name, kMargin + 30.0f, 1018.0f, 24.0f, paint.page_text(), 404.0f);
        paint.bounded_body(state, kMargin + 44.0f + width, 1018.0f, 24.0f, paint.page_text_muted(),
                           810.0f - width);
    }

    ui::Hint hints[5];
    int count = 0;
    if (screen_ == 0)
    {
        const HostStatus status =
            on_host() ? model_.host_status(static_cast<unsigned>(host_focus())) : HostStatus{};
        hints[count++] = {ui::Button::dpad, i18n::tr("Choose")};
        hints[count++] = {ui::Button::cross,
                          !on_host() || model_.config().host_count == 0 ? i18n::tr("Add a PC")
                          : host_zone_ == 3                             ? i18n::tr("Hold to remove")
                          : host_zone_ == 2                             ? i18n::tr("Select")
                          : sleeping                                    ? i18n::tr("Going to sleep")
                          : model_.wake_state() != WakeState::none      ? i18n::tr("Checking")
                          : status.online && status.paired              ? i18n::tr("Open")
                          : status.online                               ? i18n::tr("Pair")
                          : model_.can_wake_selected()                  ? i18n::tr("Wake PC")
                                                                        : i18n::tr("Try again")};
        hints[count++] = {ui::Button::triangle, i18n::tr("Search again")};
        if (can_hold_to_exit())
            hints[count++] = {ui::Button::circle, i18n::tr("Hold to close app")};
    }
    else if (screen_ == 1 && game_page_)
    {
        const bool action = game_form_.focus_id() == kGameReset;
        hints[count++] = {ui::Button::dpad,
                          action ? i18n::tr("Choose") : i18n::tr("Choose and change")};
        if (action)
            hints[count++] = {ui::Button::cross, i18n::tr("Select")};
        hints[count++] = {ui::Button::circle, i18n::tr("Back")};
    }
    else if (screen_ == 1)
    {
        hints[count++] = {ui::Button::dpad, i18n::tr("Choose")};
        if (!apps_.items().empty())
            hints[count++] = {ui::Button::cross, i18n::tr("Start")};
        else if (!no_matches()) // Circle's hint says it
            hints[count++] = {ui::Button::cross, all_hidden() ? i18n::tr("Show hidden apps")
                                                 : !host      ? i18n::tr("PCs")
                                                 : backend.online && !backend.paired
                                                     ? i18n::tr("Pair")
                                                     : i18n::tr("Try again")};
        if (backend.current_app_id)
            hints[count++] = {ui::Button::square, i18n::tr("Stop app")};
        if (!apps_.items().empty())
            hints[count++] = {ui::Button::triangle, i18n::tr("Menu")};
        else if (no_matches())
            hints[count++] = {ui::Button::triangle, i18n::tr("Search")};
        hints[count++] = {ui::Button::circle,
                          model_.search().empty() ? i18n::tr("PCs") : i18n::tr("Clear search")};
    }
    else if (screen_ == 2)
    {
        const bool empty = menu_.detail && menu_.tile == SettingsMenu::pc && !host;
        const auto *focused = form_.row(form_.focus_id());
        const bool action = menu_.detail && (menu_.language_picker ||
                                             (focused && focused->kind == ui::FormRowKind::action));
        if (!empty)
            hints[count++] = {ui::Button::dpad, !menu_.detail || action
                                                    ? i18n::tr("Choose")
                                                    : i18n::tr("Choose and change")};
        if (!menu_.detail || action || empty)
            hints[count++] = {ui::Button::cross, !menu_.detail ? i18n::tr("Open")
                                                 : empty       ? i18n::tr("Go to PCs")
                                                               : i18n::tr("Select")};
        const char *previous = menu_.origin == 1   ? i18n::tr("Games")
                               : menu_.origin == 3 ? i18n::tr("About")
                                                   : i18n::tr("PCs");
        hints[count++] = {ui::Button::circle,
                          menu_.detail && !menu_.direct ? i18n::tr("Back") : previous};
    }
    else
    {
        hints[count++] = {ui::Button::circle, i18n::tr("PCs")};
    }
    ui::draw_hints(list, canvas.fonts, glyphs(paint), hints, count, kRight, true);
}

void View::draw_host_icon(ui::Canvas &canvas, const Rect &row, int index, float focus) const
{
    gfx::DrawList &list = canvas.list;
    const ui::Theme &t = theme_;
    const Color ink = gfx::mix(t.text_muted, t.text, focus);
    const float cx = row.x + 50.0f;
    const float cy = row.cy();
    if (index >= static_cast<int>(model_.config().host_count))
    {
        list.ring(cx, cy, 24.0f, 2.5f, ink);
        list.line(cx - 10.0f, cy, cx + 10.0f, cy, 3.0f, ink);
        list.line(cx, cy - 10.0f, cx, cy + 10.0f, 3.0f, ink);
        return;
    }
    // A monitor on its stand, with the PC's state as a dot on its corner.
    list.bordered_rect({cx - 24.0f, cy - 20.0f, 48.0f, 32.0f}, 5.0f, ink.with_alpha(0.0f), 3.0f,
                       ink);
    list.line(cx, cy + 12.0f, cx, cy + 20.0f, 3.0f, ink);
    list.line(cx - 12.0f, cy + 21.0f, cx + 12.0f, cy + 21.0f, 3.0f, ink);
    const HostStatus status = model_.host_status(static_cast<unsigned>(index));
    const Color dot = !status.known || !status.online ? t.text_muted
                      : status.paired                 ? t.success
                                                      : t.warning;
    list.circle(cx + 24.0f, cy - 20.0f, 9.0f, ui::solid_surface(t));
    if (!status.known || !status.online)
        list.ring(cx + 24.0f, cy - 20.0f, 6.5f, 2.0f, dot);
    else
        list.circle(cx + 24.0f, cy - 20.0f, 6.5f, dot);
}

void View::draw_host_state(ui::Canvas &canvas, const Rect &row, int index) const
{
    if (index >= static_cast<int>(model_.config().host_count))
        return;
    const ui::Theme &t = theme_;
    ui::Painter paint(canvas.list, canvas.fonts, t, canvas.glass);
    const HostStatus status = model_.host_status(static_cast<unsigned>(index));
    const char *text = !status.known    ? i18n::tr("Checking")
                       : !status.online ? i18n::tr("Offline")
                       : status.paired  ? i18n::tr("Ready")
                                        : i18n::tr("Pair to use");
    const Color ink = !status.known || !status.online ? t.text_muted
                      : status.paired                 ? t.success
                                                      : t.warning;
    paint.label(text, row.x + row.w - 28.0f, row.cy() + 8.0f, 22.0f, ink, gfx::Align::right);
}

void View::draw_hosts(ui::Canvas &canvas, ui::Painter &paint) const
{
    const ui::Theme &t = theme_;
    const moonlight_config_t &config = model_.config();
    paint.heading(i18n::tr("Your PCs"), kMargin - 2.0f, 212.0f, 52.0f, paint.page_text());
    if (config.host_count == 0)
    {
        empty_.draw(canvas);
        return;
    }
    char saved[256];
    std::snprintf(saved, sizeof(saved), i18n::tr("%u saved"), config.host_count);
    paint.body(saved, kMargin + paint.heading_width(i18n::tr("Your PCs"), 52.0f) + 22.0f, 212.0f,
               24.0f, paint.page_text_muted());
    hosts_.draw(canvas);

    host_panel_.draw(canvas, host_panel_bounds_);
    const Rect inside = host_inside();
    if (!on_host())
    {
        paint.heading(i18n::tr("Add a PC"), inside.x, inside.y + 44.0f, 40.0f);
        ui::paragraph(
            canvas.list, canvas.fonts.regular,
            i18n::tr("PCs running Sunshine on this network appear by themselves. Add one by "
                     "hand "
                     "when it is on another network, or when discovery is blocked."),
            inside.x, inside.y + 100.0f, 25.0f, inside.w, 38.0f, t.text_muted);
        ui::paragraph(canvas.list, canvas.fonts.regular,
                      i18n::tr("Type its address, for example 192.168.1.50. Add a port "
                               "after a colon if "
                               "Sunshine does not use 47989: 192.168.1.50:48989."),
                      inside.x, inside.y + 250.0f, 25.0f, inside.w, 38.0f, t.text_muted);
        return;
    }
    const unsigned index = static_cast<unsigned>(host_focus());
    const moonlight_config_host_t &host = config.hosts[index];
    const HostStatus status = model_.host_status(index);
    const std::string name = host.name[0] ? host.name : host.address;
    paint.bounded_heading(name, inside.x, inside.y + 44.0f, 44.0f, t.text, 520.0f);
    const float width = std::min(paint.heading_width(name, 44.0f), 520.0f);
    const bool reconnecting = index == config.selected_host && model_.reconnecting();
    const Color state = !status.known || reconnecting ? t.text_muted
                        : !status.online              ? t.text_muted
                        : status.paired               ? t.success
                                                      : t.warning;
    const char *word = reconnecting     ? i18n::tr("Reconnecting")
                       : !status.known  ? i18n::tr("Checking")
                       : !status.online ? i18n::tr("Offline")
                       : status.paired  ? i18n::tr("Online and paired")
                                        : i18n::tr("Online, not paired");
    canvas.list.circle(inside.x + width + 34.0f, inside.y + 30.0f, 7.0f, state);
    paint.label(word, inside.x + width + 52.0f, inside.y + 39.0f, 23.0f, state);

    host_details_.draw(canvas);
    open_games_.draw(canvas);
    host_actions_.draw(canvas);
    remove_.draw(canvas);
}

void View::draw_app_art(ui::Canvas &canvas, const Rect &art, float radius,
                        const ui::CardItem &item) const
{
    gfx::DrawList &list = canvas.list;
    if (item.texture != 0)
    {
        // The poster covers the card: what does not fit is cut evenly.
        const float card = art.w / art.h;
        Rect uv = gfx::kFullUv;
        if (item.image_aspect > card)
        {
            uv.w = card / item.image_aspect;
            uv.x = (1.0f - uv.w) * 0.5f;
        }
        else
        {
            uv.h = item.image_aspect / card;
            uv.y = (1.0f - uv.h) * 0.5f;
        }
        list.image(item.texture, art, uv, Color::rgb(0xffffff), radius);
        return;
    }
    // No box art (yet): a screen drawn from shapes in the theme's colours.
    const ui::Theme &t = theme_;
    list.gradient_rect(art, radius, gfx::mix(t.primary, t.page, 0.55f),
                       gfx::mix(t.primary, t.page, 0.88f));
    const float cx = art.cx();
    const float cy = art.cy() - 10.0f;
    const float w = art.w * 0.52f;
    const float h = w * 0.64f;
    const Color ink = Color::rgb(0xffffff, 0.92f);
    list.bordered_rect({cx - w * 0.5f, cy - h * 0.5f, w, h}, 8.0f, ink.with_alpha(0.0f), 5.0f, ink);
    list.line(cx, cy + h * 0.5f, cx, cy + h * 0.5f + 16.0f, 5.0f, ink);
    list.line(cx - w * 0.24f, cy + h * 0.5f + 18.0f, cx + w * 0.24f, cy + h * 0.5f + 18.0f, 5.0f,
              ink);
}

void View::draw_games(ui::Canvas &canvas, ui::Painter &paint) const
{
    gfx::DrawList &list = canvas.list;
    const ui::Theme &t = theme_;
    const moonlight_backend_snapshot_t &backend = model_.backend();
    const moonlight_stream_options_t &stream = selected_stream_;
    const moonlight_config_host_t *host = model_.selected_host();
    const Color ink = paint.page_text();
    const Color quiet = paint.page_text_muted();

    if (apps_.items().empty())
    {
        paint.heading(i18n::tr("Games"), kMargin - 2.0f, 212.0f, 52.0f, ink);
        const bool waiting = host && (!model_.backend_valid() || model_.busy() == Busy::refreshing);
        if (waiting && !all_hidden() && !no_matches())
        {
            loading_apps_.draw(canvas);
            paint.body(i18n::tr("Asking the PC for its apps"), 960.0f, 610.0f, 26.0f, quiet,
                       gfx::Align::center);
            return;
        }
        ui::EmptyState state = no_apps_;
        if (no_matches())
        {
            char title[160];
            std::snprintf(title, sizeof(title), i18n::tr("Search: %s"), model_.search().c_str());
            state.title = i18n::tr("No matching apps");
            state.body = title;
            state.action = i18n::tr("Clear search");
        }
        else if (all_hidden())
        {
            state.title = i18n::tr("Every app is hidden");
            state.body = i18n::tr("Show hidden apps to bring them back.");
            state.action = i18n::tr("Show hidden apps");
        }
        else if (!host)
        {
            state.title = i18n::tr("No PC selected");
            state.body = i18n::tr("Choose a PC first, or add one by its address.");
            state.action = i18n::tr("PCs");
        }
        else if (!backend.online)
        {
            state.title = model_.reconnecting() ? i18n::tr("Reconnecting")
                                                : i18n::tr("The PC is not answering");
            state.body = i18n::tr("ProsperoLight keeps trying. Check that Sunshine is running "
                                  "on the PC.");
            state.action = i18n::tr("Try again");
        }
        else if (!backend.paired)
        {
            state.title = i18n::tr("This PC is not paired");
            state.body = backend.error[0] ? i18n::tr(backend.error)
                                          : i18n::tr("Pair it once with a PIN to see its apps.");
            state.action = i18n::tr("Pair this PC");
        }
        else
        {
            state.title = i18n::tr("No apps on this PC");
            state.body = i18n::tr("Sunshine returned an empty list. Add apps in Sunshine, "
                                  "then try again.");
            state.action = i18n::tr("Try again");
        }
        state.draw(canvas);
        return;
    }

    const moonlight_backend_app_t &app =
        backend.apps[std::min(model_.selected_app(), backend.app_count - 1)];
    const bool running = backend.current_app_id == app.id;
    paint.label(ui::upper(backend.name), kMargin, 186.0f, 20.0f, gfx::mix(t.primary, ink, 0.25f));
    paint.bounded_heading(app.name, kMargin - 3.0f, 268.0f, 76.0f, ink, 1180.0f);
    const bool offline = !backend.online;
    const Color state = offline ? t.text_muted : running ? t.success : quiet;
    list.circle(kMargin + 8.0f, 316.0f, 7.0f, state);
    const float word =
        paint.label(offline   ? (model_.reconnecting() ? i18n::tr("Reconnecting")
                                                       : i18n::tr("The PC is not answering"))
                    : running ? i18n::tr("Running")
                              : i18n::tr("Ready to start"),
                    kMargin + 26.0f, 325.0f, 24.0f, running && !offline ? t.success : ink);
    char text[512];
    std::snprintf(text, sizeof(text),
                  i18n::tr("%s   \xC2\xB7   %u FPS   \xC2\xB7   %s   \xC2\xB7   %u Mbps"),
                  resolution_name(stream.stream_resolution), stream.stream_fps, codec_name(stream),
                  stream.bitrate_kbps / 1000u);
    paint.body(text, kMargin + 26.0f + word + 30.0f, 325.0f, 24.0f, quiet);
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    if (!framegen_notice_.empty())
        paint.bounded_label(framegen_notice_, kMargin, 357.0f, 22.0f, t.warning, kRight - kMargin);
#endif
    start_.draw(canvas);
    stop_.draw(canvas);

    shelf_.draw(canvas);
    apps_.draw(canvas);
}

void View::draw_settings(ui::Canvas &canvas, ui::Painter &paint) const
{
    auto &list = canvas.list;
    const ui::Theme &t = theme_;
    if (!menu_.detail)
    {
        draw_settings_grid(canvas, paint);
        return;
    }

    draw_topic_title(canvas, paint);
    if (menu_.language_picker)
    {
        draw_language(canvas, paint);
        return;
    }

    draw_settings_rows(canvas, paint);
    if (menu_.tile == SettingsMenu::pc && !model_.selected_host())
        return;
    list.push_clip(kProfilePanel);
    profile_panel_.draw(canvas, kProfilePanel);
    const Rect inside = profile_inside();
    if (menu_.tile == SettingsMenu::picture && form_.focus_id() != kToneMapping &&
        form_.focus_id() != kPeakBrightness &&
        (form_.focus_id() < kUpscale || form_.focus_id() > kSplitPreview))
        draw_calibration_pattern(list, paint, t, inside, calibration_from(form_));
    else if (menu_.tile == SettingsMenu::stream)
    {
        paint.bounded_label(ui::upper(i18n::tr("This stream")), inside.x, inside.y + 20.0f, 21.0f,
                            t.primary, inside.w);
        paint.bounded_heading(profile_.label, inside.x, inside.y + 72.0f, 36.0f, t.text, inside.w);
        headroom_.draw(canvas);
        if (warning_.visible())
        {
            warning_.draw(canvas);
        }
        else
        {
            char text[2048];
            if (model_.config().video_codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE)
                std::snprintf(text, sizeof(text), "%s",
                              i18n::tr("Smooth up to 500 Mbps. Wired LAN recommended."));
            else if (model_.config().video_codec == MOONLIGHT_VIDEO_CODEC_H264 && limits_apply_)
                std::snprintf(text, sizeof(text), "%s",
                              i18n::tr("Smooth up to 80 Mbps at this frame rate."));
            else if (limits_apply_)
                std::snprintf(text, sizeof(text),
                              i18n::tr("Smooth up to %.0f Mbps at this frame rate."),
                              static_cast<double>(limit_for(model_.config().stream_fps).smooth));
            else
                std::snprintf(text, sizeof(text), "%s",
                              i18n::tr("No measured decoder limit for this profile."));
            paint.bounded_body(text, inside.x, inside.y + 214.0f, 22.0f, t.text_muted, inside.w);
            profile_details_.draw(canvas);
        }
    }
    draw_settings_help(canvas, paint, inside);
    list.pop_clip();
}

// One game's settings, over the Games page: its rows, and what they add up to.
void View::draw_game_page(ui::Canvas &canvas, ui::Painter &paint) const
{
    auto &list = canvas.list;
    const ui::Theme &t = theme_;
    draw_page_title(canvas, paint, i18n::tr("Games"), i18n::tr("Game settings"), game_page_name_,
                    t.primary, SettingsMenu::stream);
    draw_form_rows(canvas, paint, game_form_, 0, game_form_.row_count(), false, false);

    list.push_clip(kProfilePanel);
    profile_panel_.draw(canvas, kProfilePanel);
    const Rect inside = profile_inside();
    const float right = inside.x + inside.w;
    const moonlight_stream_options_t &stream = selected_stream_;
    paint.bounded_label(ui::upper(i18n::tr("This stream")), inside.x, inside.y + 20.0f, 21.0f,
                        t.primary, inside.w);
    const char *const kShort[] = {"720p", "1080p", "1440p", i18n::tr("4K")};
    paint.bounded_heading(std::string(kShort[resolution_choice_index(stream.stream_resolution)]) +
                              "  \xC2\xB7  " + std::to_string(stream.stream_fps) + " FPS",
                          inside.x, inside.y + 72.0f, 36.0f, t.text, inside.w);
    float y = inside.y + 135.0f;
    const auto fact = [&](const char *name, const std::string &value)
    {
        const float lane = std::min(0.55f * inside.w, paint.label_width(value, 24.0f));
        paint.bounded_body(name, inside.x, y, 24.0f, t.text_muted, inside.w - lane - 24.0f);
        paint.bounded_label(value, right, y, 24.0f, t.text, lane, gfx::Align::right);
        y += 53.0f;
    };
    fact(i18n::tr("Video codec"), codec_name(stream));
    fact(i18n::tr("Chroma sampling"),
         stream.chroma_sampling == MOONLIGHT_CHROMA_444 ? "4:4:4" : "4:2:0");
    fact(i18n::tr("Bitrate"), std::to_string(stream.bitrate_kbps / 1000u) + " Mbps");
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    if (!framegen_notice_.empty())
        ui::paragraph(list, canvas.fonts.regular, framegen_notice_.c_str(), inside.x,
                      inside.y + 310.0f, 23.0f, inside.w, 32.0f, t.warning, 3);
#endif

    list.line(inside.x, inside.y + 414.0f, right, inside.y + 414.0f, 1.0f,
              t.text_muted.with_alpha(0.36f));
    const auto &row = game_form_.row_at(game_form_.focus());
    paint.bounded_label(row.label, inside.x, inside.y + 465.0f, 27.0f, t.text, inside.w);
    ui::paragraph(list, canvas.fonts.regular, game_form_.help_text(), inside.x, inside.y + 512.0f,
                  23.0f, inside.w, 32.0f, t.text_muted, 4);
    list.pop_clip();
}

// Credits and first steps, after ProsperoEden's About page.
void View::draw_about(ui::Canvas &canvas, ui::Painter &paint) const
{
    gfx::DrawList &list = canvas.list;
    const ui::Theme &t = theme_;
    const ui::FontRef &regular = canvas.fonts.regular;
    const Color rule = t.text_muted.with_alpha(0.28f);
    paint.heading(i18n::tr("About ProsperoLight"), kMargin - 2.0f, 212.0f, 52.0f,
                  paint.page_text());
    paint.body(i18n::tr("Credits and first steps"),
               kMargin + paint.heading_width(i18n::tr("About ProsperoLight"), 52.0f) + 22.0f,
               212.0f, 24.0f, paint.page_text_muted());

    credits_panel_.draw(canvas, kCreditsPanel);
    const Rect left = credits_panel_.content_rect(kCreditsPanel).inset(14.0f);
    const float bottom = left.y + left.h - 6.0f;
    paint.label(ui::upper(i18n::tr("Project credits")), left.x, left.y + 20.0f, 19.0f,
                t.text_muted);
    paint.heading(i18n::tr("Powered by Moonlight"), left.x, left.y + 72.0f, 38.0f);
    ui::paragraph(
        list, regular,
        i18n::tr("ProsperoLight speaks the Moonlight protocol through moonlight-common-c. "
                 "All "
                 "credit for it goes to the Moonlight developers and contributors."),
        left.x, left.y + 118.0f, 24.0f, left.w, 34.0f, t.text, 3);
    paint.label("moonlight-stream.org", left.x, left.y + 226.0f, 24.0f, t.primary);
    list.rounded_rect({left.x, left.y + 252.0f, left.w, 1.0f}, 0.0f, rule);
    paint.label(ui::upper(i18n::tr("Thanks")), left.x, left.y + 288.0f, 19.0f, t.text_muted);
    ui::paragraph(list, regular,
                  i18n::tr("Thanks to the Sunshine developers for the host on the PC, to "
                           "the whole PS5 "
                           "homebrew community, and to every developer whose tools and "
                           "libraries make "
                           "ProsperoLight possible."),
                  left.x, left.y + 326.0f, 24.0f, left.w, 34.0f, t.text, 3);
    list.rounded_rect({left.x, left.y + 426.0f, left.w, 1.0f}, 0.0f, rule);
    paint.label(ui::upper(i18n::tr("PS5 edition")), left.x, left.y + 462.0f, 19.0f, t.text_muted);
    ui::paragraph(list, regular, i18n::tr("Original creator: BlackBearReloaded"), left.x,
                  left.y + 496.0f, 22.0f, left.w, 30.0f, t.text, 2);
    ui::paragraph(
        list, regular,
        i18n::tr("Thanks to ProsperoLight contributors: Nikita Dybov, KrisEnigma, "
                 "Marcelo Cerqueira Jr., Brian Valente, anthonymelendez650, GuiDev1994, solidv."),
        left.x, left.y + 538.0f, 21.0f, left.w, 28.0f, t.text, 3);
    paint.body(i18n::tr("Menu sound effects made with ElevenLabs."), left.x, bottom, 20.0f,
               t.text_muted);

    start_panel_.draw(canvas, kStartPanel);
    const Rect right = start_panel_.content_rect(kStartPanel).inset(14.0f);
    paint.label(ui::upper(i18n::tr("Getting started")), right.x, right.y + 20.0f, 19.0f,
                t.text_muted);
    paint.heading(i18n::tr("Stream from your PC"), right.x, right.y + 72.0f, 38.0f);
    struct Step
    {
        const char *title;
        const char *body;
    };
    const Step kSteps[] = {
        {i18n::tr("Run Sunshine on the PC"),
         i18n::tr("Keep it open, on the same network as this PS5.")},
        {i18n::tr("Pair once"),
         i18n::tr("Choose the PC in PCs, then type the PIN shown here into Sunshine.")},
        {i18n::tr("Play"), i18n::tr("Pick an app in Games and start it.")},
    };
    for (int i = 0; i < 3; ++i)
    {
        const float y = right.y + 132.0f + static_cast<float>(i) * 78.0f;
        const char number[2] = {static_cast<char>('1' + i), '\0'};
        list.circle(right.x + 20.0f, y + 6.0f, 20.0f, t.primary.with_alpha(0.16f));
        paint.label(number, right.x + 20.0f, y + 14.0f, 22.0f, t.primary, gfx::Align::center);
        paint.label(kSteps[i].title, right.x + 60.0f, y, 25.0f, t.text);
        paint.body(kSteps[i].body, right.x + 60.0f, y + 30.0f, 22.0f, t.text_muted);
    }
    draw_console_name(paint, model_.console_name(), right.x, right.y + 358.0f, right.w,
                      gfx::Align::left);
    list.rounded_rect({right.x, right.y + 410.0f, right.w, 1.0f}, 0.0f, rule);
    paint.label(ui::upper(i18n::tr("Files on this PS5")), right.x, right.y + 446.0f, 19.0f,
                t.text_muted);
    files_.draw(canvas);
    paint.body(storage_access_
                   ? i18n::tr("An update or a reinstall does not touch them.")
                   : i18n::tr("Kept in the app's own storage: no filesystem access at start-up."),
               right.x, right.y + right.h - 6.0f, 20.0f, t.text_muted);
}

void View::draw_pairing(ui::Canvas &canvas) const
{
    const float shown = pair_fade_.value;
    if (shown <= 0.01f)
        return;
    const ui::Theme &t = theme_;
    gfx::DrawList &list = canvas.list;
    list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                      Color::rgb(0x000000, 0.55f * shown));
    list.push_opacity(shown);
    const bool one_time = model_.pairing_with_one_time_pin();
    const Rect panel = one_time ? kOneTimePairPanel : kPairPanel;
    ui::draw_overlay_panel(canvas, t, panel, false, 0.6f);
    ui::Painter paint(list, canvas.fonts, t, canvas.glass);
    const char *name = model_.backend().name[0] ? model_.backend().name : i18n::tr("the PC");
    const bool ready = model_.pairing_pin()[0] != '\0';
    paint.label(ui::upper(i18n::tr("Pairing")), panel.cx(), panel.y + 62.0f, 20.0f, t.text_muted,
                gfx::Align::center);
    if (one_time)
    {
        paint.bounded_heading(i18n::tr("Checking the one-time PIN"), panel.cx(), panel.y + 122.0f,
                              40.0f, t.text, panel.w - 80.0f, gfx::Align::center);
        draw_console_name(paint, model_.console_name(), panel.cx(), panel.y + 190.0f,
                          panel.w - 80.0f, gfx::Align::center);
        list.pop_opacity();
        return;
    }
    paint.bounded_heading(
        ready ? std::string(i18n::tr("Enter this PIN on ")) + name : i18n::tr("Preparing a PIN"),
        panel.cx(), panel.y + 122.0f, 40.0f, t.text, panel.w - 80.0f, gfx::Align::center);
    paint.body(ready ? i18n::tr("Open Sunshine on the PC, choose PIN, and type the code.")
                     : i18n::tr("Asking Sunshine for a pairing request."),
               panel.cx(), panel.y + 168.0f, 24.0f, t.text_muted, gfx::Align::center);
    pin_.draw(canvas);
    draw_console_name(paint, model_.console_name(), panel.cx(), panel.y + 388.0f, panel.w - 80.0f,
                      gfx::Align::center);
    pair_timer_.draw(canvas);
    paint.body(i18n::tr("This closes by itself when Sunshine accepts the PIN."), panel.cx(),
               panel.y + panel.h - 36.0f, 21.0f, t.text_muted, gfx::Align::center);
    list.pop_opacity();
}

bool View::take_update_exit()
{
    const bool exit = update_exit_;
    update_exit_ = false;
    return exit;
}

// The question. With release notes it has a third answer, What's new.
void View::open_update_offer(ui::Feedback &feedback, bool on_notes)
{
    const bool with_notes = !update_notes_.content().empty();
    ui::DialogContent content;
    content.icon = ui::StatusKind::info;
    content.title = i18n::tr("Update available");
    char size[48] = "";
    if (update_offer_.size != 0)
        std::snprintf(size, sizeof(size), " (%.0f MB)",
                      static_cast<double>(update_offer_.size) / 1e6);
    content.body = std::string(i18n::tr("ProsperoLight ")) + update_offer_.version +
                   i18n::tr(" is out") + size +
                   i18n::tr(".\nUpdate now downloads and checks it. ProsperoLight then closes "
                            "while the new version is put in place.");
    content.buttons.push_back({i18n::tr("Skip")});
    if (with_notes)
        content.buttons.push_back({i18n::tr("What's new")});
    content.buttons.push_back({i18n::tr("Update now"), ui::ButtonKind::primary});
    content.default_button =
        with_notes && on_notes ? 1 : static_cast<int>(content.buttons.size()) - 1;
    update_dialog_.open(std::move(content), feedback);
    update_ui_ = UpdateUi::offer;
}

void View::begin_update(ui::Feedback &feedback)
{
    update_progress_ = UpdateProgress{};
    update_ring_.set_value(0.0f, true);
    if (update_actions_.begin && update_actions_.begin())
        update_ui_ = UpdateUi::working;
    else
        open_update_failure(i18n::tr("The update could not start."), feedback);
}

// What's new: the release notes, to read before deciding.
void View::draw_update_notes(ui::Canvas &canvas) const
{
    const float shown = update_notes_fade_.value;
    if (shown <= 0.01f)
        return;
    const ui::Theme &t = theme_;
    gfx::DrawList &list = canvas.list;
    list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                      Color::rgb(0x000000, 0.55f * shown));
    list.push_opacity(shown);
    const Rect panel = kNotesPanel;
    ui::draw_overlay_panel(canvas, t, panel, false, 0.6f);
    ui::Painter paint(list, canvas.fonts, t, canvas.glass);
    paint.label(ui::upper(std::string(i18n::tr("ProsperoLight ")) + update_offer_.version),
                panel.x + 64.0f, panel.y + 62.0f, 20.0f, t.text_muted);
    paint.heading(i18n::tr("What's new"), panel.x + 64.0f, panel.y + 116.0f, 40.0f);
    update_notes_.draw(canvas);
    // What the buttons do here, as the buttons themselves.
    const ui::GlyphStyle glyph = t.dark ? ui::GlyphStyle::dark() : ui::GlyphStyle::light();
    struct Hint
    {
        ui::Button button;
        const char *what;
    };
    const Hint kHints[] = {{ui::Button::cross, i18n::tr("Update now")},
                           {ui::Button::circle, i18n::tr("Back")}};
    float x = panel.x + 64.0f;
    const float cy = panel.y + panel.h - 74.0f;
    for (const Hint &hint : kHints)
    {
        ui::draw_button(list, canvas.fonts, glyph, hint.button, x, cy, 32.0f);
        x += ui::button_width(hint.button, 32.0f) + 12.0f;
        x += paint.body(hint.what, x, cy + 8.0f, 24.0f, t.text) + 44.0f;
    }
    list.pop_opacity();
}

void View::open_update_failure(const char *reason, ui::Feedback &feedback)
{
    ui::DialogContent content;
    content.icon = ui::StatusKind::danger;
    content.title = i18n::tr("The update was not installed");
    content.body = std::string(reason && reason[0] ? reason : i18n::tr("Something went wrong.")) +
                   i18n::tr("\nProsperoLight is as it was.");
    content.buttons = {{i18n::tr("Close")}, {i18n::tr("Try again"), ui::ButtonKind::primary}};
    content.default_button = 1;
    update_dialog_.open(std::move(content), feedback);
    update_ui_ = UpdateUi::failed;
}

// The update's own input: while it shows, nothing under it is reached.
void View::update_modal(const InputFrame &input, float dt, ui::Feedback &feedback)
{
    switch (update_ui_)
    {
    case UpdateUi::offer:
    case UpdateUi::failed:
    {
        // Skip, [What's new,] Update now; or Close, Try again.
        const bool offer = update_ui_ == UpdateUi::offer;
        const bool with_notes = offer && !update_notes_.content().empty();
        const ui::Event event = update_dialog_.handle(input, feedback);
        const int choice = update_dialog_.choice();
        if (event == ui::Event::activated && choice == (with_notes ? 2 : 1))
            begin_update(feedback);
        else if (event == ui::Event::activated && with_notes && choice == 1)
            update_ui_ = UpdateUi::notes;
        else if (!update_dialog_.is_open())
            update_ui_ = UpdateUi::hidden;
        break;
    }
    case UpdateUi::notes:
        if ((input.pressed & hui::action_bit(hui::Action::confirm)) != 0)
            begin_update(feedback);
        else if ((input.pressed & hui::action_bit(hui::Action::back)) != 0)
            open_update_offer(feedback, true);
        else
            (void)update_notes_.handle(input, feedback);
        break;
    case UpdateUi::working:
    {
        if (update_actions_.poll)
            update_actions_.poll(&update_progress_);
        const UpdateProgress &now = update_progress_;
        update_ring_.style.mode =
            now.total != 0 ? ui::ProgressMode::determinate : ui::ProgressMode::indeterminate;
        if (now.total != 0)
            update_ring_.set_value(
                std::min(1.0f, static_cast<float>(static_cast<double>(now.done) /
                                                  static_cast<double>(now.total))));
        if (now.phase == UpdatePhase::ready)
        {
            if (update_actions_.apply && update_actions_.apply())
            {
                update_ui_ = UpdateUi::closing;
                update_closing_age_ = 0.0f;
                feedback.play(audio::Cue::saved);
            }
            else
            {
                if (update_actions_.finish)
                    update_actions_.finish();
                open_update_failure(i18n::tr("The update helper did not answer."), feedback);
            }
        }
        else if (now.phase == UpdatePhase::failed || now.phase == UpdatePhase::cancelled)
        {
            const bool cancelled = now.phase == UpdatePhase::cancelled;
            const std::string reason = now.error;
            if (update_actions_.finish)
                update_actions_.finish();
            if (cancelled)
                update_ui_ = UpdateUi::hidden;
            else
                open_update_failure(reason.c_str(), feedback);
        }
        else if ((input.pressed & hui::action_bit(hui::Action::back)) != 0 &&
                 update_actions_.cancel)
        {
            update_actions_.cancel();
            feedback.play(audio::Cue::modal_close);
        }
        break;
    }
    case UpdateUi::closing:
        // Long enough to read the last line; the helper waits for the app.
        // Asked once: the launcher closes as soon as it hears it.
        if (update_closing_age_ <= 1.5f && update_closing_age_ + dt > 1.5f)
            update_exit_ = true;
        update_closing_age_ += dt;
        break;
    default:
        break;
    }
}

// The update at work: a ring, what it is doing, and how much is left.
void View::draw_update(ui::Canvas &canvas) const
{
    const float shown = update_fade_.value;
    if (shown <= 0.01f)
        return;
    const ui::Theme &t = theme_;
    gfx::DrawList &list = canvas.list;
    list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                      Color::rgb(0x000000, 0.55f * shown));
    list.push_opacity(shown);
    const Rect panel = kUpdatePanel;
    ui::draw_overlay_panel(canvas, t, panel, false, 0.6f);
    ui::Painter paint(list, canvas.fonts, t, canvas.glass);
    const bool closing = update_ui_ == UpdateUi::closing;
    const UpdateProgress &now = update_progress_;
    const char *doing = closing                                 ? i18n::tr("Updating")
                        : now.phase == UpdatePhase::downloading ? i18n::tr("Downloading")
                        : now.phase == UpdatePhase::unpacking   ? i18n::tr("Unpacking")
                        : now.phase == UpdatePhase::ready || now.phase == UpdatePhase::applying
                            ? i18n::tr("Finishing")
                            : i18n::tr("Preparing");
    paint.label(ui::upper(std::string(i18n::tr("ProsperoLight ")) + update_offer_.version),
                panel.cx(), panel.y + 62.0f, 20.0f, t.text_muted, gfx::Align::center);
    paint.heading(doing, panel.cx(), panel.y + 122.0f, 40.0f, gfx::Align::center);
    update_ring_.draw(canvas);
    char line[2048];
    std::snprintf(line, sizeof(line), "%s", i18n::tr("Starting the update helper"));
    if (closing)
        std::snprintf(line, sizeof(line), "%s", i18n::tr("ProsperoLight closes now."));
    else if (now.total != 0)
        std::snprintf(line, sizeof(line), i18n::tr("%.1f of %.1f MB%s%s"),
                      static_cast<double>(now.done) / 1e6, static_cast<double>(now.total) / 1e6,
                      now.time_left[0] ? "  \xC2\xB7  " : "", now.time_left);
    paint.body(line, panel.cx(), panel.y + 442.0f, 26.0f, t.text, gfx::Align::center);
    if (closing)
    {
        paint.body(i18n::tr("Open it again when the console says it was updated."), panel.cx(),
                   panel.y + panel.h - 54.0f, 22.0f, t.text_muted, gfx::Align::center);
    }
    else
    {
        // Nothing is changed before the download is checked; the way out is shown as its button.
        const ui::GlyphStyle glyph = t.dark ? ui::GlyphStyle::dark() : ui::GlyphStyle::light();
        const char *hint = i18n::tr("Cancel. Nothing is changed until the download is checked.");
        const float width = ui::button_width(ui::Button::circle, 30.0f) + 12.0f +
                            canvas.fonts.regular.font->measure(hint, 22.0f);
        float x = panel.cx() - width * 0.5f;
        ui::draw_button(list, canvas.fonts, glyph, ui::Button::circle, x, panel.y + panel.h - 70.0f,
                        30.0f);
        x += ui::button_width(ui::Button::circle, 30.0f) + 12.0f;
        paint.body(hint, x, panel.y + panel.h - 62.0f, 22.0f, t.text_muted);
    }
    list.pop_opacity();
}

View::ConnectBar View::connecting_bar() const
{
    return {kConnectBar, theme_.primary, load_progress_};
}

// The connecting screen's bar. Its track and its label belong to the picture
// the stream is given; the fill is drawn here first and by the stream after.
void View::draw_connect_bar(ui::Canvas &canvas) const
{
    const float shown = loader_.opacity();
    if (shown <= 0.01f)
        return;
    gfx::DrawList &list = canvas.list;
    list.push_opacity(shown);
    ui::Painter paint(list, canvas.fonts, theme_, 0);
    const Color ink = Color::rgb(0xffffff);
    const float radius = kConnectBar.h * 0.5f;
    paint.label(plate_reconnecting_ ? i18n::tr("Reconnecting to the PC") : i18n::tr("Connecting"),
                kConnectBar.x, kConnectBar.y - 20.0f, 22.0f, ink.with_alpha(0.85f));
    list.rounded_rect(kConnectBar, radius, ink.with_alpha(0.16f));
    if (!plate_ && load_progress_ > 0.0f)
        list.rounded_rect({kConnectBar.x, kConnectBar.y,
                           std::max(kConnectBar.w * load_progress_, kConnectBar.h), kConnectBar.h},
                          radius, theme_.primary);
    list.pop_opacity();
}

// The connecting screen's tip, with the buttons drawn as the controller shows
// them.
void View::draw_loader_tip(ui::Canvas &canvas) const
{
    const float shown = loader_.opacity();
    if (shown <= 0.01f)
        return;
    gfx::DrawList &list = canvas.list;
    list.push_opacity(shown);
    ui::Painter paint(list, canvas.fonts, theme_, 0);
    const Color ink = Color::rgb(0xffffff);
    paint.label(i18n::tr("Tip"), kMargin, 780.0f, 21.0f, ink.with_alpha(0.7f));
    const ui::GlyphStyle glyph = ui::GlyphStyle::dark();
    const float cy = 826.0f;
    float x = kMargin;
    // With key hints the shortcut below is shown: it also stops reconnecting.
    if (plate_reconnecting_ && !ui::key_names())
    {
        ui::draw_button(list, canvas.fonts, glyph, ui::Button::circle, x, cy, 38.0f);
        x += ui::button_width(ui::Button::circle, 38.0f) + 18.0f;
        paint.body(i18n::tr("Hold to stop and return to the launcher"), x, cy + 9.0f, 26.0f, ink);
        list.pop_opacity();
        return;
    }
    if (ui::key_names())
    {
        const char *const keys = "Ctrl+Alt+Shift+Q";
        ui::draw_key(list, canvas.fonts, glyph, keys, x, cy, 38.0f);
        x += ui::key_width(keys, 38.0f) + 18.0f;
    }
    else
    {
        ui::draw_button(list, canvas.fonts, glyph, ui::Button::touchpad, x, cy, 38.0f);
        x += ui::button_width(ui::Button::touchpad, 38.0f) + 12.0f;
        x += paint.body("+", x, cy + 9.0f, 26.0f, ink.with_alpha(0.7f)) + 12.0f;
        ui::draw_button(list, canvas.fonts, glyph, ui::Button::l1, x, cy, 38.0f);
        x += ui::button_width(ui::Button::l1, 38.0f) + 18.0f;
    }
    paint.body(i18n::tr("ends the stream and returns here"), x, cy + 9.0f, 26.0f, ink);
    list.pop_opacity();
}

} // namespace launcher
