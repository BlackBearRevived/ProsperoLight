// ps5-native-app-boilerplate / ProsperoLight - Hardware-decoded input for the shared presenter.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "decoded_surface.hpp"
#include "pyrowave_probe.hpp"

struct native_agc_metrics;
namespace prosperolight::postdecode
{
enum class OpenResult
{
    Unavailable,
    Ready,
    Failed
};

// The presentation thread owns the adapter. Its destructor runs before join
// returns, while the decoder pool and the wake condition still exist.
class NativeSession
{
  public:
    NativeSession() = default;
    NativeSession(const NativeSession &) = delete;
    NativeSession &operator=(const NativeSession &) = delete;
    ~NativeSession();
    OpenResult open(const Nv12Pool &pool, const Nv12Frame &first, bool hevc, bool tv_safe,
                    pyrowave::probe::Mode mode, unsigned out_width = 1920,
                    unsigned out_height = 1080) noexcept;
    bool active() const
    {
        return impl_ != nullptr;
    }

    struct Picture
    {
        Nv12Frame surface;
        int32_t frame;
        uint64_t pts_us, arrival_us, decoded_us;
        uint32_t epoch;
        bool discontinuity;
    };
    struct Callbacks
    {
        void *context;
        uint64_t (*now)();
        // Pace the prepared real draw only. No future picture is requested.
        uint64_t (*pace)(void *, unsigned, bool yield_midpoint);
        // Called after the last GPU read of the source, before optional work.
        void (*release)(void *);
        // True only while running with an empty ready mailbox.
        bool (*idle)(void *, unsigned);
        unsigned poll_us;
    };
    struct Receipt
    {
        uint64_t submitted_us{}, returned_us{}, shown_us{};
        uint64_t argument{}, flip_count{};
#if PROSPEROLIGHT_LSFG
        uint64_t midpoint_us{}, midpoint_argument{}, midpoint_count{};
#endif
        unsigned refresh_x100{};
    };
    bool present(const Picture &, const native_agc_metrics &, const Callbacks &,
                 Receipt &) noexcept;
    bool close() noexcept;

  private:
    struct Impl;
    Impl *impl_{};
    bool handoff_failed_{};
};
} // namespace prosperolight::postdecode
#endif
