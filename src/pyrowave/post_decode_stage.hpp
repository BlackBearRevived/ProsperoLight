// ps5-native-app-boilerplate / ProsperoLight - Shared post-decode generation stage.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if PROSPEROLIGHT_PYROWAVE_PROBE
#include "frame_probe.hpp"
#include "video/decoded_presenter.hpp"

namespace prosperolight::postdecode
{
namespace probe = prosperolight::pyrowave::probe;

// This boundary sees completed real draws and their timing. The source
// can be a hardware decoder, a Vulkan decoder or a replay fixture.
// Its queue is also the cancellation signal. There is no framegen queue.
class Stage
{
  public:
    Stage(probe::Mode mode, unsigned refresh, unsigned width, unsigned height, VkExtent2D out,
          bool hdr, bool chroma444, const char *source = "pyrowave", bool ten_bit = false)
        : trace(mode, refresh, width, height, out.width, out.height, hdr, chroma444, source,
                ten_bit),
          mode_(mode), refresh_(refresh)
    {
    }

    probe::Trace trace;
    probe::MotionRun motion;
    probe::ArrivalWindow arrivals{};
    probe::SlotClock phase{};

    template <typename Clock, typename Poll, typename Idle, typename Draw, typename Extra>
    void after_real(DecodedPresenter &presenter, probe::Sample &sample, bool available,
                    unsigned poll_us, Clock now, Poll poll, Idle idle, Draw draw, Extra extra)
    {
        if (!trace.enabled())
            return;
#if PROSPEROLIGHT_LSFG
        if (mode_ == probe::Mode::Lsfg)
        {
            const auto &mid = presenter.midpoint;
            auto *prior = trace.current();
            if (mid.previous_by && prior && !prior->real.by_us &&
                prior->real.argument == mid.previous.shown)
            {
                auto &real = prior->real;
                real.after_us = std::max(real.after_us, mid.previous_after);
                real.observe(mid.previous, real.after_us, mid.previous_by,
                             probe::display_period(refresh_));
                prior->lsfg_polled = real.by_us != 0;
            }
        }
#endif
        auto &gpu = presenter.motion();
        if (probe::estimates_motion(mode_))
        {
            trace.recover_analysis(gpu, now);
            motion.start(sample, refresh_, available && !ps5_vrr_output_active(), gpu, now, idle);
            extra();
        }
        const auto finish = [&](uint64_t cutoff)
        { motion.finish(sample, refresh_, cutoff, gpu, now, idle); };
        probe::measure(sample, mode_, refresh_, poll_us, now, poll, idle, draw, cadence_, finish,
                       trace.latest(), &phase);
        if (probe::estimates_motion(mode_))
            motion.feedback(sample);
#if PROSPEROLIGHT_LSFG
        if (mode_ == probe::Mode::Lsfg)
        {
            // Unlike Predict, this row's extra flip precedes its real flip.
            const auto &m = presenter.midpoint;
            sample.decision = m.state;
            sample.lsfg_bridged = m.bridged;
            sample.lsfg_drain = m.drain;
            sample.start_us = m.start;
            sample.end_us = m.done;
            sample.lsfg_tiles = m.tiles;
            sample.redraw = {m.argument, m.submit, m.gpu, m.render, m.after, m.by, m.vblank};
        }
#endif
        trace.append(sample);
    }

    // At most one optional draw, after the matching real flip was seen.
    // The final queue check and acquisition are both nonblocking.
    template <typename Clock, typename Empty>
    static const char *draw(DecodedPresenter &presenter, probe::Mode mode, probe::Sample &sample,
                            uint64_t latest_start, Clock now, Empty empty)
    {
        struct Request
        {
            Clock clock;
            Empty &idle;
            probe::Mode mode;
            uint64_t cutoff;
            probe::Sample &sample;
        } request{now, empty, mode, latest_start, sample};
        const auto admit = [](void *context)
        {
            auto &r = *static_cast<Request *>(context);
            const auto output = ps5_presentation_stats();
            const bool current = output.available && !output.failed && output.vblank_available &&
                                 output.shown == r.sample.real.argument &&
                                 output.vblanks + 1 == r.sample.planned_extra &&
                                 r.sample.planned_extra < r.sample.reserved_real &&
                                 !ps5_vrr_output_active() && r.idle();
            r.sample.start_us = r.clock();
            return current && r.sample.start_us < r.cutoff &&
                   (r.mode != probe::Mode::Predict || !probe::input_veto(r.sample.start_us));
        };
        const auto submit = [](void *context)
        {
            auto &r = *static_cast<Request *>(context);
            r.sample.redraw.submit_us = r.clock();
        };
        const auto &e = sample.motion;
        PyroWaveProjection shift{e.step.x / probe::history_width, e.step.y / probe::history_height};
        bool predict = mode == probe::Mode::Predict && sample.projects();
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        if (sample.spatial_draw)
        {
            if (!sample.spatial_opportunity || mode != probe::Mode::Predict || predict ||
                !e.regions.active())
                return "superseded";
            shift.regions = e.regions;
            predict = true;
        }
#endif
        const auto timing = presenter.present(submit, &request, true, true, admit, 0,
                                              predict ? &shift : nullptr, sample.spatial_draw);
        sample.end_us = now();
        if (timing.repeat_superseded)
        {
            if (sample.start_us && (predict || sample.spatial_draw) &&
                probe::input_veto(sample.start_us))
                return "input";
            return sample.start_us >= latest_start ? "late" : "superseded";
        }
        if (timing.repeat_skipped)
            return "busy";
        sample.redraw.argument = presenter.requested();
        sample.redraw.gpu_us = uint64_t(timing.total_ms * 1000.0 + 0.5);
        sample.redraw.render_us = uint64_t(timing.render_ms * 1000.0 + 0.5);
        return "drawn";
    }

  private:
    probe::Mode mode_;
    unsigned refresh_;
    probe::Cadence cadence_{};
};
} // namespace prosperolight::postdecode
#endif
