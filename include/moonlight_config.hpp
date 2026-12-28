/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_CONFIG_HPP
#define MOONLIGHT_CONFIG_HPP

#include "moonlight_wol.hpp"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define MOONLIGHT_CONFIG_MAX_HOSTS 8U
#define MOONLIGHT_CONFIG_ADDRESS_SIZE 64U
#define MOONLIGHT_CONFIG_NAME_SIZE 64U
#define MOONLIGHT_CONFIG_UNIQUE_ID_SIZE 48U
#define MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT 47989U
#define MOONLIGHT_DISPLAY_AREA_TV_SAFE 0U
#define MOONLIGHT_DISPLAY_AREA_FULL 1U
#define MOONLIGHT_VIDEO_CODEC_H264 0U
#define MOONLIGHT_VIDEO_CODEC_HEVC 1U
#define MOONLIGHT_VIDEO_CODEC_PYROWAVE 2U
#define MOONLIGHT_CHROMA_420 0U
#define MOONLIGHT_CHROMA_444 1U
/* hdr_enabled. The numbers are saved, so 10-bit SDR takes the next free one; versions
   without it read it as off. */
#define MOONLIGHT_HDR_OFF 0U
#define MOONLIGHT_HDR_ON 1U
#define MOONLIGHT_HDR_SDR10 2U /* ten-bit Rec.709 video, the TV stays in SDR */
#define MOONLIGHT_STREAM_RESOLUTION_1080P 0U
#define MOONLIGHT_STREAM_RESOLUTION_1440P 1U
#define MOONLIGHT_STREAM_RESOLUTION_2160P 2U
/* Saved values are stored as-is, so 720p takes the next free number rather
   than renumbering the others. PS4 hosts stream 720p only. */
#define MOONLIGHT_STREAM_RESOLUTION_720P 3U
/* Size of the picture the console sends to the TV. 4K stays the default so
   nothing changes for existing profiles. AUTO follows the stream resolution. */
#define MOONLIGHT_OUTPUT_RESOLUTION_2160P 0U
#define MOONLIGHT_OUTPUT_RESOLUTION_1080P 1U
#define MOONLIGHT_OUTPUT_RESOLUTION_1440P 2U
#define MOONLIGHT_OUTPUT_RESOLUTION_AUTO 3U
#define MOONLIGHT_STREAM_FPS_MIN 30U
#define MOONLIGHT_STREAM_FPS_MAX 120U
#define MOONLIGHT_STREAM_FPS_60 60U
#define MOONLIGHT_STREAM_FPS_90 90U
#define MOONLIGHT_STREAM_FPS_120 120U
#define MOONLIGHT_AUDIO_STEREO 0U
#define MOONLIGHT_AUDIO_51_SURROUND 1U
#define MOONLIGHT_AUDIO_71_SURROUND 2U
#define MOONLIGHT_DECODER_PIPELINE_CLASSIC 0U
#define MOONLIGHT_DECODER_PIPELINE_ADAPTIVE 1U
#define MOONLIGHT_DECODER_CORES_MIN 3U
#define MOONLIGHT_DECODER_CORES_DEFAULT 3U
// Retain experimental decoder controls for future investigation, hidden in release UI.
#define MOONLIGHT_EXPERIMENTAL_DECODER_CONTROLS 0
// The Classic/Adaptive pipeline choice is a release setting: Classic decodes one frame at a
// time and cannot keep up with some 4K 120 fps HEVC streams, Adaptive overlaps frames.
#define MOONLIGHT_DECODER_PIPELINE_CHOICE 1
#define MOONLIGHT_DECODER_PIPELINE_SELECTABLE                                                      \
    (MOONLIGHT_DECODER_PIPELINE_CHOICE || MOONLIGHT_EXPERIMENTAL_DECODER_CONTROLS)
// The decoder CPU core count (3-5) was a release setting up to 01.000.090. It needs the
// Pipeline row, which also provides the native-codec check.
#define MOONLIGHT_DECODER_CORES_CHOICE 1
#define MOONLIGHT_DECODER_CORES_SELECTABLE                                                         \
    ((MOONLIGHT_DECODER_CORES_CHOICE || MOONLIGHT_EXPERIMENTAL_DECODER_CONTROLS) &&                \
     MOONLIGHT_DECODER_PIPELINE_SELECTABLE)
