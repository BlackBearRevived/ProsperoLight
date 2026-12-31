// SPDX-License-Identifier: GPL-3.0-or-later
// Vulkan adapter for Eden's pinned LSFG passes. Uses the client's existing
// device and command buffer. No Windows code is loaded or executed.
#pragma once
#include "modules.hpp"
#include "layout.hpp"
#include <deque>
#include <initializer_list>
#include <utility>
#include <type_traits>

namespace pl_lsfg::Vulkan
{
inline void check(VkResult r)
{
    if (r != VK_SUCCESS)
        throw std::runtime_error("LSFG Vulkan error " + std::to_string(int(r)));
}
namespace vk
{
template <class T> struct Handle
{
    std::shared_ptr<std::remove_pointer_t<T>> value;
    T operator*() const
    {
        return value.get();
    }
};
using Image = Handle<VkImage>;
using ImageView = Handle<VkImageView>;
using Sampler = Handle<VkSampler>;
using ShaderModule = Handle<VkShaderModule>;
using DescriptorSetLayout = Handle<VkDescriptorSetLayout>;
using PipelineLayout = Handle<VkPipelineLayout>;
using Pipeline = Handle<VkPipeline>;
struct DescriptorPool : Handle<VkDescriptorPool>
{
    VkDevice device{};
};
using DescriptorSets = std::vector<VkDescriptorSet>;
struct Buffer : Handle<VkBuffer>
{
    std::span<u8> mapped;
    std::span<u8> Mapped()
    {
        return mapped;
    }
    void Flush()
    {
    } // Host coherent allocations only.
};
// The largest batch is the final alpha stage, four barriers for each
// of seven pyramid levels. Keep command recording allocation-free.
class BarrierBatch
{
  public:
    void push_back(const VkImageMemoryBarrier &barrier)
    {
        if (used_ == images_.size())
            throw std::runtime_error("LSFG barrier capacity");
        images_[used_++] = barrier;
    }
    void clear()
    {
        used_ = 0;
    }
    bool empty() const
    {
        return used_ == 0;
    }
    operator std::span<const VkImageMemoryBarrier>() const
    {
        return {images_.data(), used_};
    }

  private:
    std::array<VkImageMemoryBarrier, 32> images_;
    size_t used_{};
};
struct CommandBuffer
{
    VkCommandBuffer cmd;
    CommandBuffer(VkCommandBuffer c) : cmd(c)
    {
    }
    void PipelineBarrier(VkPipelineStageFlags a, VkPipelineStageFlags b, VkDependencyFlags flags,
                         std::span<const VkMemoryBarrier>, std::span<const VkBufferMemoryBarrier>,
                         std::span<const VkImageMemoryBarrier> images)
    {
        vkCmdPipelineBarrier(cmd, a, b, flags, 0, nullptr, 0, nullptr, images.size(),
                             images.data());
    }
    void BindPipeline(VkPipelineBindPoint p, VkPipeline v)
    {
        vkCmdBindPipeline(cmd, p, v);
    }
    void BindDescriptorSets(VkPipelineBindPoint p, VkPipelineLayout l, u32 i, VkDescriptorSet s,
                            std::span<const u32>)
    {
        vkCmdBindDescriptorSets(cmd, p, l, i, 1, &s, 0, nullptr);
    }
    void Dispatch(u32 x, u32 y, u32 z)
    {
        vkCmdDispatch(cmd, x, y, z);
    }
};
} // namespace vk
class Device
{
  public:
    VkDevice d;
    const char *path;
    const Device &GetLogical() const
    {
        return *this;
    }
    template <class T, class F> vk::Handle<T> own(T h, F release) const
    {
        return {std::shared_ptr<std::remove_pointer_t<T>>(h, [dev = d, release](T obj)
                                                          { release(dev, obj, nullptr); })};
    }
    vk::Sampler CreateSampler(const VkSamplerCreateInfo &info) const
    {
        VkSampler h;
        check(vkCreateSampler(d, &info, nullptr, &h));
        return own(h, vkDestroySampler);
    }
    void UpdateDescriptorSets(std::span<const VkWriteDescriptorSet> w,
                              std::span<const VkCopyDescriptorSet>) const
    {
        vkUpdateDescriptorSets(d, w.size(), w.data(), 0, nullptr);
    }
};
enum class MemoryUsage
{
    Upload
};
class MemoryAllocator
{
    Device dev;
    VkPhysicalDeviceMemoryProperties props{};
    std::vector<vk::Handle<VkDeviceMemory>> allocations;
    VkDeviceMemory allocate(VkMemoryRequirements req, VkMemoryPropertyFlags flags)
    {
        u32 i = 0;
        while (i < props.memoryTypeCount && (!(req.memoryTypeBits & (1u << i)) ||
                                             (props.memoryTypes[i].propertyFlags & flags) != flags))
            ++i;
        if (i == props.memoryTypeCount)
            throw std::runtime_error("LSFG memory type");
        VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, req.size, i};
        VkDeviceMemory h;
        check(vkAllocateMemory(dev.d, &info, nullptr, &h));
        allocations.push_back(dev.own(h, vkFreeMemory));
        bytes += req.size;
        return h;
    }

