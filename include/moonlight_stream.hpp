/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_STREAM_HPP
#define MOONLIGHT_STREAM_HPP

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /* The launcher's connecting screen, for the stream to keep showing. */
    typedef struct moonlight_connecting_picture
    {
        const uint8_t *rgba; /* 3840 x 2160 sRGB pixels, top row first */
        float bar_x;         /* the progress bar, in pixels of the picture */
        float bar_y;
        float bar_width;
        float bar_height;
        uint8_t fill[3]; /* the colour of the bar's fill */
        float progress;  /* where the launcher's bar stood, 0 to 1 */
    } moonlight_connecting_picture_t;

    /* Session-scoped values; enabled=0 preserves ordinary persistent fallbacks. */
    typedef struct moonlight_session_overrides
    {
        uint32_t enabled, pacing, vrr_profile;
        uint32_t extensions, host_vrr, display, scale, optimize, mute_host, quit_host, network_mode;
    } moonlight_session_overrides_t;

    /* What the game being streamed has of its own (game_settings.hpp). A value counts when
     * its bit is in `own`; without it the saved setting applies. */
#define MOONLIGHT_GAME_OWN_BITRATE 1u /* bitrate_kbps came from the game */
#define MOONLIGHT_GAME_OWN_PACING 2u
#define MOONLIGHT_GAME_OWN_MOUSE_MODE 4u
#define MOONLIGHT_GAME_OWN_GYRO 8u
    typedef struct moonlight_game_options
    {
        uint32_t own, pacing, mouse_mode, gyro_mode;
    } moonlight_game_options_t;

    typedef struct moonlight_stream_options
    {
        const char *host;
        uint16_t host_port; /* Sunshine port of that PC; 0 selects the default */
        const char *app_name;
        int app_id;
        int confirmed_running_app_id; /* one launch, zero unless the player approved a switch */
        uint32_t bitrate_kbps;
        uint32_t synthetic_motion;
        uint32_t display_area;
        uint32_t video_codec;
        uint32_t stream_resolution;
        uint32_t stream_fps;
        uint32_t hdr_enabled; /* MOONLIGHT_HDR_* */
        uint32_t chroma_sampling;
        uint32_t output_resolution; /* MOONLIGHT_OUTPUT_RESOLUTION_* */
        uint32_t audio_configuration;
        uint32_t vsync_enabled;
        uint32_t decoder_pipeline; /* MOONLIGHT_DECODER_PIPELINE_* */
        uint32_t decoder_cores;    /* 3-5 physical cores for Videodec2 workers */
        uint32_t slices_per_frame; /* 1-16 requested from the PC; 0: the build default */
        moonlight_session_overrides_t session_overrides;
        moonlight_game_options_t game;
        /* NULL shows a black screen until the first picture */
        const moonlight_connecting_picture_t *connecting;
        /* Resumes a stream the network dropped (stream_reconnect.hpp): waits for the PC
         * until this CLOCK_MONOTONIC time, and never launches an app. 0: a normal start. */
        uint64_t resume_until_us;
    } moonlight_stream_options_t;

    /* What limited the stream, in one-second windows (bitrate_suggestion.hpp). */
    typedef struct moonlight_stream_tally
    {
        uint32_t seconds;             /* windows counted, the first seconds left out */
        uint32_t lossy_seconds;       /* with a frame the network lost or damaged */
        uint32_t slow_decode_seconds; /* with decoding over the frame period */
        uint32_t sustained_kbps;      /* video received in the busiest ten seconds */
        uint32_t slices;              /* most slices seen in a frame, 0 when not counted */
        uint64_t frames;
        uint64_t lost_frames;
        uint32_t bitrate_changed; /* the bitrate was changed while streaming */
    } moonlight_stream_tally_t;

    typedef struct moonlight_stream_metrics
    {
        int result;
        uint32_t presented_frames;
        uint32_t access_units;
        uint32_t pending_frames;
        uint32_t audio_packets;
        uint32_t audio_overruns;
        uint32_t controller_polls;
        uint32_t controller_errors;
        uint32_t hdr_active;
        uint32_t hdr_transitions;
        uint64_t callback_to_flip_average_us;
        moonlight_stream_tally_t tally;
        uint32_t idle_minutes; /* the idle time that ended the stream; 0: something else did */
        uint32_t end;          /* moonlight::reconnect::End */
        uint32_t reconnect;    /* this PC's "Reconnect automatically" */
        int app_id;            /* the app that ran, as the PC numbers it */
        char error[192];
    } moonlight_stream_metrics_t;

    /* Resolve lazy decoder libraries before an elevation backend can change root. */
    void moonlight_native_decoder_warmup(int results[4]);

    int moonlight_stream_run(const moonlight_stream_options_t *options,
                             moonlight_stream_metrics_t *metrics);

    /* Nonzero when the last stream ended through a PC command whose "After running"
     * is "Disconnect and close ProsperoLight". */
    int moonlight_stream_close_requested(void);

#ifdef __cplusplus
}
#endif

#endif
