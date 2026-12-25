/*
 * ps5-native-app-boilerplate - Exercise the primary pad's stream polling path.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define PROSPEROLIGHT_LAN_TELEMETRY 0
#define PROSPEROLIGHT_PERFORMANCE_DETAIL 1
#include "../src/moonlight_stream.cpp"
#include <cassert>
#include <vector>

// The fixture stays in controller mode. Any keyboard or mouse output is a failure,
// except the movement of gyro aiming in its own test.
static bool gyro_test;
const char *gs_error;
static int gyro_dx, gyro_dy;
static std::atomic<int> bitrate_offer_result{0}, bitrate_requests{0}, http_interrupts{0};
// The keyboard test types samples and reads back what the PC got.
int prosperolight::native_modules::Result(unsigned)
{
    return 0;
}
static bool keyboard_test;
struct SentKey
{
    int key;
    bool down;
    int modifiers;
    bool operator==(const SentKey &) const = default;
};
static std::vector<SentKey> sent_keys;
static std::vector<ps5_keyboard_state_t> typed;
extern "C"
{
    int32_t sceKernelSendNotificationRequest(uint32_t, void *, size_t, int32_t)
    {
        assert(false);
        return -1;
    }
    int LiSendScrollEvent(signed char)
    {
        assert(false);
        return -1;
    }
    int LiSendHScrollEvent(signed char)
    {
        assert(false);
        return -1;
    }
    int LiSendHighResScrollEvent(short)
    {
        assert(false);
        return -1;
    }
    int LiSendHighResHScrollEvent(short)
    {
        assert(false);
        return -1;
    }
    int LiSendMouseMoveEvent(short dx, short dy)
    {
        assert(gyro_test);
        gyro_dx += dx;
        gyro_dy += dy;
        return 0;
    }
    int LiSendMouseButtonEvent(char, int)
    {
        assert(false);
        return -1;
    }
    int LiSendKeyboardEvent(short, char, char)
    {
        assert(false);
        return -1;
    }
    int LiSendKeyboardEvent2(short key, char action, char modifiers, char)
    {
        assert(keyboard_test);
        sent_keys.push_back({(int)(key & 0x7fff), action == KEY_ACTION_DOWN, (int)modifiers});
        return 0;
    }
    int32_t sceKeyboardInit(void)
    {
        return 0;
    }
    // One keyboard is plugged in, at index 0.
    int32_t sceKeyboardOpen(int32_t, int32_t, int32_t index, const void *)
    {
        return index == 0 ? 7 : -1;
    }
    int32_t sceKeyboardRead(int32_t, void *data, int32_t capacity)
    {
        const int count = std::min<int>(capacity, (int)typed.size());
        std::copy_n(typed.begin(), count, static_cast<ps5_keyboard_state_t *>(data));
        typed.erase(typed.begin(), typed.begin() + count);
        return count;
    }
    int32_t sceKeyboardClose(int32_t)
    {
        return 0;
    }
    // No mouse could be opened, so none is read.
    int32_t sceMouseRead(int32_t, void *, int32_t)
    {
        assert(false);
        return 0;
    }
    int32_t sceMouseOpen(int32_t, int32_t, int32_t, const void *)
    {
        return -1;
    }
    int32_t sceMouseInit(void)
    {
        return -1;
    }
    // The fixture never opens the PC commands page.
    int LiSendExecServerCmd(uint8_t)
    {
        assert(false);
        return -1;
    }
    void gs_logf(const char *, const char *, ...)
    {
    }
    // The PC of the bitrate test: it answers what the test sets.
    int gs_runtime_bitrate_offered(gs_server_t *)
    {
        gs_error = "bitrate request";
        return bitrate_offer_result;
    }
    int gs_set_runtime_bitrate(gs_server_t *server, unsigned kbps, unsigned *applied_kbps)
    {
        assert(!strcmp(server->address, "pc"));
        gs_error = "bitrate request";
        ++bitrate_requests;
        *applied_kbps = std::min(kbps, 100000u);
        return GS_OK;
    }
    void http_set_timeout_ms(unsigned)
    {
    }
    void http_interrupt(void)
    {
        ++http_interrupts;
    }
    void http_clear_interrupt(void)
    {
        --http_interrupts;
    }
    int prosperolight_logs_enabled(void)
    {
        return 0;
    }
}
static int hud_enabled;
int native_agc_hud_enabled()
{
    return hud_enabled;
}
void native_agc_set_hud_enabled(int enabled)
{
    hud_enabled = enabled;
}
static void bitrate_wait(ps5_controller_state_t &state, bool (*done)())
{
    for (int turn = 0; turn < 5000 && !done(); ++turn)
    {
        panel_bitrate_tick(&state);
        usleep(1000);
    }
    assert(done());
}
static void test_live_bitrate()
{
    using moonlight::live_bitrate::Support;
    ps5_controller_state_t state{};
    gs_server_t server{};
    snprintf(server.address, sizeof(server.address), "pc");
    gs_error = nullptr;
    auto &bitrate = panel_model.bitrate;
    bitrate.start(90000, MOONLIGHT_VIDEO_CODEC_HEVC);
    panel_model.s.kind = stream_panel::Kind::settings;

    // A PC that did not answer is asked again from the row.
    bitrate_offer_result = GS_IO_ERROR;
    bitrate_worker_start(server);
    bitrate_wait(state, [] { return panel_model.bitrate.support != Support::Asking; });
    assert(bitrate.support == Support::NoAnswer && panel_model.s.bitrate == 90);
    bitrate_offer_result = GS_OK;
    panel_model.s.selected = stream_panel::SettingBitrate;
    panel_settings_change(&state, 1);
    assert(bitrate.support == Support::Asking);
    bitrate_wait(state, [] { return panel_model.bitrate.support == Support::Offered; });

    // Three quick steps are one request; the row then shows what the PC applied.
    for (int step = 0; step < 3; ++step)
        panel_settings_change(&state, 1);
    panel_bitrate_tick(&state);
    assert(bitrate_requests == 0 && panel_model.s.bitrate == 120 && panel_model.s.bitrate_sending);
    bitrate_wait(state, [] { return !panel_model.bitrate.busy(); });
    assert(bitrate_requests == 1 && panel_model.s.bitrate == 100 && !panel_model.s.bitrate_sending);
    assert(bitrate.changed && panel_model.s.status[0]);
    // Saving keeps the applied value, for this codec only.
    char folder[] = "/tmp/prosperolight-bitrate-XXXXXX";
    assert(mkdtemp(folder));
    char saved_config[sizeof(storage::g_paths.config)];
    memcpy(saved_config, storage::g_paths.config, sizeof(saved_config));
    snprintf(storage::g_paths.config, sizeof(storage::g_paths.config), "%s/config.bin", folder);
    snprintf(panel_model.bitrate_host.address, sizeof(panel_model.bitrate_host.address), "pc");
    panel_model.bitrate_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
    panel_model.bitrate_can_save = true;
    panel_model.s.selected = stream_panel::SettingBitrateSave;
    panel_settings_change(&state, 0);
    panel_bitrate_tick(&state);
    const auto kept = prosperolight::host_preferences(&panel_model.bitrate_host, false);
    assert(kept.bitrate_mbps[MOONLIGHT_VIDEO_CODEC_HEVC] == 100);
    assert(kept.bitrate_mbps[MOONLIGHT_VIDEO_CODEC_H264] == 0);
    prosperolight::host_preferences_remove(panel_model.bitrate_host);
    // A game with a bitrate of its own keeps it for itself: the PC's stays as it was.
    panel_model.bitrate_of_game = true;
    panel_model.game_host = panel_model.bitrate_host;
    panel_model.game_id = 7;
    snprintf(panel_model.game_name, sizeof(panel_model.game_name), "Game");
    panel_settings_change(&state, 0);
    panel_bitrate_tick(&state);
    assert(panel_model.s.bitrate_of_game);
    const auto games = prosperolight::game_settings::load(panel_model.game_host).entries;
    assert(games.size() == 1 && games[0].id == 7 && games[0].settings.bitrate_mbps == 100u);
    assert(prosperolight::host_preferences(&panel_model.bitrate_host, false)
               .bitrate_mbps[MOONLIGHT_VIDEO_CODEC_HEVC] == 0);
    assert(unlink(prosperolight::host_game_settings_path(panel_model.game_host).c_str()) == 0);
    panel_model.bitrate_of_game = false;
    assert(rmdir(folder) == 0);
    memcpy(storage::g_paths.config, saved_config, sizeof(saved_config));
    // A lab session's settings are not saved.
    panel_model.bitrate_can_save = false;
    panel_settings_change(&state, 0);
    assert(!bitrate.save);

    // Ending the stream interrupts, waits, and leaves the stream's own error alone.
    bitrate_worker_interrupt();
    assert(http_interrupts == 1);
    bitrate_worker_join();
    assert(http_interrupts == 0 && !bitrate_worker.started && !gs_error);
    bitrate_worker_interrupt();
    bitrate_worker_join();
    assert(http_interrupts == 0);

    // A PC without the call: the row explains, and nothing is sent.
    bitrate_offer_result = GS_HTTP_NOT_FOUND;
    bitrate.start(90000, MOONLIGHT_VIDEO_CODEC_HEVC);
    bitrate_worker_start(server);
    bitrate_wait(state, [] { return panel_model.bitrate.support == Support::NotOffered; });
    panel_model.s.selected = stream_panel::SettingBitrate;
    panel_status(nullptr);
    panel_settings_change(&state, -1);
    assert(panel_model.s.status[0] && bitrate.shown == 90 && !bitrate.changed);
    bitrate_worker_interrupt();
    bitrate_worker_join();
    assert(bitrate_requests == 1);
    panel_model.s = {};
    stream_panel::hide();
}
void test_primary_batch()
{
    ps5_controller_state_t state{};
    state.handle = 101;
    auto &preferences = prosperolight::client_preferences();
    preferences.show_statistics_at_start = false;
    apply_stream_statistics_preference();
    assert(!hud_enabled);
    ps5_controller_poll(&state);
    assert(hud_enabled && !state.requested_stop && state.intercepted_samples == 1);
    assert(stream_panel::statistics_style() == stream_panel::StatisticsCompact);
    panel_menu_activate(&state, stream_panel::MenuStatistics);
    assert(hud_enabled && stream_panel::statistics_style() == stream_panel::StatisticsDetailed);
    panel_toggle_statistics();
    assert(hud_enabled && stream_panel::statistics_style() == stream_panel::StatisticsGraphs);
    panel_toggle_statistics();
    assert(!hud_enabled);
    preferences.statistics_graphs = false;
    panel_toggle_statistics();
    panel_toggle_statistics();
    panel_toggle_statistics();
    assert(!hud_enabled);
    preferences.statistics_graphs = true;
    apply_stream_statistics_preference();
    assert(!hud_enabled);

    preferences.show_statistics_at_start = true;
    apply_stream_statistics_preference();
    assert(hud_enabled);
    native_agc_set_hud_enabled(0);
    apply_stream_statistics_preference();
    assert(hud_enabled);
}

void queue_primary(const ps5_pad_sample_t *samples, unsigned count);

// One read of the pad: eight samples 1 ms apart, newest first, turning right at 100
// degrees a second. Returns the mouse movement it caused.
static int gyro_batch(ps5_controller_state_t &state, uint64_t &now, uint8_t l2,
                      uint32_t buttons = 0, uint8_t generation = 1)
{
    ps5_pad_sample_t samples[8]{};
    for (unsigned i = 0; i < 8; ++i)
    {
        ps5_pad_sample_t &sample = samples[7 - i];
        sample.connected = 1;
        sample.connected_count = generation;
        sample.buttons = buttons;
        sample.left_trigger = l2;
        sample.left_x = sample.left_y = sample.right_x = sample.right_y = 128;
        sample.angular_velocity[1] = -100.0f / 57.2957795131f;
        sample.timestamp_us = now += 1000;
    }
    queue_primary(samples, 8);
    gyro_dx = gyro_dy = 0;
    ps5_controller_poll(&state);
    assert(gyro_dy == 0);
    return gyro_dx;
}

void test_primary_gyro()
{
    using namespace prosperolight::gyro_mouse;
    ps5_controller_state_t state{};
    state.handle = 101;
    uint64_t now = 1000000;

    // Off: a turn never reaches the mouse.
    gyro_test = false;
    panel_model.gyro_mode = ModeOff;
    gyro_batch(state, now, 255);
    gyro_batch(state, now, 255);

    // While L2 is held; the game still gets L2.
    gyro_test = true;
    panel_model.gyro_mode = ModeWhileL2;
    assert(gyro_batch(state, now, 0) == 0);
    // Every sample counts: 8 ms at 100 degrees a second is 16 counts, not 2.
    assert(abs(gyro_batch(state, now, 255) - 16) <= 1);
    assert(state.last_event.left_trigger == 255);
    assert(gyro_batch(state, now, 0) == 0);

    // Always, but not while the stream menu or the PS5's own has the controller,
    // and without a jump afterwards.
    panel_model.gyro_mode = ModeAlways;
    assert(abs(gyro_batch(state, now, 0) - 16) <= 1);
    panel_show(&state, stream_panel::Kind::menu);
    assert(state.keyboard_mode);
    assert(gyro_batch(state, now, 0) == 0);
    now += 5000000;
    panel_close(&state);
    assert(gyro_batch(state, now, 0) <= 16);
    assert(gyro_batch(state, now, 0, PS5_PAD_BUTTON_INTERCEPTED) == 0);
    assert(gyro_batch(state, now, 0) <= 16);
    // Another controller starts afresh.
    assert(gyro_batch(state, now, 0, 0, 2) <= 16);
    assert(abs(gyro_batch(state, now, 0, 0, 2) - 16) <= 1);

    // The settings page steps through the values.
    panel_model.gyro_mode = ModeOff;
    panel_model.s.selected = stream_panel::SettingGyroAiming;
    panel_settings_change(&state, 1);
    assert(panel_model.gyro_mode == ModeWhileL2);
    panel_settings_change(&state, -1);
    panel_settings_change(&state, -1);
    assert(panel_model.gyro_mode == ModeAlways);
    panel_settings_change(&state, 0);
    assert(panel_model.gyro_mode == ModeOff);
    panel_model.s.selected = stream_panel::SettingGyroSensitivity;
    for (int i = 0; i < 20; ++i)
        panel_settings_change(&state, 1);
    assert(kSensitivities[panel_model.gyro_sensitivity] == 400);
    panel_settings_change(&state, 0);
    assert(kSensitivities[panel_model.gyro_sensitivity] == 25);
    panel_model.gyro_sensitivity = kSensitivityDefault;
    panel_model.s.selected = stream_panel::SettingGyroInvert;
    panel_settings_change(&state, 0);
    assert(panel_model.gyro_invert);
    panel_model.gyro_invert = false;
    panel_model.extras_dirty = false;
    gyro_test = false;
    test_live_bitrate();
}

namespace
{
constexpr uint32_t kChord = prosperolight::physical_input::kLeftControl |
                            prosperolight::physical_input::kLeftAlt |
                            prosperolight::physical_input::kLeftShift;
constexpr uint16_t kKeyA = 4, kKeyO = 18, kKeyQ = 20, kKeyS = 22, kEnter = 40, kEsc = 41, kTab = 43,
                   kF1 = 58, kRight = 79, kDown = 81;

ps5_keyboard_state_t keys_down(uint32_t modifiers, std::initializer_list<uint16_t> keys)
{
    ps5_keyboard_state_t sample{};
    sample.connected = 1;
    sample.modifiers = modifiers;
    std::copy(keys.begin(), keys.end(), sample.keys);
    return sample;
}

// Every key and modifier the PC was told is down has been released.
bool nothing_down(const std::vector<SentKey> &events)
{
    std::vector<int> down;
    for (const SentKey &event : events)
    {
        std::erase(down, event.key);
        if (event.down)
            down.push_back(event.key);
    }
    return down.empty();
}

bool got(const std::vector<SentKey> &events, int key)
{
    return std::any_of(events.begin(), events.end(),
                       [key](const SentKey &event) { return event.key == key && event.down; });
}
} // namespace

void test_stream_keyboard()
{
    ps5_controller_state_t controller{};
    controller.handle = -1; // no controller at all
    static ps5_physical_input_state_t input;
    keyboard_test = true;
    prosperolight::keyboard::last_used = false;
    assert(ps5_physical_input_init(&input, 1) == 0 && input.keyboard.opened == 1);
    const auto poll = [&](std::initializer_list<ps5_keyboard_state_t> samples)
    {
        typed = samples;
        ps5_physical_input_poll(&input, &controller);
    };
    std::vector<SentKey> all;
    const auto take = [&]
    {
        const std::vector<SentKey> events = sent_keys;
        all.insert(all.end(), events.begin(), events.end());
        sent_keys.clear();
        return events;
    };

    // Typing on the PC: presses and releases, with their modifiers.
    poll({keys_down(0, {kKeyA}), keys_down(0, {})});
    assert((take() == std::vector<SentKey>{{0x41, true, 0}, {0x41, false, 0}}));
    assert(prosperolight::keyboard::last_used);
    // The same keys with fewer modifiers are the PC's too.
    poll({keys_down(prosperolight::physical_input::kLeftControl, {kKeyS}), keys_down(0, {})});
    assert(got(take(), 0x53));

    // Ctrl+Alt+Shift+O opens the menu. The PC gets the modifiers, never the O, and
    // everything it holds is released while the user still holds the keys.
    poll({keys_down(kChord, {}), keys_down(kChord, {kKeyO})});
    assert(panel_open_now() && panel_model.s.kind == stream_panel::Kind::menu);
    assert(panel_model.s.key_names);
    assert(!got(take(), 0x4f) && nothing_down(all));
    poll({keys_down(kChord, {}), keys_down(0, {})});

    // The arrows move in it, and repeat while held although no controller sends samples.
    panel_model.s.selected = stream_panel::MenuKeyboard;
    poll({keys_down(0, {kRight})});
    assert(panel_model.s.selected == stream_panel::MenuMouse);
    poll({});
    assert(panel_model.s.selected == stream_panel::MenuMouse);
    panel_model.repeat_at = 0;
    poll({});
    assert(panel_model.s.selected == stream_panel::MenuKeyboard);
    poll({keys_down(0, {})});
    panel_model.repeat_at = 0;
    poll({});
    assert(panel_model.s.selected == stream_panel::MenuKeyboard);
    // A controller lying still does not stop the repeat of a held arrow.
    poll({keys_down(0, {kDown})});
    assert(panel_model.repeat_button == PS5_PAD_BUTTON_DOWN);
    ps5_controller_panel_input(&controller, controller.key_buttons, controller.key_buttons);
    assert(panel_model.repeat_button == PS5_PAD_BUTTON_DOWN);
    poll({keys_down(0, {})});

    // F1 opens the settings page, Esc goes back and then closes the menu. The Esc that
    // closes it, still down, is not the PC's; the next key is.
    poll({keys_down(0, {kF1}), keys_down(0, {})});
    assert(panel_model.s.kind == stream_panel::Kind::settings);
    poll({keys_down(0, {kEsc}), keys_down(0, {})});
    assert(panel_model.s.kind == stream_panel::Kind::menu);
    poll({keys_down(0, {kEsc})});
    assert(!panel_open_now() && !controller.keyboard_mode);
    poll({keys_down(0, {kEsc, kKeyA}), keys_down(0, {})});
    assert((take() == std::vector<SentKey>{{0x41, true, 0}, {0x41, false, 0}}));

    // The shortcut also closes it, and the controller's own way of closing it leaves
    // no key behind either.
    poll({keys_down(kChord, {kKeyO}), keys_down(0, {}), keys_down(kChord, {kKeyO}),
          keys_down(0, {})});
    assert(!panel_open_now() && !got(take(), 0x4f) && nothing_down(all));
    poll({keys_down(0, {kKeyA})});
    panel_show(&controller, stream_panel::Kind::menu);
    poll({});
    take();
    assert(nothing_down(all));
    panel_close(&controller);
    poll({keys_down(0, {kKeyA, kKeyS}), keys_down(0, {})});
    assert(!got(sent_keys, 0x41) && got(sent_keys, 0x53));
    take();

    // Ctrl+Alt+Shift+S changes the statistics view; the PC sees only the modifiers.
    hud_enabled = 0;
    poll({keys_down(kChord, {kKeyS}), keys_down(0, {})});
    assert(hud_enabled && !got(take(), 0x53) && nothing_down(all));
    hud_enabled = 0;

    // Unplugging, or the PS5's own screens, releases what the PC holds.
    ps5_keyboard_state_t taken = keys_down(0, {kKeyA});
    taken.intercepted = 1;
    poll({keys_down(0, {kKeyA}), taken});
    take();
    assert(nothing_down(all));
    poll({keys_down(0, {}), keys_down(0, {kKeyA}), ps5_keyboard_state_t{}});
    take();
    assert(nothing_down(all));

    // Keys in the menu count as input for "Disconnect when idle".
    auto &monitor = prosperolight::idle::monitor;
    panel_show(&controller, stream_panel::Kind::menu);
    monitor.start(10, 0);
    assert(monitor.tick(700000000) != 0);
    poll({keys_down(0, {kTab}), keys_down(0, {})});
    assert(monitor.tick(700000001) == 0);
    assert(panel_open_now()); // the key that keeps the stream does nothing else
    monitor.stop();

    // Ctrl+Alt+Shift+Q ends the stream from the menu as well, with nothing left down.
    poll({keys_down(kChord, {kKeyQ})});
    assert(controller.requested_stop);
    ps5_physical_input_stop(&input);
    assert(!got(take(), 0x51) && nothing_down(all));

    // While connecting it cancels; other keys are dropped, and so is what is still down
    // when the stream starts.
    panel_close(&controller);
    typed = {keys_down(0, {kEnter})};
    assert(!ps5_keyboard_cancels_connecting(&input));
    typed = {keys_down(kChord, {kKeyQ}), keys_down(kChord, {})};
    assert(ps5_keyboard_cancels_connecting(&input));
    typed = {keys_down(0, {}), keys_down(0, {kEnter})};
    assert(!ps5_keyboard_cancels_connecting(&input));
    poll({keys_down(0, {kEnter, kKeyA}), keys_down(0, {})});
    assert((take() == std::vector<SentKey>{{0x41, true, 0}, {0x41, false, 0}}));

    stream_panel::hide();
    prosperolight::keyboard::last_used = false;
    keyboard_test = false;
}
