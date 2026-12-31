// ps5-native-app-boilerplate / ProsperoLight - Vulkan presenter and scripted VideoOut.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#define PL_OFFSCREEN_FIXTURE_ONLY
#include "pan_vulkan.cpp"
#include "pyrowave/native_session.cpp"
#include "lsfg_install.hpp"
#if PROSPEROLIGHT_UPSCALE
#include "output_scaler.hpp"
#endif
#include <array>

namespace
{
namespace post = prosperolight::postdecode;
using post::HardwarePresenter;
enum class Response
{
    Normal,
    Timeout,
    Failed,
    Ahead,
    Unavailable
};
#if PROSPEROLIGHT_UPSCALE
constexpr unsigned factor = 2;
#else
constexpr unsigned factor = 1;
#endif
constexpr unsigned out_w = width * factor, out_h = height * factor;
struct Display
{
    unsigned refresh = 119880;
    bool high = true;
    std::vector<Image> *frames{};
    FILE *reference{};
    VkImage image[3]{};
    VkDeviceMemory memory[3]{};
    VkCommandBuffer copy{};
    Fixture *ref{};
    Response response{};
    unsigned opens{}, acquired{}, submitted{}, waits{}, calls{}, polls{}, real{}, generated{};
    bool vrr{}, missing{}, presenting{}, acquired_image{}, hdr{};
    unsigned queries{}, retries{};
    uint64_t time{};
    const char *file{};
    Image expect, first;
    unsigned pacing = 1, refused{}; // refused: acquisitions that find no free image
} screen;
#if PROSPEROLIGHT_UPSCALE
PFN_vkCreateImage create_image;
VkImage resolved_image{};
VkResult watch_source(VkDevice d, const VkImageCreateInfo *info, const VkAllocationCallbacks *alloc,
                      VkImage *out)
{
    if (info->extent.width != width || info->extent.height != height ||
        info->format != VK_FORMAT_R8G8B8A8_UNORM ||
        !(info->usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
        return create_image(d, info, alloc, out);
    if (info->usage & VK_IMAGE_USAGE_STORAGE_BIT)
        return create_image(d, info, alloc, out);
    assert(!resolved_image);
    auto copy = *info;
    copy.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    auto result = create_image(d, &copy, alloc, out);
    if (result == VK_SUCCESS)
        resolved_image = *out;
    return result;
}
#endif
PFN_vkWaitForFences wait_fences;
constexpr char path[] = "/data/prosperolight/lossless/Lossless.dll";

// Optional paired limited-range Y planes from compressed gameplay.
Image original;
unsigned samples{};
// Synthetic native 4K reference. Feed its 2x2 box reduction to the decoder fixture.
int chart(int x, int y)
{
    if (!original.empty())
        return std::clamp(int(original[y * 3840 + x]), 16, 235);
    if (y < 720)
        return (x + 3 * y / 5) % 97 < 43 ? 205 : 32;
    if (y < 1440)
        return x % 53 < 3 || y % 37 < 2 ? 224 : 48;
    return 16 + x * 219 / 3839;
}
Image reduced_chart()
{
    Image image(pixels);
    for (int y = 0; y < int(height); ++y)
        for (int x = 0; x < int(width); ++x)
        {
            int u = x * 2, v = y * 2;
            image[y * width + x] =
                (chart(u, v) + chart(u + 1, v) + chart(u, v + 1) + chart(u + 1, v + 1) + 2) / 4;
        }
    return image;
}
void capture(VkQueue queue, const VkPresentInfoKHR &pi)
{
    const unsigned slot = *pi.pImageIndices;
    assert(pi.swapchainCount == 1 && pi.waitSemaphoreCount == 1 && screen.acquired_image &&
           slot == screen.submitted % 3);
    auto &f = *screen.ref;
    auto cmd = screen.copy;
    VK_OK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK_OK(vkBeginCommandBuffer(cmd, &start));
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    image.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    image.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    image.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image.image = screen.image[slot];
    image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &image);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {out_w, out_h, 1};
    vkCmdCopyImageToBuffer(cmd, image.image, image.newLayout, f.staging, 1, &region);
#if PROSPEROLIGHT_UPSCALE
    if (screen.reference)
    {
        // Read both pictures in the fixture's existing capture submission.
        image.image = resolved_image;
        image.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        image.srcAccessMask |= VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &image);
        region.imageExtent = {width, height, 1};
        region.bufferOffset = out_w * out_h * 4;
        vkCmdCopyImageToBuffer(cmd, image.image, image.newLayout, f.staging, 1, &region);
    }
#endif
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                         &barrier, 0, nullptr, 0, nullptr);
    VK_OK(vkEndCommandBuffer(cmd));
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.pWaitSemaphores = pi.pWaitSemaphores;
    submit.waitSemaphoreCount = 1;
    submit.pWaitDstStageMask = &stage;
    submit.pCommandBuffers = &cmd;
    submit.commandBufferCount = 1;
    VK_OK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
    VK_OK(vkQueueWaitIdle(queue));
    if (screen.frames)
        screen.frames->emplace_back(f.data, f.data + out_w * out_h * 4);
    else
        assert(screen.expect.size() == pixels * 4);
    if (screen.reference)
    {
#if PROSPEROLIGHT_UPSCALE
        Image ref(pixels * 4);
        assert(fread(ref.data(), 1, ref.size(), screen.reference) == ref.size());
        auto *rgba = f.data + out_w * out_h * 4;
        for (unsigned i = 0; i < ref.size(); i += 4)
            std::swap(rgba[i], rgba[i + 2]);
        assert(!memcmp(ref.data(), rgba, ref.size()));
        if (screen.calls)
            assert(ref == screen.expect);
        else
            assert(ref != screen.expect);
        uint64_t error = 0, native[3]{};
        bool pattern = screen.submitted == 0 || !original.empty();
        int peak = 0;
        // Independent clamp-to-edge bilinear oracle, including the generated picture.
        for (int y = 0; y < int(out_h); ++y)
        {
            int y0 = y / 2, y1 = std::clamp(y0 + (y % 2 ? 1 : -1), 0, int(height) - 1);
            for (int x = 0; x < int(out_w); ++x)
            {
                int x0 = x / 2, x1 = std::clamp(x0 + (x % 2 ? 1 : -1), 0, int(width) - 1);
                auto dst = f.data + 4 * (y * out_w + x);
                assert(dst[3] == 255);
                if (pattern)
                {
                    int target = ((chart(x, y) - 16) * 255 + 109) / 219;
                    native[y / 720] += std::abs(int(dst[1]) - target);
                }
                for (int k = 0; k < 3; ++k)
                {
                    auto at = [&](int u, int v) { return ref[4 * (v * width + u) + k]; };
                    int value =
                        (9 * at(x0, y0) + 3 * (at(x1, y0) + at(x0, y1)) + at(x1, y1) + 8) / 16;
                    int diff = std::abs(value - int(dst[k]));
                    error += diff;
                    peak = std::max(peak, diff);
                }
            }
        }
        if (pattern)
        {
            const double area = out_w * 720.;
            if (!original.empty())
                printf("gameplay %u MAE %.4f\n", samples,
                       (native[0] + native[1] + native[2]) / (3. * area));
            else
            {
                printf("native 4K MAE slants=%.4f strokes=%.4f ramp=%.4f\n", native[0] / area,
                       native[1] / area, native[2] / area);
                assert(native[0] / area < 6 && native[1] / area < 20 && native[2] / area < 1);
            }
        }
        double mae = double(error) / (out_w * out_h * 3);
        printf("filter=%d %s vs CPU bilinear MAE %.4f max %d\n", PROSPEROLIGHT_UPSCALE_DEFAULT,
               screen.calls ? "real" : "midpoint", mae, peak);
        assert(PROSPEROLIGHT_UPSCALE_DEFAULT == 1 ? peak <= 1 : (mae > 0.01 && mae < 18.0));
#else
        assert(fwrite(f.data, 1, pixels * 4, screen.reference) == pixels * 4);
#endif
    }
    if (screen.calls)
    {
        assert(screen.calls == 1);
        if (factor == 1)
            assert(!memcmp(screen.expect.data(), f.data, pixels * 4));
        ++screen.real;
    }
    else
    {
        assert(screen.first.empty());
        screen.first.assign(f.data, f.data + out_w * out_h * 4);
        ++screen.generated;
    }
    ++screen.submitted;
    screen.acquired_image = false;
}
void intercept(Fixture &f)
{
    screen.ref = &f;
    auto &c = f.c;
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = c.pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_OK(vkAllocateCommandBuffers(c.device, &ai, &screen.copy));
    wait_fences = vkWaitForFences;
    vkWaitForFences = [](VkDevice d, uint32_t n, const VkFence *a, VkBool32 all, uint64_t t)
    {
        if (screen.presenting)
            ++screen.waits;
        return wait_fences(d, n, a, all, t);
    };
    vkGetPhysicalDeviceDisplayPropertiesKHR =
        [](VkPhysicalDevice, uint32_t *n, VkDisplayPropertiesKHR *p)
    {
        *n = 1;
        if (p)
            p->display = reinterpret_cast<VkDisplayKHR>(1);
        return VK_SUCCESS;
    };
    vkGetDisplayModePropertiesKHR =
        [](VkPhysicalDevice, VkDisplayKHR, uint32_t *n, VkDisplayModePropertiesKHR *p)
    {
        *n = 1;
        if (p)
            *p = {reinterpret_cast<VkDisplayModeKHR>(2), {{out_w, out_h}, screen.refresh}};
        return VK_SUCCESS;
    };
    vkCreateDisplayPlaneSurfaceKHR = [](VkInstance, const VkDisplaySurfaceCreateInfoKHR *,
                                        const VkAllocationCallbacks *, VkSurfaceKHR *p)
    {
        *p = reinterpret_cast<VkSurfaceKHR>(3);
        return VK_SUCCESS;
    };
    vkGetPhysicalDeviceSurfaceSupportKHR = [](VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32 *p)
    {
        *p = VK_TRUE;
        return VK_SUCCESS;
    };
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR =
        [](VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR *p)
    {
        *p = {};
        p->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        p->minImageCount = p->maxImageCount = 3;
        return VK_SUCCESS;
    };
    vkGetPhysicalDeviceSurfaceFormatsKHR =
        [](VkPhysicalDevice, VkSurfaceKHR, uint32_t *n, VkSurfaceFormatKHR *p)
    {
        *n = 1;
        if (p)
            *p = screen.hdr ? VkSurfaceFormatKHR{VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                                                 VK_COLOR_SPACE_HDR10_ST2084_EXT}
                            : VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM,
                                                 VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
        return VK_SUCCESS;
    };
    vkCreateSwapchainKHR = [](VkDevice d, const VkSwapchainCreateInfoKHR *i,
                              const VkAllocationCallbacks *, VkSwapchainKHR *p)
    {
        assert(i->minImageCount == 3 && i->presentMode == VK_PRESENT_MODE_FIFO_KHR);
        *p = reinterpret_cast<VkSwapchainKHR>(4);
        for (int k = 0; k < 3; ++k)
        {
            VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ii.imageType = VK_IMAGE_TYPE_2D;
            ii.format = i->imageFormat;
            ii.extent = {out_w, out_h, 1};
            ii.mipLevels = ii.arrayLayers = 1;
            ii.samples = VK_SAMPLE_COUNT_1_BIT;
            ii.usage = i->imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            VK_OK(vkCreateImage(d, &ii, nullptr, &screen.image[k]));
            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(d, screen.image[k], &req);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size;
            ai.memoryTypeIndex =
                screen.ref->c.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            VK_OK(vkAllocateMemory(d, &ai, nullptr, &screen.memory[k]));
            VK_OK(vkBindImageMemory(d, screen.image[k], screen.memory[k], 0));
        }
        return VK_SUCCESS;
    };
    vkGetSwapchainImagesKHR = [](VkDevice, VkSwapchainKHR, uint32_t *n, VkImage *p)
    {
        *n = 3;
        if (p)
            std::copy_n(screen.image, 3, p);
        return VK_SUCCESS;
    };
    vkAcquireNextImageKHR =
        [](VkDevice, VkSwapchainKHR, uint64_t, VkSemaphore sem, VkFence f, uint32_t *n)
    {
        assert(!screen.acquired_image && !f && sem);
        if (screen.refused)
        {
            --screen.refused;
            return VK_NOT_READY;
        }
        screen.acquired_image = true;
        *n = screen.acquired++ % 3;
        VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        s.signalSemaphoreCount = 1;
        s.pSignalSemaphores = &sem;
        return vkQueueSubmit(screen.ref->c.queue, 1, &s, VK_NULL_HANDLE);
    };
    vkQueuePresentKHR = [](VkQueue q, const VkPresentInfoKHR *p)
    {
        capture(q, *p);
        return VK_SUCCESS;
    };
    vkDestroySwapchainKHR = [](VkDevice d, VkSwapchainKHR, const VkAllocationCallbacks *)
    {
        for (int i = 0; i < 3; ++i)
        {
            vkDestroyImage(d, screen.image[i], nullptr);
            vkFreeMemory(d, screen.memory[i], nullptr);
        }
    };
    vkDestroySurfaceKHR = [](VkInstance, VkSurfaceKHR, const VkAllocationCallbacks *) {};
}
} // namespace
// Redirect exactly the production path to the operator's file for this process.
extern "C" FILE *__real_fopen(const char *, const char *);
extern "C" FILE *__wrap_fopen(const char *name, const char *mode)
{
#if PROSPEROLIGHT_UPSCALE
    if (!std::strcmp(name, post::lsfg::ls1_cache))
    {
        const auto *cache = getenv("PL_TEST_LS1");
        return cache ? __real_fopen(cache, mode) : nullptr;
    }
#endif
    if (!std::strcmp(name, path))
    {
        assert(!std::strcmp(mode, "rb"));
        ++screen.opens;
        return screen.missing ? nullptr : __real_fopen(screen.file, mode);
    }
    assert(!std::strstr(name, "Lossless.dll"));
    return __real_fopen(name, mode);
}
extern "C" int __real_clock_gettime(clockid_t, timespec *);
extern "C" int __wrap_clock_gettime(clockid_t id, timespec *t)
{
    if (!screen.presenting || id != CLOCK_MONOTONIC)
        return __real_clock_gettime(id, t);
    screen.time += 5;
    t->tv_sec = screen.time / 1000000;
    t->tv_nsec = long((screen.time % 1000000) * 1000);
    return 0;
}
extern "C" int prosperolight_logs_enabled()
{
    return 0;
}
extern "C" int wsi_ps5_configure_output(int hdr, int sync, int flags)
{
    assert(bool(hdr) == screen.hdr && sync && flags == int(screen.high));
    return 0;
}
void ps5_stream_output_policy(unsigned mode)
{
    assert(mode == screen.pacing);
}
void native_agc_calibration(int values[4])
{
    std::fill_n(values, 4, 0);
}
prosperolight::hdr::OutputStatus ps5_hdr_output_status()
{
    assert(screen.hdr && !screen.acquired_image);
    const unsigned n = screen.queries++;
    return {9, n == 1 ? -1 : 0, 2, n == 0 ? 0u : n >= 9 ? 2u : 1u, 13, 0xb00000000ULL};
}
int ps5_reassert_hdr(int handle)
{
    assert(handle == 9 && screen.hdr && !screen.acquired_image);
    ++screen.retries;
    return -1; // A refused retag must not abort playback.
}
bool ps5_vrr_output_active()
{
    return screen.vrr;
}
PresentationStats ps5_presentation_stats()
{
    assert(screen.presenting && screen.calls == 0 && screen.submitted >= 3);
    ++screen.polls;
    const uint64_t count = screen.submitted;
    PresentationStats out{count, count, count, 0, 100 + count, true, true};
    switch (screen.response)
    {
    case Response::Normal:
        if (screen.polls <= 2)
        {
            out.shown -= 3 - screen.polls;
            out.flip_count = out.shown;
            out.vblanks = 100 + out.shown;
        }
        break;
    case Response::Timeout:
        --out.shown;
        screen.time += 4000;
        break;
    case Response::Unavailable:
        out.available = false;
        break;
    case Response::Failed:
        ++out.failed;
        break;
    case Response::Ahead:
        ++out.shown;
        break;
    }
    return out;
}
// A deferred poll can confirm only the immediately preceding real flip.
// Reuse the presenter observations in the same telemetry stage as the client.
void verify_recovery(HardwarePresenter &p)
{
    const auto &m = p.midpoint;
    assert(m.by && m.previous_by && m.previous.shown + 1 == m.argument);
    for (unsigned trial = 0; trial < 4; ++trial)
    {
        post::Stage stage(Mode::Lsfg, 11988, width, height, {width, height}, false, false);
        assert(stage.trace.enabled());
        Sample prior{};
        prior.frame = 1;
        prior.real.argument = m.previous.shown - (trial == 1);
        prior.real.submit_us = m.previous_after - 2000;
        prior.real.after_us = prior.real.submit_us;
        prior.arrival_us = prior.real.submit_us - 1000;
        if (trial == 2)
            prior.real.by_us = m.previous_after - 100;
        auto backup = p.midpoint;
        if (trial == 3)
            p.midpoint.previous.failed = 1;
        stage.trace.append(prior);
        auto *saved = stage.trace.current();
        Sample sample{};
        sample.frame = 2;
        sample.real.argument = p.requested();
        sample.real.submit_us = m.by + 150;
        sample.arrival_us = m.start - 500;
        auto time = sample.real.submit_us + 100;
        const auto next = [&] { return time += 10; };
        const auto poll = [&]
        {
            return PresentationStats{p.requested(), p.requested(), p.requested(), 0,
                                     m.vblank + 1,  true,          true};
        };
        const auto no_repeat = [](Sample &, uint64_t) -> const char *
        {
            assert(false);
            return "unused";
        };
        assert(stage.trace.real_flips(m.shown, m.argument) == m.shown.flip_count - 1);
        stage.after_real(
            p, sample, false, 200, next, poll, [](uint64_t) { return false; }, no_repeat,
            [] { assert(false); });
        assert(saved->lsfg_polled == (trial == 0));
        assert(saved->real.by_us == (trial == 0 ? m.previous_by : prior.real.by_us));
        assert(saved->real.vblank == (trial == 0 ? m.previous.vblanks : 0));
        assert(sample.redraw.argument + 1 == sample.real.argument && sample.redraw.by_us == m.by);
        assert(sample.lsfg_tiles == m.tiles && sample.redraw.render_us == m.render);
        assert(sample.redraw.render_us <= sample.redraw.gpu_us);
        assert(stage.trace.real_flips(m.shown) == m.shown.flip_count - 1);
        assert(stage.trace.real_flips(m.previous) == m.previous.flip_count);
        p.midpoint = backup;
    }
    puts("Late prior-flip recovery, rejection and unique real counts passed");
}

