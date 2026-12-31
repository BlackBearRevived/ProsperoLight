// ps5-native-app-boilerplate / ProsperoLight - VideoDec2 post-decode presentation session.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "post_decode_framegen.hpp"
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "post_decode_stage.hpp"
#include "video/nv12_source.hpp"
#include <exception>
#include <memory>
#include <thread>
#include <chrono>

extern "C" int wsi_ps5_release_videoout(void);

namespace prosperolight::postdecode
{
namespace
{
class HardwarePresenter final : public DecodedPresenter
{
  public:
    explicit HardwarePresenter(VulkanContext &c) : DecodedPresenter(c)
    {
    }
    ~HardwarePresenter()
    {
        shutdown();
    }

    void preflight(const Nv12Pool &pool)
    {
        output_ = std::make_unique<Output>(c_, pool.width, pool.height, pool.ten_bit ? 10 : 8);
        input_ = std::make_unique<Nv12Source>(c_);
        input_->initialize(pool, *output_);
    }

    VideoFrameTiming real(const Nv12Frame &frame, void (*pace)(void *), void *context)
    {
        frame_ = frame;
        const auto timing = present(pace, context);
        frame_ = {};
        return timing;
    }

  private:
    std::unique_ptr<Nv12Source> input_;
    Nv12Frame frame_{};
    void open_source(unsigned width, unsigned height, bool chroma444, bool ten_bit) override
    {
        if (!input_ || !output_ || chroma444 || (output_->bit_depth == 10) != ten_bit ||
            output_->planes[0].width != width || output_->planes[0].height != height)
            fail("invalid NV12 output configuration");
    }
    void record_source(VkCommandBuffer cmd, Output &) override
    {
        input_->record(cmd, frame_);
    }
    void close_source() override
    {
        input_.reset();
    }
};

// Estimate the actual display rate independently from the selected mode.
// While a new window fills, the scheduler cannot arm the first prediction.
struct Refresh
{
    uint64_t time{}, ticks{};
    unsigned measured{};
    char hud[96]{};

    void observe(uint64_t now, const PresentationStats &out, Stage &generation)
    {
        if (!out.vblank_available || !out.available || out.failed || now < time ||
            out.vblanks < ticks)
        {
            *this = {};
            return;
        }
        if (!time)
        {
            time = now;
            ticks = out.vblanks;
        }
        if (now - time < 1000000)
            return;
        const double elapsed = double(now - time) / 1e6;
        const double hz = double(out.vblanks - ticks) / elapsed;
        measured = hz > 0 && hz < 200 ? unsigned(hz * 100.0 + 0.5) : 0;
        generation.trace.describe(hud, elapsed, measured);
        time = now;
        ticks = out.vblanks;
    }
};
} // namespace

struct NativeSession::Impl
{
    VulkanContext context;
    HardwarePresenter presenter{context};
    std::unique_ptr<Stage> generation;
    Refresh refresh;
    probe::Mode mode{probe::Mode::Off};
    unsigned selected{}, pitch{}, source_width{}, source_height{};
    uint32_t epoch{};
    bool owns_output{};
    bool motion_available{};
    bool first_real{true};

