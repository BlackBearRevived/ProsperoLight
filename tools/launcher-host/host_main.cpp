/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

// The launcher on the PC: the same model and view as the console build, a
// pretend Sunshine network, scripted controller input and a fixed 60 Hz clock.
// It writes a PNG of every state the script names and fails if a check about
// the launcher's behaviour does not hold.
//
// usage: launcher_host <assets dir> <output dir> [width height]

#include "fake_world.hpp"
#include "app_storage.hpp"
#include "user_profiles.hpp"
#include "presentation_preferences.hpp"
#include "host_quit_preferences.hpp"
#include "stream_profile.hpp"
#include "stream_selection.hpp"
#include "lan_http_report.hpp"
#include "connecting_plate.hpp"
#include "i18n.hpp"
#include "client_preferences.hpp"
#include "console_name.h"
#include "host_preferences.hpp"
#include "host_commands.hpp"
#include "game_library.hpp"
#include "game_settings.hpp"
#include "mic_preferences.hpp"
#include "battery_preferences.hpp"
#include "hdr_tone_mapping.hpp"
#include "upscale_preferences.hpp"
#include "lsfg_install.hpp"
#include "video_calibration.hpp"
#include "ui_sound_preferences.hpp"
#include "launcher/forwarded_start.hpp"
#include "launcher/launcher_model.hpp"
#include "keyboard_control.hpp"
#include "launcher/launcher_view.hpp"

#include "audio/cues.hpp"
#include "core/save_file.hpp"
#include "core/version.hpp"
#include "launcher/launcher_icon.hpp"
#include "gfx/gl_program.hpp"
#include "gfx/renderer.hpp"
#include "ui/fonts.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <cmath>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <set>
#include <unistd.h>
#include <vector>

// Exercise both private-file states without reading or packaging a Steam file.
static bool private_models;
extern "C" int __real_stat(const char *, struct stat *);
extern "C" int __wrap_stat(const char *name, struct stat *info)
{
    namespace location = prosperolight::postdecode::lsfg;
    if (private_models &&
        (!std::strcmp(name, location::dll) || !std::strcmp(name, location::ls1_cache)))
    {
        *info = {};
        info->st_mode = S_IFREG;
        info->st_size =
            !std::strcmp(name, location::dll) ? location::file_bytes : location::ls1_bytes;
        return 0;
    }
    return __real_stat(name, info);
}

namespace
{

using hui::Action;
using hui::Direction;
using hui::gfx::Color;

bool open_context()
{
    auto get_platform_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay display =
        get_platform_display != nullptr
            ? get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr)
            : eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0;
    EGLint minor = 0;
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, &major, &minor) ||
        !eglBindAPI(EGL_OPENGL_API))
        return false;
    const EGLint attributes[] = {EGL_CONTEXT_MAJOR_VERSION,
                                 4,
                                 EGL_CONTEXT_MINOR_VERSION,
                                 5,
                                 EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                 EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                                 EGL_NONE};
    EGLContext context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
    return context != EGL_NO_CONTEXT &&
           eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context);
}

bool load_font(hui::gfx::Renderer &renderer, const std::string &path, hui::gfx::Font *font,
               hui::ui::FontRef *ref)
{
    std::string data;
    if (!hui::save::read_file(path, &data, 32u << 20) || !font->load(data))
    {
        std::fprintf(stderr, "cannot load font %s\n", path.c_str());
        return false;
    }
    ref->font = font;
    ref->texture = renderer.batch().create_font_texture(*font);
    return true;
}

// A poster for an app: two tones and a few shapes, different for each one.
// The pretend network sends one byte for a picture; its value picks the poster.
bool make_poster(const unsigned char *png, std::size_t size, launcher::ArtworkImage *image)
{
    constexpr int kWidth = 400;
    constexpr int kHeight = 600;
    if (size != 1)
        return false;
    const int app_id = png[0];
    launcher::Palette tones;
    launcher::Palette *palette = &tones;
    static const std::uint32_t kTones[][3] = {
        {0x2a0f4f, 0x8a2f8f, 0xff5fa2}, {0x0f3d3a, 0x2fa59a, 0x86f0dc},
        {0x1d2e12, 0x4f7a28, 0xcfe07a}, {0x08142e, 0x1f5fb0, 0x35e0ff},
        {0x3a1c10, 0xb0683a, 0xffd9a0}, {0x101820, 0x3a4a52, 0xf2b84b},
        {0x2e0d12, 0xa02a3a, 0xff8a7a}, {0x14103a, 0x4a3fb0, 0xb9a8ff},
    };
    const std::uint32_t *tone = kTones[static_cast<unsigned>(app_id) % 8u];
    palette->dark = Color::rgb(tone[0]);
    palette->mid = Color::rgb(tone[1]);
    palette->accent = Color::rgb(tone[2]);
    std::vector<std::uint8_t> &pixels = image->rgba;
    pixels.resize(static_cast<std::size_t>(kWidth * kHeight * 4));
    const float cx = 120.0f + static_cast<float>((app_id * 37) % 160);
    const float cy = 180.0f + static_cast<float>((app_id * 53) % 240);
    const float radius = 92.0f + static_cast<float>((app_id * 11) % 60);
    for (int y = 0; y < kHeight; ++y)
    {
        for (int x = 0; x < kWidth; ++x)
        {
            const float t = static_cast<float>(y) / kHeight;
            Color c = hui::gfx::mix(palette->mid, palette->dark, t);
            const float d = std::hypot(static_cast<float>(x) - cx, static_cast<float>(y) - cy);
            if (d < radius)
                c = palette->accent;
            else if (std::fmod(static_cast<float>(x + y * 2 + app_id * 9), 128.0f) < 5.0f)
                c = hui::gfx::mix(c, palette->accent, 0.35f);
            std::uint8_t *p = &pixels[static_cast<std::size_t>((y * kWidth + x) * 4)];
            p[0] = static_cast<std::uint8_t>(c.r * 255.0f);
            p[1] = static_cast<std::uint8_t>(c.g * 255.0f);
            p[2] = static_cast<std::uint8_t>(c.b * 255.0f);
            p[3] = 255;
        }
    }
    image->width = kWidth;
    image->height = kHeight;
    return true;
}

struct Step
{
    int frames = 30;
    std::uint32_t press = 0;
    Direction nav = Direction::none;
    const char *capture = nullptr;
    std::uint32_t hold = 0;
    void (*before)() = nullptr; // changes the pretend network before the step
    // after the input frame
    std::function<void(launcher::Model &, launcher::View &)> check = nullptr;
    const char *type = ""; // on a keyboard, with the input frame
};

int failures = 0;

void expect(bool ok, const char *what)
{
    if (!ok)
    {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", what);
    }
}

template <typename Done>
void pump_until(launcher::Model &model, std::uint64_t now_ms, Done done, int limit = 4000)
{
    for (int i = 0; i < limit; ++i)
    {
        model.Poll(now_ms);
        usleep(1000);
        if (!done())
            continue;
        // Let a worker that just became observable finish and apply at this clock.
        for (int settle = 0; settle < 20; ++settle)
        {
            model.Poll(now_ms);
            usleep(1000);
        }
        return;
    }
}

} // namespace