static void hdr_playback(VulkanContext &c)
{
    constexpr unsigned stride = 1920 * 1088 * 3, bytes = 2 * stride;
    Image storage(bytes + 16384);
    auto *base = storage.data() + ((-uintptr_t(storage.data())) & 16383);
    auto *dst = reinterpret_cast<uint16_t *>(base);
    std::fill_n(dst, width * 1088, 64);
    std::fill_n(dst + width * 1088, width * 544, 512);
    screen.expect.resize(pixels * 4);
    for (unsigned i = 0; i < pixels; i++)
        screen.expect[4 * i + 3] = 192;
    HardwarePresenter p(c);
    p.preflight({base, bytes, stride, width, height, true, true});
    vkCreateRenderPass = offscreen_pass;
    p.initialize(width, height, 60, false, true, true, true, false, 1, width, height, false, true);
    vkCreateRenderPass = create_pass;
    assert(p.enable_lsfg());
    // Three adjacent frames in each one-second window keep the test
    // short while exercising actual 2x pairs before and after recovery.
    for (unsigned n = 0; n < 11; n++)
        for (unsigned j = 0; j < 3; j++)
        {
            const auto arrival = 1000000ULL + n * 1100000ULL + j * 16667ULL;
            screen.time = arrival + 2500;
            screen.calls = screen.polls = 0;
            screen.first.clear();
            screen.presenting = true;
            p.begin_pair(3 * n + j + 1, arrival, arrival, false, false, arrival + 2400);
            p.real({base, stride, 0, width, 1088}, [](void *) { ++screen.calls; }, nullptr);
            screen.presenting = false;
        }
    assert(screen.queries == 11 && screen.retries == 1);
    assert(screen.real == 33 && screen.generated == 11 && p.requested() == 44);
    puts("HDR status unavailable, sustained SDR, refused retry and late HDR passed with 33 exact "
         "real frames and 11 midpoints");
}

