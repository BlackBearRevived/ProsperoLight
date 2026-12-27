// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstddef>
#include "Limelight.h"
#include "moonlight_stream.hpp"
namespace prosperolight::pyrowave
{
// `hdr` tells an HDR10 stream from a 10-bit SDR one: both use the same video formats.
void prepare_callbacks(void (*on_error)(int), bool vsync, bool tv_safe, unsigned pacing,
                       unsigned vrr_profile, bool hdr);
// The size of the picture sent to the TV for the next stream (default 4K).
void set_output_size(unsigned width, unsigned height);
void set_hdr_mode(bool enabled, const SS_HDR_METADATA *metadata);
DECODER_RENDERER_CALLBACKS *callbacks();
uint64_t presented();
uint64_t completed_unique();
// What limited the last stream, once cleanup() has run.
moonlight_stream_tally_t stream_tally();
void clear_error();
void copy_error(char *destination, size_t capacity);
void cleanup();
} // namespace prosperolight::pyrowave
