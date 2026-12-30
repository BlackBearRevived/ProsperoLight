#include "app_storage.hpp"
// SPDX-License-Identifier: MIT
#include "pyrowave_video_backend.hpp"
#include "ps5_presentation_stats.hpp"
#include "video_calibration.hpp"
#include "presentation_preferences.hpp"
#include "hdr_tone_mapping.hpp"
#if PROSPEROLIGHT_TEST_LAB
#include "test_lab_lifecycle.hpp"
#endif
#include <algorithm>
#include <ctime>
extern "C" int wsi_ps5_configure_output(int hdr, int vsync, int high_refresh);
extern "C" int64_t wsi_ps5_repeat_flip(void);
extern "C" int wsi_ps5_flip_modes(uint64_t *immediate, uint64_t *latched);
extern "C" int32_t sceAgcSuspendPoint(void);
static double clock_ms()
{
    timespec t = {};
    if (clock_gettime(CLOCK_MONOTONIC, &t))
        fail("clock");
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
static constexpr uint64_t kGpuTimeoutNs = 30000000000ull;
static constexpr unsigned kQueriesPerSet = 4;
static void begin_commands(VkCommandBuffer cmd)
{
    VK_OK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_OK(vkBeginCommandBuffer(cmd, &bi));
}
void PyroWaveVideoBackend::initialize(unsigned width, unsigned height, unsigned fps, bool chroma444,
                                      bool hdr, bool ten_bit, bool vsync, bool tv_safe,
                                      unsigned pacing, unsigned out_width, unsigned out_height,
                                      bool immediate_vrr_flips)
{
    ps5_stream_output_policy(pacing);
    const bool request_vrr = pacing == 2;
    // 120 Hz for streams above 60 FPS and for VRR, unless the user keeps VRR up to 60 FPS at
    // 60 Hz. The driver runs VRR at 59.94 Hz then, as it does when 120 Hz is refused
    // (radv/0010-vrr-at-standard-rate.patch).
    const bool prefer_high_refresh =
        fps > 60 ||
        (request_vrr && moonlight::vrr_wants_high_refresh(fps, moonlight::vrr_options()));
    const int output_flags = (prefer_high_refresh ? 1 : 0) | (request_vrr ? 2 : 0) |
                             (request_vrr && immediate_vrr_flips ? 4 : 0);
    // Paced+VRR follows the V-Sync setting, as the native path does: Off
    // flips at once (HSYNC) and may tear; On waits for the vblank, or flips at
    // once only while the display is idle when immediate VRR flips are on.
    refresh_ = 0;
    requested_ = 0;
    // VideoOut grants 120 Hz only to a title that declares it; the driver asks
    // VideoOut rather than reading param.json, which a packaged install cannot.
    if (wsi_ps5_configure_output(hdr, vsync, output_flags) != 0)
        fail("VideoOut still owned by previous session");
    if (!decoder_.initialize(c_, width, height, chroma444))
        fail("decoder initialize");
    // Unpaced decodes a newer frame while an older one waits for the display or is
    // still being rendered: one set for each of the three. The paced modes wait
    // for the GPU before they pace, so the previous picture is always finished.
    create_sets(pacing == 0 ? 3 : 1, width, height, ten_bit ? 10 : 8, chroma444);
    uint32_t n = 0;
    VK_OK(vkGetPhysicalDeviceDisplayPropertiesKHR(c_.physical, &n, nullptr));
    if (!n)
        fail("no display");
    std::vector<VkDisplayPropertiesKHR> displays(n);
    VK_OK(vkGetPhysicalDeviceDisplayPropertiesKHR(c_.physical, &n, displays.data()));
    VK_OK(vkGetDisplayModePropertiesKHR(c_.physical, displays[0].display, &n, nullptr));
    std::vector<VkDisplayModePropertiesKHR> modes(n);
    VK_OK(vkGetDisplayModePropertiesKHR(c_.physical, displays[0].display, &n, modes.data()));
    VkDisplayModeKHR selected = VK_NULL_HANDLE;
    for (auto &m : modes)
        log_line("display mode %ux%u %.3f Hz", m.parameters.visibleRegion.width,
                 m.parameters.visibleRegion.height, m.parameters.refreshRate / 1000.0);
    // The requested size first; 4K when the TV has no such mode.
    const auto pick = [&](unsigned w, unsigned h)
    {
        for (auto &m : modes)
        {
            if ((prefer_high_refresh || m.parameters.refreshRate < 70000) &&
                m.parameters.visibleRegion.width == w && m.parameters.visibleRegion.height == h &&
                m.parameters.refreshRate / 1000.0 > refresh_)
            {
                selected = m.displayMode;
                refresh_ = m.parameters.refreshRate / 1000.0;
            }
        }
    };
    pick(out_width, out_height);
    if (!selected && (out_width != 3840 || out_height != 2160))
    {
        log_line("no %ux%u mode: falling back to 3840x2160", out_width, out_height);
        out_width = 3840;
        out_height = 2160;
        pick(out_width, out_height);
    }
    if (!selected)
        fail("no 4K mode");
    if (prefer_high_refresh && refresh_ < 100)
        log_line("120Hz unavailable: explicit 60Hz fallback; %ux%u120 criterion pending", out_width,
                 out_height);
    VkDisplaySurfaceCreateInfoKHR si = {VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR};
    si.displayMode = selected;
    si.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    si.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    si.imageExtent = {out_width, out_height};
    VK_OK(vkCreateDisplayPlaneSurfaceKHR(c_.instance, &si, nullptr, &surface_));
    VkBool32 support = VK_FALSE;
    VK_OK(vkGetPhysicalDeviceSurfaceSupportKHR(c_.physical, c_.family, surface_, &support));
    if (!support)
        fail("queue cannot present");
    VkSurfaceCapabilitiesKHR caps;
    VK_OK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(c_.physical, surface_, &caps));
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
        fail("swapchain color attachment unsupported");
    VK_OK(vkGetPhysicalDeviceSurfaceFormatsKHR(c_.physical, surface_, &n, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(n);
    VK_OK(vkGetPhysicalDeviceSurfaceFormatsKHR(c_.physical, surface_, &n, formats.data()));
    const VkFormat target_format =
        hdr ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : VK_FORMAT_B8G8R8A8_UNORM;
    const VkColorSpaceKHR color_space =
        hdr ? VK_COLOR_SPACE_HDR10_ST2084_EXT : VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    bool found = false;
    for (auto f : formats)
        found |= f.format == target_format && f.colorSpace == color_space;
    if (!found)
        fail(hdr ? "HDR10 output unavailable on this display" : "BGRA8 SDR output unavailable");
    VkSwapchainCreateInfoKHR sc = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sc.surface = surface_;
    // Paced+VRR takes every image the display offers (five). With three, an
    // acquire right after a flip often found none free and waited for a vblank,
    // which an idle VRR panel only gives at its ~48 Hz minimum: every third
    // frame then reached the screen about 21 ms late (#93). VideoOut keeps five
    // buffers for each size anyway, so this costs no memory. Fixed refresh keeps
    // three: its vblanks come every refresh, and fewer images queue less.
    const uint32_t vrr_images = caps.maxImageCount ? std::min(caps.maxImageCount, 5u) : 5u;
    sc.minImageCount = std::max({3u, caps.minImageCount, request_vrr ? vrr_images : 0u});
    if (caps.maxImageCount && sc.minImageCount > caps.maxImageCount)
        fail("swapchain image count");
    sc.imageFormat = target_format;
    sc.imageColorSpace = color_space;
    sc.imageExtent = {out_width, out_height};
    sc.imageArrayLayers = 1;
    sc.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sc.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sc.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    sc.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sc.presentMode = vsync ? VK_PRESENT_MODE_FIFO_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR;
    sc.clipped = VK_TRUE;
    const VkResult swap_result = vkCreateSwapchainKHR(c_.device, &sc, nullptr, &swapchain_);
    if (swap_result != VK_SUCCESS)
        fail(hdr ? "HDR10 scanout could not initialize: verify TV HDR and PS5 HDR settings"
                 : "SDR scanout could not initialize");
    VK_OK(vkGetSwapchainImagesKHR(c_.device, swapchain_, &n, nullptr));
    images_.resize(n);
    views_.resize(n);
    rendered_.resize(n);
    VK_OK(vkGetSwapchainImagesKHR(c_.device, swapchain_, &n, images_.data()));
    VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (unsigned i = 0; i < n; ++i)
    {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = images_[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = sc.imageFormat;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_OK(vkCreateImageView(c_.device, &vi, nullptr, &views_[i]));
        VK_OK(vkCreateSemaphore(c_.device, &semaphore, nullptr, &rendered_[i]));
    }
    auto &conversion = renderer_.conversion;
    conversion.red_green[0] = hdr ? 1.4746f : 1.5748f;
    conversion.red_green[1] = hdr ? -0.164553f : -0.187324f;
    conversion.red_green[2] = hdr ? -0.571353f : -0.468124f;
    conversion.red_green[3] = ten_bit ? 512.0f / 1023.0f : 128.0f / 255.0f;
    conversion.blue_extent[0] = hdr ? 1.8814f : 1.8556f;
    conversion.blue_extent[3] = hdr ? 1.0f : 0.0f;
    conversion.range[0] = ten_bit ? 64.0f / 1023.0f : 16.0f / 255.0f;
    conversion.range[1] = ten_bit ? 1023.0f / 876.0f : 255.0f / 219.0f;
    conversion.range[2] = ten_bit ? 1023.0f / 896.0f : 255.0f / 224.0f;
    conversion.range[3] = tv_safe ? 1792.0f / 1920.0f : 1.0f;
    conversion.tone[3] = ten_bit && !hdr ? 1.0f / 255.0f : 0.0f;
    if (!hdr)
    {
        // Picture calibration (SDR only): contrast scales luma, contrast and saturation
        // the colour difference; the shader adds the bias and applies the gains.
        int values[4] = {};
        native_agc_calibration(values);
        const auto t =
            prosperolight::calibration::transform({values[0], values[1], values[2], values[3]});
        const float chroma = t.contrast * t.saturation;
        conversion.red_green[0] *= chroma;
        conversion.red_green[1] *= chroma;
        conversion.red_green[2] *= chroma;
        conversion.blue_extent[0] *= chroma;
        conversion.range[1] *= t.contrast;
        conversion.adjust[0] = t.gain[0];
        conversion.adjust[1] = t.gain[1];
        conversion.adjust[2] = t.gain[2];
        conversion.adjust[3] = t.bias;
    }
    std::vector<const Output *> planes;
    for (const auto &set : sets_)
        planes.push_back(set.planes.get());
    renderer_.initialize(c_, planes, sc.imageFormat, views_, out_width, out_height);
#if PROSPEROLIGHT_TEST_LAB
    if (prosperolight::test_lab::active())
        prosperolight::test_lab::context().backend_output(
            sc.imageExtent.width, sc.imageExtent.height, unsigned(refresh_ * 100.0 + 0.5), pacing,
            sc.presentMode == VK_PRESENT_MODE_FIFO_KHR,
            sc.imageColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT);
#endif
    log_line("presentation initialized %ux%u %.3f Hz %s %s images=%u picture_sets=%zu", out_width,
             out_height, refresh_,
             hdr       ? "HDR10"
             : ten_bit ? "10-bit SDR"
                       : "SDR",
             vsync ? "FIFO" : "IMMEDIATE", n, sets_.size());
}
void PyroWaveVideoBackend::create_sets(unsigned count, unsigned width, unsigned height,
                                       unsigned depth, bool chroma444)
{
    sets_.resize(count);
    newest_ = 0;
    image_held_ = false;
    VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = count * kQueriesPerSet;
    VK_OK(vkCreateQueryPool(c_.device, &qi, nullptr, &queries_));
    for (auto &set : sets_)
    {
        set.planes = std::make_unique<Output>(c_, width, height, depth, chroma444);
        VkCommandBuffer buffers[2] = {};
        VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = c_.pool;
        ai.commandBufferCount = 2;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        VK_OK(vkAllocateCommandBuffers(c_.device, &ai, buffers));
        set.decode = buffers[0];
        set.render = buffers[1];
        VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_OK(vkCreateFence(c_.device, &fi, nullptr, &set.decoded));
        VK_OK(vkCreateFence(c_.device, &fi, nullptr, &set.rendered));
        VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_OK(vkCreateSemaphore(c_.device, &si, nullptr, &set.acquired));
    }
}
bool PyroWaveVideoBackend::ingest(const uint8_t *data,
                                  const std::vector<PyroWaveFraming::Span> &spans, bool partial)
{
    decoder_.reset_frame();
    for (const auto &span : spans)
        if (!decoder_.push_packet(data + span.offset, span.size))
            return false;
    return partial ? pyrowave_decoder_decode_is_ready_with_sideband(decoder_.native_handle(), true,
                                                                    0, 0.9f, nullptr, 0)
                   : decoder_.frame_ready();
}
void PyroWaveVideoBackend::submit(VkCommandBuffer cmd, VkFence fence, VkSemaphore wait,
                                  VkSemaphore signal)
{
    VK_OK(vkResetFences(c_.device, 1, &fence));
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    info.waitSemaphoreCount = wait ? 1 : 0;
    info.pWaitSemaphores = &wait;
    info.pWaitDstStageMask = &stage;
    info.commandBufferCount = 1;
    info.pCommandBuffers = &cmd;
    info.signalSemaphoreCount = signal ? 1 : 0;
    info.pSignalSemaphores = &signal;
    VK_OK(vkQueueSubmit(c_.queue, 1, &info, fence));
    start_wanted_ = true;
}
void PyroWaveVideoBackend::start_submissions()
{
    if (!start_wanted_)
        return;
    start_wanted_ = false;
    // The console starts a submission at the next vblank unless a suspend
    // point follows it. RADV makes that call from a thread of its own, which
    // did not release this one in time: each frame started at the next
    // vblank, about 21 ms away on an idle VRR TV, and every third frame
    // reached the screen late (#93). The native presenter makes it on the
    // submitting thread, as here. It costs this thread about 0.3 ms, so a
    // decode shares it with its render when a display image is free at once.
    sceAgcSuspendPoint();
}
// Its fences are signalled: the set can be used again and its times read.
void PyroWaveVideoBackend::retire(PictureSet &set)
{
    set.decoding = false;
    if (!set.rendering)
        return; // Decoded, then superseded before it was rendered.
    set.rendering = false;
    if (!set.report)
        return;
    const uint64_t observed_us = uint64_t(clock_ms() * 1000.0);
    uint64_t t[kQueriesPerSet] = {};
    VK_OK(vkGetQueryPoolResults(c_.device, queries_, uint32_t(&set - sets_.data()) * kQueriesPerSet,
                                kQueriesPerSet, sizeof(t), t, sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT));
    const uint64_t mask =
        c_.timestamp_bits == 64 ? ~uint64_t(0) : (uint64_t(1) << c_.timestamp_bits) - 1;
    const double scale = c_.props.limits.timestampPeriod / 1e6;
    completed_.push_back({set.frame, set.source_us, observed_us,
                          double((t[1] - t[0]) & mask) * scale,
                          double((t[3] - t[2]) & mask) * scale});
}
void PyroWaveVideoBackend::finish(PictureSet &set)
{
    if (set.decoding)
        VK_OK(vkWaitForFences(c_.device, 1, &set.decoded, VK_TRUE, kGpuTimeoutNs));
    if (set.rendering)
        VK_OK(vkWaitForFences(c_.device, 1, &set.rendered, VK_TRUE, kGpuTimeoutNs));
    retire(set);
}
void PyroWaveVideoBackend::finish_renders()
{
    for (auto &set : sets_)
        if (set.rendering)
            finish(set);
}
bool PyroWaveVideoBackend::completion_pending() const
{
    return !completed_.empty() || std::any_of(sets_.begin(), sets_.end(), [](const PictureSet &set)
                                              { return set.rendering && set.report; });
}
bool PyroWaveVideoBackend::completed(CompletedPicture &picture)
{
    for (auto &set : sets_)
    {
        if (!set.rendering)
            continue;
        // The render follows its decode on one queue, so this fence covers both.
        const VkResult status = vkGetFenceStatus(c_.device, set.rendered);
        if (status == VK_NOT_READY)
            continue;
        VK_OK(status);
        finish(set);
    }
    if (completed_.empty())
        return false;
    picture = completed_.front();
    completed_.erase(completed_.begin());
    return true;
}
void PyroWaveVideoBackend::decode(int frame, uint64_t source_us)
{
    decode_started_ms_ = clock_ms();
    const unsigned index = (newest_ + 1) % unsigned(sets_.size());
    auto &set = sets_[index];
    finish(set);
    set.frame = frame;
    set.source_us = source_us;
    begin_commands(set.decode);
    set.planes->prepare(set.decode);
    const uint32_t query = index * kQueriesPerSet;
    vkCmdResetQueryPool(set.decode, queries_, query, 2);
    vkCmdWriteTimestamp(set.decode, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries_, query);
    if (!decoder_.decode(set.decode, *set.planes))
        fail("decode frame");
    vkCmdWriteTimestamp(set.decode, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries_, query + 1);
    VK_OK(vkEndCommandBuffer(set.decode));
    submit(set.decode, set.decoded, VK_NULL_HANDLE, VK_NULL_HANDLE);
    set.decoding = true;
    newest_ = index;
    decode_submitted_ms_ = clock_ms();
}
bool PyroWaveVideoBackend::acquire(uint64_t timeout_ns)
{
    if (image_held_)
        return true;
    auto &set = sets_[newest_];
    // A repeat uses the semaphore of the render before it.
    if (set.rendering)
        finish(set);
    VkResult result =
        vkAcquireNextImageKHR(c_.device, swapchain_, 0, set.acquired, VK_NULL_HANDLE, &image_);
    if (result == VK_TIMEOUT || result == VK_NOT_READY)
    {
        // The render has to wait: do not let the decode wait with it.
        start_submissions();
        if (timeout_ns)
            result = vkAcquireNextImageKHR(c_.device, swapchain_, timeout_ns, set.acquired,
                                           VK_NULL_HANDLE, &image_);
    }
    if (result == VK_TIMEOUT || result == VK_NOT_READY)
        return false; // The semaphore is untouched: safe to ask again.
    VK_OK(result);
    image_held_ = true;
    acquired_ms_ = clock_ms();
    return true;
}
VideoFrameTiming PyroWaveVideoBackend::present(void (*before_present)(void *), void *context,
                                               bool wait_for_prepared, bool repeat,
                                               bool (*admit_repeat)(void *))
{
    // Optional repeats yield before acquiring any WSI image/semaphore.
    // Once acquired, the existing GPU/present synchronization must complete.
    if (repeat && admit_repeat && !admit_repeat(context))
    {
        VideoFrameTiming skipped{};
        skipped.repeat_superseded = true;
        return skipped;
    }
    if (repeat)
    {
        decode_started_ms_ = decode_submitted_ms_ = clock_ms();
        if (!acquire(2000000))
        {
            VideoFrameTiming skipped{};
            skipped.repeat_skipped = true;
            return skipped; // No image/semaphore acquired: safe to resume on the next picture.
        }
    }
    if (!image_held_)
        fail("present without a display image");
    auto &set = sets_[newest_];
    const uint32_t query = newest_ * kQueriesPerSet + 2;
    const double record_started = clock_ms();
    begin_commands(set.render);
    vkCmdResetQueryPool(set.render, queries_, query, 2);
    vkCmdWriteTimestamp(set.render, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries_, query);
    if (renderer_.conversion.blue_extent[3] != 0.0f)
    {
        // Read per frame: the host reports its display's peak only after connecting.
        const auto tone = prosperolight::hdr::stream_curve();
        renderer_.conversion.tone[0] = tone.knee;
        renderer_.conversion.tone[1] = tone.inverse;
        renderer_.conversion.tone[2] = tone.third;
    }
    renderer_.render(set.render, newest_, image_);
    vkCmdWriteTimestamp(set.render, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries_, query + 1);
    VK_OK(vkEndCommandBuffer(set.render));
    const double recorded_at = clock_ms();
    submit(set.render, set.rendered, set.acquired, rendered_[image_]);
    start_submissions();
    set.rendering = true;
    set.report = !repeat;
    const double submitted_at = clock_ms();
    VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered_[image_];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &image_;
    // Decode/render are submitted immediately. Pace only the prepared image;
    // this fence is GPU completion, not physical display completion.
    if (wait_for_prepared)
        finish(set);
    const double prepared_at = clock_ms();
    if (before_present)
        before_present(context);
    const double paced_at = clock_ms();
    image_held_ = false;
    VK_OK(vkQueuePresentKHR(c_.queue, &pi));
    const double presented_at = clock_ms();
    ++requested_;
    VideoFrameTiming timing{};
    timing.cpu_ms = presented_at - decode_started_ms_;
    timing.decode_submit_ms = decode_submitted_ms_ - decode_started_ms_;
    timing.acquire_ms = acquired_ms_ - decode_submitted_ms_;
    timing.record_ms = recorded_at - record_started;
    timing.submit_ms = submitted_at - recorded_at;
    timing.prepared_wait_ms = prepared_at - submitted_at;
    timing.pacing_ms = paced_at - prepared_at;
    timing.present_ms = presented_at - paced_at;
    return timing;
}
int PyroWaveVideoBackend::repeat_flip()
{
    if (!swapchain_)
        return -1;
    const int64_t argument = wsi_ps5_repeat_flip();
    if (argument <= 0)
        return argument < INT32_MIN ? INT32_MIN : int(argument);
    // The WSI's flip argument is the truth the shown-argument waits compare with.
    requested_ = uint64_t(argument);
    return 1;
}
bool PyroWaveVideoBackend::flip_modes(uint64_t &immediate, uint64_t &latched) const
{
    immediate = latched = 0;
    return wsi_ps5_flip_modes(&immediate, &latched) != 0;
}
void PyroWaveVideoBackend::shutdown()
{
    if (sets_.empty())
        return;
    (void)vkDeviceWaitIdle(c_.device);
    renderer_.shutdown();
    decoder_.shutdown();
    for (auto &set : sets_)
    {
        const VkCommandBuffer buffers[2] = {set.decode, set.render};
        if (set.decode)
            vkFreeCommandBuffers(c_.device, c_.pool, 2, buffers);
        if (set.decoded)
            vkDestroyFence(c_.device, set.decoded, nullptr);
        if (set.rendered)
            vkDestroyFence(c_.device, set.rendered, nullptr);
        if (set.acquired)
            vkDestroySemaphore(c_.device, set.acquired, nullptr);
    }
    sets_.clear();
    completed_.clear();
    image_held_ = false;
    if (queries_)
        vkDestroyQueryPool(c_.device, queries_, nullptr);
    queries_ = VK_NULL_HANDLE;
    for (auto view : views_)
        vkDestroyImageView(c_.device, view, nullptr);
    views_.clear();
    for (auto sem : rendered_)
        vkDestroySemaphore(c_.device, sem, nullptr);
    rendered_.clear();
    if (swapchain_)
        vkDestroySwapchainKHR(c_.device, swapchain_, nullptr);
    if (surface_)
        vkDestroySurfaceKHR(c_.instance, surface_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
    surface_ = VK_NULL_HANDLE;
}
