/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MLGPU_NATIVE_AGC_PRESENT_HPP
#define MLGPU_NATIVE_AGC_PRESENT_HPP

#include <stddef.h>
#include <stdint.h>
#include "capture_latency.hpp"
#include "moonlight_performance.hpp"
#include "hdr_output.hpp"

#if PROSPEROLIGHT_UPSCALE
struct UpscaleStats
{
    unsigned filter, sharpness, deband, preview;
    unsigned real_us, midpoint_us, generated_fps_x100;
};
#endif

struct NativeAgcPerformance
{
    moonlight::TimingHistogram prepare, cache_flush, submit, overlay;
    moonlight::TimingHistogram gpu_render; // GPU_TIMESTAMPS builds only
    uint64_t flip_queries{}, flip_sleeps{}, flip_timeouts{};
    uint64_t flip_event_wakeups{}, flip_event_errors{}, vsync_fallbacks{};
    uint64_t gpu_samples_invalid{};
};

// Reset only after the loading owner stops; read after the video worker joins.
void native_agc_reset_performance();
const NativeAgcPerformance &native_agc_performance();

namespace stream_overlay
{
// Written once after launch/resume, before either renderer starts streaming.
struct HostMode
{
    int width, height, fps;
    bool matched;
};
inline HostMode host_mode{};
// "IPv4" or "IPv6", once the connection is made.
inline const char *address_family = "";
} // namespace stream_overlay

typedef struct native_agc_metrics
{
    uint32_t video_codec;
    uint32_t incoming_fps_x100;         // host send rate, including frames lost on the network
    uint32_t decoded_fps_x100;          // decoder outputs
    uint32_t rendering_fps_x100;        // completed flips, filled by the presentation owner
    uint32_t network_drop_percent_x100; ///< Frames lost on the network in the last 60 seconds.
    uint32_t decoder_drop_percent_x100; // last second's share discarded by overflow or refresh
    uint32_t not_displayed;             // decoded but superseded before display
    uint32_t rtt_ms;
    uint32_t rtt_variance_ms;
    uint32_t rtt_valid;
    uint32_t host_min_tenths_ms; // host processing latency over the last second
    uint32_t host_max_tenths_ms;
    uint32_t host_average_tenths_ms;
    uint32_t host_latency_samples; ///< Frames in that second carrying host latency.
    uint32_t decoder_load_permille;
    uint64_t decode_average_us; // last full one-second window
    uint64_t decode_p95_us;
    uint64_t queue_delay_average_us;
    uint64_t queue_delay_max_us;
    uint32_t pending_frames;
    uint32_t slices_requested;
    uint32_t slices_observed;
    uint32_t pipeline_depth;
    uint32_t decoder_cores;
    uint32_t vsync_enabled;
    uint32_t pacing_mode, vrr_api_active;
    uint64_t pacing_reserve_us;
    uint64_t decoder_cpu_mask;
    uint32_t output_refresh_x100;
    uint32_t stream_width, stream_height; // RADV overlay source dimensions
    uint64_t gpu_render_average_us;
    uint64_t lost_packets;                    ///< PyroWave packets lost in the last 60 seconds.
    uint32_t partial_frames, rejected_frames; ///< PyroWave, in the last 60 seconds.
    uint32_t bitrate_kbps;                    ///< Average video payload rate over ten seconds.
    uint32_t peak_bitrate_kbps;               ///< Highest one-second payload rate in that window.
    uint32_t packets_per_second_x100;         ///< RTP data and FEC packets per second, times 100.
    uint64_t fec_recovered_packets;   ///< RTP packets FEC reconstructed in the last 60 seconds.
    uint64_t fec_failed_packets;      ///< RTP packets FEC could not recover in that minute.
    uint64_t invalid_packets;         ///< Malformed video and FEC packets in that minute.
    uint64_t render_average_us;       ///< Average present/render call in the last second.
    uint64_t render_max_us;           ///< Longest present/render call in that second.
    uint64_t present_wait_average_us; ///< Average ready-to-submit wait in the last second.
    uint64_t present_wait_max_us;     ///< Longest ready-to-submit wait in that second.
    uint64_t reassembly_average_us;   ///< Average first-packet-to-enqueue time in the last window.
    uint64_t reassembly_max_us;       ///< Longest such time in that window.
    uint32_t reassembly_samples;      ///< Frames that contributed a valid sample.
    /// Nominal HDMI mode, times 100, when output_refresh_x100 is a measured rate
    /// instead (PyroWave). Zero when output_refresh_x100 is already the mode.
    uint32_t mode_refresh_x100;
    /// VRR timing profile plus one (1 Low Latency, 2 Balanced, 3 Smooth); 0 unknown.
    uint32_t vrr_profile;
    uint32_t vrr_repeat_factor; ///< Scanouts per source picture under active VRR; 0 unknown.
    uint32_t vrr_target_x100;   ///< VRR scheduler target refresh, times 100; 0 unknown.
    uint32_t scanout_fps_x100;  ///< Completed flips per second including repeats; 0 unknown.
    uint64_t flip_errors;       ///< Failed flips in the last 60 seconds (PyroWave).
    uint32_t received_fps_x100; ///< Frames that arrived from the network per second, times 100.
    /// Share of the last window's frames that were never shown, times 100: decoded frames
    /// superseded before display (H.264/HEVC) or arrived frames dropped (PyroWave).
    uint32_t not_displayed_percent_x100;
    prosperolight::hdr::Signal display_signal;
    uint32_t bit_depth;  ///< 8 or 10; 0 unknown.
    uint32_t chroma_444; ///< 1 for 4:4:4 chroma, 0 for 4:2:0.
    /// Capture on the PC to the flip; no samples when the PC or the clocks cannot tell.
    moonlight::CaptureDelay capture;
#if PROSPEROLIGHT_PYROWAVE_PROBE
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    uint32_t post_decode_active;
#if PROSPEROLIGHT_UPSCALE
    UpscaleStats upscale;
#endif
#endif
    char pyrowave_probe[96]; ///< Developer build only, detailed statistics card.
#endif
} native_agc_metrics_t;

