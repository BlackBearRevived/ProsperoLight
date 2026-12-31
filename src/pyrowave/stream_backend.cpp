#include "auto_bitrate.hpp"
#include "app_storage.hpp"
#include "display_wait.hpp"
#include "refresh_wait.hpp"
#include "frame_cadence.hpp"
#include "frame_pacing.hpp"
#include "ps5_pacing_feedback.hpp"
#include "scanout_trace.hpp"
#if PROSPEROLIGHT_TEST_LAB
#include "test_lab_output_evidence.hpp"
#include "test_lab_lifecycle.hpp"
#endif
#include "pacing_decision_trace.hpp"
#include "presentation_preferences.hpp"
#include "lan_http_report.hpp"
#include <cstdio>
#include <new>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "bitrate_suggestion.hpp"
#include "native_agc_present.hpp"
#include "stream_overlay.hpp"

#include "stream_backend.hpp"
#include "video/ps5_presentation_stats.hpp"
#include "video/pyrowave_video_backend.hpp"
#if PROSPEROLIGHT_PYROWAVE_PROBE
#include "post_decode_stage.hpp"
#endif
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <exception>
#include <mutex>
#include <pthread.h>

#ifndef PROSPEROLIGHT_FLIP_POLL_US
#define PROSPEROLIGHT_FLIP_POLL_US 200
#endif
static_assert(PROSPEROLIGHT_FLIP_POLL_US >= 100 && PROSPEROLIGHT_FLIP_POLL_US <= 2000,
              "Scanout polling must match the native presentation bounds");

// How often Unpaced asks for a display image, and looks for finished GPU work,
// while a new frame can still wake it at once.
static constexpr unsigned kDisplayPollUs = 200, kCompletionPollUs = 100;

extern "C" int wsi_ps5_release_videoout(void);
namespace prosperolight::pyrowave
{
namespace
{
unsigned selected_pacing = 0, selected_vrr_profile = 1;
// Frame payload for submit(), which runs on the UDP receive thread. Unlike
// std::vector::resize(), the storage is not zero-filled before every byte is
// overwritten, and a failed allocation is reported instead of thrown through
// moonlight-common-c's C callback.
class FrameBytes
{
  public:
    bool resize(size_t bytes) noexcept
    {
        data_.reset(new (std::nothrow) uint8_t[bytes]);
        size_ = data_ ? bytes : 0;
        return data_ != nullptr;
    }
    uint8_t *data() noexcept
    {
        return data_.get();
    }
    const uint8_t *data() const noexcept
    {
        return data_.get();
    }
    size_t size() const noexcept
    {
        return size_;
    }

  private:
    std::unique_ptr<uint8_t[]> data_;
    size_t size_{};
};
struct Frame
{
    FrameBytes bytes;
    std::vector<PyroWaveFraming::Segment> segments;
    uint64_t presentation_us{}, receive_us{}, enqueue_us{}, queued_us{};
#if PROSPEROLIGHT_PYROWAVE_PROBE
    uint64_t callback_us{}, host_us{}, entered_us{}, copied_us{};
    unsigned payload_bytes{};
#endif
    uint64_t capture_host_us{};
    uint32_t rtp_timestamp{};
    uint16_t critical{}, host_tenths_ms{};
    int number{};
};
struct Session
{
    std::mutex mutex;
    std::condition_variable wake;

