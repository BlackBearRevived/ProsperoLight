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
    output_ = std::make_unique<Output>(c_, width, height, ten_bit ? 10 : 8, chroma444);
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
    VK_OK(vkCreateSemaphore(c_.device, &semaphore, nullptr, &acquired_));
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
    renderer_.initialize(c_, *output_, sc.imageFormat, views_, out_width, out_height);
#if PROSPEROLIGHT_TEST_LAB
    if (prosperolight::test_lab::active())
        prosperolight::test_lab::context().backend_output(
            sc.imageExtent.width, sc.imageExtent.height, unsigned(refresh_ * 100.0 + 0.5), pacing,
            sc.presentMode == VK_PRESENT_MODE_FIFO_KHR,
            sc.imageColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT);
#endif
    log_line("presentation initialized %ux%u %.3f Hz %s %s images=%u", out_width, out_height,
             refresh_,
             hdr       ? "HDR10"
             : ten_bit ? "10-bit SDR"
                       : "SDR",
             vsync ? "FIFO" : "IMMEDIATE", n);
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
    double start = clock_ms();
    unsigned index = 0;
    const VkResult acquire = vkAcquireNextImageKHR(
        c_.device, swapchain_, repeat ? 2000000 : UINT64_MAX, acquired_, VK_NULL_HANDLE, &index);
    if (repeat && (acquire == VK_TIMEOUT || acquire == VK_NOT_READY))
    {
        VideoFrameTiming skipped{};
        skipped.repeat_skipped = true;
        return skipped; // No image/semaphore acquired: safe to resume on the next picture.
    }
    VK_OK(acquire);
    const double acquired_at = clock_ms();
    c_.begin();
    if (!repeat)
        output_->prepare();
    vkCmdResetQueryPool(c_.cmd, c_.queries, 0, 4);
    vkCmdWriteTimestamp(c_.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, c_.queries, 0);
    if (!repeat && !decoder_.decode(c_.cmd, *output_))
        fail("decode frame");
    vkCmdWriteTimestamp(c_.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, c_.queries, 1);
    vkCmdWriteTimestamp(c_.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, c_.queries, 2);
    if (renderer_.conversion.blue_extent[3] != 0.0f)
    {
        // Read per frame: the host reports its display's peak only after connecting.
        const auto tone = prosperolight::hdr::stream_curve();
        renderer_.conversion.tone[0] = tone.knee;
        renderer_.conversion.tone[1] = tone.inverse;
        renderer_.conversion.tone[2] = tone.third;
    }
    renderer_.render(c_.cmd, *output_, index);
    vkCmdWriteTimestamp(c_.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, c_.queries, 3);
    VK_OK(vkEndCommandBuffer(c_.cmd));
    VK_OK(vkResetFences(c_.device, 1, &c_.fence));
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &acquired_;
    submit.pWaitDstStageMask = &stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &c_.cmd;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &rendered_[index];
    const double recorded_at = clock_ms();
    VK_OK(vkQueueSubmit(c_.queue, 1, &submit, c_.fence));
    // The console starts a submission at the next vblank unless a suspend
    // point follows it. RADV makes that call from a thread of its own, which
    // did not release this one in time: each frame started at the next
    // vblank, about 21 ms away on an idle VRR TV, and every third frame
    // reached the screen late (#93). The native presenter makes it on the
    // submitting thread, as here.
    sceAgcSuspendPoint();
    const double submitted_at = clock_ms();
    VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered_[index];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &index;
    // Decode/render are submitted immediately. Pace only the prepared image;
    // this fence is GPU completion, not physical display completion.
    double prepared_at = submitted_at, paced_at = submitted_at;
    if (before_present)
    {
        if (wait_for_prepared)
            VK_OK(vkWaitForFences(c_.device, 1, &c_.fence, VK_TRUE, 30000000000ull));
        prepared_at = clock_ms();
        before_present(context);
        paced_at = clock_ms();
    }
    VK_OK(vkQueuePresentKHR(c_.queue, &pi));
    const double presented_at = clock_ms();
    ++requested_;
    VK_OK(vkWaitForFences(c_.device, 1, &c_.fence, VK_TRUE, 30000000000ull));
    uint64_t t[4] = {};
    VK_OK(vkGetQueryPoolResults(c_.device, c_.queries, 0, 4, sizeof(t), t, sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT));
    uint64_t mask = c_.timestamp_bits == 64 ? ~uint64_t(0) : (uint64_t(1) << c_.timestamp_bits) - 1;
    double scale = c_.props.limits.timestampPeriod / 1e6;
    return {double((t[1] - t[0]) & mask) * scale,
            double((t[3] - t[2]) & mask) * scale,
            double((t[3] - t[0]) & mask) * scale,
            clock_ms() - start,
            acquired_at - start,
            recorded_at - acquired_at,
            submitted_at - recorded_at,
            prepared_at - submitted_at,
            paced_at - prepared_at,
            presented_at - paced_at,
            clock_ms() - presented_at};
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
    if (!output_)
        return;
    (void)vkDeviceWaitIdle(c_.device);
    renderer_.shutdown();
    decoder_.shutdown();
    output_.reset();
    for (auto view : views_)
        vkDestroyImageView(c_.device, view, nullptr);
    views_.clear();
    for (auto sem : rendered_)
        vkDestroySemaphore(c_.device, sem, nullptr);
    rendered_.clear();
    if (acquired_)
        vkDestroySemaphore(c_.device, acquired_, nullptr);
    if (swapchain_)
        vkDestroySwapchainKHR(c_.device, swapchain_, nullptr);
    if (surface_)
        vkDestroySurfaceKHR(c_.instance, surface_, nullptr);
    acquired_ = VK_NULL_HANDLE;
    swapchain_ = VK_NULL_HANDLE;
    surface_ = VK_NULL_HANDLE;
}
