// ps5-native-app-boilerplate / ProsperoLight - Host test of post-decode ownership and pacing.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Compiled alongside the real native worker, pool, pacer, post-decode
// session and generation policy. Only device-facing calls are stand-ins.
#include "pyrowave/video/decoded_presenter.hpp"
#include "pyrowave/video/nv12_source.hpp"
#include "pyrowave/video/regional_motion.hpp"
#include "pyrowave/video/ps5_presentation_stats.hpp"
#if PROSPEROLIGHT_LSFG
#include "pyrowave/lsfg/cadence.hpp"
#endif
#include <stdexcept>

namespace fixture
{
enum class Fault
{
    None,
    Import,
    Outdated, // the import fails after a newer picture arrived
    Agc,
    Refresh,
    Motion,
    Submit,
    Scanout,
    Stale,
    Alias,
    NoSubmit,
    Timeout,
    UnsafeRelease,
    Release,
    Supersede,
    Regional
};
struct OutputState
{
    Fault fault{};
    unsigned agc_shutdown{}, wsi_release{}, imports{}, detached{}, real{}, projected{};
    unsigned releases{}, paced{}, polls{};
#if PROSPEROLIGHT_LSFG
    post::lsfg::Cadence cadence;
    unsigned history{}, midpoints{};
    bool lsfg{}, generate{}, drained{};
#endif
    bool simulate{}, leased{}, interrupted{}, superseded{}, redraw{}, control{};
    double shadow_rate{};
    uint64_t time{}, pending{}, argument{}, due{}, late{};
} screen;
constexpr size_t stride = 2048 * 1088 * 3 / 2;
constexpr uint64_t period = 8333;
uint64_t refresh_period()
{
    return screen.control ? 2 * period : period;
}
uint64_t tick()
{
    return (screen.time - 4000) / refresh_period();
}
} // namespace fixture
using fixture::Fault;
using fixture::screen;