    std::deque<Frame> queue;
    PacingDecisionTrace decisions{"pyrowave", selected_pacing};
    bool running{}, started{};
    pthread_t worker{};
    unsigned width{}, height{}, fps{};
    bool chroma444{}, hdr{}, ten_bit{}; // ten bits without HDR is 10-bit SDR
#if PROSPEROLIGHT_PYROWAVE_PROBE
    probe::Mode probe_mode{probe::Mode::Off};
    bool motion_available{};
#endif
    std::unique_ptr<VulkanContext> context;
    std::unique_ptr<PyroWaveVideoBackend> backend;
    std::atomic<uint64_t> incoming{0}, decoded{0}, shown{0}, stale{0}, partial{0}, rejected{0},
        losses{0}, bytes{0};
    std::atomic<uint64_t> rtp_packets{0}, fec_recovered{0}, fec_failed{0}, invalid_packets{0};
    std::atomic<uint64_t> tail_lost{0}; // frames delivered without their last packets
    // Newest host frame number seen, lost frames included; -1 before the first frame.
    std::atomic<int64_t> last_frame_number{-1};
    std::atomic<uint64_t> missing{0}; // frames that never arrived, from gaps in the numbers
    moonlight::StreamTally tally;     // worker only
    moonlight::CaptureLatency capture_latency; // worker, then cleanup() once it has joined
    uint32_t host_latency_frames{}, host_latency_min_tenths_ms{}, host_latency_max_tenths_ms{};
    uint64_t host_latency_total_tenths_ms{};
    size_t high_water{};
    // Receive-thread time per queued frame, and frames dropped for lack of memory.
    std::atomic<uint64_t> submit_total_us{0}, submit_max_us{0}, allocation_failures{0};
};
std::unique_ptr<Session> session;
moonlight_stream_tally_t last_tally{};
void (*error_callback)(int) = nullptr;
std::atomic<uint64_t> presented_count{0};
std::atomic<uint64_t> confirmed_unique_count{0};
std::atomic<bool> hdr_active{false}, hdr_known{false}, requested_hdr{false};
// moonlight-common-c queries this on its UDP receiver, not the renderer.
// A single atomic deadline snapshot prevents lock inversion with the queue.
moonlight::Ps5ReceiveDeadline receive_deadline;
uint64_t pyrowave_receive_deadline(uint32_t rtp)
{
    return receive_deadline.lookup(rtp, LiGetMicroseconds());
}
bool selected_vsync = true, selected_tv_safe = true, selected_hdr = false;
unsigned selected_output_width = 3840, selected_output_height = 2160;
std::mutex error_mutex;
char last_error[192]{};
void record_error(const char *reason)
{
    std::lock_guard<std::mutex> lock(error_mutex);
    snprintf(last_error, sizeof(last_error), "%s", reason);
}
uint64_t now_us()
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000000 + t.tv_nsec / 1000;
}

// Worker-owned bounded trace: allocate once, export only when the worker exits.
// VideoOut count observations are not hardware scanout timestamps.
struct OutputTrace
{
    struct Sample
    {
        int frame;
        uint64_t pts, ready, submit, observed, flips;
    };
    static constexpr size_t capacity = 32768;
    std::unique_ptr<Sample[]> samples;
    size_t count{}, omitted{}, next{};
    moonlight::FramePacing &pacer;
    moonlight::VrrRepeatPolicy &vrr;
    unsigned mode, fps;
    OutputTrace(moonlight::FramePacing &p, moonlight::VrrRepeatPolicy &v, unsigned m, unsigned f)
        : pacer(p), vrr(v), mode(m), fps(f)
    {
        if (prosperolight_logs_enabled())
            samples.reset(new (std::nothrow) Sample[capacity]);
    }
    void append(const Sample &sample)
    {
        if (!samples)
            return;
        samples[next] = sample;
        next = (next + 1) % capacity;
        if (count == capacity)
            ++omitted;
        else
            ++count;
    }
    ~OutputTrace()
    {
        if (ps5_vrr_output_active())
            log_line(
                "PyroWave VRR scheduler: period_us=%llu pictures=%llu repeats=%llu "
                "wait_us=%llu late_max_us=%llu submission_gap_max_us=%llu source_fps=%u "
                "repeat_factor=%u interval_us=%llu profile=%u vrr_reserve_us=%llu "
                "feedback_misses=%llu feedback_ambiguous=%llu feedback_epochs=%llu",
                (unsigned long long)vrr.period(), (unsigned long long)vrr.stats.pictures,
                (unsigned long long)vrr.stats.repeats, (unsigned long long)vrr.stats.wait_total_us,
                (unsigned long long)vrr.stats.late_max_us, (unsigned long long)vrr.stats.gap_max_us,
                vrr.source_rate(), vrr.repeat_factor(), (unsigned long long)vrr.interval(),
                selected_vrr_profile, (unsigned long long)vrr.playout_reserve_us(),
                (unsigned long long)vrr.feedback_misses(),
                (unsigned long long)vrr.feedback_ambiguous(),
                (unsigned long long)vrr.feedback_epoch_resets());
        else
            log_line("PyroWave pacing result: mode=%u period_us=%llu reserve_us=%llu "
                     "submissions=%llu "
                     "misses=%llu resets=%llu late_max_us=%llu spacing_error_max_us=%llu",
                     mode, (unsigned long long)pacer.stats.period_us,
                     (unsigned long long)pacer.stats.reserve_us,
                     (unsigned long long)pacer.stats.submissions,
                     (unsigned long long)pacer.stats.misses, (unsigned long long)pacer.stats.resets,
                     (unsigned long long)pacer.stats.late_max_us,
                     (unsigned long long)pacer.stats.spacing_error_max_us);
        if (!samples || !prosperolight_logs_enabled())
            return;
        char temporary[176], destination[176];
        snprintf(destination, sizeof(destination), "%s/pyrowave-output-mode%u.csv",
                 storage::paths().performance, mode);
        snprintf(temporary, sizeof(temporary), "%s.tmp", destination);
        FILE *file = fopen(temporary, "w");
        if (!file)
            return;
        bool ok = fprintf(file,
                          "# mode=%u,fps=%u,count=%zu,omitted=%zu\n"
                          "frame,pts_us,ready_us,submit_us,observed_us,flip_count\n",
                          mode, fps, count, omitted) > 0;
        for (size_t i = 0; ok && i < count; ++i)
        {
            const auto &v = samples[(count == capacity ? next + i : i) % capacity];
            ok = fprintf(file, "%d,%llu,%llu,%llu,%llu,%llu\n", v.frame, (unsigned long long)v.pts,
                         (unsigned long long)v.ready, (unsigned long long)v.submit,
                         (unsigned long long)v.observed, (unsigned long long)v.flips) > 0;
        }
        if (fclose(file) != 0)
            ok = false;
        if (!ok || rename(temporary, destination) != 0)
            remove(temporary);
    }
};

// Issue #255: measured only with diagnostic logs on, and reported when the worker ends.
struct RefreshWaitReport
{
    moonlight::RefreshWait wait;
    unsigned mode;
    PresentationStats read()
    {
        const uint64_t before = now_us();
        const auto output = ps5_presentation_stats();
        if (output.available && output.vblank_available)
            wait.observe(output.shown, output.vblanks, before, now_us());
        return output;
    }
    ~RefreshWaitReport()
    {
        char text[512];
        if (wait.describe(text, sizeof(text), "pyrowave", mode))
            log_line("%s", text);
    }
};

struct PacingWait
{
    Session *session;
    moonlight::FramePacing *pacer;
    const Frame *frame;
    unsigned mode;
    uint32_t refresh;
    uint64_t ready_us{}, submit_us{};
    moonlight::VrrRepeatPolicy *vrr{};
    uint64_t previous_request{};
    bool successor_queued{};
    uint64_t frame_queue_age_us{};
    uint64_t frame_queued_us{};
    uint64_t frame_dequeued_us{};
    moonlight::Ps5ReadinessEstimator *readiness{};
    bool repeat{};
    bool yield_midpoint{};
    bool cancelled{}; // Stop requested after acquiring swapchain image.
    void (*observe_output)(void *, const PresentationStats &, uint64_t){};
    void *observation_context{};
    uint64_t minimum_deadline{};
    uint64_t source_cap_us{10000}, target_us{};
#if PROSPEROLIGHT_PYROWAVE_PROBE
    probe::SlotClock *phase{};
    bool phase_trim{};
    uint64_t planned_real{};
#endif
};

bool admit_idle_repeat(void *context)
{
    auto &wait = *static_cast<PacingWait *>(context);
    auto &s = *wait.session;
    std::lock_guard<std::mutex> lock(s.mutex);
    const bool admitted = s.running && s.queue.empty();
    if (!admitted)
        s.decisions.record(0, 0, now_us(), wait.minimum_deadline, "repeat-superseded");
    return admitted;
}

#if PROSPEROLIGHT_PYROWAVE_PROBE
// This draw uses the same decoded planes and HUD. It has no source-clock
// target, receive deadline, decode, or contribution to the real-frame pacer.
const char *draw_probe(Session &s, probe::Sample &sample, uint64_t latest_start)
{
    return postdecode::Stage::draw(*s.backend, s.probe_mode, sample, latest_start, now_us,
                                   [&]
                                   {
                                       std::unique_lock<std::mutex> lock(s.mutex, std::try_to_lock);
                                       return lock && s.running && s.queue.empty();
                                   });
}
#endif

void wait_prepared_frame(void *context)
{
    auto &wait = *static_cast<PacingWait *>(context);
    auto &s = *wait.session;
    const uint64_t started = now_us();
    wait.ready_us = started;
    // Paced modes observe GPU-prepared service. Unpaced does not wait for
    // this fence, so its callback is not readiness evidence.
    if (wait.mode != 0 && !wait.repeat && wait.readiness && wait.frame_dequeued_us)
        wait.readiness->observe(wait.frame_dequeued_us, started);
    if (wait.mode == 0)
    {
        wait.submit_us = started;
        return;
    }
    if (!wait.repeat && ps5_vrr_output_active())
    {
        // GPU prepared fence has completed; this is true presentation
        // readiness. Decoder ingress/packet arrival is not GPU readiness.
        wait.vrr->observe_readiness(wait.frame->presentation_us, started,
                                    uint32_t(wait.frame->number));
        // Capture freshly queued successors at the actual decision point,
        // rather than using the queue snapshot before GPU preparation.
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            wait.successor_queued = !s.queue.empty();
        }
        if (wait.frame_queued_us && started > wait.frame_queued_us)
            wait.frame_queue_age_us = started - wait.frame_queued_us;
    }
    const uint64_t display_period = wait.refresh ? UINT64_C(100000000) / wait.refresh : 0;
    const uint64_t nominal = wait.pacer->stats.period_us;
    const uint64_t matched =
        display_period ? std::max<uint64_t>(1, (nominal + display_period / 2) / display_period) *
                             display_period
                       : nominal;
    const uint64_t mismatch = matched > nominal ? matched - nominal : nominal - matched;
    const bool fractional_fixed = selected_vsync && display_period && mismatch > nominal / 100;
    uint64_t flip_anchor = 0;
    if (ps5_vrr_output_active() || fractional_fixed)
    {
        // A ready source image replaces the next repeat slot. Retire the
        // previous scanout first; a GPU fence cannot establish this floor.
        for (;;)
        {
            const auto output = ps5_presentation_stats();
            if (!output.available)
                fail("Paced scanout counters unavailable");
            const uint64_t observed = now_us();
            if (wait.observe_output)
                wait.observe_output(wait.observation_context, output, observed);
            wait.vrr->scanned(output.flip_count, observed);
            if (!wait.previous_request ||
                moonlight::idle_repeat_ready(wait.previous_request, output.shown, output.available))
            {
                flip_anchor = now_us();
                break;
            }
            {
                std::unique_lock<std::mutex> lock(s.mutex);
                if (!s.running)
                    return;
                s.wake.wait_for(lock, std::chrono::microseconds(PROSPEROLIGHT_FLIP_POLL_US),
                                [&] { return !s.running; });
            }
            if (now_us() - started > 100000)
                fail("Paced previous scanout did not complete within 100ms");
        }
    }
    // VRR has ONE admission clock for fresh pictures and repeats. Applying
    // the fixed/source pacer as well can postpone a prepared picture after a
    // repeat and create an additional 30-50 ms transition gap.
    const uint64_t pacing_deadline =
        ps5_vrr_output_active()
            ? (wait.repeat ? wait.minimum_deadline
                           : wait.vrr->picture_target(now_us(), wait.successor_queued,
                                                      wait.frame_queue_age_us))
            : wait.pacer->target(
                  wait.frame->number, wait.frame->presentation_us, started,
                  selected_vsync ? wait.refresh : 0, fractional_fixed ? flip_anchor : 0, 0,
                  // Fixed HFR: learn a bounded renderer lead
                  // rather than always assuming exactly 1 ms.
                  wait.readiness
                      ? std::clamp<uint64_t>(wait.readiness->percentile_us() / 4, 250, 2000)
                      : 1000,
                  wait.source_cap_us, wait.yield_midpoint);
    const uint64_t deadline = std::max(pacing_deadline, wait.minimum_deadline);
    wait.target_us = deadline;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    if (wait.phase)
        wait.planned_real = wait.phase->first_possible(deadline, display_period);
#endif
    if (!wait.repeat && wait.frame && wait.readiness)
    {
        // Convert the PS5 CLOCK_MONOTONIC target to LiGetMicroseconds time
        // right here. The existing patched common-c callback will only
        // shorten an already incomplete *noncritical* PyroWave frame.
        const uint64_t sampled_mono = now_us();
        const uint64_t sampled_li = LiGetMicroseconds();
        receive_deadline.publish(wait.frame->rtp_timestamp, deadline, sampled_mono, sampled_li,
                                 wait.readiness->percentile_us(), true);
    }
    s.decisions.record(wait.frame->number, wait.frame->presentation_us, now_us(), deadline,
                       wait.repeat ? "repeat-target" : "target");
    std::unique_lock<std::mutex> lock(s.mutex);
    while (s.running)
    {
        const uint64_t current = now_us();
        if (current >= deadline)
            break;
        const uint64_t remaining = deadline - current;
        const uint64_t lead = wait.pacer->wake_lead_us();
        if (remaining > lead)
            s.wake.wait_for(lock,
                            std::chrono::microseconds(std::min<uint64_t>(remaining - lead, 1000)),
                            [&] { return !s.running; });
        else
        {
            lock.unlock();
            while (now_us() < deadline)
                __builtin_ia32_pause();
            lock.lock();
        }
    }
    if (!s.running)
    {
        // The Vulkan renderer already acquired a swapchain image. The caller
        // must still present/drain it before destroying its semaphores; do not
        // report that abandoned deadline as a successful unique frame.
        wait.cancelled = true;
        return;
    }
    const uint64_t submitted = now_us();
    s.decisions.record(wait.frame->number, wait.frame->presentation_us, submitted, deadline,
                       wait.repeat ? "repeat-submit" : "submit");
    wait.submit_us = submitted;
    if (ps5_vrr_output_active())
        wait.vrr->waited(started, deadline, submitted);
    else
        wait.pacer->submitted(deadline, submitted, submitted - started);
}