    void show(const Picture &picture, native_agc_metrics_t hud, const Callbacks &cb,
              Receipt &receipt);
};

OpenResult NativeSession::open(const Nv12Pool &pool, const Nv12Frame &first, bool hevc,
                               bool tv_safe, probe::Mode mode, unsigned out_width,
                               unsigned out_height) noexcept
{
    if (impl_ || handoff_failed_)
        return OpenResult::Failed;
    if (!pool.contains(first) || mode == probe::Mode::Off || (pool.ten_bit && !hevc) ||
        !probe::shared_input(pool.width, pool.height, out_width, out_height, pool.ten_bit, false,
                             mode) ||
        first.pitch != (pool.ten_bit ? 1920u : 2048u) || first.rows != 1088)
        return OpenResult::Unavailable;
    try
    {
        impl_ = new Impl;
        auto &s = *impl_;
        s.context.init(true, true);
        s.presenter.preflight(pool);
        // No VideoOut calls until the pool and conversion pipeline work.
        if (native_agc_present_shutdown() != 0)
        {
            handoff_failed_ = true;
            fail("AGC refused the VideoOut handoff");
        }
        s.owns_output = true;
        s.mode = mode;
        s.pitch = first.pitch;
        s.source_width = pool.width;
        s.source_height = pool.height;
        s.presenter.initialize(pool.width, pool.height, 60, false, pool.hdr, pool.ten_bit, true,
                               tv_safe, 1, out_width, out_height, false, probe::high_refresh(mode),
                               probe::source_composition(mode));
        s.selected = unsigned(s.presenter.refresh_hz() * 100 + .5);
        const auto extent = s.presenter.output_extent();
#if PROSPEROLIGHT_UPSCALE
        if (probe::high_refresh(mode) && out_width == 3840 && out_height == 2160 &&
            probe::matches(probe::Mode::Control, s.selected))
        {
            log_line("4K120 unavailable, continuing with real frames at 4K60");
            s.mode = mode = probe::Mode::Control;
        }
#endif
        if (extent.width != out_width || extent.height != out_height ||
            !probe::matches(mode, s.selected) || ps5_vrr_output_active())
            fail("fixed display mode unavailable");
#if PROSPEROLIGHT_LSFG
        if (mode == probe::Mode::Lsfg && !s.presenter.enable_lsfg())
        {
            log_line("LSFG startup failed, continuing in 120 Hz Hold");
            s.mode = mode = probe::Mode::Hold;
        }
#endif
        const auto *source = hevc ? "hevc" : "h264";
        s.generation = std::make_unique<Stage>(mode, s.selected, pool.width, pool.height, extent,
                                               pool.hdr, false, source, pool.ten_bit);
        if (!s.generation->trace.enabled())
            fail("framegen trace unavailable");
        if (probe::estimates_motion(mode))
        {
            s.motion_available = s.presenter.enable_motion(mode == probe::Mode::Predict);
            if (!s.motion_available)
                fail("motion pipeline unavailable");
        }
        log_line("Post-decode %s VideoDec2 %s, %s at %u.%02u Hz", source,
                 pool.hdr       ? "Main10 HDR10"
                 : pool.ten_bit ? "Main10 SDR"
                                : "NV12",
                 probe::name(mode), s.selected / 100, s.selected % 100);
        return OpenResult::Ready;
    }
    catch (const std::exception &e)
    {
        log_line("Post-decode startup failed: %s", e.what());
    }
    return close() ? OpenResult::Unavailable : OpenResult::Failed;
}

bool NativeSession::close() noexcept
{
    const bool release = impl_ && impl_->owns_output;
    // Drop all Vulkan views and the imported memory before the caller
    // can release or replace the pool. WSI release follows device teardown.
    delete impl_;
    impl_ = nullptr;
    if (release && wsi_ps5_release_videoout() != 0)
    {
        log_line("Post-decode VideoOut release failed");
        handoff_failed_ = true;
    }
    return !handoff_failed_;
}

NativeSession::~NativeSession()
{
    close();
}

bool NativeSession::present(const Picture &picture, const native_agc_metrics_t &hud,
                            const Callbacks &cb, Receipt &receipt) noexcept
{
    receipt = {};
    if (!impl_)
        return false;
    try
    {
        impl_->show(picture, hud, cb, receipt);
        return true;
    }
    catch (const std::exception &e)
    {
        log_line("Post-decode presentation failed: %s", e.what());
        // Do not switch presentation owners with work in flight.
        close();
        return false;
    }
}

void NativeSession::Impl::show(const Picture &picture, native_agc_metrics_t hud,
                               const Callbacks &cb, Receipt &receipt)
{
    if (picture.surface.pitch != pitch || picture.surface.rows != 1088)
        fail("VideoDec2 geometry changed during presentation");
    auto &stage = *generation;
    const auto now = cb.now;
    const auto idle = [&](unsigned us) { return cb.idle(cb.context, us); };
    probe::Sample sample{};
    sample.frame = picture.frame;
    sample.pts_us = picture.pts_us;
    sample.arrival_us = picture.arrival_us;
    sample.dequeue_us = now();
    sample.decoded_us = picture.decoded_us;
    sample.partial = picture.discontinuity || epoch != picture.epoch;
    epoch = picture.epoch;
    const auto *prior = stage.trace.latest();
    if (sample.partial || (prior && int64_t(prior->frame) + 1 != sample.frame))
    {
        stage.phase = {};
        stage.arrivals = {};
    }
    sample.phase_trim = stage.arrivals.update(picture.arrival_us, !idle(0)) != 0;
    sample.interval_us = stage.arrivals.interval_us;
    sample.jitter_us = stage.arrivals.jitter_us;
    sample.cap_us = probe::ArrivalWindow::source_cap_us;

    const auto baseline = ps5_presentation_stats();
    refresh.observe(sample.dequeue_us, baseline, stage);
    sample.measured_x100 = refresh.measured;
    receipt.refresh_x100 = selected;
    hud.stream_width = source_width;
    hud.stream_height = source_height;
    hud.output_refresh_x100 = refresh.measured ? refresh.measured : selected;
    hud.mode_refresh_x100 = selected;
    hud.post_decode_active = 1;
    memcpy(hud.pyrowave_probe, refresh.hud, sizeof(refresh.hud));
    presenter.update_hud(&hud, native_agc_hud_enabled() != 0);
    struct Prepared
    {
        const Callbacks &cb;
        probe::Sample &sample;
        unsigned selected;
        bool drain{};
    } prepared{cb, sample, selected};
    const auto pace = [](void *context)
    {
        auto &p = *static_cast<Prepared *>(context);
        p.sample.ready_us = p.cb.now();
        p.sample.target_us = p.cb.pace(p.cb.context, p.selected, p.drain);
        p.sample.real.submit_us = p.cb.now();
    };
    sample.before_acquire_us = now();
#if PROSPEROLIGHT_LSFG
    if (mode == probe::Mode::Lsfg)
    {
        presenter.begin_pair(sample.frame, sample.pts_us, sample.arrival_us, sample.partial,
                             !idle(0), sample.decoded_us);
        prepared.drain = presenter.midpoint.drain;
    }
#endif
    const auto timing = presenter.real(picture.surface, pace, &prepared);
#if PROSPEROLIGHT_LSFG
    if (mode == probe::Mode::Lsfg && presenter.midpoint.by)
    {
        receipt.midpoint_us = presenter.midpoint.by;
        receipt.midpoint_argument = presenter.midpoint.argument;
        receipt.midpoint_count = presenter.midpoint.shown.flip_count;
    }
#endif
    receipt.submitted_us = sample.real.submit_us;
    receipt.returned_us = now();
    cb.release(cb.context);
    receipt.argument = sample.real.argument = presenter.requested();
    const auto us = [](double ms) { return uint64_t(ms * 1000.0 + 0.5); };
    sample.unpack_gpu_us = us(timing.decode_ms);
    sample.acquire_us = us(timing.acquire_ms);
    sample.record_us = us(timing.record_ms);
    sample.submit_cost_us = us(timing.submit_ms);
    sample.fence_us = us(timing.prepared_wait_ms);
    sample.real.gpu_us = us(timing.total_ms);
    sample.real.render_us = us(timing.render_ms);
    sample.planned_real =
        stage.phase.first_possible(sample.target_us, probe::display_period(selected));

    // VideoOut can still report the connecting screen's last flip. The new
    // WSI starts numbering at one, so even an equal argument can be stale.
    unsigned ignored = 0;
    PresentationStats last{};
    const auto report = [&](const char *reason, const PresentationStats &out, uint64_t at)
    {
        log_line("Native VideoOut %s first=%u frame=%d mode=%s want=%llu shown=%llu "
                 "count=%llu submitted=%llu failures=%llu available=%u vblank=%llu "
                 "base_valid=%u base_arg=%llu base_count=%llu base_submitted=%llu "
                 "ignored=%u elapsed_us=%llu",
                 reason, unsigned(first_real), picture.frame, probe::name(mode),
                 (unsigned long long)receipt.argument, (unsigned long long)out.shown,
                 (unsigned long long)out.flip_count, (unsigned long long)out.submitted,
                 (unsigned long long)out.failed, unsigned(out.available),
                 (unsigned long long)out.vblanks, unsigned(baseline.available),
                 (unsigned long long)baseline.shown, (unsigned long long)baseline.flip_count,
                 (unsigned long long)baseline.submitted, ignored,
                 (unsigned long long)(at - receipt.submitted_us));
    };
    const auto poll = [&]
    {
        const auto before = now();
        auto out = ps5_probe_stats();
        last = out;
        const auto after = now();
        if (first_real && !receipt.shown_us && out.available && !out.failed &&
            out.shown >= receipt.argument &&
            (out.submitted <= baseline.submitted || out.shown > receipt.argument ||
             (baseline.available && out.shown == baseline.shown &&
              out.flip_count == baseline.flip_count)))
        {
            // Hide old status from both the trace and optional-draw scheduler.
            // Only the native first flip gets this bounded handoff grace.
            ++ignored;
            out.available = false;
            return out;
        }
        stage.trace.observe_previous(out, before, after);
        if (!receipt.shown_us && out.available && !out.failed && out.shown == receipt.argument)
        {
            receipt.shown_us = after;
            receipt.flip_count = out.flip_count;
            if (first_real)
                report("confirmed", out, after);
        }
        return out;
    };
    const auto draw = [&](probe::Sample &row, uint64_t cutoff)
    { return Stage::draw(presenter, mode, row, cutoff, now, [&] { return idle(0); }); };
    stage.after_real(presenter, sample, motion_available, cb.poll_us, now, poll, idle, draw, [] {});
    // A new mailbox entry interrupts all optional work. The existing native
    // accounting still needs the real flip's own confirmation. A redraw
    // is never counted as a decoder completion or used as a pacing anchor.
    // A failed first picture can still fall back to standard playback, so give
    // up on it early. Later a failure ends the stream: allow the same 500 ms
    // stall as native presentation at 60 FPS (native_agc_present.cpp).
    const uint64_t budget_us = first_real ? 100000 : 500000;
    while (!receipt.shown_us)
    {
        const auto out = poll();
        if (receipt.shown_us)
            break;
        const auto at = now();
        const bool skipped = out.available && out.shown > receipt.argument;
        if (out.failed || skipped || at - receipt.submitted_us >= budget_us)
        {
            report(out.failed ? "submit-error" : skipped ? "skipped" : "timeout", last, at);
            fail("real flip was not confirmed");
        }
        std::this_thread::sleep_for(std::chrono::microseconds(cb.poll_us));
    }
    first_real = false;
}
} // namespace prosperolight::postdecode
#endif