void log_line(const char *, ...)
{
}
[[noreturn]] void fail(const char *why)
{
    throw std::runtime_error(why);
}
bool ps5_vrr_output_active()
{
    return false;
}
int native_agc_hud_enabled()
{
    return 1;
}
int native_agc_present_shutdown()
{
    ++screen.agc_shutdown;
    assert(screen.imports == 1);
    return screen.fault == Fault::Agc ? -1 : 0;
}
extern "C" int wsi_ps5_release_videoout()
{
    assert(screen.detached == screen.imports);
    ++screen.wsi_release;
    return (screen.fault == Fault::Release || screen.fault == Fault::UnsafeRelease) ? -1 : 0;
}
PresentationStats ps5_presentation_stats()
{
    if (!screen.simulate || screen.time >= screen.due)
        screen.argument = screen.pending;
    if (screen.pending)
        ++screen.polls;
    // Retained feedback can be numerically ahead of the new WSI, or
    // coincidentally equal to its first argument, even after submission.
    if (screen.fault == Fault::Timeout || (screen.polls <= 3 && screen.fault == Fault::Stale))
        return {999, 77, screen.pending, 0, 100, true, true};
    if (screen.polls <= 3 && screen.fault == Fault::Alias)
        return {1, 77, screen.pending, 0, 100, true, true};
    if (screen.polls <= 3 && screen.fault == Fault::NoSubmit)
        return {screen.pending, screen.pending, 0, 0, 100, true, true};
    const bool failed =
        (screen.fault == Fault::Scanout || screen.fault == Fault::UnsafeRelease) && screen.pending;
    return {screen.argument,
            screen.argument,
            screen.pending,
            uint64_t(failed),
            screen.simulate ? fixture::tick() : 100,
            true,
            true};
}
void VulkanContext::init(bool display, bool host)
{
    assert(display && host);
}
VulkanContext::~VulkanContext()
{
}
Output::Output(VulkanContext &ctx, unsigned w, unsigned h, unsigned depth, bool full) : c(ctx)
{
    assert((depth == 8 || depth == 10) && !full);
    bit_depth = depth;
    planes[0].width = w;
    planes[0].height = h;
}
Output::~Output()
{
}
static void queue_successor(const post::Nv12Pool &pool)
{
    stream_ready_frame_t newer{};
    newer.slot = 3;
    newer.buffer = static_cast<uint8_t *>(pool.base) + 3 * pool.stride;
    newer.buffer_size = pool.stride;
    newer.pitch = 2048;
    newer.height = 1088;
    newer.frame = 2;
    newer.ready_us = newer.enqueue_us = newer.arrival_us = monotonic_us();
    newer.recovery_epoch = video_recovery_epoch.load();
    publish_ready_frame(mock_state, newer);
}
void post::Nv12Source::initialize(const Nv12Pool &pool, const Output &)
{
    assert(pool.valid() && pool.width == 1920 && pool.height == 1080);
    ++screen.imports;
    if (screen.fault == Fault::Outdated)
        queue_successor(pool);
    if (screen.fault == Fault::Import || screen.fault == Fault::Outdated)
        fail("unsupported decoder allocation");
    pool_ = pool;
    if (screen.fault == Fault::Supersede)
        queue_successor(pool);
}
post::Nv12Source::~Nv12Source()
{
    ++screen.detached;
}
void post::Nv12Source::record(VkCommandBuffer, const Nv12Frame &frame) const
{
    assert(pool_.contains(frame));
    if (!screen.simulate)
        assert(mock_state->frames.state.at(frame.slot) == Pool::Presenting);
    else
        assert(screen.leased);
    if (screen.fault == Fault::Supersede)
        assert(frame.slot == 3);
    ++screen.real;
    if (screen.fault == Fault::Submit || screen.fault == Fault::Scanout ||
        screen.fault == Fault::Timeout)
        queue_successor(pool_);
    if (screen.fault == Fault::Submit)
        fail("draw failed");
}
void DecodedPresenter::initialize(unsigned width, unsigned height, unsigned fps, bool full,
                                  bool hdr, bool ten_bit, bool vsync, bool, unsigned pacing,
                                  unsigned w, unsigned h, bool immediate, bool high, bool)
{
    assert(screen.agc_shutdown == 1 && vsync && !immediate && pacing == 1 && fps == 60);
    assert(!hdr || ten_bit);
    open_source(width, height, full, ten_bit);
    extent_ = {w, h};
    refresh_ = high && screen.fault != Fault::Refresh ? 120.0 : 60.0;
}
void DecodedPresenter::shutdown()
{
    close_source();
    output_.reset();
}
#if PROSPEROLIGHT_LSFG
bool DecodedPresenter::enable_lsfg()
{
    screen.lsfg = screen.fault != Fault::Motion;
    return screen.lsfg;
}
void DecodedPresenter::begin_pair(int32_t frame, uint64_t pts, uint64_t arrival, bool broken,
                                  bool queued, uint64_t decoded)
{
    assert(screen.lsfg);
    midpoint = {};
    auto a = screen.cadence.begin(frame, pts, arrival, screen.time, broken, queued, fixture::period,
                                  decoded);
    midpoint.state = a.reason;
    midpoint.drain = screen.drained = a.drain;
    midpoint.bridged = a.bridged;
    if (a.reset)
        screen.history = 0;
    screen.generate = a.capture && ++screen.history >= 3 && !a.drain;
}
#endif
VideoFrameTiming DecodedPresenter::present(void (*before)(void *), void *ctx, bool wait,
                                           bool repeat, bool (*admit)(void *), uint64_t timeout,
                                           const PyroWaveProjection *projection, bool spatial)
{
    assert(wait && spatial == (repeat && screen.fault == Fault::Regional));
    if (spatial)
        assert(projection && projection->regions.active());
    if (repeat)
    {
        assert(!screen.leased && screen.simulate && admit && !timeout);
        assert(bool(projection) == !screen.redraw);
        screen.superseded = screen.interrupted;
        if (!admit(ctx))
        {
            VideoFrameTiming skipped{};
            skipped.repeat_superseded = true;
            return skipped;
        }
        assert(!screen.interrupted);
        ++screen.projected;
    }
    else
    {
        assert(!projection);
        record_source(VK_NULL_HANDLE, *output_);
#if PROSPEROLIGHT_LSFG
        if (screen.lsfg && screen.generate)
        {
            // Test order, ownership and accounting with deterministic fake
            // VideoOut polls. The actual shader chain is tested offscreen.
            assert(screen.leased && !screen.drained);
            midpoint.start = screen.time;
            midpoint.done = midpoint.submit = screen.time += 300;
            midpoint.gpu = 250;
            midpoint.render = 42;
            midpoint.tiles = screen.midpoints % 60 ? -1 : 211;
            midpoint.argument = screen.pending = ++requested_;
            screen.due = (fixture::tick() + 1) * fixture::period + 4000;
            while (screen.time < screen.due)
            {
                midpoint.after = screen.time;
                screen.time += 200;
            }
            midpoint.shown = ps5_presentation_stats();
            assert(midpoint.shown.shown == midpoint.argument);
            midpoint.by = screen.time;
            midpoint.vblank = midpoint.shown.vblanks;
            midpoint.state = "interpolated";
            screen.cadence.confirmed(midpoint.by);
            ++screen.midpoints;
        }
#endif
    }
    screen.time += 150;
    before(ctx);
    assert(screen.argument == screen.pending);
    screen.pending = ++requested_;
    screen.due = (fixture::tick() + 1) * fixture::refresh_period() + 4000;
    return {0.1, 0.05, 0.15};
}
void DecodedPresenter::finish_renders()
{
}
void PyroWaveRenderer::update_hud(const native_agc_metrics_t *hud, bool enabled, void (*)(void *),
                                  void *)
{
    assert(hud && hud->vsync_enabled && !hud->vrr_api_active && enabled);
    assert(hud->post_decode_active);
    assert(hud->stream_width == 1920 && hud->stream_height == 1080);
    const unsigned hz = screen.control ? 6000u : 12000u;
    assert(hud->mode_refresh_x100 == hz && hud->output_refresh_x100 >= hz - 100u);
    if (std::string_view(hud->pyrowave_probe).starts_with("shadow "))
        screen.shadow_rate = std::strtod(hud->pyrowave_probe + 7, nullptr);
}
bool PyroWaveRenderer::enable_motion(bool)
{
    return screen.fault != Fault::Motion;
}
void PyroWaveRenderer::shutdown()
{
}
bool framegen::PanGpu::submit(const Estimate &)
{
    assert(!screen.leased);
    static std::array<Tile, tile_count> grid;
    grid.fill({{3, 0}, .01f, .08f, .09f, .1f, .06f, .01f});
    if (screen.fault == Fault::Regional)
        for (unsigned i = 0; i < grid.size(); ++i)
            if (i % tile_columns >= tile_columns / 2)
                grid[i].motion.x = -3;
    static std::array<uint32_t, flow_columns * flow_rows> field;
    field.fill(0);
    if (screen.fault == Fault::Regional)
        for (unsigned i = 0; i < field.size(); ++i)
            field[i] = i % flow_columns < flow_columns / 2 ? 3072u : 65536u - 3072u;
    vectors_ = field.data();
    mapped_ = grid.data();
    pending_ = true;
    return true;
}
bool framegen::PanGpu::collect(Estimate &e)
{
    if (!pending_)
        return false;
    pending_ = false;
    e.history_us = 20;
    e.search_us = 100;
    return true;
}