// How the video is coded and what the television gets. The first two keep the values of
// the plain HDR flag.
enum VideoSignal : int
{
    kVideoSdr = 0,   // eight-bit Rec.709 video, SDR output
    kVideoHdr10 = 1, // ten-bit BT.2020 PQ video, HDR10 output
    kVideoSdr10 = 2, // ten-bit Rec.709 video, SDR output
};
constexpr bool video_ten_bit(int signal)
{
    return signal != kVideoSdr;
}
constexpr bool video_hdr(int signal)
{
    return signal == kVideoHdr10;
}

int native_agc_present_nv12(const void *source, size_t source_bytes, uint32_t pitch,
                            uint32_t surface_height, uint32_t visible_width,
                            uint32_t visible_height, uint32_t requested_fps,
                            const native_agc_metrics_t *metrics);
int native_agc_present_main10(const void *source, size_t source_bytes, uint32_t pitch,
                              uint32_t surface_height, uint32_t visible_width,
                              uint32_t visible_height, uint32_t requested_fps,
                              const native_agc_metrics_t *metrics, VideoSignal signal);
// A black frame that opens the output in the stream's mode.
int native_agc_present_blank(void *surface, size_t surface_bytes, int signal,
                             uint32_t output_source_width, uint32_t output_source_height,
                             uint32_t requested_fps);
// The connecting screen: a 1920 x 1088 picture, drawn edge to edge whatever
// the picture-size setting is. It returns once the television shows it.
int native_agc_present_still(const void *surface, size_t surface_bytes, int signal,
                             uint32_t output_source_width, uint32_t output_source_height,
                             uint32_t requested_fps);
// Makes bytes the CPU wrote into a picture visible to the GPU.
void native_agc_flush_source(const void *data, size_t bytes);
int native_agc_wait_source_idle(const void *source);
int native_agc_finish_frame(void);
// Query only on the presentation owner thread, or after the stream worker joins.
void native_agc_output_status(uint32_t *width, uint32_t *height, uint32_t *refresh_x100);
// The configured output mode, 11988 or 5994: the VRR ceiling.
uint32_t native_agc_configured_refresh_x100(void);
void native_agc_set_hud_enabled(int enabled);
int native_agc_hud_enabled(void);
void native_agc_set_tv_safe_area(int enabled);
/* Picture calibration (see video_calibration.hpp) for the next presenter; set it before the
   first frame of a stream. All zero is the standard conversion. */
void native_agc_set_calibration(int brightness, int contrast, int saturation, int temperature);
// The calibration last set: brightness, contrast, saturation, temperature (PyroWave reads it).
void native_agc_calibration(int values[4]);
/* 1920x1080, 2560x1440 or 3840x2160 for the next presenter; 0, 0 derives the size from the
   source. Set it before the first frame of a stream. */
void native_agc_set_output_size(uint32_t width, uint32_t height);
// V-Sync off flips at the next hsync (tearing). Applies to the next submission;
// a rejected immediate flip falls back to V-Sync for the rest of the process.
void native_agc_set_vsync(int enabled);
void native_agc_set_vrr(int enabled);
// An unpaced 90 FPS stream leaves the fixed 120 Hz rate, as 01.000.080 did.
void native_agc_set_unpaced_90_fps_unpeg(int enabled);
int native_agc_vsync_active(void);
int native_agc_vrr_active(void);
int native_agc_flip_events_active(void);
int native_agc_present_shutdown(void);
/* The launcher's OpenGL runtime initialises AGC for the process when it draws
   its first frame. Call this once it has: the stream's presenter then uses
   that initialisation and does not ask for a second one. */
void native_agc_note_initialized(void);

prosperolight::hdr::OutputStatus native_videoout_hdr_status(int32_t handle);
uint32_t native_videoout_refresh_x100(int32_t handle);

#endif

int native_agc_scanout_counter(uint64_t *count, uint64_t *argument);

// Repeat the completed scanout buffer, without retaining a decoder slot.
int native_agc_repeat_frame(void);
