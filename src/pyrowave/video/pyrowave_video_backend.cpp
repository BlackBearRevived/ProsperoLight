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
static constexpr unsigned kQueriesPerSet = 5;
static void begin_commands(VkCommandBuffer cmd)
{
    VK_OK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_OK(vkBeginCommandBuffer(cmd, &bi));
}
#if PROSPEROLIGHT_LSFG
#include "pyrowave_probe.hpp"
#if PROSPEROLIGHT_UPSCALE
#include "output_scaler.hpp"
#include "upscale_preferences.hpp"
#endif
#include "../lsfg/engine.hpp"
#include "../lsfg/cadence.hpp"
#include <thread>
#include <chrono>

struct DecodedPresenter::Interpolator
{
    pl_lsfg::Vulkan::Engine engine;
    PyroWaveRenderer history;
    prosperolight::postdecode::lsfg::Cadence cadence;
    bool capture{};
    // One lost observation restarts history. A second consecutive failure
    // after that restart disables generation until the stream reconnects.
    static constexpr unsigned loss_limit = 2;
    unsigned missed{}, samples{};
    uint64_t period{};

    Interpolator(VulkanContext &c, VkFormat format)
        : engine(c.device, c.physical, prosperolight::postdecode::lsfg::dll, {1920, 1080},
                 prosperolight::pyrowave::probe::flow_percent / 100.f, format)
    {
    }
};

bool DecodedPresenter::enable_lsfg()
{
    namespace install = prosperolight::postdecode::lsfg;
    bool source_size = extent_.width == 1920 && extent_.height == 1080;
#if PROSPEROLIGHT_UPSCALE
    source_size |= bool(scaler_);
#endif
    if (!c_.lsfg_supported || !source_size || refresh_ < 119 || refresh_ > 121 ||
        ps5_vrr_output_active())
    {
        log_line("LSFG unavailable: requires FP16, 1080p source composition and fixed 120 Hz");
        return false;
    }
    try
    {
        const auto format = PyroWaveRenderer::history_format(*output_);
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(c_.physical, format, &properties);
        constexpr auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                  VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                  VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
        if ((properties.optimalTilingFeatures & required) != required)
            fail("LSFG history format unavailable");
        auto candidate = std::make_shared<Interpolator>(c_, format);
        auto &e = candidate->engine;
        auto &history = candidate->history;
        candidate->period = uint64_t(1000000.0 / refresh_ + .5);
        history.conversion = renderer_.conversion;
        history.initialize_history(c_, *output_,
                                   {e.chain.Input(0).View(), e.chain.Input(1).View()});
        e.attach(renderer_);
        lsfg_ = std::move(candidate);
        log_line("LSFG 2x: %s verified, Eden FP16, 25 modules, %u%% flow, %llu KiB, midpoint "
                 "before real",
                 install::dll, prosperolight::pyrowave::probe::flow_percent,
                 static_cast<unsigned long long>(e.allocator.bytes / 1024));
        return true;
    }
    catch (const std::exception &error)
    {
        // No command buffer or swapchain image has been acquired for LSFG.
        log_line("LSFG unavailable (%s): %s", install::dll, error.what());
        return false;
    }
}

void DecodedPresenter::begin_pair(int32_t frame, uint64_t pts, uint64_t arrival, bool broken,
                                  bool queued, uint64_t decoded)
{
    midpoint = {};
    if (!lsfg_)
        return;
    auto &s = *lsfg_;
    if (s.missed >= Interpolator::loss_limit)
    {
        s.capture = false;
        midpoint.state = "hold-feedback";
        return;
    }
    const auto plan = s.cadence.begin(frame, pts, arrival, uint64_t(clock_ms() * 1000),
                                      broken || ps5_vrr_output_active(), queued, s.period, decoded);
    if (plan.reset)
        s.engine.reset();
    s.capture = plan.capture;
    midpoint.drain = plan.drain;
    midpoint.bridged = plan.bridged;
    midpoint.state = plan.reason;
}
#endif