void *worker(void *)
{
    // Initialization and this worker use the single Granite index serially.
    // Without registration Granite logs and flushes stderr on each decode.
    Util::register_thread_index(0);
    auto &s = *session;
    moonlight::FramePacing pacer;
    moonlight::SourceTimestamp source_clock;
    const unsigned mode = selected_pacing;
    const uint32_t selected_refresh_x100 =
        static_cast<uint32_t>(s.backend->refresh_hz() * 100 + 0.5);
    pacer.reset(s.fps);
    const bool paced = mode != 0;
    moonlight::VrrRepeatPolicy vrr_repeats;
    vrr_repeats.reset(s.fps);
    vrr_repeats.configure(selected_vrr_profile, selected_refresh_x100);
    const unsigned vrr_options = mode == 2 ? moonlight::vrr_options() : 0u;
    vrr_repeats.set_repeat_near_floor((vrr_options & moonlight::kVrrOptionRepeatNearFloor) != 0);
    // Experimental (issue #93): repeat by flipping the shown buffer again. A
    // hard WSI refusal turns it off for the session and re-rendering resumes.
    bool reflip_repeats = (vrr_options & moonlight::kVrrOptionReflipRepeats) != 0;
    uint64_t reflip_refusals = 0;
    const bool immediate_flips = (vrr_options & moonlight::kVrrOptionImmediateFlips) != 0;
    log_line("PyroWave VRR options: reflip_repeats=%d repeat_near_floor=%d immediate_flips=%d",
             reflip_repeats ? 1 : 0, vrr_repeats.repeat_near_floor() ? 1 : 0,
             immediate_flips ? 1 : 0);
    moonlight::VrrPreparationLead preparation_lead;
    moonlight::Ps5ReadinessEstimator readiness;
    unsigned cadence_rate = s.fps, cadence_copies = vrr_repeats.repeat_factor();
    OutputTrace trace(pacer, vrr_repeats, mode, s.fps);
    ScanoutTrace scanout_trace("pyrowave", mode);
    uint64_t repeat_argument = 0;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    const auto extent = s.backend->output_extent();
    if (s.probe_mode != probe::Mode::Off &&
        (ps5_vrr_output_active() || extent.width != selected_output_width ||
         extent.height != selected_output_height))
    {
        log_line("PyroWave probe disabled: variable output or fallback resolution");
        s.probe_mode = probe::Mode::Off;
    }
    postdecode::Stage generation(s.probe_mode, selected_refresh_x100, s.width, s.height, extent,
                                 s.hdr, s.chroma444, "pyrowave", s.ten_bit);
    auto &probe_trace = generation.trace;
    auto &arrivals = generation.arrivals;
    auto &phase = generation.phase;
    unsigned measured_refresh_x100 = 0;
#endif
    log_line("PyroWave pacing: mode=%u requested_fps=%u selected_refresh_x100=%u "
             "source_clock=1 variable_output=%u flip_poll_us=%u",
             mode, s.fps, selected_refresh_x100, ps5_vrr_output_active() ? 1u : 0u,
             unsigned(PROSPEROLIGHT_FLIP_POLL_US));
    uint64_t last = now_us(), incoming = 0, decoded = 0, shown = 0, bytes = 0, stale = 0;
    int64_t frame_number = -1;
    double decode_ms = 0, render_ms = 0, render_max_ms = 0, present_wait_ms = 0,
           present_wait_max_ms = 0;
    uint64_t samples = 0, gpu_samples = 0, unique_presented = 0, prior_unique_presented = 0;
    CompletedPicture last_completed{};
    uint64_t reassembly_us = 0, reassembly_max_us = 0, reassembly_count = 0;
    uint64_t queue_age_us = 0, queue_age_max_us = 0, queue_age_count = 0;
    moonlight::BandwidthWindow bandwidth;
    moonlight::RateWindow packet_rate;
    // The overlay's Loss row covers the last minute; the session summary keeps the totals.
    moonlight::RecentCount recent_lost, recent_fec_recovered, recent_fec_failed, recent_invalid;
    // The Drops row's PyroWave counts cover the same minute.
    moonlight::RecentCount recent_partial, recent_rejected, recent_flip_errors;
    uint64_t graph_latency_us = 0;
    native_agc_metrics_t initial_hud{};
    initial_hud.video_codec = 2;
    initial_hud.output_refresh_x100 = selected_refresh_x100;
    initial_hud.stream_width = s.width;
    initial_hud.stream_height = s.height;
    initial_hud.pacing_mode = mode;
    initial_hud.vrr_api_active = ps5_vrr_output_active();
    initial_hud.vsync_enabled = selected_vsync;
    initial_hud.bit_depth = s.ten_bit ? 10u : 8u;
    initial_hud.chroma_444 = s.chroma444 ? 1u : 0u;
    s.backend->update_hud(&initial_hud, native_agc_hud_enabled() != 0);

    // Unpaced does not learn when its GPU work ends, and frame generation adds pictures.
    RefreshWaitReport refresh_wait{{}, mode};
    bool real_pictures_only = true;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    real_pictures_only = s.probe_mode == probe::Mode::Off;
#endif
    refresh_wait.wait.configure(prosperolight_logs_enabled() && paced && selected_vsync &&
                                    !ps5_vrr_output_active() && real_pictures_only,
                                s.fps, selected_refresh_x100, 1000);

    auto counters = ps5_presentation_stats();
    uint64_t vblanks = counters.vblanks;
    bool refresh_reported = false;
    unsigned windows = 0, flip_mode_windows = 0;
    uint64_t stall_count = 0, last_stall_log = 0;
    uint64_t last_scanout_us = 0, last_picture_us = 0, repeated = 0;
    uint64_t last_observed_picture = 0;
    // Hold at most one unique frame for confirmed-flip feedback. If several
    // frames arrive before a poll, skip evidence instead of assigning a
    // wrong display time to earlier pictures.
    struct PendingFeedback
    {
        bool valid{};
        uint32_t number{};
        uint64_t pts{}, ready{}, requested_argument{}, requested_at_us{};
    } pending_feedback;
    // The capture-to-display delay (#254), on this thread's clock.
    moonlight::CaptureFlips capture_flips;
    s.capture_latency.negotiated = LiIsCaptureTimingEnabled();
#if PROSPEROLIGHT_TEST_LAB
    prosperolight::test_lab::OutputEvidence test_output_evidence;
#endif
    const auto observe_feedback = [&](const auto &output)
    {
        if (output.available)
            capture_flips.observe(output.shown, now_us(), s.capture_latency);
#if PROSPEROLIGHT_TEST_LAB
        if (output.available && test_output_evidence.observe(output.shown, output.flip_count))
            confirmed_unique_count.fetch_add(1, std::memory_order_relaxed);
#endif
        if (output.available && pending_feedback.valid &&
            output.shown == pending_feedback.requested_argument)
        {
            vrr_repeats.observe_output_feedback(
                pending_feedback.number, pending_feedback.pts, pending_feedback.ready, now_us(),
                ps5_vrr_output_active(), pending_feedback.requested_at_us);
            pending_feedback.valid = false;
        }
    };
    const auto record_output = [&](const PresentationStats &output, uint64_t observed)
    {
#if PROSPEROLIGHT_TEST_LAB
        if (output.available && test_output_evidence.observe(output.shown, output.flip_count))
            confirmed_unique_count.fetch_add(1, std::memory_order_relaxed);
#endif
        if (!output.available)
            return;
        capture_flips.observe(output.shown, observed, s.capture_latency);
        scanout_trace.observe(output.flip_count, output.shown, observed,
                              output.shown == repeat_argument);
        // The same worker owns feedback during all previous-flip polls.
        if (pending_feedback.valid && output.shown == pending_feedback.requested_argument)
        {
            vrr_repeats.observe_output_feedback(
                pending_feedback.number, pending_feedback.pts, pending_feedback.ready, observed,
                ps5_vrr_output_active(), pending_feedback.requested_at_us);
            pending_feedback.valid = false;
        }
    };
    const auto record_poll = [](void *context, const PresentationStats &output, uint64_t observed)
    { (*static_cast<const decltype(record_output) *>(context))(output, observed); };
    // GPU times arrive when a picture is finished; Unpaced does not wait for that.
    const auto collect_completed = [&]
    {
        CompletedPicture picture;
        while (s.backend->completed(picture))
        {
            const double busy_ms = picture.decode_ms + picture.render_ms;
            // The GPU's own busy time is in the target column (#93).
            s.decisions.record(picture.frame, picture.source_us, picture.observed_us,
                               uint64_t(busy_ms * 1000.0), "gpu-ready");
            decode_ms += picture.decode_ms;
            render_ms += picture.render_ms;
            render_max_ms = std::max(render_max_ms, picture.render_ms);
            ++gpu_samples;
            last_completed = picture;
            if (!paced)
                capture_flips.ready(picture.frame, picture.observed_us,
                                    uint64_t(picture.decode_ms * 1000.0));
        }
    };
    bool repeating = false;
    moonlight::RepeatRetryPolicy repeat_retry;
    uint64_t skipped_repeats = 0;
    try
    {
        for (;;)
        {
            const uint64_t iteration_started = now_us();
            Frame frame;
            {
                std::unique_lock<std::mutex> lock(s.mutex);
                while (s.running && s.queue.empty())
                {
                    if (s.backend->completion_pending())
                    {
                        lock.unlock();
                        collect_completed();
                        lock.lock();
                        if (s.backend->completion_pending())
                            s.wake.wait_for(lock, std::chrono::microseconds(kCompletionPollUs),
                                            [&] { return !s.running || !s.queue.empty(); });
                        continue;
                    }
                    // Only a measured picture is watched until its flip. A new frame
                    // still wakes this wait at once.
                    if (!ps5_vrr_output_active() && capture_flips.waiting(now_us()))
                    {
                        observe_feedback(refresh_wait.read());
                        s.wake.wait_for(lock, std::chrono::microseconds(PROSPEROLIGHT_FLIP_POLL_US),
                                        [&] { return !s.running || !s.queue.empty(); });
                        continue;
                    }
                    // A fixed-refresh television holds the last picture by itself.
                    if (!last_scanout_us || !ps5_vrr_output_active())
                    {
                        const auto awake = [&] { return !s.running || !s.queue.empty(); };
                        const uint64_t current = now_us();
                        const uint64_t read_at = refresh_wait.wait.next_read(current);
                        if (!read_at)
                            s.wake.wait(lock, awake);
                        else if (!s.wake.wait_for(
                                     lock, std::chrono::microseconds(read_at - current), awake))
                            refresh_wait.read();
                        continue;
                    }
                    // vkQueuePresent/GPU fences are not display completion.
                    // Observe the last WSI flip argument before scheduling an
                    // idle repeat; queued source frames must drain first.
                    const auto output = ps5_presentation_stats();
                    observe_feedback(output);
                    if (output.available)
                        scanout_trace.observe(output.flip_count, output.shown, now_us(),
                                              output.shown == repeat_argument);
                    if (output.available && output.shown != last_observed_picture)
                    {
                        last_observed_picture = output.shown;
                        last_scanout_us = now_us();
                        vrr_repeats.scanned(output.flip_count, last_scanout_us);
                    }
                    if (!moonlight::idle_repeat_ready(s.backend->requested(), output.shown,
                                                      output.available))
                    {
                        s.wake.wait_for(lock, std::chrono::microseconds(PROSPEROLIGHT_FLIP_POLL_US),
                                        [&] { return !s.running || !s.queue.empty(); });
                        continue;
                    }
                    const uint64_t idle_delay = moonlight::idle_scanout_delay_us(
                        s.fps, selected_refresh_x100, ps5_vrr_output_active(), repeating);
                    const uint64_t repeat_deadline = repeat_retry.deadline(
                        ps5_vrr_output_active() ? vrr_repeats.idle_deadline()
                                                : last_scanout_us + idle_delay);
                    const uint64_t current = now_us();
                    // Prepare retained planes before their display slot, just like a
                    // fresh picture. GPU preparation must not shift repeat flips.
                    const uint64_t lead =
                        std::max<uint64_t>(preparation_lead.lead_us(),
                                           std::min<uint64_t>(6000, readiness.percentile_us() / 2));
                    // Normal motion: do not acquire an optional duplicate
                    // early and wait while a fresh frame arrives. Sparse/LFC
                    // output retains its preparation lead for regular repeats.
                    // A re-flip renders nothing, so it needs no preparation lead.
                    const uint64_t repeat_lead =
                        !reflip_repeats && vrr_repeats.compensating() ? lead : 0;
                    const uint64_t prepare_deadline = repeat_deadline > repeat_lead
                                                          ? repeat_deadline - repeat_lead
                                                          : repeat_deadline;
                    if (current < prepare_deadline)
                    {
                        s.wake.wait_for(lock, std::chrono::microseconds(prepare_deadline - current),
                                        [&] { return !s.running || !s.queue.empty(); });
                        continue;
                    }
                    if (reflip_repeats)
                    {
                        lock.unlock();
                        const uint64_t submit_us = now_us();
                        const int flipped = s.backend->repeat_flip();
                        if (flipped > 0)
                        {
                            repeat_retry.succeeded();
                            repeat_argument = s.backend->requested();
                            last_scanout_us = submit_us;
                            s.decisions.record(0, 0, submit_us, repeat_deadline, "repeat-flip");
                            vrr_repeats.repeated(submit_us);
                            repeating = true;
                            statistics_graphs::history.repeated = true;
                            ++repeated;
                            if (repeated == 1 || repeated % 600 == 0)
                                log_line("PyroWave scanout re-flip: count=%llu interval_us=%llu "
                                         "compensation=%d near_floor=%d",
                                         (unsigned long long)repeated,
                                         (unsigned long long)vrr_repeats.interval(),
                                         vrr_repeats.compensating(),
                                         vrr_repeats.repeat_near_floor());
                        }
                        else
                        {
                            ++reflip_refusals;
                            // -2: a present is queued or the last flip is not
                            // shown yet; try again. Anything else: re-render.
                            if (flipped != -2)
                                reflip_repeats = false;
                            else
                                repeat_retry.failed(now_us());
                            if (reflip_refusals == 1 || reflip_repeats == false ||
                                reflip_refusals % 240 == 0)
                                log_line("PyroWave re-flip refused: rc=%d refusals=%llu "
                                         "fallback_render=%d",
                                         flipped, (unsigned long long)reflip_refusals,
                                         reflip_repeats ? 0 : 1);
                        }
                        lock.lock();
                        continue;
                    }
                    lock.unlock();
                    // Re-render retained decoded planes, never re-decode the
                    // compressed frame or acquire a decoder/network slot.
                    Frame retained{};
                    PacingWait repeat_wait{&s, &pacer, &retained, mode, selected_refresh_x100};
                    repeat_wait.observe_output = record_poll;
                    repeat_wait.observation_context =
                        const_cast<void *>(static_cast<const void *>(&record_output));
                    repeat_wait.repeat = true;
                    repeat_wait.minimum_deadline = repeat_deadline;
                    repeat_wait.vrr = &vrr_repeats;
                    repeat_wait.previous_request = s.backend->requested();
                    repeat_wait.readiness = &readiness;
                    s.backend->update_hud(nullptr, native_agc_hud_enabled() != 0);
                    const auto repeated_timing = s.backend->present(
                        wait_prepared_frame, &repeat_wait, true, true, admit_idle_repeat);
                    if (repeat_wait.cancelled)
                    {
                        lock.lock();
                        break; // Acquired image drained by backend; stop the worker.
                    }
                    if (repeated_timing.repeat_superseded)
                    {
                        lock.lock();
                        continue; // Fresh source wins; no WSI failure/backoff.
                    }
                    if (repeated_timing.repeat_skipped)
                    {
                        ++skipped_repeats;
                        repeat_retry.failed(now_us());
                        if (skipped_repeats == 1 || skipped_repeats % 240 == 0)
                            log_line("PyroWave repeat deferred: swapchain-not-ready "
                                     "skipped=%llu retry_level=%u",
                                     (unsigned long long)skipped_repeats, repeat_retry.failures());
                        s.decisions.record(0, 0, now_us(), repeat_deadline, "repeat-skipped");
                        lock.lock();
                        continue;
                    }
                    preparation_lead.observe(uint64_t(
                        std::max(0.0, repeated_timing.acquire_ms + repeated_timing.record_ms +
                                          repeated_timing.submit_ms +
                                          repeated_timing.prepared_wait_ms) *
                        1000));
                    repeat_retry.succeeded();
                    repeat_argument = s.backend->requested();
                    last_scanout_us = now_us();
                    s.decisions.record(0, 0, repeat_wait.submit_us, repeat_deadline, "repeat");
                    vrr_repeats.repeated(repeat_wait.submit_us ? repeat_wait.submit_us
                                                               : last_scanout_us);
                    repeating = true;
                    statistics_graphs::history.repeated = true;
                    ++repeated;
                    if (repeated == 1 || repeated % 600 == 0)
                        log_line("PyroWave scanout repeat: count=%llu delay_us=%llu vrr_api=%d "
                                 "compensation=%d",
                                 (unsigned long long)repeated,
                                 (unsigned long long)(ps5_vrr_output_active()
                                                          ? vrr_repeats.interval()
                                                          : idle_delay),
                                 ps5_vrr_output_active(), vrr_repeats.compensating());
                    lock.lock();
                }
                if (!s.running)
                    break;
                if (paced)
                {
                    // Keep a small FIFO reserve; independent frames may be
                    // skipped before decode only when a successor exists.
                    while (s.queue.size() > 1 &&
                           now_us() > s.queue.front().queued_us +
                                          pacer.admission_limit_us(
                                              uint64_t(uint32_t(s.queue[1].rtp_timestamp -
                                                                s.queue.front().rtp_timestamp)) *
                                                  1000000 / 90000,
                                              ps5_vrr_output_active() && vrr_repeats.grid_active()
                                                  ? vrr_repeats.interval()
                                                  : 0))
                    {
                        s.decisions.record(s.queue.front().number, s.queue.front().rtp_timestamp,
                                           now_us(), 0, "drop-age");
                        s.queue.pop_front();
                        ++s.stale;
                    }
                    frame = std::move(s.queue.front());
                    s.queue.pop_front();
                }
                else
                {
                    frame = std::move(s.queue.back());
                    s.stale += s.queue.size() - 1;
                    s.queue.clear();
                }
            }

            // At the 59.94 Hz ceiling, a picture facing a long wait gives way to the next one.
            // PyroWave frames are independent, so it is skipped before decoding.
            if (paced && ps5_vrr_output_active())
            {
                const uint64_t lead = preparation_lead.lead_us();
                std::unique_lock<std::mutex> lock(s.mutex);
                while (const uint64_t until = vrr_repeats.replacement_deadline(now_us() + lead))
                {
                    const uint64_t current = now_us();
                    if (current + lead < until)
                        s.wake.wait_for(lock, std::chrono::microseconds(until - lead - current),
                                        [&] { return !s.running || !s.queue.empty(); });
                    if (!s.running || s.queue.empty())
                        break;
                    s.decisions.record(frame.number, frame.rtp_timestamp, now_us(), until,
                                       "drop-behind");
                    frame = std::move(s.queue.front());
                    s.queue.pop_front();
                    ++s.stale;
                }
                if (!s.running)
                    break;
            }

            if (refresh_wait.wait.active())
                refresh_wait.read();
            const uint64_t dequeued = now_us();
            // Unpaced never waits for a stale image when an actual successor
            // arrived after the first latest-picture selection. Skip work
            // before PyroWave parsing/GPU submission, not after acquiring WSI.
            if (!paced)
            {
                std::lock_guard<std::mutex> lock(s.mutex);
                if (!s.queue.empty())
                {
                    ++s.stale;
                    s.decisions.record(frame.number, frame.rtp_timestamp, now_us(), 0,
                                       "drop-unpaced-superseded");
                    continue;
                }
            }
            // A successor is a real queued picture, not an inferred future tick.
            bool successor_queued = false;
            {
                std::lock_guard<std::mutex> lock(s.mutex);
                successor_queued = !s.queue.empty();
            }
            const uint64_t frame_queue_age_us =
                dequeued > frame.queued_us ? dequeued - frame.queued_us : 0;
            queue_age_us += frame_queue_age_us;
            queue_age_max_us = std::max(queue_age_max_us, frame_queue_age_us);
            ++queue_age_count;
            if (frame.receive_us && frame.enqueue_us >= frame.receive_us)
            {
                const uint64_t reassembly = frame.enqueue_us - frame.receive_us;
                reassembly_us += reassembly;
                reassembly_max_us = std::max(reassembly_max_us, reassembly);
                ++reassembly_count;
            }
            moonlight::CaptureOrigin capture;
            uint64_t arrived_us = 0;
            LI_CAPTURE_CLOCK_ESTIMATE clock{};
            if (LiGetCaptureClockEstimate(frame.capture_host_us, &clock))
            {
                // moonlight-common-c has its own epoch.
                const int64_t local = int64_t(now_us()) - int64_t(LiGetMicroseconds());
                capture = moonlight::capture_origin(frame.capture_host_us, frame.host_tenths_ms,
                                                    clock.offsetUs + local, clock.uncertaintyUs,
                                                    clock.generation);
                arrived_us = uint64_t(int64_t(frame.enqueue_us) + local);
            }
            s.decisions.record(frame.number, frame.rtp_timestamp, dequeued, 0, "dequeue");
            frame.presentation_us = source_clock.update(frame.rtp_timestamp, frame.presentation_us);
            PyroWaveFraming::Frame parsed;
            std::string error;
            if (!PyroWaveFraming::parse(frame.bytes.data(), frame.bytes.size(), frame.segments,
                                        frame.critical, {int(s.width), int(s.height), s.chroma444},
                                        parsed, error) ||
                (parsed.partial && !parsed.coarseLevelIntact) ||
                !s.backend->ingest(frame.bytes.data(), parsed.spans, parsed.partial))
            {
                const auto rejected = ++s.rejected;
                if (rejected == 1 || rejected % 120 == 0)
                    log_line("PyroWave rejected frame %d: %s", frame.number, error.c_str());
                continue;
            }
            if (parsed.partial)
                ++s.partial;
            // Decode at once. Only the render needs a display image.
            const uint64_t preparation_started = now_us();
#if PROSPEROLIGHT_LSFG
            // Decided before the decode and any display wait, from the time left now.
            if (s.probe_mode == probe::Mode::Lsfg && probe_trace.enabled())
                s.backend->begin_pair(frame.number, frame.presentation_us, frame.queued_us,
                                      parsed.partial, successor_queued);
#endif
            s.backend->decode(frame.number, frame.presentation_us);
            ++s.decoded;
            const uint64_t display_wait_started = now_us();
            s.decisions.record(frame.number, frame.presentation_us, display_wait_started,
                               preparation_started, "decode-submit");
            const bool was_compensating = vrr_repeats.compensating();
            vrr_repeats.observe_picture(frame.presentation_us, uint32_t(frame.number));
            // Readiness is recorded after GPU preparation in
            // wait_prepared_frame(), not at network queue insertion.
            if (ps5_vrr_output_active() && was_compensating && !vrr_repeats.compensating())
            {
                pacer.resume(now_us());
                log_line("PyroWave VRR recovery: source_fps=%u phase_resume=1",
                         vrr_repeats.source_rate());
            }
            if (ps5_vrr_output_active() && (cadence_rate != vrr_repeats.source_rate() ||
                                            cadence_copies != vrr_repeats.repeat_factor()))
            {
                cadence_rate = vrr_repeats.source_rate();
                cadence_copies = vrr_repeats.repeat_factor();
                log_line("PyroWave VRR cadence: source_fps=%u repeat_factor=%u "
                         "target_refresh_x100=%u interval_us=%llu",
                         cadence_rate, cadence_copies, vrr_repeats.target_refresh_x100(),
                         (unsigned long long)vrr_repeats.interval());
            }
            PacingWait wait{&s, &pacer, &frame, mode, selected_refresh_x100};
            wait.observe_output = record_poll;
            wait.observation_context =
                const_cast<void *>(static_cast<const void *>(&record_output));
            wait.vrr = &vrr_repeats;
            wait.successor_queued = successor_queued;
            wait.frame_queue_age_us = frame_queue_age_us;
            wait.frame_queued_us = frame.queued_us;
            wait.frame_dequeued_us = dequeued;
            wait.readiness = &readiness;
            wait.previous_request = s.backend->requested();
#if PROSPEROLIGHT_PYROWAVE_PROBE
            if (probe_trace.enabled() && probe::high_refresh(s.probe_mode) &&
                selected_refresh_x100 >= 11900 && selected_refresh_x100 <= 12100 &&
                !ps5_vrr_output_active())
            {
                wait.phase_trim = arrivals.update(frame.queued_us, successor_queued) != 0;
                wait.source_cap_us = probe::ArrivalWindow::source_cap_us;
                const auto *previous = probe_trace.latest();
                if (!previous || int64_t(frame.number) != int64_t(previous->frame) + 1)
                    phase = {};
                wait.phase = &phase;
            }
#endif
#if PROSPEROLIGHT_LSFG
            if (s.probe_mode == probe::Mode::Lsfg && probe_trace.enabled())
                wait.yield_midpoint = s.backend->midpoint.drain;
#endif
            const auto display = moonlight::wait_for_display(
                !paced,
                // Paced modes sleep in the driver, which wakes at the vblank that frees an
                // image, in steps short enough to end the stream. Unpaced only asks.
                [&] { return s.backend->acquire(paced ? UINT64_C(20000000) : 0); },
                [&]
                {
                    collect_completed();
                    std::unique_lock<std::mutex> lock(s.mutex);
                    if (!paced)
                        s.wake.wait_for(lock, std::chrono::microseconds(kDisplayPollUs),
                                        [&] { return !s.running || !s.queue.empty(); });
                    return moonlight::DisplayPause{s.running, !s.queue.empty()};
                });
            if (display == moonlight::DisplayWait::stopped)
                break; // No display image is held; the backend waits for the decode.
            if (display == moonlight::DisplayWait::superseded)
            {
                ++s.stale;
                s.decisions.record(frame.number, frame.presentation_us, now_us(), 0,
                                   "drop-display-superseded");
                continue;
            }
            s.backend->update_hud(nullptr, native_agc_hud_enabled() != 0);
            auto timing = s.backend->present(wait_prepared_frame, &wait, paced);
#if PROSPEROLIGHT_LSFG
            const auto &mid = s.backend->midpoint;
            if (mid.argument)
            {
                if (mid.previous_by)
                    record_output(mid.previous, mid.previous_by);
                repeat_argument = mid.argument;
                if (mid.by)
                    record_output(mid.shown, mid.by);
            }
#endif
            if (wait.cancelled)
            {
                s.decisions.record(frame.number, frame.presentation_us, now_us(), 0,
                                   "shutdown-present-drained");
                break; // Acquired WSI image was still released by vkQueuePresent.
            }
            // Paced modes waited for the GPU before pacing; Unpaced learns of it later.
            moonlight::CaptureFlips::Picture measured;
            measured.origin = capture;
            measured.frame = frame.number;
            measured.arrived_us = arrived_us;
            measured.image_wait_us = uint64_t(std::max(0.0, timing.acquire_ms) * 1000.0);
            measured.argument = s.backend->requested();
            measured.after_us = wait.submit_us ? wait.submit_us : now_us();
            capture_flips.submitted(measured);
            if (paced)
                capture_flips.ready(frame.number, wait.ready_us,
                                    uint64_t(std::max(0.0, timing.decode_ms) * 1000.0));
            preparation_lead.observe(uint64_t(
                std::max(0.0, timing.decode_submit_ms + timing.acquire_ms + timing.record_ms +
                                  timing.submit_ms + timing.prepared_wait_ms) *
                1000));
            const uint64_t finished = now_us();
            {
                // Where preparation spends its time (#93): "acquired" when the
                // swapchain image was granted, with the end of the decode
                // submission, where the wait began, in the target column.
                const uint64_t started =
                    finished - std::min<uint64_t>(finished, uint64_t(timing.cpu_ms * 1000.0));
                const uint64_t decode_submitted =
                    started + uint64_t(timing.decode_submit_ms * 1000.0);
                const uint64_t acquired = decode_submitted + uint64_t(timing.acquire_ms * 1000.0);
                s.decisions.record(frame.number, frame.presentation_us, acquired, decode_submitted,
                                   "acquired");
            }
            collect_completed();
            last_scanout_us = finished;
            repeating = repeating && last_picture_us &&
                        finished - last_picture_us > UINT64_C(1500000) / s.fps;
            last_picture_us = finished;
            repeat_retry.succeeded();
            ++unique_presented;
            const uint64_t actual_submit = wait.submit_us ? wait.submit_us : finished;
            statistics_graphs::history.present(
                actual_submit, s.stale.load(std::memory_order_relaxed),
                uint64_t(std::max(0.0, last_completed.decode_ms) * 1000), graph_latency_us);
            stream_overlay::graph.record(native_agc_hud_enabled() != 0 && s.backend->hud_visible(),
                                         actual_submit);
            vrr_repeats.presented(actual_submit);
            // Consume previous completion before replacing its unique-frame evidence.
            observe_feedback(ps5_presentation_stats());
            if (pending_feedback.valid)
                vrr_repeats.invalidate_output_feedback();
#if PROSPEROLIGHT_TEST_LAB
            test_output_evidence.submitted(s.backend->requested(), uint32_t(frame.number));
#endif
            pending_feedback = {true,          uint32_t(frame.number), frame.presentation_us,
                                wait.ready_us, s.backend->requested(), actual_submit};
            if (finished - preparation_started > 50000 || preparation_started - dequeued > 50000)
            {
                ++stall_count;
                if (finished - last_stall_log >= 1000000)
                {
                    log_line("PyroWave stall: count=%llu frame=%d dequeue_us=%llu "
                             "ingest_us=%llu "
                             "decode_submit_ms=%.3f "
                             "acquire_ms=%.3f record_ms=%.3f submit_ms=%.3f "
                             "prepared_wait_ms=%.3f "
                             "pacing_ms=%.3f present_ms=%.3f last_gpu_ms=%.3f",
                             (unsigned long long)stall_count, frame.number,
                             (unsigned long long)(dequeued - iteration_started),
                             (unsigned long long)(preparation_started - dequeued),
                             timing.decode_submit_ms, timing.acquire_ms, timing.record_ms,
                             timing.submit_ms, timing.prepared_wait_ms, timing.pacing_ms,
                             timing.present_ms,
                             last_completed.decode_ms + last_completed.render_ms);
                    last_stall_log = finished;
                }
            }
            if (wait.submit_us && wait.ready_us && wait.submit_us >= wait.ready_us)
            {
                const double wait_ms = (wait.submit_us - wait.ready_us) / 1000.0;
                present_wait_ms += wait_ms;
                present_wait_max_ms = std::max(present_wait_max_ms, wait_ms);
            }
            ++samples;
            if (wait.submit_us && wait.ready_us)
            {
                // The picture was decoded while it waited for a display image. Count that part
                // of the wait too: earlier pictures were still queued for their refresh.
                const double blocked_ms =
                    std::max(0.0, timing.acquire_ms - last_completed.decode_ms);
                refresh_wait.wait.submitted(s.backend->requested(),
                                            wait.ready_us - uint64_t(blocked_ms * 1000.0),
                                            wait.submit_us);
            }
            counters = refresh_wait.read();
            if (counters.available)
            {
                scanout_trace.observe(counters.flip_count, counters.shown, now_us(),
                                      counters.shown == repeat_argument);
                observe_feedback(counters);
            }
            if (!counters.available)
            {
                record_error("VideoOut presentation counters unavailable");
                log_line("PyroWave worker failed: VideoOut presentation counters "
                         "unavailable");
                if (error_callback)
                    error_callback(-1);
                return nullptr;
            }
            trace.append({frame.number, frame.presentation_us, wait.ready_us,
                          wait.submit_us ? wait.submit_us : now_us(), now_us(),
                          counters.flip_count});
            s.shown = counters.flip_count;
#if PROSPEROLIGHT_PYROWAVE_PROBE
#if PROSPEROLIGHT_LSFG
            presented_count = probe_trace.real_flips(counters, mid.argument);
#else
            presented_count = probe_trace.real_flips(counters);
#endif
#else
            presented_count = counters.flip_count;
#endif
            const uint64_t now = now_us(), elapsed = now - last;
            if (elapsed >= 1000000)
            {
                size_t depth, high;
                uint32_t host_frames, host_min, host_max;
                uint64_t host_total;
                {
                    std::lock_guard<std::mutex> lock(s.mutex);
                    depth = s.queue.size();
                    high = s.high_water;
                    host_frames = s.host_latency_frames;
                    host_min = s.host_latency_min_tenths_ms;
                    host_max = s.host_latency_max_tenths_ms;
                    host_total = s.host_latency_total_tenths_ms;
                    // The Host row covers the last second, like decode and queue.
                    s.host_latency_frames = s.host_latency_min_tenths_ms =
                        s.host_latency_max_tenths_ms = 0;
                    s.host_latency_total_tenths_ms = 0;
                }
                const double seconds = elapsed / 1e6;
                const double observed_refresh_hz =
                    counters.vblank_available ? (counters.vblanks - vblanks) / seconds : 0;
#if PROSPEROLIGHT_PYROWAVE_PROBE
                measured_refresh_x100 = observed_refresh_hz > 0 && observed_refresh_hz < 200
                                            ? unsigned(observed_refresh_hz * 100.0 + 0.5)
                                            : 0;
#endif
                if (!refresh_reported && ++windows >= 3)
                {
                    log_line("PyroWave VideoOut actual %.3f Hz; selected %.3f Hz",
                             observed_refresh_hz, s.backend->refresh_hz());
                    if (s.fps > 100 && observed_refresh_hz < 100 && !ps5_vrr_output_active())
                        log_line("PyroWave 120 Hz verification pending: short live window "
                                 "%.3f Hz; "
                                 "continuing stream",
                                 observed_refresh_hz);
                    refresh_reported = true;
                }
                if (s.shown.load() == shown && counters.failed && samples)
                {
                    record_error("VideoOut stopped presenting frames; reconnect or "
                                 "restart ProsperoLight");
                    if (error_callback)
                        error_callback(-1);
                    return nullptr;
                }
                // The control stream's smoothed RTT, as the native presenter logs it.
                uint32_t rtt_ms = 0, rtt_variance_ms = 0;
                const bool rtt_valid = LiGetEstimatedRttInfo(&rtt_ms, &rtt_variance_ms);
                log_line("PyroWave live: in=%.2f decoded=%.2f shown=%.2f vblank=%.2f "
                         "Mbps=%.2f GPU "
                         "decode=%.3f render=%.3f ms queue=%zu/%zu stale=%llu partial=%llu "
                         "rejected=%llu lost_packets=%llu flip_errors=%llu "
                         "rtt=%u+-%u ms valid=%u",
                         (s.incoming.load() - incoming) / seconds,
                         (s.decoded.load() - decoded) / seconds, (s.shown.load() - shown) / seconds,
                         observed_refresh_hz, (s.bytes.load() - bytes) * 8.0 / elapsed,
                         gpu_samples ? decode_ms / gpu_samples : 0,
                         gpu_samples ? render_ms / gpu_samples : 0, depth, high,
                         (unsigned long long)s.stale.load(), (unsigned long long)s.partial.load(),
                         (unsigned long long)s.rejected.load(), (unsigned long long)s.losses.load(),
                         (unsigned long long)counters.failed, rtt_ms, rtt_variance_ms,
                         rtt_valid ? 1u : 0u);
                if (immediate_flips && ++flip_mode_windows % 10 == 1)
                {
                    uint64_t immediate = 0, latched = 0;
                    const bool active = s.backend->flip_modes(immediate, latched);
                    log_line("PyroWave VRR flips: immediate=%llu latched=%llu active=%d",
                             (unsigned long long)immediate, (unsigned long long)latched,
                             active ? 1 : 0);
                }
                native_agc_metrics_t hud{};
                hud.video_codec = 2;
                // Software VideoOut counters report Hz; the shared HUD expects Hz x100.
                hud.output_refresh_x100 = counters.vblank_available
                                              ? uint32_t(observed_refresh_hz * 100.0 + 0.5)
                                              : selected_refresh_x100;
                // Only a measured rate needs the mode beside it.
                hud.mode_refresh_x100 = counters.vblank_available ? selected_refresh_x100 : 0;
                hud.received_fps_x100 = uint32_t((s.incoming.load() - incoming) * 100 / seconds);
                // Frame numbers count what the host sent, frames lost on the way included.
                const int64_t newest_frame = s.last_frame_number.load();
                hud.incoming_fps_x100 =
                    frame_number >= 0 && newest_frame >= frame_number
                        ? uint32_t(uint64_t(newest_frame - frame_number) * 100 / seconds)
                        : hud.received_fps_x100;
                hud.decoded_fps_x100 = uint32_t((s.decoded.load() - decoded) * 100 / seconds);
                // Unique frames, unlike the separate shown/scanout repeat counter.
                hud.rendering_fps_x100 =
                    uint32_t((unique_presented - prior_unique_presented) * 100 / seconds);
                hud.stream_width = s.width;
                hud.stream_height = s.height;
                hud.host_latency_samples = host_frames;
                hud.host_min_tenths_ms = host_min;
                hud.host_max_tenths_ms = host_max;
                hud.host_average_tenths_ms = host_frames ? uint32_t(host_total / host_frames) : 0;
                hud.gpu_render_average_us =
                    uint64_t(gpu_samples ? render_ms * 1000 / gpu_samples : 0);
                hud.decode_average_us = uint64_t(gpu_samples ? decode_ms * 1000 / gpu_samples : 0);
                hud.decoder_load_permille = unsigned(hud.decode_average_us * s.fps / 1000);
                bandwidth.update(now, s.bytes.load(std::memory_order_relaxed));
                // A frame with lost packets still shows, damaged; one without its base does not.
                s.tally.update(now,
                               {s.bytes.load(), s.incoming.load(),
                                s.missing.load() + s.partial.load() + s.rejected.load(), 0},
                               hud.decode_average_us, 1000000u / s.fps);
                moonlight::auto_bitrate::feed.publish(s.tally);
                hud.bitrate_kbps = bandwidth.average_kbps;
                hud.peak_bitrate_kbps = bandwidth.peak_kbps;
                packet_rate.update(now, s.rtp_packets.load(std::memory_order_relaxed));
                hud.packets_per_second_x100 = packet_rate.fps_x100;
                recent_fec_recovered.update(now, s.fec_recovered.load(std::memory_order_relaxed));
                recent_fec_failed.update(now, s.fec_failed.load(std::memory_order_relaxed));
                recent_invalid.update(now, s.invalid_packets.load(std::memory_order_relaxed));
                hud.fec_recovered_packets = recent_fec_recovered.total();
                hud.fec_failed_packets = recent_fec_failed.total();
                hud.invalid_packets = recent_invalid.total();
                hud.render_average_us = hud.gpu_render_average_us;
                hud.render_max_us = uint64_t(render_max_ms * 1000);
                hud.present_wait_average_us =
                    uint64_t(samples ? present_wait_ms * 1000 / samples : 0);
                hud.present_wait_max_us = uint64_t(present_wait_max_ms * 1000);
                hud.queue_delay_average_us = queue_age_count ? queue_age_us / queue_age_count : 0;
                hud.queue_delay_max_us = queue_age_max_us;
                hud.reassembly_average_us = reassembly_count ? reassembly_us / reassembly_count : 0;
                hud.reassembly_max_us = reassembly_max_us;
                hud.reassembly_samples = unsigned(reassembly_count);
                hud.pending_frames = unsigned(depth);
                hud.not_displayed = unsigned(s.stale.load());
                hud.not_displayed_percent_x100 = moonlight::share_percent_x100(
                    s.stale.load() - stale, s.incoming.load() - incoming);
                hud.bit_depth = s.ten_bit ? 10u : 8u;
                hud.chroma_444 = s.chroma444 ? 1u : 0u;
                hud.capture = s.capture_latency.current(now);
                recent_lost.update(now, s.losses.load());
                hud.lost_packets = recent_lost.total();
                // Like the Loss row, the last 60 seconds; the session summary keeps totals.
                recent_partial.update(now, s.partial.load());
                recent_rejected.update(now, s.rejected.load());
                recent_flip_errors.update(now, counters.failed);
                hud.partial_frames = unsigned(recent_partial.total());
                hud.rejected_frames = unsigned(recent_rejected.total());
                hud.network_drop_percent_x100 =
                    unsigned(s.rejected.load() * 10000 / std::max<uint64_t>(1, s.incoming.load()));
                hud.rtt_ms = rtt_ms;
                hud.rtt_variance_ms = rtt_variance_ms;
                hud.rtt_valid = rtt_valid ? 1u : 0u;
                hud.vsync_enabled = selected_vsync;
                hud.pacing_mode = mode;
                hud.vrr_api_active = ps5_vrr_output_active();
                hud.pacing_reserve_us =
                    hud.vrr_api_active ? vrr_repeats.playout_reserve_us() : pacer.stats.reserve_us;
                hud.vrr_profile = selected_vrr_profile + 1u;
                if (hud.vrr_api_active)
                {
                    hud.vrr_repeat_factor = vrr_repeats.repeat_factor();
                    hud.vrr_target_x100 = vrr_repeats.target_refresh_x100();
                }
                // Flips include VRR repeats and probe redraws, unlike the unique rate above.
                hud.scanout_fps_x100 = uint32_t((s.shown.load() - shown) * 100 / seconds);
                hud.flip_errors = recent_flip_errors.total();
                hud.decoder_drop_percent_x100 = 0;
                graph_latency_us = stream_overlay::hud_pipeline_estimate_us(&hud);
#if PROSPEROLIGHT_PYROWAVE_PROBE
                if (probe_trace.enabled())
                    probe_trace.describe(hud.pyrowave_probe, seconds, measured_refresh_x100);
#endif
                s.backend->update_hud(&hud, native_agc_hud_enabled() != 0);
                prior_unique_presented = unique_presented;
                last = now;
                incoming = s.incoming;
                decoded = s.decoded;
                stale = s.stale;
                frame_number = newest_frame;
                shown = s.shown;
                bytes = s.bytes;
                vblanks = counters.vblanks;
                decode_ms = render_ms = render_max_ms = 0;
                gpu_samples = 0;
                present_wait_ms = present_wait_max_ms = 0;
                reassembly_us = reassembly_max_us = 0;
                reassembly_count = 0;
                queue_age_us = queue_age_max_us = 0;
                queue_age_count = 0;
                samples = 0;
            }
#if PROSPEROLIGHT_PYROWAVE_PROBE
            if (probe_trace.enabled())
            {
                probe::Sample sample{};
                sample.frame = frame.number;
                sample.pts_us = frame.presentation_us;
                sample.partial = parsed.partial;
                sample.arrival_us = frame.queued_us;
                sample.dequeue_us = dequeued;
                sample.ready_us = wait.ready_us;
                sample.receive_us = frame.receive_us;
                sample.enqueue_us = frame.enqueue_us;
                sample.callback_us = frame.callback_us;
                sample.host_us = frame.host_us;
                sample.decode_us = uint64_t(timing.decode_ms * 1000.0 + 0.5);
                sample.entered_us = frame.entered_us;
                sample.copied_us = frame.copied_us;
                sample.payload_bytes = frame.payload_bytes;
                sample.before_acquire_us = display_wait_started;
                sample.acquire_us = uint64_t(timing.acquire_ms * 1000.0 + 0.5);
                sample.record_us = uint64_t(timing.record_ms * 1000.0 + 0.5);
                sample.submit_cost_us = uint64_t(timing.submit_ms * 1000.0 + 0.5);
                sample.fence_us = uint64_t(timing.prepared_wait_ms * 1000.0 + 0.5);
                sample.interval_us = arrivals.interval_us;
                sample.jitter_us = arrivals.jitter_us;
                sample.cap_us = wait.source_cap_us;
                sample.phase_trim = wait.phase_trim;
                sample.planned_real = wait.planned_real;
                sample.target_us = wait.target_us;
                sample.real = {s.backend->requested(), actual_submit,
                               uint64_t(timing.total_ms * 1000.0 + 0.5),
                               uint64_t(timing.render_ms * 1000.0 + 0.5)};
                sample.measured_x100 = measured_refresh_x100;
                const auto poll = [&]
                {
                    const auto before = now_us();
                    const auto output =
                        s.probe_mode == probe::Mode::Predict || s.probe_mode == probe::Mode::Shadow
                            ? ps5_probe_stats()
                            : ps5_presentation_stats();
                    const auto observed = now_us();
                    probe_trace.observe_previous(output, before, observed);
                    record_output(output, observed);
                    return output;
                };
                const auto idle = [&](unsigned delay)
                {
                    std::unique_lock<std::mutex> lock(s.mutex);
                    const auto interrupted = [&] { return !s.running || !s.queue.empty(); };
                    return delay ? !s.wake.wait_for(lock, std::chrono::microseconds(delay),
                                                    interrupted)
                                 : !interrupted();
                };
                const auto draw = [&](probe::Sample &row, uint64_t cutoff)
                {
                    const auto decision = draw_probe(s, row, cutoff);
                    if (row.redraw.argument)
                        repeat_argument = row.redraw.argument;
                    return decision;
                };
                const auto extra = [&] {};
                generation.after_real(*s.backend, sample, s.motion_available,
                                      PROSPEROLIGHT_FLIP_POLL_US, now_us, poll, idle, draw, extra);
            }
#endif
        }
    }
    catch (const std::exception &e)
    {
        record_error(e.what());
        log_line("PyroWave worker failed: %s", e.what());
        if (error_callback)
            error_callback(-1);
    }
    log_line("PyroWave scanout repeats total=%llu", (unsigned long long)repeated);
    return nullptr;
}
int setup(int format, int width, int height, int fps, void *, int flags)
{
    if (!(format & VIDEO_FORMAT_MASK_PYROWAVE) || (format & (format - 1)) || flags != 0)
        return -1;
    cleanup();
    session = std::make_unique<Session>();
    auto &s = *session;
    s.width = width;
    s.height = height;
    s.fps = fps;
    s.chroma444 = (format & VIDEO_FORMAT_MASK_YUV444) != 0;
    s.ten_bit = (format & VIDEO_FORMAT_MASK_10BIT) != 0;
    s.hdr = s.ten_bit && selected_hdr;
    requested_hdr = s.hdr;
    try
    {
        // The caller stopped the AGC animation; no presentation owner remains.
        if (native_agc_present_shutdown() != 0)
            fail("AGC release before RADV failed");
        s.context = std::make_unique<VulkanContext>();
        s.context->init(true);
        s.backend = std::make_unique<PyroWaveVideoBackend>(*s.context);
        bool probe_high_refresh = false, source_composition = false;
#if PROSPEROLIGHT_PYROWAVE_PROBE
        if (probe::eligible(s.fps, selected_pacing, selected_vsync))
            s.probe_mode = probe::selected;
        else if (probe::selected != probe::Mode::Off)
            log_line("PyroWave probe disabled: needs 60 FPS, Paced and V-Sync");
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        if (s.probe_mode != probe::Mode::Off &&
            !probe::shared_input(s.width, s.height, selected_output_width, selected_output_height,
                                 s.ten_bit, s.chroma444, s.probe_mode))
        {
            log_line("Post-decode disabled: needs compatible 1080p 4:2:0 mode");
            s.probe_mode = probe::Mode::Off;
        }
#endif
        probe_high_refresh = probe::high_refresh(s.probe_mode);
        source_composition = probe::source_composition(s.probe_mode);
#endif
        s.backend->initialize(
            width, height, fps, s.chroma444, s.hdr, s.ten_bit, selected_vsync, selected_tv_safe,
            selected_pacing, selected_output_width, selected_output_height,
            selected_pacing == 2 && moonlight::vrr_option(moonlight::kVrrOptionImmediateFlips),
            probe_high_refresh, source_composition);
#if PROSPEROLIGHT_PYROWAVE_PROBE
#if PROSPEROLIGHT_LSFG
#if PROSPEROLIGHT_UPSCALE
        if (selected_output_width == 3840 && probe_high_refresh &&
            (s.backend->refresh_hz() < 119 || s.backend->refresh_hz() > 121))
        {
            log_line("4K120 unavailable, continuing with real pictures");
            s.probe_mode = probe::Mode::Off;
        }
#endif
        if (s.probe_mode == probe::Mode::Lsfg && !s.backend->enable_lsfg())
        {
            const auto hz = s.backend->refresh_hz();
            s.probe_mode = hz >= 119 && hz <= 121 && !ps5_vrr_output_active() ? probe::Mode::Hold
                                                                              : probe::Mode::Off;
            log_line("LSFG startup failed, continuing with real pictures only");
        }
#endif
        if (probe::estimates_motion(s.probe_mode))
            s.motion_available = s.backend->enable_motion(s.probe_mode == probe::Mode::Predict);
#endif
#if PROSPEROLIGHT_TEST_LAB
        if (prosperolight::test_lab::active())
            prosperolight::test_lab::context().negotiated(format, width, height, fps);
#endif
        log_line("PyroWave negotiated: %dx%d @ %d FPS, %s %s %u-bit limited range, "
                 "compression=0",
                 width, height, fps, s.hdr ? "HDR10" : "SDR", s.chroma444 ? "4:4:4" : "4:2:0",
                 s.ten_bit ? 10u : 8u);
        return 0;
    }
    catch (const std::exception &e)
    {
        record_error(e.what());
        log_line("PyroWave setup failed: %s", e.what());
        cleanup();
        return -1;
    }
}
void start()
{
    if (!session)
        return;
    receive_deadline.clear();
    session->running = true;
    int result = pthread_create(&session->worker, nullptr, worker, nullptr);
    session->started = result == 0;
    if (result && error_callback)
        error_callback(result);
}
void stop()
{
    if (!session)
        return;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->running = false;
        session->queue.clear();
    }
    receive_deadline.clear();
    session->wake.notify_all();
    if (session->started)
    {
        pthread_join(session->worker, nullptr);
        session->started = false;
    }
}
int submit(PDECODE_UNIT unit)
{
    if (!session || unit->fullLength <= 0 || unit->fullLength > 16 * 1024 * 1024)
        return DR_OK;
    if (session->hdr &&
        ((hdr_known.load() && !hdr_active.load()) || unit->colorspace != COLORSPACE_REC_2020))
    {
        record_error("HDR10 unavailable: enable HDR on the host capture display, or set HDR to "
                     "10-bit SDR");
        log_line("PyroWave HDR10 rejected: enable HDR on the host capture display; "
                 "colorspace=%u",
                 unit->colorspace);
        if (error_callback)
            error_callback(-1);
        return DR_OK;
    }
    if (session->ten_bit && !session->hdr && hdr_active.load())
    {
        record_error("The PC sends HDR: turn HDR off on its display, or set HDR to On");
        log_line("PyroWave 10-bit SDR stopped: the host display is in HDR");
        if (error_callback)
            error_callback(-1);
        return DR_OK;
    }
    const uint64_t submit_started = now_us();
    Frame frame;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    frame.entered_us = LiGetMicroseconds();
#endif
    size_t buffers = 0;
    for (auto *buffer = unit->bufferList; buffer; buffer = buffer->next)
        ++buffers;
    try
    {
        frame.segments.reserve(buffers);
    }
    catch (const std::bad_alloc &)
    {
        ++session->allocation_failures;
        return DR_OK;
    }
    if (!frame.bytes.resize(size_t(unit->fullLength)))
    {
        ++session->allocation_failures;
        return DR_OK;
    }
    frame.presentation_us = unit->presentationTimeUs;
    frame.rtp_timestamp = unit->rtpTimestamp;
    frame.queued_us = now_us();
    frame.receive_us = unit->receiveTimeUs;
    frame.enqueue_us = unit->enqueueTimeUs;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    frame.callback_us = LiGetMicroseconds();
    frame.host_us = uint64_t(unit->frameHostProcessingLatency) * 100;
#endif
    frame.capture_host_us = unit->captureStartHostUs;
    frame.host_tenths_ms = unit->frameHostProcessingLatency;
    frame.critical = unit->pyrowaveCriticalPackets;
    frame.number = unit->frameNumber;
    RTP_VIDEO_STATS rtp{};
    LiGetRTPVideoStats(&rtp);
    session->rtp_packets.store((uint64_t)rtp.packetCountVideo + rtp.packetCountFec,
                               std::memory_order_relaxed);
    if (statistics_graphs::history.enabled)
        statistics_graphs::history.incoming.push(
            {statistics_graphs::clock_us(), frame.enqueue_us, rtp.packetCountFecRecovered,
             rtp.packetCountFecFailed, 0, uint32_t(frame.number)});
    session->fec_recovered.store(rtp.packetCountFecRecovered, std::memory_order_relaxed);
    session->fec_failed.store(rtp.packetCountFecFailed, std::memory_order_relaxed);
    session->tail_lost.store(rtp.frameCountTailLost, std::memory_order_relaxed);
    session->invalid_packets.store((uint64_t)rtp.packetCountInvalid + rtp.packetCountFecInvalid,
                                   std::memory_order_relaxed);
    size_t offset = 0;
    for (auto *buffer = unit->bufferList; buffer; buffer = buffer->next)
    {
        if (buffer->length <= 0 || size_t(buffer->length) > frame.bytes.size() - offset)
            return DR_OK;
        bool lost = buffer->bufferType == BUFFER_TYPE_LOST;
        frame.segments.push_back(
            {offset, size_t(buffer->length), lost, buffer->bufferType == BUFFER_TYPE_RECORD_START});
        if (lost)
        {
            memset(frame.bytes.data() + offset, 0, buffer->length);
            ++session->losses;
        }
        else
            memcpy(frame.bytes.data() + offset, buffer->data, buffer->length);
        offset += buffer->length;
    }
    if (offset != frame.bytes.size())
        return DR_OK;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    frame.copied_us = LiGetMicroseconds();
    frame.payload_bytes = unsigned(frame.bytes.size());
#endif
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (!session->running)
            return DR_OK;
        if (session->queue.size() == 2)
        {
            session->decisions.record(session->queue.front().number,
                                      session->queue.front().rtp_timestamp, now_us(), 0,
                                      "drop-capacity");
            session->queue.pop_front();
            ++session->stale;
        }
        if (unit->frameHostProcessingLatency)
        {
            const uint32_t latency = unit->frameHostProcessingLatency;
            if (!session->host_latency_frames || latency < session->host_latency_min_tenths_ms)
                session->host_latency_min_tenths_ms = latency;
            if (latency > session->host_latency_max_tenths_ms)
                session->host_latency_max_tenths_ms = latency;
            session->host_latency_total_tenths_ms += latency;
            ++session->host_latency_frames;
        }
        session->decisions.record(frame.number, frame.rtp_timestamp, frame.queued_us, 0, "arrival");
        ++session->incoming;
        const int64_t newest = session->last_frame_number.load();
        if (newest >= 0 && frame.number > newest + 1)
            session->missing += uint64_t(frame.number - newest - 1);
        session->last_frame_number.store(frame.number);
        session->bytes += offset;
        session->queue.push_back(std::move(frame));
        session->high_water = std::max(session->high_water, session->queue.size());
    }
    session->wake.notify_one();
    // Packets wait in the receive ring while this runs. Only this thread writes the maximum.
    const uint64_t submit_us = now_us() - submit_started;
    session->submit_total_us += submit_us;
    if (submit_us > session->submit_max_us.load(std::memory_order_relaxed))
        session->submit_max_us.store(submit_us, std::memory_order_relaxed);
    return DR_OK;
}
DECODER_RENDERER_CALLBACKS video_callbacks{};
} // namespace
void cleanup()
{
    stop();
    if (session)
    {
        log_line(
            "PyroWave session summary: incoming=%llu decoded=%llu shown=%llu "
            "stale=%llu "
            "partial=%llu rejected=%llu lost_packets=%llu tail_lost_frames=%llu "
            "fec_recovered=%llu fec_failed=%llu "
            "invalid_packets=%llu high_water=%zu submit_mean_us=%llu submit_max_us=%llu "
            "allocation_failures=%llu",
            (unsigned long long)session->incoming.load(),
            (unsigned long long)session->decoded.load(), (unsigned long long)session->shown.load(),
            (unsigned long long)session->stale.load(), (unsigned long long)session->partial.load(),
            (unsigned long long)session->rejected.load(),
            (unsigned long long)session->losses.load(),
            (unsigned long long)session->tail_lost.load(),
            (unsigned long long)session->fec_recovered.load(),
            (unsigned long long)session->fec_failed.load(),
            (unsigned long long)session->invalid_packets.load(), session->high_water,
            (unsigned long long)(session->incoming.load()
                                     ? session->submit_total_us.load() / session->incoming.load()
                                     : 0),
            (unsigned long long)session->submit_max_us.load(),
            (unsigned long long)session->allocation_failures.load());
        const auto &capture = session->capture_latency;
        const auto mean = [](const moonlight::TimingHistogram &t)
        { return (unsigned long long)(t.count ? t.total_us / t.count : 0); };
        if (capture.total.count)
            log_line("PyroWave capture to display: frames=%llu mean_us=%llu p95_us=%llu "
                     "p99_us=%llu max_us=%llu uncertainty_us=%llu pc_us=%llu network_us=%llu "
                     "decode_us=%llu display_wait_us=%llu rejected=%llu "
                     "excludes=TV-processing,controller-input",
                     (unsigned long long)capture.total.count, mean(capture.total),
                     (unsigned long long)capture.total.percentile(95),
                     (unsigned long long)capture.total.percentile(99),
                     (unsigned long long)capture.total.max_us, mean(capture.uncertainty),
                     mean(capture.pc), mean(capture.network), mean(capture.decode),
                     mean(capture.wait), (unsigned long long)capture.rejected);
        else
            log_line("PyroWave capture to display: not measured, supported=%d rejected=%llu",
                     capture.negotiated ? 1 : 0, (unsigned long long)capture.rejected);
        LI_VIDEO_RECEIVE_STATS ring{};
        if (LiGetVideoReceiveStats(&ring))
            log_line("PyroWave receive ring: packets=%llu capacity=%u high_water=%u "
                     "overflow_packets=%llu wait_max_us=%llu",
                     (unsigned long long)ring.packets, ring.capacity, ring.highWater,
                     (unsigned long long)ring.overflowPackets, (unsigned long long)ring.maxWaitUs);
        last_tally = session->tally.tally;
        requested_hdr = false;
        session->backend.reset();
        session->context.reset();
        session.reset();
        const int release_result = wsi_ps5_release_videoout();
        if (release_result)
            record_error("VideoOut release failed; restart ProsperoLight before "
                         "streaming again");
        log_line("PyroWave VideoOut handoff complete: rc=%08x", unsigned(release_result));
    }
}
moonlight_stream_tally_t stream_tally()
{
    return last_tally;
}
void set_output_size(unsigned width, unsigned height)
{
    selected_output_width = width;
    selected_output_height = height;
}
void prepare_callbacks(void (*on_error)(int), bool vsync, bool tv_safe, unsigned pacing,
                       unsigned vrr_profile, bool hdr)
{
    record_error("");
    selected_pacing = pacing;
    selected_vrr_profile = vrr_profile;
    selected_vsync = vsync;
    selected_tv_safe = tv_safe;
    selected_hdr = hdr;
    hdr_known = false;
    hdr_active = false;
    error_callback = on_error;
    presented_count = 0;
    confirmed_unique_count = 0;
    last_tally = {};
    receive_deadline.clear();
    // The patched moonlight-common-c callback is registered before
    // LiStartConnection(). Unpaced explicitly disables deadline pressure.
    LiSetVideoReassemblyDeadlineCallback(selected_pacing == 0 ? nullptr
                                                              : pyrowave_receive_deadline);
    video_callbacks = {};
    video_callbacks.setup = setup;
    video_callbacks.start = start;
    video_callbacks.stop = stop;
    video_callbacks.cleanup = cleanup;
    video_callbacks.submitDecodeUnit = submit;
    video_callbacks.capabilities = CAPABILITY_DIRECT_SUBMIT;
}
void clear_error()
{
    record_error("");
}
void copy_error(char *destination, size_t capacity)
{
    std::lock_guard<std::mutex> lock(error_mutex);
    if (destination && capacity)
        snprintf(destination, capacity, "%s", last_error);
}
void set_hdr_mode(bool enabled, const SS_HDR_METADATA *metadata)
{
    hdr_active = enabled;
    hdr_known = true;
    if (metadata && requested_hdr.load())
        log_line("PyroWave HDR metadata: max_nits=%u min_1e4_nits=%u CLL=%u FALL=%u",
                 metadata->maxDisplayLuminance, metadata->minDisplayLuminance,
                 metadata->maxContentLightLevel, metadata->maxFrameAverageLightLevel);
}
DECODER_RENDERER_CALLBACKS *callbacks()
{
    return &video_callbacks;
}
uint64_t presented()
{
    return presented_count.load();
}
uint64_t completed_unique()
{
    return confirmed_unique_count.load(std::memory_order_relaxed);
}
} // namespace prosperolight::pyrowave
