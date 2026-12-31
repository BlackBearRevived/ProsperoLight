// SPDX-License-Identifier: MIT
#pragma once
#include "pyrowave_renderer.hpp"
#include "upscale_profile.hpp"
#if PROSPEROLIGHT_LSFG
#include "ps5_presentation_stats.hpp"
#endif
#include <memory>

struct VideoFrameTiming
{
    double decode_ms{}, render_ms{}, total_ms{}, cpu_ms{};
    double acquire_ms{}, record_ms{}, submit_ms{}, prepared_wait_ms{}, pacing_ms{}, present_ms{},
        completion_ms{};
    bool repeat_skipped{}, repeat_superseded{};
};
// One swapchain, one real submission fence and one set of decoded planes.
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
    VideoFrameTiming present(void (*before_present)(void *) = nullptr, void *context = nullptr,
                             bool wait_for_prepared = true, bool repeat = false,
                             bool (*admit_repeat)(void *) = nullptr,
                             uint64_t repeat_timeout_ns = 2000000,
                             const PyroWaveProjection *projection = nullptr,
                             bool spatial_draw = false);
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
        display_renderer_->update_hud(metrics, enabled);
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
    std::unique_ptr<Output> output_;
    PyroWaveRenderer renderer_;
    PyroWaveRenderer *display_renderer_ = &renderer_;
#if PROSPEROLIGHT_UPSCALE
    bool profile_override_{};
    UpscaleProfile profile_{};
    std::shared_ptr<struct OutputScaler> scaler_;
#endif

  private:
    virtual void open_source(unsigned width, unsigned height, bool chroma444, bool ten_bit) = 0;
    virtual void record_source() = 0;
    virtual void close_source() = 0;
#if PROSPEROLIGHT_LSFG
    struct Interpolator;
    std::shared_ptr<Interpolator> lsfg_;
#endif
    prosperolight::hdr::OutputMonitor display_;
    void check_hdr_output(uint64_t now);
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkSemaphore acquired_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    std::vector<VkSemaphore> rendered_;
    double refresh_ = 0;
    VkExtent2D extent_{};
    uint64_t requested_ = 0;
};