// What a stream of the selected PC in HEVC at 80 Mbps would suggest.
moonlight::BitrateOffer suggestion_for(const launcher::Model &model,
                                       moonlight::BitrateReason reason)
{
    const moonlight_config_host_t *host = model.selected_host();
    return {host->address,
            moonlight_config_host_port(host),
            {reason, MOONLIGHT_VIDEO_CODEC_HEVC, 80,
             reason == moonlight::BitrateReason::Headroom ? 100u : 60u}};
}

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: %s <assets dir> <output dir> [width height]\n", argv[0]);
        return 2;
    }
    const std::string assets = argv[1];
    setenv("PROSPEROLIGHT_LOCALE_DIR", (assets + "/locales").c_str(), 1);
    const std::string output = argv[2];
    const int width = argc > 4 ? std::atoi(argv[3]) : connecting::kWidth;
    const int height = argc > 4 ? std::atoi(argv[4]) : connecting::kHeight;
    if (!open_context())
    {
        std::fprintf(stderr, "no surfaceless EGL OpenGL 4.5 context\n");
        return 1;
    }
    hui::gfx::set_glsl_prefix("#version 450 core\n");

    hui::gfx::Renderer renderer;
    hui::gfx::Font regular;
    hui::gfx::Font semibold;
    hui::gfx::Font display;
    hui::gfx::Font mono;
    hui::ui::Fonts fonts;
    if (!renderer.init() ||
        !load_font(renderer, assets + "/fonts/inter-regular.huifont", &regular, &fonts.regular) ||
        !load_font(renderer, assets + "/fonts/inter-semibold.huifont", &semibold,
                   &fonts.semibold) ||
        !load_font(renderer, assets + "/fonts/montserrat-medium.huifont", &display,
                   &fonts.display) ||
        !load_font(renderer, assets + "/fonts/dejavu-sans-mono.huifont", &mono, &fonts.mono))
        return 1;
    const std::string app_root = assets + "/..";
    const std::string app_version = hui::read_content_version(app_root + "/sce_sys/param.json");
    const auto app_icon = launcher::LoadAppIcon(renderer.batch(), app_root);
    if (app_version.empty() || !app_icon)
    {
        std::fprintf(stderr, "failed to load packaged launcher version or icon\n");
        return 1;
    }
    fonts.pixel = fonts.mono;
    fonts.hand = fonts.regular;

    // Every sound the widgets ask for must have a recording in the launcher's set.
    hui::audio::SoundBank sounds;
    const auto bank = sounds.load(assets + "/audio/sfx");
    std::fprintf(stderr, "sounds: %d files, %d rejected\n", bank.files, bank.rejected);
    expect(bank.files > 0 && bank.rejected == 0, "the sound set loads");

    GLuint framebuffer = 0;
    GLuint color = 0;
    glGenFramebuffers(1, &framebuffer);
    glGenRenderbuffers(1, &color);
    glBindRenderbuffer(GL_RENDERBUFFER, color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return 1;
    hui::save::ensure_directory(output);
    const auto preferences = output + "/preferences";
    hui::save::ensure_directory(preferences);
    std::snprintf(storage::g_paths.config, sizeof(storage::g_paths.config), "%s/config.bin",
                  preferences.c_str());
    std::snprintf(storage::g_paths.logs, sizeof(storage::g_paths.logs), "%s", preferences.c_str());

    // ---- the pretend network ----
    fake::Pc gaming;
    gaming.address = "192.168.4.20";
    gaming.name = "Gaming-PC";
    gaming.current_app = 1;
    gaming.pyrowave_profiles =
        SCM_PYROWAVE | SCM_PYROWAVE_444 | SCM_PYROWAVE_HDR10 | SCM_PYROWAVE_HDR10_444;
    static const char *const kNames[] = {"Desktop",       "Lumen Drift",  "Tidewater",
                                         "Glass Orchard", "Neon Harbor",  "Paper Kites",
                                         "Hollow Signal", "Copper Vale",  "Night Ferry",
                                         "Salt & Ember",  "Quiet Engine", "Caf\xC3\xA9 Mistral"};
    for (int i = 0; i < 12; ++i)
        gaming.apps.push_back({i + 1, kNames[i]});
    fake::Pc office;
    office.address = "192.168.4.31";
    office.port = 48989;
    office.name = "Office-PC";
    office.paired = false;
    fake::Pc living;
    living.address = "192.168.4.44";
    living.name = "Living-Room";
    living.online = false;
    living.discoverable = false;
    fake::world() = {gaming, office, living};
    const std::vector<fake::Pc> initial_world = fake::world();

    // ---- A saved PC found at another address (#182) ----
    {
        struct Saved
        {
            const char *address;
            const char *identity;
        };
        const auto pc_at = [](const char *address, const char *certificate, bool paired)
        {
            fake::Pc pc;
            pc.address = address;
            pc.name = "Desk";
            pc.identity = "desk-id";
            pc.certificate = certificate;
            pc.paired = paired;
            return pc;
        };
        // Starts with one saved PC, searches, and lets every PC answer.
        const auto search = [&](launcher::Model &model, const Saved &saved)
        {
            fake::erase_saved_file();
            moonlight_config_t config{};
            moonlight_config_defaults(&config);
            config.host_count = 1;
            std::snprintf(config.hosts[0].address, sizeof(config.hosts[0].address), "%s",
                          saved.address);
            std::snprintf(config.hosts[0].name, sizeof(config.hosts[0].name), "Desk");
            std::snprintf(config.hosts[0].unique_id, sizeof(config.hosts[0].unique_id), "%s",
                          saved.identity);
            config.hosts[0].http_port = 47989;
            expect(moonlight_config_save(&config), "a moved-PC config saves");
            std::uint64_t now_ms = 1000;
            model.Initialize(now_ms);
            pump_until(model, now_ms, [&] { return model.backend_valid(); });
            model.Refresh(true);
            pump_until(model, now_ms, [&] { return model.busy() == launcher::Busy::none; });
            // The other PCs are asked after the selected one.
            pump_until(model, now_ms, [] { return false; }, 100);
        };

        {
            // A new DHCP address: the pairing moves with the PC.
            fake::pins() = {{"192.168.4.20:47989", "real"}};
            fake::world() = {pc_at("192.168.4.77", "real", false)};
            launcher::Model model;
            search(model, {"192.168.4.20", "desk-id"});
            expect(model.config().host_count == 1 &&
                       std::string(model.config().hosts[0].address) == "192.168.4.77",
                   "a paired PC is followed to its new address");
            expect(model.backend().online && model.backend().paired,
                   "the PC is still paired at its new address");
            expect(fake::pins() ==
                       std::map<std::string, std::string>{{"192.168.4.77:47989", "real"}},
                   "its certificate moved with it");
        }
        {
            // Another device repeats the PC's identity.
            fake::pins() = {{"192.168.4.20:47989", "real"}};
            fake::world() = {pc_at("192.168.4.66", "fake", false)};
            launcher::Model model;
            search(model, {"192.168.4.20", "desk-id"});
            expect(model.config().host_count == 2 &&
                       std::string(model.config().hosts[0].address) == "192.168.4.20" &&
                       std::string(model.config().hosts[0].unique_id) == "desk-id",
                   "a copied identity does not move the saved PC");
            expect(std::string(model.config().hosts[1].address) == "192.168.4.66" &&
                       !model.config().hosts[1].unique_id[0],
                   "the device that copied it is listed on its own");
            expect(fake::pins() ==
                       std::map<std::string, std::string>{{"192.168.4.20:47989", "real"}},
                   "the saved certificate stays where it was");
        }
        {
            // A saved name is kept when a search finds the PC's address.
            fake::pins() = {{"desk.local:47989", "real"}};
            fake::world() = {pc_at("desk.local", "real", true),
                             pc_at("192.168.4.20", "real", false)};
            fake::world()[0].discoverable = false;
            launcher::Model model;
            search(model, {"desk.local", "desk-id"});
            expect(model.config().host_count == 1 &&
                       std::string(model.config().hosts[0].address) == "desk.local",
                   "a search keeps the name of a saved PC");
            expect(model.backend().paired, "the named PC stays paired");
            expect(fake::pins() == std::map<std::string, std::string>{{"desk.local:47989", "real"}},
                   "no certificate is left behind for the address");
        }
        {
            // A name that does not answer here must not hide the address that does.
            fake::pins() = {{"desk.example.org:47989", "real"}};
            fake::world() = {pc_at("192.168.4.20", "real", false)};
            launcher::Model model;
            search(model, {"desk.example.org", "desk-id"});
            expect(model.config().host_count == 2 &&
                       std::string(model.config().hosts[0].address) == "desk.example.org" &&
                       std::string(model.config().hosts[1].address) == "192.168.4.20",
                   "an unreachable name and the found address are both kept");
            expect(model.host_status(1).online && model.host_status(1).paired,
                   "the found address is already paired");
        }
        {
            // Without a certificate there is nothing to protect: as before.
            fake::pins().clear();
            fake::world() = {pc_at("192.168.4.77", "real", false)};
            launcher::Model model;
            search(model, {"192.168.4.20", "desk-id"});
            expect(model.config().host_count == 1 &&
                       std::string(model.config().hosts[0].address) == "192.168.4.77",
                   "an unpaired PC is followed by its identity");
        }
        fake::pins().clear();
        fake::world() = initial_world;
        fake::erase_saved_file();
    }

    // ---- Step 05: model persistence, worker wake jobs, and recovery timing ----
    {
        const std::uint8_t test_mac[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
        const auto save_one_host = [&](bool mac_valid, std::uint16_t port)
        {
            fake::erase_saved_file();
            moonlight_config_t config{};
            moonlight_config_defaults(&config);
            config.host_count = 1;
            config.selected_host = 0;
            std::snprintf(config.hosts[0].address, sizeof(config.hosts[0].address), "%s",
                          "192.168.4.20");
            std::snprintf(config.hosts[0].name, sizeof(config.hosts[0].name), "%s", "Gaming-PC");
            config.hosts[0].http_port = port;
            config.hosts[0].manual = 1;
            if (mac_valid)
                std::memcpy(config.hosts[0].mac, test_mac, sizeof(test_mac));
            expect(moonlight_config_save(&config), "a wake-test config saves");
        };
        const auto save_two_hosts = [&]()
        {
            fake::erase_saved_file();
            moonlight_config_t config{};
            moonlight_config_defaults(&config);
            config.host_count = 2;
            config.selected_host = 0;
            std::snprintf(config.hosts[0].address, sizeof(config.hosts[0].address), "%s",
                          "192.168.4.20");
            std::snprintf(config.hosts[0].name, sizeof(config.hosts[0].name), "%s", "Gaming-PC");
            config.hosts[0].http_port = 47989;
            config.hosts[0].manual = 1;
            std::memcpy(config.hosts[0].mac, test_mac, sizeof(test_mac));
            std::snprintf(config.hosts[1].address, sizeof(config.hosts[1].address), "%s",
                          "192.168.4.31");
            std::snprintf(config.hosts[1].name, sizeof(config.hosts[1].name), "%s", "Office-PC");
            config.hosts[1].http_port = 47989;
            config.hosts[1].manual = 1;
            std::memcpy(config.hosts[1].mac, test_mac, sizeof(test_mac));
            expect(moonlight_config_save(&config), "a two-host wake-test config saves");
        };
        const auto wake_pc = [&](bool online, bool mac_valid)
        {
            fake::Pc pc;
            pc.address = "192.168.4.20";
            pc.name = "Gaming-PC";
            pc.online = online;
            pc.paired = true;
            pc.discoverable = false;
            pc.mac_valid = mac_valid;
            if (mac_valid)
                std::memcpy(pc.mac, test_mac, sizeof(test_mac));
            return pc;
        };
        const auto start_model =
            [&](launcher::Model &model, std::uint64_t &now_ms, bool app_start = false)
        {
            fake::reset_wake();
            fake::reset_refresh_calls();
            model.set_wake_sender(fake::send_wake);
            model.Initialize(now_ms);
            if (app_start)
                model.ArmStartWake();
            pump_until(model, now_ms, [&] { return model.backend_valid(); });
            expect(model.backend_valid(), "the wake-test PC answered");
            if (model.backend_valid() && !model.backend().online)
            {
                // The launcher confirms offline after three failures. Advance
                // its health clock rather than bypassing the production policy.
                const int initial_refreshes = fake::refresh_calls();
                for (int retry = 1; retry <= 2; ++retry)
                {
                    now_ms += 1000;
                    model.Poll(now_ms);
                    pump_until(model, now_ms,
                               [&]
                               {
                                   return fake::refresh_calls() >= initial_refreshes + retry &&
                                          (retry < 2 || model.host_status(0).known);
                               });
                }
                expect(model.host_status(0).known && !model.host_status(0).online,
                       "three failed checks confirm the offline wake-test PC");
            }
        };
        {
            save_two_hosts();
            auto second = office;
            second.port = 47989;
            second.paired = true;
            fake::world() = {gaming, second};
            launcher::Model model;
            std::uint64_t now_ms = 100;
            const int initial_lists = fake::library_calls();
            start_model(model, now_ms);
            pump_until(model, now_ms, [&] { return model.host_status(1).known; });
            const auto apps = model.backend().apps;
            expect(!apps.empty() && fake::library_calls() == initial_lists + 1,
                   "initial refresh loads the selected library only");
            fake::set_library_failure(true);
            const int checks = fake::refresh_calls();
            now_ms += 5000;
            pump_until(model, now_ms, [&] { return fake::refresh_calls() > checks; });
            expect(fake::library_calls() == initial_lists + 1 && model.backend().apps == apps,
                   "health polls preserve titles without requesting a library");
            model.Refresh(false);
            pump_until(model, now_ms, [&] { return fake::library_calls() >= initial_lists + 2; });
            expect(model.backend().online && model.host_status(0).online &&
                       model.backend().apps == apps && model.backend().error[0],
                   "an app-list failure keeps the PC online and preserves the last library");
            fake::set_library_failure(false);
            fake::world()[0].apps.clear();
            now_ms += 60000;
            pump_until(model, now_ms, [&] { return fake::library_calls() >= initial_lists + 3; });
            expect(model.backend().online && model.backend().library_loaded &&
                       model.backend().apps.empty() && model.host_status(0).app_count == 0,
                   "the slower refresh accepts an empty library after recovery");
        }
        const auto start_checking = [&](launcher::Model &model, std::uint64_t &now_ms)
        {
            save_one_host(true, 47989);
            fake::world() = {wake_pc(false, true)};
            start_model(model, now_ms);
            expect(model.can_wake_selected(), "an offline PC with a MAC can be woken");
            fake::reset_refresh_calls();
            model.WakeSelectedHost();
            pump_until(model, now_ms,
                       [&] { return model.wake_state() == launcher::WakeState::checking; });
            expect(model.wake_state() == launcher::WakeState::checking,
                   "a complete wake send enters checking");
        };
        const auto notice_has = [&](launcher::Model &model, const char *title)
        {
            for (const launcher::Notice &notice : model.TakeNotices())
                if (notice.title == title)
                    return true;
            return false;
        };

        // A valid online snapshot teaches the MAC; missing or invalid data does not erase it.
        {
            save_one_host(false, 47989);
            fake::world() = {wake_pc(true, true)};
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            moonlight_config_t saved{};
            expect(moonlight_config_load(&saved) && saved.host_count == 1 &&
                       std::memcmp(saved.hosts[0].mac, test_mac, sizeof(test_mac)) == 0,
                   "a valid snapshot MAC persists");
            fake::world()[0].mac_valid = false;
            fake::reset_refresh_calls();
            model.Refresh(false);
            pump_until(model, now_ms, [&] { return fake::refresh_calls() > 0; });
            expect(moonlight_config_load(&saved) &&
                       std::memcmp(saved.hosts[0].mac, test_mac, sizeof(test_mac)) == 0,
                   "a missing MAC preserves the saved value");
            fake::world()[0].mac_valid = true;
            std::memset(fake::world()[0].mac, 0, sizeof(fake::world()[0].mac));
            fake::reset_refresh_calls();
            model.Refresh(false);
            pump_until(model, now_ms, [&] { return fake::refresh_calls() > 0; });
            expect(moonlight_config_load(&saved) &&
                       std::memcmp(saved.hosts[0].mac, test_mac, sizeof(test_mac)) == 0,
                   "an invalid MAC preserves the saved value");
            model.Shutdown();
        }

        // One queued send, copied MAC, packet-sent state distinct from recovery,
        // and the first one-second health check.
        {
            save_one_host(true, 47989);
            fake::world() = {wake_pc(false, true)};
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            expect(model.can_wake_selected(), "a known offline PC with a MAC is wakeable");
            const unsigned before = model.revision();
            model.WakeSelectedHost();
            expect(model.wake_state() == launcher::WakeState::sending,
                   "a wake request enters sending");
            expect(model.busy() == launcher::Busy::waking, "sending is visible as waking");
            expect(model.revision() > before, "the wake request changes visible state");
            model.WakeSelectedHost();
            pump_until(model, now_ms,
                       [&] { return model.wake_state() == launcher::WakeState::checking; });
            expect(fake::wake_sends() == 1, "repeated confirm queues only one send");
            expect(fake::wake_last_mac_valid() == 1, "the queued job carries the valid MAC");
            expect(model.wake_state() == launcher::WakeState::checking,
                   "a complete send enters checking");
            expect(model.backend().online == 0, "packet sent does not claim the PC woke");
            expect(!model.can_wake_selected(), "checking rejects another wake");
            expect(notice_has(model, "Wake packet sent"), "packet-sent notice is represented");
            fake::reset_refresh_calls();
            model.Poll(now_ms + 999);
            usleep(3000);
            expect(fake::refresh_calls() == 0, "the first recovery check waits one second");
            model.Poll(now_ms + 1000);
            pump_until(model, now_ms + 1000, [&] { return fake::refresh_calls() > 0; });
            expect(model.wake_state() == launcher::WakeState::checking,
                   "an offline recovery check keeps checking");
            fake::world()[0].online = true;
            fake::reset_refresh_calls();
            model.Poll(now_ms + 2000);
            pump_until(model, now_ms + 2000,
                       [&] { return model.wake_state() == launcher::WakeState::none; });
            expect(model.wake_state() == launcher::WakeState::none,
                   "the first online result clears checking");
            expect(model.backend().online != 0, "recovery is observed separately from send");
            expect(!model.can_wake_selected(), "an online PC is not wakeable");
            expect(model.revision() > before, "recovery changes visible state");
            model.Shutdown();
        }

        // Send failure clears immediately and is reported accurately.
        {
            save_one_host(true, 47989);
            fake::world() = {wake_pc(false, true)};
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            fake::set_wake_failure(true);
            model.WakeSelectedHost();
            pump_until(model, now_ms,
                       [&] {
                           return fake::wake_sends() > 0 &&
                                  model.wake_state() == launcher::WakeState::none;
                       });
            expect(model.wake_state() == launcher::WakeState::none,
                   "send failure clears the wake window");
            expect(model.can_wake_selected(), "send failure permits another attempt");
            expect(notice_has(model, "Wake packet was not sent"),
                   "send failure notice is represented");
            model.Shutdown();
            fake::set_wake_failure(false);
        }

        // Online and no-MAC hosts never send.
        {
            save_one_host(true, 47989);
            fake::world() = {wake_pc(true, true)};
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            expect(!model.can_wake_selected(), "an online PC is never wakeable");
            model.WakeSelectedHost();
            usleep(3000);
            expect(fake::wake_sends() == 0, "an online PC never sends a wake packet");
            model.Shutdown();
        }
        {
            save_one_host(false, 47989);
            fake::world() = {wake_pc(false, false)};
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            expect(!model.can_wake_selected(), "an offline PC without a MAC is not wakeable");
            model.WakeSelectedHost();
            usleep(3000);
            expect(fake::wake_sends() == 0, "a no-MAC PC never sends a wake packet");
            model.Shutdown();
        }

        // An intermittent failure must not wake a PC that the launcher still
        // considers online. Its existing health policy requires three failures.
        {
            save_one_host(true, 47989);
            fake::world() = {wake_pc(true, true)};
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            expect(model.host_status(0).online, "the initial host status is online");
            fake::set_pc_online(0, false);
            for (int failure = 1; failure <= 3; ++failure)
            {
                fake::reset_refresh_calls();
                const std::uint64_t at = now_ms + 4000 + static_cast<std::uint64_t>(failure) * 1000;
                model.Poll(at);
                pump_until(model, at,
                           [&]
                           {
                               return fake::refresh_calls() > 0 &&
                                      (failure < 3 ? model.reconnecting() : !model.reconnecting());
                           });
                if (failure < 3)
                {
                    expect(model.host_status(0).online,
                           "the host stays online during transient failures");
                    expect(!model.can_wake_selected(),
                           "WOL is unavailable during transient health failures");
                    model.WakeSelectedHost();
                    expect(fake::wake_sends() == 0, "transient failures never send wake packets");
                }
            }
            expect(!model.host_status(0).online, "three failed checks confirm offline");
            expect(model.can_wake_selected(), "confirmed offline enables Wake PC");
            model.Shutdown();
        }

        // The window is one-second checks for thirty seconds, then normal cadence.
        {
            save_one_host(true, 47989);
            fake::world() = {wake_pc(false, true)};
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            fake::reset_refresh_calls();
            model.WakeSelectedHost();
            pump_until(model, now_ms,
                       [&] { return model.wake_state() == launcher::WakeState::checking; });
            expect(model.wake_state() == launcher::WakeState::checking,
                   "the deadline test enters checking");
            for (int i = 1; i <= 30; ++i)
            {
                const std::uint64_t at = now_ms + static_cast<std::uint64_t>(i) * 1000;
                model.Poll(at);
                pump_until(model, at,
                           [&]
                           {
                               return fake::refresh_calls() >= i &&
                                      (i < 30 || model.wake_state() == launcher::WakeState::none);
                           });
            }
            expect(fake::refresh_calls() == 30, "checking runs once per second for thirty checks");
            expect(model.wake_state() == launcher::WakeState::none,
                   "the deadline clears checking without declaring wake failed");
            fake::reset_refresh_calls();
            model.Poll(now_ms + 34000);
            usleep(3000);
            expect(fake::refresh_calls() == 0, "normal health cadence resumes after the deadline");
            model.Poll(now_ms + 35000);
            pump_until(model, now_ms + 35000, [&] { return fake::refresh_calls() > 0; });
            expect(fake::refresh_calls() > 0, "normal health resumes after the deadline");
            model.Shutdown();
        }

        // "Wake PC at start": one packet for a confirmed offline PC, at the app's start only.
        {
            const auto set_wake_at_start = [&](bool enabled)
            {
                moonlight_config_t saved{};
                expect(moonlight_config_load(&saved) != 0, "the wake-at-start PC is saved");
                prosperolight::HostPreferences preferences;
                preferences.wake_at_start = enabled;
                expect(prosperolight::host_preferences_save(saved.hosts[0], preferences),
                       "the wake-at-start setting saves");
            };
            const auto settle = [&](launcher::Model &model, std::uint64_t now_ms)
            {
                for (int i = 0; i < 20; ++i)
                {
                    model.Poll(now_ms);
                    usleep(1000);
                }
            };
            save_one_host(true, 47989);
            set_wake_at_start(true);
            {
                fake::world() = {wake_pc(false, true)};
                std::uint64_t now_ms = 1000;
                launcher::Model model;
                start_model(model, now_ms, true);
                pump_until(model, now_ms,
                           [&] { return model.wake_state() == launcher::WakeState::checking; });
                expect(fake::wake_sends() == 1 && model.start_wake_sent(),
                       "the app's start wakes an offline PC");
                // Still offline once the checks are over: it is not sent again.
                for (int i = 1; i <= 40; ++i)
                {
                    model.Poll(now_ms + static_cast<std::uint64_t>(i) * 1000);
                    usleep(1000);
                }
                expect(fake::wake_sends() == 1, "the start's wake packet is sent once");
                model.Shutdown();
            }
            {
                // As after a stream: the launcher opens again without arming it.
                fake::world() = {wake_pc(false, true)};
                std::uint64_t now_ms = 1000;
                launcher::Model model;
                start_model(model, now_ms);
                settle(model, now_ms);
                expect(fake::wake_sends() == 0 && model.can_wake_selected(),
                       "returning to the launcher never wakes the PC by itself");
                model.Shutdown();
            }
            {
                set_wake_at_start(false);
                fake::world() = {wake_pc(false, true)};
                std::uint64_t now_ms = 1000;
                launcher::Model model;
                start_model(model, now_ms, true);
                settle(model, now_ms);
                expect(fake::wake_sends() == 0 && !model.start_wake_pending(),
                       "nothing is sent while the setting is off");
                model.Shutdown();
                set_wake_at_start(true);
            }
            {
                // Another selection calls it off.
                save_two_hosts();
                fake::world() = {wake_pc(false, true)};
                std::uint64_t now_ms = 1000;
                fake::reset_wake();
                launcher::Model model;
                model.set_wake_sender(fake::send_wake);
                model.Initialize(now_ms);
                model.ArmStartWake();
                expect(model.start_wake_pending(), "the start waits for the PC's status");
                model.SelectHost(1);
                expect(!model.start_wake_pending(), "selecting another PC calls the wake off");
                model.Shutdown();
                save_one_host(true, 47989);
            }
            // A forwarded start outlasts its usual patience once the packet went out.
            const auto forward = [&](launcher::Model &model, std::uint64_t &now_ms,
                                     launcher::ForwardedStart &forwarded)
            {
                fake::reset_wake();
                model.set_wake_sender(fake::send_wake);
                model.Initialize(now_ms);
                prosperolight::ForwardedLaunch launch;
                launch.app = "Desktop";
                forwarded.Begin(launch, now_ms);
            };
            const auto advance_until = [&](launcher::Model &model, std::uint64_t &now_ms,
                                           launcher::ForwardedStart &forwarded, std::uint64_t end,
                                           std::string *reason)
            {
                auto step = launcher::ForwardedStart::Step::waiting;
                while (now_ms < end && step == launcher::ForwardedStart::Step::waiting)
                {
                    now_ms += 250;
                    model.Poll(now_ms);
                    usleep(500);
                    model.Poll(now_ms);
                    step = forwarded.Advance(model, now_ms, reason);
                }
                return step;
            };
            for (const bool wakes : {true, false})
            {
                fake::world() = {wake_pc(false, true)};
                fake::world()[0].apps.push_back({1, "Desktop"});
                std::uint64_t now_ms = 1000;
                launcher::Model model;
                launcher::ForwardedStart forwarded;
                std::string reason;
                forward(model, now_ms, forwarded);
                expect(advance_until(model, now_ms, forwarded, 60000, &reason) ==
                               launcher::ForwardedStart::Step::waiting &&
                           forwarded.waking() && fake::wake_sends() == 1,
                       "a forwarded start wakes the PC and keeps waiting");
                if (wakes)
                    fake::set_pc_online(0, true);
                const auto step = advance_until(model, now_ms, forwarded, 120000, &reason);
                expect(step == (wakes ? launcher::ForwardedStart::Step::start
                                      : launcher::ForwardedStart::Step::failed),
                       "a forwarded start ends as the woken PC does");
                model.Shutdown();
            }
            {
                set_wake_at_start(false);
                fake::world() = {wake_pc(false, true)};
                fake::world()[0].apps.push_back({1, "Desktop"});
                std::uint64_t now_ms = 1000;
                launcher::Model model;
                launcher::ForwardedStart forwarded;
                std::string reason;
                forward(model, now_ms, forwarded);
                expect(advance_until(model, now_ms, forwarded, 60000, &reason) ==
                               launcher::ForwardedStart::Step::failed &&
                           now_ms <= 16500 && fake::wake_sends() == 0,
                       "without the setting a forwarded start gives up as before");
                model.Shutdown();
            }
            moonlight_config_t saved{};
            if (moonlight_config_load(&saved))
                prosperolight::host_preferences_remove(saved.hosts[0]);
        }

        // Selection, port, removal, reset, and shutdown each clear the window.
        {
            save_two_hosts();
            fake::world() = {wake_pc(false, true), wake_pc(false, true)};
            fake::world()[1].address = "192.168.4.31";
            fake::world()[1].name = "Office-PC";
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_model(model, now_ms);
            model.WakeSelectedHost();
            pump_until(model, now_ms,
                       [&] { return model.wake_state() == launcher::WakeState::checking; });
            expect(model.wake_state() == launcher::WakeState::checking,
                   "selection-cancel test enters checking");
            model.SelectHost(1);
            expect(model.wake_state() == launcher::WakeState::none,
                   "selection change clears checking");
            model.Shutdown();
        }
        {
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_checking(model, now_ms);
            std::string error;
            expect(model.SetPort("48989", &error), "the wake-test port change succeeds");
            expect(model.wake_state() == launcher::WakeState::none, "port change clears checking");
            model.Shutdown();
        }
        {
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_checking(model, now_ms);
            model.RemoveHost();
            expect(model.wake_state() == launcher::WakeState::none, "host removal clears checking");
            model.Shutdown();
        }
        {
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_checking(model, now_ms);
            model.Initialize(now_ms);
            expect(model.wake_state() == launcher::WakeState::none, "model reset clears checking");
            model.Shutdown();
        }
        {
            std::uint64_t now_ms = 1000;
            launcher::Model model;
            start_checking(model, now_ms);
            model.Shutdown();
            expect(model.wake_state() == launcher::WakeState::none,
                   "model shutdown clears checking");
        }

        fake::world() = initial_world;
    }

    const std::uint32_t confirm = hui::action_bit(Action::confirm);
    const std::uint32_t back = hui::action_bit(Action::back);
    const std::uint32_t next = hui::action_bit(Action::page_next);
    const std::uint32_t previous = hui::action_bit(Action::page_prev);
    const std::uint32_t options = hui::action_bit(Action::menu);
    const std::uint32_t triangle = hui::action_bit(Action::north);
    const std::uint32_t square = hui::action_bit(Action::west);

    std::vector<unsigned char> pixels(static_cast<std::size_t>(width * height * 4));
    stbi_flip_vertically_on_write(1);
    launcher::Frame frame;
    std::uint64_t now_ms = 1000;
    std::size_t cue_count = 0;
    std::size_t missing_cues = 0;

    // A pretend catalog: when set, the launcher is told a newer version exists.
    static int update_checks = 0;
    bool offer_update = false;
    // A pretend update helper: so many frames of download, then of unpacking.
    struct PretendUpdate
    {
        bool installable = false;
        bool notes = false;
        bool fails = false;
        bool begun = false;
        bool cancelled = false;
        bool applied = false;
        int begins = 0;
        int polls = 0;
    };
    static PretendUpdate pretend;
    static int update_exits = 0;

    // The picture a session that starts a stream hands to the stream.
    std::vector<unsigned char> plate, reconnecting_plate;
    launcher::View::ConnectBar plate_bar;

    // Runs one launcher from start-up until its script ends; returns whether
    // it asked for a stream.
    // What the last session's forwarded launch came to (docs/FORWARDER.md).
    std::string forwarded_app;
    int started_app_id = 0, approved_switch = 0;
    moonlight_stream_options_t started_options{};
    std::string forwarded_reason;
    const auto session = [&](const char *prefix, const std::vector<Step> &script,
                             const char *stream_error,
                             const moonlight_config_t *initial = nullptr) -> bool
    {
        launcher::Model model;
        model.set_artwork_decoder(make_poster);
        model.set_wake_sender(fake::send_wake);
        if (offer_update)
            model.set_update_check(
                [](launcher::UpdateOffer *offer)
                {
                    ++update_checks;
                    std::snprintf(offer->version, sizeof(offer->version), "01.000.090");
                    offer->installable = pretend.installable;
                    offer->size = 84000000;
                    if (pretend.notes)
                        offer->notes =
                            "Streaming\n- PyroWave, a GPU codec for hosts that offer it.\n"
                            "- Frame pacing: Unpaced, Paced and Paced+VRR.\n"
                            "- More of the DualSense reaches the game: adaptive triggers, "
                            "light bar, motion and touchpad contacts.\nUpdates\n"
                            "- ProsperoLight installs new releases by itself.\n"
                            "Note: this release must be installed by hand; later ones "
                            "arrive through this dialog.\n"
                            "The decoder still limits the usable bitrate at 4K, as the "
                            "Settings screen shows.";
                    offer->notes_truncated = pretend.notes;
                    return true;
                });
        model.Initialize(now_ms);
        if (initial)
        {
            model.settings() = *initial;
            model.SettingsChanged();
        }
        launcher::View view(model, fonts);
        view.set_version(app_version);
        view.set_app_icon(app_icon);
        view.set_players(2);
        view.set_storage({true, "/data/prosperolight/config", "/data/prosperolight/pairing",
                          "/data/prosperolight/logs"});
        view.show_stream_error(stream_error);
        launcher::ForwardedStart forwarded;
        forwarded.Begin(std::move(prosperolight::pending_forwarded_launch()), now_ms);
        prosperolight::pending_forwarded_launch() = {};
        if (forwarded.active())
            view.begin_forwarded(forwarded.launch().app, forwarded.launch().pc);
        forwarded_app.clear();
        forwarded_reason.clear();
        launcher::UpdateActions actions;
        actions.begin = []
        {
            pretend.begun = true;
            pretend.cancelled = pretend.applied = false;
            pretend.polls = 0;
            ++pretend.begins;
            return true;
        };
        actions.poll = [](launcher::UpdateProgress *progress)
        {
            *progress = launcher::UpdateProgress{};
            if (!pretend.begun)
                return;
            const int at = ++pretend.polls;
            if (pretend.cancelled)
            {
                progress->phase = launcher::UpdatePhase::cancelled;
            }
            else if (at < 20)
            {
                progress->phase = launcher::UpdatePhase::starting;
            }
            else if (pretend.fails && at > 70)
            {
                progress->phase = launcher::UpdatePhase::failed;
                std::snprintf(progress->error, sizeof(progress->error),
                              "The download doesn't match the catalog's listing");
            }
            else if (at < 140)
            {
                progress->phase = launcher::UpdatePhase::downloading;
                progress->total = 84000000;
                progress->done = static_cast<std::uint64_t>(at - 20) * 700000;
                std::snprintf(progress->time_left, sizeof(progress->time_left), "about 20 s left");
            }
            else if (at < 200)
            {
                progress->phase = launcher::UpdatePhase::unpacking;
                progress->total = 190000000;
                progress->done = static_cast<std::uint64_t>(at - 140) * 3166666;
            }
            else
            {
                progress->phase = launcher::UpdatePhase::ready;
            }
        };
        actions.cancel = [] { pretend.cancelled = true; };
        actions.apply = []
        {
            pretend.applied = true;
            return true;
        };
        actions.finish = [] { pretend.begun = false; };
        view.set_update_actions(actions);
        bool started = false;
        int posters_live = 0;
        int posters_made = 0;
        const auto step_frame = [&](const hui::InputFrame &input)
        {
            now_ms += 17;
            model.Poll(now_ms);
            launcher::ArtworkImage image;
            while (model.TakeArtwork(&image))
            {
                const std::uint32_t texture =
                    renderer.batch().create_texture(image.width, image.height, image.rgba.data());
                ++posters_live;
                ++posters_made;
                view.set_artwork(
                    image.app_id, texture, static_cast<float>(image.width) / image.height,
                    launcher::View::palette_of(image.rgba.data(), image.width, image.height));
            }
            for (std::uint32_t texture : view.take_released_textures())
            {
                glDeleteTextures(1, &texture);
                --posters_live;
            }
            hui::ui::Feedback feedback;
            view.update(input, 1.0f / 60.0f, feedback);
            {
                std::string reason;
                const launcher::ForwardedStart::Step step =
                    forwarded.Advance(model, now_ms, &reason);
                if (step == launcher::ForwardedStart::Step::start)
                {
                    forwarded_app = model.backend().apps[model.selected_app()].name;
                    view.start_selected(feedback);
                }
                else if (step == launcher::ForwardedStart::Step::failed)
                {
                    forwarded_reason = reason;
                    view.end_forwarded();
                    model.ShowNotice(launcher::NoticeKind::error,
                                     i18n::tr("The stream was not started"), reason, 8.0f);
                }
            }
            for (const hui::audio::CueEvent &event : feedback.cues)
            {
                ++cue_count;
                if (!sounds.has_recording(event.cue, hui::audio::SoundSet::glass))
                {
                    ++missing_cues;
                    std::fprintf(stderr, "no glass recording for cue %s\n",
                                 hui::audio::cue_name(event.cue));
                }
            }
            if (view.take_start_stream())
            {
                started = true;
                started_app_id = model.backend().apps[model.selected_app()].id;
                approved_switch = view.confirmed_running_app_id();
                std::string error;
                expect(model.ResolveStreamOptions(started_options, error),
                       "a started stream has its options");
            }
            if (view.take_update_exit())
                ++update_exits;
            usleep(400); // lets the worker thread answer between frames
        };
        const auto render = [&](const std::string &name)
        {
            frame.reset();
            frame.glass_texture = renderer.glass_texture();
            view.draw(frame);
            if (std::getenv("PROSPEROLIGHT_LAYOUT_CHECK") && name.find("row-") != std::string::npos)
                return;
            renderer.begin();
            renderer.backdrop(frame.backdrop);
            renderer.draw(frame.scene);
            renderer.glass();
            renderer.draw(frame.overlay);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.present(framebuffer, width, height);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            for (std::size_t i = 3; i < pixels.size(); i += 4)
                pixels[i] = 255;
            const std::string path = output + "/" + prefix + "-" + name + ".png";
            stbi_write_png(path.c_str(), width, height, 4, pixels.data(), width * 4);
            std::fprintf(stderr, "wrote %s: %zu shapes, %zu draw calls, GL error 0x%x\n",
                         path.c_str(), renderer.last_instances(), renderer.last_draw_calls(),
                         glGetError());
        };
        hui::InputFrame idle;
        idle.connected = true;
        for (const Step &step : script)
        {
            if (step.before)
                step.before();
            hui::InputFrame held = idle;
            held.held = step.hold;
            for (int i = 0; i < step.frames && !started; ++i)
                step_frame(held);
            if (step.capture)
                render(step.capture);
            hui::InputFrame input = idle;
            input.pressed = step.press;
            input.held = step.press | step.hold;
            input.nav = step.nav;
            input.text = step.type;
            if (!started)
                step_frame(input);
            if (step.check)
                step.check(model, view);
        }
        if (started)
        {
            // What the console does at this moment: the connecting screen once
            // more, without the fill of its bar, read back as pixels.
            // Then the one it shows while it reconnects.
            const auto read = [&](bool reconnecting, std::vector<unsigned char> &picture)
            {
                view.set_plate(true, reconnecting);
                frame.reset();
                frame.glass_texture = renderer.glass_texture();
                view.draw(frame);
                view.set_plate(false);
                renderer.begin();
                renderer.backdrop(frame.backdrop);
                renderer.draw(frame.scene);
                renderer.glass();
                renderer.draw(frame.overlay);
                glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
                glClearColor(0, 0, 0, 1);
                glClear(GL_COLOR_BUFFER_BIT);
                renderer.present(framebuffer, width, height);
                glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
                glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
                const std::size_t row = static_cast<std::size_t>(width) * 4;
                picture.resize(pixels.size());
                for (int y = 0; y < height; ++y)
                    std::memcpy(picture.data() + static_cast<std::size_t>(y) * row,
                                pixels.data() + static_cast<std::size_t>(height - 1 - y) * row,
                                row);
            };
            read(false, plate);
            plate_bar = view.connecting_bar();
            read(true, reconnecting_plate);
        }
        if (std::strcmp(prefix, "large-library") == 0)
        {
            expect(model.backend().app_count == 200 && model.backend().apps.size() == 200,
                   "the launcher keeps all 200 host applications");
            hui::InputFrame navigate = idle;
            navigate.nav = Direction::down;
            for (int i = 0; i < 28; ++i)
                step_frame(navigate);
            navigate.nav = Direction::right;
            for (int i = 0; i < 3; ++i)
                step_frame(navigate);
            for (int i = 0; i < 60; ++i)
                step_frame(idle);
            expect(model.selected_app() == 199 && model.backend().apps[199].id == 200,
                   "the last app beyond the former 64-entry limit can be selected");
            render("last-app");
            // Back to the top, slowly enough for each row's posters to arrive:
            // the launcher keeps a bounded number of them as textures.
            navigate.nav = Direction::up;
            for (int row = 0; row < 28; ++row)
            {
                step_frame(navigate);
                for (int i = 0; i < 20; ++i)
                    step_frame(idle);
            }
            // A poster that arrived on the last frame pushed one out in that frame's
            // update; the frame after frees it.
            for (std::uint32_t texture : view.take_released_textures())
            {
                glDeleteTextures(1, &texture);
                --posters_live;
            }
            expect(posters_made > 70 && posters_live <= 70,
                   "a large library keeps at most seventy posters as textures");
            std::printf("posters: %d made, %d kept\n", posters_made, posters_live);
        }
        model.Shutdown();
        return started;
    };

    // ---- Step 06: PC-screen Wake PC matrix and deterministic fake scenarios ----
    {
        const std::uint8_t test_mac[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
        const auto save_wake_host = [&](bool mac_valid)
        {
            fake::erase_saved_file();
            moonlight_config_t config{};
            moonlight_config_defaults(&config);
            config.host_count = 1;
            config.selected_host = 0;
            std::snprintf(config.hosts[0].address, sizeof(config.hosts[0].address), "%s",
                          "192.168.4.20");
            std::snprintf(config.hosts[0].name, sizeof(config.hosts[0].name), "%s", "Gaming-PC");
            config.hosts[0].http_port = 47989;
            config.hosts[0].manual = 1;
            if (mac_valid)
                std::memcpy(config.hosts[0].mac, test_mac, sizeof(test_mac));
            expect(moonlight_config_save(&config), "a Step 06 wake-test config saves");
        };
        const auto prepare_wake_world = [&](bool online, bool mac_valid)
        {
            fake::Pc pc;
            pc.address = "192.168.4.20";
            pc.name = "Gaming-PC";
            pc.paired = true;
            pc.discoverable = false;
            fake::world() = {pc};
            fake::set_pc_online(0, online);
            fake::set_pc_mac(0, test_mac, mac_valid);
            fake::reset_wake();
            fake::reset_refresh_calls();
            fake::set_wake_failure(false);
        };

        // Offline and previously learned: Wake PC sends once, repeated confirm is
        // ignored, and the first health poll observes the offline-to-online recovery.
        save_wake_host(true);
        prepare_wake_world(false, true);
        session(
            "step06-wakeable",
            {
                {20, back, Direction::none, nullptr, 0, nullptr, nullptr},
                {210, 0, Direction::none, "wakeable", 0, nullptr,
                 [](launcher::Model &model, launcher::View &view)
                 {
                     expect(model.can_wake_selected(),
                            "an offline PC with a saved MAC is wakeable");
                     expect(view.screen() == 0, "the wakeable PC is shown on the PCs screen");
                 }},
                {20, confirm, Direction::none, nullptr, 0, [] { fake::reset_refresh_calls(); },
                 nullptr},
                {30, 0, Direction::none, "checking", 0, nullptr,
                 [](launcher::Model &model, launcher::View &)
                 {
                     expect(fake::wake_sends() == 1, "one confirm emits exactly one wake packet");
                     expect(fake::wake_last_mac_valid() == 1,
                            "the fake sender receives the saved MAC");
                     expect(model.wake_state() == launcher::WakeState::checking,
                            "a complete send enters Checking");
                     expect(!model.can_wake_selected(), "Checking refuses another wake request");
                 }},
                {20, confirm, Direction::none, nullptr, 0, nullptr,
                 [](launcher::Model &model, launcher::View &)
                 {
                     expect(fake::wake_sends() == 1,
                            "a repeated confirm while Checking emits no second packet");
                     expect(model.wake_state() == launcher::WakeState::checking,
                            "Checking remains distinct from online recovery");
                 }},
                {30, 0, Direction::none, nullptr, 0, nullptr,
                 [](launcher::Model &model, launcher::View &)
                 {
                     expect(fake::wake_sends() == 1,
                            "idle Checking frames do not resend the wake packet");
                     expect(model.wake_state() == launcher::WakeState::checking,
                            "the PC stays in Checking while offline");
                 }},
                {90, 0, Direction::none, "recovered-online", 0,
                 [] { fake::set_pc_online(0, true); },
                 [](launcher::Model &model, launcher::View &)
                 {
                     expect(model.wake_state() == launcher::WakeState::none,
                            "the first online health result clears Checking");
                     expect(model.backend().online != 0,
                            "online recovery is observed separately from packet send");
                     expect(!model.can_wake_selected(), "an online PC no longer offers Wake PC");
                     expect(fake::refresh_calls() > 0,
                            "health polling observed the offline-to-online transition");
                 }},
            },
            "");
        expect(fake::wake_sends() == 1, "the wakeable scenario emits exactly one packet");

        // Offline without a MAC: Try again refreshes and never sends WOL.
        save_wake_host(false);
        prepare_wake_world(false, false);
        session("step06-no-mac",
                {
                    {20, back, Direction::none, nullptr, 0, nullptr, nullptr},
                    {90, 0, Direction::none, "no-mac", 0, nullptr,
                     [](launcher::Model &model, launcher::View &) {
                         expect(!model.can_wake_selected(),
                                "an offline PC without a saved MAC is not wakeable");
                     }},
                    {20, confirm, Direction::none, nullptr, 0, [] { fake::reset_refresh_calls(); },
                     nullptr},
                    {60, 0, Direction::none, nullptr, 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(fake::wake_sends() == 0, "a no-MAC PC never emits a wake packet");
                         expect(fake::refresh_calls() > 0,
                                "a no-MAC PC uses the existing Try again refresh");
                         expect(!model.can_wake_selected(),
                                "the no-MAC PC stays non-wakeable after refresh");
                     }},
                },
                "");
        expect(fake::wake_sends() == 0, "the no-MAC scenario emits no wake packet");

        // Online and paired: the primary button opens Games and never sends WOL.
        save_wake_host(true);
        prepare_wake_world(true, true);
        session("step06-online",
                {
                    {20, back, Direction::none, nullptr, 0, nullptr, nullptr},
                    {90, 0, Direction::none, "online-paired", 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(model.backend().online != 0,
                                "the online scenario answers as online");
                         expect(!model.can_wake_selected(), "an online PC never offers Wake PC");
                     }},
                    {20, confirm, Direction::none, nullptr, 0, nullptr,
                     [](launcher::Model &, launcher::View &view)
                     {
                         expect(fake::wake_sends() == 0, "an online PC never emits a wake packet");
                         expect(view.screen() == 1, "the online paired primary action opens Games");
                     }},
                },
                "");
        expect(fake::wake_sends() == 0, "the online scenario emits no wake packet");

        // Send failure: one attempt, immediate clear, retry remains available,
        // and the accurate failure toast is captured.
        save_wake_host(true);
        prepare_wake_world(false, true);
        fake::set_wake_failure(true);
        session(
            "step06-send-failure",
            {
                {20, back, Direction::none, nullptr, 0, nullptr, nullptr},
                {210, 0, Direction::none, "send-failure-ready", 0, nullptr,
                 [](launcher::Model &model, launcher::View &)
                 { expect(model.can_wake_selected(), "the failure scenario starts wakeable"); }},
                {20, confirm, Direction::none, nullptr, 0, nullptr, nullptr},
                {60, 0, Direction::none, "send-failure", 0, nullptr,
                 [](launcher::Model &model, launcher::View &)
                 {
                     expect(fake::wake_sends() == 1,
                            "a failed send attempts exactly one wake packet");
                     expect(model.wake_state() == launcher::WakeState::none,
                            "send failure clears the wake window immediately");
                     expect(model.can_wake_selected(), "send failure permits another wake attempt");
                 }},
            },
            "");
        expect(fake::wake_sends() == 1, "the failure scenario emits exactly one packet");
        fake::set_wake_failure(false);

        // ---- "Sleep" on the PCs page (issue #230) ----
        const auto sleep_world = [&](auto change)
        {
            save_wake_host(true);
            prepare_wake_world(true, true);
            fake::world()[0].apps = {{7, "Hades II"}};
            fake::world()[0].sleep_known = true;
            change(fake::world()[0]);
        };
        // From the PC in the list to its last action, then Cross.
        const auto open_sleep = [&](std::vector<Step> rest)
        {
            std::vector<Step> script{{20, back, Direction::none, nullptr, 0, nullptr, nullptr},
                                     {60, 0, Direction::none, nullptr, 0, nullptr, nullptr}};
            for (int i = 0; i < 6; ++i)
                script.push_back({8, 0, Direction::right, nullptr, 0, nullptr, nullptr});
            script.push_back({12, confirm, Direction::none, nullptr, 0, nullptr, nullptr});
            script.insert(script.end(), rest.begin(), rest.end());
            return script;
        };
        const auto asks = [](const char *title)
        {
            return [title](launcher::Model &, launcher::View &view)
            { expect(view.dialog_title() == title, title); };
        };

        // The question starts on Cancel; one confirmation is one request; the PC is shown
        // going to sleep, never reconnecting, and then offline with Wake PC.
        sleep_world([](fake::Pc &) {});
        session("sleep",
                open_sleep({
                    {30, confirm, Direction::none, "question", 0, nullptr,
                     [](launcher::Model &model, launcher::View &view)
                     {
                         expect(view.dialog_title().empty() && fake::sleep_requests() == 0 &&
                                    model.sleep_state() == launcher::SleepState::none,
                                "the sleep question starts on Cancel");
                     }},
                    {20, confirm, Direction::none, nullptr, 0, nullptr,
                     asks("Put Gaming-PC to sleep?")},
                    {12, 0, Direction::right, nullptr, 0, nullptr, nullptr},
                    {12, confirm, Direction::none, nullptr, 0, nullptr, nullptr},
                    {20, confirm, Direction::none, "going", 0, nullptr,
                     [](launcher::Model &model, launcher::View &view)
                     {
                         expect(model.sleep_state() == launcher::SleepState::checking,
                                "an accepted request is watched");
                         expect(!model.can_sleep_selected() && view.dialog_title().empty(),
                                "a PC going to sleep is not asked again");
                         expect(!model.RequestStream(), "no stream starts on a PC going to sleep");
                     }},
                    {75, 0, Direction::none, "still-going", 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(model.reconnecting() &&
                                    model.sleep_state() == launcher::SleepState::checking,
                                "a missed answer still shows Going to sleep");
                     }},
                    {180, 0, Direction::none, "asleep", 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(model.sleep_state() == launcher::SleepState::none &&
                                    !model.host_status(0).online && model.can_wake_selected(),
                                "a sleeping PC is offline and can be woken");
                     }},
                }),
                "");
        expect(fake::sleep_requests() == 1, "one confirmation sends one sleep request");

        // A running game is named, and quit only when the player chooses it.
        sleep_world([](fake::Pc &pc) { pc.current_app = 7; });
        session("sleep-game",
                open_sleep({
                    {30, 0, Direction::right, "question", 0, nullptr, nullptr},
                    {12, confirm, Direction::none, nullptr, 0, nullptr, nullptr},
                    {40, 0, Direction::none, nullptr, 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(fake::world()[0].current_app == 0 && !fake::world()[0].online &&
                                    model.sleep_state() == launcher::SleepState::checking,
                                "Quit game and sleep quits the game the player was asked about");
                     }},
                }),
                "");

        // Another game started while the question was on screen: nothing is quit.
        sleep_world([](fake::Pc &pc) { pc.current_app = 7; });
        session("sleep-other-game",
                open_sleep({
                    {30, 0, Direction::right, nullptr, 0, nullptr, nullptr},
                    {1, confirm, Direction::none, nullptr, 0,
                     [] { fake::world()[0].current_app = 9; }, nullptr},
                    {40, 0, Direction::none, "in-use", 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(fake::world()[0].current_app == 9 && fake::world()[0].online &&
                                    model.sleep_state() == launcher::SleepState::none,
                                "a game the player was not asked about is not quit");
                     }},
                }),
                "");

        // Accepted, but awake 30 seconds later.
        sleep_world([](fake::Pc &pc) { pc.stays_awake = true; });
        session("sleep-stays-awake",
                open_sleep({
                    {30, 0, Direction::right, nullptr, 0, nullptr, nullptr},
                    {12, confirm, Direction::none, nullptr, 0, nullptr, nullptr},
                    {1650, 0, Direction::none, nullptr, 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(model.sleep_state() == launcher::SleepState::checking,
                                "the PC has thirty seconds to go to sleep");
                     }},
                    {240, 0, Direction::none, "still-awake", 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(model.sleep_state() == launcher::SleepState::none &&
                                    model.backend().online && model.can_sleep_selected(),
                                "a PC that stays awake can be asked again");
                     }},
                }),
                "");
        expect(fake::sleep_requests() == 1, "the launcher never repeats a sleep request");

        // Refused when asked, not allowed, not able to, and a host without the request.
        sleep_world([](fake::Pc &pc) { pc.sleep_answer = HOST_SLEEP_NOT_ALLOWED; });
        session("sleep-refused",
                open_sleep({
                    {30, 0, Direction::right, nullptr, 0, nullptr, nullptr},
                    {12, confirm, Direction::none, nullptr, 0, nullptr, nullptr},
                    {40, 0, Direction::none, "notice", 0, nullptr,
                     [](launcher::Model &model, launcher::View &)
                     {
                         expect(model.sleep_state() == launcher::SleepState::none &&
                                    model.host_status(0).online,
                                "a refused request leaves the PC as it was");
                     }},
                }),
                "");
        sleep_world([](fake::Pc &pc) { pc.sleep_allowed = false; });
        session("sleep-not-allowed",
                open_sleep({{30, 0, Direction::none, "explained", 0, nullptr,
                             asks(i18n::tr("This PS5 may not put the PC to sleep"))}}),
                "");
        sleep_world([](fake::Pc &pc) { pc.sleep_supported = false; });
        session("sleep-not-supported",
                open_sleep({{30, 0, Direction::none, nullptr, 0, nullptr,
                             asks(i18n::tr("This PC cannot sleep"))}}),
                "");
        fake::reset_wake();
        sleep_world([](fake::Pc &pc) { pc.sleep_known = false; });
        session("sleep-sunshine",
                {{20, back, Direction::none, nullptr, 0, nullptr, nullptr},
                 {60, 0, Direction::none, nullptr, 0, nullptr,
                  [](launcher::Model &model, launcher::View &)
                  {
                      expect(model.backend().online && !model.can_sleep_selected() &&
                                 !model.host_status(0).sleep_request,
                             "Sunshine and Apollo get no Sleep action");
                      model.SleepSelectedHost(0);
                      expect(model.sleep_state() == launcher::SleepState::none,
                             "a host without the request is never asked");
                  }}},
                "");
        expect(fake::sleep_requests() == 0, "refusals known beforehand send nothing");

        fake::erase_saved_file();
        fake::world() = initial_world;
    }

    const Step up{8, 0, Direction::up}, down{8, 0, Direction::down};
    const Step left{8, 0, Direction::left}, right{8, 0, Direction::right};
    const Step enter{12, confirm}, leave{12, back}, settings{30, options};
    const auto picture = [](const char *name) { return Step{30, 0, Direction::none, name}; };

    // No PCs yet. Check that the keyboard stays open for empty and blank names,
    // then fill it with the widest possible name for the layout checks.
    fake::world().clear();
    fake::erase_saved_file();
    {
        std::vector<Step> script = {
            settings,
            right,
            right,
            down,
            down,
            enter,
            down,
            enter,
            {30, square, Direction::none, "keyboard"},
            {220, 0, Direction::none, nullptr, square}, // hold to clear
            {5, options},
            {5, previous}, // L1 inserts a space while the keyboard is open
            {5, options},
            {30, square, Direction::none, "blank"},
            {5, 0, Direction::up}, // G to T, then left to W
            {5, 0, Direction::left},
            {5, 0, Direction::left},
            {5, 0, Direction::left},
            {5, triangle},
            {5, triangle}, // lock Shift
        };
        for (int i = 0; i < CONSOLE_NAME_MAX_LENGTH; ++i)
            script.push_back({1, confirm});
        script.push_back({5, confirm}); // one beyond the limit
        script.push_back({30, options, Direction::none, "full", 0, nullptr,
                          [](launcher::Model &model, launcher::View &)
                          {
                              expect(model.config().host_count == 0 &&
                                         model.console_name() ==
                                             std::string(CONSOLE_NAME_MAX_LENGTH, 'W'),
                                     "a full console name can be saved before adding a PC");
                          }});
        script.push_back({30, next, Direction::none, "settings"});
        script.push_back({30, 0, Direction::none, "about"});
        session("console-name", script, "");
    }
    fake::world() = initial_world;

    if (std::getenv("PROSPEROLIGHT_LAYOUT_CHECK"))
    {
        fake::erase_saved_file();
        session("layout-discovery", {{90, 0}}, "");
        static std::set<std::string> violations;
        static std::string locale;
        hui::gfx::DrawList::text_audit = [](std::string_view value, const hui::gfx::Rect &bounds,
                                            const hui::gfx::Rect &clip, bool readable)
        {
            if (value.ends_with("...") || value.ends_with("\xE2\x80\xA6"))
                violations.insert(locale + " | truncated: " + std::string(value));
            if (readable || bounds.y + bounds.h <= clip.y || bounds.y >= clip.y + clip.h)
                return;
            if (bounds.x < clip.x - 2.0f || bounds.x + bounds.w > clip.x + clip.w + 2.0f)
            {
                char geometry[128];
                std::snprintf(geometry, sizeof(geometry), " | x=%.1f width=%.1f lane=%.1f..%.1f",
                              bounds.x, bounds.w, clip.x, clip.x + clip.w);
                violations.insert(locale + " | " + std::string(value) + geometry);
            }
        };
        for (unsigned lang = 0; lang < std::size(i18n::languages); ++lang)
        {
            locale = i18n::languages[lang].code;
            expect(i18n::select(static_cast<int>(lang) + 1), "layout locale selection");
            moonlight_config_t layout{};
            expect(moonlight_config_load(&layout) && layout.host_count, "layout has a PC");
            layout.stream_fps = 60;
#if PROSPEROLIGHT_UPSCALE
            {
                auto video = layout;
                auto &pc = video.hosts[video.selected_host];
                auto saved = prosperolight::host_preferences(&pc);
                auto hold = saved;
                hold.frame_generation = 1;
                hold.match_ps5_display = false;
                video.output_resolution = MOONLIGHT_OUTPUT_RESOLUTION_2160P;
                video.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_1080P;
                video.hdr_enabled = MOONLIGHT_HDR_OFF;
                video.chroma_sampling = MOONLIGHT_CHROMA_420;
                video.vsync_enabled = 1;
                expect(prosperolight::host_preferences_save(pc, hold) &&
                           moonlight::save_presentation_mode(1) && prosperolight::hdr::save({}) &&
                           prosperolight::upscaling::save({UpscaleProfile::Luma, 100, true, true}),
                       "layout upscaling profile");
                session(("layout-upscale-" + locale).c_str(),
                        {settings, right, right, enter, down, down, down, down, down, down,
                         picture("row-filter"), down, picture("row-sharpness"), down,
                         picture("row-deband"), down, picture("row-preview"), leave, leave},
                        "", &video);
                expect(prosperolight::host_preferences_save(pc, saved) &&
                           prosperolight::upscaling::save({}),
                       "restore layout profile");
            }
#endif
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            layout.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
            layout.hdr_enabled = MOONLIGHT_HDR_ON;
#endif
            auto layout_preferences = prosperolight::client_preferences();
            layout_preferences.custom_fps = true;
            expect(prosperolight::client_preferences_save(layout_preferences),
                   "layout Custom selection");
            expect(moonlight::save_presentation_mode(2), "layout Paced+VRR selection");
            auto host = prosperolight::host_preferences(&layout.hosts[layout.selected_host]);
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            host.frame_generation = 7; // Also audit the blocked-mode notice on Games.
#endif
            host.extensions = true;
            host.match_ps5_display = false;
            host.commands = true;
            host.idle_timeout = 5;
            expect(prosperolight::host_preferences_save(layout.hosts[layout.selected_host], host),
                   "layout Vibepollo selection");

            std::vector<Step> script = {settings, picture("settings")};
            // Walk each row with all conditional controls revealed. These captures
            // audit the draw list even when no PNG is needed.
            const auto visit = [&](int rows, bool reset = false)
            {
                script.push_back(enter);
                for (int row = 0; row < rows; ++row)
                {
                    if (row)
                        script.push_back(down);
                    script.push_back({15, 0, Direction::none, "row-detail"});
                }
                if (reset)
                    script.insert(script.end(), {enter, picture("row-reset"), leave});
                script.push_back(leave);
            };
            visit(8); // Stream, with custom FPS
            script.push_back(right);
            visit(11); // Video, with VRR and frame generation
            script.push_back(right);
            visit(5, true); // Picture
            script.push_back(down);
            // Enabling PC commands adds two rows before Reset PC settings.
            visit(19, true);
            // Reopen at Reset, audit the separate command reset, then enable matching.
            script.insert(script.end(),
                          {enter, up, enter, picture("row-command-reset"), leave, up, up, up, up,
                           up, up, enter, down, picture("row-matched"), leave});
            script.push_back(left);
            visit(2); // Controller
            script.push_back(left);
            visit(4); // Audio, including microphone passthrough and volume
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
            script.push_back(down);
            visit(MOONLIGHT_DECODER_CORES_SELECTABLE ? 4 : 3);
            script.push_back(right);
#else
            script.insert(script.end(), {right, down});
#endif
            visit(4); // Diagnostics
            script.insert(script.end(), {right, enter, picture("general"), enter,
                                         picture("languages"), leave, down, picture("row-detail"),
                                         enter, picture("console-name"), leave, leave});
            session(("layout-" + locale).c_str(), script, "", &layout);
            {
                // The rows only PyroWave has, with every preset.
                moonlight_config_t pyrowave = layout;
                pyrowave.video_codec = MOONLIGHT_VIDEO_CODEC_PYROWAVE;
                pyrowave.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_2160P;
                std::vector<Step> rows{settings, enter, down, down, down, down};
                rows.push_back(picture("preset-0"));
                for (const char *name : {"preset-1", "preset-2", "preset-3"})
                    rows.insert(rows.end(), {right, picture(name)});
                rows.insert(rows.end(), {down, picture("locked"), up, right});
                session(("layout-pyrowave-" + locale).c_str(), rows, "", &pyrowave);
                expect(prosperolight::client_preferences().bitrate_preset ==
                           moonlight::bitrate_preset::Custom,
                       "the layout check returns to Custom");
                expect(moonlight_config_save(&layout), "layout settings again");
            }
            const auto audited =
                prosperolight::host_preferences(&layout.hosts[layout.selected_host]);
            expect(audited.commands && audited.extensions && audited.match_ps5_display,
                   "layout reached display matching without changing commands or extensions");
            layout_preferences.custom_fps = false;
            expect(prosperolight::client_preferences_save(layout_preferences),
                   "layout preset selection");
            // General opens the language grid one level deeper for a signed-in user.
            profiles::session.root = preferences;
            profiles::session.folder = preferences;
            profiles::session.id = "1";
            profiles::session.name = "Player One";
            profiles::session.requested = true;
            profiles::session.selected = true;
            std::remove((preferences + "/copy-from").c_str());
            session(("layout-profile-" + locale).c_str(),
                    {settings,
                     right,
                     right,
                     down,
                     down,
                     enter,
                     picture("general"),
                     enter,
                     picture("profile-language"),
                     leave,
                     down,
                     picture("row-console-name"),
                     down,
                     picture("row-profiles"),
                     down,
                     picture("row-identity"),
                     down,
                     enter,
                     picture("copy-from"),
                     leave,
                     enter,
                     down,
                     enter,
                     leave,
                     leave},
                    "");
            expect(profiles::detail::read(preferences + "/copy-from") == "shared",
                   "profile picker queues a copy of shared settings");
            profiles::session = {};
            {
                // One game's settings, with every row shown and the longest help texts.
                std::vector<Step> page{{30, next},       {60, 0}, {20, triangle},     down, down,
                                       picture("menu"),  enter,   picture("default"), down, left,
                                       picture("custom")};
                for (int i = 0; i < 9; ++i)
                    page.insert(page.end(), {down, picture("row-game")});
                page.insert(page.end(), {up, picture("gyro"), down, enter, picture("reset"), right,
                                         enter, leave});
                session(("layout-game-settings-" + locale).c_str(), page, "");
            }
            session(("layout-pcs-" + locale).c_str(),
                    {{90, 0, Direction::none, "pcs"},
                     {20, 0, Direction::right},
                     {20, confirm, Direction::none, "actions"},
                     {20, back},
                     {20, 0, Direction::right},
                     {20, confirm, Direction::none, "dialog"},
                     {20, back},
                     {20, 0, Direction::right},
                     {20, 0, Direction::right},
                     {20, confirm},
                     {80, 0, Direction::none, "check"},
                     {20, back}},
                    "");
            for (const auto reason :
                 {moonlight::BitrateReason::Network, moonlight::BitrateReason::Decoder,
                  moonlight::BitrateReason::Headroom})
                session(("layout-bitrate-" + locale).c_str(),
                        {{60, 0},
                         {1, 0, Direction::none, nullptr, 0, nullptr,
                          [reason](launcher::Model &model, launcher::View &view)
                          {
                              // The decoder's dialog with its longest text.
                              auto offered = suggestion_for(model, reason);
                              offered.single_slice = reason == moonlight::BitrateReason::Decoder;
                              view.suggest_bitrate(offered);
                          }},
                         {60, 0, Direction::none, moonlight::bitrate_reason_name(reason)},
                         {20, back}},
                        "");
            session(("layout-pairing-" + locale).c_str(),
                    {{60, 0, Direction::down}, // Office-PC is not paired
                     {60, confirm},
                     {45, 0, Direction::none, "pin", 0, nullptr,
                      [](launcher::Model &model, launcher::View &)
                      {
                          expect(model.pairing_pin()[0], "the layout capture shows a pairing PIN");
                          fake::finish_pairing(false);
                      }},
                     {20, 0, Direction::up}}, // back to Gaming-PC for the next language
                    "");
            fake::world()[1].one_time_pin = true;
            session(("layout-one-time-pin-" + locale).c_str(),
                    {{60, 0, Direction::down},
                     {60, 0, Direction::right},
                     {20, 0, Direction::right},
                     {20, 0, Direction::right, "offer"},
                     {20, confirm},
                     {20, options, Direction::none, "pin"},
                     {20, 0, Direction::none, "pin-error"},
                     {5, confirm},
                     {5, confirm},
                     {5, confirm},
                     {5, confirm},
                     {5, options},
                     {20, options, Direction::none, "passphrase"},
                     {20, 0, Direction::none, "passphrase-error"},
                     {5, confirm},
                     {5, confirm},
                     {5, confirm},
                     {5, confirm},
                     {5, options},
                     {40, 0, Direction::none, "checking", 0, nullptr,
                      [](launcher::Model &model, launcher::View &)
                      {
                          expect(model.pairing_with_one_time_pin() && model.pairing(),
                                 "the layout capture reaches the one-time PIN check");
                          fake::finish_pairing(false);
                          model.ShowNotice(
                              launcher::NoticeKind::error, i18n::tr("Pairing failed"),
                              i18n::tr("No one-time PIN is ready. Create one in Apollo first."));
                      }},
                     {40, 0, Direction::none, "failed"},
                     {20, 0, Direction::left},
                     {20, 0, Direction::left},
                     {20, 0, Direction::left},
                     {20, 0, Direction::up}},
                    "");
            fake::world()[1].one_time_pin = false;
            session(("layout-error-" + locale).c_str(), {{80, 0, Direction::none, "error"}},
                    i18n::tr("Could not connect to Sunshine"));
            session(("layout-about-" + locale).c_str(),
                    {{30, previous}, {60, 0, Direction::none, "page"}}, "");
        }
        hui::gfx::DrawList::text_audit = nullptr;
        for (const auto &violation : violations)
            std::fprintf(stderr, "TEXT_OVERFLOW: %s\n", violation.c_str());
        (void)i18n::select(0);
        expect(violations.empty(), "all locales fit screen/clips or use readable scrolling");
        glDeleteTextures(1, &app_icon);
        return failures ? 1 : 0;
    }

    // The only action on an empty PC page must return to the PC list.
    fake::erase_saved_file();
    fake::world().clear();
    session("no-pc-settings",
            {settings,
             down,
             right,
             right,
             enter,
             {30, confirm, Direction::none, "empty", 0, nullptr,
              [](launcher::Model &model, launcher::View &view)
              {
                  expect(!model.selected_host() && view.screen() == 0,
                         "PC settings with no selection offers a route to PCs");
              }}},
            "");
    fake::world() = initial_world;

    // Edit the prefilled name, retry a failed save without losing the text,
    // and cancel a second edit. The next session will pair with this name.
    {
        static const std::string config_path = storage::paths().config;
        session("console-name-edit",
                {settings,
                 right,
                 right,
                 down,
                 down,
                 enter,
                 down,
                 enter,
                 {15, square},
                 {220, 0, Direction::none, nullptr, square},
                 {5, triangle},
                 {5, confirm}, // G
                 {5, confirm}, // g
                 {5, previous},
                 {5, 0, Direction::up},
                 {5, 0, Direction::up},
                 {5, confirm}, // 5
                 {0, options, Direction::none, nullptr, 0,
                  []
                  {
                      std::snprintf(storage::g_paths.config, sizeof(storage::g_paths.config),
                                    "%s/missing/config.bin", config_path.c_str());
                  },
                  [](launcher::Model &model, launcher::View &)
                  {
                      std::snprintf(storage::g_paths.config, sizeof(storage::g_paths.config), "%s",
                                    config_path.c_str());
                      expect(model.console_name() == std::string(CONSOLE_NAME_MAX_LENGTH, 'W'),
                             "a failed save keeps the previous console name");
                  }},
                 {30, options, Direction::none, "failed-save"},
                 {15, confirm},
                 {15, square},
                 {10, back},
                 {30, next, Direction::none, "saved"},
                 {30, 0, Direction::none, "about", 0, nullptr,
                  [](launcher::Model &model, launcher::View &view)
                  {
                      expect(view.screen() == 3 && std::strcmp(model.console_name(), "Gg 5") == 0,
                             "retry saves the name and cancelling the next edit preserves it");
                  }}},
                "");
    }

    // ---- first start: nothing saved, the network is searched ----
    fake::erase_saved_file();
    session("first",
            {
                {2, 0, Direction::none, "searching"},
                {90, 0, Direction::none, "found"},
            },
            "");
    {
        moonlight_config_t saved;
        expect(moonlight_config_load(&saved) && saved.host_count == 2,
               "the two PCs that answer the search are saved");
    }

    // ---- the PCs screen with three saved PCs ----
    {
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        (void)moonlight_config_upsert_host(&saved, "192.168.4.44", 0, "Living-Room", "", nullptr,
                                           true);
        saved.selected_host = 0;
        saved.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_2160P;
        saved.stream_fps = MOONLIGHT_STREAM_FPS_120;
        saved.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
        saved.hdr_enabled = 1;
        saved.bitrate_mbps = 80;
        saved.display_area = MOONLIGHT_DISPLAY_AREA_FULL;
        (void)moonlight_config_save(&saved);
    }
    session("pcs",
            {
                {90, 0, Direction::right, "list"},
                {20, 0, Direction::right},
                {20, confirm, Direction::none, "actions"},
                {60, back, Direction::none, "port"},
                {20, 0, Direction::right},
                {20, confirm},
                {50, 0, Direction::none, "unpair-dialog"},
                {10, back},
                {20, 0, Direction::right},
                {20, 0, Direction::right},
                {20, 0, Direction::right},
                {20, confirm},
                {40, 0, Direction::none, "remove-hold", confirm},
                {20, 0, Direction::left},
                {20, 0, Direction::left},
                {20, 0, Direction::left},
                {20, 0, Direction::left},
                {20, 0, Direction::left},
                {20, 0, Direction::left},
                {20, 0, Direction::down},
                {40, 0, Direction::none, "not-paired"},
                {10, confirm},
                {60, 0, Direction::none, "pairing"},
                {10, 0, Direction::none, nullptr, 0, [] { fake::finish_pairing(true); }},
                {60, 0, Direction::none, "paired"},
                {10, 0, Direction::down},
                {60, 0, Direction::none, "offline"},
                {10, 0, Direction::down},
                {20, confirm, Direction::none, "add-row"},
                {60, 0, Direction::none, "add-prompt"},
                {15, 0, Direction::left},
                {15, 0, Direction::left},
                {15, 0, Direction::down},
                {15, 0, Direction::down},
                {15, confirm},
                {15, confirm},
                {30, back, Direction::none, "add-ipv6"},
            },
            "");
    {
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        expect(saved.host_count == 3, "three PCs stay saved");
        expect(fake::world()[1].paired, "the PIN pairs Office-PC");
        expect(fake::world()[1].paired_console_name == "Gg 5",
               "pairing after a restart sends the saved console name");
    }

    // ---- the connection check: every verdict, and nothing starts or stops on the PC ----
    {
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        saved.selected_host = 0;
        (void)moonlight_config_save(&saved);
        const int running = fake::world()[0].current_app;
        const auto check = [&](const char *name, const char *title)
        {
            session("connection-check",
                    {{90, 0},
                     {20, 0, Direction::right},
                     {20, 0, Direction::right},
                     {20, 0, Direction::right},
                     {20, 0, Direction::right},
                     {20, 0, Direction::right},
                     {20, confirm},
                     {80, 0, Direction::none, name, 0, nullptr,
                      [title](launcher::Model &, launcher::View &view)
                      { expect(view.dialog_title() == title, title); }},
                     {30, confirm, Direction::none, nullptr, 0, nullptr,
                      [](launcher::Model &, launcher::View &view)
                      { expect(view.dialog_title().empty(), "Close ends the connection check"); }}},
                    "");
        };
        check("works", "The connection works");
        fake::world()[0].paired = false;
        check("not-paired", "This PC is not paired");
        fake::world()[0].pairing_rejected = true;
        check("rejected", "The PC no longer accepts this pairing");
        fake::world()[0].paired = true;
        fake::world()[0].pairing_rejected = false;
        fake::set_pc_online(0, false);
        check("offline", "The PC is not answering");
        fake::set_pc_online(0, true);
        expect(fake::world()[0].current_app == running, "a connection check leaves the app alone");
    }

    // ---- the network test: it saves nothing by itself, and one PC's PyroWave bitrate at most ----
    {
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        const moonlight_config_host_t host = saved.hosts[0], other = saved.hosts[1];
        const auto bitrates = [](const moonlight_config_host_t &pc)
        { return prosperolight::host_preferences(&pc).bitrate_mbps; };
        const auto before = bitrates(host), others = bitrates(other);
        // From the PC in the list to "Test network", which comes after Check connection.
        const auto test = [&](const char *name, std::vector<Step> rest)
        {
            std::vector<Step> script{{90, 0}};
            for (int i = 0; i < 6; ++i)
                script.push_back({20, 0, Direction::right});
            script.push_back({20, confirm});
            script.insert(script.end(), rest.begin(), rest.end());
            session(name, script, "");
        };
        const auto titled = [](const char *title)
        {
            return [title](launcher::Model &, launcher::View &view)
            { expect(view.dialog_title() == title, title); };
        };
        const auto answer = [&](const char *name, const char *title)
        { return Step{40, 0, Direction::none, name, 0, nullptr, titled(title)}; };
        const auto stage = [](const char *name)
        {
            return Step{30, 0, Direction::none, name, 0, nullptr,
                        [](launcher::Model &, launcher::View &view)
                        {
                            expect(view.dialog_title() == "Testing the network",
                                   "the network test shows its progress");
                            fake::advance_network_test();
                        }};
        };
        const Step trying = stage("trying"), confirming = stage("confirming");
        const Step closed{30, 0, Direction::none, nullptr, 0, nullptr, titled("")};

        fake::Pc &pc = fake::world()[0];
        pc.network_test = false;
        session("network-test-not-offered",
                {{90, 0, Direction::none, nullptr, 0, nullptr,
                  [](launcher::Model &model, launcher::View &)
                  {
                      expect(model.backend().online && !model.can_test_network(),
                             "a PC without the probe has no network test");
                      model.TestNetwork();
                      expect(!model.testing_network(), "and is never asked for one");
                  }}},
                "");
        expect(fake::network_tests() == 0, "no test was run on it");

        pc.network_test = true;
        pc.network_mbps = 630;
        test("network-test", {trying, confirming, answer("result", "630 Mbps is reliable on this network"),
                              {30, back}, closed});
        expect(bitrates(host) == before, "Circle keeps the bitrate");
        test("network-test", {trying, confirming, answer(nullptr, "630 Mbps is reliable on this network"),
                              {12, 0, Direction::left}, {12, confirm}, closed});
        expect(bitrates(host) == before, "Not now keeps the bitrate");
        test("network-test", {trying, confirming, answer(nullptr, "630 Mbps is reliable on this network"),
                              {12, 0, Direction::right}, {12, confirm}, closed});
        auto expected = before;
        expected[MOONLIGHT_VIDEO_CODEC_PYROWAVE] = 630;
        expect(bitrates(host) == expected && bitrates(other) == others,
               "Use for this PC saves its PyroWave bitrate and nothing else");
        test("network-test-same", {trying, confirming, answer("same", "630 Mbps is reliable on this network"),
                                   {12, confirm}, closed});
        expect(bitrates(host) == expected, "the bitrate in use is not asked about");

        // Cancelled on screen, and by leaving the launcher: nothing waits for the test.
        test("network-test-cancel",
             {Step{30, 0, Direction::none, nullptr, 0, nullptr, titled("Testing the network")}, {12, confirm}, {60, 0, Direction::none, "cancelled", 0, nullptr,
                       [](launcher::Model &model, launcher::View &view)
                       {
                           expect(view.dialog_title().empty() && !model.testing_network(),
                                  "Cancel ends the network test");
                       }}});
        test("network-test-leave", {Step{30, 0, Direction::none, nullptr, 0, nullptr, titled("Testing the network")}});

        const auto explains = [&](const char *name, moonlight_network_outcome_t outcome,
                                  const char *title)
        {
            pc.network_answer = outcome;
            test("network-test", {trying, confirming, answer(name, title), {12, confirm}, closed});
        };
        explains("unreliable", MOONLIGHT_NETWORK_UNRELIABLE, "No reliable bitrate was found");
        explains("no-answer", MOONLIGHT_NETWORK_NO_ANSWER, "The network test did not finish");
        explains("blocked", MOONLIGHT_NETWORK_BLOCKED, "The network test did not finish");
        explains("busy", MOONLIGHT_NETWORK_BUSY, "The network test did not finish");
        explains("unsupported", MOONLIGHT_NETWORK_UNSUPPORTED, "The network test did not finish");
        expect(bitrates(host) == expected, "a failed test keeps the bitrate");
        pc.network_answer = MOONLIGHT_NETWORK_DONE;
        auto preferences = prosperolight::host_preferences(&host);

        // Without a bitrate of the PC's own, a preset's is the one in use.
        preferences.bitrate_mbps = {};
        (void)prosperolight::host_preferences_save(host, preferences);
        const auto client_before = prosperolight::client_preferences();
        auto client = client_before;
        client.bitrate_preset = moonlight::bitrate_preset::Balanced;
        expect(prosperolight::client_preferences_save(client), "a preset for the network test");
        moonlight_stream_options_t options = moonlight::saved_stream_options(saved);
        options.video_codec = MOONLIGHT_VIDEO_CODEC_PYROWAVE;
        pc.network_mbps = moonlight::bitrate_preset::mbps(client.bitrate_preset, options);
        expect(pc.network_mbps != saved.bitrate_mbps, "the preset differs from the saved bitrate");
        char reliable[64];
        std::snprintf(reliable, sizeof(reliable), "%u Mbps is reliable on this network",
                      pc.network_mbps);
        test("network-test-preset", {trying, confirming, answer("result", reliable),
                                     {12, 0, Direction::right}, {12, confirm}, closed});
        expect(bitrates(host) == preferences.bitrate_mbps,
               "a preset's own bitrate is not offered as a new one");
        (void)prosperolight::client_preferences_save(client_before);

        pc.network_test = false;
        preferences.bitrate_mbps = before;
        (void)prosperolight::host_preferences_save(host, preferences);
    }

    // ---- the bitrate a stream suggests: only "Use for this PC" changes anything ----
    {
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        const moonlight_config_host_t host = saved.hosts[0];
        const auto before = prosperolight::host_preferences(&host).bitrate_mbps;
        const auto offer = [&](moonlight::BitrateReason reason, const Step &answer)
        {
            session("bitrate-suggestion",
                    {{60, 0},
                     {1, 0, Direction::none, nullptr, 0, nullptr,
                      [reason](launcher::Model &model, launcher::View &view)
                      { view.suggest_bitrate(suggestion_for(model, reason)); }},
                     {60, 0, Direction::none, moonlight::bitrate_reason_name(reason), 0, nullptr,
                      [](launcher::Model &, launcher::View &view)
                      { expect(!view.dialog_title().empty(), "a suggestion is asked about"); }},
                     answer,
                     {30, confirm},
                     {60, 0, Direction::none, nullptr, 0, nullptr,
                      [](launcher::Model &, launcher::View &view) {
                          expect(view.dialog_title().empty(), "a suggestion is asked about once");
                      }}},
                    "");
        };
        // One slice per frame is explained even when no bitrate is suggested, once.
        session("single-slice",
                {{60, 0},
                 {1, 0, Direction::none, nullptr, 0, nullptr,
                  [](launcher::Model &model, launcher::View &view)
                  {
                      auto offered = suggestion_for(model, moonlight::BitrateReason::TooShort);
                      offered.suggestion.suggested_mbps = 0;
                      offered.single_slice = true;
                      view.suggest_bitrate(offered);
                  }},
                 {60, 0, Direction::none, "warning", 0, nullptr,
                  [](launcher::Model &, launcher::View &view)
                  { expect(!view.dialog_title().empty(), "single-slice frames are explained"); }},
                 {30, confirm},
                 {60, 0, Direction::none, nullptr, 0, nullptr,
                  [](launcher::Model &, launcher::View &view)
                  { expect(view.dialog_title().empty(), "the explanation is shown once"); }}},
                "");
        // Settings -> Stream quality -> Bitrate suggestions off: no question, and the slow
        // stream is still explained.
        std::vector<Step> toggle = {settings, enter};
        toggle.insert(toggle.end(), 6, down); // the last row
        toggle.insert(toggle.end(), {picture("switch"), enter});
        session("bitrate-suggestions-off", toggle, "");
        expect(!prosperolight::client_preferences().bitrate_suggestions,
               "Stream quality turns bitrate suggestions off");
        for (const bool slow : {false, true})
            session("bitrate-suggestions-off",
                    {{60, 0},
                     {1, 0, Direction::none, nullptr, 0, nullptr,
                      [slow](launcher::Model &model, launcher::View &view)
                      {
                          auto offered = suggestion_for(model, moonlight::BitrateReason::Decoder);
                          offered.single_slice = slow;
                          view.suggest_bitrate(offered);
                      }},
                     {60, 0, Direction::none, slow ? "warning" : "nothing", 0, nullptr,
                      [slow](launcher::Model &, launcher::View &view)
                      {
                          expect(view.dialog_title().empty() != slow,
                                 "with suggestions off only a slow stream is explained");
                      }},
                     {30, confirm}},
                    "");
        session("bitrate-suggestions-on", toggle, "");
        expect(prosperolight::client_preferences().bitrate_suggestions,
               "Stream quality turns bitrate suggestions on again");
        offer(moonlight::BitrateReason::Decoder, {10, 0});
        expect(prosperolight::host_preferences(&host).bitrate_mbps == before,
               "Not now changes nothing");
        offer(moonlight::BitrateReason::Network, {10, 0, Direction::right});
        auto expected = before;
        expected[MOONLIGHT_VIDEO_CODEC_HEVC] = 60;
        expect(prosperolight::host_preferences(&host).bitrate_mbps == expected,
               "Use for this PC changes the streamed codec only");
        expect(prosperolight::host_preferences(&saved.hosts[1]).bitrate_mbps ==
                   std::array<unsigned, 3>{},
               "a suggestion leaves other PCs alone");
        moonlight_config_t after;
        (void)moonlight_config_load(&after);
        expect(after.bitrate_mbps == saved.bitrate_mbps, "a suggestion keeps the global bitrate");
        session("bitrate-effective",
                {{60, 0, Direction::none, nullptr, 0, nullptr,
                  [](launcher::Model &model, launcher::View &)
                  {
                      moonlight_stream_options_t options{};
                      std::string error;
                      auto &config = model.settings();
                      config.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
                      expect(model.ResolveStreamOptions(options, error) &&
                                 options.bitrate_kbps == 60000,
                             "a stream uses this PC's bitrate for its codec");
                      config.video_codec = MOONLIGHT_VIDEO_CODEC_H264;
                      config.hdr_enabled = 0;
                      expect(model.ResolveStreamOptions(options, error) &&
                                 options.bitrate_kbps == config.bitrate_mbps * 1000u,
                             "another codec uses the global bitrate");
                  }}},
                "");
        (void)moonlight_config_save(&after);
        auto restored = prosperolight::host_preferences(&host);
        restored.bitrate_mbps = {};
        expect(prosperolight::host_preferences_save(host, restored), "forget the suggestion");
    }

    // ---- a one-time PIN created on an Apollo PC ----
    {
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        saved.selected_host = 1;
        (void)moonlight_config_save(&saved);
        fake::Pc &office_pc = fake::world()[1];
        const fake::Pc before = office_pc;
        office_pc.paired = false;
        const std::vector<Step> to_pair_button = {
            {90, 0, Direction::right}, {20, 0, Direction::right}, {20, 0, Direction::right}};
        const auto with = [&](std::vector<Step> steps)
        {
            steps.insert(steps.begin(), to_pair_button.begin(), to_pair_button.end());
            return steps;
        };
        // Sunshine: the same button shows a PIN on the TV, as Pair this PC does.
        session("one-time-pin-sunshine",
                with({{20, confirm},
                      {30, 0, Direction::none, nullptr, 0, nullptr,
                       [](launcher::Model &model, launcher::View &)
                       {
                           expect(model.pairing() && !model.pairing_with_one_time_pin() &&
                                      model.pairing_pin()[0],
                                  "a PC without one-time PINs pairs with a PIN on the TV");
                           fake::finish_pairing(false);
                       }},
                      {20, 0}}),
                "");
        expect(fake::world()[1].sent_one_time_pin.empty(), "Sunshine gets no one-time PIN");

        fake::world()[1].one_time_pin = true;
        session("one-time-pin",
                with({{30, 0, Direction::none, "offer"},
                      {5, confirm},
                      {20, confirm}, // 9
                      {10, options}, // too short: the prompt stays
                      {30, 0, Direction::none, "short-pin"},
                      {5, confirm},
                      {5, confirm},
                      {5, confirm},
                      {30, 0, Direction::none, "pin"},
                      {5, options},
                      {30, confirm},
                      {10, options}, // one character
                      {30, 0, Direction::none, "short-passphrase", 0, nullptr,
                       [](launcher::Model &model, launcher::View &)
                       { expect(!model.pairing(), "a short passphrase is not sent"); }},
                      {5, confirm},
                      {5, confirm},
                      {5, confirm},
                      {30, 0, Direction::none, "passphrase"},
                      {5, options},
                      {45, 0, Direction::none, "checking", 0, nullptr,
                       [](launcher::Model &model, launcher::View &)
                       {
                           expect(model.pairing() && model.pairing_with_one_time_pin() &&
                                      !model.pairing_pin()[0],
                                  "a one-time PIN is checked without showing a PIN");
                           expect(fake::world()[1].sent_one_time_pin == "9999" &&
                                      fake::world()[1].sent_passphrase == "gggg",
                                  "the typed PIN and passphrase reach the backend");
                           fake::finish_pairing(false);
                       }},
                      {45, 0, Direction::none, "mismatch"},
                      {5, confirm},
                      {30, 0, Direction::none, "retry"}, // both prompts start empty
                      {5, options},
                      {20, back},
                      {5, 0, Direction::none, nullptr, 0, nullptr,
                       [](launcher::Model &model, launcher::View &)
                       { expect(!model.pairing(), "an emptied PIN prompt sends nothing"); }}}),
                "");
        fake::world()[1] = before;
    }

    // ---- Games: posters, stopping the running app, starting a stream ----
    {
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        saved.selected_host = 0;
        (void)moonlight_config_save(&saved);
    }
    const bool started = session("games",
                                 {
                                     {30, next},
                                     {90, 0, Direction::right, "running"},
                                     {15, 0, Direction::right},
                                     {15, 0, Direction::right},
                                     {70, 0, Direction::down, "focus"},
                                     {60, 0, Direction::up, "second-row"},
                                     {20, square},
                                     {60, 0, Direction::none, "stopped"},
                                     {10, confirm},
                                     {30, 0, Direction::none, "connecting"},
                                     {120, 0},
                                 },
                                 "");
    expect(started, "Cross on an app starts the stream");

    // ---- the stream's side of the connecting screen ----
    // The picture becomes a video frame; the stream draws the bar on it.
    expect(width == connecting::kWidth && height == connecting::kHeight &&
               plate.size() == static_cast<std::size_t>(width) * height * 4,
           "the connecting screen is handed over as a full-resolution 4K picture");
    // The launcher goes dark and the stream shows the whole connecting screen.
    expect(plate_bar.progress < 0.01f, "the stream gets the connecting bar from empty");
    if (failures == 0)
    {
        connecting::Bar bar;
        bar.x = plate_bar.rect.x * 2;
        bar.y = plate_bar.rect.y * 2;
        bar.width = plate_bar.rect.w * 2;
        bar.height = plate_bar.rect.h * 2;
        bar.fill[0] = static_cast<std::uint8_t>(plate_bar.fill.r * 255.0f + 0.5f);
        bar.fill[1] = static_cast<std::uint8_t>(plate_bar.fill.g * 255.0f + 0.5f);
        bar.fill[2] = static_cast<std::uint8_t>(plate_bar.fill.b * 255.0f + 0.5f);
        connecting::Plate video;
        // After a network drop only these rows change; the title, art and bar stay.
        const connecting::Range changed = connecting::changed_rows(plate, reconnecting_plate);
        expect(changed.bytes > 0 && changed.bytes < plate.size() / 3,
               "reconnecting changes only the text at the bottom of the connecting screen");
        std::vector<unsigned char> resumed(plate);
        std::memcpy(resumed.data() + changed.offset, reconnecting_plate.data() + changed.offset,
                    changed.bytes);
        expect(resumed == reconnecting_plate, "those rows make the whole reconnecting screen");
        video.build(plate.data(), bar, false);
        std::vector<unsigned char> surface(connecting::surface_bytes(false));
        const std::size_t luma =
            static_cast<std::size_t>(connecting::kWidth) * connecting::kSurfaceHeight;
        // The frame as the television shows it: BT.709 video back to pixels.
        const auto save = [&](const char *name, float progress, float brightness)
        {
            video.compose(surface.data(), progress, brightness);
            for (int y = 0; y < height; ++y)
            {
                for (int x = 0; x < width; ++x)
                {
                    const std::size_t at = static_cast<std::size_t>(y) * width + x;
                    const std::size_t pair =
                        luma + static_cast<std::size_t>(y / 2) * width + (x & ~1);
                    const float l = (surface[at] - 16.0f) / 219.0f;
                    const float cb = (surface[pair] - 128.0f) / 224.0f;
                    const float cr = (surface[pair + 1] - 128.0f) / 224.0f;
                    const float r = l + 1.5748f * cr;
                    const float b = l + 1.8556f * cb;
                    const float g = (l - 0.2126f * r - 0.0722f * b) / 0.7152f;
                    unsigned char *out = pixels.data() + at * 4;
                    out[0] = static_cast<unsigned char>(std::clamp(r, 0.0f, 1.0f) * 255.0f + 0.5f);
                    out[1] = static_cast<unsigned char>(std::clamp(g, 0.0f, 1.0f) * 255.0f + 0.5f);
                    out[2] = static_cast<unsigned char>(std::clamp(b, 0.0f, 1.0f) * 255.0f + 0.5f);
                    out[3] = 255;
                }
            }
            const std::string path = output + "/stream-" + name + ".png";
            stbi_flip_vertically_on_write(0);
            stbi_write_png(path.c_str(), width, height, 4, pixels.data(), width * 4);
            stbi_flip_vertically_on_write(1);
            std::fprintf(stderr, "wrote %s\n", path.c_str());
        };
        const int middle = static_cast<int>(bar.y + bar.height * 0.5f);
        const auto bar_luma = [&](float share)
        {
            return surface[static_cast<std::size_t>(middle) * width +
                           static_cast<int>(bar.x + bar.width * share)];
        };
        video.build(resumed.data(), bar, false);
        save("reconnecting", 0.65f, 1.0f);
        video.build(plate.data(), bar, false);
        save("connecting", 0.65f, 1.0f);
        const int filled = bar_luma(0.3f);
        const int empty = bar_luma(0.9f);
        expect(filled > empty + 40, "the stream fills the bar as far as the connection is");
        save("first-picture", 1.0f, 1.0f);
        expect(bar_luma(0.9f) == filled, "the bar is full when the first picture is ready");
        save("fading", 1.0f, 0.4f);
        video.compose(surface.data(), 1.0f, 0.0f);
        bool black = true;
        for (std::size_t at = 0; at < surface.size(); ++at)
            black = black && surface[at] == (at < luma ? 16 : 128);
        expect(black, "the connecting screen fades to black before the stream appears");
    }
    expect(fake::world()[0].current_app == 0, "Square stops the running app");

    // ---- a PC that accepts the stop and keeps the app: the launcher says so ----
    fake::world()[0].current_app = fake::world()[0].apps[0].id;
    fake::world()[0].keeps_app = true;
    session("games", {{30, next}, {90, 0}, {20, square}, {60, 0, Direction::none, "stop-kept"}},
            "");
    expect(fake::world()[0].current_app != 0,
           "a stop the PC ignores leaves the app shown as running");
    fake::world()[0].keeps_app = false;
    fake::world()[0].current_app = 0;
    // A busy host must not be replaced by a forwarded launch without consent.
    fake::world()[0].current_app = fake::world()[0].apps[0].id;
    prosperolight::pending_forwarded_launch() = {"gaming-pc", "paper kites", true};
    expect(!session("forwarded", {{180, 0}, {1, confirm}, {60, 0}}, ""),
           "Cancel is the safe default when a forwarder would switch host apps");
    prosperolight::pending_forwarded_launch() = {"gaming-pc", "paper kites", true};
    expect(session("forwarded",
                   {{180, 0}, {1, 0, Direction::right}, {10, 0}, {1, confirm}, {120, 0}}, ""),
           "the player can confirm a forwarded host app switch");
    expect(approved_switch == fake::world()[0].current_app,
           "approval identifies the running game shown to the player");
    prosperolight::pending_forwarded_launch() = {"gaming-pc", "paper kites", true};
    expect(session("forwarded",
                   {{180, 0},
                    {1, 0, Direction::right},
                    {10, 0},
                    {1, 0, Direction::right},
                    {10, 0},
                    {1, confirm},
                    {120, 0}},
                   "") &&
               started_app_id == fake::world()[0].current_app && approved_switch == 0,
           "Resume selects the active game without authorizing a switch");
    fake::world()[0].current_app = 0;
    // ---- a home-screen forwarder names the stream ----
    {
        prosperolight::pending_forwarded_launch() = {"gaming-pc", "paper kites", true};
        expect(session("forwarded", {{160, 0, Direction::none, "connecting"}, {60, 0}}, "") &&
                   forwarded_app == "Paper Kites",
               "a forwarder starts the named app of the named PC, whatever the letter case");
        prosperolight::pending_forwarded_launch() = {"192.168.4.20", "4", false};
        expect(session("forwarded", {{220, 0}}, "") && forwarded_app == "Glass Orchard",
               "a forwarder may name the PC by address and the app by its number");
        prosperolight::pending_forwarded_launch() = {"", "Night Ferry", false};
        expect(session("forwarded", {{220, 0}}, "") && forwarded_app == "Night Ferry",
               "without a PC the forwarder means the one last selected");
        prosperolight::pending_forwarded_launch() = {"Gaming-PC", "No Such Game", false};
        expect(!session("forwarded", {{160, 0, Direction::none, "app-missing"}}, "") &&
                   forwarded_reason.find("No Such Game") != std::string::npos,
               "an app the PC does not have opens the launcher and says so");
        prosperolight::pending_forwarded_launch() = {"Attic-PC", "Desktop", false};
        expect(!session("forwarded", {{60, 0}}, "") &&
                   forwarded_reason.find("Attic-PC") != std::string::npos,
               "a PC that is not saved is named in the notice");
        // The second PC was paired by an earlier part of this run: as if it had been unpaired
        // since.
        const bool office_paired = fake::world()[1].paired;
        fake::world()[1].paired = false;
        prosperolight::pending_forwarded_launch() = {"Office-PC", "Desktop", false};
        expect(!session("forwarded", {{220, 0, Direction::none, "not-paired"}}, "") &&
                   forwarded_reason.find("not paired") != std::string::npos,
               "a PC that is not paired is not streamed from");
        fake::world()[1].paired = office_paired;
        prosperolight::pending_forwarded_launch() = {"Living-Room", "Desktop", false};
        expect(!session("forwarded", {{1000, 0}}, "") &&
                   forwarded_reason.find("did not answer") != std::string::npos,
               "a PC that stays silent is given up on after fifteen seconds");
        // The forwarders selected other PCs: back to the first for what follows.
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        saved.selected_host = 0;
        (void)moonlight_config_save(&saved);
    }

    // ---- the Games page's menu: favourites, hidden apps, sort orders (#181) ----
    {
        using prosperolight::game_library::Sort;
        using Model = launcher::Model;
        using View = launcher::View;
        // The listed apps by number, in the page's order, and the selected one.
        const auto listed = [](const Model &model)
        {
            std::string out;
            for (unsigned index : model.shown_apps())
                out += std::to_string(model.backend().apps[index].id) + " ";
            return out + "@" + std::to_string(model.backend().apps[model.selected_app()].id);
        };
        const auto shows = [&](const char *expected, const char *what)
        {
            return [&, expected, what](Model &model, View &)
            {
                const std::string now = listed(model);
                if (now != expected)
                    std::fprintf(stderr, "listed %s, expected %s\n", now.c_str(), expected);
                expect(now == expected, what);
            };
        };
        // Opens the menu and moves down to a row (0 favourite, 1 hide, 2 game settings,
        // 3 search, 4-6 sort, 7 show hidden).
        const auto menu = [&](std::vector<Step> &script, int row, const char *capture = nullptr)
        {
            script.push_back({10, triangle});
            for (int i = 0; i < row; ++i)
                script.push_back({4, 0, Direction::down});
            script.push_back({30, confirm, Direction::none, capture});
            script.push_back({10, 0});
        };
        const auto then = [](std::vector<Step> &script,
                             std::function<void(launcher::Model &, launcher::View &)> check)
        {
            Step step{5, 0};
            step.check = std::move(check);
            script.push_back(std::move(step));
        };
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        prosperolight::host_preferences_remove(saved.hosts[0]);
        const std::vector<fake::App> pc_apps = fake::world()[0].apps;

        std::vector<Step> script = {
            {30, next}, {90, 0, Direction::right}, {5, 0, Direction::right}};
        then(script,
             shows("1 2 3 4 5 6 7 8 9 10 11 12 @3", "without choices the PC's order is kept"));
        menu(script, 0, "menu");
        then(script,
             shows("3 1 2 4 5 6 7 8 9 10 11 12 @3", "a favourite comes first and stays selected"));
        script.push_back({5, 0, Direction::right});
        script.push_back({5, 0, Direction::right});
        menu(script, 1);
        then(script, shows("3 1 4 5 6 7 8 9 10 11 12 @4",
                           "hiding an app selects the one that takes its place"));
        menu(script, 5);
        then(script, shows("3 12 8 1 4 7 5 9 6 11 10 @4", "names sort without case and accents"));
        // The same app stays selected when the PC's own list changes under it.
        script.push_back({5, 0, Direction::none, nullptr, 0, []
                          {
                              auto &apps = fake::world()[0].apps;
                              std::reverse(apps.begin(), apps.end());
                              for (fake::App &app : apps)
                                  if (app.id == 3)
                                      app.id = 33; // a new cover on the PC
                          }});
        then(script, [](Model &model, View &) { model.Refresh(false); });
        script.push_back({60, 0});
        then(script, shows("33 12 8 1 4 7 5 9 6 11 10 @4",
                           "a changed list keeps the selection and the favourite"));
        menu(script, 7);
        then(script, shows("33 12 8 1 4 7 2 5 9 6 11 10 @4", "hidden apps can be shown"));
        script.push_back({90, 0, Direction::none, "sorted"});
        menu(script, 7);
        script.push_back({30, confirm});
        script.push_back({120, 0});
        expect(session("library", script, "") && started_app_id == 4,
               "Cross starts the app shown as selected, not the one at its place on the PC");

        // Another start of the launcher: everything was kept. A stream was recorded meanwhile.
        (void)moonlight_config_load(&saved);
        expect(prosperolight::game_library::record_start(saved.hosts[0], 7, "Hollow Signal", 1000),
               "a started stream is recorded");
        script = {{30, next}, {90, 0}};
        then(script, shows("33 12 8 1 4 7 5 9 6 11 10 @33", "the choices survive a restart"));
        menu(script, 6);
        then(script, shows("33 7 12 11 10 9 8 6 5 4 1 @33",
                           "recently played apps follow the favourites, then the PC's order"));
        session("library", script, "");

        // The menu closes when its app leaves the PC's list, instead of acting on another.
        script = {{30, next}, {90, 0}, {20, triangle}};
        script.push_back({5, 0, Direction::none, nullptr, 0, []
                          {
                              auto &apps = fake::world()[0].apps;
                              std::erase_if(apps,
                                            [](const fake::App &app) { return app.id == 33; });
                          }});
        then(script, [](Model &model, View &) { model.Refresh(false); });
        script.push_back({60, 0});
        script.push_back({30, confirm});
        script.push_back({120, 0});
        expect(session("library", script, "") && started_app_id == 7,
               "Cross starts the app selected next: the menu closed with its app");
        fake::world()[0].apps = pc_apps;

        // A forwarder can start a hidden app, and the forwarder list still names every app.
        prosperolight::pending_forwarded_launch() = {"gaming-pc", "Lumen Drift", false};
        expect(session("library", {{220, 0}}, "") && started_app_id == 2,
               "a forwarder starts a hidden app");

        // Every app hidden: the page says so, and Cross brings them back.
        script = {{30, next}, {90, 0}};
        for (int i = 0; i < 11; ++i)
            menu(script, 1);
        then(script, [](Model &model, View &)
             { expect(model.shown_apps().empty(), "every app can be hidden"); });
        script.push_back({40, confirm, Direction::none, "all-hidden"});
        then(script, [](Model &model, View &)
             { expect(model.shown_apps().size() == 12, "Cross shows the hidden apps again"); });
        session("library", script, "");

        // Search: "fe" typed on the keyboard finds "Night Ferry" and "Café Mistral";
        // Circle shows every app again.
        prosperolight::host_preferences_remove(saved.hosts[0]);
        const std::uint32_t done = hui::action_bit(hui::Action::menu);
        const std::uint32_t circle = hui::action_bit(hui::Action::back);
        const auto type_fe = [&]
        {
            script.push_back({5, 0, Direction::left});
            script.push_back({5, confirm});
            script.push_back({5, 0, Direction::up});
            script.push_back({5, 0, Direction::left});
            script.push_back({5, confirm});
        };
        script = {{30, next}, {90, 0}};
        menu(script, 3);
        type_fe();
        script.push_back({60, 0, Direction::none, "search-keyboard"});
        script.push_back({10, done});
        then(script, shows("9 12 @9", "a search ignores accents and selects the first app found"));
        script.push_back({90, 0, Direction::none, "search"});
        then(script, [](Model &model, View &) { model.Refresh(false); });
        script.push_back({60, 0});
        then(script, shows("9 12 @9", "a refresh keeps the search"));
        script.push_back({10, circle});
        then(script, shows("1 2 3 4 5 6 7 8 9 10 11 12 @9",
                           "Circle clears the search and keeps the selected app"));
        // "fef" matches nothing: Triangle edits the text and Cross clears it.
        menu(script, 3);
        type_fe();
        script.push_back({10, 0, Direction::right});
        script.push_back({10, 0, Direction::down});
        script.push_back({10, confirm});
        script.push_back({10, done});
        then(script, [](Model &model, View &)
             { expect(model.shown_apps().empty() && !model.search().empty(), "nothing matches"); });
        script.push_back({90, 0, Direction::none, "search-empty"});
        script.push_back({30, triangle});
        script.push_back({30, square}); // deletes the last letter
        script.push_back({10, done});
        then(script, shows("9 12 @9", "Triangle opens the search again"));
        script.push_back({30, confirm});
        script.push_back({120, 0});
        expect(session("library", script, "") && started_app_id == 9,
               "Cross starts what was found");
        script = {{30, next}, {90, 0}};
        then(script, shows("1 2 3 4 5 6 7 8 9 10 11 12 @1", "the search is not kept"));
        session("library", script, "");

        // The covers fetched are those of the rows on screen in the page's order.
        fake::world()[0].apps.clear();
        for (int i = 1; i <= 200; ++i)
            fake::world()[0].apps.push_back({i, "Game " + std::to_string(1000 - i)});
        prosperolight::host_preferences_remove(saved.hosts[0]);
        script = {{30, next}, {90, 0}};
        menu(script, 5);
        script.push_back({5, 0, Direction::up}); // Start: the grid is left, then entered again
        script.push_back({5, 0, Direction::down});
        for (int i = 0; i < 30; ++i)
            script.push_back({3, 0, Direction::down});
        script.push_back({90, 0, Direction::none, "sorted-end"});
        session("library", script, "");

        fake::world()[0].apps = pc_apps;
        prosperolight::host_preferences_remove(saved.hosts[0]);
    }

    // ---- the settings of one game (#229) ----
    {
        using launcher::Model;
        using launcher::View;
        moonlight_config_t saved;
        (void)moonlight_config_load(&saved);
        const moonlight_config_t restored = saved;
        const moonlight_config_host_t host = saved.hosts[0];
        const std::vector<fake::App> pc_apps = fake::world()[0].apps;
        prosperolight::host_preferences_remove(host);
        saved.selected_host = 0;
        saved.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_2160P;
        saved.stream_fps = 60;
        saved.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
        saved.hdr_enabled = 0;
        saved.chroma_sampling = MOONLIGHT_CHROMA_420;
        saved.bitrate_mbps = 50;
        const unsigned saved_pacing = moonlight::presentation_mode();
        expect(moonlight_config_save(&saved) && moonlight::save_presentation_mode(1),
               "known settings for every PC");
        const auto then = [](std::vector<Step> &script, std::function<void(Model &)> check)
        {
            Step step{5, 0};
            step.check = [check = std::move(check)](Model &model, View &) { check(model); };
            script.push_back(std::move(step));
        };
        const auto press = [](std::vector<Step> &script, const Step &step, int times)
        {
            for (int i = 0; i < times; ++i)
                script.push_back(step);
        };
        const auto open = [&](std::vector<Step> &script)
        {
            script.push_back({10, triangle});
            press(script, down, 2);
            script.push_back(enter);
        };
        const auto stored = [&](int id)
        {
            for (const auto &entry : prosperolight::game_settings::load(host).entries)
                if (entry.id == id)
                    return entry.settings;
            return prosperolight::game_settings::Settings{};
        };

        std::vector<Step> script{{30, next}, {90, 0}};
        open(script);
        script.push_back(picture("default"));
        then(script, [](Model &model)
             { expect(model.GameSettings().blank(), "opening the page changes nothing"); });
        press(script, right, 2); // 1080p
        script.push_back(down);
        press(script, right, 4); // 120 FPS
        script.push_back(down);
        press(script, right, 1); // H.264
        script.push_back(down);
        press(script, right, 3); // past 10-bit SDR, HDR on: HEVC
        script.push_back(picture("corrected"));
        press(script, down, 2);
        press(script, right, 2); // from the default 50 to 60
        script.push_back(down);
        press(script, right, 3); // Paced+VRR
        script.push_back(down);
        press(script, right, 2); // starts in mouse mode
        script.push_back(down);
        press(script, right, 2); // gyro while L2 is held
        script.push_back(picture("own"));
        script.push_back(leave);
        script.push_back(picture("mark"));
        script.push_back({30, confirm});
        script.push_back({120, 0});
        expect(session("game-settings", script, "") && started_app_id == 1,
               "the game with its own settings starts");
        {
            const moonlight_stream_options_t &o = started_options;
            expect(o.stream_resolution == MOONLIGHT_STREAM_RESOLUTION_1080P &&
                       o.stream_fps == 120 && o.video_codec == MOONLIGHT_VIDEO_CODEC_HEVC &&
                       o.hdr_enabled == 1 && o.bitrate_kbps == 60000,
                   "a game streams with its own values");
            expect(o.game.own == 15u && o.game.pacing == 2 && o.game.mouse_mode == 1 &&
                       o.game.gyro_mode == 1 && moonlight::presentation_mode() == 1,
                   "pacing, mouse mode and gyro go to the stream, not to the saved settings");
        }

        // The next game follows the global settings, also after they change.
        saved.stream_fps = 90;
        (void)moonlight_config_save(&saved);
        script = {{30, next}, {90, 0}, right, {30, confirm}, {120, 0}};
        expect(session("game-settings-next", script, "") && started_app_id == 2 &&
                   started_options.stream_fps == 90 && started_options.hdr_enabled == 0 &&
                   started_options.bitrate_kbps == 50000 && !started_options.game.own,
               "a game without settings follows the global ones");

        // Forwarders, and a new cover on the PC.
        fake::world()[0].apps[0].id = 101;
        prosperolight::pending_forwarded_launch() = {"gaming-pc", pc_apps[0].name, false};
        expect(session("game-settings-forwarded", {{220, 0}}, "") && started_app_id == 101 &&
                   started_options.stream_fps == 120 && started_options.game.own == 15u,
               "a forwarder uses the game's settings");
        expect(stored(101).fps == 120u && stored(1).blank(), "settings move to the new id");

        // The suggestion after a stream with the game's own bitrate is for the game.
        script = {{60, 0},
                  {1, 0, Direction::none, nullptr, 0, nullptr,
                   [](Model &model, View &view)
                   {
                       auto offer = suggestion_for(model, moonlight::BitrateReason::Headroom);
                       offer.app_id = 101;
                       offer.app_name = model.backend().apps[0].name;
                       view.suggest_bitrate(offer);
                   }},
                  picture("suggestion"),
                  right,
                  enter,
                  {30, 0}};
        session("game-settings-bitrate", script, "");
        expect(stored(101).bitrate_mbps == 100u &&
                   prosperolight::host_preferences(&host).bitrate_mbps == std::array<unsigned, 3>{},
               "Use for this game changes that game only");
        fake::world()[0].apps = pc_apps;

        // Custom frame rate and PyroWave 4:4:4; then the reset, which starts on Cancel.
        script = {{30, next}, {90, 0}};
        open(script);
        script.push_back(down);
        script.push_back(right); // Custom, from 120
        script.push_back(down);
        press(script, left, 2);
        script.push_back(down);
        script.push_back(right); // PyroWave
        press(script, down, 2);
        press(script, right, 2); // 4:4:4
        script.push_back(picture("pyrowave"));
        then(script,
             [](Model &model)
             {
                 const auto own = model.GameSettings();
                 expect(own.fps == 118u && own.codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE &&
                            own.chroma == MOONLIGHT_CHROMA_444,
                        "a custom frame rate and 4:4:4 with PyroWave are kept");
             });
        press(script, down, 5);
        script.push_back(enter);
        script.push_back(picture("reset"));
        script.push_back(enter);
        then(script, [](Model &model)
             { expect(!model.GameSettings().blank(), "the reset question starts on Cancel"); });
        script.insert(script.end(), {enter, right, enter});
        then(script,
             [](Model &model)
             {
                 expect(model.GameSettings().blank() && !model.has_game_settings(0),
                        "the reset clears the game's settings");
             });
        script.push_back(picture("after-reset"));
        script.push_back({12, next}); // the page goes with its tab
        script.push_back({12, hui::action_bit(Action::page_prev)});
        script.push_back(picture("left"));
        session("game-settings-reset", script, "");
        expect(prosperolight::game_settings::load(host).entries.empty(), "nothing is left saved");

        (void)moonlight_config_save(&restored);
        (void)moonlight::save_presentation_mode(saved_pacing);
        prosperolight::host_preferences_remove(host);
    }

    // ---- back from a stream that failed ----
    session("games", {{80, 0, Direction::none, "stream-error"}}, "Sunshine closed the connection");

    // The cursor and the saved check mark move independently. Committing a
    // language rebuilds the UI in place, including the entry tab and tile.
    session("language",
            {settings, right, right, down, down, enter, enter, picture("picker"), right, down,
             picture("highlight"), leave, leave, leave},
            "");
    expect(i18n::selected() == 0, "leaving the language picker preserves Automatic");
    session(
        "language-commit",
        {{30, next},
         settings,
         right,
         right,
         down,
         down,
         enter,
         enter,
         right,
         down,
         enter,
         {30, 0, Direction::none, "german", 0, nullptr,
          [](launcher::Model &, launcher::View &view) {
              expect(i18n::selected() == 5 && view.screen() == 2,
                     "language rebuild stays in Settings");
          }},
         up,
         left,
         enter,
         leave,
         leave,
         {30, back, Direction::none, "grid", 0, nullptr, [](launcher::Model &, launcher::View &view)
          { expect(view.screen() == 1, "Back from the grid returns to Games"); }}},
        "");
    expect(i18n::selected() == 0, "Automatic can be restored without reopening the picker");

    profiles::session.root = preferences;
    profiles::session.folder = preferences;
    profiles::session.id = "1";
    profiles::session.name = "Player One";
    profiles::session.requested = true;
    profiles::session.selected = true;
    std::remove((preferences + "/copy-from").c_str());
    session("profile-language",
            {settings,
             right,
             right,
             down,
             down,
             picture("grid"),
             enter,
             picture("general"),
             enter,
             right,
             down,
             enter,
             {30, 0, Direction::none, "german", 0, nullptr,
              [](launcher::Model &, launcher::View &view)
              {
                  expect(i18n::selected() == 5 && view.screen() == 2,
                         "profile language selection stays in Settings");
              }},
             up,
             left,
             enter,
             leave,
             down,
             down,
             down,
             down,
             enter,
             picture("sources"),
             leave,
             enter,
             down,
             enter,
             leave,
             leave},
            "");
    expect(i18n::selected() == 0, "profile language returns to Automatic");
    expect(profiles::detail::read(preferences + "/copy-from") == "shared",
           "copy picker works after language change");
    profiles::session = {};

    // An unwritable temporary path exercises the actual save failure. The
    // picker must still show the previous language and keep answering Back.
    const auto blocked = storage::setting_file("prosperolight-language.json.tmp");
    hui::save::ensure_directory(blocked);
    session("language-failure",
            {settings, right, right, down, down, enter, enter, right, enter, picture("unchanged"),
             leave, leave, leave},
            "");
    expect(i18n::selected() == 0, "failed language save preserves the active catalog");
    expect(rmdir(blocked.c_str()) == 0, "remove the simulated write failure");

    moonlight_config_t custom_settings{};
    moonlight_config_load(&custom_settings);
    custom_settings.stream_fps = 60;
    session("custom-fps",
            {settings, enter, down, right, right, right, picture("shown"), down, left,
             picture("119-fps")},
            "", &custom_settings);
    moonlight_config_t custom_saved{};
    moonlight_config_load(&custom_saved);
    expect(custom_saved.stream_fps == 119 && prosperolight::client_preferences().custom_fps,
           "Custom retains the chosen integer FPS and its independent mode");
    session("custom-fps-reopen",
            {settings, enter, down, picture("restored"), left, picture("hidden")}, "");
    moonlight_config_load(&custom_saved);
    expect(custom_saved.stream_fps == 120 && !prosperolight::client_preferences().custom_fps,
           "Choosing a preset leaves Custom and hides its slider");

    // ---- a PyroWave preset sets the bitrate and gives the saved one back ----
    {
        moonlight_config_t restored{};
        (void)moonlight_config_load(&restored);
        moonlight_config_t pyrowave = restored;
        pyrowave.video_codec = MOONLIGHT_VIDEO_CODEC_PYROWAVE;
        pyrowave.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_2160P;
        pyrowave.stream_fps = MOONLIGHT_STREAM_FPS_120;
        pyrowave.hdr_enabled = 1;
        pyrowave.chroma_sampling = MOONLIGHT_CHROMA_420;
        pyrowave.bitrate_mbps = 720;
        const auto host = pyrowave.hosts[pyrowave.selected_host];
        const auto host_before = prosperolight::host_preferences(&host);
        auto host_plain = host_before;
        host_plain.bitrate_mbps = {};
        expect(prosperolight::host_preferences_save(host, host_plain), "no bitrate for this PC");
        const auto streams_at = [](unsigned mbps)
        {
            Step step{5, 0};
            step.check = [mbps](launcher::Model &model, launcher::View &)
            {
                moonlight_stream_options_t options{};
                std::string error;
                expect(model.ResolveStreamOptions(options, error) &&
                           options.bitrate_kbps == mbps * 1000u &&
                           model.stream_bitrate_mbps() == mbps,
                       "the stream and the launcher use the preset's bitrate");
                expect(model.config().bitrate_mbps == 720, "a preset keeps the saved bitrate");
            };
            return step;
        };
        session("bitrate-preset",
                {settings,
                 enter,
                 down,
                 down,
                 down,
                 streams_at(720),
                 picture("custom"),
                 right,
                 streams_at(400),
                 picture("low-latency"),
                 down,
                 left,
                 streams_at(400), // the slider is locked
                 picture("locked"),
                 up,
                 right,
                 streams_at(600),
                 right,
                 streams_at(800),
                 picture("best-quality"),
                 up,
                 left,
                 streams_at(720),
                 picture("hevc"),
                 right,
                 streams_at(800)},
                "", &pyrowave);
        expect(prosperolight::client_preferences().bitrate_preset ==
                   moonlight::bitrate_preset::BestQuality,
               "the preset is saved");
        host_plain.bitrate_mbps[MOONLIGHT_VIDEO_CODEC_PYROWAVE] = 300;
        expect(prosperolight::host_preferences_save(host, host_plain), "a bitrate for this PC");
        session("bitrate-preset-pc",
                {settings, enter, down, down, down, streams_at(300), picture("own-bitrate"), right,
                 streams_at(300)},
                "", &pyrowave);
        expect(prosperolight::client_preferences().bitrate_preset ==
                   moonlight::bitrate_preset::Custom,
               "Custom is saved");
        expect(prosperolight::host_preferences(&host).bitrate_mbps == host_plain.bitrate_mbps,
               "presets leave the PC's bitrates alone");
        expect(prosperolight::host_preferences_save(host, host_before) &&
                   moonlight_config_save(&restored),
               "settings from before the presets");
    }

    // ---- Settings: the frame-rate presets and the bitrate slider, beside the new rows ----
    (void)prosperolight::host_quit_set_enabled(false);
    moonlight_config_t initial_settings{};
    (void)moonlight_config_load(&initial_settings);
    initial_settings.video_codec = MOONLIGHT_VIDEO_CODEC_PYROWAVE;
    initial_settings.hdr_enabled = 1;
    initial_settings.chroma_sampling = MOONLIGHT_CHROMA_444;
    initial_settings.stream_fps = MOONLIGHT_STREAM_FPS_120;
    initial_settings.bitrate_mbps = 600;
    // As after a stream whose battery helper did not work.
    prosperolight::battery_helper_state = prosperolight::BatteryHelperState::Failed;
    expect(prosperolight::mic_preferences_save({}), "start with microphone passthrough off");
    session("settings",
            {
                settings,
                up,
                left,
                picture("hub"),
                enter,
                picture("pyrowave-hdr"),
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
                leave,
                down,
                down,
                enter,
                right,
                picture("decoder-locked"),
                leave,
                up,
                up,
                enter,
#endif
                down,
                left,
                picture("fps-preset"),
                down,
                right,
                picture("h264"),
                down,
                left,
                picture("bitrate-slider"),
                leave,
                down,
                right,
                enter,
                down,
                enter,
                picture("battery-helper-failed"),
                leave,
                right,
                enter,
                down,
                down,
                down,
                down,
                down,
                enter,
                picture("host-quit-on"),
                leave,
                up,
                left,
                enter,
                down,
                down,
                right,
                right,
                picture("paced-vrr"),
                down,
                down,
                picture("vrr-timing"),
                down,
                enter,
                picture("vrr-60hz"),
                down,
                enter,
                picture("vrr-near-floor"),
                down,
                down,
                enter,
                down,
                enter, // Native codecs refuse both PyroWave switches.
                leave,
                right,
                enter,
                picture("calibration-pattern"),
                leave,
                down,
                left,
                left,
                enter,
                picture("audio"),
                down,
                down,
                down,
                right, // A disabled microphone cannot change its saved volume.
                up,
                picture("mic-help"),
                enter,
                down,
                right,
                picture("mic-volume"),
                leave,
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
                down,
                enter,
                picture("decoder"),
#if MOONLIGHT_DECODER_CORES_SELECTABLE
                down,
#endif
                down,
                enter,
                leave,
                right,
#else
                right,
                down,
#endif
                enter,
                enter,
                down,
                enter,
                picture("logs-off"),
                down, // Statistics graphs
                enter,
                down, // Graph window
                right,
                {120, 0},
            },
            "", &initial_settings);
    {
        moonlight_config_t saved{};
        (void)moonlight_config_load(&saved);
        expect(saved.bitrate_mbps == 590 && saved.stream_fps == MOONLIGHT_STREAM_FPS_90,
               "the presets and the slider save frame rate and bitrate independently");
        expect(saved.video_codec == MOONLIGHT_VIDEO_CODEC_H264 && saved.hdr_enabled == 0,
               "choosing H.264 turns HDR off");
        expect(moonlight::presentation_mode() == 2u, "the new pacing row persists Paced+VRR");
        expect(
            moonlight::vrr_options() ==
                (moonlight::kVrrOptionStandardRate | moonlight::kVrrOptionRepeatNearFloor |
                 moonlight::kVrrOptionImmediateFlips),
            "VRR at 60 Hz and repeat near minimum persist; without PyroWave, re-flip stays off and "
            "immediate flips keep their default");
        expect(saved.host_count &&
                   prosperolight::host_preferences(&saved.hosts[saved.selected_host]).quit_host,
               "per-PC host app quit toggle persists");
        const auto mic = prosperolight::mic_preferences();
        expect(mic.enabled &&
                   mic.volume == prosperolight::mic::VolumeDefault + prosperolight::mic::VolumeStep,
               "Audio only adjusts the microphone volume after enabling passthrough");
        expect(!prosperolight_logs_enabled(), "the new diagnostics row persists logs off");
        expect(prosperolight::battery_to_pc_enabled(),
               "Send battery to PC is grayed out and unchanged while the helper is not working");
        prosperolight::battery_helper_state = prosperolight::BatteryHelperState::NotTried;
        expect(!prosperolight::client_preferences().statistics_graphs &&
                   prosperolight::client_preferences().graph_seconds == 10,
               "disabling the graphs page and selecting ten seconds persist independently");
        expect(prosperolight::client_preferences().show_statistics_at_start,
               "enabling stream-start statistics in Diagnostics saves the preference");
#if MOONLIGHT_DECODER_PIPELINE_SELECTABLE
        expect(prosperolight::client_preferences().decoder_level_for_fps &&
                   !prosperolight::client_preferences().decoder_four_pictures,
               "the decoder level toggle saves only its own preference");
#endif
    }

    namespace commands = prosperolight::host_commands;
    const auto command_path =
        prosperolight::host_commands_path(initial_settings.hosts[initial_settings.selected_host]);
    commands::Store command_options{};
    commands::Options hidden{};
    hidden.hide = true;
    expect(commands::set(command_options, "Hidden", hidden) &&
               commands::save(command_path.c_str(), command_options),
           "store a hidden PC command for the reset test");
    session("per-pc-settings",
            {{30, 0},
             right,
             right,
             right,
             right,
             enter,
             picture("direct"),
             right,
             right,
             picture("remote-network"),
             down,
             right,
             right, // 20 Mbps for H.264
             picture("host-bitrate"),
             down,
             enter,
             picture("auto-bitrate"),
             down,
             down,
             down,
             down,
             right, // Disconnect when idle: 10 min shows On idle.
             down,
             right, // Quit game
             picture("idle"),
             down,
             enter, // Reconnect automatically off
             picture("reconnect"),
             down,
             down,
             right, // Vibepollo
             down,  // Match PS5 display stays off. Fractional rates are hidden.
             down,
             right,
             right,
             down,
             right,
             right,
             down,
             left,
             picture("advanced"),
             up,
             up,
             up,
             enter, // Match PS5 display hides the manual display and scale.
             down,
             right,
             picture("match-display"),
             down,
             down,
             enter, // Enable PC commands, then choose Marked commands.
             down,
             right,
             down,
             enter,
             picture("command-reset"),
             enter, // Cancel is the default.
             {8, 0, Direction::none, nullptr, 0, nullptr,
              [](launcher::Model &model, launcher::View &)
              {
                  commands::Store saved{};
                  const auto path = prosperolight::host_commands_path(*model.selected_host());
                  expect(commands::load(path.c_str(), saved) == 1 &&
                             commands::lookup(saved, "Hidden").hide,
                         "cancelling keeps hidden command options");
              }},
             enter,
             right,
             enter, // Confirm the command-only reset.
             up,
             up,
             enter, // Disable commands and hide both dependent rows.
             down,
             enter,
             picture("reset"),
             enter, // Cancel is the safe default.
             {20, back, Direction::none, nullptr, 0, nullptr,
              [](launcher::Model &, launcher::View &view)
              { expect(view.screen() == 0, "direct PC settings goes straight back to PCs"); }}},
            "");
    moonlight_config_t per_pc_config{};
    moonlight_config_load(&per_pc_config);
    const auto per_pc =
        prosperolight::host_preferences(&per_pc_config.hosts[per_pc_config.selected_host]);
    expect(commands::load(command_path.c_str(), command_options) == 0 && !per_pc.commands &&
               per_pc.commands_confirm == 1,
           "confirmed command reset clears options and keeps the PC confirmation policy");
    expect(per_pc.extensions && per_pc.vrr == 2 && per_pc.display == 2 && per_pc.scale == 95,
           "PC settings action saves the selected host's extension choices");
    expect(per_pc.network_mode == prosperolight::NetworkMode::Remote,
           "PC settings saves Remote for the selected host");
    expect(per_pc.bitrate_mbps == std::array<unsigned, 3>{20, 0, 0},
           "PC settings saves a bitrate for the selected codec only");
    expect(per_pc.auto_bitrate, "PC settings turn automatic bitrate on for this PC");
    expect(per_pc.idle_timeout == 1 && per_pc.idle_quit,
           "PC settings save the idle time and what it does");
    expect(!per_pc.reconnect, "PC settings save Reconnect automatically off");
    expect(per_pc.match_ps5_display && per_pc.fractional_refresh == 1,
           "PC settings save display matching and Always without losing the manual mode");
    // Why a stream ended is still there when the player comes back, and goes
    // away with their first press.
    session("idle-end",
            {{60, 0},
             {1, 0, Direction::none, nullptr, 0, nullptr,
              [](launcher::Model &, launcher::View &view) { view.show_stream_idle(30); }},
             {1200, 0, Direction::none, "notice"},
             right,
             {60, 0, Direction::none, "dismissed"}},
            "");
    // Reopen a topic from its own tile. The last adjustment row and a
    // dismissed question must both leave the stored picture intact.
    session("picture-reset",
            {settings,
             right,
             right,
             enter,
             right,
             leave,
             enter,
             right,
             down,
             down,
             down,
             down,
             enter,
             picture("prompt"),
             leave,
             enter,
             enter, // Cancel
             {24, 0, Direction::none, "cancelled", 0, nullptr,
              [](launcher::Model &, launcher::View &)
              {
                  expect(prosperolight::calibration::load().brightness == 2,
                         "both ways of cancelling keep the calibrated picture");
              }},
             enter,
             right,
             enter,
             picture("confirmed")},
            "");
    expect(prosperolight::calibration::neutral(prosperolight::calibration::load()),
           "confirmed picture reset restores only the SDR adjustments");
    session("hdr-tone-mapping",
            {settings, right, right, enter, down, down, down, down, down, picture("off"), enter,
             down, picture("auto"), right, right, picture("override")},
            "");
    expect(prosperolight::hdr::load() == prosperolight::hdr::Settings{true, 500},
           "HDR tone mapping and the TV peak override are saved");

    // Select a different PC between opening the question and confirming.
    // Neither the original target nor the new selection may be reset.
    expect(per_pc_config.host_count >= 2, "two saved PCs for the reset check");
    const unsigned alternate = per_pc_config.selected_host == 0 ? 1 : 0;
    auto other = prosperolight::host_preferences(&per_pc_config.hosts[alternate]);
    other.network_mode = prosperolight::NetworkMode::Lan;
    expect(prosperolight::host_preferences_save(per_pc_config.hosts[alternate], other),
           "the second PC has a distinct network preference");
    session("reset-pc-changed",
            {settings,
             down,
             right,
             right,
             enter,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down,
             down, // Reset PC settings, past the two idle rows
             enter,
             {20, 0, Direction::right, nullptr, 0, nullptr,
              [](launcher::Model &model, launcher::View &)
              {
                  const auto &config = model.config();
                  model.SelectHost(config.selected_host == 0 ? 1 : 0);
              }},
             enter,
             {60, 0}},
            "");
    expect(prosperolight::host_preferences(&per_pc_config.hosts[per_pc_config.selected_host])
                   .extensions &&
               !prosperolight::host_preferences(&per_pc_config.hosts[per_pc_config.selected_host])
                    .commands &&
               prosperolight::host_preferences(&per_pc_config.hosts[alternate]).network_mode ==
                   prosperolight::NetworkMode::Lan,
           "host changes invalidate pending reset requests");
    expect(moonlight_config_save(&per_pc_config), "restore the selected PC");

    session("reset-pc", {settings, down,  right, right,
                         enter,    down,  down,  down,
                         down,     down,  down,  down,
                         down,     down,  down,  down,
                         down,     down,  down,
                         down, // PC commands; its two follow-up rows stay hidden while it is off
                         enter,    right, enter, picture("confirmed")},
            "");
    const auto reset_pc =
        prosperolight::host_preferences(&per_pc_config.hosts[per_pc_config.selected_host]);
    expect(!reset_pc.extensions && reset_pc.scale == 100 && !reset_pc.quit_host &&
               !reset_pc.match_ps5_display && reset_pc.fractional_refresh == 0 &&
               reset_pc.network_mode == prosperolight::NetworkMode::Auto &&
               reset_pc.bitrate_mbps == std::array<unsigned, 3>{} && reset_pc.idle_timeout == 0 &&
               !reset_pc.idle_quit && reset_pc.reconnect && !reset_pc.auto_bitrate,
           "confirmed PC reset restores this PC's defaults");
    expect(prosperolight::host_preferences(&per_pc_config.hosts[alternate]).network_mode ==
               prosperolight::NetworkMode::Lan,
           "PC reset leaves other PCs alone");
    expect(moonlight::presentation_mode() == 2u &&
               prosperolight::client_preferences().show_statistics_at_start,
           "PC reset leaves global display and diagnostics preferences alone");

    session(
        "settings-return",
        {{30, previous},
         settings,
         down,
         enter,
         down,
         leave,
         enter,
         enter,
         leave,
         leave,
         {30, 0, Direction::none, nullptr, 0, nullptr, [](launcher::Model &, launcher::View &view)
          { expect(view.screen() == 3, "Back from the grid returns to About"); }}},
        "");
    expect(!prosperolight::ui_sound_enabled(), "Audio restores focus to the last edited row");
    (void)prosperolight::ui_sound_set_enabled(true);

    session("hdr", {settings, enter, down, down, down, down, enter, {100, 0}}, "");
    moonlight_config_t hdr{};
    expect(moonlight_config_load(&hdr) && hdr.hdr_enabled &&
               hdr.video_codec == MOONLIGHT_VIDEO_CODEC_HEVC,
           "enabling HDR with H.264 picks HEVC");

    // ---- a newer version in the catalog: one notice, for ten seconds ----
    offer_update = true;
    session("update",
            {
                {150, 0, Direction::none, "notice"},
                {420, 0, Direction::none, "notice-after-nine-seconds"},
                {120, 0, Direction::none, "notice-gone"},
            },
            "");
    expect(update_checks == 1, "the catalog is asked once per launch");

    // ---- an update the app can install: asked, downloaded, unpacked, then the app closes ----
    pretend.installable = true;
    session("self-update",
            {
                {150, 0, Direction::none, "offer"},
                {10, confirm},
                {80, 0, Direction::none, "downloading"},
                {100, 0, Direction::none, "unpacking"},
                {70, 0, Direction::none, "closing"},
                {120, 0},
            },
            "");
    expect(pretend.begins == 1 && pretend.applied, "Update now downloads, stages and applies");
    expect(update_exits == 1, "a staged update asks the app to close, once");

    // Skip keeps the version that runs; nothing is started.
    pretend = PretendUpdate{};
    pretend.installable = true;
    session("self-update", {{150, 0}, {10, 0, Direction::left}, {10, confirm}, {60, 0}}, "");
    expect(pretend.begins == 0 && update_exits == 1, "Skip starts nothing");

    // Cancelled during the download: the launcher is back, nothing is applied.
    pretend = PretendUpdate{};
    pretend.installable = true;
    session("self-update",
            {{150, 0}, {10, confirm}, {60, 0}, {10, back}, {60, 0, Direction::none, "cancelled"}},
            "");
    expect(pretend.begins == 1 && pretend.cancelled && !pretend.applied && update_exits == 1,
           "cancelling leaves the app as it was");

    // A refused download says why and offers another try.
    pretend = PretendUpdate{};
    pretend.installable = true;
    pretend.fails = true;
    session("self-update",
            {{150, 0},
             {10, confirm},
             {120, 0, Direction::none, "failed"},
             {10, 0, Direction::left},
             {10, confirm},
             {60, 0}},
            "");
    expect(pretend.begins == 1 && !pretend.applied && update_exits == 1,
           "a failed update changes nothing and closes on request");
    // A release with notes: What's new shows them, Back returns to the question, Cross updates.
    pretend = PretendUpdate{};
    pretend.installable = pretend.notes = true;
    session("self-update",
            {{150, 0, Direction::none, "offer-with-notes"},
             {10, 0, Direction::left},
             {10, confirm},
             {60, 0, Direction::none, "notes"},
             {10, 0, Direction::down},
             {40, 0, Direction::none, "notes-scrolled"},
             {10, back},
             {50, 0, Direction::none, "offer-after-notes"},
             {10, confirm},
             {60, 0, Direction::none, "notes-again"},
             {10, confirm},
             {40, 0}},
            "");
    expect(pretend.begins == 1,
           "What's new can be read, left and come back to, and Cross updates from it");
    pretend = PretendUpdate{};
    offer_update = false;

    // ---- a keyboard: key names in the hints, and typing in the text fields ----
    {
        const auto typing =
            [](const char *text, const char *capture = nullptr,
               std::function<void(launcher::Model &, launcher::View &)> check = nullptr)
        { return Step{10, 0, Direction::none, capture, 0, nullptr, std::move(check), text}; };
        const auto open = [](bool wanted, const char *what)
        {
            return [wanted, what](launcher::Model &, launcher::View &view)
            { expect(view.text_open() == wanted, what); };
        };
        prosperolight::keyboard::last_used = true;
        session("keyboard",
                {{40, 0, Direction::none, "pcs"},
                 {10, next},
                 {60, 0, Direction::none, "games"},
                 {10, next},
                 {60, 0, Direction::none, "settings"}},
                "");
        moonlight_config_t saved{};
        (void)moonlight_config_load(&saved);
        session("keyboard-address",
                {{40, 0},
                 {5, 0, Direction::down},
                 {5, 0, Direction::down},
                 {5, 0, Direction::down},
                 {5, 0, Direction::down},
                 {5, confirm, Direction::none, nullptr, 0, nullptr,
                  open(true, "Add a PC opens its text field")},
                 // Only what the field takes: no spaces or symbols, and small letters.
                 typing("1 9!2.168.4.7X\b7"),
                 {40, 0},
                 typing("\n", "typed", open(false, "Enter confirms the address")),
                 {30, 0}},
                "");
        moonlight_config_t config{};
        expect(moonlight_config_load(&config) && config.host_count == saved.host_count + 1 &&
                   std::strcmp(config.hosts[config.host_count - 1].address, "192.168.4.77") == 0,
               "an address typed on a keyboard is added");
        (void)moonlight_config_save(&saved);
        prosperolight::keyboard::last_used = false;
    }