#define MOONLIGHT_DECODER_CORES_MAX 5U

    typedef struct moonlight_config_host
    {
        char address[MOONLIGHT_CONFIG_ADDRESS_SIZE];
        char name[MOONLIGHT_CONFIG_NAME_SIZE];
        char unique_id[MOONLIGHT_CONFIG_UNIQUE_ID_SIZE];
        uint32_t manual;
        /* Sunshine's "Port" setting: the HTTP port every other port derives from. */
        uint32_t http_port;
        uint8_t mac[MOONLIGHT_WOL_MAC_BYTES];
        /* Explicitly zeroed for deterministic comparisons and persistence. */
        uint8_t reserved[2];
    } moonlight_config_host_t;

    typedef struct moonlight_config
    {
        uint32_t host_count;
        uint32_t selected_host;
        uint32_t bitrate_mbps;
        uint32_t display_area;
        uint32_t video_codec;
        uint32_t stream_resolution;
        uint32_t stream_fps;
        uint32_t hdr_enabled; /* MOONLIGHT_HDR_* */
        uint32_t audio_configuration;
        uint32_t vsync_enabled;
        uint32_t decoder_pipeline;
        uint32_t decoder_cores;
        uint32_t chroma_sampling;
        uint32_t output_resolution; /* MOONLIGHT_OUTPUT_RESOLUTION_* */
        moonlight_config_host_t hosts[MOONLIGHT_CONFIG_MAX_HOSTS];
    } moonlight_config_t;

    /* Width and height of the display for an output setting and a stream
       resolution (MOONLIGHT_STREAM_RESOLUTION_*). Unknown values give 4K. */
    void moonlight_output_size(uint32_t output_resolution, uint32_t stream_resolution,
                               uint32_t *width, uint32_t *height);

    void moonlight_config_defaults(moonlight_config_t *config);
    bool moonlight_config_load_from(moonlight_config_t *config, const char *path);
    bool moonlight_config_load(moonlight_config_t *config);
    bool moonlight_config_save(const moonlight_config_t *config);
    /* A PC is one Sunshine endpoint: an address and a port. http_port 0 means
       the port is not known: a saved PC at that address keeps its port and a
       new one gets the default. A PC known by its identity takes the new
       address, but a saved name or IPv6
       address is never replaced by an IPv4 address. A valid MAC replaces the saved value; NULL or
       invalid data means no MAC update. */
    int moonlight_config_upsert_host(moonlight_config_t *config, const char *address,
                                     uint16_t http_port, const char *name, const char *unique_id,
                                     const uint8_t mac[MOONLIGHT_WOL_MAC_BYTES], bool manual);
    /* Whether a saved address is one only a player enters: a host name or an IPv6
       address. A search finds IPv4 addresses. */
    bool moonlight_config_is_typed(const char *address);
    bool moonlight_config_remove_host(moonlight_config_t *config, uint32_t index);
    /* Returns the PC's new index (a PC already saved at that endpoint is merged), or -1. */
    int moonlight_config_set_host_port(moonlight_config_t *config, uint32_t index,
                                       uint16_t http_port);
    uint16_t moonlight_config_host_port(const moonlight_config_host_t *host);
    /* "192.168.1.50", "my-pc.example.org" or either with ":48989", or
       "2001:db8::10", which needs brackets before a port: "[2001:db8::10]:48989".
       Without a port, *http_port is 0. Names and IPv6 addresses come back in one
       spelling. Link-local, loopback and multicast IPv6 addresses are refused. */
    bool moonlight_config_parse_endpoint(const char *text,
                                         char address[MOONLIGHT_CONFIG_ADDRESS_SIZE],
                                         uint16_t *http_port);
    bool moonlight_config_parse_port(const char *text, uint16_t *http_port);

#ifdef __cplusplus
}
#endif

#endif
