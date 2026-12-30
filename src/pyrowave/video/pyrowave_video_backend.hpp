// SPDX-License-Identifier: MIT
#pragma once
#include "pyrowave_renderer.hpp"
#include "../pyrowave/pyrowave_decoder.hpp"
#include <memory>
#include "../pyrowaveframing.h"
// CPU time of one presented picture. acquire_ms is the wait for a display image
// that is left once the decode is submitted.
struct VideoFrameTiming
{
    double cpu_ms{};
    double decode_submit_ms{}, acquire_ms{}, record_ms{}, submit_ms{}, prepared_wait_ms{},
        pacing_ms{}, present_ms{};
    bool repeat_skipped{}, repeat_superseded{};
};
// A presented picture whose GPU work is finished.
struct CompletedPicture
{
    int frame{};
    uint64_t source_us{};
    uint64_t observed_us{}; // when its fence was seen signalled
    double decode_ms{}, render_ms{};
};
class PyroWaveVideoBackend
{
  public:
    explicit PyroWaveVideoBackend(VulkanContext &context) : c_(context)
    {
    }
    void initialize(unsigned width, unsigned height, unsigned fps, bool chroma444, bool hdr,
                    bool ten_bit, bool vsync, bool tv_safe, unsigned pacing,
                    unsigned out_width = 3840, unsigned out_height = 2160,
                    bool immediate_vrr_flips = false);
    bool ingest(const uint8_t *data, const std::vector<PyroWaveFraming::Span> &spans, bool partial);
    // Submits the decode of the ingested frame into the next set of images,
    // without a display image. It becomes the picture present() shows.
    void decode(int frame, uint64_t source_us);
    // Takes a display image for the newest picture. False when none is free
    // within the timeout; a timeout of 0 only asks.
    bool acquire(uint64_t timeout_ns);
    // Renders and flips the newest picture into the image acquire() took. A
    // repeat takes its own image.
    VideoFrameTiming present(void (*before_present)(void *) = nullptr, void *context = nullptr,
                             bool wait_for_prepared = true, bool repeat = false,
                             bool (*admit_repeat)(void *) = nullptr);
    // Whether a presented picture is still on the GPU or not collected yet.
    bool completion_pending() const;
    // Collects one presented picture whose GPU work is finished, without waiting.
    bool completed(CompletedPicture &picture);
    void update_hud(const native_agc_metrics_t *metrics, bool enabled)
    {
        renderer_.update_hud(
            metrics, enabled,
            [](void *self) { static_cast<PyroWaveVideoBackend *>(self)->finish_renders(); }, this);
    }
    bool hud_visible() const
    {
        return renderer_.hud_visible();
    }
    void shutdown();
    ~PyroWaveVideoBackend()
    {
        shutdown();
    }
    double refresh_hz() const
    {
        return refresh_;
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

  private:
    // Everything one picture needs from its decode to its flip, so that the
    // next picture can start before this one is finished.
    struct PictureSet
    {
        std::unique_ptr<Output> planes;
        VkCommandBuffer decode = VK_NULL_HANDLE, render = VK_NULL_HANDLE;
        VkFence decoded = VK_NULL_HANDLE, rendered = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
        bool decoding = false, rendering = false; // submitted, fence not seen signalled
        bool report = false;                      // a new picture, not a repeat
        int frame = 0;
        uint64_t source_us = 0;
    };
    void create_sets(unsigned count, unsigned width, unsigned height, unsigned depth,
                     bool chroma444);
    void submit(VkCommandBuffer cmd, VkFence fence, VkSemaphore wait, VkSemaphore signal);
    // Makes the GPU start what was submitted since the last call.
    void start_submissions();
    void finish(PictureSet &set);
    void retire(PictureSet &set);
    void finish_renders();

    VulkanContext &c_;
    PyroWaveDecoder decoder_;
    std::vector<PictureSet> sets_;
    std::vector<CompletedPicture> completed_;
    VkQueryPool queries_ = VK_NULL_HANDLE; // four per set: decode start/end, render start/end
    unsigned newest_ = 0;                  // the set decoded last
    unsigned image_ = 0;
    bool image_held_ = false;
    bool start_wanted_ = false;
    double decode_started_ms_ = 0, decode_submitted_ms_ = 0, acquired_ms_ = 0;
    PyroWaveRenderer renderer_;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    std::vector<VkSemaphore> rendered_;
    double refresh_ = 0;
    uint64_t requested_ = 0;
};
