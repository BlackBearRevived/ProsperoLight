/*
 * ps5-native-app-boilerplate - Exercise the primary pad's stream polling path.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define PROSPEROLIGHT_LAN_TELEMETRY 0
#define PROSPEROLIGHT_PERFORMANCE_DETAIL 1
#include "../src/moonlight_stream.cpp"
#include <cassert>

// The fixture stays in controller mode. Any keyboard or mouse output is a failure,
// except the movement of gyro aiming in its own test.
static bool gyro_test;
const char *gs_error;
static int gyro_dx, gyro_dy;
static std::atomic<int> bitrate_offer_result{0}, bitrate_requests{0}, http_interrupts{0};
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
    int LiSendKeyboardEvent2(short, char, char, char)
    {
        assert(false);
        return -1;
    }
    // The fixture never opens the PC commands page.
    int LiSendExecServerCmd(uint8_t)
    {
        assert(false);
        return -1;
    }
    uint16_t moonlight_config_host_port(const moonlight_config_host_t *host)
    {
        return host->http_port;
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
    // Automatic bitrate: on for this PC, lowers a stream that loses frames, and turning
    // it off brings the chosen bitrate back.
    panel_model.s.selected = stream_panel::SettingBitrateAuto;
    panel_settings_change(&state, 0);
    assert(panel_model.bitrate_auto &&
           prosperolight::host_preferences(&panel_model.bitrate_host, false).auto_bitrate);
    auto &feed = moonlight::auto_bitrate::feed;
    const int before = bitrate_requests;
    for (int second = 0; second < 5; ++second)
    {
        feed.frames += 60;
        feed.lost += 6;
        feed.kbps = 80000;
        ++feed.seconds;
        panel_bitrate_tick(&state);
    }
    bitrate_wait(state, [] { return !panel_model.bitrate.sending(); });
    assert(bitrate_requests == before + 1 && bitrate.shown == 100 && bitrate.applied < 100);
    assert(panel_model.s.bitrate == 100 && panel_model.s.bitrate_now == bitrate.applied);
    assert(moonlight::auto_bitrate::status().current == bitrate.applied);
    panel_settings_change(&state, 0);
    assert(!panel_model.bitrate_auto);
    bitrate_wait(state, [] { return panel_model.bitrate.applied == 100; });
    assert(bitrate_requests == before + 2 && moonlight::auto_bitrate::status().current == 0);
    assert(!prosperolight::host_preferences(&panel_model.bitrate_host, false).auto_bitrate);
    bitrate_requests = before;
    panel_model.s.selected = stream_panel::SettingBitrateSave;
    prosperolight::host_preferences_remove(panel_model.bitrate_host);
    // A lab session's settings are not saved.
    panel_model.bitrate_can_save = false;
    panel_settings_change(&state, 0);
    assert(!bitrate.save);
    assert(rmdir(folder) == 0);
    memcpy(storage::g_paths.config, saved_config, sizeof(saved_config));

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