#if PROSPEROLIGHT_UPSCALE
#include "upscale_profiles.hpp"
#endif
int main(int argc, char **argv)
{
    assert((argc == 2 || argc == 3) && std::strcmp(path, post::lsfg::dll) == 0);
    screen.hdr = argc == 3 && std::strcmp(argv[2], "--hdr") == 0;
#if PROSPEROLIGHT_UPSCALE
    if (argc == 3 && std::strcmp(argv[2], "--standalone") == 0)
    {
        selected = Mode::Off;
        screen.file = argv[1];
        VulkanContext context;
        context.init(false, true);
        assert(!context.lsfg_supported);
        Fixture ref(context);
        intercept(ref);
        check_standalone(context);
        return 0;
    }
    const bool profiles = argc == 3 && std::strcmp(argv[2], "--profiles") == 0;
#else
    constexpr bool profiles = false;
#endif
    if (argc == 3 && !screen.hdr && !profiles)
    {
        screen.reference = fopen(argv[2], factor == 1 ? "wb" : "rb");
        assert(screen.reference);
    }
    if ((profiles || screen.reference) && getenv("PL_TEST_PERFORMANCE"))
        prosperolight::pyrowave::probe::flow_percent = 50;
    selected = Mode::Lsfg;
    screen.file = argv[1];
    VulkanContext c;
    c.init(false, true);
    assert(c.lsfg_supported);
    Fixture ref(c);
    intercept(ref);
#if PROSPEROLIGHT_UPSCALE
    if (profiles)
    {
        check_profiles(c);
        return 0;
    }
#endif
    if (screen.hdr)
    {
        hdr_playback(c);
        return 0;
    }
    using P = TestPool;
    Image storage(P::bytes + 16384, 0x88);
    auto *base = storage.data() + ((-uintptr_t(storage.data())) & 16383);
    HardwarePresenter p(c);
    p.preflight({base, P::bytes, P::stride, width, height});
    vkCreateRenderPass = offscreen_pass;
#if PROSPEROLIGHT_UPSCALE
    create_image = vkCreateImage;
    assert(p.set_upscale_profile({})); // Independent of saved launcher settings.
    vkCreateImage = watch_source;
#endif
    p.initialize(width, height, 60, false, false, false, true, false, 1, out_w, out_h, false, true);
#if PROSPEROLIGHT_UPSCALE
    vkCreateImage = create_image;
    assert(resolved_image);
    assert(p.active_upscale_profile()->filter == UpscaleProfile{}.filter);
    if (UpscaleProfile{}.ls1())
    {
        assert(screen.opens == 1);
        screen.opens = 0;
    }
#endif
    vkCreateRenderPass = create_pass;
    screen.vrr = true;
    assert(!p.enable_lsfg() && !screen.opens);
    screen.vrr = false;
    c.lsfg_supported = false;
    assert(!p.enable_lsfg() && !screen.opens);
    c.lsfg_supported = true;
    screen.missing = true;
    assert(!p.enable_lsfg() && screen.opens == 1);
    screen.missing = false;
    int number = 0;
    uint64_t pts = 1000;
    auto one = [&](const char *state, Image y, Response response = Response::Normal,
                   bool partial = false, bool queued = false, unsigned step = 16667)
    {
        ++number;
        pts += step;
        const unsigned slot = number % P::slots;
        auto *dst = base + slot * P::stride;
        for (unsigned i = 0; i < height; i++)
            memcpy(dst + i * P::pitch, y.data() + i * width, width);
        for (unsigned i = 0; i < height / 2; ++i)
            for (unsigned x = 0; x < width; x += 2)
            {
                auto *uv = dst + (P::rows + i) * P::pitch + x;
                uv[0] = screen.reference && (number == 1 || !original.empty()) ? 128 : 103;
                uv[1] = screen.reference && (number == 1 || !original.empty()) ? 128 : 148;
            }
        y.resize(pixels * 3 / 2, 103);
        std::fill(y.begin() + pixels * 5 / 4, y.end(), 148);
        if (screen.reference && (number == 1 || !original.empty()))
            std::fill(y.begin() + pixels, y.end(), 128);
        ref.upload(y, true);
        screen.expect = ref.draw(nullptr, false, true);
        for (size_t k = 0; k < screen.expect.size(); k += 4)
            std::swap(screen.expect[k], screen.expect[k + 2]);
        screen.first.clear();
        screen.calls = screen.polls = 0;
        screen.response = response;
        const auto before = screen.submitted;
        const uint64_t arrival = 1000000 + number * 16667;
        screen.time = arrival + 2500;
        screen.presenting = true;
        p.begin_pair(number, pts, arrival, partial, queued, arrival + 2400);
        auto timing = p.real(
            {dst, P::stride, slot, P::pitch, P::rows}, [](void *) { ++screen.calls; }, nullptr);
        screen.presenting = false;
        std::memset(dst, 0xf1, P::stride);
        auto &m = p.midpoint;
        printf("%2d  %s  %u submissions, %u polls\n", number, m.state, screen.submitted - before,
               screen.polls);
        assert(screen.real == unsigned(number) && screen.calls == 1 && !timing.repeat_skipped);
        assert(screen.submitted == screen.acquired && screen.waits == screen.acquired &&
               screen.submitted == p.requested());
        assert(state == std::string_view(m.state));
        const bool extra = state == "interpolated"sv || state == "unconfirmed"sv;
        assert(screen.submitted - before == 1 + unsigned(extra));
        assert(bool(m.argument) == extra && m.drain == queued && m.bridged == (step == 29167));
        if (extra)
        {
            assert(m.argument + 1 == p.requested() && !screen.first.empty());
            assert(m.render <= m.gpu);
            assert((m.tiles >= 0) == (screen.submitted == unsigned(number) + 1) && m.tiles <= 510);
            assert(m.start <= m.submit && m.submit <= m.done);
            if (response == Response::Normal)
            {
                assert(m.by >= m.done && m.vblank == m.argument + 100 &&
                       m.shown.shown == m.argument);
                assert(m.previous_by && m.previous.shown + 1 == m.argument &&
                       m.previous_after <= m.previous_by && m.previous_by < m.by);
                assert(screen.polls == 3);
            }
            else
                assert(!m.by && !m.vblank && !m.shown.available);
        }
        else
            assert(screen.first.empty() && !screen.polls);
        if (response == Response::Timeout)
            assert(screen.polls == 5);
    };
    auto pan = [&]() { return scene(number * 12, 0); };
    one("warmup", screen.reference ? reduced_chart()
                                   : pan()); // Ordinary Hold after a failed private file load.
    if (screen.reference && getenv("PL_TEST_LUMA_PAIRS"))
    {
        auto *file = fopen(getenv("PL_TEST_LUMA_PAIRS"), "rb");
        assert(file);
        original.resize(4 * pixels);
        Image decoded(pixels);
        while (size_t n = fread(original.data(), 1, original.size(), file))
        {
            assert(n == original.size() && fread(decoded.data(), 1, pixels, file) == pixels);
            ++samples;
            one("warmup", decoded);
        }
        assert(feof(file) && samples && fclose(file) == 0);
        original.clear();
    }
    assert(p.enable_lsfg() && screen.opens == 2);
    one("restart", pan());
    one("warmup", pan());
    one("interpolated", pan());
    assert(screen.first != screen.expect);
    if (screen.reference)
    {
        assert(screen.submitted == 5 + samples && screen.generated == 1 &&
               screen.waits == 5 + samples);
        assert(fclose(screen.reference) == 0);
        return 0;
    }
    verify_recovery(p);
    one("interpolated", pan(), Response::Normal, false, false, 29167);
    one("backlog", pan(), Response::Normal, false, true);
    one("interpolated", pan());
    one("discontinuity", pan(), Response::Normal, true);
    one("restart", pan());
    one("warmup", pan());
    one("scene-cut", Image(pixels, 235));
    one("after-cut", Image(pixels, 235));
    one("interpolated", Image(pixels, 235));
    screen.vrr = true;
    one("discontinuity", pan());
    screen.vrr = false;
    one("restart", pan());
    one("warmup", pan());
    // An isolated miss rebuilds history. A good observed pair clears the
    // previous failure, including after a timeout.
    for (auto error : {Response::Timeout, Response::Ahead, Response::Unavailable})
    {
        one("unconfirmed", pan(), error);
        one("restart", pan());
        one("warmup", pan());
        one("interpolated", pan());
    }
    one("unconfirmed", pan(), Response::Failed);
    one("restart", pan());
    one("warmup", pan());
    one("unconfirmed", pan(), Response::Timeout);
    for (int i = 0; i < 6; ++i)
        one("hold-feedback", pan());
    assert(screen.opens == 2 && screen.submitted == screen.generated + screen.real);
    printf("Presenter passed. %u exact real frames, %u extras, %u waits\n", screen.real,
           screen.generated, screen.waits);
}
