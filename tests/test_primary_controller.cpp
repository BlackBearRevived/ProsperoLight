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
static int gyro_dx, gyro_dy;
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
}
