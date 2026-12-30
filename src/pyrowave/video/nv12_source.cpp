// ps5-native-app-boilerplate / ProsperoLight - Borrow the decoder pool once per stream.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nv12_source.hpp"
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "nv12_spirv.hpp"

namespace prosperolight::postdecode
{
namespace
{
struct Location
{
    uint32_t start, pitch, rows;
};
} // namespace

void Nv12Source::import_pool()
{
    constexpr auto host = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkPhysicalDeviceExternalMemoryHostPropertiesEXT limits{};
    limits.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT;
    VkPhysicalDeviceProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    props.pNext = &limits;
    vkGetPhysicalDeviceProperties2(c_.physical, &props);
    const auto alignment = limits.minImportedHostPointerAlignment;
    if (!vkGetMemoryHostPointerPropertiesEXT || !alignment ||
        reinterpret_cast<uintptr_t>(pool_.base) % alignment || pool_.bytes % alignment ||
        pool_.bytes > props.properties.limits.maxStorageBufferRange)
        fail("unsupported decoder memory alignment or range");

    VkPhysicalDeviceExternalBufferInfo query{};
    query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO;
    query.usage = usage;
    query.handleType = host;
    VkExternalBufferProperties external{};
    external.sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES;
    vkGetPhysicalDeviceExternalBufferProperties(c_.physical, &query, &external);
    const auto flags = external.externalMemoryProperties.externalMemoryFeatures;
    if (!(flags & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) ||
        (flags & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT))
        fail("decoder pool import unsupported");

    VkExternalMemoryBufferCreateInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO;
    ext.handleTypes = host;
    VkBufferCreateInfo buffer{};
    buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer.pNext = &ext;
    buffer.size = pool_.bytes;
    buffer.usage = usage;
    VK_OK(vkCreateBuffer(c_.device, &buffer, nullptr, &buffer_));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(c_.device, buffer_, &req);
    if (req.size > pool_.bytes)
        fail("import exceeds decoder allocation");
    VkMemoryHostPointerPropertiesEXT types{};
    types.sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT;
    VK_OK(vkGetMemoryHostPointerPropertiesEXT(c_.device, host, pool_.base, &types));
    VkImportMemoryHostPointerInfoEXT source{};
    source.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT;
    source.handleType = host;
    source.pHostPointer = pool_.base;
    VkMemoryAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.pNext = &source;
    alloc.allocationSize = pool_.bytes;
    alloc.memoryTypeIndex =
        c_.memory_type(req.memoryTypeBits & types.memoryTypeBits,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_OK(vkAllocateMemory(c_.device, &alloc, nullptr, &memory_));
    VK_OK(vkBindBufferMemory(c_.device, buffer_, memory_, 0));
}

void Nv12Source::initialize(const Nv12Pool &pool, const Output &out)
{
    if (buffer_ || !pool.valid() || out.bit_depth != (pool.ten_bit ? 10u : 8u) || &out.c != &c_)
        fail("invalid decoder source");
    if (pool.ten_bit)
    {
        VkFormatProperties format{};
        vkGetPhysicalDeviceFormatProperties(c_.physical, VK_FORMAT_R16_UNORM, &format);
        constexpr auto required = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((format.optimalTilingFeatures & required) != required)
            fail("Main10 plane format unavailable");
    }
    pool_ = pool;
    import_pool();
    const auto d = c_.device;
    VkDescriptorSetLayoutBinding bindings[4]{};
    for (unsigned i = 0; i < 4; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType =
            i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = 4;
    layout.pBindings = bindings;
    VK_OK(vkCreateDescriptorSetLayout(d, &layout, nullptr, &layout_));
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Location)};
    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &layout_;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &range;
    VK_OK(vkCreatePipelineLayout(d, &pl, nullptr, &pipeline_layout_));
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
                                          {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3}};
    VkDescriptorPoolCreateInfo descriptors{};
    descriptors.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    descriptors.poolSizeCount = 2;
    descriptors.pPoolSizes = sizes;
    descriptors.maxSets = 1;
    VK_OK(vkCreateDescriptorPool(d, &descriptors, nullptr, &descriptors_));
    VkDescriptorSetAllocateInfo set{};
    set.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    set.descriptorPool = descriptors_;
    set.descriptorSetCount = 1;
    set.pSetLayouts = &layout_;
    VK_OK(vkAllocateDescriptorSets(d, &set, &set_));
    const VkDescriptorBufferInfo input{buffer_, 0, pool.bytes};
    VkDescriptorImageInfo images[3]{};
    VkWriteDescriptorSet writes[4]{};
    for (unsigned i = 0; i < 4; ++i)
    {
        auto &write = writes[i];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = set_;
        write.dstBinding = i;
        write.descriptorCount = 1;
        write.descriptorType = bindings[i].descriptorType;
        if (!i)
        {
            write.pBufferInfo = &input;
            continue;
        }
        const auto &plane = out.planes[i - 1];
        const unsigned shift = i == 1 ? 0 : 1;
        if (plane.width != (pool.width >> shift) || plane.height != (pool.height >> shift))
            fail("NV12 plane size mismatch");
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = plane.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = pool.ten_bit ? VK_FORMAT_R16_UNORM : VK_FORMAT_R8_UNORM;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_OK(vkCreateImageView(d, &view, nullptr, &planes_[i - 1]));
        images[i - 1] = {VK_NULL_HANDLE, planes_[i - 1], VK_IMAGE_LAYOUT_GENERAL};
        write.pImageInfo = &images[i - 1];
    }
    vkUpdateDescriptorSets(d, 4, writes, 0, nullptr);
    VkShaderModuleCreateInfo module{};
    module.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    module.pCode = pool.ten_bit ? main10_spirv : nv12_spirv;
    module.codeSize = pool.ten_bit ? sizeof(main10_spirv) : sizeof(nv12_spirv);
    VkComputePipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeline.layout = pipeline_layout_;
    pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline.stage.pName = "main";
    VK_OK(vkCreateShaderModule(d, &module, nullptr, &pipeline.stage.module));
    const auto result =
        vkCreateComputePipelines(d, VK_NULL_HANDLE, 1, &pipeline, nullptr, &pipeline_);
    vkDestroyShaderModule(d, pipeline.stage.module, nullptr);
    VK_OK(result);
}

