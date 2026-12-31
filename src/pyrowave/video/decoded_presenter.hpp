// SPDX-License-Identifier: MIT
#pragma once
#include "pyrowave_renderer.hpp"
#include "upscale_profile.hpp"
#if PROSPEROLIGHT_LSFG
#include "ps5_presentation_stats.hpp"
#endif
#include <memory>

// Times of one presented picture. acquire_ms is the wait for a display image that
// is left once a separate decode is submitted. The GPU times (decode, render and
// total) are known only when present() waited for the GPU; CompletedPicture has
// them otherwise.
struct VideoFrameTiming
{
    double decode_ms{}, render_ms{}, total_ms{}, cpu_ms{};
    double decode_submit_ms{}, acquire_ms{}, record_ms{}, submit_ms{}, prepared_wait_ms{},
        pacing_ms{}, present_ms{};
    bool repeat_skipped{}, repeat_superseded{};
};
// A picture submitted with decode() and presented, whose GPU work is finished.
struct CompletedPicture
{
    int frame{};
    uint64_t source_us{};
    uint64_t observed_us{}; // when its fence was seen signalled
    double decode_ms{}, render_ms{};
};
// One swapchain, and one set of decoded planes for each picture in progress.
// Unpaced has three sets and does not wait for the GPU. The paced modes have one
// set and wait for it before they pace; frame generation and output scaling need
// a paced mode, so their history and targets always belong to a finished picture.
// A producer records work only for real pictures. Repeats can never re-enter
// a decoder or reference a retired hardware-decoder buffer.
class DecodedPresenter
{
  public:
    void initialize(unsigned width, unsigned height, unsigned fps, bool chroma444, bool hdr,
                    bool ten_bit, bool vsync, bool tv_safe, unsigned pacing,
                    unsigned out_width = 3840, unsigned out_height = 2160,
                    bool immediate_vrr_flips = false, bool probe_high_refresh = false,
                    bool source_composition = false);
    // Submits the decode of a new picture into the next set of planes, without a
    // display image. present() shows it. A source that skips this call has its
    // work recorded by present(), in the same submission as the render.
    void decode(int frame, uint64_t source_us);
    // Takes a display image for the newest picture. False when none is free
    // within the timeout; a timeout of 0 only asks.
    bool acquire(uint64_t timeout_ns);
    // Renders and flips the newest picture. After decode() it needs the image
    // acquire() took; a repeat and a source without decode() take their own.
    VideoFrameTiming present(void (*before_present)(void *) = nullptr, void *context = nullptr,
                             bool wait_for_prepared = true, bool repeat = false,
                             bool (*admit_repeat)(void *) = nullptr,
                             uint64_t repeat_timeout_ns = 2000000,
                             const PyroWaveProjection *projection = nullptr,
                             bool spatial_draw = false);
    // Whether a picture from decode() is still on the GPU or not collected yet.
    bool completion_pending() const;
    // Collects one such picture whose GPU work is finished, without waiting.
    bool completed(CompletedPicture &picture);
#if PROSPEROLIGHT_PYROWAVE_PROBE
    bool enable_motion(bool visible)
    {
        return renderer_.enable_motion(visible);
    }
    prosperolight::pyrowave::probe::PanGpu &motion()
    {
        return renderer_.motion;
    }
#endif
#if PROSPEROLIGHT_LSFG
    bool enable_lsfg();
    void begin_pair(int32_t frame, uint64_t pts, uint64_t arrival, bool broken, bool queued,
                    uint64_t decoded = 0);
    struct Midpoint
    {
        uint64_t start{}, submit{}, done{}, argument{}, after{}, by{}, vblank{}, gpu{}, render{};
        int tiles{-1};
        const char *state{"warmup"};
        bool drain{}, bridged{};
        PresentationStats shown{}, previous{};
        uint64_t previous_after{}, previous_by{};