static void native_route(unsigned index, Fault fault, bool upscale = false, bool standalone = false)
{
    screen = {fault};
    screen.time = 1000000;
    auto *state = make_state(1, Model::SameCall, 1);
    state->stream_fps = 60;
    state->output_width = 1920;
    state->output_height = 1080;
    state->vsync_requested = 1;
    state->mode = &video_modes[index];
    const bool main10 = state->mode->ten_bit;
    state->frame_size = main10 ? 1920 * 1088 * 3 : fixture::stride;
    state->owned_frame_bytes = FRAME_SLOT_COUNT * state->frame_size;
    std::vector<uint8_t> pool(state->owned_frame_bytes);
    state->frame_memory = pool.data();
    stream_ready_frame_t item{};
    item.slot = 2;
    item.buffer = pool.data() + item.slot * state->frame_size;
    item.buffer_size = state->frame_size;
    item.pitch = main10 ? 1920 : 2048;
    item.height = 1088;
    item.frame = 1;
    item.ready_us = item.enqueue_us = item.arrival_us = monotonic_us();
    item.recovery_epoch = video_recovery_epoch.load();
    stream_presentation_mode = 1;
    stream_pacer.reset(60);
    framegen::selected = framegen::Mode::Predict;
    post::NativeSession unused;
    bool attempted = false;
    for (auto invalid : {1, 2, 3, 4, 5, 6})
    {
        state->stream_fps = invalid == 1 ? 120 : 60;
        state->vsync_requested = invalid != 2;
        state->output_width = invalid == 3 ? 3840 : 1920;
        state->mode = &video_modes[invalid == 4 ? 6 : index];
        stream_presentation_mode = invalid == 5 ? 2 : 1;
        framegen::selected = invalid == 6 ? framegen::Mode::Off : framegen::Mode::Predict;
        assert(open_post_decode(unused, *state, item, attempted) == post::OpenResult::Unavailable);
        assert(attempted == (invalid != 6));
        assert(!unused.active() && !screen.imports);
    }
    framegen::selected = framegen::Mode::Predict;
#if PROSPEROLIGHT_LSFG
    if (fault == Fault::Stale || fault == Fault::Alias || fault == Fault::NoSubmit ||
        fault == Fault::Timeout)
        framegen::selected = framegen::Mode::Lsfg;
#endif
    if (main10)
    {
#if PROSPEROLIGHT_LSFG
        framegen::selected = framegen::Mode::Lsfg;
#else
        framegen::selected = framegen::Mode::Hold;
#endif
    }
#if PROSPEROLIGHT_UPSCALE
    if (upscale)
    {
        state->output_width = 3840;
        state->output_height = 2160;
        if (standalone)
        {
            framegen::selected = framegen::Mode::Off;
            assert(prosperolight::upscaling::save({UpscaleProfile::Off}));
            assert(open_post_decode(unused, *state, item, attempted) ==
                   post::OpenResult::Unavailable);
            assert(!attempted && !screen.imports);
            assert(prosperolight::upscaling::save({UpscaleProfile::Fsr}));
            // Matching the PS5 display and Test Lab runs leave the saved filter out.
            prosperolight::upscaling::session_blocked = true;
            assert(open_post_decode(unused, *state, item, attempted) ==
                   post::OpenResult::Unavailable);
            assert(!attempted && !screen.imports);
            prosperolight::upscaling::session_blocked = false;
        }
        screen.control = standalone;
        framegen::selected = standalone ? framegen::Mode::Off : framegen::Mode::Lsfg;
    }
#endif
    publish_ready_frame(state, item);
    const auto released_before = state->frames.sequence;
    std::thread worker([&] { video_present_thread(state); });
    for (unsigned i = 0; i < 2000 && !state->presented && !connection_terminated; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    pthread_mutex_lock(&state->lock);
    state->stop_presenting = true;
    pthread_cond_broadcast(&state->wake);
    pthread_mutex_unlock(&state->lock);
    worker.join();
    assert(state->frames.count(Pool::Free) == FRAME_SLOT_COUNT);
    const bool import_failed = fault == Fault::Import || fault == Fault::Outdated;
    const bool newer = fault == Fault::Supersede || fault == Fault::Outdated;
    const bool recovered =
        fault == Fault::Submit || fault == Fault::Scanout || fault == Fault::Timeout;
    assert(state->frames.sequence == released_before + 1 + unsigned(newer || recovered));
    if (recovered)
        assert(state->not_displayed == 1 && state->present_errors == 1 &&
               !state->present_result.load());
    if (fault == Fault::Stale || fault == Fault::Alias || fault == Fault::NoSubmit)
        assert(screen.polls >= 4 && !screen.projected);
    if (newer)
        assert(state->not_displayed == 1);
#if PROSPEROLIGHT_UPSCALE
    if (standalone)
        assert(!screen.lsfg && framegen::selected == framegen::Mode::Off &&
               state->post_decode_refresh_x100 == (import_failed ? 0u : 6000u));
#endif
    assert(screen.detached == 1 && screen.imports == 1);
    assert(screen.agc_shutdown == unsigned(!import_failed));
    assert(screen.wsi_release == unsigned(!import_failed && fault != Fault::Agc));
    const bool fallback = fault == Fault::Refresh || import_failed || fault == Fault::Motion;
    assert(submits == unsigned(fallback || recovered));
    assert(screen.real == unsigned(!fallback && fault != Fault::Agc));
    const bool presented = fault == Fault::None || fault == Fault::Supersede ||
                           fault == Fault::Release || fault == Fault::Stale ||
                           fault == Fault::Alias || fault == Fault::NoSubmit;
    assert(state->post_decode_handoff_failed ==
           (fault == Fault::Release || fault == Fault::UnsafeRelease || fault == Fault::Agc));
    assert(state->presented == unsigned(fallback || recovered || presented));
    assert(state->post_decode_refresh_x100 == (presented ? (standalone ? 6000u : 12000u) : 0u));
    assert(state->latency_calls == state->presented);
    assert(bool(connection_terminated) == !state->presented);
    renderer_sync_destroy(state);
    delete state;
}

static void native_cadence(bool hevc, framegen::Mode mode, Fault fault = Fault::None,
                           bool upscale = false)
{
    screen = {fault};
    screen.simulate = true;
    screen.control = mode == framegen::Mode::Control || (upscale && fault == Fault::Refresh);
    screen.redraw = mode == framegen::Mode::Redraw;
    std::vector<uint8_t> pool(2 * fixture::stride);
    const post::Nv12Pool source{pool.data(), pool.size(), fixture::stride, 1920, 1080};
    const post::Nv12Frame surface{pool.data(), fixture::stride, 0, 2048, 1088};
    post::NativeSession session;
    assert(session.open(source, surface, hevc, false, mode, upscale ? 3840 : 1920,
                        upscale ? 2160 : 1080) == post::OpenResult::Ready);
#if PROSPEROLIGHT_LSFG
    if (screen.control)
        assert(!screen.lsfg);
#endif
    native_agc_metrics_t hud{};
    hud.vsync_enabled = 1;
    const post::NativeSession::Callbacks cb{nullptr,
                                            [] { return screen.time; },
                                            [](void *, unsigned hz, bool drain)
                                            {
#if PROSPEROLIGHT_LSFG
                                                assert(drain == screen.drained);
                                                if (drain)
                                                    screen.superseded = false;
#else
                                                assert(!drain);
#endif
                                                assert(hz == (screen.control ? 6000u : 12000u) &&
                                                       screen.leased);
                                                ++screen.paced;
                                                return screen.time;
                                            },
                                            [](void *)
                                            {
                                                assert(screen.leased);
                                                screen.leased = false;
                                                ++screen.releases;
                                            },
                                            [](void *, unsigned us)
                                            {
                                                if (screen.superseded)
                                                    return false;
                                                screen.time += us;
                                                return true;
                                            },
                                            200};
    for (int frame = 1; frame <= 150; ++frame)
    {
        const auto start = (60 + 2 * frame) * fixture::period;
        screen.time = start;
        screen.leased = true;
        screen.interrupted = frame == 105;
        screen.superseded = false;
#if PROSPEROLIGHT_LSFG
        if (screen.lsfg)
            screen.superseded = frame == 105;
#endif
        const auto prior = screen.projected;
        const bool discontinuity = frame == 120;
        const uint32_t epoch = frame >= 130 ? 1u : 0u;
        if (frame == 140)
            framegen::veto_until_us.store(start + 15000);
        post::NativeSession::Receipt real{};
        const post::NativeSession::Picture picture{
            surface, frame, uint64_t(frame) * 16667, start, start, epoch, discontinuity};
        assert(session.present(picture, hud, cb, real));
        assert(!screen.leased && screen.real == unsigned(frame) && screen.paced == unsigned(frame));
#if PROSPEROLIGHT_LSFG
        if (screen.lsfg)
        {
            const bool expect = frame >= 3 && frame != 105 && (frame < 120 || frame > 122) &&
                                (frame < 130 || frame > 132);
            assert(bool(real.midpoint_argument) == expect);
            assert(real.argument == unsigned(frame) + screen.midpoints);
            assert(real.flip_count == real.argument);
            assert(screen.drained == (frame == 105));
            assert(screen.releases == unsigned(frame));
            if (expect)
            {
                assert(real.midpoint_argument + 1 == real.argument);
                assert(real.midpoint_count == real.midpoint_argument);
                assert(real.midpoint_us >= start + 4000 && real.midpoint_us < real.submitted_us);
            }
            const auto due = start + 4000 + (expect ? fixture::period : 0);
            assert(real.shown_us >= due && real.shown_us < due + 300);
            continue;
        }
#endif
        assert(screen.releases == unsigned(frame) && real.submitted_us == start + 150);
        assert(real.refresh_x100 == (screen.control ? 6000u : 12000u));
        assert(real.shown_us >= start + 4000 && real.shown_us < start + 4300);
        assert(real.argument == unsigned(frame) + prior && real.flip_count == real.argument);
        if (frame <= 60 || screen.interrupted ||
            (!screen.redraw && (discontinuity || frame == 130 || frame == 140)))
            assert(prior == screen.projected);
        if (screen.interrupted && (mode == framegen::Mode::Predict || screen.redraw))
            assert(screen.superseded);
    }
    assert((mode == framegen::Mode::Predict || screen.redraw) ? screen.projected >= 60
                                                              : screen.projected == 0);
    if (mode == framegen::Mode::Shadow)
        assert(screen.shadow_rate > 30.0 && screen.shadow_rate <= 61.0);
    framegen::veto_until_us.store(0);
    assert(session.close() == (fault != Fault::Release));
    assert(session.close() == (fault != Fault::Release));
    if (fault == Fault::Release)
        assert(session.open(source, surface, hevc, false, mode) == post::OpenResult::Failed);
    assert(!session.active() && screen.detached == 1 && screen.wsi_release == 1);
}

// A display stall after startup must not end the stream before the native
// presenter would. Only the first picture keeps the short fallback deadline.
static void late_flip(bool first, uint64_t late, bool survives)
{
    screen = {};
    screen.simulate = true;
    screen.time = 1000000;
    std::vector<uint8_t> pool(2 * fixture::stride);
    const post::Nv12Pool source{pool.data(), pool.size(), fixture::stride, 1920, 1080};
    const post::Nv12Frame surface{pool.data(), fixture::stride, 0, 2048, 1088};
    post::NativeSession session;
    assert(session.open(source, surface, true, false, framegen::Mode::Hold) ==
           post::OpenResult::Ready);
    native_agc_metrics_t hud{};
    hud.vsync_enabled = 1;
    const post::NativeSession::Callbacks cb{nullptr,
                                            [] { return screen.time += 100; },
                                            [](void *, unsigned, bool) { return screen.time; },
                                            [](void *)
                                            {
                                                screen.leased = false;
                                                if (screen.late)
                                                    screen.due = screen.time + screen.late;
                                            },
                                            [](void *, unsigned us)
                                            {
                                                screen.time += us;
                                                return true;
                                            },
                                            200};
    const auto show = [&](int frame)
    {
        screen.leased = true;
        post::NativeSession::Receipt real{};
        const post::NativeSession::Picture picture{
            surface, frame, uint64_t(frame) * 16667, screen.time, screen.time, 0, false};
        const bool shown = session.present(picture, hud, cb, real);
        assert(shown == (real.shown_us != 0) && !screen.leased);
        return shown;
    };
    if (!first)
        assert(show(1));
    screen.late = late;
    assert(show(first ? 1 : 2) == survives && session.active() == survives);
    screen.late = 0;
    if (survives)
        assert(show(first ? 2 : 3));
    assert(session.close());
}

static void invalid_surfaces()
{
    constexpr auto stride = fixture::stride;
    std::vector<uint8_t> bytes(2 * stride);
    post::Nv12Pool pool{bytes.data(), bytes.size(), stride, 1920, 1080};
    const post::Nv12Frame good{bytes.data() + stride, stride, 1, 2048, 1088};
    assert(pool.contains(good));
    pool.hdr = true;
    assert(!pool.valid());
    pool.ten_bit = true;
    assert(!pool.contains(good));
    pool.ten_bit = pool.hdr = false;
    auto f = good;
    f.data = bytes.data(); // wrong slot
    assert(!pool.contains(f));
    f = good;
    f.bytes -= 1; // UV runs out
    assert(!pool.contains(f));
    f.bytes = stride + 1;
    assert(!pool.contains(f));
    f = good;
    f.pitch = 1921;
    assert(!pool.contains(f));
    f.pitch = 0;
    assert(!pool.contains(f));
    f.pitch = UINT32_MAX - 3;
    f.rows = UINT32_MAX - 1;
    assert(!pool.contains(f));
    f = good;
    f.rows = 1087;
    assert(!pool.contains(f));
    f = good;
    f.slot = UINT32_MAX;
    assert(!pool.contains(f));
    pool.bytes -= 1;
    assert(!pool.valid());
    pool.bytes = size_t(UINT32_MAX) + 1;
    assert(!pool.valid());
    pool.bytes = bytes.size();
    pool.base = reinterpret_cast<void *>(UINTPTR_MAX - stride);
    assert(!pool.contains(good));
    pool.base = bytes.data();
    pool.stride = 0;
    assert(!pool.contains(good));
}

static void regional_motion()
{
    using namespace prosperolight::pyrowave::probe;
    RegionalGrid threshold{};
    for (unsigned cells = 0; cells <= 24; ++cells)
    {
        threshold.cells = cells;
        assert(threshold.admitted(false) == (cells >= 8));
        assert(threshold.admitted(true) == (cells >= 5));
    }
    post::RegionalMotion fit;
    std::array<uint32_t, flow_columns * flow_rows> grid;
    grid.fill(3072u);
    Estimate e{};
    e.paired = e.scored = true;
    e.state = "local";
    e.hold_mae = .06f;
    e.interval_us = 16667;
    const auto update = [&](unsigned frame)
    {
        fit.update(e.regions, frame, e, grid.data(), 8333);
        assert(std::popcount(e.regions.mask) == int(e.regions.cells));
        return e.regions.cells;
    };
    assert(!update(1) && update(2) == 24);
    assert(e.regions.mask == 0xffffffu);
    assert(e.regions.fraction > .499f && e.regions.fraction <= .5f);
    assert(!update(4)); // ID gap
    grid.fill(65536u - 3072u);
    assert(!update(5) && update(6) == 24); // reversal
    e.normalized = true;
    assert(!update(7));
    e.normalized = false;
    assert(!update(8) && update(9) == 24);
    e.interval_us = 25000;
    assert(!update(10));
    e.interval_us = 16667;
    e.state = "static";
    assert(!update(11));
    e.state = "ambiguous";
    assert(!update(12) && update(13) == 24);
    for (unsigned i = 0; i < grid.size(); ++i)
        if (i % 2)
            grid[i] = 3072u;
    assert(!update(14) && !update(15)); // incompatible layers
    grid.fill(0);
    assert(!update(16) && !update(17)); // stop
    // Fast vertical movement confined to the right half.
    for (unsigned i = 0; i < grid.size(); ++i)
        if (i % flow_columns >= flow_columns / 2)
            grid[i] = 14336u << 16;
    e.interval_us = 17778;
    assert(!update(18) && update(19) == 12);
    assert(e.regions.mask == 0xe38e38u && e.regions.fraction < .47f);
    fit.update(e.regions, 20, e, nullptr, 8333);
    assert(!e.regions.cells && !e.regions.mask);
    grid.fill(0);
    for (unsigned i = 0; i < 8; ++i)
        grid[i] = 10240;
    assert(!update(21) && !update(22)); // insufficient local support
}

static void native_dispatch()
{
    invalid_surfaces();
    regional_motion();
    // Keep these short runs out of the traces checked by test_post_decode.py.
    strcpy(storage::g_paths.performance, "unsaved");
#if PROSPEROLIGHT_UPSCALE
    strcpy(storage::g_paths.config, "./config.bin");
    for (unsigned codec : {0u, 3u, 6u, 12u})
    {
        native_route(codec, Fault::None, true);
        native_route(codec, Fault::None, true, true);
        // The fake AGC output covers native fallback for the 8-bit modes only.
        if (codec < 6)
            native_route(codec, Fault::Outdated, true, true);
    }
    for (bool hevc : {false, true})
    {
        native_cadence(hevc, framegen::Mode::Lsfg, Fault::None, true);
        native_cadence(hevc, framegen::Mode::Lsfg, Fault::Refresh, true);
    }
#endif
    late_flip(true, 60000, true);
    late_flip(true, 200000, false);
    late_flip(false, 200000, true);
    late_flip(false, 450000, true);
    late_flip(false, 600000, false);
    strcpy(storage::g_paths.performance, ".");
    native_route(6, Fault::None);  // HEVC HDR10
    native_route(12, Fault::None); // HEVC Main10 SDR
    for (auto codec : {0u, 3u})
        for (auto fault :
             {Fault::None, Fault::Import, Fault::Outdated, Fault::Agc, Fault::Refresh,
              Fault::Motion, Fault::Submit, Fault::Scanout, Fault::Supersede, Fault::Release,
              Fault::Stale, Fault::Alias, Fault::NoSubmit, Fault::Timeout, Fault::UnsafeRelease})
            native_route(codec, fault);
    for (bool hevc : {false, true})
        for (auto mode : {framegen::Mode::Control, framegen::Mode::Hold, framegen::Mode::Redraw})
            native_cadence(hevc, mode);
#if PROSPEROLIGHT_LSFG
    for (bool hevc : {false, true})
    {
        for (unsigned i = 0; i < 3; ++i)
            native_cadence(hevc, framegen::Mode::Lsfg);
        native_cadence(hevc, framegen::Mode::Lsfg, Fault::Motion);
    }
#endif
    native_cadence(false, framegen::Mode::Predict, Fault::Regional);
    native_cadence(false, framegen::Mode::Shadow, Fault::Regional);
    native_cadence(false, framegen::Mode::Predict);
    native_cadence(true, framegen::Mode::Shadow);
    native_cadence(true, framegen::Mode::Predict, Fault::Release);
    framegen::selected = framegen::Mode::Off;
    stream_presentation_mode = 0;
    puts("NV12 native worker, both codecs, fallback, real flip and cancellation checks passed");
}
