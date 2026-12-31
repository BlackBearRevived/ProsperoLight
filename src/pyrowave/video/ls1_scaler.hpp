// ProsperoLight - Private LS1 compute graph for the 1080p to 4K SDR output path.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../lsfg/engine.hpp"
#include "upscale_profile.hpp"

namespace pl_ls1
{
namespace install = prosperolight::postdecode::lsfg;
namespace gpu = pl_lsfg::Vulkan;
inline std::vector<uint32_t> verified(const char *path, size_t bytes,
                                      const std::array<uint8_t, 32> &expected)
{
    std::unique_ptr<FILE, decltype(&fclose)> f(fopen(path, "rb"), fclose);
    std::vector<uint32_t> data(bytes / 4);
    std::array<uint8_t, 32> actual{};
    if (!f || fread(data.data(), 1, bytes, f.get()) != bytes || fgetc(f.get()) != EOF ||
        ferror(f.get()) ||
        mbedtls_sha256(reinterpret_cast<const uint8_t *>(data.data()), bytes, actual.data(), 0) ||
        actual != expected)
        throw std::runtime_error("LS1 requires matching private DLL and cache");
    return data;
}

// All stages use the existing submission and fence. No GPU resource is allocated
// or updated between a corrected midpoint and its real picture.
class Scaler
{
    gpu::Device dev;
    gpu::MemoryAllocator alloc;
    gpu::vk::Sampler sampler;
    gpu::vk::Buffer params;
    struct Stage
    {
        gpu::vk::Image image;
        gpu::vk::ImageView view;
        gpu::vk::DescriptorSetLayout descriptors;
        gpu::vk::PipelineLayout layout;
        gpu::vk::Pipeline pipeline;
        VkDescriptorSet set{};
    };
    std::vector<Stage> passes;
    bool initialized{};
    gpu::vk::DescriptorPool pool;
    static constexpr auto uniform = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                          sample = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                          storage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                          linear = VK_DESCRIPTOR_TYPE_SAMPLER;
    void stage(std::span<const uint32_t> words, VkImageView input, VkImageView original,
               bool features, bool constants)
    {
        const bool final = original != VK_NULL_HANDLE;
        auto &s = passes.emplace_back();
        VkImageCreateInfo im{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        im.imageType = VK_IMAGE_TYPE_2D;
        im.format = features ? VK_FORMAT_R8_SNORM : VK_FORMAT_R8G8B8A8_UNORM;
        im.extent = (features || final) ? VkExtent3D{3840, 2160, 1} : VkExtent3D{1920, 1080, 1};
        im.mipLevels = im.arrayLayers = 1;
        im.samples = VK_SAMPLE_COUNT_1_BIT;
        im.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (features)
            im.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        s.image = alloc.CreateImage(im);
        s.view = gpu::CreateWrappedImageView(dev, s.image, im.format);

        std::vector<VkDescriptorType> types;
        std::array<VkDescriptorImageInfo, 5> images{};
        auto add = [&](VkDescriptorType type, VkImageView view)
        {
            images[types.size()] = {type == linear ? *sampler : VK_NULL_HANDLE, view,
                                    VK_IMAGE_LAYOUT_GENERAL};
            types.push_back(type);
        };
        if (constants)
            types.push_back(uniform);
        if (final)
            add(linear, VK_NULL_HANDLE);
        add(sample, input);
        if (final)
            add(sample, original);
        add(storage, *s.view);
        s.descriptors =
            gpu::CreateWrappedDescriptorSetLayout(dev, types, VK_SHADER_STAGE_COMPUTE_BIT);
        s.layout = gpu::CreateWrappedPipelineLayout(dev, s.descriptors);
        s.set = gpu::CreateWrappedDescriptorSets(pool, {*s.descriptors}).front();
        VkDescriptorBufferInfo buffer{*params, 0, 48};
        for (unsigned i = 0; i < types.size(); ++i)
        {
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = s.set;
            w.dstBinding = i;
            w.descriptorCount = 1;
            w.descriptorType = types[i];
            w.pImageInfo = &images[i];
            w.pBufferInfo = &buffer;
            vkUpdateDescriptorSets(dev.d, 1, &w, 0, nullptr);
        }
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = words.size_bytes();
        ci.pCode = words.data();
        VkShaderModule module;
        gpu::check(vkCreateShaderModule(dev.d, &ci, nullptr, &module));
        auto owner = dev.own(module, vkDestroyShaderModule);
        s.pipeline = gpu::CreateWrappedComputePipeline(dev, s.layout, *owner);
    }

  public:
    Scaler(VulkanContext &c, VkImageView source, UpscaleProfile p)
        : dev{c.device, nullptr}, alloc(dev, c.physical)
    {
        constexpr std::array<uint8_t, 32> hash = {0xe5, 0x04, 0xaf, 0xce, 0x7a, 0x7d, 0xa7, 0xbb,
                                                  0x6d, 0xf4, 0x8b, 0xde, 0x69, 0xc0, 0x9d, 0x65,
                                                  0xbc, 0x20, 0x60, 0x27, 0x47, 0x0f, 0xe1, 0x83,
                                                  0x39, 0xb3, 0xeb, 0x7a, 0x19, 0x74, 0x51, 0xc5};
        verified(install::dll, install::file_bytes, install::digest);
        auto cache = verified(install::ls1_cache, install::ls1_bytes, hash);
        std::span<const uint32_t> rest(cache);
        std::array<std::span<const uint32_t>, 21> modules;
        for (auto &m : modules)
        {
            if (rest.size() < 2 || rest[0] >= rest.size() || rest[1] != 0x07230203)
                fail("Invalid LS1 module");
            m = rest.subspan(1, rest[0]);
            rest = rest.subspan(1 + m.size());
        }
        for (auto fmt : {VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8B8A8_UNORM})
        {
            VkFormatProperties props{};
            vkGetPhysicalDeviceFormatProperties(c.physical, fmt, &props);
            constexpr auto required = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
                                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
            if ((props.optimalTilingFeatures & required) != required ||
                (fmt == VK_FORMAT_R8_SNORM &&
                 !(props.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_DST_BIT)))
                fail("LS1 format unavailable");
        }
        if (!vkCmdClearColorImage || c.props.limits.maxComputeWorkGroupInvocations < 256 ||
            p.sharpness > 100)
            fail("LS1 unsupported");
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        const uint32_t values[12] = {1920, 1080, 1920, 1080, 0, 0, 0, 0, 3840, 2160, 0, 0};
        bi.size = sizeof(values);
        bi.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        params = alloc.CreateBuffer(bi, gpu::MemoryUsage::Upload);
        memcpy(params.Mapped().data(), values, sizeof(values));
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.minFilter = si.magFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler = dev.CreateSampler(si);
        pool = gpu::CreateWrappedDescriptorPool(dev, 5, 4, {uniform, sample, storage, linear});
        const auto variant = p.sharpness / 25;
        if (p.filter == UpscaleProfile::Ls1Performance)
            stage(modules[variant], source, VK_NULL_HANDLE, true, true);
        else
        {
            auto first = 6 + variant * 3;
            stage(modules[first], source, VK_NULL_HANDLE, false, true);
            stage(modules[first + 1], output(), VK_NULL_HANDLE, false, false);
            stage(modules[first + 2], output(), VK_NULL_HANDLE, true, true);
        }
        stage(modules[5], output(), source, false, true);
    }
    VkImageView output() const
    {
        return *passes.back().view;
    }
    void record(VkCommandBuffer cmd)
    {
        VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        ready.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 1, &ready, 0, nullptr, 0, nullptr);
        for (const auto &s : passes)
        {
            const bool final = &s == &passes.back();
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = *s.image;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            // The feature kernels deliberately skip a narrow border. Zero it
            // once and retain it across draws in this single-fence graph.
            const bool feature = &s == &passes[passes.size() - 2];
            if (feature && !initialized)
            {
                b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                     &b);
                VkClearColorValue zero{};
                vkCmdClearColorImage(cmd, b.image, b.newLayout, &zero, 1, &b.subresourceRange);
                b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            }
            b.oldLayout = feature ? (initialized ? VK_IMAGE_LAYOUT_GENERAL
                                                 : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
                                  : VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &b);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, *s.pipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, *s.layout, 0, 1, &s.set, 0,
                                    nullptr);
            vkCmdDispatch(cmd, final ? 240 : 120, final ? 135 : 68, 1);
            b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 final ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                       : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &b);
        }
        initialized = true;
    }
};
inline std::shared_ptr<Scaler> create(VulkanContext &c, VkImageView &input, UpscaleProfile p)
{
    auto result = std::make_shared<Scaler>(c, input, p);
    input = result->output();
    return result;
}
inline void record(Scaler &s, VkCommandBuffer cmd)
{
    s.record(cmd);
}
} // namespace pl_ls1