  public:
    VkDeviceSize bytes{};
    MemoryAllocator(Device d, VkPhysicalDevice p) : dev(d)
    {
        vkGetPhysicalDeviceMemoryProperties(p, &props);
    }
    vk::Image CreateImage(VkImageCreateInfo info)
    {
        if (info.format == VK_FORMAT_R8G8B8A8_UNORM || info.format == VK_FORMAT_R16G16B16A16_SFLOAT)
            info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        VkImage h;
        check(vkCreateImage(dev.d, &info, nullptr, &h));
        auto image = dev.own(h, vkDestroyImage);
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(dev.d, h, &req);
        check(vkBindImageMemory(dev.d, h, allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0));
        return image;
    }
    vk::Buffer CreateBuffer(const VkBufferCreateInfo &info, MemoryUsage)
    {
        VkBuffer h;
        check(vkCreateBuffer(dev.d, &info, nullptr, &h));
        auto b = dev.own(h, vkDestroyBuffer);
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev.d, h, &req);
        auto mem = allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(dev.d, h, mem, 0));
        void *ptr = nullptr;
        check(vkMapMemory(dev.d, mem, 0, info.size, 0, &ptr));
        return {b, {static_cast<u8 *>(ptr), size_t(info.size)}};
    }
};
inline vk::ImageView CreateWrappedImageView(const Device &dev, const vk::Image &image,
                                            VkFormat format)
{
    VkImageViewCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    i.image = *image;
    i.format = format;
    i.viewType = VK_IMAGE_VIEW_TYPE_2D;
    i.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView v;
    check(vkCreateImageView(dev.d, &i, nullptr, &v));
    return dev.own(v, vkDestroyImageView);
}
inline vk::DescriptorPool CreateWrappedDescriptorPool(const Device &dev, u32 count, u32 maxSets,
                                                      std::initializer_list<VkDescriptorType> types)
{
    std::vector<VkDescriptorPoolSize> sizes;
    for (auto type : types)
        sizes.push_back({type, count});
    VkDescriptorPoolCreateInfo i{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    i.maxSets = maxSets;
    i.poolSizeCount = sizes.size();
    i.pPoolSizes = sizes.data();
    VkDescriptorPool h;
    check(vkCreateDescriptorPool(dev.d, &i, nullptr, &h));
    return {dev.own(h, vkDestroyDescriptorPool), dev.d};
}
inline vk::DescriptorSets
CreateWrappedDescriptorSets(const vk::DescriptorPool &pool,
                            const std::vector<VkDescriptorSetLayout> &layouts)
{
    VkDescriptorSetAllocateInfo i{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, *pool,
                                  u32(layouts.size()), layouts.data()};
    vk::DescriptorSets sets(layouts.size());
    check(vkAllocateDescriptorSets(pool.device, &i, sets.data()));
    return sets;
}
inline vk::DescriptorSetLayout
CreateWrappedDescriptorSetLayout(const Device &dev, std::span<const VkDescriptorType> types,
                                 VkShaderStageFlags flags)
{
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (auto type : types)
        bindings.push_back({u32(bindings.size()), type, 1, flags, nullptr});
    VkDescriptorSetLayoutCreateInfo i{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    i.bindingCount = bindings.size();
    i.pBindings = bindings.data();
    VkDescriptorSetLayout h;
    check(vkCreateDescriptorSetLayout(dev.d, &i, nullptr, &h));
    return dev.own(h, vkDestroyDescriptorSetLayout);
}
inline vk::PipelineLayout CreateWrappedPipelineLayout(const Device &dev,
                                                      const vk::DescriptorSetLayout &layout)
{
    VkPipelineLayoutCreateInfo i{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    auto set = *layout;
    i.setLayoutCount = 1;
    i.pSetLayouts = &set;
    VkPipelineLayout h;
    check(vkCreatePipelineLayout(dev.d, &i, nullptr, &h));
    return dev.own(h, vkDestroyPipelineLayout);
}
inline vk::Pipeline CreateWrappedComputePipeline(const Device &dev,
                                                 const vk::PipelineLayout &layout,
                                                 VkShaderModule shader)
{
    VkComputePipelineCreateInfo i{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    i.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
               nullptr,
               0,
               VK_SHADER_STAGE_COMPUTE_BIT,
               shader,
               "main",
               nullptr};
    i.layout = *layout;
    VkPipeline h;
    check(vkCreateComputePipelines(dev.d, VK_NULL_HANDLE, 1, &i, nullptr, &h));
    return dev.own(h, vkDestroyPipeline);
}
} // namespace pl_lsfg::Vulkan
namespace pl_lsfg
{
#include "../../../build/lsfg/chain.inc"
namespace Vulkan
{
static_assert(LSFG_MIP_LEVELS * 4 <= 32);
static_assert(LSFG_GENERATION_SLOTS == 1 && LSFG_HISTORY_SLOTS == 3);
LsfgShaders::LsfgShaders(const Device &dev)
{
    for (const auto &[id, words] : load(dev.path))
    {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0,
                                      words.size() * 4, words.data()};
        VkShaderModule m;
        check(vkCreateShaderModule(dev.d, &info, nullptr, &m));
        modules.emplace(id, dev.own(m, vkDestroyShaderModule));
    }
    valid = true;
}
VkShaderModule LsfgShaders::Get(u32 id) const
{
    return *modules.at(id);
}
inline constexpr unsigned flow_percent = 100;
struct Engine
{
    Device device;
    MemoryAllocator allocator;
    LsfgShaders shaders;
    VkExtent2D size;
    LsfgChain chain;
    LsfgImage result;
    vk::Buffer choice;
    u64 count{};
    bool settling{};
    // Both the fragment shader and the presenter consume the same answer.
    // Called only after the submission's existing completion fence.
    bool use_real()
    {
        u32 selected{};
        std::memcpy(&selected, choice.Mapped().data(), sizeof(selected));
        settling = (selected & 1u) != 0; // Bit zero is the scene change flag.
        return settling;
    }
    int assisted_tiles()
    {
        const auto data = choice.Mapped();
        int count_tiles = 0;
        for (size_t i = sizeof(u32); i < data.size(); i += sizeof(u32))
        {
            u32 packed{};
            std::memcpy(&packed, data.data() + i, sizeof(packed));
            count_tiles += packed != 0;
        }
        return count_tiles;
    }
    void reset()
    {
        count = 0;
        settling = false;
    }
    template <class Renderer> void attach(Renderer &renderer)
    {
        renderer.attach_midpoint(result.View(), chain.Input(0).View(), chain.Input(1).View(),
                                 *choice);
    }
    template <class Renderer> void select(Renderer &renderer, bool enabled) const
    {
        renderer.show_midpoint = enabled;
        renderer.midpoint_slot = unsigned((count - 1) % 2);
    }
    Engine(VkDevice d, VkPhysicalDevice p, const char *path, VkExtent2D extent,
           float scale = flow_percent / 100.f, VkFormat format = LSFG_DEFAULT_FORMAT)
        : device{d, path}, allocator(device, p), shaders(device), size(extent),
          chain(device, allocator, shaders, size, format, scale),
          result(device, allocator, size, format)
    {
        chain.SetTarget(device, 1, 0, 0, result.View());
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = choice_words(size.width, size.height) * sizeof(u32);
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        choice = allocator.CreateBuffer(info, MemoryUsage::Upload);
    }
    static void sync(VkCommandBuffer cmd)
    {
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
    }
    bool dispatch(VkCommandBuffer cmd, bool allow = true)
    {
        auto frame = count++;
        chain.Input(frame).SetLayout(VK_IMAGE_LAYOUT_GENERAL);
        sync(cmd);
        // Always populate this slot, including on the first picture after
        // reset. Only a complete window may read the three feature maps.
        chain.DispatchShared(cmd, frame);
        // B is the first real picture of the new scene. Keep its features,
        // but suppress B-C until all three inputs are from that scene.
        const bool after_cut = std::exchange(settling, false);
        if (frame < LSFG_HISTORY_SLOTS - 1 || !allow || after_cut)
            return false;
        chain.DispatchGeneration(cmd, frame, 1, 0, 0, result.Handle(), size);
        sync(cmd);
        return true;
    }
};
} // namespace Vulkan
} // namespace pl_lsfg