void Nv12Source::record(VkCommandBuffer cmd, const Nv12Frame &frame) const
{
    if (!pipeline_ || !pool_.contains(frame))
        fail("invalid leased NV12 slot");
    // VideoDec2 completion precedes publication. Only this slot is leased,
    // and it is not returned until the real draw fence signals.
    VkBufferMemoryBarrier read{};
    read.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    read.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    read.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    read.srcQueueFamilyIndex = read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    read.buffer = buffer_;
    read.offset = frame.slot * pool_.stride;
    read.size = frame.bytes;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                         0, nullptr, 1, &read, 0, nullptr);
    const Location loc{uint32_t(read.offset / 4), frame.pitch / 4 * pool_.sample_bytes(),
                       frame.rows};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout_, 0, 1, &set_, 0,
                            nullptr);
    vkCmdPushConstants(cmd, pipeline_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(loc), &loc);
    vkCmdDispatch(cmd, (pool_.width / 4 + 15) / 16, (pool_.height / 2 + 7) / 8, 1);
}

Nv12Source::~Nv12Source()
{
    const auto d = c_.device;
    vkDestroyPipeline(d, pipeline_, nullptr);
    vkDestroyPipelineLayout(d, pipeline_layout_, nullptr);
    vkDestroyDescriptorPool(d, descriptors_, nullptr);
    vkDestroyDescriptorSetLayout(d, layout_, nullptr);
    for (auto view : planes_)
        vkDestroyImageView(d, view, nullptr);
    vkDestroyBuffer(d, buffer_, nullptr);
    vkFreeMemory(d, memory_, nullptr);
}
} // namespace prosperolight::postdecode
#endif
