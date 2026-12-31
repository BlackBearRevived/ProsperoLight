// ProsperoLight - Spatial scaling from the 1080p picture to the 4K output.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ls1_scaler.hpp"
#include "pyrowave_renderer.hpp"
#include "upscale_profile.hpp"
#include <algorithm>
#include <memory>

// The existing submission fence protects both single-slot render targets.
// Never retain a picture for the next pair or sample the scanout image.
struct OutputScaler
{
    UpscaleProfile profile{};
    struct Target
    {
        VkDevice device{};
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view{};
        void create(VulkanContext &c, VkFormat format, unsigned w, unsigned h)
        {
            device = c.device;
            VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ii.imageType = VK_IMAGE_TYPE_2D;
            ii.extent = {w, h, 1};
            ii.format = format;
            ii.mipLevels = ii.arrayLayers = 1;
            ii.samples = VK_SAMPLE_COUNT_1_BIT;
            ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            VK_OK(vkCreateImage(device, &ii, nullptr, &image));
            VkMemoryRequirements req;
            vkGetImageMemoryRequirements(device, image, &req);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size;
            ai.memoryTypeIndex =
                c.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            VK_OK(vkAllocateMemory(device, &ai, nullptr, &memory));
            VK_OK(vkBindImageMemory(device, image, memory, 0));
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = image;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = format;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VK_OK(vkCreateImageView(device, &vi, nullptr, &view));
        }
        ~Target()
        {
            if (view)
                vkDestroyImageView(device, view, nullptr);
            if (image)
                vkDestroyImage(device, image, nullptr);
            if (memory)
                vkFreeMemory(device, memory, nullptr);
        }
    } resolved, enlarged;
    std::shared_ptr<pl_ls1::Scaler> ls1;
    PyroWaveRenderer easu, display;
    VkQueryPool timestamp{};
    struct Distribution
    {
        // 10 us bins, with a final overflow bin. No per-draw logging or allocations.
        unsigned bins[2001]{}, count{};
        void add(double us)
        {
            ++bins[unsigned(std::min(us / 10., 2000.))];
            ++count;
        }
        unsigned percentile(unsigned p) const
        {
            uint64_t sum = 0;
            for (unsigned i = 0; i < 2001; ++i)
            {
                sum += bins[i];
                if (sum * 100 >= uint64_t(count) * p)
                    return i * 10;
            }
            return 20000;
        }
    } times[2];
    moonlight::RateWindow generated_rate;
    uint64_t confirmed{};
    double sum_us[2]{};
    unsigned draws[2]{};
    void report(uint64_t now)
    {
        if (!generated_rate.update(now, confirmed))
            return;
        auto &stats = display.upscale;
        stats.generated_fps_x100 = generated_rate.fps_x100;
        stats.real_us = draws[0] ? unsigned(sum_us[0] / draws[0] + .5) : 0;
        stats.midpoint_us = draws[1] ? unsigned(sum_us[1] / draws[1] + .5) : 0;
        for (unsigned i = 0; i < 2; ++i)
        {
            sum_us[i] = 0;
            draws[i] = 0;
        }
    }
    void initialize(VulkanContext &c, PyroWaveRenderer &source, const Output &planes, VkFormat swap,
                    const std::vector<VkImageView> &views, UpscaleProfile settings)
    {
        profile = settings;
        const auto format = PyroWaveRenderer::history_format(planes);
#include "../../../build/upscale/resolve.inc"
#include "../../../build/upscale/easu_final.inc"
#include "../../../build/upscale/linear.inc"
#include "../../../build/upscale/cas.inc"
#include "../../../build/upscale/easu.inc"
#include "../../../build/upscale/rcas.inc"
#include "../../../build/upscale/luma.inc"
#include "../../../build/upscale/ls1.inc"
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(c.physical, format, &props);
        constexpr auto required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((props.optimalTilingFeatures & required) != required)
            fail("RGB scaling unsupported");
        resolved.create(c, format, 1920, 1080);
        source.initialize_target(c, {&planes}, format, {resolved.view}, 1920, 1080, false, true,
                                 VK_NULL_HANDLE, resolve_frag, sizeof(resolve_frag));
        auto input = resolved.view;
        if (profile.two_pass())
        {
            enlarged.create(c, format, 3840, 2160);
            easu.initialize_target(c, {&planes}, format, {enlarged.view}, 3840, 2160, false, true,
                                   input, easu_frag, sizeof(easu_frag));
            input = enlarged.view;
        }
        if (profile.ls1())
        {
            ls1 = pl_ls1::create(c, input, profile);
        }
        display.upscale = {unsigned(profile.filter),
                           profile.sharpness,
                           unsigned(profile.deband),
                           unsigned(profile.preview),
                           0,
                           0,
                           0};
        display.conversion = source.conversion;
        // RGB passes no longer need the calibration slots used by YUV conversion.
        display.conversion.adjust[0] = float(profile.sharpness) / 100.f;
        display.conversion.adjust[1] = float(profile.deband);
        display.conversion.adjust[2] = float(profile.preview);
        auto final = [&](const auto &code)
        {
            display.initialize_target(c, {&planes}, swap, views, 3840, 2160, false, false, input,
                                      code, sizeof(code), resolved.view);
        };
        if (ls1)
            final(ls1_frag);
        else if (profile.two_pass())
            final(rcas_frag);
        else if (profile.filter == UpscaleProfile::Fsr)
            final(easu_final_frag);
        else if (profile.filter == UpscaleProfile::Cas)
            final(cas_frag);
        else if (profile.filter == UpscaleProfile::Luma)
            final(luma_frag);
        else
            final(linear_frag);
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 1;
        VK_OK(vkCreateQueryPool(c.device, &qi, nullptr, &timestamp));
        log_line(
            "upscale: filter=%d sharpness=%u deband=%u preview=%u 1920x1080 %u-bit %s to 3840x2160",
            int(profile.filter), profile.sharpness, unsigned(profile.deband),
            unsigned(profile.preview), unsigned(planes.bit_depth),
            source.conversion.blue_extent[3] ? "HDR10" : "SDR");
    }
    void record(VkCommandBuffer cmd, unsigned index)
    {
        vkCmdResetQueryPool(cmd, timestamp, 0, 1);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, timestamp, 0);
        if (ls1)
        {
            pl_ls1::record(*ls1, cmd);
            display.draw(cmd, index, display.sources_.at(0).descriptors, nullptr);
            return;
        }
        auto pass = [&](PyroWaveRenderer &r, unsigned target)
        {
            VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &b, 0, nullptr, 0,
                                 nullptr);
            r.draw(cmd, target, r.sources_.at(0).descriptors, nullptr);
        };
        if (profile.two_pass())
            pass(easu, 0);
        pass(display, index);
    }
    void measure(bool midpoint, uint64_t end, uint64_t mask, double ms)
    {
        uint64_t start;
        if (vkGetQueryPoolResults(resolved.device, timestamp, 0, 1, sizeof(start), &start,
                                  sizeof(start), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
        {
            const double us = double((end - start) & mask) * ms * 1000.;
            times[midpoint].add(us);
            sum_us[midpoint] += us;
            ++draws[midpoint];
        }
    }
    ~OutputScaler()
    {
        if (timestamp)
            vkDestroyQueryPool(resolved.device, timestamp, nullptr);
        for (unsigned i = 0; i < 2; ++i)
        {
            auto &d = times[i];
            if (d.count)
                log_line("upscale: filter=%d %s n=%u GPU us p50=%u p95=%u p99=%u overflow=%u",
                         int(profile.filter), i ? "midpoint" : "real", d.count, d.percentile(50),
                         d.percentile(95), d.percentile(99), d.bins[2000]);
        }
    }
};
