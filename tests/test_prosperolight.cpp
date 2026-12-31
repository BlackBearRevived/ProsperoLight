/*
 * ps5-native-app-boilerplate / ProsperoLight - Stream shortcut tests.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "forwarded_launch.hpp"
#include "server_endpoint.h"
#include "host_session_exit.hpp"
#include "stream_reconnect.hpp"
#include "connecting_plate.hpp"
#include "lan_http_report.hpp"
#include "native_agc_output.hpp"
#include "moonlight_stream_input.hpp"
#include "moonlight_gyro_mouse.hpp"
#include "moonlight_touchpad_mouse.hpp"
#include "ps5_audio_layout.hpp"
#include "moonlight_stream_keyboard.hpp"
#include "idle_disconnect.hpp"
#include "stream_panel.hpp"
#include "host_commands.hpp"
#include "bitrate_preset.hpp"
#include "bitrate_suggestion.hpp"
#include "network_test.hpp"
#include "moonlight_config.hpp"
#include "app_storage.hpp"
#include "mdns_packet.h"
#include "moonlight_discovery.hpp"
#include "moonlight_health.hpp"
#include "moonlight_wol.hpp"
#include "keyboard_control.hpp"
#include "moonlight_physical_input.hpp"
#include "moonlight_performance.hpp"
#include "decoder_overload.hpp"
#include "capture_latency.hpp"
#include "display_wait.hpp"
#include "refresh_wait.hpp"
#include "loss_recovery.hpp"
#include "moonlight_pipeline.hpp"
#include "moonlight_tuning.hpp"
#include "ps5_imports.hpp"
#include "stream_overlay.hpp"
#include "text_sender.hpp"
#include "speaker_preferences.hpp"
#include "battery_preferences.hpp"
#include "mic_preferences.hpp"
#include "ControllerDualSenseAudio.h"
#include "ControllerMic.h"
#include "ps5_battery_report.hpp"
#include "hdr_tone_mapping.hpp"
#include "video_calibration.hpp"

#include <thread>
#include <set>
#include <mutex>
#include <fstream>
#include <atomic>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include <unistd.h>

TEST(DisplayWait, UnpacedGivesAWaitingPictureUpForANewerFrame)
{
    using moonlight::DisplayPause;
    using moonlight::DisplayWait;
    unsigned asked = 0, paused = 0;
    // A free display image is taken at once, even with a newer frame queued: skipping
    // here would let a steady stream of frames keep the display from being updated.
    EXPECT_EQ(moonlight::wait_for_display(
                  true, [&] { return ++asked == 1; },
                  [&]
                  {
                      ++paused;
                      return DisplayPause{true, true};
                  }),
              DisplayWait::acquired);
    EXPECT_EQ(asked, 1u);
    EXPECT_EQ(paused, 0u);

    // The newer frame arrives during the third pause and is decoded without
    // asking for the display again.
    asked = paused = 0;
    const auto refuse = [&]
    {
        ++asked;
        return false;
    };
    EXPECT_EQ(moonlight::wait_for_display(true, refuse,
                                          [&] { return DisplayPause{true, ++paused == 3}; }),
              DisplayWait::superseded);
    EXPECT_EQ(asked, 3u);
}

TEST(DisplayWait, PacedKeepsItsPictureAndEveryModeStops)
{
    using moonlight::DisplayPause;
    using moonlight::DisplayWait;
    // Which paced pictures are skipped is the pacing policy's choice.
    unsigned asked = 0;
    EXPECT_EQ(moonlight::wait_for_display(
                  false, [&] { return ++asked == 4; }, [] { return DisplayPause{true, true}; }),
              DisplayWait::acquired);
    EXPECT_EQ(asked, 4u);
    for (const bool newest_only : {false, true})
    {
        unsigned paused = 0;
        EXPECT_EQ(moonlight::wait_for_display(
                      newest_only, [] { return false; },
                      [&] { return DisplayPause{++paused < 2, paused == 2}; }),
                  DisplayWait::stopped);
        EXPECT_EQ(paused, 2u);
    }
}

TEST(Performance, SliceHeadersAreCountedWithoutReadingTruncatedNals)
{
    const uint8_t h264[] = {0, 0, 0, 1, 0x67, 0x42, 0, 0, 1, 0x65, 0x80, 0, 0, 1, 0x41, 0x80};
    EXPECT_EQ(moonlight::count_video_slices(h264, sizeof(h264), false), 2u);
    const uint8_t hevc[] = {0, 0, 1, 0x40, 1, 0, 0, 0, 1, 0x26, 1, 0x80, 0, 0, 1, 0x02, 1, 0};
    EXPECT_EQ(moonlight::count_video_slices(hevc, sizeof(hevc), true), 2u);
    EXPECT_EQ(moonlight::count_video_slices(nullptr, 99, true), 0u);
    EXPECT_EQ(moonlight::count_video_slices(hevc + 13, 3, true), 0u);
}

TEST(Performance, InputPollSubtractsWorkAndYieldsAfterAnOverrun)
{
    EXPECT_EQ(moonlight::input_poll_delay(100, 600, 2000), 1500u);
    EXPECT_EQ(moonlight::input_poll_delay(100, 5000, 2000), 100u);
    EXPECT_EQ(moonlight::input_poll_delay(100, 50, 2000), 2000u);
}

// The detailed overlay draws exactly the formatted rows, in order, as visible ink
// inside a surface the size it reports.
static void expect_hud_draws(const native_agc_metrics_t &metrics, int hdr)
{
    stream_overlay::HudLines lines;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, hdr);
    std::vector<uint8_t> surface(OVERLAY_SURFACE_BYTES, 0);
    stream_overlay::refresh_hud_surface(surface.data(), &metrics, 1920, 1080, 1920, 1080, 6000,
                                        hdr);
    const auto &hud = stream_overlay::hud;
    ASSERT_EQ(hud.lines, HUD_LINE_COUNT);
    for (unsigned row = 0; row < HUD_LINE_COUNT; ++row)
        EXPECT_STREQ(hud.text[row], lines[row]) << "row " << row;
    ASSERT_GT(hud.width, 0u);
    ASSERT_GT(hud.height, 0u);
    EXPECT_EQ(hud.width % 16u, 0u);
    EXPECT_EQ(hud.height % 2u, 0u);
    EXPECT_LE(hud.height, stream_overlay::kHudMaxHeight);
    ASSERT_LE(size_t(hud.width) * hud.height * 3u / 2u, surface.size());
    EXPECT_EQ(hud.anchor, stream_overlay::Anchor::top_left);
    // The card's background with text brighter than it.
    const uint8_t background = stream_overlay::overlay_yuv(stream_overlay::palette::hud, hdr).y;
    const size_t luma = size_t(hud.width) * hud.height;
    EXPECT_EQ(surface[luma - 1u], background);
    EXPECT_GT(std::count_if(surface.begin(), surface.begin() + luma,
                            [&](uint8_t y) { return y > background + 60u; }),
              1000);
}

#if PROSPEROLIGHT_UPSCALE
TEST(Performance, HudFitsEveryUpscalingRowAtEverySize)
{
    native_agc_metrics_t metrics{};
    metrics.video_codec = 1;
    metrics.rendering_fps_x100 = 5994;
    metrics.upscale = {UpscaleProfile::Ls1Performance, 100, 1, 1, 12345, 12345, 5994};
    metrics.capture = {60, 18400, 450, 5100, 4200, 3100, 6000};
    const auto base_height = [&]
    {
        return stream_overlay::hud_card(nullptr, &metrics, 0, stream_overlay::kHudScale[0],
                                        stream_overlay::kHudCardWidth);
    };
    for (unsigned size = 0; size < stream_panel::StatisticsSizeCount; ++size)
    {
        SCOPED_TRACE(size);
        stream_panel::set_statistics_layout(stream_panel::StatisticsDetailed, uint8_t(size));
        expect_hud_draws(metrics, 0);
        // A larger size falls back to a smaller one. The smallest must hold every row.
        EXPECT_LE(base_height(), float(stream_overlay::kHudMaxHeight));
    }
    stream_panel::set_statistics_layout(stream_panel::StatisticsDetailed,
                                        stream_panel::StatisticsSmall);
    const float full = base_height();
    metrics.upscale = {};
    EXPECT_GT(full, base_height());
}
#endif

TEST(Performance, HudShowsRequestedHostRateOnlyWhenMatching)
{
    char line[256];
    stream_overlay::format_host_mode(line, sizeof(line), {2560, 1440, 119880, true});
    EXPECT_STREQ(line, "Host mode: 2560x1440 @ 119.88 (matched)");
    stream_overlay::format_host_mode(line, sizeof(line), {1920, 1080, 59940, true});
    EXPECT_STREQ(line, "Host mode: 1920x1080 @ 59.94 (matched)");
    stream_overlay::format_host_mode(line, sizeof(line), {3840, 2160, 120, true});
    EXPECT_STREQ(line, "Host mode: 3840x2160 @ 120 (matched)");
    stream_overlay::format_host_mode(line, sizeof(line), {3840, 2160, 120, false});
    EXPECT_STREQ(line, "");
    stream_overlay::host_mode = {2560, 1440, 119880, true};
    expect_hud_draws({}, 1);
    stream_overlay::host_mode = {};
}

TEST(VideoOut, HdrStatusNeedsSuccessfulEvidence)
{
    using namespace prosperolight::hdr;
    OutputStatus sample{7, 0, 2, 1, 13, 0xb00000000ULL};
    EXPECT_EQ(sample.signal(), Signal::Sdr);
    sample.range = 0;
    EXPECT_EQ(sample.signal(), Signal::Unknown);
    sample.flags |= 1;
    EXPECT_EQ(sample.signal(), Signal::Hdr);
    sample.flags = 0;
    sample.range = 2;
    EXPECT_EQ(sample.signal(), Signal::Hdr);
    sample.rc = -1;
    EXPECT_EQ(sample.signal(), Signal::Unknown);
    sample.rc = 0;
    sample.handle = -1;
    EXPECT_EQ(sample.signal(), Signal::Unknown);
}

TEST(VideoOut, PersistentSdrRetriesOnceAndContinues)
{
    using namespace prosperolight::hdr;
    using Action = OutputMonitor::Action;
    OutputMonitor monitor;
    OutputStatus sample{7, 0, 2, 1, 13};
    for (uint64_t i = 0; i < 4; i++)
        EXPECT_EQ(monitor.observe(i * 1000000, sample), Action::None);
    EXPECT_FALSE(monitor.due(3999999));
    EXPECT_EQ(monitor.observe(4000000, sample), Action::Retry);
    EXPECT_EQ(monitor.signal(), Signal::Sdr);
    EXPECT_EQ(monitor.observe(5000000, sample), Action::None);
    EXPECT_EQ(monitor.observe(6000000, sample), Action::Continue);
    EXPECT_EQ(monitor.signal(), Signal::Sdr);
    for (uint64_t i = 7; i < 60; i++)
        EXPECT_EQ(monitor.observe(i * 1000000, sample), Action::None);
    sample.range = 2;
    EXPECT_EQ(monitor.observe(60000000, sample), Action::Recovered);
    EXPECT_EQ(monitor.signal(), Signal::Hdr);
    sample.range = 1;
    EXPECT_EQ(monitor.observe(61000000, sample), Action::None);
    EXPECT_EQ(monitor.observe(62000000, sample), Action::Continue);
}

TEST(VideoOut, MissingQueriesAndModeChangesBreakSdrStreak)
{
    using namespace prosperolight::hdr;
    using Action = OutputMonitor::Action;
    OutputMonitor monitor;
    OutputStatus sample{7, 0, 2, 1, 3};
    for (uint64_t i = 0; i < 60; i++)
    {
        sample.rc = i % 2 == 0 ? -1 : 0;
        EXPECT_EQ(monitor.observe(i * 1000000, sample), Action::None);
        EXPECT_EQ(monitor.signal(), Signal::Unknown);
    }
    sample.refresh = 13;
    EXPECT_EQ(monitor.observe(60000000, sample), Action::None);
    EXPECT_EQ(monitor.observe(63000000, sample), Action::None);
    sample.handle = 8;
    EXPECT_EQ(monitor.observe(64000000, sample), Action::None);
    sample.range = 2;
    EXPECT_EQ(monitor.observe(65000000, sample), Action::None);
    EXPECT_EQ(monitor.signal(), Signal::Hdr);
}

TEST(Performance, HdrStreamAndOutputAreSeparate)
{
    native_agc_metrics_t metrics{};
    metrics.display_signal = prosperolight::hdr::Signal::Sdr;
    metrics.bit_depth = 10;
    metrics.video_codec = 1;
    expect_hud_draws(metrics, 1);
    EXPECT_NE(std::strstr(stream_overlay::hud.text[0], "10-bit HDR"), nullptr);
    EXPECT_NE(std::strstr(stream_overlay::hud.text[1], "TV SDR"), nullptr);
    metrics.display_signal = prosperolight::hdr::Signal::Unknown;
    metrics.video_codec = 2;
    expect_hud_draws(metrics, 1);
    EXPECT_NE(std::strstr(stream_overlay::hud.text[1], "TV ?"), nullptr);
    metrics.display_signal = prosperolight::hdr::Signal::Hdr;
    expect_hud_draws(metrics, 1);
    EXPECT_NE(std::strstr(stream_overlay::hud.text[1], "TV HDR"), nullptr);
}

TEST(Performance, HudShowsTheAddressFamily)
{
    native_agc_metrics_t metrics{};
    metrics.rtt_valid = true;
    metrics.rtt_ms = 1000;
    metrics.rtt_variance_ms = 100;
    stream_overlay::address_family = "IPv6";
    expect_hud_draws(metrics, 1);
    EXPECT_NE(std::strstr(stream_overlay::hud.text[3], "RTT 1000 ms +-100 | IPv6 | "), nullptr);
    stream_overlay::address_family = "";
    expect_hud_draws(metrics, 1);
    EXPECT_EQ(std::strstr(stream_overlay::hud.text[3], "IPv"), nullptr);
}

TEST(Performance, HudRendersStreamBitratePacketAndPresentationMetrics)
{
    native_agc_metrics_t metrics{};
    metrics.video_codec = 1;
    metrics.bitrate_kbps = 82400;
    metrics.peak_bitrate_kbps = 91300;
    metrics.packets_per_second_x100 = 1234500;
    metrics.fec_recovered_packets = 42;
    metrics.fec_failed_packets = 3;
    metrics.invalid_packets = 1;
    metrics.reassembly_samples = 7;
    metrics.reassembly_average_us = 4100;
    metrics.reassembly_max_us = 9800;
    metrics.queue_delay_average_us = 1200;
    metrics.queue_delay_max_us = 4300;
    metrics.render_average_us = 2310;
    metrics.render_max_us = 8700;
    metrics.present_wait_average_us = 430;
    metrics.present_wait_max_us = 2020;
    metrics.pacing_reserve_us = 1000;

    stream_overlay::HudLines lines;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[3], "Net     RTT N/A | 82.4 Mbps (peak 91.3) | 12.34K pkt/s");
    EXPECT_STREQ(lines[4], "Loss 60s frames lost 0.00% | FEC fixed 42 failed 3 | invalid 1");
    EXPECT_STREQ(lines[8], "Arrive  reassembly 4.10 ms avg | 9.80 max");
    EXPECT_STREQ(lines[9], "Queue   0 frames | 1.20 ms avg | 4.30 max");
    EXPECT_STREQ(lines[10],
                 "Present submit 2.31/8.70 ms | wait 0.43/2.02 ms (avg/max) | reserve 1.00 ms");
    expect_hud_draws(metrics, 0);
    expect_hud_draws(metrics, 1);
}

TEST(Performance, HudRendersReassemblyTimingWhenSamplesExist)
{
    native_agc_metrics_t metrics{};
    stream_overlay::HudLines lines;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    // Zero samples render N/A, not a 0.00 ms figure.
    EXPECT_STREQ(lines[8], "Arrive  reassembly N/A");
    EXPECT_STREQ(lines[7], "Host    processing N/A");
    expect_hud_draws(metrics, 0);

    metrics.reassembly_samples = 3;
    metrics.reassembly_average_us = 4250;
    metrics.reassembly_max_us = 9100;
    metrics.host_latency_samples = 60;
    metrics.host_average_tenths_ms = 16;
    metrics.host_min_tenths_ms = 9;
    metrics.host_max_tenths_ms = 123;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[8], "Arrive  reassembly 4.25 ms avg | 9.10 max");
    EXPECT_STREQ(lines[7], "Host    processing 1.6 ms avg | 0.9 min | 12.3 max");
    expect_hud_draws(metrics, 0);
}

TEST(Performance, HudPyroWaveDropsNameTheirMinute)
{
    native_agc_metrics_t metrics{};
    metrics.video_codec = 2;
    metrics.not_displayed_percent_x100 = 250;
    metrics.rejected_frames = 3;
    metrics.partial_frames = 1;
    metrics.flip_errors = 2;
    stream_overlay::HudLines lines;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[6], "Drops   never shown 2.50% | 60s rejected 3 partial 1 bad flips 2");
    metrics.video_codec = 1;
    metrics.decoder_drop_percent_x100 = 125;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[6], "Drops   never shown 2.50% | decoder backlog 1.25%");
}

TEST(Performance, SampleWindowReportsTheLastFullSecond)
{
    moonlight::SampleWindow window;
    window.add(1000000, 20);
    window.add(1400000, 10);
    // The first second is still open.
    EXPECT_EQ(window.last_count, 0u);
    window.add(2000000, 30);
    EXPECT_EQ(window.last_count, 3u);
    EXPECT_EQ(window.last_min, 10u);
    EXPECT_EQ(window.last_max, 30u);
    EXPECT_EQ(window.last_average, 20u);
    // A spike leaves the figures once the next second closes.
    window.add(2500000, 5);
    window.add(3000000, 7);
    EXPECT_EQ(window.last_count, 2u);
    EXPECT_EQ(window.last_min, 5u);
    EXPECT_EQ(window.last_max, 7u);
    EXPECT_EQ(window.last_average, 6u);
    // A clock that goes backwards opens a new window without publishing.
    window.add(100, 50);
    EXPECT_EQ(window.last_max, 7u);
}

TEST(Performance, HudNamesNominalModeOnlyWhenItDiffersFromMeasuredRate)
{
    native_agc_metrics_t metrics{};
    metrics.video_codec = 2;
    stream_overlay::HudLines lines;

    // Within 1 Hz of the measured rate: no mode suffix.
    metrics.mode_refresh_x100 = 6000;
    stream_overlay::format_hud_lines(lines, &metrics, 3840, 2160, 3840, 2160, 6078, 0);
    EXPECT_EQ(nullptr, std::strstr(lines[1], "(mode"));

    // VRR at 60 FPS inside the 119.88 Hz mode: the suffix appears.
    metrics.mode_refresh_x100 = 11988;
    stream_overlay::format_hud_lines(lines, &metrics, 3840, 2160, 3840, 2160, 6078, 0);
    EXPECT_NE(nullptr, std::strstr(lines[1], "60.78 Hz (mode 119.88)"));
}

TEST(Performance, HudLatencyEstimateSumsMeasuredStages)
{
    native_agc_metrics_t metrics{};
    metrics.decode_average_us = 380;
    metrics.queue_delay_average_us = 70;
    metrics.present_wait_average_us = 2020;
    metrics.render_average_us = 160;
    // Missing samples contribute nothing.
    metrics.host_average_tenths_ms = 16;
    metrics.reassembly_average_us = 8010;
    metrics.rtt_ms = 1;
    EXPECT_EQ(stream_overlay::hud_pipeline_estimate_us(&metrics), 2630u);

    metrics.host_latency_samples = 60;
    metrics.reassembly_samples = 60;
    metrics.rtt_valid = 1;
    EXPECT_EQ(stream_overlay::hud_pipeline_estimate_us(&metrics), 2630u + 1600u + 8010u + 500u);
}

TEST(CaptureLatency, SplitsTheDelayIntoStagesThatAddUp)
{
    // The PC's clock is 1 s ahead: captured at 2.000 s on the console's clock.
    const auto origin = moonlight::capture_origin(3000000, 50, -1000000, 400, 1);
    EXPECT_EQ(origin.captured_us, 2000000u);
    EXPECT_EQ(origin.host_us, 5000u);
    moonlight::CaptureLatency latency;
    EXPECT_EQ(latency.current(2020000).samples, 0u);
    for (uint64_t i = 0; i <= 60; ++i)
    {
        auto frame = origin;
        frame.captured_us += i * 16667;
        const uint64_t at = frame.captured_us;
        EXPECT_TRUE(latency.add(frame, at + 9000, at + 12000, at + 18000, 100));
    }
    const auto delay = latency.current(3020000);
    EXPECT_EQ(delay.samples, 61u);
    EXPECT_EQ(delay.total_us, 18000u);
    EXPECT_EQ(delay.uncertainty_us, 500u);
    EXPECT_EQ(delay.pc_us, 5000u);
    EXPECT_EQ(delay.network_us, 4000u);
    EXPECT_EQ(delay.decode_us, 3000u);
    EXPECT_EQ(delay.wait_us, 6000u);
    EXPECT_EQ(latency.total.count, 61u);
    // No new measurement: the number leaves the screen.
    EXPECT_EQ(latency.current(5100000).samples, 0u);
}

TEST(CaptureLatency, MeasuresNothingWithoutReliableClocks)
{
    using moonlight::capture_origin;
    EXPECT_EQ(capture_origin(0, 50, 0, 400, 0).captured_us, 0u);        // no capture time
    EXPECT_EQ(capture_origin(3000000, 0, 0, 400, 0).captured_us, 0u);   // no share of the PC
    EXPECT_EQ(capture_origin(1000, 50, -2000, 400, 0).captured_us, 0u); // before the epoch
    EXPECT_EQ(
        capture_origin(3000000, 50, 0, moonlight::kCaptureMaxUncertaintyUs + 1, 0).captured_us, 0u);

    moonlight::CaptureLatency latency;
    EXPECT_FALSE(latency.add({}, 1, 2, 3));
    EXPECT_EQ(latency.rejected, 0u);
    const moonlight::CaptureOrigin origin{1000000, 5000, 400, 0};
    EXPECT_FALSE(latency.add(origin, 999999, 1010000, 1020000));  // arrived before its capture
    EXPECT_FALSE(latency.add(origin, 1004000, 1010000, 1020000)); // before the PC sent it
    EXPECT_FALSE(latency.add(origin, 1009000, 1008000, 1020000));
    EXPECT_FALSE(latency.add(origin, 1009000, 1010000, 1009999));
    EXPECT_FALSE(latency.add(origin, 1009000, 1010000, 7000000));
    EXPECT_FALSE(latency.add(origin, 1009000, 1010000, 1040000, 20000));
    EXPECT_EQ(latency.rejected, 6u);
    EXPECT_EQ(latency.total.count, 0u);
    // Within the uncertainty the network took no time, and the parts still add up.
    EXPECT_TRUE(latency.add(origin, 1004700, 1010000, 1020000));
    EXPECT_EQ(latency.network.total_us, 0u);
    EXPECT_EQ(latency.pc.total_us, 4700u);
}

TEST(CaptureLatency, DoesNotAverageAcrossAClockStep)
{
    moonlight::CaptureLatency latency;
    const auto add = [&](uint64_t at, uint64_t generation, uint64_t network)
    {
        return latency.add({at, 1000, 100, generation}, at + 1000 + network, at + 2000 + network,
                           at + 3000 + network);
    };
    for (uint64_t at = 1000000; at <= 2000000; at += 100000)
        EXPECT_TRUE(add(at, 0, 1000));
    EXPECT_EQ(latency.current(2100000).total_us, 4000u);
    EXPECT_TRUE(add(2100000, 1, 5000));
    EXPECT_EQ(latency.current(2110000).samples, 0u);
    for (uint64_t at = 2200000; at <= 3100000; at += 100000)
        EXPECT_TRUE(add(at, 1, 5000));
    EXPECT_EQ(latency.current(3110000).total_us, 8000u);
}

TEST(CaptureLatency, PolledFlipsCarryTheTimeBetweenPolls)
{
    moonlight::CaptureLatency latency;
    moonlight::CaptureFlips flips;
    const auto submit = [&](int frame, uint64_t argument, uint64_t at)
    {
        moonlight::CaptureFlips::Picture picture;
        picture.origin = {at - 12000, 4000, 300, 0};
        picture.frame = frame;
        picture.arrived_us = at - 6000;
        picture.image_wait_us = 2500;
        picture.argument = argument;
        picture.after_us = at;
        flips.submitted(picture);
    };
    EXPECT_FALSE(flips.waiting(1000000));
    submit(1, 10, 1000000);
    // Of the 2.5 ms waiting for a display image, 1 ms was the decode's own.
    flips.ready(1, 999000, 1000);
    EXPECT_TRUE(flips.waiting(1000100));
    flips.observe(UINT64_MAX, 1003000, latency); // nothing shown yet
    flips.observe(9, 1004000, latency);
    EXPECT_EQ(latency.total.count, 0u);
    flips.observe(10, 1004200, latency);
    EXPECT_FALSE(flips.waiting(1004300));
    ASSERT_EQ(latency.total.count, 1u);
    EXPECT_EQ(latency.total.total_us, 16100u);
    EXPECT_EQ(latency.uncertainty.total_us, 400u);
    EXPECT_EQ(latency.decode.total_us, 3500u);
    EXPECT_EQ(latency.wait.total_us, 6600u);

    // A picture whose GPU work was never seen finished is not measured.
    submit(2, 11, 2000000);
    flips.observe(11, 2001000, latency);
    EXPECT_EQ(latency.total.count, 1u);
    // A flip that never comes stops the polling. Neither do unmeasured frames start it.
    submit(3, 12, 3000000);
    EXPECT_TRUE(flips.waiting(3049999));
    EXPECT_FALSE(flips.waiting(3050000));
    moonlight::CaptureFlips unsupported;
    unsupported.submitted({});
    EXPECT_FALSE(unsupported.waiting(0));
    // More pictures than it holds: the oldest gives way.
    for (int i = 0; i < 9; ++i)
    {
        submit(4 + i, 13 + uint64_t(i), 4000000 + uint64_t(i) * 1000);
        flips.ready(4 + i, 4000000 + uint64_t(i) * 1000, 5000);
    }
    flips.observe(21, 4009000, latency);
    EXPECT_EQ(latency.total.count, 5u);
}

TEST(CaptureLatency, HudRowAppearsOnlyWithAMeasurement)
{
    native_agc_metrics_t metrics{};
    stream_overlay::HudLines lines;
    const auto height = [&]
    {
        return stream_overlay::hud_card(nullptr, &metrics, 0, stream_overlay::kHudScale[0],
                                        stream_overlay::kHudCardWidth);
    };
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[12], "");
    expect_hud_draws(metrics, 0);
    const float without = height();

    metrics.capture = {60, 18400, 450, 5100, 4200, 3100, 6000};
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[12], "Capture 18.40 ms +-0.45 | PC 5.10 | network 4.20 | decode 3.10 | "
                            "wait 6.00");
    expect_hud_draws(metrics, 0);
    expect_hud_draws(metrics, 1);
    EXPECT_GT(height(), without);
    EXPECT_LE(height(), float(stream_overlay::kHudMaxHeight));
    // The text says what the number leaves out.
    EXPECT_NE(nullptr, std::strstr(stream_overlay::kHudCaptureNote, "TV's own processing"));
    EXPECT_NE(nullptr, std::strstr(stream_overlay::kHudCaptureNote, "input delay"));
}

TEST(Performance, CompactHudShowsBitrateHostEncodeAndTotalLatency)
{
    native_agc_metrics_t metrics{};
    metrics.video_codec = 2;
    metrics.rendering_fps_x100 = 12000;
    metrics.bitrate_kbps = 937000;
    metrics.decode_average_us = 380;
    metrics.queue_delay_average_us = 70;
    metrics.present_wait_average_us = 2020;
    metrics.render_average_us = 160;
    metrics.host_average_tenths_ms = 16;
    metrics.reassembly_average_us = 8010;
    metrics.rtt_ms = 1;
    char line[112];
    // Before any host sample or RTT, those parts say so and stay out of the total.
    stream_overlay::format_compact_line(line, sizeof(line), &metrics, 2160, 1);
    EXPECT_STREQ(line, "120.0 FPS  2160p PyroWave HDR  937.0 Mbps  total 2.6 ms: enc N/A dec 0.3 "
                       "RTT N/A  loss 0.00%");

    metrics.host_latency_samples = 60;
    metrics.reassembly_samples = 60;
    metrics.rtt_valid = 1;
    stream_overlay::format_compact_line(line, sizeof(line), &metrics, 2160, 1);
    EXPECT_STREQ(line, "120.0 FPS  2160p PyroWave HDR  937.0 Mbps  total 12.7 ms: enc 1.6 "
                       "dec 0.3 RTT 1  loss 0.00%");

    // A wide line still fits the medium size within the overlay's maximum width.
    metrics.rendering_fps_x100 = 14400;
    metrics.bitrate_kbps = 1250000;
    metrics.host_average_tenths_ms = 123;
    metrics.decode_average_us = 4500;
    metrics.rtt_ms = 12;
    metrics.network_drop_percent_x100 = 123;
    stream_overlay::format_compact_line(line, sizeof(line), &metrics, 2160, 1);
    const uint32_t glyph = stream_overlay::kHudCompactGlyph[1];
    EXPECT_LE(stream_overlay::overlay_text_columns(line) * glyph + glyph * 16u / 10u * 2u,
              stream_overlay::kHudMaxWidth)
        << line;
}

TEST(Performance, HudShowsVrrCadenceOnlyWhileVrrIsActive)
{
    native_agc_metrics_t metrics{};
    metrics.video_codec = 2;
    metrics.pacing_mode = 2;
    metrics.vrr_profile = 1;
    metrics.vrr_repeat_factor = 3;
    metrics.vrr_target_x100 = 9000;
    stream_overlay::HudLines lines;
    stream_overlay::format_hud_lines(lines, &metrics, 3840, 2160, 3840, 2160, 9000, 0);
    EXPECT_EQ(nullptr, std::strstr(lines[1], "3x 90.00 Hz"));
    EXPECT_NE(nullptr, std::strstr(lines[1], "(VRR refused)"));

    metrics.vrr_api_active = 1;
    stream_overlay::format_hud_lines(lines, &metrics, 3840, 2160, 3840, 2160, 9000, 0);
    EXPECT_NE(nullptr, std::strstr(lines[1], "Paced+VRR Low Latency | 3x 90.00 Hz"));
}

TEST(Performance, HudRowsFitTheOverlayWithWorstCaseValues)
{
    native_agc_metrics_t metrics{};
    metrics.vsync_enabled = 1;
    metrics.rtt_valid = 1;
    metrics.rtt_ms = metrics.rtt_variance_ms = 9999;
    metrics.host_latency_samples = 1;
    metrics.host_average_tenths_ms = metrics.host_min_tenths_ms = metrics.host_max_tenths_ms =
        65535;
    metrics.reassembly_samples = 1;
    metrics.incoming_fps_x100 = metrics.received_fps_x100 = metrics.decoded_fps_x100 =
        metrics.rendering_fps_x100 = metrics.scanout_fps_x100 = 99999;
    metrics.not_displayed_percent_x100 = UINT32_MAX;
    metrics.bit_depth = 10;
    metrics.bitrate_kbps = metrics.peak_bitrate_kbps = 9999999;
    metrics.packets_per_second_x100 = 99999999;
    metrics.network_drop_percent_x100 = metrics.decoder_drop_percent_x100 = 10000;
    metrics.slices_observed = metrics.slices_requested = 99;
    metrics.pipeline_depth = 9;
    metrics.decoder_cores = 16;
    metrics.decoder_load_permille = 9999;
    metrics.pending_frames = 99;
    metrics.mode_refresh_x100 = 24000;
    metrics.vrr_profile = 2;
    metrics.vrr_repeat_factor = 99;
    metrics.vrr_target_x100 = 24000;
    // Session counters and stalls as large as any type allows.
    metrics.lost_packets = metrics.fec_recovered_packets = metrics.fec_failed_packets =
        metrics.invalid_packets = metrics.flip_errors = UINT64_MAX;
    metrics.rejected_frames = metrics.partial_frames = metrics.not_displayed = UINT32_MAX;
    metrics.decode_average_us = metrics.decode_p95_us = metrics.queue_delay_average_us =
        metrics.queue_delay_max_us = metrics.reassembly_average_us = metrics.reassembly_max_us =
            metrics.render_average_us = metrics.render_max_us = metrics.present_wait_average_us =
                metrics.present_wait_max_us = metrics.pacing_reserve_us = UINT64_MAX / 8u;
    metrics.capture = {1, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX};

    stream_overlay::HudLines lines;
    for (uint32_t codec = 0; codec < 3u; ++codec)
        for (uint32_t pacing = 0; pacing < 3u; ++pacing)
            for (uint32_t vrr = 0; vrr < 2u; ++vrr)
            {
                metrics.video_codec = codec;
                // Only PyroWave negotiates 4:4:4 (resolve_stream_profile).
                metrics.chroma_444 = codec == 2u;
                metrics.pacing_mode = pacing;
                metrics.vrr_api_active = vrr;
                stream_overlay::format_hud_lines(lines, &metrics, 7680, 4320, 3840, 2160, 11988, 1);
                for (unsigned row = 0; row < HUD_LINE_COUNT; ++row)
                    EXPECT_LE(std::strlen(lines[row]), size_t(HUD_TEXT_COLUMNS))
                        << "codec " << codec << " pacing " << pacing << " vrr " << vrr << ": "
                        << lines[row];
            }
}

TEST(Performance, HudNamesCodecBitDepthAndChroma)
{
    native_agc_metrics_t metrics{};
    stream_overlay::HudLines lines;

    metrics.video_codec = 1;
    metrics.bit_depth = 8;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_NE(nullptr, std::strstr(lines[0], "1920x1080 HEVC | host"));

    metrics.bit_depth = 10;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 1);
    EXPECT_NE(nullptr, std::strstr(lines[0], "HEVC 10-bit HDR | host"));
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_NE(nullptr, std::strstr(lines[0], "HEVC 10-bit SDR | host"));

    metrics.video_codec = 2;
    metrics.chroma_444 = 1;
    stream_overlay::format_hud_lines(lines, &metrics, 3840, 2160, 3840, 2160, 6000, 1);
    EXPECT_NE(nullptr, std::strstr(lines[0], "PyroWave 4:4:4 10-bit HDR | host"));
}

TEST(Performance, HudSeparatesHostAndReceivedFrameRates)
{
    native_agc_metrics_t metrics{};
    metrics.incoming_fps_x100 = 6000;
    metrics.received_fps_x100 = 5712;
    stream_overlay::HudLines lines;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_NE(nullptr, std::strstr(lines[0], "host 60.00 fps"));
    EXPECT_NE(nullptr, std::strstr(lines[2], "Frames  net 57.12 |"));
}

TEST(Performance, HudShowsNeverShownFramesAsAShare)
{
    native_agc_metrics_t metrics{};
    metrics.not_displayed = 12345;
    metrics.not_displayed_percent_x100 = 250;
    stream_overlay::HudLines lines;
    for (uint32_t codec = 0; codec < 3u; ++codec)
    {
        metrics.video_codec = codec;
        stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
        EXPECT_NE(nullptr, std::strstr(lines[6], "Drops   never shown 2.50% |")) << lines[6];
    }
    metrics.not_displayed_percent_x100 = 20000;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_NE(nullptr, std::strstr(lines[6], "never shown 100.00%"));
}

TEST(Performance, ShareWindowReportsTheLastFullSecond)
{
    moonlight::ShareWindow share;
    EXPECT_FALSE(share.update(1000000, 10, 100));
    EXPECT_FALSE(share.update(1500000, 12, 130));
    // 5 of 100 new frames in the window.
    EXPECT_TRUE(share.update(2000000, 15, 200));
    EXPECT_EQ(share.percent_x100, 500u);
    // A part that outgrows its whole (frames from the window before) caps at 100%.
    EXPECT_TRUE(share.update(3000000, 25, 205));
    EXPECT_EQ(share.percent_x100, 10000u);
    // No new frames: 0%, not a division by zero.
    EXPECT_TRUE(share.update(4000000, 25, 205));
    EXPECT_EQ(share.percent_x100, 0u);
    // A reset counter starts a new window.
    EXPECT_FALSE(share.update(5000000, 0, 0));
    EXPECT_EQ(share.percent_x100, 0u);

    EXPECT_EQ(moonlight::share_percent_x100(1, 3), 3333u);
    EXPECT_EQ(moonlight::share_percent_x100(4, 0), 0u);
}

TEST(Performance, RecentCountKeepsTheLastMinute)
{
    moonlight::RecentCount recent;
    recent.update(0, 100);
    EXPECT_EQ(recent.total(), 0u);
    // Growth inside the first second waits for the second to end.
    recent.update(500000, 103);
    EXPECT_EQ(recent.total(), 0u);
    recent.update(1000000, 105);
    EXPECT_EQ(recent.total(), 5u);
    recent.update(2000000, 107);
    EXPECT_EQ(recent.total(), 7u);
    // Each one-second step stays for 60 seconds, then leaves the total.
    recent.update(60000000, 107);
    EXPECT_EQ(recent.total(), 7u);
    recent.update(61000000, 107);
    EXPECT_EQ(recent.total(), 2u);
    recent.update(62000000, 107);
    EXPECT_EQ(recent.total(), 0u);
    // A long gap ages everything out but keeps the growth seen at its end.
    recent.update(63000000, 110);
    recent.update(500000000, 112);
    EXPECT_EQ(recent.total(), 2u);
    // A counter that goes backwards is a new session.
    recent.update(501000000, 4);
    EXPECT_EQ(recent.total(), 0u);
}

TEST(Performance, HudLossRowNamesItsWindow)
{
    native_agc_metrics_t metrics{};
    metrics.network_drop_percent_x100 = 125;
    metrics.fec_recovered_packets = 40;
    metrics.fec_failed_packets = 2;
    metrics.invalid_packets = 1;
    stream_overlay::HudLines lines;
    metrics.video_codec = 1;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[4], "Loss 60s frames lost 1.25% | FEC fixed 40 failed 2 | invalid 1");
    metrics.video_codec = 2;
    metrics.lost_packets = 9;
    stream_overlay::format_hud_lines(lines, &metrics, 1920, 1080, 1920, 1080, 6000, 0);
    EXPECT_STREQ(lines[4], "Loss 60s packets lost 9 | FEC fixed 40 failed 2 | invalid 1");
}

TEST(Performance, HudCompactsLargeCountsAndStalls)
{
    char text[16];
    EXPECT_STREQ("99999", stream_overlay::hud_count(text, 99999));
    EXPECT_STREQ("100K", stream_overlay::hud_count(text, 100000));
    EXPECT_STREQ("99999K", stream_overlay::hud_count(text, 99999999));
    EXPECT_STREQ("100M", stream_overlay::hud_count(text, 100000000));
    EXPECT_STREQ("99.99", stream_overlay::hud_ms(text, 99999));
    EXPECT_STREQ("116", stream_overlay::hud_ms(text, 116670));
    EXPECT_STREQ("99999", stream_overlay::hud_ms(text, UINT64_MAX));
}

TEST(Performance, BandwidthWindowAveragesAndPeaksOverTenSeconds)
{
    moonlight::BandwidthWindow window;
    EXPECT_FALSE(window.update(1000000, 0));
    EXPECT_EQ(window.average_kbps, 0u);

    // 1.25 MB over one second is 10 Mbps.
    EXPECT_TRUE(window.update(2000000, 1250000));
    EXPECT_EQ(window.current_kbps, 10000u);
    EXPECT_EQ(window.average_kbps, 10000u);
    EXPECT_EQ(window.peak_kbps, 10000u);

    EXPECT_TRUE(window.update(3000000, 2500000));
    EXPECT_EQ(window.average_kbps, 10000u);

    // A short interval does not replace the one-second sample.
    EXPECT_FALSE(window.update(3500000, 2500000));
    EXPECT_EQ(window.average_kbps, 10000u);

    // An idle second lowers the average but not the peak.
    EXPECT_TRUE(window.update(4000000, 2500000));
    EXPECT_EQ(window.current_kbps, 0u);
    EXPECT_EQ(window.average_kbps, 6666u);
    EXPECT_EQ(window.peak_kbps, 10000u);

    // Ten quiet samples retire the earlier peak.
    for (unsigned i = 0; i < 10; ++i)
    {
        ASSERT_TRUE(window.update(5000000 + i * 1000000u, 2500000));
    }
    EXPECT_EQ(window.current_kbps, 0u);
    EXPECT_EQ(window.average_kbps, 0u);
    EXPECT_EQ(window.peak_kbps, 0u);

    // A counter reset starts a fresh window instead of producing a spike.
    EXPECT_FALSE(window.update(16000000, 0));
    EXPECT_EQ(window.average_kbps, 0u);
    EXPECT_EQ(window.peak_kbps, 0u);
}

TEST(Pipeline, DecoderMaskTakesWholeCoresAndLeavesRoomForTheStream)
{
    using namespace moonlight;
    EXPECT_EQ(decoder_cpu_mask(3, kTitleCpuMask), kClassicDecoderCpuMask);
    EXPECT_EQ(decoder_cpu_mask(4, kTitleCpuMask), 0xffu);
    EXPECT_EQ(decoder_cpu_mask(5, kTitleCpuMask), 0x3ffu);
    // Out-of-range requests are clamped, never widened past five cores.
    EXPECT_EQ(decoder_cpu_mask(0, kTitleCpuMask), kClassicDecoderCpuMask);
    EXPECT_EQ(decoder_cpu_mask(9, kTitleCpuMask), 0x3ffu);
    // A smaller allocation keeps two CPUs for receive, decode and presentation.
    EXPECT_EQ(decoder_cpu_mask(5, 0xffu), 0x3fu);
    EXPECT_EQ(decoder_cpu_mask(5, 0xfu), 0x3u);
    // A half-available core is skipped rather than split.
    EXPECT_EQ(decoder_cpu_mask(3, 0x1ffdu), 0xfcu);
}

TEST(Pipeline, ThreadLayoutKeepsStreamThreadsOffDecoderCpus)
{
    using namespace moonlight;
    for (unsigned cores = kMinDecoderCores; cores <= kMaxDecoderCores; ++cores)
    {
        const uint64_t decoder = decoder_cpu_mask(cores, kTitleCpuMask);
        const ThreadLayout layout = plan_thread_layout(kTitleCpuMask, decoder);
        for (uint64_t mask : {layout.receive, layout.decode, layout.present, layout.other})
        {
            EXPECT_NE(mask, 0u);
            EXPECT_EQ(mask & decoder, 0u);
            EXPECT_EQ(mask & ~kTitleCpuMask, 0u);
        }
        // The receive thread never shares its CPU with another stream thread.
        EXPECT_EQ(__builtin_popcountll(layout.receive), 1);
        EXPECT_EQ(layout.receive & (layout.decode | layout.present | layout.other), 0u);
    }
    const ThreadLayout five = plan_thread_layout(kTitleCpuMask, 0x3ffu);
    EXPECT_EQ(five.receive, 0x400u);
    EXPECT_EQ(five.decode, 0x1000u);
    EXPECT_EQ(five.present, 0x800u);
    EXPECT_EQ(five.other, 0x1800u);
    const ThreadLayout three = plan_thread_layout(kTitleCpuMask, kClassicDecoderCpuMask);
    EXPECT_EQ(three.receive, 0x40u);
    EXPECT_EQ(three.other, 0x1f80u);
    // One CPU left is shared; none left means "leave the inherited masks".
    const ThreadLayout single = plan_thread_layout(0x7u, 0x3u);
    EXPECT_EQ(single.receive, 0x4u);
    EXPECT_EQ(single.other, 0x4u);
    EXPECT_EQ(plan_thread_layout(0x3u, 0x3u).other, 0u);
}

TEST(Pipeline, PyroWaveReceiveThreadHasACoreToItself)
{
    using namespace moonlight;
    const ThreadLayout layout = plan_pyrowave_thread_layout(kTitleCpuMask);
    EXPECT_EQ(layout.receive, 0x1u);
    EXPECT_EQ(layout.assemble, 0x4u);
    EXPECT_EQ(layout.other, 0x1ff8u);
    // CPU 1, the receive thread's sibling, is nobody's.
    EXPECT_EQ((layout.assemble | layout.decode | layout.present | layout.other) & 0x3u, 0u);
    // A half-available core cannot be kept free, so the next one is used.
    EXPECT_EQ(plan_pyrowave_thread_layout(0x1ffdu).receive, 0x4u);
    // With too few CPUs nothing is left idle.
    const ThreadLayout small = plan_pyrowave_thread_layout(0x7u);
    EXPECT_EQ(small.receive, 0x1u);
    EXPECT_EQ(small.assemble, 0x6u);
    EXPECT_EQ(small.other, 0x6u);
}

TEST(Pipeline, DrainStartsOnlyWhenNothingIsQueued)
{
    using namespace moonlight;
    EXPECT_TRUE(should_drain(true, 3, 1, 0));
    EXPECT_FALSE(should_drain(true, 3, 1, 1)); // Behind: keep the pipeline full.
    EXPECT_FALSE(should_drain(true, 3, 0, 0)); // Nothing held.
    EXPECT_FALSE(should_drain(true, 1, 1, 0)); // Depth one never holds a picture.
    EXPECT_FALSE(should_drain(false, 3, 1, 0));
}

namespace
{
// A stream, moonlight-common-c's 15-frame queue and a decoder, on a virtual clock.
struct OverloadRun
{
    moonlight::OverloadGuard guard;
    unsigned fps = 60, warnings = 0;
    uint64_t keyframe_us = 60000; // from the request to its arrival
    uint64_t age_us = 0, now = 1000000;

    // decode_us(n) is the time frame n takes; arrival_us(n) when it arrives, from 0.
    template <typename Decode, typename Arrival>
    void run(unsigned frames, Decode decode_us, Arrival arrival_us)
    {
        const uint64_t start = now;
        uint64_t resume = 0;
        bool waiting = false;
        std::deque<std::pair<uint64_t, bool>> queue;
        std::deque<unsigned> numbers;
        unsigned next = 0;
        const auto take = [&](uint64_t until)
        {
            for (; next < frames && start + arrival_us(next) <= until; ++next)
            {
                const uint64_t at = start + arrival_us(next);
                if (waiting && at < resume)
                    continue;
                if (queue.size() == 15)
                {
                    queue.clear();
                    numbers.clear();
                    count(guard.overflowed(at));
                    waiting = true;
                    resume = at + keyframe_us;
                    continue;
                }
                queue.emplace_back(at, waiting);
                numbers.push_back(next);
                waiting = false;
            }
        };
        while (next < frames || !queue.empty())
        {
            take(now);
            if (queue.empty())
            {
                if (next < frames)
                    now = std::max(now + 1, start + arrival_us(next));
                continue;
            }
            const auto [arrived, keyframe] = queue.front();
            const unsigned number = numbers.front();
            queue.pop_front();
            numbers.pop_front();
            age_us = now - arrived;
            const auto action =
                guard.observe(now, age_us, static_cast<int>(queue.size()), keyframe, 80000);
            count(action);
            if (action == moonlight::OverloadGuard::Action::Recover)
            {
                queue.clear();
                numbers.clear();
                waiting = true;
                resume = now + keyframe_us;
                continue;
            }
            now += decode_us(number);
        }
    }
    template <typename Decode> void run(unsigned frames, Decode decode_us)
    {
        run(frames, decode_us, [this](unsigned n) { return uint64_t(n) * 1000000u / fps; });
    }
    unsigned recoveries() const
    {
        return guard.growing + guard.sustained;
    }

  private:
    void count(moonlight::OverloadGuard::Action action)
    {
        warnings += action == moonlight::OverloadGuard::Action::Warn;
    }
};
} // namespace

TEST(DecoderOverload, ABurstOfSlowFramesIsRecoveredFrom)
{
    // 120 FPS with 8 ms of work in 8.3: by itself, the queue would last for seconds.
    OverloadRun run;
    run.fps = 120;
    run.run(1200, [](unsigned n) { return n >= 300 && n < 314 ? 16000u : 8000u; });
    EXPECT_EQ(run.recoveries(), 1u);
    EXPECT_EQ(run.guard.overflows, 0u);
    EXPECT_EQ(run.guard.recovered, 1u);
    EXPECT_LE(run.guard.recovery_max_us, 100000u);
    EXPECT_LT(run.age_us, 10000u);
    EXPECT_EQ(run.warnings, 0u);
}

TEST(DecoderOverload, FramesThatArriveTogetherAreLeftAlone)
{
    // Wi-Fi holds frames back for 200 ms, twice a second.
    for (const unsigned fps : {30u, 60u, 120u})
    {
        OverloadRun run;
        run.fps = fps;
        const uint64_t interval = 1000000u / fps;
        const uint64_t held = fps == 120 ? 100000u : 200000u; // 12 frames at most
        run.run(
            fps * 20u, [&](unsigned) { return interval / 2u; },
            [&](unsigned n)
            {
                const uint64_t at = n * interval;
                return at % 500000u < held ? at - at % 500000u + held : at;
            });
        EXPECT_EQ(run.recoveries(), 0u) << fps;
        EXPECT_EQ(run.guard.overflows, 0u) << fps;
        EXPECT_EQ(run.warnings, 0u) << fps;
    }
}

TEST(DecoderOverload, AStreamThatIsAlwaysTooMuchIsReportedOnce)
{
    OverloadRun run;
    run.run(60 * 60, [](unsigned) { return 21000u; });
    EXPECT_LE(run.recoveries(), moonlight::OverloadGuard::kBudget);
    EXPECT_EQ(run.warnings, 1u);
    EXPECT_TRUE(run.guard.overloaded);
}

TEST(DecoderOverload, HealthyTimeAllowsItAgain)
{
    OverloadRun run;
    const auto burst = [](unsigned n)
    { return n % 2400 >= 300 && n % 2400 < 316 ? 40000u : 5000u; };
    run.run(2400 * 6, burst); // Six bursts, 40 seconds apart.
    EXPECT_EQ(run.recoveries(), 6u);
    EXPECT_EQ(run.warnings, 0u);
    // An overload that ended is forgotten too.
    run.run(60 * 20, [](unsigned) { return 21000u; });
    EXPECT_EQ(run.warnings, 1u);
    run.run(60 * 40, [](unsigned) { return 5000u; });
    EXPECT_FALSE(run.guard.overloaded);
}

TEST(DecoderOverload, OffAndKeyframesNeverRecover)
{
    using Action = moonlight::OverloadGuard::Action;
    moonlight::OverloadGuard guard;
    for (uint64_t now = 1000000; now < 3000000; now += 16667)
        EXPECT_EQ(guard.observe(now, 300000, 14, false, 0), Action::None);
    for (uint64_t now = 3000000; now < 5000000; now += 16667)
        EXPECT_EQ(guard.observe(now, 300000, 14, true, 80000), Action::None);
    EXPECT_EQ(guard.observe(5000000, 300000, 14, false, 80000), Action::Recover);
}

TEST(DecoderOverload, StallTestSlowsBurstsOrEveryFrame)
{
    unsigned slowed = 0;
    for (uint64_t frame = 0; frame < 2400; ++frame)
    {
        EXPECT_EQ(moonlight::decoder_stall_us(0, frame, 60, 4000), 0u);
        EXPECT_EQ(moonlight::decoder_stall_us(2, frame, 60, 4000), 16832u);
        slowed += moonlight::decoder_stall_us(1, frame, 60, 4000) != 0;
    }
    EXPECT_EQ(slowed, 32u);
}

TEST(Pipeline, SlotsAreOnlyReusedAfterReleaseAndNeverTheLatestOutput)
{
    using Pool = moonlight::SlotPool<4>;
    Pool pool;
    EXPECT_EQ(pool.acquire_free(), 0);
    pool.state[0] = Pool::Decoding;
    pool.state[1] = Pool::Ready;
    pool.state[2] = Pool::Presenting;
    EXPECT_EQ(pool.acquire_free(), 3);
    pool.state[3] = Pool::Decoding;
    EXPECT_EQ(pool.acquire_free(), -1);
    EXPECT_EQ(pool.count(Pool::Decoding), 2u);
    // The newest picture stays intact until a newer one exists.
    pool.last_output = 2;
    pool.release(2);
    EXPECT_EQ(pool.acquire_free(), -1);
    pool.release(1);
    EXPECT_EQ(pool.acquire_free(), 1);
    pool.last_output = 1;
    EXPECT_EQ(pool.acquire_free(), 2);
    // Oldest release first, so a slot rests as long as possible.
    pool.last_output = -1;
    EXPECT_EQ(pool.acquire_free(), 2);
    pool.release_decoding();
    EXPECT_EQ(pool.count(Pool::Decoding), 0u);
    EXPECT_EQ(pool.count(Pool::Free), 4u);
    pool.release(-1);
    pool.release(4);
    EXPECT_EQ(pool.count(Pool::Free), 4u);
}

TEST(Pipeline, MailboxKeepsOnlyTheNewestPicture)
{
    moonlight::ReadyMailbox<int> mailbox;
    int out = 0, displaced = 0;
    EXPECT_FALSE(mailbox.take(&out));
    EXPECT_FALSE(mailbox.publish(1, &displaced));
    EXPECT_TRUE(mailbox.publish(2, &displaced));
    EXPECT_EQ(displaced, 1);
    EXPECT_TRUE(mailbox.take(&out));
    EXPECT_EQ(out, 2);
    EXPECT_FALSE(mailbox.take(&out));
}

TEST(Pipeline, FrameGapsAreAttributedToTheNetworkOrTheDecoder)
{
    moonlight::DropAttribution drops;
    drops.observe(10, 0);
    drops.observe(11, 0);
    drops.observe(14, 0); // Two frames never arrived.
    EXPECT_EQ(drops.network, 2u);
    EXPECT_EQ(drops.decoder, 0u);
    drops.observe(30, 1); // The queue was discarded for decoder backpressure.
    EXPECT_EQ(drops.network, 2u);
    EXPECT_EQ(drops.decoder, 15u);
    drops.observe(31, 1);
    drops.observe(33, 1);
    EXPECT_EQ(drops.network, 3u);
    drops.observe(5, 1); // A restarted numbering is not a gap.
    EXPECT_EQ(drops.network, 3u);
    EXPECT_EQ(drops.decoder, 15u);
}

TEST(Pipeline, ArrivalRateCountsFramesThatWereNeverDecoded)
{
    moonlight::ArrivalRate rate;
    EXPECT_FALSE(rate.update(1000000, 100));
    EXPECT_FALSE(rate.update(1500000, 160));
    // Only 3 of 120 frames were dequeued, yet the host sent 120 in a second.
    EXPECT_TRUE(rate.update(2000000, 220));
    EXPECT_EQ(rate.fps_x100, 12000u);
    EXPECT_FALSE(rate.update(1000, 5)); // Restart.
    EXPECT_EQ(rate.fps_x100, 12000u);
}

TEST(Pipeline, DecodeWindowReportsLastSecondMeanPercentileAndLoad)
{
    moonlight::WindowedTiming window;
    uint64_t now = 5000000;
    for (unsigned i = 0; i < 119; ++i)
    {
        window.add(now, i < 113 ? 4000u : 9000u);
        now += 8333;
    }
    EXPECT_EQ(window.last_count, 0u); // The first second is still open.
    now = 5000000 + 1000000;
    window.add(now, 9000u);
    EXPECT_EQ(window.last_count, 120u);
    EXPECT_EQ(window.last_mean_us, (113u * 4000u + 7u * 9000u) / 120u);
    EXPECT_EQ(window.last_max_us, 9000u);
    EXPECT_EQ(window.last_p95_us, 9000u);
    EXPECT_EQ(window.last_load_permille, 515u);
    // A saturated decoder is reported as fully loaded, never more.
    for (unsigned i = 0; i < 100; ++i)
    {
        now += 10000;
        window.add(now, 12000u);
    }
    EXPECT_EQ(window.last_load_permille, 1000u);
    EXPECT_EQ(window.last_p95_us, 12000u);
}

TEST(Performance, BoundedTimingPercentilesIncludeOverflow)
{
    moonlight::TimingHistogram timing;
    EXPECT_EQ(timing.percentile(95), 0u);
    for (unsigned i = 1; i <= 100; ++i)
        timing.add(i * 1000u);
    EXPECT_EQ(timing.count, 100u);
    EXPECT_EQ(timing.total_us, 5050000u);
    EXPECT_EQ(timing.percentile(95), 95499u);
    EXPECT_EQ(timing.percentile(99), 99499u);
    timing.add(3000000u);
    EXPECT_EQ(timing.percentile(100), 3000000u);
}

// tests/test_performance_options.py covers PERFORMANCE_DETAIL=0.
TEST(Performance, ExtraTimingIsEnabledInOrdinaryBuilds)
{
    moonlight::TimingHistogram timing;
    const uint64_t start_us = moonlight::performance_now_us();
    EXPECT_GT(start_us, 0u);
    moonlight::record_performance_elapsed(timing, start_us);
    EXPECT_EQ(timing.count, 1u);
}

TEST(Performance, RateWindowReflectsRecentSlowdownAndCounterReset)
{
    moonlight::RateWindow rate;
    EXPECT_FALSE(rate.update(0, 0));
    EXPECT_FALSE(rate.update(500000, 60));
    EXPECT_TRUE(rate.update(1000000, 120));
    EXPECT_EQ(rate.fps_x100, 12000u);
    EXPECT_TRUE(rate.update(2000000, 180));
    EXPECT_EQ(rate.fps_x100, 6000u);
    EXPECT_TRUE(rate.update(4000000, 180));
    EXPECT_EQ(rate.fps_x100, 0u);
    EXPECT_FALSE(rate.update(4000001, 0));
}

TEST(Performance, ReassemblyUsesOnlyOrderedLocalTimestamps)
{
    moonlight::TimingHistogram timing;
    EXPECT_TRUE(moonlight::record_reassembly(timing, 1000, 3500, 9000));
    EXPECT_TRUE(moonlight::record_reassembly(timing, 3500, 3500, 3500));
    EXPECT_FALSE(moonlight::record_reassembly(timing, 0, 3500, 9000));
    EXPECT_FALSE(moonlight::record_reassembly(timing, 1000, 0, 9000));
    EXPECT_FALSE(moonlight::record_reassembly(timing, 3501, 3500, 9000));
    EXPECT_FALSE(moonlight::record_reassembly(timing, 1000, 9001, 9000));
    EXPECT_EQ(timing.count, 2u);
    EXPECT_EQ(timing.total_us, 2500u);
    EXPECT_EQ(timing.max_us, 2500u);
}

TEST(Performance, RefreshHintPreservesSelectedRateAndFractionalCadence)
{
    // Rows are requested FPS; columns cover unknown, integral and fractional outputs.
    constexpr uint32_t outputs[] = {0, 5994, 6000, 8991, 9000, 11988, 12000, UINT32_MAX};
    constexpr uint32_t rates[] = {60, 90, 120};
    constexpr uint32_t expected[][8] = {
        {6000, 5994, 6000, 6000, 6000, 5994, 6000, 6000},
        {9000, 9000, 9000, 8991, 9000, 9000, 9000, 9000},
        {12000, 12000, 12000, 12000, 12000, 11988, 12000, 12000},
    };
    for (unsigned row = 0; row < 3; ++row)
        for (unsigned column = 0; column < 8; ++column)
            EXPECT_EQ(moonlight::client_refresh_x100(rates[row], outputs[column]),
                      expected[row][column])
                << rates[row] << " FPS on " << outputs[column];
    EXPECT_EQ(moonlight::client_refresh_x100(0, 0), 6000u);
    EXPECT_EQ(moonlight::client_refresh_x100(UINT32_MAX, UINT32_MAX), 6000u);
}

TEST(Performance, AudioBacklogThresholdIsExclusiveAndOptIn)
{
    EXPECT_FALSE(moonlight::discard_audio_backlog(31, 0));
    EXPECT_FALSE(moonlight::discard_audio_backlog(30, 30));
    EXPECT_FALSE(moonlight::discard_audio_backlog(-1, 30));
    EXPECT_TRUE(moonlight::discard_audio_backlog(31, 30));
}

namespace
{
const std::uint8_t *kernel_read_data;
std::size_t kernel_read_size;
std::size_t kernel_read_offset;
// Saving fails unless a test captures the file here.
std::vector<std::uint8_t> *kernel_write_capture;
enum class SaveFailure
{
    none,
    open,
    write,
    close,
    rename
};
SaveFailure save_failure;
std::vector<std::uint8_t> *committed_settings;

// Frozen historical PC records use literal dimensions so the fixtures cannot
// grow when the live public host type changes.
struct LegacyHost
{
    char address[64];
    char name[64];
    char unique_id[48];
    std::uint32_t manual;
};

struct LegacyHostWithPort
{
    char address[64];
    char name[64];
    char unique_id[48];
    std::uint32_t manual;
    std::uint32_t http_port;
};

static_assert(sizeof(LegacyHost) == 180);
static_assert(sizeof(LegacyHostWithPort) == 184);

struct Version8Config
{
    std::uint32_t fields[13];
    LegacyHostWithPort hosts[8];
};

struct Version8File
{
    std::uint32_t magic, version, checksum, reserved;
    Version8Config config;
};

struct Version9Host
{
    char address[64];
    char name[64];
    char unique_id[48];
    std::uint32_t manual;
    std::uint32_t http_port;
    std::uint8_t mac[6];
    std::uint8_t reserved[2];
};

struct Version9Config
{
    std::uint32_t fields[13];
    Version9Host hosts[8];
};

struct Version9File
{
    std::uint32_t magic, version, checksum, reserved;
    Version9Config config;
};

static_assert(sizeof(Version8Config) == 1524);
static_assert(sizeof(Version8File) == 1540);
static_assert(sizeof(Version9Host) == 192);
static_assert(sizeof(Version9Config) == 1588);
static_assert(sizeof(Version9File) == 1604);

bool MacIsUnknown(const moonlight_config_host_t &host)
{
    for (std::uint8_t octet : host.mac)
        if (octet)
            return false;
    return true;
}

std::uint32_t ConfigChecksum(const void *data, std::size_t size)
{
    const auto *bytes = static_cast<const std::uint8_t *>(data);
    std::uint32_t value = UINT32_C(2166136261);
    for (std::size_t index = 0; index < size; ++index)
        value = (value ^ bytes[index]) * UINT32_C(16777619);
    return value;
}

// One mDNS reply waiting on the discovery socket, and where it came from.
struct MdnsReply
{
    std::vector<std::uint8_t> packet;
    std::uint8_t source[4];
};
std::deque<MdnsReply> mdns_replies;
} // namespace

extern "C"
{
    int sceKernelOpen(const char *, int flags, std::uint16_t)
    {
        kernel_read_offset = 0;
        if (flags != 0)
        {
            if (save_failure == SaveFailure::open)
                return -1;
            if (kernel_write_capture)
                kernel_write_capture->clear();
            return kernel_write_capture ? 2 : -1;
        }
        return kernel_read_data ? 1 : -1;
    }

    int sceKernelClose(int fd)
    {
        return fd == 2 && save_failure == SaveFailure::close ? -1 : 0;
    }

    std::int64_t sceKernelRead(int, void *buffer, std::size_t length)
    {
        const std::size_t remaining = kernel_read_size - kernel_read_offset;
        const std::size_t count = length < remaining ? length : remaining;

        if (count)
            std::memcpy(buffer, kernel_read_data + kernel_read_offset, count);
        kernel_read_offset += count;
        return static_cast<std::int64_t>(count);
    }

    std::int64_t sceKernelWrite(int, const void *buffer, std::size_t length)
    {
        if (!kernel_write_capture)
            return -1;
        if (save_failure == SaveFailure::write)
        {
            if (!kernel_write_capture->empty())
                return -1;
            length = 1;
        }
        const auto *bytes = static_cast<const std::uint8_t *>(buffer);
        kernel_write_capture->insert(kernel_write_capture->end(), bytes, bytes + length);
        return static_cast<std::int64_t>(length);
    }

    int sceKernelRename(const char *, const char *)
    {
        if (!kernel_write_capture || save_failure == SaveFailure::rename)
            return -1;
        if (committed_settings)
            committed_settings->swap(*kernel_write_capture);
        return 0;
    }

    int sceKernelUnlink(const char *path)
    {
        if (!committed_settings)
            return -1;
        if (std::strcmp(path, storage::paths().config) == 0)
            committed_settings->clear();
        else if (std::strcmp(path, storage::paths().config_temporary) == 0)
            kernel_write_capture->clear();
        return 0;
    }

    // The discovery socket: queued replies arrive at once, then nothing.
    int sceNetSocket(const char *, int, int, int)
    {
        return 3;
    }
    int sceNetSocketClose(int)
    {
        return 0;
    }
    int sceNetSendto(int, const void *, std::size_t length, int, const void *, std::uint32_t)
    {
        return static_cast<int>(length);
    }
    int sceNetRecvfrom(int, void *buffer, std::size_t length, int, void *address, std::uint32_t *)
    {
        if (mdns_replies.empty())
            return -1;
        const MdnsReply reply = mdns_replies.front();
        mdns_replies.pop_front();
        auto *source = static_cast<std::uint8_t *>(address);
        source[0] = 16;
        source[1] = 2; // IPv4
        std::memcpy(source + 4, reply.source, sizeof(reply.source));
        const std::size_t size = reply.packet.size() < length ? reply.packet.size() : length;
        std::memcpy(buffer, reply.packet.data(), size);
        return static_cast<int>(size);
    }
    int sceNetSetsockopt(int, int, int, const void *, std::uint32_t)
    {
        return 0;
    }
    int sceNetEpollCreate(const char *, int)
    {
        return 4;
    }
    int sceNetEpollControl(int, int, int, void *)
    {
        return 0;
    }
    int sceNetEpollWait(int, void *, int, int)
    {
        return mdns_replies.empty() ? 0 : 1;
    }
    int sceNetEpollDestroy(int)
    {
        return 0;
    }
}

namespace
{
TEST(LanTelemetry, NormalBuildIsAnImmediateNoOp)
{
    lan_http_report_set_host("203.0.113.1");
    EXPECT_EQ(lan_http_report_text("must not open a socket"), 0);
}

TEST(VideoOutput, Uses1080pFor1080pSources)
{
    const auto output = native_agc_output_geometry(1920u, 1080u);

    EXPECT_EQ(output.width, 1920u);
    EXPECT_EQ(output.height, 1080u);
    EXPECT_EQ(output.framebuffer_bytes, 0x0a00000u);
}

TEST(VideoOutput, Uses4kFor1440pAnd2160pSources)
{
    const auto output_1440p = native_agc_output_geometry(2560u, 1440u);
    const auto output_2160p = native_agc_output_geometry(3840u, 2160u);

    EXPECT_EQ(output_1440p.width, 3840u);
    EXPECT_EQ(output_1440p.height, 2160u);
    EXPECT_EQ(output_1440p.framebuffer_bytes, 0x2000000u);
    EXPECT_EQ(output_2160p.width, 3840u);
    EXPECT_EQ(output_2160p.height, 2160u);
    EXPECT_EQ(output_2160p.framebuffer_bytes, 0x2000000u);
}

TEST(VideoOutput, Preserves4kOutputForHighResolutionHfrStreams)
{
    const auto output_1440p = native_agc_output_geometry(2560u, 1440u, 90u);
    const auto output_2160p = native_agc_output_geometry(3840u, 2160u, 120u);

    EXPECT_EQ(output_1440p.width, 3840u);
    EXPECT_EQ(output_1440p.height, 2160u);
    EXPECT_EQ(output_1440p.framebuffer_bytes, 0x2000000u);
    EXPECT_EQ(output_2160p.width, 3840u);
    EXPECT_EQ(output_2160p.height, 2160u);
    EXPECT_EQ(output_2160p.framebuffer_bytes, 0x2000000u);
}

TEST(VideoOutput, ChosenOutputSizeOverridesTheSourceDerivedOne)
{
    const auto native_1440p = native_agc_output_geometry(2560u, 1440u, 60u, 2560u, 1440u);
    const auto from_1080p = native_agc_output_geometry(1920u, 1080u, 60u, 3840u, 2160u);
    const auto down_1080p = native_agc_output_geometry(3840u, 2160u, 60u, 1920u, 1080u);
    const auto automatic = native_agc_output_geometry(2560u, 1440u, 60u, 0u, 0u);

    EXPECT_EQ(native_1440p.width, 2560u);
    EXPECT_EQ(native_1440p.height, 1440u);
    EXPECT_EQ(native_1440p.framebuffer_bytes, 0x1000000u);
    // 1440p at 4 bytes a pixel, two pooled buffers, 2 MiB granularity.
    EXPECT_GE(native_1440p.framebuffer_bytes, 2560u * 1440u * 4u);
    EXPECT_EQ(native_1440p.framebuffer_bytes % 0x200000u, 0u);
    EXPECT_EQ(from_1080p.width, 3840u);
    EXPECT_EQ(from_1080p.framebuffer_bytes, 0x2000000u);
    EXPECT_EQ(down_1080p.width, 1920u);
    EXPECT_EQ(down_1080p.framebuffer_bytes, 0x0a00000u);
    EXPECT_EQ(automatic.width, 3840u);
}

TEST(VideoOutput, UsesHardwareValidatedBilinearSampler)
{
    EXPECT_EQ(kNativeAgcBilinearSamplerWord, 0x09500000u);
    EXPECT_NE(kNativeAgcBilinearSamplerWord, 0x08000000u);
}

TEST(StreamShortcuts, TouchpadL1ReturnsToLauncher)
{
    EXPECT_TRUE(
        moonlight_stream_disconnect_requested(MOONLIGHT_PS5_PAD_TOUCHPAD | MOONLIGHT_PS5_PAD_L1));
    EXPECT_FALSE(moonlight_stream_disconnect_requested(MOONLIGHT_PS5_PAD_TOUCHPAD));
}

TEST(StreamShortcuts, TouchpadR1TogglesMetrics)
{
    EXPECT_TRUE(
        moonlight_stream_hud_toggle_requested(MOONLIGHT_PS5_PAD_TOUCHPAD | MOONLIGHT_PS5_PAD_R1));
    EXPECT_FALSE(moonlight_stream_hud_toggle_requested(MOONLIGHT_PS5_PAD_R1));
}

TEST(StreamShortcuts, TouchpadTriangleTogglesStreamKeyboard)
{
    EXPECT_TRUE(moonlight_stream_keyboard_requested(MOONLIGHT_PS5_PAD_TOUCHPAD |
                                                    MOONLIGHT_PS5_PAD_TRIANGLE));
    EXPECT_FALSE(moonlight_stream_keyboard_requested(MOONLIGHT_PS5_PAD_TRIANGLE));
}

TEST(StreamShortcuts, TouchpadSquareTogglesMouseMode)
{
    EXPECT_TRUE(moonlight_stream_mouse_toggle_requested(MOONLIGHT_PS5_PAD_TOUCHPAD |
                                                        MOONLIGHT_PS5_PAD_SQUARE));
    EXPECT_FALSE(moonlight_stream_mouse_toggle_requested(MOONLIGHT_PS5_PAD_SQUARE));
    EXPECT_FALSE(moonlight_stream_mouse_toggle_requested(MOONLIGHT_PS5_PAD_TOUCHPAD));
}

static int ImportedForTest(int value)
{
    return value;
}

TEST(Imports, MissingImportIsSeenAsZero)
{
    // The PS5 leaves an import its system software lacks at 0 (#82).
    int (*missing)(int) = nullptr;
    EXPECT_FALSE(prosperolight::imports::Resolved(missing));
    EXPECT_TRUE(prosperolight::imports::Resolved(&ImportedForTest));
}

TEST(Imports, UnresolvedListsTheZeroSlots)
{
    const std::uintptr_t slots[] = {0x1000, 0, 0x2000, 0, 0};
    const std::uintptr_t *found[2] = {};
    EXPECT_EQ(prosperolight::imports::Unresolved(slots, slots + 5, found, 2), 3u);
    EXPECT_EQ(found[0], &slots[1]);
    EXPECT_EQ(found[1], &slots[3]);
    EXPECT_EQ(prosperolight::imports::Unresolved(slots, slots + 1, found, 2), 0u);
}

static float moonlight_mouse_speed_x(int16_t x, int16_t y)
{
    float speed_x, speed_y;
    moonlight_stream_mouse_stick_speed(x, y, &speed_x, &speed_y);
    return speed_x;
}

static float moonlight_mouse_speed_y(int16_t x, int16_t y)
{
    float speed_x, speed_y;
    moonlight_stream_mouse_stick_speed(x, y, &speed_x, &speed_y);
    return speed_y;
}

TEST(StreamShortcuts, MouseStickHasDeadzoneAndDirection)
{
    EXPECT_EQ(moonlight_mouse_speed_x(0, 0), 0.0f);
    EXPECT_EQ(moonlight_mouse_speed_x(8000, 0), 0.0f);
    EXPECT_FLOAT_EQ(moonlight_mouse_speed_x(32766, 0), 62.0f);
    EXPECT_FLOAT_EQ(moonlight_mouse_speed_y(0, 32766), 62.0f);
    // The dead zone comes off both directions: up and left are not faster.
    EXPECT_FLOAT_EQ(moonlight_mouse_speed_x(-32766, 0), -62.0f);
    EXPECT_FLOAT_EQ(moonlight_mouse_speed_x(-20000, 0), -moonlight_mouse_speed_x(20000, 0));
}

TEST(StreamShortcuts, MouseStickDrawsCircles)
{
    // A full push moves at the same speed in every direction and keeps the
    // stick's direction, so a circle drawn with the stick stays a circle.
    for (int degrees = 0; degrees < 360; degrees += 15)
    {
        const float angle = (float)degrees * 3.14159265f / 180.0f;
        const int16_t x = (int16_t)lroundf(32766.0f * cosf(angle));
        const int16_t y = (int16_t)lroundf(32766.0f * sinf(angle));
        const float sx = moonlight_mouse_speed_x(x, y);
        const float sy = moonlight_mouse_speed_y(x, y);
        EXPECT_NEAR(sqrtf(sx * sx + sy * sy), 62.0f, 0.1f) << degrees;
        EXPECT_NEAR(atan2f(sy, sx), atan2f((float)y, (float)x), 0.001f) << degrees;
    }
    // A diagonal no longer runs at half speed.
    EXPECT_NEAR(moonlight_mouse_speed_x(23169, 23169), moonlight_mouse_speed_y(23169, 23169),
                0.01f);
}

static int moonlight_mouse_travel(int16_t axis, uint64_t step_us, uint64_t total_us)
{
    const float speed = moonlight_mouse_speed_x(axis, 0);
    float remainder = 0.0f;
    int travel = 0;
    for (uint64_t at = 0; at < total_us; at += step_us)
        travel += moonlight_stream_mouse_axis_step(speed, step_us, &remainder);
    return travel;
}

TEST(StreamShortcuts, MouseEmulationKeepsSpeedAt125Hz)
{
    EXPECT_EQ(MOONLIGHT_MOUSE_EMULATION_POLL_US, UINT64_C(8000));
    // A full stick still moves 62 px per 50 ms, i.e. 1240 px a second.
    EXPECT_NEAR(moonlight_mouse_travel(32766, 8000, 1000000), 1240, 1);
    EXPECT_NEAR(moonlight_mouse_travel(-32766, 8000, 1000000), -1240, 1);
    EXPECT_EQ(moonlight_mouse_travel(32766, 50000, 1000000), 1240);
    // A slow push (0.25 px per 8 ms) still adds up instead of rounding to 0.
    const float slow = moonlight_mouse_speed_x(18000, 0);
    ASSERT_GT(slow, 0.0f);
    EXPECT_NEAR(moonlight_mouse_travel(18000, 8000, 1000000), slow * 20.0f, 1.0f);
}

TEST(StreamShortcuts, MouseEmulationCapsLongGapsAndResetsInDeadzone)
{
    float remainder = 0.0f;
    // A stalled loop does not make the pointer jump.
    EXPECT_EQ(moonlight_stream_mouse_axis_step(62.0f, 1000000, &remainder), 62);
    remainder = 0.7f;
    EXPECT_EQ(moonlight_stream_mouse_axis_step(0.0f, 8000, &remainder), 0);
    EXPECT_EQ(remainder, 0.0f);
}

namespace touchpad_test
{
using prosperolight::touchpad_mouse::Button;
using prosperolight::touchpad_mouse::Contact;
using prosperolight::touchpad_mouse::Gesture;
using prosperolight::touchpad_mouse::Output;

static Output One(Gesture &g, uint16_t x, uint16_t y, uint64_t ms, bool pressed = false,
                  uint8_t id = 1)
{
    const Contact contact = {x, y, id};
    return g.Update(&contact, 1, pressed, ms * 1000, 1.0f);
}

static Output Two(Gesture &g, uint16_t x, uint16_t y, uint64_t ms)
{
    const Contact contacts[2] = {{x, y, 1}, {(uint16_t)(x + 300), y, 2}};
    return g.Update(contacts, 2, false, ms * 1000, 1.0f);
}

static Output Lift(Gesture &g, uint64_t ms, bool pressed = false)
{
    return g.Update(nullptr, 0, pressed, ms * 1000, 1.0f);
}

static std::string Buttons(const Output &out)
{
    std::string text;
    for (uint8_t i = 0; i < out.button_count; ++i)
    {
        text += out.buttons[i].button == Button::left ? 'L' : 'R';
        text += out.buttons[i].down ? '+' : '-';
    }
    return text;
}
} // namespace touchpad_test

namespace gyro_test
{
using namespace prosperolight::gyro_mouse;

/* Total mouse movement of a steady turn, sampled every step_us, sending every
 * batch samples. */
static Movement Turn(Tracker &g, uint64_t &now, float yaw, float pitch, uint64_t duration_us,
                     uint64_t step_us, unsigned batch, uint16_t sensitivity = 100,
                     bool invert = false)
{
    Movement total;
    unsigned waiting = 0;
    const auto take = [&]
    {
        const Movement move = g.Take(sensitivity, invert);
        total.dx = (int16_t)(total.dx + move.dx);
        total.dy = (int16_t)(total.dy + move.dy);
        waiting = 0;
    };
    for (const uint64_t end = now + duration_us; now < end;)
    {
        now += step_us;
        g.Sample(now, yaw, pitch, true);
        if (++waiting == batch)
            take();
    }
    take();
    return total;
}
} // namespace gyro_test

TEST(GyroMouse, TurnsMoveTheMouseTheRightWay)
{
    using namespace gyro_test;
    uint64_t now = 1000;
    Tracker g;
    g.Sample(now, 0, 0, true);
    // 45 degrees to the left (yaw is positive to the left): 900 counts at 100%.
    Movement move = Turn(g, now, 90, 0, 500000, 4000, 1);
    EXPECT_NEAR(move.dx, -900, 1);
    EXPECT_EQ(move.dy, 0);
    // Tilting up moves the mouse up, or down when inverted.
    move = Turn(g, now, 0, 90, 500000, 4000, 1);
    EXPECT_NEAR(move.dy, -900, 1);
    move = Turn(g, now, 0, 90, 500000, 4000, 1, 100, true);
    EXPECT_NEAR(move.dy, 900, 1);
    // Sensitivity scales the distance.
    move = Turn(g, now, -90, 0, 500000, 4000, 1, 200);
    EXPECT_NEAR(move.dx, 1800, 2);
}

TEST(GyroMouse, DistanceDoesNotDependOnSampleRateOrBatchSize)
{
    using namespace gyro_test;
    for (const float rate : {-60.0f, -4.0f, -2.0f})
    {
        int reference = 0;
        for (const uint64_t step : {1000u, 2000u, 4000u, 10000u})
            for (const unsigned batch : {1u, 3u, 16u})
            {
                uint64_t now = 1000;
                Tracker g;
                g.Sample(now, 0, 0, true);
                // Shorter than the rest window: a perfectly steady slow rate is a bias.
                const Movement move = Turn(g, now, rate, 0, 800000, step, batch, 400);
                if (!reference)
                    reference = move.dx;
                EXPECT_GT(move.dx, 0);
                EXPECT_NEAR(move.dx, reference, 1 + reference / 50) << rate << " " << step;
            }
    }
}

TEST(GyroMouse, RestIsStillAndTheBiasIsRemoved)
{
    using namespace gyro_test;
    uint64_t now = 1000;
    Tracker g;
    unsigned index = 0;
    const auto rest = [&](unsigned seconds, bool active)
    {
        int moved = 0;
        for (unsigned i = 0; i < seconds * 250; ++i)
        {
            now += 4000;
            const float noise = (float)((index++ * 7u) % 11u) * 0.05f - 0.25f;
            g.Sample(now, 1.5f + noise, -0.8f - noise, active);
            const Movement move = g.Take(400, false);
            moved += abs(move.dx) + abs(move.dy);
        }
        return moved;
    };
    // The bias is measured while gyro aiming is not in use, too.
    EXPECT_EQ(rest(2, false), 0);
    EXPECT_NEAR(g.BiasYaw(), 1.5f, 0.05f);
    EXPECT_NEAR(g.BiasPitch(), -0.8f, 0.05f);
    EXPECT_EQ(rest(60, true), 0);
    // It is taken off a real turn, and a pause keeps it.
    g.Pause();
    g.Sample(now, 1.5f, -0.8f, true);
    const Movement move = Turn(g, now, 1.5f - 50, -0.8f, 1000000, 4000, 1);
    EXPECT_NEAR(move.dx, 1000, 2);
    EXPECT_EQ(move.dy, 0);
    g.Reset();
    EXPECT_EQ(g.BiasYaw(), 0.0f);
}

TEST(GyroMouse, ASteadyTurnIsNotTakenForABias)
{
    using namespace gyro_test;
    uint64_t now = 1000;
    Tracker g;
    g.Sample(now, 0, 0, true);
    Turn(g, now, 20, 0, 3000000, 4000, 1);
    EXPECT_EQ(g.BiasYaw(), 0.0f);
    // Nor is a slow one that wavers, as a hand does.
    for (int i = 0; i < 750; ++i)
    {
        now += 4000;
        g.Sample(now, 2.0f + sinf((float)i * 0.05f), 0, true);
    }
    EXPECT_EQ(g.BiasYaw(), 0.0f);
}

TEST(GyroMouse, DeadzoneAndSmoothingActOnSlowMovementOnly)
{
    using namespace gyro_test;
    uint64_t now = 1000;
    Tracker g;
    g.Sample(now, 0, 0, true);
    EXPECT_EQ(Turn(g, now, -0.25f, 0, 900000, 4000, 1, 400).dx, 0);
    // A fast turn is sent whole at once and leaves nothing behind.
    now += 4000;
    g.Sample(now, -100, 0, true);
    EXPECT_EQ(g.Take(100, false).dx, 8);
    now += 4000;
    g.Sample(now, 0, 0, true);
    EXPECT_EQ(g.Take(100, false).dx, 0);
    // A slow one starts gently.
    Tracker slow;
    slow.Sample(now, 0, 0, true);
    uint64_t later = now;
    const int first = Turn(slow, later, -2, 0, 40000, 4000, 1, 400).dx;
    Turn(slow, later, -2, 0, 200000, 4000, 1, 400);
    const int settled = Turn(slow, later, -2, 0, 40000, 4000, 1, 400).dx;
    EXPECT_LT(first, settled);
}

TEST(GyroMouse, FractionsOfACountAreKept)
{
    using namespace gyro_test;
    uint64_t now = 1000;
    Tracker g;
    g.Sample(now, 0, 0, true);
    // 0.05 degrees a sample is a quarter of a count at 25%.
    int moved = 0, sends = 0;
    for (int i = 0; i < 100; ++i)
    {
        now += 4000;
        g.Sample(now, -12.5f, 0, true);
        const Movement move = g.Take(25, false);
        moved += move.dx;
        sends += move.dx != 0;
    }
    EXPECT_NEAR(moved, 25, 1);
    EXPECT_EQ(sends, moved);
}

TEST(GyroMouse, GapsRepeatsAndBadReadingsDoNotJump)
{
    using namespace gyro_test;
    uint64_t now = 1000;
    Tracker g;
    g.Sample(now, -100, 0, true);
    EXPECT_EQ(g.Take(100, false).dx, 0); // the first sample has no duration
    g.Sample(now, -100, 0, true);        // repeated
    g.Sample(now - 500, -100, 0, true);  // late
    EXPECT_EQ(g.Take(100, false).dx, 0);
    now += kGapUs + 1;
    g.Sample(now, -100, 0, true);
    EXPECT_EQ(g.Take(100, false).dx, 0);
    now += 10000;
    g.Sample(now, -100, 0, true);
    EXPECT_EQ(g.Take(100, false).dx, 20);
    now += 10000;
    g.Sample(now, NAN, 0, true);
    now += 10000;
    g.Sample(now, -100, 0, true);
    EXPECT_EQ(g.Take(100, false).dx, 0);
    // Movement gathered before a pause or a release is dropped.
    now += 10000;
    g.Sample(now, -100, 0, true);
    g.Pause();
    EXPECT_EQ(g.Take(100, false).dx, 0);
    g.Sample(now + 10000, -100, 0, true);
    g.Sample(now + 20000, -100, 0, true);
    g.Sample(now + 30000, -100, 0, false);
    EXPECT_EQ(g.Take(100, false).dx, 0);
}

TEST(GyroMouse, TriggerHasAGapBetweenPressAndRelease)
{
    using namespace gyro_test;
    EXPECT_FALSE(TriggerHeld(false, kTriggerPress - 1));
    EXPECT_TRUE(TriggerHeld(false, kTriggerPress));
    EXPECT_TRUE(TriggerHeld(true, kTriggerRelease));
    EXPECT_FALSE(TriggerHeld(true, kTriggerRelease - 1));
    EXPECT_EQ(kSensitivities[kSensitivityDefault], 100);
}

TEST(TouchpadMouse, OneFingerMovesThePointer)
{
    using namespace touchpad_test;
    Gesture g;
    Output out = One(g, 500, 500, 0);
    EXPECT_EQ(out.dx, 0); // touching down never jumps
    out = One(g, 510, 495, 10);
    EXPECT_EQ(out.dx, 10);
    EXPECT_EQ(out.dy, -5);
    // Speed setting scales the movement.
    const Contact c = {530, 495, 1};
    out = g.Update(&c, 1, false, 30000, 2.0f);
    EXPECT_EQ(out.dx, 40);
    One(g, 620, 495, 100);
    EXPECT_EQ(Buttons(Lift(g, 110)), ""); // a slide is not a tap
}

TEST(TouchpadMouse, FastSlidesAccelerate)
{
    using namespace touchpad_test;
    Gesture g;
    One(g, 100, 500, 0);
    // 90 units in 10 ms is 9 units per ms: the most speed-up, 3x.
    EXPECT_EQ(One(g, 190, 500, 10).dx, 270);
    // 5 units in 10 ms stays 1:1.
    EXPECT_EQ(One(g, 195, 500, 20).dx, 5);
}

TEST(TouchpadMouse, TapClicksAndReleasesAfterTheDragWindow)
{
    using namespace touchpad_test;
    Gesture g;
    One(g, 500, 500, 0);
    One(g, 520, 510, 50); // within the slop
    EXPECT_EQ(Buttons(Lift(g, 100)), "L+");
    EXPECT_TRUE(g.LeftHeld());
    EXPECT_EQ(Buttons(g.Tick(200000)), "");
    EXPECT_EQ(Buttons(g.Tick((100 + 180) * 1000)), "L-");
    EXPECT_FALSE(g.LeftHeld());
}

TEST(TouchpadMouse, LongTouchOrMovedTouchIsNotATap)
{
    using namespace touchpad_test;
    Gesture g;
    One(g, 500, 500, 0);
    EXPECT_EQ(Buttons(Lift(g, 300)), "");
    One(g, 500, 500, 1000);
    One(g, 600, 500, 1050);
    EXPECT_EQ(Buttons(Lift(g, 1100)), "");
}

TEST(TouchpadMouse, TwoFingerTapIsARightClick)
{
    using namespace touchpad_test;
    Gesture g;
    Two(g, 500, 500, 0);
    Two(g, 505, 505, 40);
    EXPECT_EQ(Buttons(Lift(g, 80)), "R+R-");
    EXPECT_FALSE(g.LeftHeld());
}

TEST(TouchpadMouse, TwoFingersScrollLikeAWheel)
{
    using namespace touchpad_test;
    Gesture g;
    Two(g, 500, 600, 0);
    // A small wobble does not scroll, so a two-finger tap never scrolls.
    EXPECT_EQ(Two(g, 500, 580, 10).scroll, 0);
    // Past the slop, sliding up scrolls up: 80 pad units are one notch.
    Output out = Two(g, 500, 500, 20);
    EXPECT_EQ(out.scroll, 120);
    out = Two(g, 500, 580, 30);
    EXPECT_EQ(out.scroll, -120);
    out = Two(g, 580, 580, 40);
    EXPECT_EQ(out.hscroll, 120);
    EXPECT_EQ(out.dx, 0); // scrolling never moves the pointer
    EXPECT_EQ(Buttons(Lift(g, 50)), "");
}

TEST(TouchpadMouse, LiftingOneOfTwoFingersDoesNotJump)
{
    using namespace touchpad_test;
    Gesture g;
    Two(g, 500, 500, 0);
    Two(g, 500, 400, 20);
    // Finger 2 lifts; finger 1 stays where it is.
    Output out = One(g, 500, 400, 30);
    EXPECT_EQ(out.dx, 0);
    EXPECT_EQ(out.dy, 0);
    EXPECT_EQ(One(g, 503, 400, 40).dx, 3);
}

TEST(TouchpadMouse, TapThenTouchAgainDrags)
{
    using namespace touchpad_test;
    Gesture g;
    One(g, 500, 500, 0);
    EXPECT_EQ(Buttons(Lift(g, 50)), "L+");
    // The finger comes back before the press ends: the press is kept.
    EXPECT_EQ(Buttons(One(g, 500, 500, 150, false, 2)), "");
    EXPECT_EQ(Buttons(g.Tick(400000)), "");
    One(g, 600, 500, 400, false, 2);
    EXPECT_TRUE(g.LeftHeld());
    EXPECT_EQ(Buttons(Lift(g, 900)), "L-");
    EXPECT_FALSE(g.LeftHeld());
}

TEST(TouchpadMouse, TwoQuickTapsAreADoubleClick)
{
    using namespace touchpad_test;
    Gesture g;
    One(g, 500, 500, 0);
    EXPECT_EQ(Buttons(Lift(g, 50)), "L+");
    One(g, 500, 500, 120, false, 2);
    EXPECT_EQ(Buttons(Lift(g, 170)), "L-L+L-");
    EXPECT_FALSE(g.LeftHeld());
    EXPECT_EQ(Buttons(g.Tick(1000000)), "");
}

TEST(TouchpadMouse, PressingThePadForAShortcutNeitherClicksNorMoves)
{
    using namespace touchpad_test;
    Gesture g;
    One(g, 500, 500, 0);
    // Touchpad + Square: the press comes with a little finger travel.
    EXPECT_EQ(One(g, 520, 500, 20, true).dx, 0);
    EXPECT_EQ(One(g, 530, 500, 60, true).dx, 0);
    EXPECT_EQ(Buttons(Lift(g, 80)), "");
    // Right after the press, the next touch does not move yet.
    One(g, 500, 500, 100);
    EXPECT_EQ(One(g, 520, 500, 120).dx, 0);
    EXPECT_EQ(One(g, 540, 500, 400).dx, 20);
}

TEST(TouchpadMouse, ResetReleasesAHeldTap)
{
    using namespace touchpad_test;
    Gesture g;
    One(g, 500, 500, 0);
    Lift(g, 50);
    ASSERT_TRUE(g.LeftHeld());
    EXPECT_EQ(Buttons(g.Reset()), "L-");
    EXPECT_FALSE(g.LeftHeld());
    EXPECT_EQ(Buttons(g.Reset()), "");
}

/* What the right stick sends while held at (x, y) for total_us, one step every
 * 8 ms as the controller thread runs it. */
struct ScrollRun
{
    int travel_x = 0, travel_y = 0;
    int events_x = 0, events_y = 0;
    int smallest = 0; // the smallest wheel amount sent, in absolute units
    bool whole_steps = true;
    float remainder_x = 0.0f, remainder_y = 0.0f;
};

static void moonlight_scroll_hold(ScrollRun &run, int mode, int16_t x, int16_t y, uint64_t total_us)
{
    const int step = mode == MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL
                         ? MOONLIGHT_MOUSE_SCROLL_NOTCH
                         : MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP;
    for (uint64_t at = 0; at < total_us; at += MOONLIGHT_MOUSE_EMULATION_POLL_US)
    {
        int16_t amount_x, amount_y;
        moonlight_stream_mouse_scroll_step(mode, x, y, MOONLIGHT_MOUSE_EMULATION_POLL_US,
                                           &run.remainder_x, &run.remainder_y, &amount_x,
                                           &amount_y);
        for (const int amount : {(int)amount_x, (int)amount_y})
        {
            if (amount == 0)
                continue;
            run.whole_steps = run.whole_steps && amount % step == 0;
            if (run.smallest == 0 || abs(amount) < run.smallest)
                run.smallest = abs(amount);
        }
        run.travel_x += amount_x;
        run.travel_y += amount_y;
        run.events_x += amount_x != 0;
        run.events_y += amount_y != 0;
    }
}

static ScrollRun moonlight_scroll_run(int mode, int16_t x, int16_t y, uint64_t total_us)
{
    ScrollRun run;
    moonlight_scroll_hold(run, mode, x, y, total_us);
    return run;
}

TEST(StreamShortcuts, RightStickScrollsTenNotchesASecond)
{
    // A full push scrolls 10 notches a second, up, down, right and left, in
    // both scroll modes; up and right are positive, as the wheel counts them.
    for (const int mode : {MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL})
    {
        const int slack = mode == MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL
                              ? MOONLIGHT_MOUSE_SCROLL_NOTCH
                              : MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP;
        EXPECT_NEAR(moonlight_scroll_run(mode, 0, 32766, 1000000).travel_y, 10 * 120, slack);
        EXPECT_NEAR(moonlight_scroll_run(mode, 0, -32766, 1000000).travel_y, -10 * 120, slack);
        EXPECT_NEAR(moonlight_scroll_run(mode, 32766, 0, 1000000).travel_x, 10 * 120, slack);
        EXPECT_NEAR(moonlight_scroll_run(mode, -32766, 0, 1000000).travel_x, -10 * 120, slack);
        // The pointer's dead zone keeps a resting stick from scrolling.
        const ScrollRun rest = moonlight_scroll_run(mode, 7000, 7000, 1000000);
        EXPECT_EQ(rest.travel_x, 0);
        EXPECT_EQ(rest.travel_y, 0);
        EXPECT_EQ(moonlight_scroll_run(mode, 0, 0, 1000000).events_y, 0);
    }
    // A light push scrolls slowly.
    const int slow =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, 0, 18000, 1000000).travel_y;
    EXPECT_GT(slow, 0);
    EXPECT_LT(slow, 10 * 120 / 4);
}

TEST(StreamShortcuts, RightStickScrollStaysOnTheAxisNearIt)
{
    // Up with the stick leaning a little sideways scrolls straight up, at full
    // speed, instead of drifting the page sideways.
    for (const int16_t lean : {(int16_t)4000, (int16_t)-9000, (int16_t)14000})
    {
        // A full push, on the stick's rim.
        const int16_t push = (int16_t)lroundf(sqrtf(32766.0f * 32766.0f - (float)lean * lean));
        const ScrollRun up =
            moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, lean, push, 1000000);
        EXPECT_EQ(up.travel_x, 0) << lean;
        EXPECT_EQ(up.events_x, 0) << lean;
        EXPECT_NEAR(up.travel_y, 10 * 120, MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP) << lean;
        const ScrollRun side = moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL,
                                                    (int16_t)-push, lean, 1000000);
        EXPECT_EQ(side.travel_y, 0) << lean;
        EXPECT_NEAR(side.travel_x, -10 * 120, MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP) << lean;
    }
    // A push well off both axes still scrolls diagonally.
    const ScrollRun diagonal =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, 23169, -23169, 1000000);
    EXPECT_GT(diagonal.travel_x, 0);
    EXPECT_LT(diagonal.travel_y, 0);
    EXPECT_NEAR(diagonal.travel_x, -diagonal.travel_y, MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP);
}

TEST(StreamShortcuts, RightStickDiagonalIsNoFaster)
{
    // However far the stick goes, into a corner of its range or around its
    // rim, the scroll speed tops out at a full push straight up.
    const int16_t corners[][2] = {
        {32767, 32767}, {-32768, 32767}, {32767, -32768}, {-32768, -32768}};
    for (const auto &corner : corners)
    {
        float sx, sy;
        moonlight_stream_scroll_stick_speed(corner[0], corner[1], &sx, &sy);
        EXPECT_NEAR(sqrtf(sx * sx + sy * sy), MOONLIGHT_MOUSE_SCROLL_FULL_SPEED, 0.01f);
        EXPECT_NEAR(fabsf(sx), fabsf(sy), 0.01f);
    }
    for (int degrees = 0; degrees < 360; degrees += 5)
    {
        const float angle = (float)degrees * 3.14159265f / 180.0f;
        float sx, sy;
        moonlight_stream_scroll_stick_speed((int16_t)lroundf(32766.0f * cosf(angle)),
                                            (int16_t)lroundf(32766.0f * sinf(angle)), &sx, &sy);
        EXPECT_LE(sqrtf(sx * sx + sy * sy), MOONLIGHT_MOUSE_SCROLL_FULL_SPEED + 0.01f) << degrees;
    }
    const ScrollRun corner =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, 32767, 32767, 1000000);
    EXPECT_LT(corner.travel_y, 10 * 120);
    EXPECT_LT(corner.travel_x, 10 * 120);
}

TEST(StreamShortcuts, RightStickSmoothScrollSendsFifthsOfANotch)
{
    // A full push sends at most 50 wheel events a second, not one every 8 ms,
    // each a whole number of fifths of a notch.
    const ScrollRun full =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, 0, -32766, 1000000);
    EXPECT_TRUE(full.whole_steps);
    EXPECT_LE(full.events_y, 51);
    EXPECT_GE(full.events_y, 49);
    EXPECT_EQ(full.events_x, 0);
    // A light push still moves the page in steps smaller than a notch.
    const ScrollRun light =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, 0, 18000, 1000000);
    EXPECT_TRUE(light.whole_steps);
    EXPECT_EQ(light.smallest, MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP);
    EXPECT_GT(light.events_y, 1);
}

TEST(StreamShortcuts, RightStickNotchScrollSendsWholeNotches)
{
    // For programs that ignore a step smaller than a notch, every wheel event
    // is a whole notch, and a full push still scrolls 10 a second.
    const ScrollRun full =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL, 32766, 0, 1000000);
    EXPECT_TRUE(full.whole_steps);
    EXPECT_EQ(full.smallest, MOONLIGHT_MOUSE_SCROLL_NOTCH);
    EXPECT_NEAR(full.events_x, 10, 1);
    // A light push builds up to a notch.
    const ScrollRun light =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL, 0, 18000, 2000000);
    EXPECT_TRUE(light.whole_steps);
    EXPECT_GE(light.travel_y, MOONLIGHT_MOUSE_SCROLL_NOTCH);
    // Letting go before a notch builds up drops it: the next push starts
    // from nothing instead of jumping a notch at once.
    ScrollRun nudge;
    moonlight_scroll_hold(nudge, MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL, 0, 18000, 200000);
    EXPECT_EQ(nudge.travel_y, 0);
    EXPECT_GT(nudge.remainder_y, 0.0f);
    moonlight_scroll_hold(nudge, MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL, 0, 0, 8000);
    EXPECT_EQ(nudge.remainder_y, 0.0f);
    moonlight_scroll_hold(nudge, MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL, 0, 18000, 200000);
    EXPECT_EQ(nudge.travel_y, 0);
}

TEST(StreamShortcuts, RightStickSettingPicksScrollOrPointer)
{
    int16_t x, y;
    // Scrolling: the left stick alone moves the pointer, even when the right
    // stick is pushed further, and up on the stick is up the screen.
    for (const int mode : {MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL, MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL})
    {
        moonlight_stream_mouse_pointer_stick(mode, 1000, 2000, 30000, 30000, &x, &y);
        EXPECT_EQ(x, 1000);
        EXPECT_EQ(y, -2000);
        moonlight_stream_mouse_pointer_stick(mode, 0, 0, 30000, -30000, &x, &y);
        EXPECT_EQ(x, 0);
        EXPECT_EQ(y, 0);
    }
    // Pointer: whichever stick is pushed further moves it, as in Moonlight Qt,
    // and the right stick does not scroll.
    moonlight_stream_mouse_pointer_stick(MOONLIGHT_RIGHT_STICK_POINTER, 1000, 2000, -30000, 20000,
                                         &x, &y);
    EXPECT_EQ(x, -30000);
    EXPECT_EQ(y, -20000);
    moonlight_stream_mouse_pointer_stick(MOONLIGHT_RIGHT_STICK_POINTER, 25000, -5000, 100, 100, &x,
                                         &y);
    EXPECT_EQ(x, 25000);
    EXPECT_EQ(y, 5000);
    const ScrollRun pointer =
        moonlight_scroll_run(MOONLIGHT_RIGHT_STICK_POINTER, 0, 32766, 1000000);
    EXPECT_EQ(pointer.events_x + pointer.events_y, 0);
    EXPECT_EQ(pointer.remainder_y, 0.0f);
    EXPECT_LT((int)MOONLIGHT_RIGHT_STICK_POINTER, (int)MOONLIGHT_RIGHT_STICK_MODE_COUNT);
}

TEST(PhysicalInput, MapsUsbKeyboardLikeMoonlightQt)
{
    using prosperolight::physical_input::MapKey;

    EXPECT_EQ(MapKey(4).virtual_key, 0x41u);
    EXPECT_EQ(MapKey(29).virtual_key, 0x5au);
    EXPECT_EQ(MapKey(30).virtual_key, 0x31u);
    EXPECT_EQ(MapKey(39).virtual_key, 0x30u);
    EXPECT_EQ(MapKey(40).virtual_key, 0x0du);
    EXPECT_EQ(MapKey(80).virtual_key, 0x25u);
    EXPECT_EQ(MapKey(58).virtual_key, 0x70u);
    EXPECT_EQ(MapKey(69).virtual_key, 0x7bu);
    EXPECT_EQ(MapKey(100).virtual_key, 0xe2u);
    EXPECT_EQ(MapKey(100).flags, prosperolight::physical_input::kNonNormalized);
    EXPECT_EQ(MapKey(135).virtual_key, 0xc1u); // ABNT2 /?
    EXPECT_EQ(MapKey(135).flags, prosperolight::physical_input::kNonNormalized);
    EXPECT_EQ(MapKey(133).virtual_key, 0xc2u); // ABNT2 keypad "."
    EXPECT_FALSE(static_cast<bool>(MapKey(0)));
}

TEST(PhysicalInput, ConvertsBothSidesOfEveryModifier)
{
    using namespace prosperolight::physical_input;

    EXPECT_EQ(MoonlightModifiers(kLeftShift | kRightShift), kModifierShift);
    EXPECT_EQ(MoonlightModifiers(kRightControl | kLeftAlt | kRightMeta),
              kModifierControl | kModifierAlt | kModifierMeta);
    EXPECT_EQ(MapKey(ModifierUsage(kLeftControl)).virtual_key, 0xa2u);
    EXPECT_EQ(MapKey(ModifierUsage(kRightMeta)).virtual_key, 0x5cu);
}

namespace
{
prosperolight::keyboard::State KeysDown(uint32_t modifiers, std::initializer_list<uint16_t> keys)
{
    prosperolight::keyboard::State state;
    state.modifiers = modifiers;
    std::copy(keys.begin(), keys.end(), state.keys);
    return state;
}
} // namespace

TEST(KeyboardControl, KeysMapToTheControllersButtons)
{
    using namespace prosperolight::keyboard;
    EXPECT_EQ(ControlFor(82, 0), Up);
    EXPECT_EQ(ControlFor(81, 0), Down);
    EXPECT_EQ(ControlFor(80, 0), Left);
    EXPECT_EQ(ControlFor(79, 0), Right);
    EXPECT_EQ(ControlFor(40, 0), Confirm);
    EXPECT_EQ(ControlFor(88, 0), Confirm);
    EXPECT_EQ(ControlFor(41, 0), Back);
    EXPECT_EQ(ControlFor(43, 0), NextPage);
    EXPECT_EQ(ControlFor(43, prosperolight::physical_input::kRightShift), PreviousPage);
    EXPECT_EQ(ControlFor(78, 0), JumpForward);
    EXPECT_EQ(ControlFor(75, 0), JumpBack);
    EXPECT_EQ(ControlFor(58, 0), Options);
    EXPECT_EQ(ControlFor(59, 0), Triangle);
    EXPECT_EQ(ControlFor(76, 0), Square);
    // Letters control nothing, and neither do Alt+Tab or Ctrl+Enter.
    EXPECT_EQ(ControlFor(4, 0), 0u);
    EXPECT_EQ(ControlFor(43, prosperolight::physical_input::kLeftAlt), 0u);
    EXPECT_EQ(ControlFor(40, prosperolight::physical_input::kLeftControl), 0u);
}

TEST(KeyboardControl, TypesAUsLayout)
{
    using namespace prosperolight::keyboard;
    const uint32_t shift = prosperolight::physical_input::kLeftShift;
    std::string plain, shifted;
    for (uint16_t usage = 4; usage <= 56; ++usage)
    {
        if (usage >= 40 && usage <= 44)
            continue;
        plain += CharacterFor(usage, 0, false);
        shifted += CharacterFor(usage, shift, false);
    }
    EXPECT_EQ(plain, "abcdefghijklmnopqrstuvwxyz1234567890-=[]\\\\;'`,./");
    EXPECT_EQ(shifted, "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()_+{}||:\"~<>?");
    EXPECT_EQ(CharacterFor(44, 0, false), ' ');
    EXPECT_EQ(CharacterFor(42, 0, false), '\b');
    EXPECT_EQ(CharacterFor(40, 0, false), '\n');
    // Caps Lock changes letters only, and Shift undoes it.
    EXPECT_EQ(CharacterFor(4, 0, true), 'A');
    EXPECT_EQ(CharacterFor(4, shift, true), 'a');
    EXPECT_EQ(CharacterFor(30, 0, true), '1');
    // The keypad types digits; shortcuts and keys such as F1 type nothing.
    EXPECT_EQ(CharacterFor(98, 0, false), '0');
    EXPECT_EQ(CharacterFor(99, 0, false), '.');
    EXPECT_EQ(CharacterFor(6, prosperolight::physical_input::kLeftControl, false), 0);
    EXPECT_EQ(CharacterFor(58, 0, false), 0);
}

TEST(KeyboardControl, LauncherKeysPressReleaseAndRepeat)
{
    using namespace prosperolight::keyboard;
    Tracker tracker;
    const auto frame = [&](std::initializer_list<State> samples, uint64_t now)
    {
        tracker.begin(false);
        for (const State &state : samples)
            tracker.sample(0, state, true, true);
        return tracker.end(now);
    };
    // A tap within one frame still counts.
    Tracker::Frame now = frame({KeysDown(0, {40}), KeysDown(0, {})}, 1000);
    EXPECT_EQ(now.pressed, Confirm);
    EXPECT_EQ(now.released, Confirm);
    EXPECT_EQ(now.held, 0u);
    EXPECT_TRUE(now.used);
    EXPECT_TRUE(now.connected);

    // An arrow steps at once, pauses, then repeats at the controller's rate.
    now = frame({KeysDown(0, {81})}, 10000);
    EXPECT_EQ(now.direction, Down);
    EXPECT_FALSE(now.repeat);
    EXPECT_EQ(frame({}, 10000 + Tracker::kRepeatDelayUs - 1).direction, 0u);
    now = frame({}, 10000 + Tracker::kRepeatDelayUs);
    EXPECT_EQ(now.direction, Down);
    EXPECT_TRUE(now.repeat);
    EXPECT_FALSE(now.used);
    EXPECT_EQ(frame({}, 20000 + Tracker::kRepeatDelayUs).direction, 0u);
    EXPECT_EQ(frame({}, 10000 + Tracker::kRepeatDelayUs + Tracker::kRepeatIntervalUs).direction,
              Down);
    // A second arrow takes over; letting it go returns to the first after a pause.
    EXPECT_EQ(frame({KeysDown(0, {81, 79})}, 1000000).direction, Right);
    EXPECT_EQ(frame({KeysDown(0, {81})}, 1010000).direction, 0u);
    EXPECT_EQ(frame({}, 1010000 + Tracker::kRepeatDelayUs).direction, Down);
    EXPECT_EQ(frame({KeysDown(0, {})}, 2000000).released, Down);
    EXPECT_EQ(frame({}, 9000000).direction, 0u);

    // Esc held stays held; losing the keyboard lets it go and says so once.
    EXPECT_EQ(frame({KeysDown(0, {41})}, 9100000).pressed, Back);
    EXPECT_EQ(frame({}, 9200000).held, Back);
    tracker.begin(false);
    tracker.sample(0, KeysDown(0, {41}), true, false);
    now = tracker.end(9300000);
    EXPECT_TRUE(now.lost);
    EXPECT_EQ(now.held, 0u);
    EXPECT_EQ(now.released, Back);
    tracker.begin(false);
    tracker.sample(0, State{}, false, false);
    now = tracker.end(9400000);
    EXPECT_FALSE(now.lost);
    EXPECT_FALSE(now.connected);
}

TEST(KeyboardControl, KeysAreTextWhileAFieldIsOpen)
{
    using namespace prosperolight::keyboard;
    const uint32_t shift = prosperolight::physical_input::kLeftShift;
    Tracker tracker;
    const auto frame = [&](std::initializer_list<State> samples, uint64_t now, bool typing = true)
    {
        tracker.begin(typing);
        for (const State &state : samples)
            tracker.sample(0, state, true, true);
        return tracker.end(now);
    };
    // The Enter that opened the field is not an answer to it.
    EXPECT_EQ(frame({KeysDown(0, {40})}, 1000, false).pressed, Confirm);
    EXPECT_EQ(frame({}, 2000).text, "");
    EXPECT_EQ(frame({}, 5000000).text, "");
    EXPECT_EQ(frame({KeysDown(0, {})}, 5001000).text, "");

    Tracker::Frame now = frame({KeysDown(shift, {4}), KeysDown(0, {5}), KeysDown(0, {5, 44}),
                                KeysDown(0, {43}), KeysDown(0, {58}), KeysDown(0, {82}),
                                KeysDown(0, {76}), KeysDown(0, {40}), KeysDown(0, {})},
                               5002000);
    EXPECT_EQ(now.text, "Ab \n");
    EXPECT_EQ(now.pressed, 0u);
    EXPECT_EQ(now.direction, 0u);
    EXPECT_EQ(frame({KeysDown(0, {41})}, 5003000).pressed, Back);

    // Backspace repeats; Enter does not.
    EXPECT_EQ(frame({KeysDown(0, {42})}, 6000000).text, "\b");
    EXPECT_EQ(frame({}, 6000000 + Tracker::kRepeatDelayUs).text, "\b");
    EXPECT_EQ(frame({KeysDown(0, {40})}, 7000000).text, "\n");
    EXPECT_EQ(frame({}, 9000000).text, "");
    // Caps Lock.
    EXPECT_EQ(frame({KeysDown(0, {57}), KeysDown(0, {}), KeysDown(0, {4})}, 9100000).text, "A");
}

TEST(KeyboardControl, StreamShortcutsNeedAllThreeModifiers)
{
    using namespace prosperolight::keyboard;
    using namespace prosperolight::physical_input;
    const uint32_t chord = kRightControl | kLeftAlt | kRightShift;
    EXPECT_EQ(ShortcutFor(18, chord), Shortcut::Menu);
    EXPECT_EQ(ShortcutFor(22, chord), Shortcut::Statistics);
    EXPECT_EQ(ShortcutFor(20, chord), Shortcut::Disconnect);
    EXPECT_EQ(ShortcutFor(4, chord), Shortcut::None);
    EXPECT_EQ(ShortcutFor(20, kLeftControl | kLeftAlt), Shortcut::None);
    EXPECT_EQ(ShortcutFor(20, kLeftAlt | kLeftShift), Shortcut::None);
    EXPECT_EQ(ShortcutFor(20, chord | kLeftMeta), Shortcut::None);

    // The key stays from the PC until it is let go, whatever happens to the modifiers.
    StreamKeys keys;
    EXPECT_EQ(keys.update(KeysDown(chord, {22})), Shortcut::Statistics);
    EXPECT_EQ(keys.for_pc().modifiers, chord);
    EXPECT_FALSE(keys.for_pc().has(22));
    EXPECT_EQ(keys.update(KeysDown(0, {22, 4})), Shortcut::None);
    EXPECT_FALSE(keys.for_pc().has(22));
    EXPECT_TRUE(keys.for_pc().has(4));
    keys.update(KeysDown(0, {}));
    keys.update(KeysDown(0, {22}));
    EXPECT_TRUE(keys.for_pc().has(22));
    keys.withhold_all();
    EXPECT_TRUE(keys.for_pc().empty());
}

TEST(PhysicalInput, ClampsNativeMouseRangesForMoonlightPackets)
{
    using namespace prosperolight::physical_input;

    EXPECT_EQ(ClampMotion(40000), INT16_MAX);
    EXPECT_EQ(ClampMotion(-40000), INT16_MIN);
    EXPECT_EQ(ClampMotion(12), 12);
    EXPECT_EQ(ClampScroll(200), INT8_MAX);
    EXPECT_EQ(ClampScroll(-200), -INT8_MAX);
}

TEST(StreamKeyboard, RowsFillTheSameWidthWithoutOverlap)
{
    for (const moonlight_keyboard_layout &layout : moonlight_keyboard_layouts)
        for (uint32_t row = 0; row < moonlight_keyboard_row_count; ++row)
        {
            uint32_t edge = 0;
            for (uint32_t index = layout.row_offsets[row]; index < layout.row_offsets[row + 1];
                 ++index)
            {
                const moonlight_keyboard_key &key = layout.keys[index];
                EXPECT_EQ(key.row, row) << layout.name << " key " << index;
                EXPECT_GE(key.x, edge) << layout.name << " key " << index;
                edge = key.x + key.width;
            }
            EXPECT_LE(edge, moonlight_keyboard_units) << layout.name;
        }
}

TEST(StreamKeyboard, EveryLayoutOpensOnTheAKey)
{
    for (const moonlight_keyboard_layout &layout : moonlight_keyboard_layouts)
    {
        EXPECT_EQ(layout.row_offsets[moonlight_keyboard_row_count], layout.key_count);
        EXPECT_STREQ(moonlight_keyboard_label(layout, layout.home_key, false), "a") << layout.name;
    }
}

TEST(StreamKeyboard, NavigationWrapsAndFollowsTheKeyColumn)
{
    const moonlight_keyboard_layout &layout =
        moonlight_keyboard_layout_for(MOONLIGHT_KEYBOARD_ABNT2);
    // Row 1 starts with the ' key (17) and ends with the keypad's - (37).
    EXPECT_EQ(moonlight_keyboard_move(layout, 17, -1, 0), 37u);
    EXPECT_EQ(moonlight_keyboard_move(layout, 37, 1, 0), 17u);
    // Down from "a" lands on "z", under it.
    const uint32_t below = moonlight_keyboard_move(layout, layout.home_key, 0, 1);
    EXPECT_EQ(moonlight_keyboard_row(layout, below), 4u);
    EXPECT_STREQ(moonlight_keyboard_label(layout, below, false), "z");
    // Up from the top row wraps to the bottom row.
    EXPECT_EQ(moonlight_keyboard_row(layout, moonlight_keyboard_move(layout, 0, 0, -1)), 5u);
    // The up arrow sits above the down arrow.
    const int up = moonlight_keyboard_find(layout, 0x26);
    ASSERT_GE(up, 0);
    EXPECT_EQ(layout.keys[moonlight_keyboard_move(layout, (uint32_t)up, 0, 1)].virtual_key, 0x28u);
    // An index from a longer layout falls back to the home key.
    const moonlight_keyboard_layout &us = moonlight_keyboard_layout_for(MOONLIGHT_KEYBOARD_US);
    EXPECT_EQ(moonlight_keyboard_move(us, 108, 0, 0), us.home_key);
}

TEST(StreamKeyboard, Abnt2KeysSendTheirPhysicalPositions)
{
    const moonlight_keyboard_layout &layout =
        moonlight_keyboard_layout_for(MOONLIGHT_KEYBOARD_ABNT2);
    const int cedilla = moonlight_keyboard_find(layout, 0xba);
    ASSERT_GE(cedilla, 0);
    EXPECT_STREQ(moonlight_keyboard_label(layout, (uint32_t)cedilla, false), "\xc3\xa7");
    EXPECT_STREQ(moonlight_keyboard_label(layout, (uint32_t)cedilla, false, true), "\xc3\x87");
    const int slash = moonlight_keyboard_find(layout, 0xc1);
    ASSERT_GE(slash, 0);
    EXPECT_STREQ(moonlight_keyboard_label(layout, (uint32_t)slash, true), "?");
    EXPECT_EQ(layout.keys[slash].flags, MOONLIGHT_KEYBOARD_NON_NORMALIZED);
    // Caps Lock swaps letters only.
    EXPECT_STREQ(moonlight_keyboard_label(layout, layout.home_key, false, true), "A");
    EXPECT_STREQ(moonlight_keyboard_label(layout, 18, false, true), "1");
}

TEST(StreamKeyboard, UsKeysMatchAnAnsiKeyboard)
{
    const moonlight_keyboard_layout &layout = moonlight_keyboard_layout_for(MOONLIGHT_KEYBOARD_US);
    const int semicolon = moonlight_keyboard_find(layout, 0xba);
    ASSERT_GE(semicolon, 0);
    EXPECT_STREQ(moonlight_keyboard_label(layout, (uint32_t)semicolon, true), ":");
    EXPECT_LT(moonlight_keyboard_find(layout, 0xc1), 0);
    EXPECT_LT(moonlight_keyboard_find(layout, 0xe2), 0);
    for (uint32_t index = 0; index < layout.key_count; ++index)
        EXPECT_EQ(layout.keys[index].flags, 0u) << index;
}

TEST(StreamShortcuts, ParsesFormatsAndSortsModifiersFirst)
{
    using namespace prosperolight::shortcuts;
    Shortcut shortcut{};
    ASSERT_TRUE(parse(shortcut, "|1B+A0+A2\n"));
    EXPECT_EQ(shortcut.count, 3);
    EXPECT_EQ(shortcut.keys[0], kCtrl);
    EXPECT_EQ(shortcut.keys[1], kShift);
    EXPECT_EQ(shortcut.keys[2], 0x1b);
    EXPECT_STREQ(shortcut.name, "Ctrl + Shift + Esc");
    char line[128];
    format(shortcut, line, sizeof(line));
    EXPECT_STREQ(line, "Ctrl + Shift + Esc|A2+A0+1B");
    EXPECT_FALSE(parse(shortcut, "no keys|"));
    EXPECT_FALSE(parse(shortcut, "too many|41+42+43+44+45"));
}

TEST(StreamShortcuts, ToggleAddsRemovesAndCapsAtFourKeys)
{
    using namespace prosperolight::shortcuts;
    uint16_t keys[kMaxKeys]{};
    uint8_t count = 0;
    EXPECT_TRUE(toggle_key(keys, count, 0x41));
    EXPECT_TRUE(toggle_key(keys, count, 0x42));
    EXPECT_TRUE(toggle_key(keys, count, 0x41));
    EXPECT_EQ(count, 1);
    EXPECT_EQ(keys[0], 0x42);
    EXPECT_TRUE(toggle_key(keys, count, 0x43));
    EXPECT_TRUE(toggle_key(keys, count, 0x44));
    EXPECT_TRUE(toggle_key(keys, count, 0x45));
    EXPECT_FALSE(toggle_key(keys, count, 0x46));
    EXPECT_STREQ(key_name(moonlight_keyboard_layout_for(MOONLIGHT_KEYBOARD_ABNT2), 0xba),
                 "\xc3\x87");
    EXPECT_STREQ(key_name(moonlight_keyboard_layout_for(MOONLIGHT_KEYBOARD_US), 0xba), ";");
}

TEST(StreamPanel, MenuShortcutIsTouchpadPlusOptions)
{
    EXPECT_TRUE(
        moonlight_stream_menu_requested(MOONLIGHT_PS5_PAD_TOUCHPAD | MOONLIGHT_PS5_PAD_OPTIONS));
    EXPECT_FALSE(moonlight_stream_menu_requested(MOONLIGHT_PS5_PAD_OPTIONS));
    EXPECT_EQ(stream_panel::scroll_to(0, 12, 30), 12u - stream_panel::kListVisible + 1u);
    EXPECT_EQ(stream_panel::scroll_to(5, 2, 30), 2u);
    EXPECT_EQ(stream_panel::scroll_to(4, 2, 5), 0u);
}

TEST(StreamPanel, MenuDockMovesByRows)
{
    using namespace stream_panel;
    EXPECT_EQ(menu_move(MenuKeyboard, 1, 0), MenuMouse);
    EXPECT_EQ(menu_move(MenuMouse, 1, 0), MenuKeyboard);
    EXPECT_EQ(menu_move(MenuMouse, 0, 1), MenuStatistics);
    EXPECT_EQ(menu_move(MenuStatistics, 0, 1), MenuSendText);
    EXPECT_EQ(menu_move(MenuSendText, 0, 1), MenuSettings);
    EXPECT_EQ(menu_move(MenuSettings, 0, -1), MenuSendText);
    EXPECT_EQ(menu_move(MenuSettings, -1, 0), MenuSettings);
    // Without PC commands their row is skipped both ways.
    EXPECT_EQ(menu_move(MenuSettings, 0, 1, false), MenuResume);
    EXPECT_EQ(menu_move(MenuResume, 0, -1, false), MenuSettings);
    EXPECT_EQ(menu_move(MenuSettings, 0, 1, true), MenuCommands);
    EXPECT_EQ(menu_move(MenuCommands, 1, 0, true), MenuCommands);
    EXPECT_EQ(menu_move(MenuCommands, 0, 1, true), MenuResume);
    EXPECT_EQ(menu_move(MenuResume, 0, -1, true), MenuCommands);
    EXPECT_EQ(menu_move(MenuResume, 0, 1), MenuDisconnect);
    EXPECT_EQ(menu_move(MenuDisconnect, 1, 0), MenuQuitGame);
    EXPECT_EQ(menu_move(MenuQuitGame, 0, 1), MenuMouse);
    EXPECT_EQ(menu_move(MenuKeyboard, 0, -1), MenuDisconnect);
    // Every entry is reachable.
    bool seen[MenuItemCount] = {};
    for (uint32_t r = 0; r < kMenuRowCount; ++r)
        seen[kMenuRows[r][0]] = seen[kMenuRows[r][1]] = true;
    for (bool entry : seen)
        EXPECT_TRUE(entry);
}

TEST(StreamPanel, SendTextPageMovesBetweenItsActionsAndTheKeys)
{
    using namespace stream_panel;
    using namespace prosperolight::send_text;
    for (uint8_t layout_id = 0; layout_id < MOONLIGHT_KEYBOARD_LAYOUT_COUNT; ++layout_id)
        for (Clipboard clipboard : {Clipboard::NotOffered, Clipboard::NotAllowed})
        {
            Snapshot s{};
            s.kind = Kind::send_text;
            s.layout = layout_id;
            s.clipboard = (uint8_t)clipboard;
            uint8_t actions[ActionCount];
            const uint32_t count = text_actions(s, actions);
            // The clipboard is not offered where the PC does not have it.
            EXPECT_EQ(count, clipboard == Clipboard::NotOffered ? 2u : 3u);
            EXPECT_EQ(std::count(actions, actions + count, ActionCopy),
                      clipboard == Clipboard::NotOffered ? 0 : 1);
            // Right goes through the actions and wraps.
            s.selected = text_selection(ActionType);
            for (uint32_t i = 1; i <= count; ++i)
            {
                s.selected = text_move(s, 1, 0);
                EXPECT_EQ(s.selected, text_selection((Action)actions[i % count]));
            }
            s.selected = text_move(s, -1, 0);
            EXPECT_EQ(s.selected, text_selection(ActionHide));
            // Every key and action is reached, and never a function key.
            std::vector<uint32_t> found{layout(s).home_key};
            for (size_t at = 0; at < found.size(); ++at)
                for (const auto &[h, v] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}})
                {
                    s.selected = found[at];
                    const uint32_t next = text_move(s, h, v);
                    EXPECT_TRUE(next >= kFirstTextAction ||
                                (next >= layout(s).row_offsets[1] && next < layout(s).key_count));
                    if (std::find(found.begin(), found.end(), next) == found.end())
                        found.push_back(next);
                }
            EXPECT_EQ(found.size(), layout(s).key_count - layout(s).row_offsets[1] + count);
        }
}

TEST(StreamPanel, SendTextPageShowsHidesAndForgetsTheText)
{
    using namespace prosperolight::send_text;
    std::vector<uint8_t> surface(OVERLAY_SURFACE_BYTES, 0);
    prosperolight::shortcuts::CustomList custom{};
    stream_panel::Snapshot s{};
    s.kind = stream_panel::Kind::send_text;
    s.selected = stream_panel::text_selection(ActionType);
    const auto draw = [&](const char *value, bool hidden)
    {
        Text text;
        for (const char *at = value; *at; ++at)
            EXPECT_TRUE(text.insert(std::string(1, *at).c_str()));
        s.text_hidden = hidden;
        stream_panel::publish_text(text);
        stream_overlay::refresh_panel_surface(surface.data(), s, custom, 0, true);
        return surface;
    };
    EXPECT_NE(draw("Horse", false), draw("House", false));
    // Hidden, only the number of characters shows.
    EXPECT_EQ(draw("Horse", true), draw("House", true));
    EXPECT_NE(draw("Horse", true), draw("Horses", true));
    // The longest text draws, scrolled to the caret.
    draw(std::string(kMaxCharacters, 'W').c_str(), false);
    Text kept;
    stream_panel::read_text(kept);
    EXPECT_EQ(kept.characters(), kMaxCharacters);
    stream_panel::hide();
    stream_panel::read_text(kept);
    EXPECT_TRUE(kept.empty());
    EXPECT_TRUE(std::all_of(std::begin(kept.bytes), std::end(kept.bytes),
                            [](char byte) { return byte == 0; }));
}

TEST(SendText, EditsWholeCharacters)
{
    using namespace prosperolight::send_text;
    Text text;
    for (const char *character : {"a", "é", "€", "😀", "b"})
        EXPECT_TRUE(text.insert(character));
    EXPECT_STREQ(text.bytes, "aé€😀b");
    EXPECT_EQ(text.characters(), 5u);
    text.left();
    text.left();
    EXPECT_TRUE(text.insert("c"));
    EXPECT_STREQ(text.bytes, "aé€c😀b");
    EXPECT_TRUE(text.erase_after());
    EXPECT_TRUE(text.erase_before());
    EXPECT_TRUE(text.erase_before());
    EXPECT_STREQ(text.bytes, "aéb");
    text.home();
    EXPECT_FALSE(text.erase_before());
    text.right();
    text.right();
    EXPECT_TRUE(text.erase_before());
    EXPECT_STREQ(text.bytes, "ab");
    text.end();
    EXPECT_FALSE(text.erase_after());
    // Not one printable character.
    for (const char *wrong : {"", "ab", "\n", "\x7f", "\xc3", "\xa9", "\xff"})
        EXPECT_FALSE(text.insert(wrong));
    EXPECT_STREQ(text.bytes, "ab");
    // What was erased or cleared is gone from memory too.
    EXPECT_TRUE(std::all_of(text.bytes + 2, std::end(text.bytes), [](char b) { return b == 0; }));
    text.clear();
    EXPECT_TRUE(text.empty() && text.caret == 0);
    EXPECT_TRUE(
        std::all_of(std::begin(text.bytes), std::end(text.bytes), [](char b) { return b == 0; }));
    // Full: the longest characters fit, one more does not.
    for (size_t i = 0; i < kMaxCharacters; ++i)
        ASSERT_TRUE(text.insert("😀"));
    EXPECT_EQ(text.length, kMaxBytes);
    EXPECT_FALSE(text.insert("a"));
    EXPECT_TRUE(text.erase_before());
    EXPECT_TRUE(text.insert("a"));
}

TEST(SendText, WritesAccents)
{
    using namespace prosperolight::send_text;
    Text text;
    // The accent button goes through a letter's forms and comes back.
    EXPECT_FALSE(text.accent());
    text.insert("x");
    EXPECT_FALSE(text.accent());
    text.insert("n");
    for (const char *form : {"xñ", "xń", "xň", "xņ", "xn"})
    {
        EXPECT_TRUE(text.accent());
        EXPECT_STREQ(text.bytes, form);
    }
    // ABNT2's dead keys join the letter after them.
    const auto typed = [&](std::initializer_list<const char *> keys, bool dead_keys)
    {
        text.clear();
        for (const char *key : keys)
            EXPECT_TRUE(text.type(key, dead_keys));
        return std::string(text.bytes);
    };
    EXPECT_EQ(typed({"n", "~", "a", "o"}, true), "não");
    EXPECT_EQ(typed({"¨", "u", "^", "E", "´", "c", "`", "a"}, true), "üÊćà");
    EXPECT_EQ(typed({"~", " ", "a"}, true), "~a");
    EXPECT_EQ(typed({"~", "x"}, true), "~x");
    EXPECT_EQ(typed({"~", "~", "a"}, true), "~ã");
    EXPECT_EQ(typed({"~", "a"}, false), "~a");
    for (const auto &key : kDeadKeys)
        for (const char *letter = key.letters; *letter; ++letter)
        {
            const std::string joined = typed({key.mark, std::string(1, *letter).c_str()}, true);
            EXPECT_EQ(whole_character(joined.c_str(), joined.size()), joined.size()) << joined;
            EXPECT_GT(joined.size(), 1u);
        }
    // The panel's font can draw every one of them.
    std::set<uint32_t> baked;
    std::ifstream list("tools/i18n/codepoints.txt");
    for (std::string line; std::getline(list, line);)
        baked.insert((uint32_t)std::stoul(line, nullptr, 16));
    ASSERT_GT(baked.size(), 100u);
    std::string all;
    for (const char *variants : kVariants)
        all += variants;
    for (const auto &key : kDeadKeys)
        all = all + key.mark + key.joined;
    for (const char *at = all.c_str(); *at;)
        EXPECT_TRUE(baked.count(stream_overlay::overlay_next_codepoint(at))) << at;
}

TEST(SendText, SplitsBetweenCharactersOnly)
{
    using namespace prosperolight::send_text;
    std::string text;
    for (int i = 0; i < 40; ++i)
        text += i % 4 == 0 ? "a" : i % 4 == 1 ? "é" : i % 4 == 2 ? "€" : "😀";
    size_t parts = 0;
    for (size_t at = 0; at < text.size(); ++parts)
    {
        const size_t part = part_size(text.data() + at, text.size() - at);
        ASSERT_GT(part, 0u);
        ASSERT_LE(part, kPartBytes);
        for (size_t i = at; i < at + part;)
        {
            const size_t size = whole_character(text.data() + i, at + part - i);
            ASSERT_GT(size, 0u);
            i += size;
        }
        at += part;
    }
    EXPECT_GE(parts, text.size() / kPartBytes);
    EXPECT_EQ(part_size("é", 1), 0u); // half a character is not sent
    EXPECT_EQ(part_size("", 0), 0u);
}

TEST(SendText, ClipboardFollowsWhatThePcReports)
{
    using namespace prosperolight::send_text;
    EXPECT_EQ(clipboard(false, 0, false), Clipboard::NotOffered); // Sunshine
    EXPECT_EQ(clipboard(false, ~0u, true), Clipboard::NotOffered);
    EXPECT_EQ(clipboard(true, ~0u, false), Clipboard::NotOffered); // Apollo on Linux
    EXPECT_EQ(clipboard(true, ~kPermissionClipboardSet, true), Clipboard::NotAllowed);
    EXPECT_EQ(clipboard(true, kPermissionClipboardSet, true), Clipboard::Available);
}

namespace send_text_test
{
std::mutex lock;
std::vector<std::string> parts;
std::string copied;
int answer;
std::atomic<bool> waits, interrupted;

const prosperolight::send_text::Sender::Calls calls = {
    [](const char *text, unsigned length)
    {
        const std::lock_guard<std::mutex> guard(lock);
        parts.emplace_back(text, length);
        return parts.size() == 3 ? answer : 0;
    },
    [](void *, const char *text, size_t length)
    {
        while (waits && !interrupted)
            std::this_thread::yield();
        copied.assign(text, length);
        return interrupted ? -5 : answer;
    },
    [] { interrupted = true; },
    [] { interrupted = false; },
    [] { std::this_thread::yield(); },
    nullptr,
};
} // namespace send_text_test

TEST(SendText, SenderTypesInOrderCopiesAndStops)
{
    using namespace prosperolight::send_text;
    using namespace send_text_test;
    Sender sender;
    Sender::Result result{};
    Text text;
    const auto finish = [&]
    {
        while (!sender.poll(result))
            std::this_thread::yield();
        return result.code;
    };
    EXPECT_FALSE(sender.start(ActionType, text, calls)); // nothing to send
    std::string expected;
    for (int i = 0; i < 200; ++i)
    {
        const char *character = i % 3 ? "é" : "a";
        ASSERT_TRUE(text.insert(character));
        expected += character;
    }
    parts.clear();
    answer = 0;
    ASSERT_TRUE(sender.start(ActionType, text, calls));
    EXPECT_FALSE(sender.start(ActionType, text, calls)); // one at a time
    EXPECT_EQ(finish(), 0);
    EXPECT_EQ(result.action, ActionType);
    EXPECT_FALSE(sender.busy() || sender.poll(result));
    std::string joined;
    for (const std::string &part : parts)
        joined += part;
    EXPECT_EQ(joined, expected);
    // A part that is refused ends it.
    parts.clear();
    answer = -2;
    ASSERT_TRUE(sender.start(ActionType, text, calls));
    EXPECT_EQ(finish(), -2);
    EXPECT_EQ(parts.size(), 3u);
    // The clipboard gets the whole text at once, and its answer comes back.
    answer = -11;
    ASSERT_TRUE(sender.start(ActionCopy, text, calls));
    EXPECT_EQ(finish(), -11);
    EXPECT_EQ(result.action, ActionCopy);
    EXPECT_EQ(copied, expected);
    // The end of the stream does not wait for a PC that says nothing.
    waits = true;
    ASSERT_TRUE(sender.start(ActionCopy, text, calls));
    sender.stop();
    EXPECT_FALSE(sender.busy() || sender.poll(result) || interrupted);
    waits = false;
}

TEST(StreamPanel, PanelsDrawInTheirOwnSurface)
{
    std::vector<uint8_t> surface(OVERLAY_SURFACE_BYTES, 0);
    prosperolight::shortcuts::CustomList custom{};
    stream_panel::Snapshot s{};
    const stream_panel::Kind kinds[] = {stream_panel::Kind::menu,
                                        stream_panel::Kind::keyboard,
                                        stream_panel::Kind::shortcuts,
                                        stream_panel::Kind::settings,
                                        stream_panel::Kind::editor,
                                        stream_panel::Kind::commands,
                                        stream_panel::Kind::command_options,
                                        stream_panel::Kind::send_text};
    for (stream_panel::Kind kind : kinds)
        for (int safe = 0; safe < 2; ++safe)
        {
            s.kind = kind;
            stream_overlay::refresh_panel_surface(surface.data(), s, custom, 0, safe != 0);
            const auto &layout = stream_overlay::panel_surface;
            const bool keyboard = kind == stream_panel::Kind::keyboard ||
                                  kind == stream_panel::Kind::editor ||
                                  kind == stream_panel::Kind::send_text;
            EXPECT_EQ(layout.width, keyboard ? KEYBOARD_WIDTH : DOCK_WIDTH);
            EXPECT_EQ(layout.height, keyboard ? KEYBOARD_HEIGHT : DOCK_HEIGHT);
            EXPECT_EQ(layout.anchor,
                      keyboard ? stream_overlay::Anchor::bottom : stream_overlay::Anchor::right);
            // Colour reaches the chroma plane (the button symbols, the focus border).
            const size_t luma = size_t(layout.width) * layout.height;
            EXPECT_TRUE(std::any_of(surface.begin() + luma, surface.begin() + luma + luma / 2u,
                                    [](uint8_t c) { return c < 110u || c > 146u; }));
            // With a keyboard the hints are key caps, on the same surface.
            const std::vector<uint8_t> buttons = surface;
            s.key_names = 1;
            stream_overlay::refresh_panel_surface(surface.data(), s, custom, 0, safe != 0);
            s.key_names = 0;
            EXPECT_EQ(layout.width, keyboard ? KEYBOARD_WIDTH : DOCK_WIDTH);
            EXPECT_NE(surface, buttons);
        }
    // At 4K the dock sits at the right edge and the keyboard at the bottom, scaled 2x.
    const auto dock = stream_overlay::place(
        {DOCK_WIDTH, DOCK_HEIGHT, stream_overlay::Anchor::right}, 3840, 2160, false);
    EXPECT_EQ(dock.scale, 2u);
    EXPECT_EQ(dock.x, 3840u - DOCK_WIDTH * 2u);
    EXPECT_EQ(dock.y, 0u);
    const auto board = stream_overlay::place(
        {KEYBOARD_WIDTH, KEYBOARD_HEIGHT, stream_overlay::Anchor::bottom}, 1920, 1080, true);
    EXPECT_EQ(board.x, 0u);
    EXPECT_EQ(board.y, 1080u - KEYBOARD_HEIGHT);
    const auto card =
        stream_overlay::place({400, 600, stream_overlay::Anchor::top_left}, 3840, 2160, true);
    EXPECT_EQ(card.x, 160u);
    EXPECT_EQ(card.y, 104u);
}

TEST(StreamPanel, BitrateRowsAreDimWhereThePcTakesNone)
{
    using moonlight::live_bitrate::Support;
    std::vector<uint8_t> offered(OVERLAY_SURFACE_BYTES, 0), other(OVERLAY_SURFACE_BYTES, 0);
    prosperolight::shortcuts::CustomList custom{};
    stream_panel::Snapshot s{};
    s.kind = stream_panel::Kind::settings;
    s.bitrate = 80;
    s.bitrate_can_save = 1;
    s.bitrate_support = (uint8_t)Support::Offered;
    const auto bright = [](const std::vector<uint8_t> &surface)
    {
        // The last rows of the list, above the note at its foot.
        const auto row = surface.begin() + DOCK_WIDTH * (DOCK_HEIGHT * 7u / 10u);
        return std::count_if(row, surface.begin() + DOCK_WIDTH * (DOCK_HEIGHT * 85u / 100u),
                             [](uint8_t y) { return y > 180u; });
    };
    stream_overlay::refresh_panel_surface(offered.data(), s, custom, 0, false);
    for (const Support support :
         {Support::Asking, Support::NotOffered, Support::Refused, Support::NoAnswer})
    {
        s.bitrate_support = (uint8_t)support;
        stream_overlay::refresh_panel_surface(other.data(), s, custom, 0, false);
        EXPECT_NE(offered, other);
        EXPECT_LT(bright(other), bright(offered));
    }
}

TEST(StreamPanel, IdleCountdownTakesTheSurfaceFromAnOpenPanel)
{
    std::vector<uint8_t> surface(OVERLAY_SURFACE_BYTES, 0);
    prosperolight::shortcuts::CustomList custom{};
    stream_panel::Snapshot s{};
    stream_panel::publish(s, nullptr);
    EXPECT_FALSE(stream_panel::visible());
    for (stream_panel::Kind kind : {stream_panel::Kind::none, stream_panel::Kind::menu})
        for (uint8_t quits = 0; quits < 2; ++quits)
        {
            s.kind = kind;
            s.countdown = 60;
            s.countdown_quits = quits;
            stream_panel::publish(s, nullptr);
            EXPECT_TRUE(stream_panel::visible());
            stream_overlay::refresh_panel_surface(surface.data(), s, custom, 0, false);
            const auto &layout = stream_overlay::panel_surface;
            EXPECT_EQ(layout.width, NOTICE_WIDTH);
            EXPECT_EQ(layout.height, NOTICE_HEIGHT);
            EXPECT_EQ(layout.anchor, stream_overlay::Anchor::top);
            const auto ink =
                std::count_if(surface.begin(), surface.begin() + NOTICE_WIDTH * NOTICE_HEIGHT,
                              [](uint8_t y) { return y > 150u; });
            EXPECT_GT(ink, 500);
        }
    s = {};
    stream_panel::publish(s, nullptr);
    EXPECT_FALSE(stream_panel::visible());
}

namespace
{
constexpr uint64_t kIdleSecond = prosperolight::idle::kSecondUs;

prosperolight::dualsense::PadSample idle_pad(uint32_t buttons = 0, uint8_t left_x = 128)
{
    prosperolight::dualsense::PadSample sample{};
    sample.connected = 1;
    sample.connected_count = 1;
    sample.buttons = buttons;
    sample.left_x = left_x;
    sample.left_y = sample.right_x = sample.right_y = 128;
    return sample;
}
void idle_touch(prosperolight::dualsense::PadSample &sample, uint8_t id, uint16_t x)
{
    sample.touches[sample.touch_count].id = id;
    sample.touches[sample.touch_count].x = x;
    sample.touches[sample.touch_count].y = 500;
    ++sample.touch_count;
}
// A monitor of ten minutes that has seen every controller at rest.
struct IdleStream
{
    prosperolight::idle::Monitor monitor;
    uint64_t now = 5 * kIdleSecond;

    IdleStream()
    {
        monitor.start(10, now);
        send(idle_pad());
    }
    // Moves on, and returns the countdown's seconds.
    unsigned wait(uint64_t seconds)
    {
        now += seconds * kIdleSecond;
        return monitor.tick(now);
    }
    // What is left of the sample for the PC.
    prosperolight::dualsense::PadSample send(prosperolight::dualsense::PadSample sample,
                                             unsigned index = 0)
    {
        monitor.pad(index, sample);
        return sample;
    }
    // Whether the sample restarts the idle time.
    bool counts(const prosperolight::dualsense::PadSample &sample, unsigned index = 0)
    {
        EXPECT_EQ(wait(599), 0u);
        send(sample, index);
        const bool counted = wait(1) == 0;
        // Back to a fresh idle time for the next question.
        monitor.start(10, now);
        send(idle_pad());
        return counted;
    }
};
} // namespace

TEST(IdleDisconnect, CountsDownForAMinuteAndThenExpires)
{
    IdleStream stream;
    EXPECT_EQ(stream.wait(599), 0u);
    EXPECT_FALSE(stream.monitor.warning());
    EXPECT_EQ(stream.wait(1), 60u);
    EXPECT_TRUE(stream.monitor.warning());
    EXPECT_EQ(stream.wait(1), 59u);
    EXPECT_EQ(stream.wait(58), 1u);
    EXPECT_FALSE(stream.monitor.expired());
    EXPECT_EQ(stream.wait(1), 0u);
    EXPECT_TRUE(stream.monitor.expired());
}

TEST(IdleDisconnect, AStalledLoopStillShowsTheWholeCountdown)
{
    IdleStream stream;
    EXPECT_EQ(stream.wait(3600), 60u);
    EXPECT_FALSE(stream.monitor.expired());
}

TEST(IdleDisconnect, OffTouchesNothing)
{
    prosperolight::idle::Monitor monitor;
    monitor.start(0, 0);
    EXPECT_FALSE(monitor.enabled());
    EXPECT_EQ(monitor.tick(UINT64_C(1000000000000)), 0u);
    auto sample = idle_pad(MOONLIGHT_PS5_PAD_OPTIONS, 3);
    idle_touch(sample, 1, 100);
    const auto before = sample;
    monitor.pad(0, sample);
    EXPECT_EQ(std::memcmp(&before, &sample, sizeof(sample)), 0);
    EXPECT_FALSE(monitor.expired());
}

TEST(IdleDisconnect, OnlyRealControllerInputCounts)
{
    IdleStream stream;
    EXPECT_TRUE(stream.counts(idle_pad(MOONLIGHT_PS5_PAD_OPTIONS)));
    EXPECT_TRUE(stream.counts(idle_pad(0, 200)));
    auto trigger = idle_pad();
    trigger.right_trigger = 80;
    EXPECT_TRUE(stream.counts(trigger));
    // The same state again, noise at rest, motion, and a controller nobody touches.
    EXPECT_FALSE(stream.counts(idle_pad()));
    EXPECT_FALSE(stream.counts(idle_pad(0, 128 + prosperolight::idle::kAnalogThreshold)));
    auto moved = idle_pad();
    moved.angular_velocity[0] = 5.0f;
    moved.acceleration[1] = 2.0f;
    EXPECT_FALSE(stream.counts(moved));
    EXPECT_FALSE(stream.counts(idle_pad(), 1));
    // The console's own interface, and a controller that leaves or joins.
    EXPECT_FALSE(stream.counts(idle_pad(prosperolight::idle::kIntercepted | 0x4000u)));
    EXPECT_FALSE(stream.counts(prosperolight::dualsense::PadSample{}));
    auto joined = idle_pad(0, 255);
    joined.connected_count = 2;
    EXPECT_FALSE(stream.counts(joined));
}

TEST(IdleDisconnect, AHeldButtonAndAStuckStickDoNotKeepTheStreamAlive)
{
    IdleStream stream;
    for (int second = 0; second < 600; ++second)
    {
        stream.send(idle_pad(MOONLIGHT_PS5_PAD_OPTIONS, 220));
        const unsigned shown = stream.wait(1);
        EXPECT_EQ(shown, second == 599 ? 60u : 0u);
    }
}

TEST(IdleDisconnect, AFingerCountsOnceItMoves)
{
    IdleStream stream;
    auto resting = idle_pad();
    idle_touch(resting, 7, 900);
    EXPECT_FALSE(stream.counts(resting));

    stream.send(resting);
    auto slid = idle_pad();
    idle_touch(slid, 7, 900 + prosperolight::idle::kTouchThreshold);
    stream.send(slid);
    EXPECT_EQ(stream.wait(600), 60u);

    // A slow drag adds up from where the finger landed.
    IdleStream slow;
    slow.send(resting);
    slow.wait(300);
    for (uint16_t x = 900; x <= 1010; x += 10)
    {
        auto step = idle_pad();
        idle_touch(step, 7, x);
        slow.send(step);
    }
    EXPECT_EQ(slow.wait(300), 0u);
}

TEST(IdleDisconnect, ThePressThatCancelsNeverReachesTheGame)
{
    for (unsigned index : {0u, 1u})
    {
        IdleStream stream;
        stream.send(idle_pad(), index);
        EXPECT_EQ(stream.wait(600), 60u);
        auto kept = stream.send(idle_pad(MOONLIGHT_PS5_PAD_OPTIONS, 255), index);
        EXPECT_EQ(kept.buttons, 0u);
        EXPECT_EQ(kept.left_x, 128u);
        EXPECT_TRUE(stream.monitor.holding(index));
        EXPECT_FALSE(stream.monitor.holding(1u - index));
        EXPECT_FALSE(stream.monitor.warning());
        EXPECT_EQ(stream.wait(1), 0u);
        // Held, joined by another button, then partly let go: still kept.
        EXPECT_EQ(stream.send(idle_pad(MOONLIGHT_PS5_PAD_OPTIONS | 0x4000u, 255), index).buttons,
                  0u);
        EXPECT_EQ(stream.send(idle_pad(0x4000u, 255), index).buttons, 0u);
        EXPECT_EQ(stream.send(idle_pad(0, 255), index).left_x, 128u);
        // Let go, the next press is the game's.
        stream.send(idle_pad(), index);
        EXPECT_FALSE(stream.monitor.holding(index));
        kept = stream.send(idle_pad(0x4000u, 255), index);
        EXPECT_EQ(kept.buttons, 0x4000u);
        EXPECT_EQ(kept.left_x, 255u);
        EXPECT_EQ(stream.wait(599), 0u);
        EXPECT_EQ(stream.wait(1), 60u);
    }
}

TEST(IdleDisconnect, AButtonSomethingRestsOnDoesNotHoldTheControllerBack)
{
    IdleStream stream;
    stream.send(idle_pad(0x400u, 200));
    EXPECT_EQ(stream.wait(600), 60u);
    EXPECT_EQ(stream.send(idle_pad(0x400u | 0x4000u, 200)).buttons, 0u);
    // Back to how it rested, or to the centre, the controller is let through.
    EXPECT_EQ(stream.send(idle_pad(0x400u, 200)).buttons, 0x400u);
    EXPECT_EQ(stream.wait(600), 60u);
    EXPECT_EQ(stream.send(idle_pad(0x400u | 0x4000u, 200)).buttons, 0u);
    EXPECT_EQ(stream.send(idle_pad(0, 128)).left_x, 128u);
    EXPECT_EQ(stream.send(idle_pad(0x4000u)).buttons, 0x4000u);
}

TEST(IdleDisconnect, ASwipeThatCancelsNeverReachesTheGame)
{
    IdleStream stream;
    EXPECT_EQ(stream.wait(600), 60u);
    auto down = idle_pad();
    idle_touch(down, 3, 400);
    EXPECT_EQ(stream.send(down).touch_count, 0u);
    EXPECT_TRUE(stream.monitor.warning());
    auto slid = idle_pad();
    idle_touch(slid, 3, 700);
    EXPECT_EQ(stream.send(slid).touch_count, 0u);
    EXPECT_FALSE(stream.monitor.warning());
    EXPECT_EQ(stream.send(slid).touch_count, 0u);
    stream.send(idle_pad());
    auto next = idle_pad();
    idle_touch(next, 4, 700);
    EXPECT_EQ(stream.send(next).touch_count, 1u);
}

TEST(IdleDisconnect, KeysCountWhenTheyChangeAndTheCancellingKeyIsKept)
{
    IdleStream stream;
    const auto type = [&](uint32_t modifiers, uint16_t first, uint16_t second = 0)
    {
        uint16_t keys[16] = {first, second};
        stream.monitor.keyboard(0, modifiers, keys);
        return std::array<uint32_t, 3>{modifiers, keys[0], keys[1]};
    };
    using Sent = std::array<uint32_t, 3>;
    stream.wait(300);
    EXPECT_EQ(type(0, 4), (Sent{0, 4, 0}));
    // A key that stays down, or only changes places in the report, is not new input.
    stream.wait(300);
    type(0, 0, 4);
    EXPECT_EQ(stream.wait(300), 60u);
    EXPECT_EQ(type(2, 4, 5), (Sent{0, 0, 0}));
    EXPECT_FALSE(stream.monitor.warning());
    EXPECT_EQ(type(2, 4), (Sent{0, 0, 0}));
    EXPECT_EQ(type(0, 4), (Sent{0, 4, 0}));
    EXPECT_EQ(type(2, 5), (Sent{2, 5, 0}));
}

TEST(IdleDisconnect, MouseShakeIsNotInputAndTheCancellingClickIsKept)
{
    IdleStream stream;
    struct Sent
    {
        uint32_t buttons;
        int32_t x, y, wheel, tilt;
    };
    const auto mouse = [&](Sent sent)
    {
        stream.monitor.mouse(0, sent.buttons, sent.x, sent.y, sent.wheel, sent.tilt);
        return sent;
    };
    for (int second = 0; second < 599; ++second)
    {
        EXPECT_EQ(mouse({0, 1, -1, 0, 0}).x, 1);
        EXPECT_EQ(stream.wait(1), 0u);
    }
    EXPECT_EQ(stream.wait(1), 60u);
    // Movement during the countdown stays here, and enough of it cancels.
    EXPECT_EQ(mouse({0, 3, 0, 0, 0}).x, 0);
    EXPECT_TRUE(stream.monitor.warning());
    EXPECT_EQ(mouse({0, 9, 0, 0, 0}).x, 0);
    EXPECT_FALSE(stream.monitor.warning());
    EXPECT_EQ(mouse({0, 9, 0, 0, 0}).x, 9);
    // A click that cancels is kept until the button is up.
    EXPECT_EQ(stream.wait(600), 60u);
    EXPECT_EQ(mouse({1, 0, 0, 0, 0}).buttons, 0u);
    EXPECT_EQ(mouse({1, 4, 0, 0, 0}).buttons, 0u);
    mouse({0, 0, 0, 0, 0});
    EXPECT_EQ(mouse({1, 0, 0, 0, 0}).buttons, 1u);
    // The wheel counts at once.
    EXPECT_EQ(stream.wait(600), 60u);
    EXPECT_EQ(mouse({1, 0, 0, 1, 0}).wheel, 0);
    EXPECT_FALSE(stream.monitor.warning());
}

TEST(StreamPanel, PcCommandPagesDrawTheirRowsAndWhyNone)
{
    using namespace prosperolight::host_commands;
    std::vector<uint8_t> surface(OVERLAY_SURFACE_BYTES, 0);
    prosperolight::shortcuts::CustomList custom{};
    const char names[2][kNameMax] = {"Sleep", "Restart Steam"};
    Store store;
    Options marked;
    marked.shortcut = true;
    marked.after = AfterDisconnect;
    ASSERT_TRUE(set(store, "Sleep", marked));
    const List list = build(names, 2, Availability::Available, store);
    stream_panel::publish_commands(list);
    stream_panel::Snapshot s{};
    s.commands = (uint8_t)Availability::Available;
    s.command_rows = (uint8_t)visible_count(list, false);
    s.command_shortcuts = (uint8_t)shortcut_count(list);
    for (stream_panel::Kind kind :
         {stream_panel::Kind::menu, stream_panel::Kind::commands,
          stream_panel::Kind::command_options, stream_panel::Kind::shortcuts})
    {
        s.kind = kind;
        stream_overlay::refresh_panel_surface(surface.data(), s, custom, 0, true);
        EXPECT_EQ(stream_overlay::panel_surface.width, DOCK_WIDTH);
    }
    // No commands: the page says why instead of listing rows.
    for (Availability why :
         {Availability::NotOffered, Availability::NotAllowed, Availability::NoneSetUp})
    {
        s.kind = stream_panel::Kind::commands;
        s.commands = (uint8_t)why;
        s.command_rows = 0;
        stream_overlay::refresh_panel_surface(surface.data(), s, custom, 0, false);
    }
    stream_panel::publish_commands(List{});
    EXPECT_EQ(stream_panel::shortcut_row_count(s),
              (uint32_t)prosperolight::shortcuts::kBuiltinCount + 1u + s.command_shortcuts);
    s.commands = (uint8_t)Availability::Off;
    EXPECT_FALSE(stream_panel::menu_has_commands(s));
    s.commands = (uint8_t)Availability::NotAllowed;
    EXPECT_TRUE(stream_panel::menu_has_commands(s));
}

TEST(HostCommands, AvailabilityFollowsTheSettingAndApolloPermission)
{
    using namespace prosperolight::host_commands;
    EXPECT_EQ(availability(false, true, kPermissionServerCommands, 3), Availability::Off);
    EXPECT_EQ(availability(true, false, 0, 0), Availability::NotOffered);
    EXPECT_EQ(availability(true, true, 0x0001FF00u, 0), Availability::NotAllowed);
    EXPECT_EQ(availability(true, true, kPermissionServerCommands, 0), Availability::NoneSetUp);
    EXPECT_EQ(availability(true, true, kPermissionServerCommands | 0xFFu, 2),
              Availability::Available);
    // A host that lists commands without a permission field: trust the list.
    EXPECT_EQ(availability(true, false, 0, 1), Availability::Available);
    EXPECT_EQ(kPermissionServerCommands, 0x00100000u);
}

TEST(HostCommands, ConfirmationAlwaysMarkedOrNever)
{
    using namespace prosperolight::host_commands;
    Options asks, runs;
    runs.confirm = false;
    EXPECT_TRUE(needs_confirmation(ConfirmAlways, runs));
    EXPECT_TRUE(needs_confirmation(ConfirmMarked, asks));
    EXPECT_FALSE(needs_confirmation(ConfirmMarked, runs));
    EXPECT_FALSE(needs_confirmation(ConfirmNever, asks));
}

TEST(HostCommands, OptionsRoundTripByNameAndDefaultsAreNotStored)
{
    using namespace prosperolight::host_commands;
    Stored stored;
    ASSERT_TRUE(parse(stored, "1012|Shut down | now\r\n"));
    EXPECT_STREQ(stored.name, "Shut down | now");
    EXPECT_TRUE(stored.options.shortcut);
    EXPECT_FALSE(stored.options.confirm);
    EXPECT_TRUE(stored.options.hide);
    EXPECT_EQ(stored.options.after, AfterClose);
    char line[128];
    format(stored, line, sizeof(line));
    EXPECT_STREQ(line, "1012|Shut down | now");
    for (const char *bad : {"", "1012", "1012|", "2012|x", "1013|x", "10120|x", "1012 x"})
        EXPECT_FALSE(parse(stored, bad)) << bad;

    Store store;
    Options options;
    options.hide = true;
    ASSERT_TRUE(set(store, "Sleep", options));
    ASSERT_TRUE(set(store, "Restart", Options{}));
    EXPECT_EQ(store.count, 1);
    EXPECT_TRUE(lookup(store, "Sleep").hide);
    EXPECT_FALSE(lookup(store, "Restart").hide);
    EXPECT_TRUE(lookup(store, "Restart").confirm);

    char directory[] = "/tmp/pl-host-commands-XXXXXX";
    ASSERT_NE(mkdtemp(directory), nullptr);
    const std::string path = std::string(directory) + "/commands.txt";
    ASSERT_TRUE(save(path.c_str(), store));
    Store loaded;
    EXPECT_EQ(load(path.c_str(), loaded), 1);
    EXPECT_TRUE(lookup(loaded, "Sleep").hide);
    // Back to defaults: the file goes away.
    ASSERT_TRUE(set(loaded, "Sleep", Options{}));
    ASSERT_TRUE(save(path.c_str(), loaded));
    EXPECT_EQ(fopen(path.c_str(), "rb"), nullptr);
    EXPECT_EQ(load(path.c_str(), loaded), 0);
    rmdir(directory);
}

TEST(HostCommands, ListKeepsThePcOrderAndIndexes)
{
    using namespace prosperolight::host_commands;
    const char names[4][kNameMax] = {"Sleep", "", "Restart", "Shut down"};
    Store store;
    Options hidden, shortcut;
    hidden.hide = true;
    shortcut.shortcut = true;
    ASSERT_TRUE(set(store, "Restart", hidden));
    ASSERT_TRUE(set(store, "Shut down", shortcut));
    const List list = build(names, 4, Availability::Available, store);
    ASSERT_EQ(list.count, 3);
    // The nameless command is left out, and the others keep the PC's index.
    EXPECT_EQ(list.items[0].index, 0);
    EXPECT_EQ(list.items[1].index, 2);
    EXPECT_EQ(list.items[2].index, 3);
    EXPECT_EQ(visible_count(list, false), 2u);
    EXPECT_EQ(visible_count(list, true), 3u);
    EXPECT_EQ(visible_command(list, 1, false), 2);
    EXPECT_EQ(visible_command(list, 1, true), 1);
    EXPECT_EQ(visible_command(list, 3, true), -1);
    EXPECT_EQ(shortcut_count(list), 1u);
    EXPECT_EQ(shortcut_command(list, 0), 2);
    EXPECT_EQ(build(names, 4, Availability::NotAllowed, store).count, 0);
    const char empty[1][kNameMax] = {""};
    EXPECT_EQ(build(empty, 1, Availability::Available, store).availability,
              Availability::NoneSetUp);
}

TEST(HostCommands, NamesAreCutAtACharacterBoundary)
{
    using namespace prosperolight::host_commands;
    // 62 ASCII bytes, then a three-byte character that does not fit.
    std::string name(62, 'a');
    name += "\xe2\x82\xac";
    char out[kNameMax];
    copy_name(out, name.c_str());
    EXPECT_EQ(std::string(out), std::string(62, 'a'));
    copy_name(out, "line\nbreak");
    EXPECT_STREQ(out, "line break");
}

TEST(StreamPanel, HintsReadAsButtonsAndActions)
{
    stream_overlay::Hints hints{};
    ASSERT_TRUE(stream_overlay::parse_hints(stream_text::KeyboardHint, hints));
    ASSERT_EQ(hints.count, 6u);
    EXPECT_EQ(hints.items[0].buttons[0], stream_panel::Button::cross);
    EXPECT_STREQ(hints.items[0].label, "type");
    EXPECT_EQ(hints.items[3].buttons[0], stream_panel::Button::l1);
    EXPECT_STREQ(hints.items[5].label, "close");
    ASSERT_TRUE(stream_overlay::parse_hints(stream_text::MenuHint, hints));
    ASSERT_EQ(hints.count, 3u);
    EXPECT_EQ(hints.items[2].count, 2u);
    EXPECT_EQ(hints.items[2].buttons[0], stream_panel::Button::touchpad);
    EXPECT_EQ(hints.items[2].buttons[1], stream_panel::Button::options);
    EXPECT_STREQ(hints.items[2].label, "open and close this menu");
    ASSERT_TRUE(stream_overlay::parse_hints(stream_text::SettingsHint, hints));
    EXPECT_EQ(hints.items[1].buttons[0], stream_panel::Button::left_right);
    ASSERT_TRUE(stream_overlay::parse_hints(stream_text::CommandsHint, hints));
    ASSERT_EQ(hints.count, 4u);
    EXPECT_EQ(hints.items[2].buttons[0], stream_panel::Button::triangle);
}

TEST(StreamPanel, TextIsTheEnglishSourceUntilACatalogTranslatesIt)
{
    // With no catalog loaded the launcher's translation falls back to English; the
    // catalogs themselves are checked by tests/test_i18n.py.
    EXPECT_STREQ(stream_text::get(stream_text::MenuShortcuts), "Shortcuts");
    EXPECT_STREQ(stream_text::plain(stream_text::MenuShortcuts), "Shortcuts");
    prosperolight::shortcuts::CustomList custom{};
    EXPECT_STREQ(stream_panel::shortcut_name(custom, 0), "Task Manager");
    for (uint32_t id = 0; id < stream_text::Count; ++id)
        ASSERT_TRUE(stream_text::kSource[id] && stream_text::kSource[id][0]) << id;
}

TEST(StatisticsGraphs, WindowExpiresWrapsAndKeepsSpikes)
{
    using namespace statistics_graphs;
    Plot plot{};
    for (unsigned i = 0; i < Plot::capacity + 100; ++i)
        plot.add(i, i);
    unsigned scratch[Plot::capacity];
    auto stats = plot.window(Plot::capacity + 99, 99, scratch, [](Sample) {});
    EXPECT_EQ(stats.n, 100u);
    EXPECT_EQ(stats.minimum, Plot::capacity);
    EXPECT_EQ(stats.average, Plot::capacity + 49);
    EXPECT_EQ(stats.p99, Plot::capacity + 98);
    EXPECT_EQ(plot.window(10000, 99, scratch, [](Sample) {}).n, 0u);
}

TEST(StatisticsGraphs, StallAndRecoveryReachTheSurface)
{
    using namespace statistics_graphs;
    history.reset(true, 5, 120);
    const auto now = clock_us();
    history.incoming.push({now, 10000, 0, 0, 3000, 1});
    history.present(10000, 0);
    history.repeated = true;
    history.incoming.push({now, 110000, 2, 1, 11000, 4});
    history.present(110000, 1, 0, 7000);
    ASSERT_EQ(history.frame.count, 1u);
    EXPECT_EQ(history.frame.samples[0].us, 100000u);
    EXPECT_EQ(history.frame.samples[0].marks, Drop | Repeat);
    EXPECT_EQ(history.jitter.samples[0].us, 100000u - 8333u);
    EXPECT_EQ(history.jitter.samples[0].marks, Drop | Recovery);
    EXPECT_EQ(history.decode.count, 2u);
    native_agc_metrics_t metrics{};
    metrics.decode_average_us = 7000;
    std::vector<uint8_t> surface(OVERLAY_SURFACE_BYTES + 16, 0xab);
    stream_panel::set_statistics_layout(stream_panel::StatisticsGraphs, 0);
    stream_overlay::refresh_hud_surface(surface.data(), &metrics, 1920, 1080, 1920, 1080, 12000, 0);
    EXPECT_EQ(history.latency.samples[0].us, 7000u);
    EXPECT_NE(surface.front(), 0xab);
    EXPECT_EQ(surface[OVERLAY_SURFACE_BYTES], 0xab);
    history.reset(false, 5, 60);
    history.present(200000, 1);
    EXPECT_EQ(history.frame.count, 0u);
    stream_panel::set_statistics_layout(stream_panel::StatisticsDetailed, 0);
}

TEST(StreamPanel, StatisticsLayoutClampsUnknownValues)
{
    stream_panel::set_statistics_layout(stream_panel::StatisticsCompact,
                                        stream_panel::StatisticsLarge);
    EXPECT_EQ(stream_panel::statistics_style(), stream_panel::StatisticsCompact);
    EXPECT_EQ(stream_panel::statistics_size(), stream_panel::StatisticsLarge);
    stream_panel::set_statistics_layout(9, 9);
    EXPECT_EQ(stream_panel::statistics_style(), stream_panel::StatisticsDetailed);
    EXPECT_EQ(stream_panel::statistics_size(), stream_panel::StatisticsSmall);
}

TEST(StreamKeyboard, CoversEveryPrintableUsAsciiPasswordCharacter)
{
    for (const moonlight_keyboard_layout &layout : moonlight_keyboard_layouts)
        for (int character = 0x20; character <= 0x7e; ++character)
        {
            bool found = character == ' ';

            for (uint32_t index = 0; !found && index < layout.key_count; ++index)
            {
                const char *normal = layout.keys[index].normal;
                const char *shifted = layout.keys[index].shifted;

                found = (normal[0] == character && normal[1] == '\0') ||
                        (shifted[0] == character && shifted[1] == '\0');
            }
            EXPECT_TRUE(found) << layout.name << " misses printable ASCII character " << character;
        }
}

TEST(Configuration, DefaultsMatchLauncherDefaults)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);

    EXPECT_EQ(config.host_count, 0U);
    EXPECT_EQ(config.bitrate_mbps, 20U);
    EXPECT_EQ(config.display_area, MOONLIGHT_DISPLAY_AREA_FULL);
    EXPECT_EQ(config.video_codec, MOONLIGHT_VIDEO_CODEC_H264);
    EXPECT_EQ(config.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_1080P);
    EXPECT_EQ(config.stream_fps, MOONLIGHT_STREAM_FPS_60);
    EXPECT_EQ(config.hdr_enabled, 0U);
    EXPECT_EQ(config.audio_configuration, MOONLIGHT_AUDIO_STEREO);
    EXPECT_EQ(config.vsync_enabled, 1U);
    EXPECT_EQ(config.decoder_pipeline, MOONLIGHT_DECODER_PIPELINE_CLASSIC);
    EXPECT_EQ(config.decoder_cores, MOONLIGHT_DECODER_CORES_DEFAULT);
}

TEST(Configuration, MigratesVersionFiveAndDefaultsTheNewStreamSettings)
{
    struct LegacyConfig
    {
        std::uint32_t host_count;
        std::uint32_t selected_host;
        std::uint32_t bitrate_mbps;
        std::uint32_t display_area;
        std::uint32_t video_codec;
        std::uint32_t stream_resolution;
        std::uint32_t stream_fps;
        std::uint32_t hdr_enabled;
        std::uint32_t audio_configuration;
        LegacyHost hosts[8];
    };
    struct LegacyFile
    {
        std::uint32_t magic;
        std::uint32_t version;
        std::uint32_t checksum;
        std::uint32_t reserved;
        LegacyConfig config;
    } file{};
    auto checksum = [](const void *data, std::size_t size)
    {
        const auto *bytes = static_cast<const std::uint8_t *>(data);
        std::uint32_t value = UINT32_C(2166136261);
        for (std::size_t index = 0; index < size; ++index)
            value = (value ^ bytes[index]) * UINT32_C(16777619);
        return value;
    };

    file.magic = UINT32_C(0x504c4346);
    file.version = 5;
    file.config.host_count = 1;
    file.config.bitrate_mbps = 80;
    file.config.display_area = MOONLIGHT_DISPLAY_AREA_FULL;
    file.config.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
    file.config.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_2160P;
    file.config.stream_fps = MOONLIGHT_STREAM_FPS_120;
    file.config.audio_configuration = MOONLIGHT_AUDIO_51_SURROUND;
    std::snprintf(file.config.hosts[0].address, sizeof(file.config.hosts[0].address),
                  "192.168.4.20");
    std::snprintf(file.config.hosts[0].name, sizeof(file.config.hosts[0].name), "Gaming-PC");
    file.checksum = checksum(&file.config, sizeof(file.config));
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&file);
    kernel_read_size = sizeof(file);

    moonlight_config_t config{};
    const bool loaded = moonlight_config_load(&config);
    kernel_read_data = nullptr;
    kernel_read_size = 0;

    EXPECT_TRUE(loaded);
    EXPECT_EQ(config.host_count, 1U);
    EXPECT_STREQ(config.hosts[0].address, "192.168.4.20");
    EXPECT_STREQ(config.hosts[0].name, "Gaming-PC");
    EXPECT_EQ(config.bitrate_mbps, 80U);
    EXPECT_EQ(config.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_2160P);
    EXPECT_EQ(config.stream_fps, MOONLIGHT_STREAM_FPS_120);
    EXPECT_EQ(config.audio_configuration, MOONLIGHT_AUDIO_51_SURROUND);
    EXPECT_EQ(config.vsync_enabled, 1U);
    EXPECT_EQ(config.decoder_pipeline, MOONLIGHT_DECODER_PIPELINE_CLASSIC);
    EXPECT_EQ(config.decoder_cores, MOONLIGHT_DECODER_CORES_DEFAULT);
    // The persisted reader must retain every entered target, not just presets.
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&file);
    kernel_read_size = sizeof(file);
    for (uint32_t fps = 30; fps <= 120; ++fps)
    {
        file.config.stream_fps = fps;
        file.checksum = checksum(&file.config, sizeof(file.config));
        ASSERT_TRUE(moonlight_config_load(&config));
        EXPECT_EQ(config.stream_fps, fps);
    }
    for (uint32_t fps : {0u, 29u, 121u, UINT32_MAX})
    {
        file.config.stream_fps = fps;
        file.checksum = checksum(&file.config, sizeof(file.config));
        ASSERT_TRUE(moonlight_config_load(&config));
        EXPECT_EQ(config.stream_fps, MOONLIGHT_STREAM_FPS_60);
    }
    file.config.stream_fps = MOONLIGHT_STREAM_FPS_60;
    file.config.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_720P;
    file.checksum = checksum(&file.config, sizeof(file.config));
    ASSERT_TRUE(moonlight_config_load(&config));
    EXPECT_EQ(config.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_720P);
    file.config.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_720P + 1u;
    file.checksum = checksum(&file.config, sizeof(file.config));
    ASSERT_TRUE(moonlight_config_load(&config));
    EXPECT_EQ(config.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_1080P);
    kernel_read_data = nullptr;
    kernel_read_size = 0;
    EXPECT_EQ(config.hosts[0].http_port, MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    EXPECT_TRUE(MacIsUnknown(config.hosts[0]));
}

TEST(Configuration, MigratesVersionsOneAndTwoWithUnknownMac)
{
    struct Version1Config
    {
        std::uint32_t host_count;
        std::uint32_t selected_host;
        std::uint32_t bitrate_mbps;
        std::uint32_t display_area;
        LegacyHost hosts[8];
    };
    struct Version1File
    {
        std::uint32_t magic, version, checksum, reserved;
        Version1Config config;
    } version_1{};
    struct Version2Config
    {
        std::uint32_t host_count;
        std::uint32_t selected_host;
        std::uint32_t bitrate_mbps;
        std::uint32_t display_area;
        std::uint32_t video_codec;
        std::uint32_t stream_resolution;
        LegacyHost hosts[8];
    };
    struct Version2File
    {
        std::uint32_t magic, version, checksum, reserved;
        Version2Config config;
    } version_2{};

    static_assert(sizeof(Version1File) == 1472);
    static_assert(sizeof(Version2File) == 1480);
    version_1.magic = version_2.magic = UINT32_C(0x504c4346);
    version_1.version = 1;
    version_1.config.host_count = 1;
    version_1.config.bitrate_mbps = 15;
    version_1.config.display_area = MOONLIGHT_DISPLAY_AREA_TV_SAFE;
    std::snprintf(version_1.config.hosts[0].address, sizeof(version_1.config.hosts[0].address),
                  "192.168.1.1");
    std::snprintf(version_1.config.hosts[0].name, sizeof(version_1.config.hosts[0].name),
                  "Version One");
    version_1.checksum = ConfigChecksum(&version_1.config, sizeof(version_1.config));

    version_2.version = 2;
    version_2.config.host_count = 1;
    version_2.config.bitrate_mbps = 25;
    version_2.config.display_area = MOONLIGHT_DISPLAY_AREA_FULL;
    version_2.config.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
    version_2.config.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_1440P;
    std::snprintf(version_2.config.hosts[0].address, sizeof(version_2.config.hosts[0].address),
                  "192.168.1.2");
    std::snprintf(version_2.config.hosts[0].unique_id, sizeof(version_2.config.hosts[0].unique_id),
                  "version-two-id");
    version_2.config.hosts[0].manual = 1;
    version_2.checksum = ConfigChecksum(&version_2.config, sizeof(version_2.config));

    moonlight_config_t loaded{};
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&version_1);
    kernel_read_size = sizeof(version_1);
    ASSERT_TRUE(moonlight_config_load(&loaded));
    ASSERT_EQ(loaded.host_count, 1u);
    EXPECT_STREQ(loaded.hosts[0].name, "Version One");
    EXPECT_EQ(loaded.bitrate_mbps, 15u);
    EXPECT_TRUE(MacIsUnknown(loaded.hosts[0]));

    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&version_2);
    kernel_read_size = sizeof(version_2);
    ASSERT_TRUE(moonlight_config_load(&loaded));
    ASSERT_EQ(loaded.host_count, 1u);
    EXPECT_STREQ(loaded.hosts[0].address, "192.168.1.2");
    EXPECT_STREQ(loaded.hosts[0].unique_id, "version-two-id");
    EXPECT_EQ(loaded.hosts[0].manual, 1u);
    EXPECT_EQ(loaded.video_codec, MOONLIGHT_VIDEO_CODEC_HEVC);
    EXPECT_EQ(loaded.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_1440P);
    EXPECT_TRUE(MacIsUnknown(loaded.hosts[0]));
    kernel_read_data = nullptr;
    kernel_read_size = 0;
}

TEST(Configuration, MigratesBothVersionSevenLayoutsWithoutLosingPyroWaveOrPorts)
{
    struct UpstreamConfig
    {
        std::uint32_t fields[12];
        LegacyHostWithPort hosts[8];
    };
    struct PyroWaveConfig
    {
        std::uint32_t fields[13];
        LegacyHost hosts[8];
    };
    struct UpstreamFile
    {
        std::uint32_t magic, version, checksum, reserved;
        UpstreamConfig config;
    } upstream{};
    struct PyroWaveFile
    {
        std::uint32_t magic, version, checksum, reserved;
        PyroWaveConfig config;
    } pyrowave{};
    static_assert(sizeof(PyroWaveConfig) == 1492);
    static_assert(sizeof(PyroWaveFile) == 1508);
    static_assert(sizeof(UpstreamConfig) == 1520);
    static_assert(sizeof(UpstreamFile) == 1536);
    const std::uint32_t frozen_settings[13] = {
        1,
        0,
        600,
        MOONLIGHT_DISPLAY_AREA_FULL,
        MOONLIGHT_VIDEO_CODEC_PYROWAVE,
        MOONLIGHT_STREAM_RESOLUTION_1080P,
        117,
        1,
        MOONLIGHT_AUDIO_STEREO,
        1,
        MOONLIGHT_DECODER_PIPELINE_CLASSIC,
        MOONLIGHT_DECODER_CORES_DEFAULT,
        MOONLIGHT_CHROMA_444,
    };
    upstream.magic = pyrowave.magic = UINT32_C(0x504c4346);
    upstream.version = pyrowave.version = 7;
    memcpy(upstream.config.fields, frozen_settings, sizeof(upstream.config.fields));
    memcpy(pyrowave.config.fields, frozen_settings, sizeof(pyrowave.config.fields));
    // Upstream's layout has a separate port and no chroma field.
    upstream.config.fields[4] = MOONLIGHT_VIDEO_CODEC_HEVC;
    snprintf(upstream.config.hosts[0].address, sizeof(upstream.config.hosts[0].address),
             "192.168.1.5");
    upstream.config.hosts[0].http_port = 48000;
    // Our previous layout puts the custom port inside the address.
    snprintf(pyrowave.config.hosts[0].address, sizeof(pyrowave.config.hosts[0].address),
             "192.168.1.5:49000");
    pyrowave.config.hosts[0].manual = 1;
    upstream.checksum = ConfigChecksum(&upstream.config, sizeof(upstream.config));
    pyrowave.checksum = ConfigChecksum(&pyrowave.config, sizeof(pyrowave.config));
    for (int variant = 0; variant < 2; ++variant)
    {
        kernel_read_data = variant ? reinterpret_cast<const std::uint8_t *>(&pyrowave)
                                   : reinterpret_cast<const std::uint8_t *>(&upstream);
        kernel_read_size = variant ? sizeof(pyrowave) : sizeof(upstream);
        moonlight_config_t loaded{};
        ASSERT_TRUE(moonlight_config_load(&loaded));
        EXPECT_EQ(loaded.host_count, 1u);
        EXPECT_STREQ(loaded.hosts[0].address, "192.168.1.5");
        EXPECT_EQ(loaded.hosts[0].http_port, variant ? 49000u : 48000u);
        EXPECT_EQ(loaded.stream_fps, 117u);
        EXPECT_EQ(loaded.video_codec,
                  variant ? MOONLIGHT_VIDEO_CODEC_PYROWAVE : MOONLIGHT_VIDEO_CODEC_HEVC);
        EXPECT_EQ(loaded.chroma_sampling, variant ? MOONLIGHT_CHROMA_444 : MOONLIGHT_CHROMA_420);
        EXPECT_EQ(loaded.hdr_enabled, 1u);
        EXPECT_TRUE(MacIsUnknown(loaded.hosts[0]));
    }
    ++pyrowave.checksum;
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&pyrowave);
    kernel_read_size = sizeof(pyrowave);
    moonlight_config_t loaded{};
    EXPECT_FALSE(moonlight_config_load(&loaded));
    kernel_read_data = nullptr;
    kernel_read_size = 0;
}

TEST(Configuration, MigratesVersionEightWithoutChangingItsFrozenLayout)
{
    Version8File file{};
    file.magic = UINT32_C(0x504c4346);
    file.version = 8;
    file.config.fields[0] = 1;
    file.config.fields[1] = 0;
    file.config.fields[2] = 75;
    file.config.fields[3] = MOONLIGHT_DISPLAY_AREA_TV_SAFE;
    file.config.fields[4] = MOONLIGHT_VIDEO_CODEC_HEVC;
    file.config.fields[5] = MOONLIGHT_STREAM_RESOLUTION_1440P;
    file.config.fields[6] = 90;
    file.config.fields[7] = 1;
    file.config.fields[8] = MOONLIGHT_AUDIO_51_SURROUND;
    file.config.fields[9] = 0;
    file.config.fields[10] = MOONLIGHT_DECODER_PIPELINE_CLASSIC;
    file.config.fields[11] = MOONLIGHT_DECODER_CORES_DEFAULT;
    file.config.fields[12] = MOONLIGHT_CHROMA_444;
    std::snprintf(file.config.hosts[0].address, sizeof(file.config.hosts[0].address),
                  "192.168.1.8");
    std::snprintf(file.config.hosts[0].name, sizeof(file.config.hosts[0].name), "Version Eight");
    std::snprintf(file.config.hosts[0].unique_id, sizeof(file.config.hosts[0].unique_id),
                  "version-eight-id");
    file.config.hosts[0].manual = 1;
    file.config.hosts[0].http_port = 48989;
    file.checksum = ConfigChecksum(&file.config, sizeof(file.config));
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&file);
    kernel_read_size = sizeof(file);

    moonlight_config_t loaded{};
    ASSERT_TRUE(moonlight_config_load(&loaded));
    ASSERT_EQ(loaded.host_count, 1u);
    EXPECT_EQ(loaded.bitrate_mbps, 75u);
    EXPECT_EQ(loaded.display_area, MOONLIGHT_DISPLAY_AREA_TV_SAFE);
    EXPECT_EQ(loaded.video_codec, MOONLIGHT_VIDEO_CODEC_HEVC);
    EXPECT_EQ(loaded.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_1440P);
    EXPECT_EQ(loaded.stream_fps, 90u);
    EXPECT_EQ(loaded.hdr_enabled, 1u);
    EXPECT_EQ(loaded.audio_configuration, MOONLIGHT_AUDIO_51_SURROUND);
    EXPECT_EQ(loaded.vsync_enabled, 0u);
    EXPECT_EQ(loaded.chroma_sampling, MOONLIGHT_CHROMA_444);
    EXPECT_EQ(loaded.output_resolution, MOONLIGHT_OUTPUT_RESOLUTION_2160P);
    EXPECT_STREQ(loaded.hosts[0].address, "192.168.1.8");
    EXPECT_STREQ(loaded.hosts[0].name, "Version Eight");
    EXPECT_STREQ(loaded.hosts[0].unique_id, "version-eight-id");
    EXPECT_EQ(loaded.hosts[0].manual, 1u);
    EXPECT_EQ(loaded.hosts[0].http_port, 48989u);
    EXPECT_TRUE(MacIsUnknown(loaded.hosts[0]));

    ++file.checksum;
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&file);
    kernel_read_size = sizeof(file);
    EXPECT_FALSE(moonlight_config_load(&loaded));
    kernel_read_data = nullptr;
    kernel_read_size = 0;
}

TEST(Configuration, OutputSizeFollowsTheSettingOrTheStream)
{
    std::uint32_t width = 0, height = 0;
    moonlight_output_size(MOONLIGHT_OUTPUT_RESOLUTION_2160P, MOONLIGHT_STREAM_RESOLUTION_1440P,
                          &width, &height);
    EXPECT_EQ(width, 3840u);
    EXPECT_EQ(height, 2160u);
    moonlight_output_size(MOONLIGHT_OUTPUT_RESOLUTION_1440P, MOONLIGHT_STREAM_RESOLUTION_2160P,
                          &width, &height);
    EXPECT_EQ(width, 2560u);
    EXPECT_EQ(height, 1440u);
    moonlight_output_size(MOONLIGHT_OUTPUT_RESOLUTION_1080P, MOONLIGHT_STREAM_RESOLUTION_2160P,
                          &width, &height);
    EXPECT_EQ(width, 1920u);
    EXPECT_EQ(height, 1080u);
    for (std::uint32_t stream = 0; stream <= MOONLIGHT_STREAM_RESOLUTION_2160P; ++stream)
    {
        moonlight_output_size(MOONLIGHT_OUTPUT_RESOLUTION_AUTO, stream, &width, &height);
        EXPECT_EQ(width, stream == 0 ? 1920u : stream == 1 ? 2560u : 3840u);
        EXPECT_EQ(height, stream == 0 ? 1080u : stream == 1 ? 1440u : 2160u);
    }
    // There is no 720p output mode: a matched 720p stream is shown at 1080p.
    moonlight_output_size(MOONLIGHT_OUTPUT_RESOLUTION_AUTO, MOONLIGHT_STREAM_RESOLUTION_720P,
                          &width, &height);
    EXPECT_EQ(width, 1920u);
    EXPECT_EQ(height, 1080u);
    moonlight_output_size(99, MOONLIGHT_STREAM_RESOLUTION_1080P, &width, &height);
    EXPECT_EQ(width, 3840u);
    moonlight_config_t defaults{};
    moonlight_config_defaults(&defaults);
    EXPECT_EQ(defaults.output_resolution, MOONLIGHT_OUTPUT_RESOLUTION_2160P);
}

TEST(Configuration, MigratesVersionSixAndGivesSavedPcsTheDefaultPort)
{
    struct LegacyConfig
    {
        std::uint32_t host_count;
        std::uint32_t selected_host;
        std::uint32_t bitrate_mbps;
        std::uint32_t display_area;
        std::uint32_t video_codec;
        std::uint32_t stream_resolution;
        std::uint32_t stream_fps;
        std::uint32_t hdr_enabled;
        std::uint32_t audio_configuration;
        std::uint32_t vsync_enabled;
        std::uint32_t decoder_pipeline;
        std::uint32_t decoder_cores;
        LegacyHost hosts[8];
    };
    struct LegacyFile
    {
        std::uint32_t magic;
        std::uint32_t version;
        std::uint32_t checksum;
        std::uint32_t reserved;
        LegacyConfig config;
    } file{};

    // The layout written by 01.000.070.
    static_assert(sizeof(LegacyFile) == 16 + 48 + MOONLIGHT_CONFIG_MAX_HOSTS * 180);
    file.magic = UINT32_C(0x504c4346);
    file.version = 6;
    file.config.host_count = 2;
    file.config.selected_host = 1;
    file.config.bitrate_mbps = 80;
    file.config.display_area = MOONLIGHT_DISPLAY_AREA_FULL;
    file.config.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
    file.config.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_2160P;
    file.config.stream_fps = MOONLIGHT_STREAM_FPS_120;
    file.config.audio_configuration = MOONLIGHT_AUDIO_51_SURROUND;
    file.config.vsync_enabled = 0;
    file.config.decoder_pipeline = MOONLIGHT_DECODER_PIPELINE_ADAPTIVE;
    file.config.decoder_cores = 5;
    std::snprintf(file.config.hosts[0].address, sizeof(file.config.hosts[0].address),
                  "192.168.4.20");
    std::snprintf(file.config.hosts[0].name, sizeof(file.config.hosts[0].name), "Gaming-PC");
    std::snprintf(file.config.hosts[1].address, sizeof(file.config.hosts[1].address),
                  "192.168.4.21");
    std::snprintf(file.config.hosts[1].name, sizeof(file.config.hosts[1].name), "Office-PC");
    std::snprintf(file.config.hosts[1].unique_id, sizeof(file.config.hosts[1].unique_id),
                  "office-id");
    file.config.hosts[1].manual = 1;
    file.checksum = ConfigChecksum(&file.config, sizeof(file.config));
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&file);
    kernel_read_size = sizeof(file);

    moonlight_config_t config{};
    const bool loaded = moonlight_config_load(&config);
    kernel_read_data = nullptr;
    kernel_read_size = 0;

    ASSERT_TRUE(loaded);
    ASSERT_EQ(config.host_count, 2U);
    EXPECT_EQ(config.selected_host, 1U);
    EXPECT_EQ(config.bitrate_mbps, 80U);
    EXPECT_EQ(config.stream_fps, MOONLIGHT_STREAM_FPS_120);
    EXPECT_EQ(config.audio_configuration, MOONLIGHT_AUDIO_51_SURROUND);
    EXPECT_EQ(config.vsync_enabled, 0U);
    // The saved pipeline and core count are both kept.
    EXPECT_EQ(config.decoder_pipeline, MOONLIGHT_DECODER_PIPELINE_ADAPTIVE);
    EXPECT_EQ(config.decoder_cores, 5U);
    EXPECT_STREQ(config.hosts[0].address, "192.168.4.20");
    EXPECT_STREQ(config.hosts[0].name, "Gaming-PC");
    EXPECT_EQ(config.hosts[0].manual, 0U);
    EXPECT_EQ(config.hosts[0].http_port, MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    EXPECT_TRUE(MacIsUnknown(config.hosts[0]));
    EXPECT_STREQ(config.hosts[1].address, "192.168.4.21");
    EXPECT_STREQ(config.hosts[1].name, "Office-PC");
    EXPECT_STREQ(config.hosts[1].unique_id, "office-id");
    EXPECT_EQ(config.hosts[1].manual, 1U);
    EXPECT_EQ(config.hosts[1].http_port, MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    EXPECT_TRUE(MacIsUnknown(config.hosts[1]));
}

TEST(Configuration, FailedSaveKeepsLastSettingsAndSavedHost)
{
    std::vector<std::uint8_t> staged, committed;
    moonlight_config_t settings{};
    moonlight_config_defaults(&settings);
    moonlight_config_upsert_host(&settings, "192.168.1.10", 48123, "Desk", "desk-id", nullptr,
                                 true);
    settings.bitrate_mbps = 40;
    kernel_write_capture = &staged;
    committed_settings = &committed;
    EXPECT_TRUE(moonlight_config_save(&settings));
    const auto original = committed;
    settings.bitrate_mbps = 60;
    for (auto failure :
         {SaveFailure::open, SaveFailure::write, SaveFailure::close, SaveFailure::rename})
    {
        save_failure = failure;
        EXPECT_FALSE(moonlight_config_save(&settings));
        EXPECT_TRUE(staged.empty());
        EXPECT_EQ(committed, original);
        kernel_read_data = committed.data();
        kernel_read_size = committed.size();
        moonlight_config_t restored{};
        EXPECT_TRUE(moonlight_config_load(&restored));
        EXPECT_EQ(restored.bitrate_mbps, 40U);
        EXPECT_EQ(restored.host_count, 1U);
        EXPECT_STREQ(restored.hosts[0].name, "Desk");
        EXPECT_EQ(restored.hosts[0].http_port, 48123U);
    }
    save_failure = SaveFailure::none;
    EXPECT_TRUE(moonlight_config_save(&settings));
    EXPECT_NE(committed, original);
    kernel_read_data = nullptr;
    kernel_read_size = 0;
    committed_settings = nullptr;
    kernel_write_capture = nullptr;
}

TEST(Configuration, Keeps71SurroundAndResetsUnknownAudioToStereo)
{
    std::vector<std::uint8_t> staged, committed;
    kernel_write_capture = &staged;
    committed_settings = &committed;
    for (const auto [saved, expected] :
         {std::pair{MOONLIGHT_AUDIO_71_SURROUND, MOONLIGHT_AUDIO_71_SURROUND},
          std::pair{MOONLIGHT_AUDIO_71_SURROUND + 1U, MOONLIGHT_AUDIO_STEREO}})
    {
        moonlight_config_t settings{};
        moonlight_config_defaults(&settings);
        settings.audio_configuration = saved;
        ASSERT_TRUE(moonlight_config_save(&settings));
        kernel_read_data = committed.data();
        kernel_read_size = committed.size();
        moonlight_config_t restored{};
        ASSERT_TRUE(moonlight_config_load(&restored));
        EXPECT_EQ(restored.audio_configuration, expected) << saved;
    }
    kernel_read_data = nullptr;
    kernel_read_size = 0;
    committed_settings = nullptr;
    kernel_write_capture = nullptr;
}

TEST(Ps5Audio, CopiesFramesInThePs5ChannelOrder)
{
    const int16_t stereo[2] = {1, 2};
    const int16_t surround51[6] = {1, 2, 3, 4, 5, 6};       // FL FR FC LFE BL BR
    const int16_t surround71[8] = {1, 2, 3, 4, 5, 6, 7, 8}; // ... BL BR SL SR
    int16_t out[8];

    std::fill(std::begin(out), std::end(out), int16_t(-1));
    ps5_audio_copy_frame(stereo, 2, out, 2);
    EXPECT_EQ(out[0], 1);
    EXPECT_EQ(out[1], 2);
    EXPECT_EQ(out[2], -1); // untouched past the output's channels

    // 5.1: the rear pair plays on the PS5's surround pair; back stays silent.
    std::fill(std::begin(out), std::end(out), int16_t(-1));
    ps5_audio_copy_frame(surround51, 6, out, 8);
    const int16_t expected51[8] = {1, 2, 3, 4, 5, 6, 0, 0};
    EXPECT_TRUE(std::equal(std::begin(out), std::end(out), std::begin(expected51)));

    // 7.1: PS5 order is L R C LFE, side L/R, back L/R.
    ps5_audio_copy_frame(surround71, 8, out, 8);
    const int16_t expected71[8] = {1, 2, 3, 4, 7, 8, 5, 6};
    EXPECT_TRUE(std::equal(std::begin(out), std::end(out), std::begin(expected71)));
}

TEST(Configuration, SavesAndReloadsVersionNineMacAndPorts)
{
    const std::uint8_t saved_mac[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x10, 0x20, 0x30, 0x40, 0x50};
    moonlight_config_t saved{};
    moonlight_config_defaults(&saved);
    saved.bitrate_mbps = 60;
    ASSERT_EQ(
        moonlight_config_upsert_host(&saved, "192.168.1.10", 0, "Default", "one", nullptr, false),
        0);
    ASSERT_EQ(moonlight_config_upsert_host(&saved, "192.168.1.10", 48989, "Second", "two",
                                           saved_mac, true),
              1);
    saved.selected_host = 1;

    std::vector<std::uint8_t> written;
    kernel_write_capture = &written;
    const bool stored = moonlight_config_save(&saved);
    kernel_write_capture = nullptr;
    ASSERT_TRUE(stored);
    ASSERT_EQ(written.size(), sizeof(Version9File));
    Version9File disk{};
    std::memcpy(&disk, written.data(), sizeof(disk));
    EXPECT_EQ(disk.magic, UINT32_C(0x504c4346));
    EXPECT_EQ(disk.version, 9u);
    EXPECT_EQ(disk.checksum, ConfigChecksum(&disk.config, sizeof(disk.config)));
    EXPECT_EQ(disk.config.hosts[1].reserved[0], 0u);
    EXPECT_EQ(disk.config.hosts[1].reserved[1], 0u);

    kernel_read_data = written.data();
    kernel_read_size = written.size();
    moonlight_config_t config{};
    const bool loaded = moonlight_config_load(&config);
    kernel_read_data = nullptr;
    kernel_read_size = 0;

    ASSERT_TRUE(loaded);
    ASSERT_EQ(config.host_count, 2U);
    EXPECT_EQ(config.selected_host, 1U);
    EXPECT_EQ(config.bitrate_mbps, 60U);
    EXPECT_EQ(config.hosts[0].http_port, MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    EXPECT_STREQ(config.hosts[1].address, "192.168.1.10");
    EXPECT_STREQ(config.hosts[1].name, "Second");
    EXPECT_EQ(config.hosts[1].http_port, 48989U);
    EXPECT_EQ(config.hosts[1].manual, 1U);
    EXPECT_EQ(std::memcmp(config.hosts[1].mac, saved_mac, sizeof(saved_mac)), 0);
    EXPECT_EQ(config.hosts[1].reserved[0], 0u);
    EXPECT_EQ(config.hosts[1].reserved[1], 0u);

    ++disk.checksum;
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&disk);
    kernel_read_size = sizeof(disk);
    EXPECT_FALSE(moonlight_config_load(&config));
    kernel_read_data = nullptr;
    kernel_read_size = 0;
}

TEST(Configuration, MigratesVersionFourAndDefaultsToStereo)
{
    struct LegacyConfig
    {
        std::uint32_t host_count;
        std::uint32_t selected_host;
        std::uint32_t bitrate_mbps;
        std::uint32_t display_area;
        std::uint32_t video_codec;
        std::uint32_t stream_resolution;
        std::uint32_t stream_fps;
        std::uint32_t hdr_enabled;
        LegacyHost hosts[8];
    };
    struct LegacyFile
    {
        std::uint32_t magic;
        std::uint32_t version;
        std::uint32_t checksum;
        std::uint32_t reserved;
        LegacyConfig config;
    } file{};
    auto checksum = [](const void *data, std::size_t size)
    {
        const auto *bytes = static_cast<const std::uint8_t *>(data);
        std::uint32_t value = UINT32_C(2166136261);
        for (std::size_t index = 0; index < size; ++index)
            value = (value ^ bytes[index]) * UINT32_C(16777619);
        return value;
    };

    file.magic = UINT32_C(0x504c4346);
    file.version = 4;
    file.config.host_count = 1;
    file.config.bitrate_mbps = 80;
    file.config.display_area = MOONLIGHT_DISPLAY_AREA_FULL;
    file.config.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
    file.config.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_2160P;
    file.config.stream_fps = MOONLIGHT_STREAM_FPS_120;
    std::snprintf(file.config.hosts[0].address, sizeof(file.config.hosts[0].address),
                  "192.168.4.20");
    file.checksum = checksum(&file.config, sizeof(file.config));
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&file);
    kernel_read_size = sizeof(file);

    moonlight_config_t config{};
    const bool loaded = moonlight_config_load(&config);
    kernel_read_data = nullptr;
    kernel_read_size = 0;

    EXPECT_TRUE(loaded);
    EXPECT_EQ(config.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_2160P);
    EXPECT_EQ(config.stream_fps, MOONLIGHT_STREAM_FPS_120);
    EXPECT_EQ(config.audio_configuration, MOONLIGHT_AUDIO_STEREO);
    EXPECT_TRUE(MacIsUnknown(config.hosts[0]));
}

TEST(Configuration, MigratesVersionThreeAndKeepsTheSavedHost)
{
    struct LegacyConfig
    {
        std::uint32_t host_count;
        std::uint32_t selected_host;
        std::uint32_t bitrate_mbps;
        std::uint32_t display_area;
        std::uint32_t video_codec;
        std::uint32_t stream_resolution;
        std::uint32_t hdr_enabled;
        LegacyHost hosts[8];
    };
    struct LegacyFile
    {
        std::uint32_t magic;
        std::uint32_t version;
        std::uint32_t checksum;
        std::uint32_t reserved;
        LegacyConfig config;
    } file{};
    auto checksum = [](const void *data, std::size_t size)
    {
        const auto *bytes = static_cast<const std::uint8_t *>(data);
        std::uint32_t value = UINT32_C(2166136261);
        for (std::size_t index = 0; index < size; ++index)
            value = (value ^ bytes[index]) * UINT32_C(16777619);
        return value;
    };

    file.magic = UINT32_C(0x504c4346);
    file.version = 3;
    file.config.host_count = 1;
    file.config.bitrate_mbps = 100;
    file.config.display_area = MOONLIGHT_DISPLAY_AREA_FULL;
    file.config.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
    file.config.stream_resolution = MOONLIGHT_STREAM_RESOLUTION_1440P;
    file.config.hdr_enabled = 1;
    std::snprintf(file.config.hosts[0].address, sizeof(file.config.hosts[0].address),
                  "192.168.4.20");
    std::snprintf(file.config.hosts[0].name, sizeof(file.config.hosts[0].name), "Gaming-PC");
    file.checksum = checksum(&file.config, sizeof(file.config));
    kernel_read_data = reinterpret_cast<const std::uint8_t *>(&file);
    kernel_read_size = sizeof(file);

    moonlight_config_t config{};
    const bool loaded = moonlight_config_load(&config);
    kernel_read_data = nullptr;
    kernel_read_size = 0;

    EXPECT_TRUE(loaded);
    EXPECT_EQ(config.host_count, 1U);
    EXPECT_STREQ(config.hosts[0].address, "192.168.4.20");
    EXPECT_STREQ(config.hosts[0].name, "Gaming-PC");
    EXPECT_EQ(config.stream_fps, MOONLIGHT_STREAM_FPS_60);
    EXPECT_EQ(config.stream_resolution, MOONLIGHT_STREAM_RESOLUTION_1440P);
    EXPECT_EQ(config.bitrate_mbps, 100U);
    EXPECT_EQ(config.hdr_enabled, 1U);
    EXPECT_EQ(config.audio_configuration, MOONLIGHT_AUDIO_STEREO);
    EXPECT_TRUE(MacIsUnknown(config.hosts[0]));
}

TEST(Configuration, UpsertUpdatesAHostByStableIdentity)
{
    const std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    moonlight_config_t config{};
    moonlight_config_defaults(&config);

    EXPECT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 0, "Gaming PC", "host-1", mac, false),
        0);
    EXPECT_EQ(moonlight_config_upsert_host(&config, "192.168.1.20", 0, "", "host-1", nullptr, true),
              0);
    ASSERT_EQ(config.host_count, 1U);
    EXPECT_STREQ(config.hosts[0].address, "192.168.1.20");
    EXPECT_STREQ(config.hosts[0].name, "Gaming PC");
    EXPECT_STREQ(config.hosts[0].unique_id, "host-1");
    EXPECT_EQ(config.hosts[0].manual, 1U);
    EXPECT_EQ(config.hosts[0].http_port, MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    EXPECT_EQ(std::memcmp(config.hosts[0].mac, mac, sizeof(mac)), 0);
}

TEST(Configuration, MacUpdatesReplaceWhileMissingOrInvalidDataPreserves)
{
    const std::uint8_t first[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const std::uint8_t replacement[MOONLIGHT_WOL_MAC_BYTES] = {0x0a, 0xaa, 0xbb, 0xcc, 0xdd, 0xee};
    const std::uint8_t all_zero[MOONLIGHT_WOL_MAC_BYTES] = {};
    const std::uint8_t multicast[MOONLIGHT_WOL_MAC_BYTES] = {0x01, 0x11, 0x22, 0x33, 0x44, 0x55};
    moonlight_config_t config{};
    moonlight_config_defaults(&config);

    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "PC", "stable", first, false),
        0);
    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.11", 47989, "PC", "stable", nullptr,
                                           false),
              0);
    EXPECT_EQ(std::memcmp(config.hosts[0].mac, first, sizeof(first)), 0);
    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.11", 47989, "PC", "stable", all_zero,
                                           false),
              0);
    EXPECT_EQ(std::memcmp(config.hosts[0].mac, first, sizeof(first)), 0);
    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.11", 47989, "PC", "stable",
                                           multicast, false),
              0);
    EXPECT_EQ(std::memcmp(config.hosts[0].mac, first, sizeof(first)), 0);
    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.11", 47989, "PC", "stable",
                                           replacement, false),
              0);
    EXPECT_EQ(std::memcmp(config.hosts[0].mac, replacement, sizeof(replacement)), 0);
}

TEST(Configuration, DuplicateMergeKeepsFreshMacOrInheritsAValidOldOne)
{
    const std::uint8_t old_mac[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x10, 0x20, 0x30, 0x40, 0x50};
    const std::uint8_t fresh_mac[MOONLIGHT_WOL_MAC_BYTES] = {0x0a, 0x11, 0x21, 0x31, 0x41, 0x51};
    for (bool fresh : {false, true})
    {
        moonlight_config_t config{};
        moonlight_config_defaults(&config);
        ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "Survivor", "stable",
                                               nullptr, false),
                  0);
        ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.20", 47989, "Duplicate", "",
                                               old_mac, true),
                  1);
        config.selected_host = 1;
        ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.20", 47989, "Survivor", "stable",
                                               fresh ? fresh_mac : nullptr, false),
                  0);
        ASSERT_EQ(config.host_count, 1u);
        EXPECT_EQ(config.selected_host, 0u);
        EXPECT_EQ(
            std::memcmp(config.hosts[0].mac, fresh ? fresh_mac : old_mac, MOONLIGHT_WOL_MAC_BYTES),
            0);
    }
}

TEST(Configuration, ChangedIdentityAtSameEndpointCannotKeepAStaleMac)
{
    const std::uint8_t stale[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x10, 0x20, 0x30, 0x40, 0x50};
    const std::uint8_t replacement[MOONLIGHT_WOL_MAC_BYTES] = {0x0a, 0x11, 0x21, 0x31, 0x41, 0x51};
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "Old", "old-id", stale, false),
        0);

    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "New", "new-id", nullptr,
                                           false),
              0);
    EXPECT_STREQ(config.hosts[0].unique_id, "new-id");
    EXPECT_TRUE(MacIsUnknown(config.hosts[0]));

    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "Newest", "newest-id",
                                           replacement, false),
              0);
    EXPECT_STREQ(config.hosts[0].unique_id, "newest-id");
    EXPECT_EQ(std::memcmp(config.hosts[0].mac, replacement, sizeof(replacement)), 0);
}

TEST(Configuration, OneAddressCanHoldSunshineOnSeveralPorts)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);

    EXPECT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "Desk", "one", nullptr, false),
        0);
    EXPECT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48989, "TV", "two", nullptr, true),
        1);
    // A refresh of either endpoint updates that entry only.
    EXPECT_EQ(moonlight_config_upsert_host(&config, "192.168.1.10", 48989, "TV room", "two",
                                           nullptr, false),
              1);
    ASSERT_EQ(config.host_count, 2U);
    EXPECT_STREQ(config.hosts[0].name, "Desk");
    EXPECT_EQ(config.hosts[0].http_port, 47989U);
    EXPECT_STREQ(config.hosts[1].name, "TV room");
    EXPECT_EQ(config.hosts[1].http_port, 48989U);
    EXPECT_EQ(config.hosts[1].manual, 1U);
}

TEST(Configuration, AnUnknownPortKeepsTheSavedOne)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48989, "Desk", "", nullptr, true), 0);

    // Discovery without a port record must not add a second, unreachable entry.
    EXPECT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 0, "DESK-PC", "", nullptr, false), 0);
    ASSERT_EQ(config.host_count, 1U);
    EXPECT_EQ(config.hosts[0].http_port, 48989U);
    EXPECT_STREQ(config.hosts[0].name, "DESK-PC");
    // A PC seen for the first time without a port gets Sunshine's default.
    EXPECT_EQ(moonlight_config_upsert_host(&config, "192.168.1.30", 0, "Other", "", nullptr, false),
              1);
    EXPECT_EQ(config.hosts[1].http_port, MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
}

TEST(Configuration, APcIsFollowedToItsNewPort)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "Desk", "one", nullptr, false),
        0);
    // Discovery sees the changed port first, without an identity...
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48989, "Desk", "", nullptr, false),
        1);
    config.selected_host = 1;
    // ...and the refresh of that endpoint recognises the same Sunshine.
    EXPECT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48989, "Desk", "one", nullptr, false),
        0);
    ASSERT_EQ(config.host_count, 1U);
    EXPECT_EQ(config.selected_host, 0U);
    EXPECT_EQ(config.hosts[0].http_port, 48989U);
    EXPECT_EQ(config.hosts[1].address[0], '\0');
}

TEST(Configuration, ChangingAPortEditsThatPcOnly)
{
    const std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.10", 0, "Desk", "one", mac, false),
              0);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.20", 0, "Other", "two", nullptr, true), 1);
    config.selected_host = 1;

    EXPECT_EQ(moonlight_config_set_host_port(&config, 0, 48989), 0);
    ASSERT_EQ(config.host_count, 2U);
    EXPECT_EQ(config.hosts[0].http_port, 48989U);
    // The identity belonged to the old port: the next refresh fills it in again.
    EXPECT_EQ(config.hosts[0].unique_id[0], '\0');
    EXPECT_TRUE(MacIsUnknown(config.hosts[0]));
    EXPECT_STREQ(config.hosts[0].name, "Desk");
    EXPECT_EQ(config.hosts[1].http_port, MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    EXPECT_STREQ(config.hosts[1].unique_id, "two");
    EXPECT_EQ(config.selected_host, 1U);
    // Setting the same port again is not a change.
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48989, "", "one", nullptr, false), 0);
    EXPECT_EQ(moonlight_config_set_host_port(&config, 0, 48989), 0);
    EXPECT_STREQ(config.hosts[0].unique_id, "one");

    EXPECT_EQ(moonlight_config_set_host_port(&config, 0, 0), -1);
    EXPECT_EQ(moonlight_config_set_host_port(&config, 2, 48989), -1);
    EXPECT_EQ(moonlight_config_set_host_port(nullptr, 0, 48989), -1);
}

TEST(Configuration, ChangingAPortOntoASavedEndpointMergesThePcs)
{
    const std::uint8_t first_mac[MOONLIGHT_WOL_MAC_BYTES] = {0x02, 0x10, 0x20, 0x30, 0x40, 0x50};
    const std::uint8_t other_mac[MOONLIGHT_WOL_MAC_BYTES] = {0x0a, 0x11, 0x21, 0x31, 0x41, 0x51};
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "Old", "", first_mac, false),
        0);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48989, "New", "", other_mac, true),
        1);
    config.selected_host = 0;

    EXPECT_EQ(moonlight_config_set_host_port(&config, 0, 48989), 0);
    ASSERT_EQ(config.host_count, 1U);
    EXPECT_EQ(config.selected_host, 0U);
    EXPECT_STREQ(config.hosts[0].name, "Old");
    EXPECT_EQ(config.hosts[0].http_port, 48989U);
    EXPECT_EQ(config.hosts[0].manual, 1U);
    EXPECT_TRUE(MacIsUnknown(config.hosts[0]));
}

TEST(Configuration, HostPortFallsBackToTheDefault)
{
    moonlight_config_host_t host{};
    EXPECT_EQ(moonlight_config_host_port(nullptr), MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    EXPECT_EQ(moonlight_config_host_port(&host), MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    host.http_port = 70000;
    EXPECT_EQ(moonlight_config_host_port(&host), MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT);
    host.http_port = 1029;
    EXPECT_EQ(moonlight_config_host_port(&host), 1029U);
}

TEST(Configuration, ParsesAnAddressWithAnOptionalPort)
{
    char address[MOONLIGHT_CONFIG_ADDRESS_SIZE]{};
    std::uint16_t port = 1;

    ASSERT_TRUE(moonlight_config_parse_endpoint("192.168.1.50", address, &port));
    EXPECT_STREQ(address, "192.168.1.50");
    EXPECT_EQ(port, 0U);
    ASSERT_TRUE(moonlight_config_parse_endpoint("  192.168.001.050:48989 ", address, &port));
    EXPECT_STREQ(address, "192.168.1.50");
    EXPECT_EQ(port, 48989U);
    ASSERT_TRUE(moonlight_config_parse_endpoint("10.0.0.1:65535", address, &port));
    EXPECT_EQ(port, 65535U);

    for (const char *text :
         {"", " ", "192.168.1", "192.168.1.256", "192.168.1.50.1",
          "192.168.1.50:", "192.168.1.50:0", "192.168.1.50:65536", "192.168.1.50:-1",
          "192.168.1.50 :80", "192.168.1.50:80:1", "192.168.1.50 x", "-1.2.3.4", "1..2.3",
          "192.168.1.50:99999999999999999999"})
        EXPECT_FALSE(moonlight_config_parse_endpoint(text, address, &port)) << text;
    EXPECT_FALSE(moonlight_config_parse_endpoint(nullptr, address, &port));
}

TEST(Configuration, ParsesAHostNameWithAnOptionalPort)
{
    char address[MOONLIGHT_CONFIG_ADDRESS_SIZE]{};
    std::uint16_t port = 1;

    ASSERT_TRUE(moonlight_config_parse_endpoint("My-PC.DynDNS.org", address, &port));
    EXPECT_STREQ(address, "my-pc.dyndns.org");
    EXPECT_EQ(port, 0U);
    ASSERT_TRUE(moonlight_config_parse_endpoint(" pc.local:48989 ", address, &port));
    EXPECT_STREQ(address, "pc.local");
    EXPECT_EQ(port, 48989U);
    ASSERT_TRUE(moonlight_config_parse_endpoint("gaming-pc", address, &port));
    EXPECT_STREQ(address, "gaming-pc");
    ASSERT_TRUE(moonlight_config_parse_endpoint("a.b.c.d", address, &port));
    EXPECT_STREQ(address, "a.b.c.d");
    ASSERT_TRUE(moonlight_config_parse_endpoint("1pc.example.org:65535", address, &port));
    EXPECT_STREQ(address, "1pc.example.org");
    EXPECT_EQ(port, 65535U);

    // The longest name that fits the saved address.
    const std::string longest = std::string(63, 'a');
    ASSERT_TRUE(moonlight_config_parse_endpoint(longest.c_str(), address, &port));
    EXPECT_EQ(longest, address);

    const std::string label_too_long = std::string(64, 'a') + ".org";
    const std::string name_too_long = std::string(40, 'a') + "." + std::string(30, 'b');
    for (const std::string &text :
         {std::string("-pc.lan"), std::string("pc-.lan"), std::string("pc..lan"),
          std::string(".pc.lan"), std::string("pc.lan."), std::string("my_pc"),
          std::string("pc lan"), std::string("pc.lan:0"), std::string("pc.lan:"),
          std::string("pc.lan:1:2"), std::string("http://pc.lan"), std::string("[::1]"),
          std::string("pc.123"), label_too_long, name_too_long})
        EXPECT_FALSE(moonlight_config_parse_endpoint(text.c_str(), address, &port)) << text;
}

TEST(Configuration, ParsesIPv6Endpoints)
{
    char address[MOONLIGHT_CONFIG_ADDRESS_SIZE]{};
    std::uint16_t port = 1;
    const struct
    {
        const char *text, *address;
        unsigned port;
    } good[] = {
        {"2001:db8::10", "2001:db8::10", 0},
        {" 2001:0DB8:0:0:0:0:0:0010 ", "2001:db8::10", 0},
        {"[2001:db8::10]", "2001:db8::10", 0},
        {"[2001:db8::10]:48989", "2001:db8::10", 48989},
        {"fd00:1:2:3:4:5:6:7", "fd00:1:2:3:4:5:6:7", 0},
        {"2001:db8:0:1:0:0:0:1", "2001:db8:0:1::1", 0},
        {"2001:0:0:1:0:0:1:1", "2001::1:0:0:1:1", 0},
        {"2001:db8:0:1:1:1:1:1", "2001:db8:0:1:1:1:1:1", 0},
        {"2001:db8::", "2001:db8::", 0},
        {"64:ff9b::192.0.2.1", "64:ff9b::c000:201", 0},
    };
    for (const auto &item : good)
    {
        ASSERT_TRUE(moonlight_config_parse_endpoint(item.text, address, &port)) << item.text;
        EXPECT_STREQ(address, item.address);
        EXPECT_EQ(port, item.port) << item.text;
        // The saved spelling reads back as itself.
        ASSERT_TRUE(moonlight_config_parse_endpoint(item.address, address, &port));
        EXPECT_STREQ(address, item.address);
    }
    for (const char *text : {"::",
                             "::1",
                             "fe80::1",
                             "fe80::1%eth0",
                             "ff02::1",
                             "::ffff:192.168.1.5",
                             "2001:db8",
                             "2001:db8:::1",
                             "2001::db8::1",
                             "2001:db8::12345",
                             "2001:db8::g",
                             "2001:db8::1:",
                             ":2001:db8::1",
                             "1:2:3:4:5:6:7:8:9",
                             "1:2:3:4:5:6:7::8",
                             "1:2:3:4:5:6:7",
                             "[2001:db8::10",
                             "2001:db8::10]",
                             "[2001:db8::10]:",
                             "[2001:db8::10]:0",
                             "[2001:db8::10]:65536",
                             "[2001:db8::10]48989",
                             "[pc.lan]:48989",
                             "[192.168.1.5]:48989",
                             "64:ff9b::192.0.2",
                             "64:ff9b::192.0.2.256",
                             "[]",
                             "["})
        EXPECT_FALSE(moonlight_config_parse_endpoint(text, address, &port)) << text;
}

TEST(Configuration, SavesAPcByIPv6AddressOnce)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    char address[MOONLIGHT_CONFIG_ADDRESS_SIZE]{};
    std::uint16_t port = 0;
    for (const char *text : {"[2001:DB8::10]:48000", "[2001:db8:0:0::0010]:48000"})
    {
        ASSERT_TRUE(moonlight_config_parse_endpoint(text, address, &port));
        ASSERT_EQ(moonlight_config_upsert_host(&config, address, port, "PC", "id", nullptr, true),
                  0);
    }
    EXPECT_EQ(config.host_count, 1U);
    // A search on the home network finds the same PC at its IPv4 address.
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48000, "PC", "id", nullptr, false),
        0);
    EXPECT_EQ(config.host_count, 1U);
    EXPECT_STREQ(config.hosts[0].address, "2001:db8::10");

    for (const char *pc : {"2001:db8::10", "2001:DB8:0::10", "[2001:db8::10]:48000"})
        EXPECT_EQ(prosperolight::forwarded_host(config, pc), 0) << pc;
    for (const char *pc : {"2001:db8::11", "[2001:db8::10]:47989"})
        EXPECT_EQ(prosperolight::forwarded_host(config, pc), -1) << pc;
}

TEST(Configuration, ServerEndpointsAcceptIPv6)
{
    char host[128];
    std::uint16_t port = 0;
    ASSERT_TRUE(server_endpoint_parse("2001:DB8::10", host, sizeof(host), 48989, &port));
    EXPECT_STREQ(host, "2001:db8::10");
    EXPECT_EQ(port, 48989);
    ASSERT_TRUE(server_endpoint_parse("[2001:db8::10]:48000", host, sizeof(host), 0, &port));
    EXPECT_STREQ(host, "2001:db8::10");
    EXPECT_EQ(port, 48000);
    EXPECT_FALSE(server_endpoint_parse("[2001:db8::10]:x", host, sizeof(host), 0, &port));
    EXPECT_FALSE(server_endpoint_parse("2001:db8::10", host, 8, 0, &port));
}

TEST(Configuration, SavesAPcByHostNameOnce)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    char address[MOONLIGHT_CONFIG_ADDRESS_SIZE]{};
    std::uint16_t port = 0;

    ASSERT_TRUE(moonlight_config_parse_endpoint("Home.Example.org:48000", address, &port));
    ASSERT_EQ(moonlight_config_upsert_host(&config, address, port, "PC", "", nullptr, true), 0);
    ASSERT_TRUE(moonlight_config_parse_endpoint("home.example.ORG:48000", address, &port));
    ASSERT_EQ(moonlight_config_upsert_host(&config, address, port, "PC", "", nullptr, true), 0);
    EXPECT_EQ(config.host_count, 1U);
    EXPECT_STREQ(config.hosts[0].address, "home.example.org");
    EXPECT_EQ(moonlight_config_host_port(&config.hosts[0]), 48000U);
}

TEST(Configuration, ParsesAPortNumber)
{
    std::uint16_t port = 0;

    ASSERT_TRUE(moonlight_config_parse_port("47989", &port));
    EXPECT_EQ(port, 47989U);
    ASSERT_TRUE(moonlight_config_parse_port(" 1 ", &port));
    EXPECT_EQ(port, 1U);
    ASSERT_TRUE(moonlight_config_parse_port("65535", &port));
    EXPECT_EQ(port, 65535U);
    for (const char *text : {"", " ", "0", "65536", "-1", "+80", "80a", "4 7", "0x50", "1e3"})
        EXPECT_FALSE(moonlight_config_parse_port(text, &port)) << text;
    EXPECT_FALSE(moonlight_config_parse_port(nullptr, &port));
}

TEST(Configuration, DiscoveryPreservesAnExplicitCustomPort)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 48000, "PC", "host-1", nullptr, true),
        0);
    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.10", 0, "PC discovered", "host-1",
                                           nullptr, false),
              0);
    EXPECT_EQ(config.host_count, 1u);
    EXPECT_STREQ(config.hosts[0].address, "192.168.1.10");
    EXPECT_EQ(config.hosts[0].http_port, 48000u);
    ASSERT_EQ(moonlight_config_set_host_port(&config, 0, 49000), 0);
    EXPECT_EQ(config.hosts[0].http_port, 49000u);
}

TEST(Configuration, UpsertRejectsAHostBeyondCapacity)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    for (std::uint32_t index = 0; index < MOONLIGHT_CONFIG_MAX_HOSTS; ++index)
    {
        char address[MOONLIGHT_CONFIG_ADDRESS_SIZE]{};
        std::snprintf(address, sizeof(address), "192.168.1.%u", index + 1);
        ASSERT_EQ(moonlight_config_upsert_host(&config, address, 0, "PC", "", nullptr, false),
                  static_cast<int>(index));
    }

    EXPECT_EQ(moonlight_config_upsert_host(&config, "192.168.1.99", 0, "Extra", "", nullptr, false),
              -1);
    EXPECT_EQ(config.host_count, MOONLIGHT_CONFIG_MAX_HOSTS);
}

TEST(Configuration, RemovingSelectedHostCompactsAndKeepsTheOtherPC)
{
    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 0, "Old PC", "old", nullptr, false),
        0);
    ASSERT_EQ(moonlight_config_upsert_host(&config, "192.168.1.20", 0, "Other PC", "other", nullptr,
                                           true),
              1);
    config.selected_host = 0;

    EXPECT_FALSE(moonlight_config_remove_host(&config, 2));
    EXPECT_EQ(config.host_count, 2U);
    ASSERT_TRUE(moonlight_config_remove_host(&config, config.selected_host));
    ASSERT_EQ(config.host_count, 1U);
    EXPECT_EQ(config.selected_host, 0U);
    EXPECT_STREQ(config.hosts[0].address, "192.168.1.20");
    EXPECT_EQ(config.hosts[0].manual, 1U);
    EXPECT_EQ(config.hosts[1].address[0], '\0');
    ASSERT_TRUE(moonlight_config_remove_host(&config, 0));
    EXPECT_EQ(config.host_count, 0U);
    EXPECT_EQ(config.selected_host, 0U);
}

TEST(Configuration, FailedLoadLeavesSafeDefaults)
{
    moonlight_config_t config{};
    std::memset(&config, 0xff, sizeof(config));

    EXPECT_FALSE(moonlight_config_load(&config));
    EXPECT_EQ(config.host_count, 0U);
    EXPECT_EQ(config.bitrate_mbps, 20U);
    EXPECT_EQ(config.display_area, MOONLIGHT_DISPLAY_AREA_FULL);
}

// Builds mDNS replies the way a responder does: the PTR answer names the
// instance and later records refer back to earlier names by offset.
struct MdnsPacket
{
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(12, 0);
    int service_offset = -1;

    MdnsPacket()
    {
        bytes[2] = 0x84; // response, authoritative
    }
    void U16(unsigned value)
    {
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
        bytes.push_back(static_cast<std::uint8_t>(value));
    }
    void Pointer(int offset)
    {
        U16(0xc000U | static_cast<unsigned>(offset));
    }
    // Writes the labels, then the end of the name or a pointer to its remainder.
    std::size_t Name(const std::string &name, int pointer = -1)
    {
        const std::size_t offset = bytes.size();
        std::size_t start = 0;
        while (start < name.size())
        {
            std::size_t end = name.find('.', start);
            if (end == std::string::npos)
                end = name.size();
            bytes.push_back(static_cast<std::uint8_t>(end - start));
            bytes.insert(bytes.end(), name.begin() + static_cast<std::ptrdiff_t>(start),
                         name.begin() + static_cast<std::ptrdiff_t>(end));
            start = end + 1;
        }
        if (pointer >= 0)
            Pointer(pointer);
        else
            bytes.push_back(0);
        return offset;
    }
    // Type, class, TTL and a length to fill in; returns where the length is.
    std::size_t Record(unsigned type)
    {
        U16(type);
        U16(1); // class IN
        U16(0); // TTL, high half
        U16(120);
        ++bytes[type == 12 ? 7 : 11]; // PTR is an answer, the rest are additional
        U16(0);
        return bytes.size() - 2;
    }
    void Close(std::size_t length_at)
    {
        const std::size_t length = bytes.size() - length_at - 2;
        bytes[length_at] = static_cast<std::uint8_t>(length >> 8);
        bytes[length_at + 1] = static_cast<std::uint8_t>(length);
    }
    // PTR _nvstream._tcp.local -> <instance>._nvstream._tcp.local; returns the instance offset.
    int Ptr(const std::string &instance)
    {
        if (service_offset < 0)
            service_offset = static_cast<int>(Name("_nvstream._tcp.local"));
        else
            Pointer(service_offset);
        const std::size_t length_at = Record(12);
        const std::size_t target = Name(instance, service_offset);
        Close(length_at);
        return static_cast<int>(target);
    }
    void SrvBody(unsigned port)
    {
        const std::size_t length_at = Record(33);
        U16(0); // priority
        U16(0); // weight
        U16(port);
        Name("host.local");
        Close(length_at);
    }
    // The port record of an instance named earlier in the packet...
    void Srv(int instance_offset, unsigned port)
    {
        Pointer(instance_offset);
        SrvBody(port);
    }
    // ...or of one spelled out in full.
    void Srv(const std::string &owner, unsigned port)
    {
        Name(owner);
        SrvBody(port);
    }
};

TEST(Discovery, ReadsTheAdvertisedPortOfAnInstance)
{
    MdnsPacket packet;
    packet.Srv(packet.Ptr("GAMING-PC"), 48989);
    moonlight_discovered_service_t services[MOONLIGHT_DISCOVERY_MAX_SERVICES]{};

    ASSERT_EQ(moonlight_discovery_parse_response(packet.bytes.data(), packet.bytes.size(), services,
                                                 MOONLIGHT_DISCOVERY_MAX_SERVICES),
              1U);
    EXPECT_STREQ(services[0].name, "GAMING-PC");
    EXPECT_STREQ(services[0].instance, "GAMING-PC._nvstream._tcp.local");
    EXPECT_EQ(services[0].http_port, 48989U);
}

TEST(Discovery, AReplyWithoutAPortRecordLeavesThePortUnknown)
{
    MdnsPacket packet;
    packet.Ptr("GAMING-PC");
    moonlight_discovered_service_t services[MOONLIGHT_DISCOVERY_MAX_SERVICES]{};

    ASSERT_EQ(moonlight_discovery_parse_response(packet.bytes.data(), packet.bytes.size(), services,
                                                 MOONLIGHT_DISCOVERY_MAX_SERVICES),
              1U);
    EXPECT_STREQ(services[0].name, "GAMING-PC");
    EXPECT_EQ(services[0].http_port, 0U);
}

TEST(Discovery, SeparatesTwoInstancesOfOnePc)
{
    MdnsPacket packet;
    // Port records may come first and spell their owner in another case.
    packet.Srv("tv._NVSTREAM._tcp.LOCAL", 48989);
    packet.Srv("printer._ipp._tcp.local", 631);
    const int desk = packet.Ptr("Desk");
    packet.Ptr("TV");
    packet.Srv(desk, 47989);
    moonlight_discovered_service_t services[MOONLIGHT_DISCOVERY_MAX_SERVICES]{};

    const std::uint32_t count = moonlight_discovery_parse_response(
        packet.bytes.data(), packet.bytes.size(), services, MOONLIGHT_DISCOVERY_MAX_SERVICES);
    ASSERT_EQ(count, 2U);
    EXPECT_STREQ(services[0].name, "tv");
    EXPECT_EQ(services[0].http_port, 48989U);
    EXPECT_STREQ(services[1].name, "Desk");
    EXPECT_EQ(services[1].http_port, 47989U);
}

TEST(Discovery, RejectsQueriesAndSurvivesTruncatedReplies)
{
    MdnsPacket packet;
    packet.Srv(packet.Ptr("GAMING-PC"), 48989);
    moonlight_discovered_service_t services[MOONLIGHT_DISCOVERY_MAX_SERVICES]{};

    for (std::size_t length = 0; length < packet.bytes.size(); ++length)
    {
        const std::uint32_t count = moonlight_discovery_parse_response(
            packet.bytes.data(), length, services, MOONLIGHT_DISCOVERY_MAX_SERVICES);
        EXPECT_LE(count, 1U) << length;
        if (count)
            EXPECT_EQ(services[0].http_port, 0U) << length;
    }
    packet.bytes[2] = 0; // a query, not a reply
    EXPECT_EQ(moonlight_discovery_parse_response(packet.bytes.data(), packet.bytes.size(), services,
                                                 MOONLIGHT_DISCOVERY_MAX_SERVICES),
              0U);
    EXPECT_EQ(moonlight_discovery_parse_response(nullptr, 64, services, 1), 0U);
}

std::uint32_t Ipv4(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d)
{
    const std::uint8_t octets[4] = {a, b, c, d};
    std::uint32_t address = 0;
    std::memcpy(&address, octets, sizeof(address));
    return address;
}

TEST(Mdns, AsksForTheAddressesOfAName)
{
    std::uint8_t packet[64];
    const std::uint8_t expected[] = {0,   0,   0, 0,   0,   1,   0,   0,   0, 0, 0, 0,    2,
                                     'p', 'c', 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 1, 0x80, 1};
    ASSERT_EQ(mdns_address_query("pc.local", packet, sizeof(packet)), sizeof(expected));
    EXPECT_EQ(std::memcmp(packet, expected, sizeof(expected)), 0);
    EXPECT_EQ(mdns_address_query("pc.local", packet, sizeof(expected) - 1), 0U);
    EXPECT_EQ(mdns_address_query("pc..local", packet, sizeof(packet)), 0U);
    EXPECT_EQ(mdns_address_query((std::string(64, 'a') + ".local").c_str(), packet, sizeof(packet)),
              0U);
}

TEST(Mdns, ReadsOnlyTheAddressesOfTheNameAsked)
{
    MdnsPacket packet;
    const auto address = [&](const char *name, std::vector<std::uint8_t> data)
    {
        packet.Name(name);
        const std::size_t length_at = packet.Record(1);
        packet.bytes.insert(packet.bytes.end(), data.begin(), data.end());
        packet.Close(length_at);
    };
    address("other.local", {10, 0, 0, 1});
    address("My-PC.local", {192, 168, 1, 50});
    address("my-pc.local", {192, 168, 1}); // malformed
    address("my-pc.local", {10, 7, 0, 2});
    std::uint32_t found[4] = {};
    std::uint32_t ttl = 0;
    ASSERT_EQ(mdns_read_addresses(packet.bytes.data(), packet.bytes.size(), "my-pc.local", found, 4,
                                  &ttl),
              2U);
    EXPECT_EQ(found[0], Ipv4(192, 168, 1, 50));
    EXPECT_EQ(found[1], Ipv4(10, 7, 0, 2));
    EXPECT_EQ(ttl, 120U);
    EXPECT_EQ(mdns_read_addresses(packet.bytes.data(), packet.bytes.size(), "my-pc.local", found, 1,
                                  &ttl),
              1U);
    EXPECT_EQ(
        mdns_read_addresses(packet.bytes.data(), packet.bytes.size(), "pc.local", found, 4, &ttl),
        0U);
    // Cut anywhere, a reply is never read past its end.
    for (std::size_t length = 0; length < packet.bytes.size(); ++length)
    {
        const std::vector<std::uint8_t> cut(
            packet.bytes.begin(), packet.bytes.begin() + static_cast<std::ptrdiff_t>(length));
        EXPECT_LE(mdns_read_addresses(cut.data(), cut.size(), "my-pc.local", found, 4, &ttl), 2U);
    }
    packet.bytes[2] = 0; // a question, not a reply
    EXPECT_EQ(mdns_read_addresses(packet.bytes.data(), packet.bytes.size(), "my-pc.local", found, 4,
                                  &ttl),
              0U);
}

TEST(Configuration, AnIdentityMatchKeepsASavedName)
{
    EXPECT_TRUE(moonlight_config_is_typed("my-pc.local"));
    EXPECT_TRUE(moonlight_config_is_typed("1pc"));
    EXPECT_FALSE(moonlight_config_is_typed("192.168.1.10"));
    EXPECT_FALSE(moonlight_config_is_typed(""));
    EXPECT_TRUE(moonlight_config_is_typed("2001:db8::10"));

    moonlight_config_t config{};
    moonlight_config_defaults(&config);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "my-pc.local", 48989, "PC", "one", nullptr, true), 0);
    ASSERT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "PC", "", nullptr, false), 1);
    config.selected_host = 1;
    EXPECT_EQ(
        moonlight_config_upsert_host(&config, "192.168.1.10", 47989, "PC", "one", nullptr, false),
        0);
    ASSERT_EQ(config.host_count, 1U);
    EXPECT_EQ(config.selected_host, 0U);
    EXPECT_STREQ(config.hosts[0].address, "my-pc.local");
    EXPECT_EQ(moonlight_config_host_port(&config.hosts[0]), 48989U);

    // A name typed later replaces the address, or an older name.
    ASSERT_EQ(moonlight_config_upsert_host(&config, "desk.lan", 47989, "PC", "one", nullptr, true),
              0);
    EXPECT_STREQ(config.hosts[0].address, "desk.lan");
}

TEST(Discovery, ListsEveryEndpointOnceWithItsPort)
{
    MdnsPacket plain;
    plain.Ptr("Desk");
    MdnsPacket with_port;
    with_port.Srv(with_port.Ptr("Desk"), 48989);
    MdnsPacket second;
    second.Srv(second.Ptr("TV"), 50000);
    MdnsPacket other;
    other.Ptr("Laptop");

    // The first PC answers twice (the port arrives late) and runs two instances.
    mdns_replies = {{plain.bytes, {192, 168, 1, 10}},
                    {with_port.bytes, {192, 168, 1, 10}},
                    {second.bytes, {192, 168, 1, 10}},
                    {with_port.bytes, {192, 168, 1, 10}},
                    {other.bytes, {192, 168, 1, 30}}};
    moonlight_discovered_host_t hosts[MOONLIGHT_DISCOVERY_MAX_HOSTS]{};

    ASSERT_EQ(moonlight_discover_hosts(hosts, MOONLIGHT_DISCOVERY_MAX_HOSTS), 3U);
    EXPECT_TRUE(mdns_replies.empty());
    EXPECT_STREQ(hosts[0].address, "192.168.1.10");
    EXPECT_STREQ(hosts[0].name, "Desk");
    EXPECT_EQ(hosts[0].http_port, 48989U);
    EXPECT_STREQ(hosts[1].address, "192.168.1.10");
    EXPECT_STREQ(hosts[1].name, "TV");
    EXPECT_EQ(hosts[1].http_port, 50000U);
    EXPECT_STREQ(hosts[2].address, "192.168.1.30");
    EXPECT_STREQ(hosts[2].name, "Laptop");
    EXPECT_EQ(hosts[2].http_port, 0U);
}

TEST(HostHealth, DebouncesTransientFailuresAndRecovers)
{
    MoonlightHealthState health{};

    EXPECT_EQ(health.Record(false), MoonlightHealthState::recovery_delay_ms);
    EXPECT_TRUE(health.Reconnecting());
    EXPECT_EQ(health.Record(false), MoonlightHealthState::recovery_delay_ms);
    EXPECT_TRUE(health.Reconnecting());
    EXPECT_EQ(health.Record(false), MoonlightHealthState::steady_delay_ms);
    EXPECT_FALSE(health.Reconnecting());
    EXPECT_EQ(health.consecutive_failures, MoonlightHealthState::offline_failure_threshold);

    EXPECT_EQ(health.Record(true), MoonlightHealthState::steady_delay_ms);
    EXPECT_EQ(health.consecutive_failures, 0U);
    EXPECT_FALSE(health.Reconnecting());
}
} // namespace

namespace
{

std::vector<std::uint8_t> picture_of(std::uint8_t red, std::uint8_t green, std::uint8_t blue)
{
    std::vector<std::uint8_t> picture(static_cast<std::size_t>(connecting::kWidth) *
                                      connecting::kHeight * 4u);
    for (std::size_t at = 0; at < picture.size(); at += 4)
    {
        picture[at] = red;
        picture[at + 1] = green;
        picture[at + 2] = blue;
        picture[at + 3] = 255;
    }
    return picture;
}

constexpr std::size_t kPlateLuma =
    static_cast<std::size_t>(connecting::kWidth) * connecting::kSurfaceHeight;

} // namespace

TEST(ConnectingScreen, PictureBecomesLimitedRangeVideo)
{
    const std::vector<std::uint8_t> white = picture_of(255, 255, 255);
    connecting::Plate plate;
    std::vector<std::uint8_t> surface(connecting::surface_bytes(false));

    plate.build(white.data(), {}, false);
    EXPECT_FALSE(plate.has_bar());
    plate.compose(surface.data(), 0.0f, 1.0f);
    EXPECT_EQ(surface[0], 235);
    EXPECT_EQ(surface[kPlateLuma], 128);
    // The rows below the picture are padding: black.
    EXPECT_EQ(surface[static_cast<std::size_t>(connecting::kHeight) * connecting::kWidth], 16);

    // Without a picture the plate is a black screen.
    plate.build(nullptr, {}, false);
    plate.compose(surface.data(), 1.0f, 1.0f);
    EXPECT_EQ(surface[0], 16);
    EXPECT_EQ(surface[kPlateLuma + 1], 128);
}

TEST(LossRecovery, MeasuresTheGapByTheFrameThatEndedIt)
{
    moonlight::LossRecoveryStats stats;
    stats.decoded(1, true, 1000, 0);
    stats.decoded(2, false, 2000, 0);
    EXPECT_EQ(stats.keyframe.gap.count + stats.without_keyframe.gap.count, 0u);
    stats.decoded(5, false, 52000, 0);
    EXPECT_EQ(stats.without_keyframe.gap.count, 1u);
    EXPECT_EQ(stats.without_keyframe.gap.max_us, 50000u);
    EXPECT_EQ(stats.without_keyframe.frames_lost, 2u);
    stats.decoded(10, true, 152000, 0);
    EXPECT_EQ(stats.keyframe.gap.max_us, 100000u);
    EXPECT_EQ(stats.keyframe.frames_lost, 4u);
    // The queue was discarded here, so nothing was lost on the way.
    stats.decoded(20, true, 200000, 1);
    EXPECT_EQ(stats.keyframe.gap.count, 1u);
    EXPECT_EQ(stats.refused_after_loss, 0u);
}

TEST(LossRecovery, BlamesARefusalOnlySoonAfterALoss)
{
    moonlight::LossRecoveryStats stats;
    stats.decoded(1, true, 1000, 0);
    stats.refused(2, false, 0); // Nothing was lost.
    EXPECT_EQ(stats.refused_after_loss, 0u);
    // Refused at the recovery frame: the keyframe ends the same gap.
    stats.decoded(2, false, 2000, 0);
    stats.refused(5, false, 0);
    EXPECT_EQ(stats.refused_after_loss, 1u);
    stats.decoded(9, true, 82000, 1);
    EXPECT_EQ(stats.keyframe.gap.max_us, 80000u);
    // Refused shortly after a recovery, and once only.
    stats.decoded(12, false, 90000, 1);
    stats.decoded(13, false, 91000, 1);
    stats.refused(14, false, 1);
    stats.refused(15, false, 2);
    EXPECT_EQ(stats.refused_after_loss, 2u);
    // Long after a recovery the loss is not the cause.
    stats.decoded(20, true, 100000, 2);
    stats.decoded(22, false, 110000, 2);
    for (int frame = 23; frame < 100; ++frame)
        stats.decoded(frame, false, 110000u + static_cast<uint64_t>(frame), 2);
    stats.refused(100, false, 2);
    EXPECT_EQ(stats.refused_after_loss, 2u);
}

TEST(ConnectingScreen, BarFillsFromTheLeftAndNeverPastItsProgress)
{
    const std::vector<std::uint8_t> dark = picture_of(10, 10, 10);
    connecting::Bar bar;
    bar.x = 96.0f;
    bar.y = 974.0f;
    bar.width = 1728.0f;
    bar.height = 10.0f;
    connecting::Plate plate;
    std::vector<std::uint8_t> whole(connecting::surface_bytes(false));
    std::vector<std::uint8_t> rows(connecting::surface_bytes(false));
    const auto luma = [](const std::vector<std::uint8_t> &surface, int x)
    { return surface[979u * connecting::kWidth + static_cast<std::size_t>(x)]; };

    plate.build(dark.data(), bar, false);
    ASSERT_TRUE(plate.has_bar());
    plate.compose(whole.data(), 0.5f, 1.0f);
    EXPECT_EQ(luma(whole, 500), 235); // inside the fill
    EXPECT_LT(luma(whole, 1200), 30); // beyond it: the picture
    EXPECT_LT(luma(whole, 90), 30);   // left of the bar
    // Redrawing only the bar's rows gives the same picture, and says what it wrote.
    plate.compose(rows.data(), 0.2f, 1.0f);
    connecting::Range written[2];
    plate.compose_bar(rows.data(), 0.5f, written);
    EXPECT_EQ(rows, whole);
    EXPECT_GT(written[0].bytes, 0u);
    EXPECT_LT(written[0].bytes, 40u * connecting::kWidth);
    EXPECT_GE(written[1].offset, kPlateLuma);
    // Nothing is filled at zero.
    plate.compose(whole.data(), 0.0f, 1.0f);
    EXPECT_LT(luma(whole, 100), 30);
}

TEST(ConnectingScreen, FadesToVideoBlack)
{
    const std::vector<std::uint8_t> colour = picture_of(200, 40, 90);
    connecting::Bar bar;
    bar.x = 96.0f;
    bar.y = 974.0f;
    bar.width = 1728.0f;
    bar.height = 10.0f;
    connecting::Plate plate;
    std::vector<std::uint8_t> surface(connecting::surface_bytes(false));

    plate.build(colour.data(), bar, false);
    plate.compose(surface.data(), 1.0f, 1.0f);
    const int bright = surface[0];
    plate.compose(surface.data(), 1.0f, 0.5f);
    EXPECT_LT(surface[0], bright);
    EXPECT_GT(surface[0], 16);
    plate.compose(surface.data(), 1.0f, 0.0f);
    for (std::size_t at = 0; at < surface.size(); at += 977)
        EXPECT_EQ(surface[at], at < kPlateLuma ? 16 : 128) << at;
}

TEST(ConnectingScreen, HdrPlateUsesTenBitPqLevels)
{
    const std::vector<std::uint8_t> white = picture_of(255, 255, 255);
    connecting::Plate plate;
    std::vector<std::uint16_t> surface(connecting::surface_bytes(true) / 2u);

    plate.build(white.data(), {}, true);
    plate.compose(surface.data(), 0.0f, 1.0f);
    // White at 203 nits is 58% of the PQ signal: far from the top of the range.
    EXPECT_GT(surface[0], 555);
    EXPECT_LT(surface[0], 590);
    EXPECT_EQ(surface[kPlateLuma], 512);
    plate.compose(surface.data(), 0.0f, 0.0f);
    EXPECT_EQ(surface[0], 64);
}

TEST(ConnectingScreen, TenBitSdrPlateKeepsTheSdrPicture)
{
    const std::vector<std::uint8_t> colour = picture_of(200, 40, 90);
    connecting::Plate plate;
    std::vector<std::uint8_t> eight(connecting::surface_bytes(false));
    std::vector<std::uint16_t> ten(connecting::surface_bytes(true) / 2u);
    plate.build(colour.data(), {}, false);
    plate.compose(eight.data(), 0.0f, 1.0f);
    plate.build(colour.data(), {}, false, true);
    plate.compose(ten.data(), 0.0f, 1.0f);
    for (const std::size_t at : {std::size_t{0}, kPlateLuma, kPlateLuma + 1u})
        EXPECT_NEAR(ten[at] / 4.0, eight[at], 0.76) << at;
    // White is the top of the limited range, not the 58% of a PQ picture.
    const std::vector<std::uint8_t> white = picture_of(255, 255, 255);
    plate.build(white.data(), {}, false, true);
    plate.compose(ten.data(), 0.0f, 1.0f);
    EXPECT_EQ(ten[0], 940);
    EXPECT_EQ(ten[kPlateLuma], 512);
}

TEST(WakeOnLan, ParsesLowercaseColonMac)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    ASSERT_EQ(moonlight_wol_parse_mac("02:ab:cd:ef:12:34", parsed), 1);
    const std::uint8_t expected[] = {0x02, 0xab, 0xcd, 0xef, 0x12, 0x34};
    for (std::size_t index = 0; index < MOONLIGHT_WOL_MAC_BYTES; ++index)
        EXPECT_EQ(parsed[index], expected[index]) << index;
}

TEST(WakeOnLan, ParsesUppercaseHyphenMac)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    ASSERT_EQ(moonlight_wol_parse_mac("02-AB-CD-EF-12-34", parsed), 1);
    const std::uint8_t expected[] = {0x02, 0xab, 0xcd, 0xef, 0x12, 0x34};
    for (std::size_t index = 0; index < MOONLIGHT_WOL_MAC_BYTES; ++index)
        EXPECT_EQ(parsed[index], expected[index]) << index;
}

TEST(WakeOnLan, ParsesUppercaseColonMac)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    ASSERT_EQ(moonlight_wol_parse_mac("02:AB:CD:EF:12:34", parsed), 1);
    const std::uint8_t expected[] = {0x02, 0xab, 0xcd, 0xef, 0x12, 0x34};
    for (std::size_t index = 0; index < MOONLIGHT_WOL_MAC_BYTES; ++index)
        EXPECT_EQ(parsed[index], expected[index]) << index;
}

TEST(WakeOnLan, RejectsWrongOctetCounts)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa};
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44:55:66", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac(nullptr, parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44:55", nullptr), 0);
    for (std::size_t index = 0; index < MOONLIGHT_WOL_MAC_BYTES; ++index)
        EXPECT_EQ(parsed[index], 0xaa) << index;
}

TEST(WakeOnLan, RejectsMixedSeparators)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    EXPECT_EQ(moonlight_wol_parse_mac("02:11-22:33:44:55", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02-11:22-33:44:55", parsed), 0);
}

TEST(WakeOnLan, RejectsBadSeparators)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    EXPECT_EQ(moonlight_wol_parse_mac("02/11/22/33/44/55", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02 11 22 33 44 55", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02,11,22,33,44,55", parsed), 0);
}

TEST(WakeOnLan, RejectsBadHex)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44:GG", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44:5", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44:5G", parsed), 0);
}

TEST(WakeOnLan, RejectsLeadingAndTrailingJunk)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    EXPECT_EQ(moonlight_wol_parse_mac("x02:11:22:33:44:55", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44:55x", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("02:11:22:33:44:55 ", parsed), 0);
}

TEST(WakeOnLan, RejectsAllZeroBroadcastAndMulticast)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    EXPECT_EQ(moonlight_wol_parse_mac("00:00:00:00:00:00", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("ff:ff:ff:ff:ff:ff", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("01:00:00:00:00:01", parsed), 0);
    EXPECT_EQ(moonlight_wol_parse_mac("03:00:00:00:00:01", parsed), 0);
}

TEST(WakeOnLan, AcceptsLocallyAdministeredUnicast)
{
    std::uint8_t parsed[MOONLIGHT_WOL_MAC_BYTES] = {};
    ASSERT_EQ(moonlight_wol_parse_mac("02:00:00:00:00:01", parsed), 1);
    EXPECT_EQ(moonlight_wol_mac_is_valid(parsed), 1);
    EXPECT_EQ(parsed[0], 0x02);
    EXPECT_EQ(parsed[5], 0x01);
}

TEST(WakeOnLan, BinaryValidityRejectsMalformedValues)
{
    const std::uint8_t locally_administered[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const std::uint8_t global_unicast[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    const std::uint8_t all_zero[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::uint8_t broadcast[] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    const std::uint8_t multicast[] = {0x01, 0x11, 0x22, 0x33, 0x44, 0x55};
    EXPECT_EQ(moonlight_wol_mac_is_valid(locally_administered), 1);
    EXPECT_EQ(moonlight_wol_mac_is_valid(global_unicast), 1);
    EXPECT_EQ(moonlight_wol_mac_is_valid(all_zero), 0);
    EXPECT_EQ(moonlight_wol_mac_is_valid(broadcast), 0);
    EXPECT_EQ(moonlight_wol_mac_is_valid(multicast), 0);
    EXPECT_EQ(moonlight_wol_mac_is_valid(nullptr), 0);
}

TEST(WakeOnLan, BuildsExact102BytePacket)
{
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    std::uint8_t packet[MOONLIGHT_WOL_PACKET_BYTES] = {};
    ASSERT_EQ(MOONLIGHT_WOL_PACKET_BYTES, 102U);
    ASSERT_EQ(moonlight_wol_build_packet(mac, packet), 1);
    for (std::size_t index = 0; index < MOONLIGHT_WOL_MAC_BYTES; ++index)
        EXPECT_EQ(packet[index], 0xff) << index;
    for (std::size_t repetition = 0; repetition < 16U; ++repetition)
    {
        for (std::size_t index = 0; index < MOONLIGHT_WOL_MAC_BYTES; ++index)
            EXPECT_EQ(
                packet[MOONLIGHT_WOL_MAC_BYTES + repetition * MOONLIGHT_WOL_MAC_BYTES + index],
                mac[index])
                << repetition << index;
    }
}

TEST(WakeOnLan, RejectsInvalidMacForPacket)
{
    const std::uint8_t invalid[] = {0x01, 0x11, 0x22, 0x33, 0x44, 0x55};
    std::uint8_t packet[MOONLIGHT_WOL_PACKET_BYTES];
    for (std::size_t index = 0; index < MOONLIGHT_WOL_PACKET_BYTES; ++index)
        packet[index] = 0xaa;
    EXPECT_EQ(moonlight_wol_build_packet(invalid, packet), 0);
    for (std::size_t index = 0; index < MOONLIGHT_WOL_PACKET_BYTES; ++index)
        EXPECT_EQ(packet[index], 0xaa) << index;
    EXPECT_EQ(moonlight_wol_build_packet(nullptr, packet), 0);
    EXPECT_EQ(moonlight_wol_build_packet(invalid, nullptr), 0);
}

TEST(WakeOnLan, DerivesDefaultPorts)
{
    std::uint16_t ports[MOONLIGHT_WOL_MAX_PORTS] = {};
    const std::uint16_t expected[] = {9U, 47009U, 47998U, 47999U, 48000U, 48002U, 48010U};
    const std::size_t count =
        moonlight_wol_derive_ports(MOONLIGHT_WOL_DEFAULT_HTTP_PORT, ports, MOONLIGHT_WOL_MAX_PORTS);
    ASSERT_EQ(count, 7U);
    for (std::size_t index = 0; index < count; ++index)
    {
        EXPECT_EQ(ports[index], expected[index]) << index;
        EXPECT_NE(ports[index], 7U);
    }
}

TEST(WakeOnLan, DerivesCustomPorts)
{
    std::uint16_t ports[MOONLIGHT_WOL_MAX_PORTS] = {};
    const std::uint16_t expected[] = {9U, 47009U, 48009U, 48010U, 48011U, 48013U, 48021U};
    const std::size_t count = moonlight_wol_derive_ports(48000U, ports, MOONLIGHT_WOL_MAX_PORTS);
    ASSERT_EQ(count, 7U);
    for (std::size_t index = 0; index < count; ++index)
        EXPECT_EQ(ports[index], expected[index]) << index;
}

TEST(WakeOnLan, DeduplicatesPortCollisions)
{
    std::uint16_t ports[MOONLIGHT_WOL_MAX_PORTS] = {};
    const std::uint16_t expected[] = {9U, 47009U, 10U, 11U, 13U, 21U};
    const std::size_t count = moonlight_wol_derive_ports(0U, ports, MOONLIGHT_WOL_MAX_PORTS);
    ASSERT_EQ(count, 6U);
    for (std::size_t index = 0; index < count; ++index)
        EXPECT_EQ(ports[index], expected[index]) << index;

    const std::uint16_t duplicate_static[] = {9U, 47009U, 47010U, 47011U, 47013U, 47021U};
    const std::size_t duplicate_count =
        moonlight_wol_derive_ports(47000U, ports, MOONLIGHT_WOL_MAX_PORTS);
    ASSERT_EQ(duplicate_count, 6U);
    for (std::size_t index = 0; index < duplicate_count; ++index)
        EXPECT_EQ(ports[index], duplicate_static[index]) << index;
}

TEST(WakeOnLan, SkipsOverflowingPorts)
{
    std::uint16_t ports[MOONLIGHT_WOL_MAX_PORTS] = {};
    const std::uint16_t overflow_expected[] = {9U, 47009U};
    const std::size_t overflow_count =
        moonlight_wol_derive_ports(65535U, ports, MOONLIGHT_WOL_MAX_PORTS);
    ASSERT_EQ(overflow_count, 2U);
    EXPECT_EQ(ports[0], overflow_expected[0]);
    EXPECT_EQ(ports[1], overflow_expected[1]);

    const std::uint16_t boundary_expected[] = {9U, 47009U, 65523U, 65524U, 65525U, 65527U, 65535U};
    const std::size_t boundary_count =
        moonlight_wol_derive_ports(65514U, ports, MOONLIGHT_WOL_MAX_PORTS);
    ASSERT_EQ(boundary_count, 7U);
    for (std::size_t index = 0; index < boundary_count; ++index)
        EXPECT_EQ(ports[index], boundary_expected[index]) << index;

    const std::size_t skipped_count =
        moonlight_wol_derive_ports(65515U, ports, MOONLIGHT_WOL_MAX_PORTS);
    ASSERT_EQ(skipped_count, 6U);
    EXPECT_EQ(ports[5], 65528U);
}

TEST(WakeOnLan, BoundsPortOutputByCapacity)
{
    std::uint16_t ports[MOONLIGHT_WOL_MAX_PORTS];
    for (std::size_t index = 0; index < MOONLIGHT_WOL_MAX_PORTS; ++index)
        ports[index] = 0xaaaa;
    const std::size_t count =
        moonlight_wol_derive_ports(MOONLIGHT_WOL_DEFAULT_HTTP_PORT, ports, 3U);
    ASSERT_EQ(count, 7U);
    EXPECT_EQ(ports[0], 9U);
    EXPECT_EQ(ports[1], 47009U);
    EXPECT_EQ(ports[2], 47998U);
    for (std::size_t index = 3; index < MOONLIGHT_WOL_MAX_PORTS; ++index)
        EXPECT_EQ(ports[index], 0xaaaa) << index;
    EXPECT_EQ(moonlight_wol_derive_ports(MOONLIGHT_WOL_DEFAULT_HTTP_PORT, nullptr,
                                         MOONLIGHT_WOL_MAX_PORTS),
              7U);
}

TEST(WakeOnLan, PlansLimitedBroadcastFallbackWithoutInputs)
{
    moonlight_wol_target_plan plan{};
    ASSERT_EQ(moonlight_wol_plan_targets(nullptr, 0U, nullptr, 0U, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                         &plan),
              1);
    ASSERT_EQ(plan.address_count, 1U);
    EXPECT_EQ(plan.addresses[0], 0xFFFFFFFFU);
    const std::uint16_t expected_ports[] = {9U, 47009U, 47998U, 47999U, 48000U, 48002U, 48010U};
    ASSERT_EQ(plan.port_count, 7U);
    for (std::size_t index = 0; index < plan.port_count; ++index)
        EXPECT_EQ(plan.ports[index], expected_ports[index]) << index;
}

TEST(WakeOnLan, DeduplicatesPlanAddressesAndPorts)
{
    const std::uint32_t required[] = {0xC000020AU, 0xC000020AU, 0xC6336414U};
    const std::uint32_t interfaces[] = {0xCB00711EU, 0xC000020AU, 0xCB00711EU};
    moonlight_wol_target_plan plan{};
    ASSERT_EQ(moonlight_wol_plan_targets(required, 3U, interfaces, 3U, 48000U, &plan), 1);
    ASSERT_EQ(plan.address_count, 4U);
    EXPECT_EQ(plan.addresses[0], 0xFFFFFFFFU);
    EXPECT_EQ(plan.addresses[1], 0xC000020AU);
    EXPECT_EQ(plan.addresses[2], 0xC6336414U);
    EXPECT_EQ(plan.addresses[3], 0xCB00711EU);
    const std::uint16_t expected_ports[] = {9U, 47009U, 48009U, 48010U, 48011U, 48013U, 48021U};
    ASSERT_EQ(plan.port_count, 7U);
    for (std::size_t index = 0; index < plan.port_count; ++index)
        EXPECT_EQ(plan.ports[index], expected_ports[index]) << index;
}

TEST(WakeOnLan, RejectsInvalidTargetPlanInputs)
{
    moonlight_wol_target_plan plan{};
    EXPECT_EQ(moonlight_wol_plan_targets(nullptr, 1U, nullptr, 0U, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                         &plan),
              0);
    EXPECT_EQ(moonlight_wol_plan_targets(nullptr, 0U, nullptr, 1U, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                         &plan),
              0);
    EXPECT_EQ(moonlight_wol_plan_targets(nullptr, 0U, nullptr, 0U, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                         nullptr),
              0);
}

namespace wol_test
{
struct SentDatagram
{
    std::uint32_t address = 0;
    std::uint16_t port = 0;
    std::uint8_t packet[MOONLIGHT_WOL_PACKET_BYTES] = {};
};

struct FakeTransport
{
    std::uint32_t resolved[MOONLIGHT_WOL_MAX_ADDRESSES] = {};
    std::size_t resolved_count = 0;
    bool resolve_success = true;
    bool resolver_called = false;
    std::string requested_host;

    std::uint32_t interfaces[MOONLIGHT_WOL_MAX_ADDRESSES] = {};
    std::size_t interface_count = 0;
    bool enumerate_success = true;
    bool enumerate_called = false;

    int socket_value = 7;
    bool socket_success = true;
    bool open_called = false;

    bool broadcast_success = true;
    int broadcast_calls = 0;

    std::size_t fail_from = static_cast<std::size_t>(-1);
    std::size_t short_from = static_cast<std::size_t>(-1);
    std::vector<SentDatagram> sent;

    bool close_success = true;
    int close_calls = 0;
};

static int resolve_ipv4(void *context, const char *host, std::uint32_t *out_addresses,
                        std::size_t capacity, std::size_t *out_count)
{
    auto *fake = static_cast<FakeTransport *>(context);
    fake->resolver_called = true;
    fake->requested_host = host == nullptr ? "" : host;
    if (!fake->resolve_success)
        return 0;
    const std::size_t copied = fake->resolved_count < capacity ? fake->resolved_count : capacity;
    for (std::size_t index = 0; index < copied; ++index)
        out_addresses[index] = fake->resolved[index];
    *out_count = copied;
    return 1;
}

static int enumerate_interface_broadcasts(void *context, std::uint32_t *out_addresses,
                                          std::size_t capacity, std::size_t *out_count)
{
    auto *fake = static_cast<FakeTransport *>(context);
    fake->enumerate_called = true;
    if (!fake->enumerate_success)
        return 0;
    const std::size_t copied = fake->interface_count < capacity ? fake->interface_count : capacity;
    for (std::size_t index = 0; index < copied; ++index)
        out_addresses[index] = fake->interfaces[index];
    *out_count = copied;
    return 1;
}

static int open_udp_socket(void *context)
{
    auto *fake = static_cast<FakeTransport *>(context);
    fake->open_called = true;
    return fake->socket_success ? fake->socket_value : -1;
}

static int enable_broadcast(void *context, int socket_id)
{
    (void)socket_id;
    auto *fake = static_cast<FakeTransport *>(context);
    ++fake->broadcast_calls;
    return fake->broadcast_success ? 0 : -1;
}

static int send_datagram(void *context, int socket_id, std::uint32_t address, std::uint16_t port,
                         const std::uint8_t *packet, std::size_t packet_bytes)
{
    (void)socket_id;
    auto *fake = static_cast<FakeTransport *>(context);
    const std::size_t index = fake->sent.size();
    if (index >= fake->fail_from)
        return -1;
    if (index >= fake->short_from)
        return MOONLIGHT_WOL_PACKET_BYTES - 1;
    if (packet == nullptr || packet_bytes != MOONLIGHT_WOL_PACKET_BYTES)
        return -1;
    SentDatagram sent;
    sent.address = address;
    sent.port = port;
    std::memcpy(sent.packet, packet, packet_bytes);
    fake->sent.push_back(sent);
    return static_cast<int>(packet_bytes);
}

static int close_udp_socket(void *context, int socket_id)
{
    (void)socket_id;
    auto *fake = static_cast<FakeTransport *>(context);
    ++fake->close_calls;
    return fake->close_success ? 0 : -1;
}

static moonlight_wol_send_operations operations()
{
    return {resolve_ipv4,    enumerate_interface_broadcasts,
            open_udp_socket, enable_broadcast,
            send_datagram,   close_udp_socket};
}
} // namespace wol_test

TEST(WakeOnLan, SendsLiteralTargetWithBroadcastAndExactPacket)
{
    wol_test::FakeTransport fake;
    fake.interfaces[0] = 0xCB00711EU;
    fake.interfaces[1] = 0xCB00711EU;
    fake.interface_count = 2U;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    std::uint8_t expected_packet[MOONLIGHT_WOL_PACKET_BYTES] = {};
    ASSERT_EQ(moonlight_wol_build_packet(mac, expected_packet), 1);

    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    ASSERT_EQ(moonlight_wol_send_with_operations(mac, "192.0.2.10", MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              1);
    EXPECT_FALSE(fake.resolver_called);
    EXPECT_TRUE(fake.enumerate_called);
    EXPECT_EQ(fake.broadcast_calls, 1);
    EXPECT_EQ(fake.close_calls, 1);
    ASSERT_EQ(result.attempted_datagrams, 21U);
    EXPECT_EQ(result.successful_datagrams, 21U);
    EXPECT_EQ(result.failed_datagrams, 0U);
    EXPECT_EQ(result.dns_failed, 0);
    EXPECT_EQ(result.interface_enumeration_failed, 0);
    EXPECT_EQ(result.socket_failed, 0);
    EXPECT_EQ(result.broadcast_option_failed, 0);
    EXPECT_EQ(result.close_failed, 0);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_NONE);
    ASSERT_EQ(fake.sent.size(), 21U);

    const std::uint32_t expected_addresses[] = {0xFFFFFFFFU, 0xC000020AU, 0xCB00711EU};
    const std::uint16_t expected_ports[] = {9U, 47009U, 47998U, 47999U, 48000U, 48002U, 48010U};
    for (std::size_t address_index = 0; address_index < 3U; ++address_index)
    {
        for (std::size_t port_index = 0; port_index < 7U; ++port_index)
        {
            const std::size_t index = address_index * 7U + port_index;
            EXPECT_EQ(fake.sent[index].address, expected_addresses[address_index]);
            EXPECT_EQ(fake.sent[index].port, expected_ports[port_index]);
            EXPECT_EQ(
                std::memcmp(fake.sent[index].packet, expected_packet, MOONLIGHT_WOL_PACKET_BYTES),
                0);
        }
    }
}

TEST(WakeOnLan, SendsHostnameTargetViaResolver)
{
    wol_test::FakeTransport fake;
    fake.resolved[0] = 0xC6336414U;
    fake.resolved_count = 1U;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    ASSERT_EQ(moonlight_wol_send_with_operations(
                  mac, "media.example", MOONLIGHT_WOL_DEFAULT_HTTP_PORT, &ops, &fake, &result),
              1);
    EXPECT_TRUE(fake.resolver_called);
    EXPECT_EQ(fake.requested_host, "media.example");
    EXPECT_EQ(result.attempted_datagrams, 14U);
    EXPECT_EQ(result.successful_datagrams, 14U);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_NONE);
    EXPECT_EQ(fake.close_calls, 1);
}

TEST(WakeOnLan, DnsFailureStillSendsLimitedBroadcast)
{
    wol_test::FakeTransport fake;
    fake.resolve_success = false;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    ASSERT_EQ(moonlight_wol_send_with_operations(mac, "unresolvable.example",
                                                 MOONLIGHT_WOL_DEFAULT_HTTP_PORT, &ops, &fake,
                                                 &result),
              1);
    EXPECT_EQ(result.attempted_datagrams, 7U);
    EXPECT_EQ(result.successful_datagrams, 7U);
    EXPECT_EQ(result.dns_failed, 1);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_PARTIAL);
    EXPECT_EQ(fake.close_calls, 1);
    ASSERT_EQ(fake.sent.size(), 7U);
    const std::uint16_t expected_ports[] = {9U, 47009U, 47998U, 47999U, 48000U, 48002U, 48010U};
    for (std::size_t index = 0; index < fake.sent.size(); ++index)
    {
        EXPECT_EQ(fake.sent[index].address, 0xFFFFFFFFU);
        EXPECT_EQ(fake.sent[index].port, expected_ports[index]);
    }
}

TEST(WakeOnLan, SenderSocketFailureClosesNothing)
{
    wol_test::FakeTransport fake;
    fake.socket_success = false;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(mac, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              0);
    EXPECT_TRUE(fake.open_called);
    EXPECT_EQ(fake.close_calls, 0);
    EXPECT_TRUE(fake.sent.empty());
    EXPECT_EQ(result.attempted_datagrams, 0U);
    EXPECT_EQ(result.socket_failed, 1);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_SOCKET);
}

TEST(WakeOnLan, SenderBroadcastOptionFailureClosesSocket)
{
    wol_test::FakeTransport fake;
    fake.broadcast_success = false;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(mac, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              0);
    EXPECT_EQ(fake.close_calls, 1);
    EXPECT_TRUE(fake.sent.empty());
    EXPECT_EQ(result.attempted_datagrams, 0U);
    EXPECT_EQ(result.broadcast_option_failed, 1);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_BROADCAST_OPTION);
}

TEST(WakeOnLan, SenderPartialSuccessKeepsDiagnostics)
{
    wol_test::FakeTransport fake;
    fake.fail_from = 5U;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(mac, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              1);
    EXPECT_EQ(result.attempted_datagrams, 7U);
    EXPECT_EQ(result.successful_datagrams, 5U);
    EXPECT_EQ(result.failed_datagrams, 2U);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_PARTIAL);
    EXPECT_EQ(fake.close_calls, 1);
}

TEST(WakeOnLan, SenderAllSendFailureIsFailure)
{
    wol_test::FakeTransport fake;
    fake.fail_from = 0U;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(mac, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              0);
    EXPECT_EQ(result.attempted_datagrams, 7U);
    EXPECT_EQ(result.successful_datagrams, 0U);
    EXPECT_EQ(result.failed_datagrams, 7U);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_ALL_DATAGRAMS_FAILED);
    EXPECT_EQ(fake.close_calls, 1);
}

TEST(WakeOnLan, SenderShortSendIsNotSuccess)
{
    wol_test::FakeTransport fake;
    fake.short_from = 0U;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(mac, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              0);
    EXPECT_EQ(result.attempted_datagrams, 7U);
    EXPECT_EQ(result.successful_datagrams, 0U);
    EXPECT_EQ(result.failed_datagrams, 7U);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_ALL_DATAGRAMS_FAILED);
    EXPECT_EQ(fake.close_calls, 1);
}

TEST(WakeOnLan, SenderRejectsInvalidMacBeforeSocket)
{
    wol_test::FakeTransport fake;
    const std::uint8_t invalid[] = {0x01, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(invalid, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              0);
    EXPECT_FALSE(fake.open_called);
    EXPECT_EQ(fake.close_calls, 0);
    EXPECT_EQ(result.attempted_datagrams, 0U);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_INVALID_MAC);
}

TEST(WakeOnLan, SenderCloseFailureIsPartialDiagnostic)
{
    wol_test::FakeTransport fake;
    fake.close_success = false;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(mac, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              1);
    EXPECT_EQ(result.successful_datagrams, 7U);
    EXPECT_EQ(result.close_failed, 1);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_PARTIAL);
    EXPECT_EQ(fake.close_calls, 1);
}

TEST(WakeOnLan, SenderInterfaceFailureKeepsBroadcast)
{
    wol_test::FakeTransport fake;
    fake.enumerate_success = false;
    const std::uint8_t mac[] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const auto ops = wol_test::operations();
    moonlight_wol_send_result result{};
    EXPECT_EQ(moonlight_wol_send_with_operations(mac, nullptr, MOONLIGHT_WOL_DEFAULT_HTTP_PORT,
                                                 &ops, &fake, &result),
              1);
    EXPECT_EQ(result.attempted_datagrams, 7U);
    EXPECT_EQ(result.successful_datagrams, 7U);
    EXPECT_EQ(result.interface_enumeration_failed, 1);
    EXPECT_EQ(result.error, MOONLIGHT_WOL_SEND_ERROR_PARTIAL);
}

TEST(HostSessionExit, OnlyExplicitDisconnectHonorsQuitPreference)
{
    using moonlight::HostSessionExit;
    using moonlight::should_quit_host;
    EXPECT_FALSE(should_quit_host(true, HostSessionExit::Interrupted, false, false));
    EXPECT_FALSE(should_quit_host(true, HostSessionExit::Interrupted, true, false));
    EXPECT_FALSE(should_quit_host(true, HostSessionExit::PlayerDisconnect, false, false));
    EXPECT_TRUE(should_quit_host(true, HostSessionExit::PlayerDisconnect, true, false));
    EXPECT_TRUE(should_quit_host(true, HostSessionExit::Interrupted, false, true));
    EXPECT_FALSE(should_quit_host(false, HostSessionExit::Interrupted, true, true));
}

TEST(SpeakerVolume, PreferenceAcceptsOnlyItsOwnValidRecord)
{
    const unsigned char half[] = {'P', 'L', 'D', 1, 50};
    const unsigned char loud[] = {'P', 'L', 'D', 1, 200};
    const unsigned char too_loud[] = {'P', 'L', 'D', 1, 201};
    const unsigned char other[] = {'P', 'L', 'S', 1, 50};
    EXPECT_EQ(prosperolight::speaker_volume_decode(half, sizeof(half)), 50u);
    EXPECT_EQ(prosperolight::speaker_volume_decode(loud, sizeof(loud)), 200u);
    EXPECT_EQ(prosperolight::speaker_volume_decode(too_loud, sizeof(too_loud)), 100u);
    EXPECT_EQ(prosperolight::speaker_volume_decode(other, sizeof(other)), 100u);
    EXPECT_EQ(prosperolight::speaker_volume_decode(half, 4), 100u);
}

TEST(BatteryToPc, PreferenceIsOnUnlessItsOwnRecordTurnsItOff)
{
    const unsigned char off[] = {'P', 'L', 'B', 1, 0};
    const unsigned char on[] = {'P', 'L', 'B', 1, 1};
    const unsigned char other[] = {'P', 'L', 'D', 1, 0};
    EXPECT_FALSE(prosperolight::battery_to_pc_decode(off, sizeof(off)));
    EXPECT_TRUE(prosperolight::battery_to_pc_decode(on, sizeof(on)));
    EXPECT_TRUE(prosperolight::battery_to_pc_decode(other, sizeof(other)));
    EXPECT_TRUE(prosperolight::battery_to_pc_decode(off, 4));
    EXPECT_TRUE(prosperolight::battery_to_pc_decode(nullptr, 0));
}

TEST(Microphone, PreferenceIsOffUntilItsOwnValidRecordTurnsItOn)
{
    const unsigned char on[] = {'P', 'L', 'M', 1, 1, 150};
    const unsigned char off[] = {'P', 'L', 'M', 1, 0, 40};
    const unsigned char too_loud[] = {'P', 'L', 'M', 1, 1, 201};
    const unsigned char bad_flag[] = {'P', 'L', 'M', 1, 2, 100};
    const unsigned char other[] = {'P', 'L', 'D', 1, 1, 100};
    auto p = prosperolight::mic_preferences_decode(on, sizeof(on));
    EXPECT_TRUE(p.enabled);
    EXPECT_EQ(p.volume, 150u);
    p = prosperolight::mic_preferences_decode(off, sizeof(off));
    EXPECT_FALSE(p.enabled);
    EXPECT_EQ(p.volume, 40u);
    for (const auto *record : {too_loud, bad_flag, other})
    {
        p = prosperolight::mic_preferences_decode(record, 6);
        EXPECT_FALSE(p.enabled);
        EXPECT_EQ(p.volume, prosperolight::mic::VolumeDefault);
    }
    p = prosperolight::mic_preferences_decode(on, 5);
    EXPECT_FALSE(p.enabled);
    p = prosperolight::mic_preferences_decode(nullptr, 0);
    EXPECT_FALSE(p.enabled);
}

TEST(Microphone, GainIsLinearBelowTheKneeAndNeverClips)
{
    using prosperolight::mic::Gain;
    EXPECT_EQ(Gain(1000, 100), 1000);
    EXPECT_EQ(Gain(-32768, 100), -32768);
    EXPECT_EQ(Gain(1000, 0), 0);
    EXPECT_EQ(Gain(1000, 50), 500);
    EXPECT_EQ(Gain(-1000, 200), -2000);
    EXPECT_EQ(Gain(12000, 200), 24000);
    // Loud input at 200% bends toward full scale instead of wrapping or clipping.
    int previous = 0;
    for (int sample = 12000; sample <= 32767; sample += 250)
    {
        const int out = Gain(static_cast<int16_t>(sample), 200);
        EXPECT_GE(out, previous);
        EXPECT_LT(out, 32767);
        EXPECT_GT(-Gain(static_cast<int16_t>(-sample), 200), out - 2);
        previous = out;
    }
    EXPECT_GT(Gain(-32768, 200), -32767);
    EXPECT_EQ(Gain(1000, 500), Gain(1000, prosperolight::mic::VolumeMax));
}

TEST(Microphone, FramerTurnsCaptureBlocksIntoTwentyMillisecondFrames)
{
    using namespace prosperolight::mic;
    static_assert(FrameSamples * 1000 / CaptureRate == 20);
    static_assert(WireSamples == FrameSamples * 48000 / CaptureRate);
    Framer framer;
    std::vector<int16_t> block(CaptureBlock);
    std::vector<std::vector<int16_t>> frames;
    int16_t next = 0;
    for (int b = 0; b < 5; ++b)
    {
        for (auto &sample : block)
            sample = next++;
        framer.Push(block.data(), CaptureBlock, 100, [&](const int16_t *frame)
                    { frames.emplace_back(frame, frame + FrameSamples); });
    }
    // 5 blocks of 256 are 1280 samples: exactly 4 frames of 320, in order.
    ASSERT_EQ(frames.size(), 4u);
    EXPECT_EQ(framer.count, 0u);
    for (size_t f = 0; f < frames.size(); ++f)
        for (unsigned i = 0; i < FrameSamples; ++i)
            ASSERT_EQ(frames[f][i], static_cast<int16_t>(f * FrameSamples + i));
    EXPECT_EQ(framer.peak, 1279u);

    framer.Reset();
    frames.clear();
    std::fill(block.begin(), block.end(), int16_t(1000));
    framer.Push(block.data(), CaptureBlock, 50,
                [&](const int16_t *frame) { frames.emplace_back(frame, frame + FrameSamples); });
    EXPECT_TRUE(frames.empty());
    EXPECT_EQ(framer.count, CaptureBlock);
    framer.Push(block.data(), CaptureBlock, 50,
                [&](const int16_t *frame) { frames.emplace_back(frame, frame + FrameSamples); });
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0][0], 500);
    EXPECT_EQ(framer.peak, 500u);
}

TEST(Microphone, WirePacketsMatchVibepollo)
{
    const uint8_t opus[] = {0xF8, 0xFF, 0xFE};
    uint8_t packet[ML_CONTROLLER_MIC_MAX_PACKET_SIZE];
    const size_t size = MlMicBuildPacket(packet, sizeof(packet), 0, 0x01020304u,
                                         prosperolight::mic::WireSamples, opus, sizeof(opus));
    const uint8_t expected[] = {1, 1, 0, 0, 4, 3, 2, 1, 0xC0, 0x03, 3, 0, 0xF8, 0xFF, 0xFE};
    ASSERT_EQ(size, sizeof(expected));
    EXPECT_EQ(std::memcmp(packet, expected, size), 0);
    ML_CONTROLLER_MIC_PACKET parsed{};
    ASSERT_TRUE(MlMicParsePacket(packet, size, &parsed));
    EXPECT_EQ(parsed.sequence, 0x01020304u);
    EXPECT_EQ(parsed.sampleCount, 960u);
    EXPECT_EQ(MlMicBuildPacket(packet, sizeof(packet), 16, 0, 960, opus, 3), 0u);
    EXPECT_EQ(MlMicBuildPacket(packet, sizeof(packet), 0, 0, 2881, opus, 3), 0u);
    EXPECT_EQ(MlMicBuildPacket(packet, sizeof(packet), 0, 0, 960, opus, 513), 0u);
    EXPECT_EQ(MlMicBuildPacket(packet, 14, 0, 0, 960, opus, 3), 0u);

    uint8_t status[ML_DUALSENSE_AUDIO_STATUS_SIZE];
    ASSERT_TRUE(MlDualSenseAudioStatusBuild(status, sizeof(status), 1, ML_DS_AUDIO_MIC_MUTED));
    const uint8_t muted[] = {0, 0, 0, 8, 0x0A, 0, 0, 0x55, 1, 4, 0, 0};
    EXPECT_EQ(std::memcmp(status, muted, sizeof(muted)), 0);
    EXPECT_FALSE(MlDualSenseAudioStatusBuild(status, sizeof(status), 1, 0x08));
}

namespace
{
std::string battery_reply(const char *status, const std::string &body)
{
    return std::string("HTTP/1.1 ") + status +
           "\r\nContent-Type: application/json\r\nCache-Control: no-store\r\n"
           "Content-Length: " +
           std::to_string(body.size()) + "\r\n\r\n" + body;
}
} // namespace

TEST(BatteryReport, MapsTheHelperStatesToMoonlight)
{
    using namespace prosperolight::battery;
    EXPECT_EQ(FromService(0, 65), (Report{StateDischarging, 65}));
    EXPECT_EQ(FromService(1, 40), (Report{StateCharging, 40}));
    EXPECT_EQ(FromService(2, 100), (Report{StateFull, 100}));
    EXPECT_EQ(FromService(1, 140), (Report{StateCharging, 100}));
    EXPECT_EQ(FromService(3, 50), Report{});
    EXPECT_EQ(FromService(255, 50), (Report{StateUnknown, PercentageUnknown}));
    EXPECT_EQ(DevicePath(0x001b0300), "/api/v1/devices/001b0300");
}

TEST(BatteryReport, ReadsTheHelperDeviceReply)
{
    using namespace prosperolight::battery;
    const auto reading = ParseDeviceReply(battery_reply(
        "200 OK",
        R"({"ok":true,"device":{"id":"001b0300","connected":true,"cable_connected":false,)"
        R"("power_source":"battery","battery":{"level":65,"state":"discharging",)"
        R"("state_code":0},"touchpad":{"x_range":1920}}})"));
    EXPECT_EQ(reading.answer, Answer::Reading);
    EXPECT_EQ(reading.report, (Report{StateDischarging, 65}));

    const auto charging = ParseDeviceReply(battery_reply(
        "200 OK",
        R"({ "ok" : true, "device" : { "battery" : { "state_code" : 1, "level" : 80 } } })"));
    EXPECT_EQ(charging.answer, Answer::Reading);
    EXPECT_EQ(charging.report, (Report{StateCharging, 80}));

    const auto none = ParseDeviceReply(
        battery_reply("200 OK", R"({"ok":true,"device":{"id":"00070100","battery":null}})"));
    EXPECT_EQ(none.answer, Answer::NoBattery);
    EXPECT_EQ(none.report, Report{});

    const auto stale = ParseDeviceReply(battery_reply(
        "404 Not Found", R"({"ok":false,"error":"no_such_device","message":"no device"})"));
    EXPECT_EQ(stale.answer, Answer::Stale);

    EXPECT_EQ(
        ParseDeviceReply(battery_reply("502 Bad Gateway", R"({"ok":false,"error":"hid_error"})"))
            .answer,
        Answer::Invalid);
    EXPECT_EQ(
        ParseDeviceReply(battery_reply("404 Not Found", R"({"ok":false,"error":"x"})")).answer,
        Answer::Invalid);
    EXPECT_EQ(
        ParseDeviceReply(battery_reply("200 OK", R"({"ok":true,"device":{"battery":{"level":5}}})"))
            .answer,
        Answer::Invalid);
    EXPECT_EQ(ParseDeviceReply("HTTP/1.1 200 OK\r\nContent-Type: application/json").answer,
              Answer::Invalid);
    EXPECT_EQ(ParseDeviceReply("").answer, Answer::Invalid);
    EXPECT_EQ(ParseDeviceReply("garbage that is long enough").answer, Answer::Invalid);
}

namespace
{
void expect_rgb(const float *rgb, float r, float g, float b)
{
    EXPECT_NEAR(rgb[0], r, 1e-4f);
    EXPECT_NEAR(rgb[1], g, 1e-4f);
    EXPECT_NEAR(rgb[2], b, 1e-4f);
}

moonlight_stream_options_t BitrateOptions(unsigned codec, unsigned resolution, unsigned fps,
                                          unsigned mbps)
{
    moonlight_stream_options_t options{};
    options.video_codec = codec;
    options.stream_resolution = resolution;
    options.stream_fps = fps;
    options.bitrate_kbps = mbps * 1000u;
    return options;
}

// Ten minutes that used the whole setting without trouble; a test then spoils it.
moonlight_stream_tally_t CleanTally(unsigned mbps)
{
    moonlight_stream_tally_t tally{};
    tally.seconds = 600;
    tally.frames = 600u * 60u;
    tally.sustained_kbps = mbps * 800u;
    return tally;
}

TEST(BitrateSuggestion, LossSuggestsLessAndNamesTheNetwork)
{
    const auto options =
        BitrateOptions(MOONLIGHT_VIDEO_CODEC_HEVC, MOONLIGHT_STREAM_RESOLUTION_1440P, 60, 100);
    auto tally = CleanTally(100);
    tally.lossy_seconds = 90;
    tally.lost_frames = 90;
    // Decoding suffers from lost frames too: the network is the cause to name.
    tally.slow_decode_seconds = 90;
    const auto suggestion = moonlight::suggest_bitrate(tally, options);
    EXPECT_EQ(suggestion.reason, moonlight::BitrateReason::Network);
    EXPECT_EQ(suggestion.codec, MOONLIGHT_VIDEO_CODEC_HEVC);
    EXPECT_EQ(suggestion.current_mbps, 100u);
    EXPECT_EQ(suggestion.suggested_mbps, 70u);
}

TEST(BitrateSuggestion, SlowDecodingSuggestsAKnownSmoothBitrate)
{
    auto tally = CleanTally(200);
    tally.slow_decode_seconds = 120;
    const auto suggestion = moonlight::suggest_bitrate(
        tally,
        BitrateOptions(MOONLIGHT_VIDEO_CODEC_HEVC, MOONLIGHT_STREAM_RESOLUTION_2160P, 120, 200));
    EXPECT_EQ(suggestion.reason, moonlight::BitrateReason::Decoder);
    EXPECT_EQ(suggestion.suggested_mbps, 80u);
}

TEST(BitrateSuggestion, ShortIdleAndUnclearStreamsSuggestNothing)
{
    const auto options =
        BitrateOptions(MOONLIGHT_VIDEO_CODEC_HEVC, MOONLIGHT_STREAM_RESOLUTION_2160P, 60, 80);
    auto brief = CleanTally(80);
    brief.seconds = 59;
    brief.lossy_seconds = 30;
    EXPECT_EQ(moonlight::suggest_bitrate(brief, options).reason,
              moonlight::BitrateReason::TooShort);
    EXPECT_EQ(moonlight::suggest_bitrate({}, options).suggested_mbps, 0u);

    auto idle = CleanTally(10);
    idle.lossy_seconds = 100;
    EXPECT_EQ(moonlight::suggest_bitrate(idle, options).reason, moonlight::BitrateReason::TooIdle);
    EXPECT_EQ(moonlight::suggest_bitrate(idle, options).suggested_mbps, 0u);

    auto unclear = CleanTally(80);
    unclear.lossy_seconds = 30;
    EXPECT_EQ(moonlight::suggest_bitrate(unclear, options).reason,
              moonlight::BitrateReason::Unclear);
    EXPECT_EQ(moonlight::suggest_bitrate(unclear, options).suggested_mbps, 0u);

    const auto below = moonlight::suggest_bitrate(CleanTally(40), options);
    EXPECT_EQ(below.reason, moonlight::BitrateReason::BelowSetting);
    EXPECT_EQ(below.suggested_mbps, 0u);
}

TEST(BitrateSuggestion, SingleSliceFramesExplainSlowDecoding)
{
    // The stream of issue #49: 4K60 from a Vulkan encoder, given up after 75 seconds.
    auto tally = CleanTally(50);
    tally.seconds = 25;
    tally.slow_decode_seconds = 20;
    tally.slices = 1;
    EXPECT_TRUE(moonlight::slowed_by_single_slice(tally));
    // Too short for a suggestion, but there is still something to say.
    moonlight::BitrateOffer offer;
    offer.suggestion = moonlight::suggest_bitrate(
        tally,
        BitrateOptions(MOONLIGHT_VIDEO_CODEC_HEVC, MOONLIGHT_STREAM_RESOLUTION_2160P, 60, 50));
    EXPECT_FALSE(offer.pending());
    offer.single_slice = true;
    EXPECT_TRUE(offer.pending());

    auto other = tally;
    other.slices = 8; // the decoder can work in parallel: the bitrate is the cause
    EXPECT_FALSE(moonlight::slowed_by_single_slice(other));
    other.slices = 0; // PyroWave, or no frame was decoded
    EXPECT_FALSE(moonlight::slowed_by_single_slice(other));
    other = tally;
    other.slow_decode_seconds = 2; // one slice is fine while decoding keeps up
    EXPECT_FALSE(moonlight::slowed_by_single_slice(other));
    other = tally;
    other.seconds = other.slow_decode_seconds = 9;
    EXPECT_FALSE(moonlight::slowed_by_single_slice(other));
}

TEST(BitrateSuggestion, AChangedBitrateSuggestsNothing)
{
    auto tally = CleanTally(100);
    tally.lossy_seconds = 90;
    tally.bitrate_changed = 1;
    const auto suggestion = moonlight::suggest_bitrate(
        tally,
        BitrateOptions(MOONLIGHT_VIDEO_CODEC_HEVC, MOONLIGHT_STREAM_RESOLUTION_1440P, 60, 100));
    EXPECT_EQ(suggestion.reason, moonlight::BitrateReason::Changed);
    EXPECT_STREQ(moonlight::bitrate_reason_name(suggestion.reason), "changed");
    EXPECT_EQ(suggestion.suggested_mbps, 0u);
}

moonlight::live_bitrate::Control LiveBitrate(unsigned mbps,
                                             unsigned codec = MOONLIGHT_VIDEO_CODEC_HEVC)
{
    moonlight::live_bitrate::Control control;
    control.start(mbps * 1000u, codec);
    control.support = moonlight::live_bitrate::Support::Offered;
    return control;
}

TEST(LiveBitrate, SendsOneValueOnceItSettles)
{
    using namespace moonlight::live_bitrate;
    Control control = LiveBitrate(20);
    EXPECT_EQ(control.take(0), 0u);
    for (uint64_t now = 0; now < 6; ++now)
        EXPECT_EQ(control.adjust(1, now * 70000u), Notice::None);
    EXPECT_EQ(control.shown, 80u);
    EXPECT_EQ(control.applied, 20u);
    EXPECT_EQ(control.take(350000u + kSettleUs - 1u), 0u);
    EXPECT_EQ(control.take(350000u + kSettleUs), 80u);
    // One request at a time.
    EXPECT_EQ(control.take(10 * kSettleUs), 0u);
    control.finish(Reply::Applied, 80000);
    EXPECT_EQ(control.applied, 80u);
    EXPECT_TRUE(control.changed);
    EXPECT_FALSE(control.busy());
    EXPECT_EQ(control.take(20 * kSettleUs), 0u);
    // Back to the value in use: nothing to send.
    control.adjust(1, 0);
    control.adjust(-1, 0);
    EXPECT_FALSE(control.busy());
}

TEST(LiveBitrate, APressDuringARequestIsSentAfterIt)
{
    using namespace moonlight::live_bitrate;
    Control control = LiveBitrate(50);
    control.adjust(1, 0);
    EXPECT_EQ(control.take(kSettleUs), 60u);
    control.adjust(1, kSettleUs);
    control.finish(Reply::Applied, 60000);
    EXPECT_EQ(control.shown, 70u);
    EXPECT_EQ(control.take(2 * kSettleUs), 70u);
    control.finish(Reply::Applied, 70000);
    EXPECT_EQ(control.applied, 70u);
}

TEST(LiveBitrate, ShowsWhatThePcAppliedAndStaysUnderItsLimit)
{
    using namespace moonlight::live_bitrate;
    Control control = LiveBitrate(40);
    control.adjust(1, 0);
    EXPECT_EQ(control.take(kSettleUs), 50u);
    control.finish(Reply::Applied, 45500);
    EXPECT_EQ(control.shown, 45u);
    EXPECT_EQ(control.pc_limit, 45u);
    EXPECT_EQ(control.adjust(1, 0), Notice::PcLimit);
    EXPECT_FALSE(control.busy());
    EXPECT_EQ(control.adjust(-1, 0), Notice::None);
    EXPECT_EQ(control.shown, 40u);
    control.adjust(1, 0);
    EXPECT_EQ(control.shown, 45u);
}

TEST(LiveBitrate, StaysWithinTheCodecsRange)
{
    using namespace moonlight::live_bitrate;
    Control control = LiveBitrate(290);
    control.adjust(1, 0);
    EXPECT_EQ(control.shown, 300u);
    EXPECT_EQ(control.adjust(1, 0), Notice::None);
    EXPECT_EQ(control.shown, 300u);
    control = LiveBitrate(20);
    control.adjust(-1, 0);
    control.adjust(-1, 0);
    EXPECT_EQ(control.shown, 10u);
    control = LiveBitrate(490, MOONLIGHT_VIDEO_CODEC_PYROWAVE);
    control.adjust(1, 0);
    EXPECT_EQ(control.adjust(1, 0), Notice::RuntimeLimit);
    EXPECT_EQ(control.shown, 500u);
}

TEST(LiveBitrate, LeavingTheRangeOver500MbpsNeedsASecondPress)
{
    using namespace moonlight::live_bitrate;
    Control control = LiveBitrate(800, MOONLIGHT_VIDEO_CODEC_PYROWAVE);
    EXPECT_EQ(control.adjust(1, 0), Notice::RuntimeLimit);
    EXPECT_EQ(control.adjust(-1, 0), Notice::ConfirmLower);
    // Holding the D-pad does not confirm.
    EXPECT_EQ(control.adjust(-1, 0, true), Notice::ConfirmLower);
    EXPECT_EQ(control.shown, 800u);
    EXPECT_FALSE(control.busy());
    EXPECT_EQ(control.adjust(-1, 0), Notice::None);
    EXPECT_EQ(control.shown, 500u);
    // Not sent yet: one press up takes it back.
    EXPECT_EQ(control.adjust(1, 0), Notice::None);
    EXPECT_EQ(control.shown, 800u);
    EXPECT_FALSE(control.busy());
    control.adjust(-1, 0);
    control.adjust(-1, 0);
    EXPECT_EQ(control.take(kSettleUs), 500u);
    control.finish(Reply::Applied, 500000);
    EXPECT_EQ(control.adjust(1, 0), Notice::RuntimeLimit);
    EXPECT_EQ(control.shown, 500u);
}

TEST(LiveBitrate, ARefusalKeepsTheOldBitrate)
{
    using namespace moonlight::live_bitrate;
    for (const Reply reply : {Reply::Refused, Reply::NoStream, Reply::DoesNotFit, Reply::NoAnswer})
    {
        Control control = LiveBitrate(50);
        control.adjust(1, 0);
        control.request_save(0);
        EXPECT_EQ(control.take(0), 60u);
        control.finish(reply, 0);
        EXPECT_EQ(control.shown, 50u);
        EXPECT_EQ(control.applied, 50u);
        EXPECT_EQ(control.take(kSettleUs), 0u);
        EXPECT_EQ(control.take_save(), 0u);
        EXPECT_EQ(control.support, reply == Reply::Refused ? Support::Refused : Support::Offered);
        // Only a lost answer leaves it open whether the PC changed anything.
        EXPECT_EQ(control.changed, reply == Reply::NoAnswer);
    }
}

TEST(LiveBitrate, NothingChangesOnAPcWithoutSupport)
{
    using namespace moonlight::live_bitrate;
    for (const Support support :
         {Support::Asking, Support::NotOffered, Support::Refused, Support::NoAnswer})
    {
        Control control = LiveBitrate(50);
        control.support = support;
        EXPECT_EQ(control.adjust(1, 0), Notice::NotReady);
        EXPECT_EQ(control.shown, 50u);
        control.request_save(0);
        EXPECT_EQ(control.take_save(), 0u);
        EXPECT_EQ(control.take(kSettleUs), 0u);
    }
}

TEST(LiveBitrate, SavesOnlyWhatThePcApplied)
{
    using namespace moonlight::live_bitrate;
    Control control = LiveBitrate(50);
    control.request_save(0);
    EXPECT_EQ(control.take_save(), 50u);
    EXPECT_EQ(control.take_save(), 0u);
    // Asking to save sends a pending value at once, and saves the PC's answer.
    control.adjust(1, 1000);
    control.request_save(2000);
    EXPECT_EQ(control.take_save(), 0u);
    EXPECT_EQ(control.take(2000), 60u);
    EXPECT_EQ(control.take_save(), 0u);
    control.finish(Reply::Applied, 55000);
    EXPECT_EQ(control.take_save(), 55u);
}

TEST(LiveBitrate, AutomaticBitrateLeavesThePlayersValueAlone)
{
    using namespace moonlight::live_bitrate;
    Control control = LiveBitrate(80);
    control.hold(60, 5);
    EXPECT_FALSE(control.busy()); // nothing of the player's is on its way
    EXPECT_EQ(control.take(5), 60u);
    EXPECT_FALSE(control.busy());
    control.finish(Reply::Applied, 60000);
    EXPECT_EQ(control.shown, 80u);
    EXPECT_EQ(control.applied, 60u);
    EXPECT_TRUE(control.changed);
    EXPECT_EQ(control.take(10 * kSettleUs), 0u);
    // Saving keeps the player's value.
    control.request_save(0);
    EXPECT_EQ(control.take_save(), 80u);
    // A new limit above the held value changes nothing now; one below it does.
    control.adjust(-1, 0);
    EXPECT_EQ(control.shown, 70u);
    EXPECT_EQ(control.take(kSettleUs), 0u);
    control.adjust(-1, 0);
    control.adjust(-1, 0);
    EXPECT_EQ(control.take(kSettleUs), 50u);
    control.finish(Reply::Applied, 50000);
    EXPECT_EQ(control.applied, 50u);
    // Turned off: back to the player's value.
    control.hold(30, 0);
    EXPECT_EQ(control.take(0), 30u);
    control.finish(Reply::Applied, 30000);
    control.release(0);
    EXPECT_TRUE(control.busy());
    EXPECT_EQ(control.take(0), 50u);
}

TEST(LiveBitrate, AFailedAutomaticChangeKeepsBothValues)
{
    using namespace moonlight::live_bitrate;
    for (const Reply reply : {Reply::Refused, Reply::NoStream, Reply::DoesNotFit, Reply::NoAnswer})
    {
        Control control = LiveBitrate(80);
        control.hold(40, 0);
        EXPECT_EQ(control.take(0), 40u);
        control.finish(Reply::Applied, 40000);
        // Up to the player's value, and refused.
        control.hold(80, 0);
        EXPECT_EQ(control.take(0), 80u);
        control.finish(reply, 0);
        EXPECT_EQ(control.shown, 80u);
        EXPECT_EQ(control.applied, 40u);
        EXPECT_EQ(control.take(10 * kSettleUs), 0u);
        EXPECT_EQ(control.support, reply == Reply::Refused ? Support::Refused : Support::Offered);
    }
}

TEST(LiveBitrate, TurningAutomaticOffDuringARequestReturnsToThePlayersValue)
{
    using namespace moonlight::live_bitrate;
    for (const unsigned asked : {30u, 80u})
    {
        Control control = LiveBitrate(80);
        control.hold(40, 0);
        control.take(0);
        control.finish(Reply::Applied, 40000);
        control.hold(asked, 0);
        EXPECT_EQ(control.take(0), asked);
        control.release(0);
        control.finish(Reply::NoAnswer, 0);
        EXPECT_EQ(control.held, 0u);
        EXPECT_EQ(control.take(0), 80u);
        control.finish(Reply::Applied, 80000);
        EXPECT_EQ(control.applied, 80u);
        EXPECT_FALSE(control.busy());
    }
}

TEST(LiveBitrate, AutomaticBitrateKeepsThePcsLimits)
{
    using namespace moonlight::live_bitrate;
    // A PC that rounds has not shown a limit.
    Control rounds = LiveBitrate(80);
    rounds.hold(60, 0);
    rounds.take(0);
    rounds.finish(Reply::Applied, 59000);
    EXPECT_EQ(rounds.shown, 80u);
    EXPECT_EQ(rounds.pc_limit, 0u);
    // Under 500 Mbps there is no way back, so the player's value follows.
    Control control = LiveBitrate(800, MOONLIGHT_VIDEO_CODEC_PYROWAVE);
    control.hold(600, 0);
    EXPECT_EQ(control.take(0), 600u);
    control.finish(Reply::Applied, 500000);
    EXPECT_EQ(control.shown, 500u);
    EXPECT_EQ(control.applied, 500u);
    EXPECT_EQ(control.held, 0u);
    // The PC's own limit is found while raising.
    control = LiveBitrate(80);
    control.hold(30, 0);
    control.take(0);
    control.finish(Reply::Applied, 30000);
    control.hold(60, 0);
    control.take(0);
    control.finish(Reply::Applied, 45000);
    EXPECT_EQ(control.applied, 45u);
    EXPECT_EQ(control.chosen(), 45u);
}

// A stream of `chosen` Mbps over a link that carries `capacity` of it, second by second.
struct AutoBitrateRun
{
    unsigned chosen = 80, current = 80, demand = 1000;
    unsigned changes = 0, lossy = 0, highest = 0, lowest = 1000;
    moonlight::auto_bitrate::Automatic automatic{};

    void run(unsigned seconds, unsigned capacity, unsigned random_loss_every = 0)
    {
        for (unsigned second = 0; second < seconds; ++second)
        {
            const unsigned sent = std::min(current, demand);
            moonlight::auto_bitrate::Second now{60, 0, false, std::min(sent, capacity) * 800u};
            if (sent > capacity)
                now.lost = 60u * (sent - capacity) / sent + 1u;
            else if (random_loss_every && second % random_loss_every == 0)
                now.lost = 1;
            now.frames -= std::min<uint64_t>(now.lost, 60u);
            lossy += now.lost ? 1u : 0u;
            const unsigned next = automatic.decide(now, current, chosen);
            EXPECT_LE(next, chosen);
            changes += next != current ? 1u : 0u;
            current = next;
            highest = std::max(highest, current);
            lowest = std::min(lowest, current);
        }
    }
    void forget()
    {
        changes = lossy = highest = 0;
        lowest = 1000;
    }
};

TEST(AutoBitrate, SettlesUnderALimitedLinkWithoutSwinging)
{
    for (const unsigned capacity : {8u, 15u, 25u, 45u, 70u})
    {
        AutoBitrateRun link;
        link.run(60, capacity);
        EXPECT_LE(link.current, capacity);
        link.forget();
        // Half an hour later: a few short tests of a higher bitrate, each undone.
        link.run(1800, capacity);
        EXPECT_GE(link.current * 10u, capacity * 6u) << capacity;
        EXPECT_LE(link.changes, 30u) << capacity;
        EXPECT_LE(link.lossy * 100u, 1800u * 3u) << capacity;
    }
}

TEST(AutoBitrate, ReturnsToTheChosenBitrateAndNeverAboveIt)
{
    AutoBitrateRun link;
    link.run(40, 20);
    EXPECT_LE(link.current, 20u);
    link.forget();
    link.run(1200, 1000);
    EXPECT_EQ(link.current, 80u);
    EXPECT_EQ(link.highest, 80u);
    EXPECT_EQ(link.lossy, 0u);
    // One step at a time.
    EXPECT_GE(link.changes, 6u);
    EXPECT_EQ(link.automatic.reason, moonlight::auto_bitrate::Reason::Clean);
}

TEST(AutoBitrate, IgnoresStrayLossAndQuietStreams)
{
    // One lost frame now and then is no reason, and neither is a lossy link that hardly
    // carries anything.
    AutoBitrateRun stray;
    stray.run(600, 1000, 12);
    EXPECT_EQ(stray.changes, 0u);
    AutoBitrateRun quiet;
    quiet.demand = 5;
    quiet.run(600, 1000, 2);
    EXPECT_EQ(quiet.changes, 0u);
    // A lowered bitrate is not raised on the strength of a quiet scene.
    AutoBitrateRun menu;
    menu.current = 40;
    menu.demand = 5;
    menu.run(600, 1000);
    EXPECT_EQ(menu.changes, 0u);
}

TEST(AutoBitrate, LowersForASlowDecoderAndRetriesAfterAFailure)
{
    using moonlight::auto_bitrate::Automatic;
    using moonlight::auto_bitrate::Reason;
    Automatic automatic;
    const moonlight::auto_bitrate::Second slow{120, 0, true, 80000};
    EXPECT_EQ(automatic.decide(slow, 100, 100), 100u);
    EXPECT_EQ(automatic.decide(slow, 100, 100), 100u);
    EXPECT_EQ(automatic.decide(slow, 100, 100), 75u);
    EXPECT_EQ(automatic.reason, Reason::Decoder);
    automatic.failed();
    unsigned seconds = 0;
    while (automatic.decide(slow, 100, 100) == 100u)
        ASSERT_LT(++seconds, 30u);
    EXPECT_EQ(seconds, Automatic::kRetrySeconds + Automatic::kSlowSeconds - 1u);
    // It stops at the minimum, and leaves a lower choice alone.
    unsigned current = 100;
    for (int second = 0; second < 200; ++second)
        current = automatic.decide({10, 50, true, 100}, current, 100);
    EXPECT_EQ(current, Automatic::kMinimumMbps);
    Automatic low;
    for (int second = 0; second < 50; ++second)
        EXPECT_EQ(low.decide({10, 50, true, 100}, 3, 3), 3u);
}

TEST(AutoBitrate, LowersAtOnceWhenTheDecoderQueueWasDiscarded)
{
    using namespace moonlight::auto_bitrate;
    moonlight::StreamTally tally;
    Feed from;
    Reader reader;
    Second second;
    Automatic automatic;
    unsigned lowered_at = 0;
    for (uint64_t now = 1; now <= 12 && !lowered_at; ++now)
    {
        if (now == 10)
            from.overloads.fetch_add(1);
        tally.update(now * 1000000u, {now * 9000000u, now * 60u, 0, 0}, 1000, 16666);
        from.publish(tally);
        if (reader.next(from, second) && automatic.decide(second, 80, 80) < 80)
            lowered_at = static_cast<unsigned>(now);
    }
    EXPECT_EQ(lowered_at, 10u);
    EXPECT_EQ(automatic.reason, Reason::Decoder);
}

TEST(AutoBitrate, ReadsEachSecondOnceAndShowsTheLastReason)
{
    using namespace moonlight::auto_bitrate;
    moonlight::StreamTally tally;
    Feed from;
    Reader reader;
    Second second;
    uint64_t bytes = 0, frames = 0, lost = 0;
    unsigned read = 0;
    for (uint64_t now = 1; now <= 10; ++now)
    {
        bytes += 1000000;
        frames += 60;
        lost += now == 9 ? 3 : 0;
        tally.update(now * 1000000u, {bytes, frames, lost, 0}, now == 10 ? 20000 : 1000, 16666);
        from.publish(tally);
        if (!reader.next(from, second))
            continue;
        ++read;
        EXPECT_EQ(second.frames, 60u);
        EXPECT_EQ(second.lost, now == 9 ? 3u : 0u);
        EXPECT_EQ(second.slow, now == 10);
        EXPECT_EQ(second.kbps, 8000u);
        EXPECT_FALSE(reader.next(from, second));
    }
    EXPECT_EQ(read, tally.tally.seconds);
    EXPECT_GT(read, 3u);

    char line[64];
    format_status(line, sizeof(line), {60, 80, Reason::Network});
    EXPECT_STREQ(line, "60 of 80 Mbps | lowered: frames lost");
    format_status(line, sizeof(line), {80, 80, Reason::None});
    EXPECT_STREQ(line, "80 of 80 Mbps");
    format_status(line, sizeof(line), {});
    EXPECT_STREQ(line, "");
    publish({1000, 1000, Reason::Decoder});
    EXPECT_EQ(status().current, 1000u);
    EXPECT_EQ(status().chosen, 1000u);
    EXPECT_EQ(status().reason, Reason::Decoder);
    expect_hud_draws({}, 1);
    publish({});
}

TEST(BitrateSuggestion, HeadroomStaysWithinTheKnownLimits)
{
    const auto suggest = [](unsigned codec, unsigned resolution, unsigned fps, unsigned mbps)
    {
        return moonlight::suggest_bitrate(CleanTally(mbps),
                                          BitrateOptions(codec, resolution, fps, mbps));
    };
    constexpr unsigned k4K = MOONLIGHT_STREAM_RESOLUTION_2160P;
    auto suggestion = suggest(MOONLIGHT_VIDEO_CODEC_HEVC, k4K, 60, 40);
    EXPECT_EQ(suggestion.reason, moonlight::BitrateReason::Headroom);
    EXPECT_EQ(suggestion.suggested_mbps, 50u);
    EXPECT_EQ(suggest(MOONLIGHT_VIDEO_CODEC_HEVC, k4K, 120, 70).suggested_mbps, 80u);
    suggestion = suggest(MOONLIGHT_VIDEO_CODEC_HEVC, k4K, 120, 80);
    EXPECT_EQ(suggestion.reason, moonlight::BitrateReason::AtLimit);
    EXPECT_EQ(suggestion.suggested_mbps, 0u);
    // H.264 at 4K above 60 FPS can drop frames at any bitrate.
    EXPECT_EQ(suggest(MOONLIGHT_VIDEO_CODEC_H264, k4K, 120, 20).suggested_mbps, 0u);
    EXPECT_EQ(suggest(MOONLIGHT_VIDEO_CODEC_PYROWAVE, k4K, 120, 450).suggested_mbps, 500u);
}

TEST(BitrateSuggestion, APresetIsNeverRaised)
{
    const auto options =
        BitrateOptions(MOONLIGHT_VIDEO_CODEC_PYROWAVE, MOONLIGHT_STREAM_RESOLUTION_2160P, 120, 400);
    EXPECT_EQ(moonlight::suggest_bitrate(CleanTally(400), options).suggested_mbps, 500u);
    const auto kept = moonlight::suggest_bitrate(CleanTally(400), options, true);
    EXPECT_EQ(kept.reason, moonlight::BitrateReason::AtLimit);
    EXPECT_EQ(kept.suggested_mbps, 0u);
    // A network that cannot carry it is still a reason to go lower.
    auto lossy = CleanTally(400);
    lossy.lossy_seconds = 100;
    EXPECT_EQ(moonlight::suggest_bitrate(lossy, options, true).suggested_mbps, 300u);
}

TEST(BitratePreset, ValuesOfThePerformanceGuide)
{
    using namespace moonlight::bitrate_preset;
    struct Row
    {
        unsigned resolution, fps, hdr, low, balanced, best;
    };
    constexpr unsigned k1080 = MOONLIGHT_STREAM_RESOLUTION_1080P,
                       k1440 = MOONLIGHT_STREAM_RESOLUTION_1440P,
                       k4K = MOONLIGHT_STREAM_RESOLUTION_2160P;
    constexpr Row kRows[] = {{k1080, 60, 0, 70, 100, 200},   {k1080, 60, 1, 80, 120, 240},
                             {k1080, 120, 0, 130, 200, 400}, {k1080, 120, 1, 160, 240, 480},
                             {k1440, 60, 0, 100, 140, 290},  {k1440, 60, 1, 120, 170, 350},
                             {k1440, 120, 0, 190, 290, 580}, {k1440, 120, 1, 230, 350, 690},
                             {k4K, 60, 0, 170, 250, 500},    {k4K, 60, 1, 200, 300, 600},
                             {k4K, 120, 0, 330, 500, 800},   {k4K, 120, 1, 400, 600, 800}};
    for (const Row &row : kRows)
    {
        auto options = BitrateOptions(MOONLIGHT_VIDEO_CODEC_PYROWAVE, row.resolution, row.fps, 20);
        options.hdr_enabled = row.hdr;
        EXPECT_EQ(mbps(LowLatency, options), row.low) << row.resolution << ' ' << row.fps;
        EXPECT_EQ(mbps(Balanced, options), row.balanced) << row.resolution << ' ' << row.fps;
        EXPECT_EQ(mbps(BestQuality, options), row.best) << row.resolution << ' ' << row.fps;
    }
}

TEST(BitratePreset, OnlyPyroWaveAndWithinTheSlider)
{
    using namespace moonlight::bitrate_preset;
    for (unsigned resolution = 0; resolution <= MOONLIGHT_STREAM_RESOLUTION_720P; ++resolution)
        for (unsigned fps = MOONLIGHT_STREAM_FPS_MIN; fps <= MOONLIGHT_STREAM_FPS_MAX; ++fps)
            for (unsigned hdr = 0; hdr < 3; ++hdr)
                for (unsigned chroma = 0; chroma < 2; ++chroma)
                {
                    auto options =
                        BitrateOptions(MOONLIGHT_VIDEO_CODEC_PYROWAVE, resolution, fps, 20);
                    options.hdr_enabled = hdr;
                    options.chroma_sampling = chroma;
                    const unsigned low = mbps(LowLatency, options);
                    const unsigned balanced = mbps(Balanced, options);
                    const unsigned best = mbps(BestQuality, options);
                    EXPECT_TRUE(low >= 10 && low < balanced && balanced < best && best <= 800);
                    EXPECT_EQ(low % 10 + balanced % 10 + best % 10, 0u);
                    EXPECT_EQ(mbps(Custom, options), 0u);
                    EXPECT_EQ(mbps(Count, options), 0u);
                    options.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
                    EXPECT_EQ(mbps(BestQuality, options), 0u);
                }
    // The figures of issue #251.
    EXPECT_NEAR(wire_ms(800, 120), 5.5, 0.05);
    EXPECT_NEAR(wire_ms(400, 120), 2.8, 0.05);
    EXPECT_EQ(wire_ms(400, 0), 0.0);
}

TEST(BitrateSuggestion, HdrInH264CountsAsHevc)
{
    EXPECT_EQ(moonlight::streamed_codec(MOONLIGHT_VIDEO_CODEC_H264, true),
              MOONLIGHT_VIDEO_CODEC_HEVC);
    EXPECT_EQ(moonlight::streamed_codec(MOONLIGHT_VIDEO_CODEC_H264, false),
              MOONLIGHT_VIDEO_CODEC_H264);
    EXPECT_EQ(moonlight::streamed_codec(MOONLIGHT_VIDEO_CODEC_PYROWAVE, true),
              MOONLIGHT_VIDEO_CODEC_PYROWAVE);
}

TEST(BitrateSuggestion, TallyCountsTroubledSecondsAfterTheWarmup)
{
    moonlight::StreamTally tally;
    moonlight::StreamTally::Totals totals;
    // 60 frames of 12,500 bytes a second: 6,000 kbps, then 12,000 for ten seconds.
    for (unsigned second = 0; second <= 35; ++second)
    {
        for (unsigned frame = 0; frame < 60; ++frame)
        {
            const uint64_t now = 1000000u + second * 1000000u + frame * 16667u;
            const bool slow = second == 2 || second == 20;
            tally.update(now, totals, slow ? 20000 : 4000, 16667);
            totals.bytes += second >= 20 && second < 30 ? 25000 : 12500;
            ++totals.frames;
        }
        // One loss inside the warm-up, two after it.
        totals.lost += second == 1 || second == 12 || second == 14 ? 1 : 0;
    }
    EXPECT_NEAR(tally.tally.seconds, 31u, 1u);
    EXPECT_EQ(tally.tally.lossy_seconds, 2u);
    EXPECT_EQ(tally.tally.lost_frames, 2u);
    EXPECT_GE(tally.tally.slow_decode_seconds, 1u);
    EXPECT_LE(tally.tally.slow_decode_seconds, 2u);
    EXPECT_NEAR(tally.tally.sustained_kbps, 12000u, 700u);
}

} // namespace

TEST(HdrToneMapping, CurveKeepsMidtonesAndEndsAtTheTvPeak)
{
    namespace hdr = prosperolight::hdr;
    EXPECT_NEAR(hdr::pq_from_nits(100.0f), 0.5081f, 1e-4f);
    EXPECT_NEAR(hdr::pq_from_nits(1000.0f), 0.7518f, 1e-4f);
    EXPECT_NEAR(hdr::pq_from_nits(10000.0f), 1.0f, 1e-5f);
    for (const unsigned source : {1000u, 1499u, 4000u, 10000u})
        for (const unsigned target : {400u, 637u, 981u})
        {
            const auto c = hdr::curve(source, target);
            ASSERT_TRUE(c.active());
            const float peak = hdr::pq_from_nits(float(source)),
                        tv = hdr::pq_from_nits(float(target));
            EXPECT_NEAR(hdr::apply(c, peak), tv, 1e-5f);
            // Content above the host display's peak stops at the TV's peak as well.
            EXPECT_NEAR(hdr::apply(c, 1.0f), tv, 1e-5f);
            EXPECT_FLOAT_EQ(hdr::apply(c, c.knee * 0.5f), c.knee * 0.5f);
            // No step or kink at the knee, and brighter never becomes darker.
            const float near = 0.03f * c.third;
            EXPECT_NEAR(hdr::apply(c, c.knee + near), c.knee + near, 0.02f * near + 1e-6f);
            float last = -1.0f;
            for (int i = 0; i <= 1023; ++i)
            {
                const float x = float(i) / 1023.0f, y = hdr::apply(c, x);
                EXPECT_GE(y, last - 1e-6f);
                EXPECT_LE(y, x + 1e-6f);
                last = y;
            }
        }
}

TEST(HdrToneMapping, DoesNothingUnlessTheHostPeakIsAboveTheTvPeak)
{
    namespace hdr = prosperolight::hdr;
    for (const auto &c : {hdr::curve(600, 981), hdr::curve(981, 981), hdr::curve(0, 981),
                          hdr::curve(1000, 0), hdr::Curve{}})
    {
        EXPECT_FALSE(c.active());
        for (int i = 0; i <= 1023; ++i)
            EXPECT_EQ(hdr::apply(c, float(i) / 1023.0f), float(i) / 1023.0f);
    }
}

TEST(HdrToneMapping, TargetComesFromTheOverrideOrTheConsole)
{
    namespace hdr = prosperolight::hdr;
    const float defaults[3] = {637.3f, 981.1f, 0.125f};
    const auto display = hdr::checked_luminance(defaults);
    EXPECT_FLOAT_EQ(display.peak, 981.1f);
    EXPECT_FLOAT_EQ(display.full_screen, 637.3f);
    EXPECT_FLOAT_EQ(display.black, 0.125f);
    EXPECT_EQ(hdr::target_peak({false, 700}, display), 0u);
    EXPECT_EQ(hdr::target_peak({true, 0}, display), 981u);
    EXPECT_EQ(hdr::target_peak({true, 700}, display), 700u);
    EXPECT_EQ(hdr::target_peak({true, 0}, {}), 0u);
    const float bad[][3] = {
        {0, 0, 0}, {600, 20000, 0}, {-1, 800, 0}, {600, 800, 90}, {NAN, 800, 0}};
    for (const auto &values : bad)
        EXPECT_FALSE(hdr::checked_luminance(values).known());
}

TEST(HdrToneMapping, PreferenceRoundTripsAndRejectsOtherRecords)
{
    namespace hdr = prosperolight::hdr;
    unsigned char bytes[8];
    for (const hdr::Settings &settings : {hdr::Settings{}, hdr::Settings{true, 0},
                                          hdr::Settings{true, 4000}, hdr::Settings{false, 700}})
    {
        hdr::encode(settings, bytes);
        EXPECT_EQ(hdr::decode(bytes, sizeof(bytes)), settings);
    }
    EXPECT_EQ(hdr::decode(bytes, 7), hdr::Settings{});
    bytes[5] = 1;
    bytes[6] = 0;
    EXPECT_EQ(hdr::decode(bytes, sizeof(bytes)), hdr::Settings{});
    hdr::encode({true, 9000}, bytes);
    EXPECT_EQ(hdr::decode(bytes, sizeof(bytes)), (hdr::Settings{true, 4000}));
    bytes[3] = 2;
    EXPECT_EQ(hdr::decode(bytes, sizeof(bytes)), hdr::Settings{});
}

TEST(Calibration, NeutralSettingsLeaveEveryColourAlone)
{
    namespace calibration = prosperolight::calibration;
    const auto t = calibration::transform({});
    EXPECT_TRUE(calibration::neutral({}));
    for (const float level : {0.0f, 0.0625f, 0.5f, 1.0f})
    {
        float rgb[3] = {level, level * 0.5f, 1.0f - level};
        calibration::apply(t, rgb);
        expect_rgb(rgb, level, level * 0.5f, 1.0f - level);
    }
    float columns[12] = {1, 1, 1, 0, 1.8556f, -0.1873f, 0, 0, 0, -0.4681f, 1.5748f, 0};
    const float original[12] = {1, 1, 1, 0, 1.8556f, -0.1873f, 0, 0, 0, -0.4681f, 1.5748f, 0};
    static const int kBgr[3] = {2, 1, 0};
    calibration::apply_matrix(t, columns, kBgr);
    for (int i = 0; i < 12; ++i)
        EXPECT_FLOAT_EQ(columns[i], original[i]);
    EXPECT_FLOAT_EQ(calibration::luma_offset(t, 16.0f / 255.0f, 255.0f / 219.0f), 16.0f / 255.0f);
}

TEST(Calibration, BrightnessContrastSaturationAndTemperature)
{
    namespace calibration = prosperolight::calibration;
    // Brightness lifts black and white alike; contrast pivots on mid grey.
    float black[3] = {0, 0, 0}, grey[3] = {0.5f, 0.5f, 0.5f};
    calibration::apply(calibration::transform({25, 0, 0, 0}), black);
    expect_rgb(black, 0.1f, 0.1f, 0.1f);
    calibration::apply(calibration::transform({0, 40, 0, 0}), grey);
    expect_rgb(grey, 0.5f, 0.5f, 0.5f);
    float dark[3] = {0.25f, 0.25f, 0.25f};
    calibration::apply(calibration::transform({0, 40, 0, 0}), dark);
    expect_rgb(dark, 0.15f, 0.15f, 0.15f);
    // -100 saturation is the colour's Rec.709 luma.
    float red[3] = {1, 0, 0};
    calibration::apply(calibration::transform({0, 0, -100, 0}), red);
    expect_rgb(red, 0.2126f, 0.2126f, 0.2126f);
    // Warmer lowers blue most; cooler lowers red most; white never exceeds 1.
    float warm[3] = {1, 1, 1}, cool[3] = {1, 1, 1};
    calibration::apply(calibration::transform({0, 0, 0, 50}), warm);
    expect_rgb(warm, 1.0f, 0.95f, 0.85f);
    calibration::apply(calibration::transform({0, 0, 0, -50}), cool);
    expect_rgb(cool, 0.85f, 0.95f, 1.0f);
}

TEST(Calibration, MatrixAndLumaOffsetMatchThePreview)
{
    namespace calibration = prosperolight::calibration;
    const calibration::Settings settings{-10, 20, 30, 15};
    const auto t = calibration::transform(settings);
    // A limited-range Rec.709 conversion with the calibration folded in, as the native
    // presenter does it: Y' = (Y - offset) * scale, then the R, G, B matrix.
    const float offset = 16.0f / 255.0f, scale = 255.0f / 219.0f, chroma = 255.0f / 224.0f;
    float columns[12] = {1, 1, 1, 0, 0, -0.187324f, 1.8556f, 0, 1.5748f, -0.468124f, 0, 0};
    static const int kRgb[3] = {0, 1, 2};
    calibration::apply_matrix(t, columns, kRgb);
    const float shifted = calibration::luma_offset(t, offset, scale);
    for (const float code : {16.0f, 60.0f, 128.0f, 200.0f, 235.0f})
    {
        const float y = code / 255.0f, cb = 100.0f / 255.0f, cr = 170.0f / 255.0f;
        const float yp = (y - shifted) * scale;
        const float cbp = (cb - 128.0f / 255.0f) * chroma, crp = (cr - 128.0f / 255.0f) * chroma;
        float shader[3];
        for (int lane = 0; lane < 3; ++lane)
            shader[lane] = std::clamp(
                columns[lane] * yp + columns[4 + lane] * cbp + columns[8 + lane] * crp, 0.0f, 1.0f);
        // The same colour through the uncalibrated conversion, then the preview transform.
        const float y0 = (y - offset) * scale;
        float rgb[3] = {y0 + 1.5748f * crp, y0 - 0.187324f * cbp - 0.468124f * crp,
                        y0 + 1.8556f * cbp};
        calibration::apply(t, rgb);
        expect_rgb(shader, rgb[0], rgb[1], rgb[2]);
    }
}

TEST(Calibration, PreferenceRoundTripsAndRejectsOutOfRangeRecords)
{
    namespace calibration = prosperolight::calibration;
    unsigned char bytes[8];
    const calibration::Settings settings{-50, 50, -100, 7};
    calibration::encode(settings, bytes);
    EXPECT_EQ(calibration::decode(bytes, sizeof(bytes)), settings);
    // Encoding clamps; decoding refuses what encoding never writes.
    calibration::encode({99, -99, 120, -60}, bytes);
    EXPECT_EQ(calibration::decode(bytes, sizeof(bytes)),
              (calibration::Settings{50, -50, 100, -50}));
    bytes[4] = 60;
    EXPECT_EQ(calibration::decode(bytes, sizeof(bytes)), calibration::Settings{});
    EXPECT_EQ(calibration::decode(bytes, 7), calibration::Settings{});
    bytes[2] = 'X';
    EXPECT_EQ(calibration::decode(bytes, sizeof(bytes)), calibration::Settings{});
}

namespace
{
namespace reconnect = moonlight::reconnect;
using reconnect::End;

// A stream that was playing when the connection ended with this error.
reconnect::Facts dropped(int error)
{
    reconnect::Facts f;
    f.host_reached = f.had_picture = f.terminated = true;
    f.error = error;
    return f;
}
} // namespace

TEST(Reconnect, OnlyALostNetworkCountsAsADrop)
{
    for (const int error : {-1, 9, 60, 65, ML_ERROR_NO_VIDEO_FRAME})
        EXPECT_EQ(reconnect::classify(dropped(error)), End::Lost) << error;
    EXPECT_EQ(reconnect::classify(dropped(ML_ERROR_GRACEFUL_TERMINATION)), End::Finished);
    for (const int error : {ML_ERROR_PROTECTED_CONTENT, ML_ERROR_FRAME_CONVERSION,
                            ML_ERROR_UNEXPECTED_EARLY_TERMINATION, int(0x800e9999u)})
        EXPECT_EQ(reconnect::classify(dropped(error)), End::HostError) << error;
}

TEST(Reconnect, WhatThePlayerOrTheConsoleDidIsNotADrop)
{
    auto f = dropped(-1);
    f.player_stopped = true; // disconnect, quit, idle timer or a command's disconnect
    EXPECT_EQ(reconnect::classify(f), End::Player);
    f = dropped(-1);
    f.local_failure = true;
    EXPECT_EQ(reconnect::classify(f), End::Local);
    f = dropped(-1);
    f.command_ran = true; // sleep, for example
    EXPECT_EQ(reconnect::classify(f), End::HostError);
    f = dropped(-1);
    f.had_picture = false;
    EXPECT_EQ(reconnect::classify(f), End::NeverStarted);
}

TEST(Reconnect, AResumeIsTriedAgainUnlessThatCannotHelp)
{
    reconnect::Facts f;
    f.resuming = true;
    EXPECT_EQ(reconnect::classify(f), End::Local); // the decoder or display did not open
    f.host_reached = true;
    EXPECT_EQ(reconnect::classify(f), End::ResumeFailed);
    f.terminated = true;
    f.error = ML_ERROR_UNEXPECTED_EARLY_TERMINATION; // the PC was still ending the old session
    EXPECT_EQ(reconnect::classify(f), End::ResumeFailed);
    f.error = ML_ERROR_PROTECTED_CONTENT;
    EXPECT_EQ(reconnect::classify(f), End::HostError);
    f = {};
    f.resuming = f.host_reached = f.game_closed = true;
    EXPECT_EQ(reconnect::classify(f), End::GameClosed);
    f.game_closed = false;
    f.refused = true;
    EXPECT_EQ(reconnect::classify(f), End::HostError);
    f.player_stopped = true;
    EXPECT_EQ(reconnect::classify(f), End::Player);
    // Once it plays again, another drop is a drop.
    f = dropped(-1);
    f.resuming = true;
    EXPECT_EQ(reconnect::classify(f), End::Lost);
}

TEST(Reconnect, ADropIsWorkedOnForAMinuteAndRepeatedDropsStop)
{
    constexpr auto second = reconnect::kSecondUs;
    reconnect::Tracker tracker;
    EXPECT_FALSE(tracker.next(End::ResumeFailed, true, second)); // nothing dropped yet
    for (const End end : {End::Finished, End::Player, End::GameClosed, End::HostError, End::Local,
                          End::NeverStarted})
        EXPECT_FALSE(tracker.next(end, true, second));
    EXPECT_FALSE(tracker.next(End::Lost, false, second)); // turned off for this PC

    EXPECT_TRUE(tracker.next(End::Lost, true, 100 * second));
    EXPECT_EQ(tracker.deadline_us(), 160 * second);
    EXPECT_TRUE(tracker.next(End::ResumeFailed, true, 159 * second));
    EXPECT_FALSE(tracker.next(End::ResumeFailed, true, 160 * second));
    // Three drops in five minutes are resumed, the fourth is not, until the first is old.
    EXPECT_TRUE(tracker.next(End::Lost, true, 170 * second));
    EXPECT_TRUE(tracker.next(End::Lost, true, 200 * second));
    EXPECT_FALSE(tracker.next(End::Lost, true, 399 * second));
    EXPECT_TRUE(tracker.next(End::Lost, true, 400 * second));
    EXPECT_FALSE(tracker.next(End::Lost, true, 401 * second));

    EXPECT_FLOAT_EQ(reconnect::remaining(0, reconnect::kWindowUs), 1.0f);
    EXPECT_FLOAT_EQ(reconnect::remaining(45 * second, 60 * second), 0.25f);
    EXPECT_FLOAT_EQ(reconnect::remaining(61 * second, 60 * second), 0.0f);
}

TEST(Reconnect, CircleGivesUpOnlyWhenPressedAnewAndHeld)
{
    reconnect::HoldToCancel hold;
    // Held in the game when the picture stopped.
    EXPECT_FALSE(hold.update(true, 1));
    EXPECT_FALSE(hold.update(true, 5000000));
    EXPECT_FALSE(hold.update(false, 5100000));
    // Tapping never adds up.
    for (std::uint64_t at = 6000000; at < 9000000; at += 200000)
    {
        EXPECT_FALSE(hold.update(true, at));
        EXPECT_FALSE(hold.update(false, at + 100000));
    }
    EXPECT_FALSE(hold.update(true, 10000000));
    EXPECT_FALSE(hold.update(true, 10000000 + reconnect::kCancelHoldUs - 1));
    EXPECT_TRUE(hold.update(true, 10000000 + reconnect::kCancelHoldUs));
}

TEST(ConnectingScreen, OnlyTheRowsThatChangeAreKeptForReconnecting)
{
    constexpr std::size_t row = static_cast<std::size_t>(connecting::kWidth) * 4u;
    std::vector<std::uint8_t> from(row * 10), to(from);
    EXPECT_EQ(connecting::changed_rows(from, to).bytes, 0u);
    to[row * 3 + 17] = 1;
    to[row * 6 + 5] = 1;
    const connecting::Range changed = connecting::changed_rows(from, to);
    EXPECT_EQ(changed.offset, row * 3);
    EXPECT_EQ(changed.bytes, row * 4);
    std::memcpy(from.data() + changed.offset, to.data() + changed.offset, changed.bytes);
    EXPECT_EQ(from, to);
    to.pop_back();
    EXPECT_EQ(connecting::changed_rows(from, to).bytes, 0u);
}

namespace network_test = moonlight::network_test;

TEST(NetworkTest, PacketsAreExpectedWhenThePcSendsThem)
{
    // Vibepollo's sending loop (src/pyrowave_udp_probe.h), as the reference.
    for (const unsigned kbps : {10000u, 150000u, 500000u, 950000u})
        for (const unsigned fps : {0u, 60u, 119u, 120u})
        {
            network_test::Shape shape;
            shape.kbps = kbps;
            shape.fps = fps;
            shape.pace_kbps = std::max(800000u, kbps);
            const uint64_t expected = uint64_t(kbps) * 2000u / (8u * (1392u + 134u));
            ASSERT_EQ(shape.packets(), expected);
            uint32_t seq = 0;
            const auto send_until = [&](uint64_t end, uint64_t at)
            {
                for (; seq < end; ++seq)
                    ASSERT_EQ(shape.sent_us(seq), at) << kbps << " " << fps << " " << seq;
            };
            if (!fps)
                for (unsigned tick = 0; tick < 2000; ++tick)
                    send_until(expected * (tick + 1u) / 2000u, tick * 1000u);
            const uint64_t frames = fps * 2u;
            const uint64_t group = shape.pace_kbps / 8u / (1440u + 8u + 20u + 38u);
            for (uint64_t frame = 0; frame < frames; ++frame)
            {
                const uint64_t end = expected * (frame + 1u) / frames;
                for (uint64_t quantum = 0; seq < end; ++quantum)
                    send_until(std::min(end, seq + group),
                               2000000u * frame / frames + quantum * 1000u);
            }
            EXPECT_EQ(seq, expected);
        }
}

TEST(NetworkTest, LossAndGrowingDelayFailAProbe)
{
    using network_test::Verdict;
    network_test::Shape shape;
    shape.kbps = 200000;
    std::vector<uint32_t> clean(shape.packets());
    for (uint32_t i = 0; i < clean.size(); ++i)
        clean[i] = static_cast<uint32_t>(shape.sent_us(i)) + 70000u + i % 7u * 100u;
    const auto verdict = [&](const std::vector<uint32_t> &arrivals, double elapsed = 2001.0)
    { return judge(shape, network_test::score(shape, arrivals), shape.packets(), elapsed); };
    // How far apart the two clocks are does not matter.
    EXPECT_EQ(verdict(clean), Verdict::Pass);
    EXPECT_NEAR(network_test::score(shape, clean).late_ms, 0.6, 0.01);

    // A few packets lost together: under 0.1% of all, over 1% of their 100 ms.
    auto gap = clean;
    std::fill_n(gap.begin() + 5000, 25, network_test::kMissing);
    EXPECT_LT(network_test::score(shape, gap).loss_percent, 0.1);
    EXPECT_EQ(verdict(gap), Verdict::Doubtful);
    // The last packets count too, although nothing comes after them.
    auto tail = clean;
    std::fill_n(tail.end() - 2000, 2000, network_test::kMissing);
    EXPECT_EQ(verdict(tail), Verdict::Fail);
    // A queue that grows while nothing is lost yet.
    auto queue = clean;
    for (uint32_t i = 0; i < queue.size(); ++i)
        queue[i] += i;
    EXPECT_EQ(verdict(queue), Verdict::Fail);
    // The PC could not send it in time, or not all of it.
    EXPECT_EQ(verdict(clean, 2100.0), Verdict::Doubtful);
    EXPECT_NE(judge(shape, network_test::score(shape, clean), shape.packets() - 1u, 2000.0),
              Verdict::Pass);
    const std::vector<uint32_t> none(shape.packets(), network_test::kMissing);
    EXPECT_EQ(verdict(none), Verdict::Fail);
}

TEST(NetworkTest, TheSearchEndsNearTheLimitOfTheNetwork)
{
    using network_test::Verdict;
    unsigned probes = 0;
    // spread and bursts: the most the network carries of each.
    const auto search = [&](unsigned start, unsigned spread, unsigned bursts, unsigned link)
    {
        network_test::Search search(start, network_test::highest_mbps(link));
        for (probes = 0; search.mbps(); ++probes)
        {
            EXPECT_EQ(search.mbps() % 10u, 0u);
            EXPECT_LE(search.mbps(), network_test::highest_mbps(link));
            search.report(search.mbps() <= (search.bursts() ? bursts : spread) ? Verdict::Pass
                                                                               : Verdict::Fail);
        }
        EXPECT_LE(probes, network_test::Search::kProbes);
        return search.result();
    };
    EXPECT_EQ(network_test::highest_mbps(0), 950u);
    EXPECT_EQ(network_test::highest_mbps(2500), 950u);
    EXPECT_EQ(network_test::highest_mbps(100), 90u);
    // A clear network: straight to the top, from any setting.
    for (const unsigned start : {1u, 20u, 150u, 500u, 1000u})
    {
        EXPECT_EQ(search(start, 1000, 1000, 1000), 900u) << start;
        EXPECT_LE(probes, 9u);
    }
    // A limited one: at or under its limit and never far below, whatever the start.
    for (unsigned limit = 30; limit <= 900; limit += 10)
        for (const unsigned start : {20u, 150u, 500u, 1000u})
        {
            const unsigned found = search(start, limit, limit, 0);
            EXPECT_LE(found, limit) << start;
            EXPECT_GE(found + std::max(20u, limit / 5u), limit) << start;
        }
    // Bursts can fail where evenly spread packets pass: the bitrate goes down for them.
    const unsigned found = search(150, 900, 400, 0);
    EXPECT_GE(found, 300u);
    EXPECT_LE(found, 400u);
    EXPECT_EQ(search(500, 0, 0, 0), 0u);
    EXPECT_EQ(search(500, 1000, 0, 0), 0u);

    // One disturbance is asked about again and does not lower the result.
    network_test::Search disturbed(150, 950);
    for (unsigned i = 0; disturbed.mbps(); ++i)
        disturbed.report(i == 1 ? Verdict::Doubtful : Verdict::Pass);
    EXPECT_EQ(disturbed.result(), 900u);
    // A stream sends a frame at 80% of the slower link, or as fast as its bitrate needs.
    EXPECT_EQ(network_test::pace_kbps(300, 2500), 800000u);
    EXPECT_EQ(network_test::pace_kbps(300, 0), 800000u);
    EXPECT_EQ(network_test::pace_kbps(60, 100), 80000u);
    EXPECT_EQ(network_test::pace_kbps(900, 1000), 900000u);
}

namespace
{
// A TV that refreshes at its own time and shows queued pictures one per refresh, seen only
// through the counters the PS5 gives.
struct SimulatedOutput
{
    double period_us, first_refresh_us;
    std::deque<std::pair<uint64_t, uint64_t>> queued; // picture, submitted at
    uint64_t refreshes{}, shown{UINT64_MAX};
    std::vector<uint64_t> shown_at;

    uint64_t refresh_at(uint64_t index) const
    {
        return uint64_t(first_refresh_us + double(index) * period_us);
    }
    void advance(uint64_t now)
    {
        while (refresh_at(refreshes + 1) <= now)
        {
            const uint64_t at = refresh_at(++refreshes);
            if (queued.empty() || queued.front().second >= at)
                continue;
            shown = queued.front().first;
            queued.pop_front();
            shown_at.push_back(at);
        }
    }
    void read(moonlight::RefreshWait &wait, uint64_t now)
    {
        advance(now);
        wait.observe(shown, refreshes, now, now + 3);
    }
};
} // namespace

TEST(RefreshWait, FindsTheRefreshOfEachPictureFromTheCounters)
{
    for (const unsigned refresh : {5994u, 11988u})
        for (const double drift : {0.9999, 1.0, 1.0001})
        {
            const unsigned fps = refresh > 9000 ? 120 : 60;
            SimulatedOutput output{1e8 / refresh * drift, 1003217.0, {}, 0, UINT64_MAX, {}};
            moonlight::RefreshWait wait;
            ASSERT_TRUE(wait.configure(true, fps, refresh, 1000));
            // The PC is slightly slower, so its pictures move through the whole refresh.
            const auto ready_at = [&](unsigned i)
            { return 1100000 + uint64_t(i * output.period_us * 1.0007) + i * 7919 % 700; };
            uint64_t now = 1100000, total = 0, sum = 0;
            for (unsigned i = 1; i <= 6000; ++i)
            {
                const uint64_t ready = ready_at(i);
                // The worker is idle until the next picture, except for the extra reads.
                for (uint64_t at; (at = wait.next_read(now)) && at < ready; now = at)
                    output.read(wait, at);
                now = ready;
                output.read(wait, now);
                output.queued.push_back({i, now + 100});
                wait.submitted(i, ready, now + 100);
                now += 200;
                output.read(wait, now);
                total = i;
            }
            output.read(wait, now + 100000);
            ASSERT_EQ(output.shown_at.size(), total);
            for (unsigned i = 1; i <= total; ++i)
                sum += output.shown_at[i - 1] - ready_at(i);
            const auto &waits = wait.stats().waits();
            // Only the pictures before the refresh time was found are missing.
            EXPECT_EQ(waits.count + wait.unknown(), total);
            EXPECT_LT(wait.unknown(), 200u) << refresh << " " << drift;
            EXPECT_NEAR(double(waits.total_us) / double(waits.count), double(sum) / double(total),
                        400.0)
                << refresh << " " << drift;
        }
}

TEST(RefreshWait, RestartsWhenTheRefreshRateIsNotTheNominalOne)
{
    moonlight::RefreshWait wait;
    ASSERT_TRUE(wait.configure(true, 60, 5994, 1000));
    SimulatedOutput output{1e6 / 50.0, 1000000.0, {}, 0, UINT64_MAX, {}};
    for (unsigned i = 1; i < 2000; ++i)
    {
        const uint64_t now = 1000000 + i * 16667;
        output.read(wait, now);
        output.queued.push_back({i, now});
        wait.submitted(i, now, now);
    }
    char text[512];
    ASSERT_TRUE(wait.describe(text, sizeof(text), "test", 1));
    EXPECT_EQ(std::string(text).find("clock_restarts=0"), std::string::npos) << text;
    EXPECT_EQ(wait.stats().waits().count, 0u) << text;
}

TEST(RefreshWait, EstimatesWhatMovingTheCaptureWouldSave)
{
    const auto run = [](uint64_t base, uint64_t jitter)
    {
        moonlight::RefreshWaitStats stats;
        stats.configure(moonlight::fixed_refresh_period_ns(5994), 1000);
        for (unsigned i = 0; i < moonlight::RefreshWaitStats::kWindow * 10; ++i)
        {
            const uint64_t wait = (base + (jitter ? i * 7919 % jitter : 0)) % 16683;
            const uint64_t ready = 1000000 + i * 16683ull;
            stats.add(ready, ready + wait);
        }
        EXPECT_EQ(stats.windows(), 10u);
        return stats;
    };
    // Steady pictures 12 ms early need only the margin.
    auto stats = run(12000, 0);
    EXPECT_EQ(stats.window_mean_us(), 12000u);
    EXPECT_EQ(stats.synced_mean_us(), 1000u);
    // Jitter stays, also when it crosses a refresh: the mean is the margin plus about half of it.
    for (const uint64_t base : {9000u, 15500u})
    {
        stats = run(base, 3000);
        EXPECT_NEAR(double(stats.synced_mean_us()), 2500.0, 700.0) << base;
    }
    // Pictures that already arrive just in time, or at any moment, have nothing to gain.
    stats = run(300, 0);
    EXPECT_EQ(stats.synced_mean_us(), stats.window_mean_us());
    stats = run(0, 16683);
    EXPECT_LT(stats.window_mean_us() - stats.synced_mean_us(), 1500u);
}

TEST(RefreshWait, IgnoresPausesAndUnsuitableModes)
{
    moonlight::RefreshWaitStats stats;
    stats.configure(moonlight::fixed_refresh_period_ns(11988), 1000);
    uint64_t ready = 1000000;
    for (unsigned i = 0; i < 200; ++i)
    {
        ready += i % 40 ? 8342 : 500000; // A static desktop between short movements.
        stats.add(ready, ready + 4000);
    }
    EXPECT_EQ(stats.waits().count, 200u);
    EXPECT_EQ(stats.windows(), 0u);

    moonlight::RefreshWait wait;
    EXPECT_TRUE(wait.configure(true, 60, 6000, 1000));
    EXPECT_TRUE(wait.configure(true, 60, 12000, 1000));
    EXPECT_FALSE(wait.configure(true, 90, 11988, 1000));
    EXPECT_FALSE(wait.configure(true, 120, 5994, 1000));
    EXPECT_FALSE(wait.configure(true, 90, 8991, 1000));
    EXPECT_FALSE(wait.configure(true, 0, 5994, 1000));
    EXPECT_FALSE(wait.configure(false, 60, 5994, 1000));
    // Switched off, it asks for no reads and reports nothing.
    char text[512];
    wait.submitted(1, 1000, 1000);
    wait.observe(1, 5, 2000, 2003);
    EXPECT_EQ(wait.next_read(3000), 0u);
    EXPECT_FALSE(wait.describe(text, sizeof(text), "test", 1));
}