        // Reuse polls while waiting for the midpoint. Preserve the last
        // negative observation and the first exact match for the prior real.
        void observe_previous(const PresentationStats &out, uint64_t low, uint64_t high)
        {
            if (previous_by || !out.available || out.failed || argument < 2)
                return;
            if (out.shown < argument - 1)
                previous_after = low;
            else if (out.shown == argument - 1)
            {
                previous = out;
                previous_by = high;
            }
        }
    } midpoint;
#endif
#if PROSPEROLIGHT_UPSCALE
    // Only change the requested profile before opening a display.
    bool set_upscale_profile(UpscaleProfile profile)
    {
        if (swapchain_ || profile.sharpness > 100)
            return false;
        profile_override_ = true;
        profile_ = profile;
        return true;
    }
    const UpscaleProfile *active_upscale_profile() const;
#endif
    void update_hud(const native_agc_metrics_t *metrics, bool enabled)
    {
        display_renderer_->display_signal = display_.signal();
        display_renderer_->update_hud(
            metrics, enabled,
            [](void *self) { static_cast<DecodedPresenter *>(self)->finish_renders(); }, this);
    }
    bool hud_visible() const
    {
        return display_renderer_->hud_visible();
    }
    double refresh_hz() const
    {
        return refresh_;
    }
    VkExtent2D output_extent() const
    {
        return extent_;
    }
    uint64_t requested() const
    {
        return requested_;
    }
    // Flips the image of the latest flip again without rendering it again.
    // Returns the WSI's negative refusal when the flip queue is busy, the
    // latest flip is not shown yet, or VideoOut refuses; 1 when submitted.
    int repeat_flip();
    // Flips the WSI submitted at once and at a vblank while immediate VRR
    // flips are on. Returns whether they still are (a refusal ends them).
    bool flip_modes(uint64_t &immediate, uint64_t &latched) const;

  protected:
    explicit DecodedPresenter(VulkanContext &context) : c_(context)
    {
    }
    ~DecodedPresenter() = default;
    void shutdown();
    VulkanContext &c_;
    std::unique_ptr<Output> output_; // the planes of the first set
    PyroWaveRenderer renderer_;
    PyroWaveRenderer *display_renderer_ = &renderer_;
#if PROSPEROLIGHT_UPSCALE
    bool profile_override_{};
    UpscaleProfile profile_{};
    std::shared_ptr<struct OutputScaler> scaler_;
#endif

  private:
    virtual void open_source(unsigned width, unsigned height, bool chroma444, bool ten_bit) = 0;
    virtual void record_source(VkCommandBuffer cmd, Output &planes) = 0;
    virtual void close_source() = 0;
    // Everything one picture needs from its decode to its flip, so that the
    // next picture can start before this one is finished.
    struct PictureSet
    {
        Output *planes = nullptr;
        std::unique_ptr<Output> own_planes; // for every set after the first
        VkCommandBuffer decode = VK_NULL_HANDLE, render = VK_NULL_HANDLE;
        VkFence decoded = VK_NULL_HANDLE, rendered = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
        bool decoding = false, rendering = false; // submitted, fence not seen signalled
        bool fresh = false;                       // a new picture, not a repeat
        bool report = false;                      // hand its times to completed()
        int frame = 0;
        uint64_t source_us = 0;
        // Of the last finished render. compose_ms is the part after interpolation.
        double decode_ms = 0, render_ms = 0, compose_ms = 0;
        uint64_t end_ticks = 0;
    };
    void create_sets(unsigned count);
    void submit(VkCommandBuffer cmd, VkFence fence, VkSemaphore wait, VkSemaphore signal);
    // Makes the GPU start what was submitted since the last call.
    void start_submissions();
    void finish(PictureSet &set);
    void retire(PictureSet &set);
    void report(const PictureSet &set, double decode_ms, double render_ms);
    void finish_renders();
    std::vector<PictureSet> sets_;
    std::vector<CompletedPicture> completed_;
    // Five per set: decode start/end, render start, composition start, render end.
    VkQueryPool queries_ = VK_NULL_HANDLE;
    uint64_t timestamp_mask_ = 0;
    double timestamp_ms_ = 0;
    unsigned newest_ = 0; // the set of the newest picture
    unsigned image_ = 0;
    bool image_held_ = false;
    bool start_wanted_ = false;
    bool decode_submitted_ = false; // decode() ran and present() did not follow yet
    double decode_started_ms_ = 0, decode_submitted_ms_ = 0, acquired_ms_ = 0;
#if PROSPEROLIGHT_LSFG
    struct Interpolator;
    std::shared_ptr<Interpolator> lsfg_;
#endif
    prosperolight::hdr::OutputMonitor display_;
    void check_hdr_output(uint64_t now);
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    std::vector<VkSemaphore> rendered_;
    double refresh_ = 0;
    VkExtent2D extent_{};
    uint64_t requested_ = 0;
};