#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    // A real player choice, even with logs disabled and no private file.
    {
        moonlight_config_t video{};
        expect(moonlight_config_load(&video) && video.host_count, "video settings have a PC");
        auto &pc = video.hosts[video.selected_host];
        auto saved = prosperolight::host_preferences(&pc);
        const unsigned pacing = moonlight::presentation_mode();
        video.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_1080P;
        video.output_resolution = MOONLIGHT_OUTPUT_RESOLUTION_AUTO;
        video.stream_fps = 60;
        video.vsync_enabled = 1;
        video.hdr_enabled = MOONLIGHT_HDR_OFF;
        video.chroma_sampling = MOONLIGHT_CHROMA_420;
        expect(moonlight::save_presentation_mode(1), "fixed pacing for frame generation");
        session("framegen",
                {settings, right, enter, down, down, down, down, picture("off"), right,
                 picture("hold"), right, picture("redraw"), right, picture("shadow"), right,
                 picture("predict"), right, leave, leave},
                "", &video);
        expect(prosperolight::host_preferences(&pc).frame_generation == 0,
               "Without the DLL, stepping past Predict skips both LSFG modes and wraps to Off");
        session("framegen-shadow",
                {settings, right, enter, down, down, down, down, left, left, leave, leave}, "",
                &video);
        expect(prosperolight::host_preferences(&pc).frame_generation == 7,
               "Video saves Shadow without logging or the DLL");
        video.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
        for (const auto hdr : {MOONLIGHT_HDR_ON, MOONLIGHT_HDR_SDR10})
        {
            video.hdr_enabled = hdr;
            session(
                hdr == MOONLIGHT_HDR_ON ? "framegen-hdr" : "framegen-sdr10",
                {settings, right, enter, down, down, down, down, picture("filtered"), leave, leave},
                "", &video);
            expect(prosperolight::host_preferences(&pc).frame_generation == 7,
                   "Filtering Shadow preserves the saved mode");
        }
        video.hdr_enabled = MOONLIGHT_HDR_OFF;
        session("framegen-sdr",
                {settings, right, enter, down, down, down, down, picture("restored"), right, leave,
                 leave},
                "", &video);
        expect(prosperolight::host_preferences(&pc).frame_generation == 2,
               "Restoring SDR re-enables the saved Shadow choice and stepping to Predict");
        video.hdr_enabled = MOONLIGHT_HDR_ON;
        session("framegen-hdr-hold",
                {settings, right, enter, down, down, down, down, right, leave, leave}, "", &video);
        expect(prosperolight::host_preferences(&pc).frame_generation == 1,
               "HDR keeps 120 Hz Hold selectable");
#if PROSPEROLIGHT_UPSCALE
        namespace filters = prosperolight::upscaling;
        auto tone = prosperolight::hdr::load();
        expect(prosperolight::hdr::save({}) && filters::save({}), "reset filter fixture");
        video.output_resolution = MOONLIGHT_OUTPUT_RESOLUTION_2160P;
        video.hdr_enabled = MOONLIGHT_HDR_OFF;
        auto standalone = prosperolight::host_preferences(&pc);
        standalone.frame_generation = 0;
        expect(prosperolight::host_preferences_save(pc, standalone), "disable frame generation");
        session("upscale", {settings, right, right,          enter, down,
                            down,     down,  down,           down,  down,
                            right,    right, picture("fsr"), down,  right,
                            down,     enter, down,           enter, picture("preview"),
                            leave,    leave},
                "", &video);
        const UpscaleProfile selected{UpscaleProfile::Fsr, 55, true, true};
        expect(filters::load() == selected, "save FSR, sharpness, debanding and preview");
        expect(!prosperolight::host_preferences(&pc).frame_generation,
               "standalone upscaling keeps frame generation off");
        video.hdr_enabled = MOONLIGHT_HDR_ON;
        session("upscale-hdr",
                {settings, right, right, enter, down, down, down, down, down, down,
                 picture("bilinear"), leave, leave},
                "", &video);
        expect(filters::load() == selected, "HDR preserves the SDR filter");
        video.hdr_enabled = MOONLIGHT_HDR_OFF;
        private_models = true;
        session("upscale-ls1",
                {settings, right, right, enter, down, down, down, down, down, down, right, right,
                 picture("quality"), right, picture("performance"), down, right, leave, leave},
                "", &video);
        const UpscaleProfile ls1{UpscaleProfile::Ls1Performance, 75, true, true};
        expect(filters::load() == ls1, "both LS1 choices use 25-point sharpness steps");
        private_models = false;
        session("upscale-no-cache",
                {settings, right, right, enter, down, down, down, down, down, down,
                 picture("fallback"), leave, leave},
                "", &video);
        expect(filters::load() == ls1, "absent private data preserves LS1 choice");
        expect(prosperolight::hdr::save(tone) && filters::save({}), "restore picture fixture");
#endif
        expect(prosperolight::host_preferences_save(pc, saved) &&
                   moonlight::save_presentation_mode(pacing),
               "restore video preferences");
    }
#endif

    // ---- About: one step back from the first tab ----
    session("about", {{30, previous}, {60, 0, Direction::none, "page"}, {10, back}, {30, 0}}, "");

    // ---- a library larger than the former 64-entry snapshot ----
    fake::world()[0].apps.clear();
    for (int i = 1; i <= 200; ++i)
        fake::world()[0].apps.push_back({i, "Library Game " + std::to_string(i)});
    session("large-library", {{30, next}, {100, 0}}, "");

    // ---- a PC that stops answering, and one without apps ----
    fake::world()[0].online = false;
    session("games", {{30, next}, {200, triangle, Direction::none, "pc-offline"}}, "");
    fake::world()[0].online = true;
    fake::world()[0].apps.clear();
    session("games", {{30, next}, {90, 0, Direction::none, "no-apps"}}, "");

    expect(missing_cues == 0, "every cue the widgets play has a recording");
    std::fprintf(stderr, "cues played: %zu, missing: %zu, failures: %d\n", cue_count, missing_cues,
                 failures);
    glDeleteTextures(1, &app_icon);
    return failures == 0 ? 0 : 1;
}
