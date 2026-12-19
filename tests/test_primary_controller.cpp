/*
 * ps5-native-app-boilerplate - Exercise the primary pad's stream polling path.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define PROSPEROLIGHT_LAN_TELEMETRY 0
#define PROSPEROLIGHT_PERFORMANCE_DETAIL 1
#include "../src/moonlight_stream.cpp"
#include <cassert>

// The fixture stays in controller mode. Any keyboard or mouse output is a failure.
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
    int LiSendMouseMoveEvent(short, short)
    {
        assert(false);
        return -1;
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