#if PROSPEROLIGHT_UPSCALE
const UpscaleProfile *DecodedPresenter::active_upscale_profile() const
{
    return scaler_ ? &scaler_->profile : nullptr;
}
#endif
void DecodedPresenter::initialize(unsigned width, unsigned height, unsigned fps, bool chroma444,
                                  bool hdr, bool ten_bit, bool vsync, bool tv_safe, unsigned pacing,
                                  unsigned out_width, unsigned out_height, bool immediate_vrr_flips,
                                  bool probe_high_refresh, [[maybe_unused]] bool source_composition)
{
    display_ = {};
    ps5_stream_output_policy(pacing);
    const bool request_vrr = pacing == 2;
    // Only the fixed-output probe decouples a 60 FPS source from the display.
    // VRR up to 60 FPS runs at 59.94 Hz: asking for
    // 120 Hz sends 1440p to a TV without a 4K120 mode. The driver also tries VRR at
    // 59.94 Hz when 120 Hz is refused (radv/0010-vrr-at-standard-rate.patch).
    const bool prefer_high_refresh =
        fps > 60 || probe_high_refresh ||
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
    open_source(width, height, chroma444, ten_bit);
    // Unpaced decodes a newer frame while an older one waits for the display or is
    // still being rendered: one set for each of the three. The paced modes wait
    // for the GPU before they pace, so the previous picture is always finished.
    create_sets(pacing == 0 ? 3 : 1);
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
#if PROSPEROLIGHT_UPSCALE
    const bool upscale = fps == 60 && pacing == 1 && vsync && (!hdr || ten_bit) && !chroma444 &&
                         width == 1920 && height == 1080 && out_width == 3840 && out_height == 2160;
#endif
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
    conversion.set_signal(ten_bit, hdr, tv_safe);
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
#if PROSPEROLIGHT_UPSCALE
    const bool high = refresh_ >= 119 && refresh_ <= 121;
    if (upscale && (high || (refresh_ >= 59 && refresh_ <= 61)) && !ps5_vrr_output_active())
    {
        if (!profile_override_)
            profile_ = prosperolight::upscaling::session_profile();
        auto settings = profile_.effective(ten_bit, hdr);
        // LSFG composes both endpoints at 1080p. Even with enhancement off,
        // that pair still needs a plain size conversion to fill a 4K target.
        if (settings.filter == UpscaleProfile::Off && high && source_composition)
            settings = {UpscaleProfile::Linear, 0, false};
        else if (settings.filter != profile_.filter)
            log_line("upscale: filter %d unsupported for this signal, using bilinear",
                     int(profile_.filter));
        while (settings.filter != UpscaleProfile::Off)
        {
            try
            {
                scaler_ = std::make_shared<OutputScaler>();
                scaler_->initialize(c_, renderer_, *output_, sc.imageFormat, views_, settings);
                display_renderer_ = &scaler_->display;
                break;
            }
            catch (const std::exception &error)
            {
                renderer_.shutdown();
                scaler_.reset();
                if (settings.filter == UpscaleProfile::Linear)
                {
                    log_line("upscale unavailable, using standard output: %s", error.what());
                    break;
                }
                log_line("upscale filter unavailable, retrying bilinear: %s", error.what());
                settings = {UpscaleProfile::Linear, 0, false};
            }
        }
    }
    if (!scaler_)
#endif
    {
        std::vector<const Output *> planes;
        for (const auto &set : sets_)
            planes.push_back(set.planes);
        renderer_.initialize(c_, planes, sc.imageFormat, views_, out_width, out_height);
    }
    extent_ = sc.imageExtent;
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
void DecodedPresenter::create_sets(unsigned count)
{
    sets_.resize(count);
    newest_ = 0;
    image_held_ = start_wanted_ = decode_submitted_ = false;
    timestamp_mask_ =
        c_.timestamp_bits == 64 ? ~uint64_t(0) : (uint64_t(1) << c_.timestamp_bits) - 1;
    timestamp_ms_ = c_.props.limits.timestampPeriod / 1e6;
    VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = count * kQueriesPerSet;
    VK_OK(vkCreateQueryPool(c_.device, &qi, nullptr, &queries_));
    for (auto &set : sets_)
    {
        if (&set == &sets_.front())
            set.planes = output_.get();
        else
        {
            const auto &luma = output_->planes[0];
            set.own_planes =
                std::make_unique<Output>(c_, luma.width, luma.height, output_->bit_depth,
                                         output_->planes[1].width == luma.width);
            set.planes = set.own_planes.get();
        }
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
void PyroWaveVideoBackend::open_source(unsigned width, unsigned height, bool chroma444,
                                       bool ten_bit)
{
    if (!decoder_.initialize(c_, width, height, chroma444))
        fail("decoder initialize");
    output_ = std::make_unique<Output>(c_, width, height, ten_bit ? 10 : 8, chroma444);
}
void PyroWaveVideoBackend::record_source(VkCommandBuffer cmd, Output &planes)
{
    if (!decoder_.decode(cmd, planes))
        fail("decode frame");
}
void PyroWaveVideoBackend::close_source()
{
    decoder_.shutdown();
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
void DecodedPresenter::submit(VkCommandBuffer cmd, VkFence fence, VkSemaphore wait,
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
void DecodedPresenter::start_submissions()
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
void DecodedPresenter::report(const PictureSet &set, double decode_ms, double render_ms)
{
    completed_.push_back(
        {set.frame, set.source_us, uint64_t(clock_ms() * 1000.0), decode_ms, render_ms});
}
// Its fences are signalled: the set can be used again and its times read.
void DecodedPresenter::retire(PictureSet &set)
{
    set.decoding = false;
    if (!set.rendering)
        return; // Decoded, then superseded before it was rendered.
    set.rendering = false;
    // A repeat keeps the decode times of its picture in the pool.
    uint64_t t[kQueriesPerSet] = {};
    VK_OK(vkGetQueryPoolResults(c_.device, queries_, uint32_t(&set - sets_.data()) * kQueriesPerSet,
                                kQueriesPerSet, sizeof(t), t, sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT));
    const auto span = [&](unsigned from, unsigned to)
    { return double((t[to] - t[from]) & timestamp_mask_) * timestamp_ms_; };
    set.decode_ms = set.fresh ? span(0, 1) : 0.0;
    set.render_ms = span(2, 4);
    set.compose_ms = span(3, 4);
    set.end_ticks = t[4];
    if (set.report)
        report(set, set.decode_ms, set.render_ms);
}
void DecodedPresenter::finish(PictureSet &set)
{
    if (set.decoding)
        VK_OK(vkWaitForFences(c_.device, 1, &set.decoded, VK_TRUE, kGpuTimeoutNs));
    if (set.rendering)
        VK_OK(vkWaitForFences(c_.device, 1, &set.rendered, VK_TRUE, kGpuTimeoutNs));
    retire(set);
}
void DecodedPresenter::finish_renders()
{
    for (auto &set : sets_)
        if (set.rendering)
            finish(set);
}
bool DecodedPresenter::completion_pending() const
{
    return !completed_.empty() || std::any_of(sets_.begin(), sets_.end(), [](const PictureSet &set)
                                              { return set.rendering && set.report; });
}
bool DecodedPresenter::completed(CompletedPicture &picture)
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
void DecodedPresenter::decode(int frame, uint64_t source_us)
{
    decode_started_ms_ = clock_ms();
    if (renderer_.conversion.blue_extent[3] != 0.f)
        check_hdr_output(uint64_t(decode_started_ms_ * 1000));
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
    record_source(set.decode, *set.planes);
    vkCmdWriteTimestamp(set.decode, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries_, query + 1);
    VK_OK(vkEndCommandBuffer(set.decode));
    submit(set.decode, set.decoded, VK_NULL_HANDLE, VK_NULL_HANDLE);
    set.decoding = true;
    newest_ = index;
    decode_submitted_ = true;
    decode_submitted_ms_ = clock_ms();
}
bool DecodedPresenter::acquire(uint64_t timeout_ns)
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
// Observe only real draws. A midpoint and its paired real draw must see
// the same output policy. No query during acquisition or on the flip thread.
void DecodedPresenter::check_hdr_output(uint64_t now)
{
    using namespace prosperolight::hdr;
    if (!display_.due(now))
        return;
    const auto sample = ps5_hdr_output_status();
    const bool changed = display_.signal() == Signal::Unchecked || display_.last() != sample;
    const auto action = display_.observe(now, sample);
    if (changed || action != OutputMonitor::Action::None)
        log_line("HDR VideoOut handle=%08x rc=%08x resolution=%u range=%u refresh=%llu "
                 "flags=%016llx mode=%08x selected_x100=%u status=%s",
                 unsigned(sample.handle), unsigned(sample.rc), sample.resolution, sample.range,
                 (unsigned long long)sample.refresh, (unsigned long long)sample.flags, sample.mode,
                 unsigned(refresh_ * 100 + .5),
                 sample.signal() == Signal::Hdr   ? "HDR"
                 : sample.signal() == Signal::Sdr ? "SDR"
                                                  : "unknown");
    switch (action)
    {
    case OutputMonitor::Action::Retry:
    {
        const int rc = ps5_reassert_hdr(sample.handle);
        log_line(
            "HDR VideoOut persistent SDR, reassert PQ once rc=%08x, awaiting output confirmation",
            unsigned(rc));
        break;
    }
    case OutputMonitor::Action::Continue:
        // HDMI policy belongs to the console. Never feed SDR codes into
        // PQ-tagged buffers or tear down a live stream over this reading.
        log_line("HDR VideoOut still SDR, continuing PQ presentation and monitoring HDMI");
        break;
    case OutputMonitor::Action::Recovered:
        log_line("HDR VideoOut recovered, HDR output confirmed");
        break;
    case OutputMonitor::Action::None:
        break;
    }
}

VideoFrameTiming DecodedPresenter::present(void (*before_present)(void *), void *context,
                                           bool wait_for_prepared, bool repeat,
                                           bool (*admit_repeat)(void *), uint64_t repeat_timeout_ns,
                                           const PyroWaveProjection *projection, bool spatial_draw)
{
    // Optional repeats yield before acquiring any WSI image/semaphore.
    // Once acquired, the existing GPU/present synchronization must complete.
    if (repeat && admit_repeat && !admit_repeat(context))
    {
        VideoFrameTiming skipped{};
        skipped.repeat_superseded = true;
        return skipped;
    }
    const bool decoded = !repeat && decode_submitted_;
    if (!decoded)
    {
        decode_started_ms_ = decode_submitted_ms_ = clock_ms();
        if (!repeat && renderer_.conversion.blue_extent[3] != 0.f)
            check_hdr_output(uint64_t(decode_started_ms_ * 1000));
        if (!acquire(repeat ? repeat_timeout_ns : UINT64_MAX) && repeat)
        {
            VideoFrameTiming skipped{};
            skipped.repeat_skipped = true;
            return skipped; // No image/semaphore acquired: safe to resume on the next picture.
        }
    }
    if (!image_held_)
        fail("present without a display image");
    decode_submitted_ = false;
    // A repeat for the second picture of a pair overwrites these members.
    const double started = decode_started_ms_, decode_submitted = decode_submitted_ms_;
    auto &set = sets_[newest_];
    const VkCommandBuffer cmd = set.render;
    const uint32_t query = newest_ * kQueriesPerSet;
    const auto stamp = [&](unsigned n)
    { vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries_, query + n); };
    const double record_started = clock_ms();
    begin_commands(cmd);
    if (!repeat && !decoded)
    {
        set.planes->prepare(cmd);
        vkCmdResetQueryPool(cmd, queries_, query, 2);
        stamp(0);
        record_source(cmd, *set.planes);
        stamp(1);
    }
    vkCmdResetQueryPool(cmd, queries_, query + 2, 3);
    stamp(2);
    [[maybe_unused]] bool generated = false;
#if PROSPEROLIGHT_LSFG
    if (!repeat && lsfg_ && lsfg_->capture)
    {
        auto &s = *lsfg_;
        midpoint.start = uint64_t(clock_ms() * 1000);
        // Include history even on warmup, cuts and a real-only drain.
        s.history.render(cmd, *set.planes, unsigned(s.engine.count % 2));
        if (s.engine.settling && !midpoint.drain)
            midpoint.state = "after-cut";
        generated = s.engine.dispatch(cmd, !midpoint.drain);
        s.engine.select(renderer_, generated);
    }
#endif
    // Between interpolation and final composition.
    stamp(3);
    if (renderer_.conversion.blue_extent[3] != 0.0f)
    {
        // Read per frame: the host reports its display's peak only after connecting.
        const auto tone = prosperolight::hdr::stream_curve();
        renderer_.conversion.tone[0] = tone.knee;
        renderer_.conversion.tone[1] = tone.inverse;
        renderer_.conversion.tone[2] = tone.third;
    }
#if PROSPEROLIGHT_UPSCALE
    if (scaler_)
    {
        renderer_.render(cmd, *set.planes, 0);
        std::copy_n(renderer_.conversion.tone, 4, scaler_->display.conversion.tone);
        scaler_->record(cmd, image_);
    }
    else
#endif
        renderer_.render(cmd, *set.planes, image_, repeat ? projection : nullptr,
                         repeat && spatial_draw);
    stamp(4);
    VK_OK(vkEndCommandBuffer(cmd));
    const double recorded_at = clock_ms();
    submit(set.render, set.rendered, set.acquired, rendered_[image_]);
    start_submissions();
    set.rendering = true;
    set.fresh = !repeat;
    // A pair is reported once, with the times of its real picture.
    set.report = decoded && !generated;
    const double submitted_at = clock_ms();
    VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered_[image_];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &image_;
    // Decode/render are submitted immediately. Pace only the prepared image;
    // this fence is GPU completion, not physical display completion.
    double prepared_at = submitted_at, paced_at = submitted_at;
#if PROSPEROLIGHT_LSFG
    if (generated)
    {
        // The cut decision needs the finished picture.
        finish(set);
        renderer_.show_midpoint = false;
        if (lsfg_->engine.use_real())
        {
            // The GPU drew B directly. Publish once through the real pacing
            // callback and do not acquire a second WSI image for this pair.
            generated = false;
            midpoint.state = "scene-cut";
            if (decoded)
                report(set, set.decode_ms, set.render_ms);
        }
        else
            midpoint.submit = uint64_t(clock_ms() * 1000);
    }
#endif
    if (!generated)
    {
        if (wait_for_prepared)
            finish(set); // Returns at once when the wait above already ran.
        prepared_at = paced_at = clock_ms();
        if (before_present)
        {
            before_present(context);
            paced_at = clock_ms();
        }
    }
    image_held_ = false;
    VK_OK(vkQueuePresentKHR(c_.queue, &pi));
    const double presented_at = clock_ms();
    ++requested_;
#if PROSPEROLIGHT_UPSCALE
    if (scaler_)
    {
        finish(set);
        scaler_->measure(generated, set.end_ticks, timestamp_mask_, timestamp_ms_);
        if (!generated)
            scaler_->report(uint64_t(presented_at * 1000.));
    }
#endif
#if PROSPEROLIGHT_LSFG
    if (generated)
    {
        // The first flip is between the two real pictures. Confirm it before
        // publishing B, then reuse the decoded planes exactly once for B.
        const double decode_ms = set.decode_ms;
        midpoint.argument = requested_;
        midpoint.done = uint64_t(presented_at * 1000);
        midpoint.gpu = uint64_t(set.render_ms * 1000 + .5);
        midpoint.render = uint64_t(set.compose_ms * 1000 + .5);
        midpoint.after = midpoint.submit;
        midpoint.state = "unconfirmed";
        // At most one older real picture can be pending. Leave one
        // polling margin beyond two refreshes before draining the real.
        const auto timeout = midpoint.done + 2 * lsfg_->period + 1000;
        while (uint64_t(clock_ms() * 1000) < timeout)
        {
            const auto before = uint64_t(clock_ms() * 1000);
            const auto stats = ps5_presentation_stats();
            if (!stats.available || stats.failed || stats.shown > requested_)
                break;
            const auto observed = uint64_t(clock_ms() * 1000);
            midpoint.observe_previous(stats, before, observed);
            if (stats.shown == requested_)
            {
                midpoint.shown = stats;
                midpoint.by = observed;
                if (stats.vblank_available && midpoint.by - midpoint.after < lsfg_->period)
                    midpoint.vblank = stats.vblanks;
                midpoint.state = "interpolated";
                break;
            }
            midpoint.after = before;
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
#if PROSPEROLIGHT_UPSCALE
        if (scaler_ && midpoint.by)
            ++scaler_->confirmed;
#endif
        lsfg_->cadence.confirmed(midpoint.by);
        if (midpoint.by)
            lsfg_->missed = 0;
        else
        {
            lsfg_->engine.reset();
            if (++lsfg_->missed == Interpolator::loss_limit)
                log_line("LSFG paused for this stream after two unconfirmed flips, using Hold");
        }
        auto real = present(before_present, context, true, true, nullptr, UINT64_MAX);
        // Sample approximately once per second, after B is submitted.
        // The midpoint fence already published these coherent words. Never
        // read a texture, add a query or wait for telemetry.
        if (lsfg_->samples++ % 60 == 0)
            midpoint.tiles = lsfg_->engine.assisted_tiles();
        real.decode_ms = decode_ms;
        real.total_ms += decode_ms;
        real.decode_submit_ms = decode_submitted - started;
        if (decoded)
            report(set, decode_ms, real.render_ms);
        real.cpu_ms = clock_ms() - started;
        return real;
    }
#endif
    VideoFrameTiming timing{};
    if (!set.rendering)
    {
        timing.decode_ms = set.decode_ms;
        timing.render_ms = set.render_ms;
        timing.total_ms = set.decode_ms + set.render_ms;
    }
    timing.cpu_ms = presented_at - started;
    timing.decode_submit_ms = decode_submitted - started;
    timing.acquire_ms = acquired_ms_ - decode_submitted;
    timing.record_ms = recorded_at - record_started;
    timing.submit_ms = submitted_at - recorded_at;
    timing.prepared_wait_ms = prepared_at - submitted_at;
    timing.pacing_ms = paced_at - prepared_at;
    timing.present_ms = presented_at - paced_at;
    return timing;
}
int DecodedPresenter::repeat_flip()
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
bool DecodedPresenter::flip_modes(uint64_t &immediate, uint64_t &latched) const
{
    immediate = latched = 0;
    return wsi_ps5_flip_modes(&immediate, &latched) != 0;
}
void DecodedPresenter::shutdown()
{
    if (!output_)
        return;
    (void)vkDeviceWaitIdle(c_.device);
    close_source();
    renderer_.shutdown();
#if PROSPEROLIGHT_UPSCALE
    display_renderer_ = &renderer_;
    scaler_.reset();
#endif
#if PROSPEROLIGHT_LSFG
    lsfg_.reset();
    midpoint = {};
#endif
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
    image_held_ = decode_submitted_ = false;
    if (queries_)
        vkDestroyQueryPool(c_.device, queries_, nullptr);
    queries_ = VK_NULL_HANDLE;
    output_.reset();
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
