// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include "hdr_output.hpp"
struct PresentationStats
{
    uint64_t shown = 0, flip_count = 0, submitted = 0, failed = 0, vblanks = 0;
    bool available = false, vblank_available = false;
};
PresentationStats ps5_presentation_stats();
inline PresentationStats ps5_probe_stats()
{
    return ps5_presentation_stats();
}
void ps5_drain_presents(uint64_t expected);

prosperolight::hdr::OutputStatus ps5_hdr_output_status();
int ps5_reassert_hdr(int handle);

// Apply fixed launcher output to the actual SDL-created VideoOut handle.
void ps5_launcher_output_policy(bool enabled);

// Result of the actual RADV VRR request, rather than the selected UI mode.
bool ps5_vrr_output_active();

// Session-scoped policy supplied before the stream opens VideoOut.
void ps5_stream_output_policy(unsigned mode);
