// SPDX-License-Identifier: MIT
#if PROSPEROLIGHT_PYROWAVE_PROBE
#include "pan_gpu.hpp"
#include "pan_spirv.hpp"
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "regional_spirv.hpp"
#endif

extern "C" int32_t sceAgcSuspendPoint(void);

namespace prosperolight::pyrowave::probe
{
namespace
{
constexpr VkDeviceSize pan_bytes = sizeof(Tile) * tile_count;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
constexpr unsigned depth = 4;
constexpr VkDeviceSize flow_bytes = flow_columns * flow_rows * sizeof(uint32_t);
#else
constexpr unsigned depth = 1;
constexpr VkDeviceSize flow_bytes = 0;
#endif
constexpr VkDeviceSize grid_size = pan_bytes + flow_bytes;
static_assert(pan_bytes % 256 == 0);
struct Pair
{
    Shift forecast;
    uint32_t paired, tested;
};
static_assert(sizeof(Pair) == 16, "pan_history.comp push constant layout");
} // namespace

void PanGpu::create_buffers()
{
    const auto d = c_->device;
    for (auto &h : images_)
    {
        VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.extent = {history_width, history_height, 1};
        info.mipLevels = depth;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        VK_OK(vkCreateImage(d, &info, nullptr, &h.image));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(d, h.image, &req);
        VkMemoryAllocateInfo alloc = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex =
            c_->memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK_OK(vkAllocateMemory(d, &alloc, nullptr, &h.memory));
        VK_OK(vkBindImageMemory(d, h.image, h.memory, 0));
        VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = h.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = info.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, depth, 0, 1};
        VK_OK(vkCreateImageView(d, &view, nullptr, &h.view));
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        for (unsigned level = 0; level < depth; ++level)
        {
            view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
            VK_OK(vkCreateImageView(d, &view, nullptr, &h.storage[level]));
        }
#endif
    }
    VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = grid_size;
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VK_OK(vkCreateBuffer(d, &info, nullptr, &grid_));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(d, grid_, &req);
    VkMemoryAllocateInfo alloc = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex =
        c_->memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    coherent_ = (c_->memory.memoryTypes[alloc.memoryTypeIndex].propertyFlags &
                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    VK_OK(vkAllocateMemory(d, &alloc, nullptr, &grid_memory_));
    VK_OK(vkBindBufferMemory(d, grid_, grid_memory_, 0));
    void *data = nullptr;
    VK_OK(vkMapMemory(d, grid_memory_, 0, VK_WHOLE_SIZE, 0, &data));
    mapped_ = static_cast<Tile *>(data);
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    vectors_ = reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(data) + pan_bytes);
#endif
}

void PanGpu::create_sets(VkImageView luma, VkSampler sampler)
{
    const auto d = c_->device;
    constexpr auto sample = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    constexpr auto buffer = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    constexpr auto compute = VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, sample, 1, compute, nullptr},
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        {1, sample, 1, compute | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
#else
        {1, sample, 1, compute, nullptr},
#endif
        {2, storage, 1, compute, nullptr},
        {3, sample, 1, compute | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {4, buffer, 1, compute, nullptr},
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        {5, storage, 1, compute, nullptr},
        {6, storage, 1, compute, nullptr},
        {7, storage, 1, compute, nullptr},
        {8, buffer, 1, compute | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
#endif
    };
    VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    constexpr unsigned count = sizeof(bindings) / sizeof(bindings[0]);
    dl.bindingCount = count;
    dl.pBindings = bindings;
    VK_OK(vkCreateDescriptorSetLayout(d, &dl, nullptr, &descriptors_));
    const VkDescriptorPoolSize sizes[] = {{sample, 6}, {storage, 2 * depth}, {buffer, 4}};
    VkDescriptorPoolCreateInfo pi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 2;
    pi.poolSizeCount = 3;
    pi.pPoolSizes = sizes;
    VK_OK(vkCreateDescriptorPool(d, &pi, nullptr, &pool_));
    for (unsigned i = 0; i < 2; ++i)
    {
        VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &descriptors_;
        VK_OK(vkAllocateDescriptorSets(d, &ai, &sets_[i]));
        const VkDescriptorImageInfo images[] = {
            {sampler, luma, VK_IMAGE_LAYOUT_GENERAL},
            {sampler, images_[1 - i].view, VK_IMAGE_LAYOUT_GENERAL},
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            {VK_NULL_HANDLE, images_[i].storage[0], VK_IMAGE_LAYOUT_GENERAL},
#else
            {VK_NULL_HANDLE, images_[i].view, VK_IMAGE_LAYOUT_GENERAL},
#endif
            {sampler, images_[i].view, VK_IMAGE_LAYOUT_GENERAL},
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            {},
            {VK_NULL_HANDLE, images_[i].storage[1], VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, images_[i].storage[2], VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, images_[i].storage[3], VK_IMAGE_LAYOUT_GENERAL},
#endif
        };
        const VkDescriptorBufferInfo grid = {grid_, 0, pan_bytes};
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        const VkDescriptorBufferInfo vectors = {grid_, pan_bytes, flow_bytes};
#endif
        VkWriteDescriptorSet writes[count]{};
        for (unsigned p = 0; p < count; ++p)
        {
            auto &w = writes[p];
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = sets_[i];
            w.dstBinding = p;
            w.descriptorCount = 1;
            w.descriptorType = bindings[p].descriptorType;
            if (p == 4)
                w.pBufferInfo = &grid;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            else if (p == 8)
                w.pBufferInfo = &vectors;
#endif
            else
                w.pImageInfo = &images[p];
        }
        vkUpdateDescriptorSets(d, count, writes, 0, nullptr);
    }
}

void PanGpu::create_pipeline(VkPipeline &pipeline, const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = bytes;
    info.pCode = code;
    VkShaderModule shader{};
    VK_OK(vkCreateShaderModule(c_->device, &info, nullptr, &shader));
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = shader;
    ci.stage.pName = "main";
    ci.layout = layout_;
    auto result = vkCreateComputePipelines(c_->device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline);
    vkDestroyShaderModule(c_->device, shader, nullptr);
    VK_OK(result);
}

void PanGpu::initialize(VulkanContext &context, VkImageView luma, VkSampler sampler)
{
    c_ = &context;
    const auto d = c_->device;
    if (!c_->timestamp_bits || c_->timestamp_bits > 64)
        fail("motion timestamps unavailable");
    create_buffers();
    create_sets(luma, sampler);
    VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Pair)};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount = 1;
    li.pSetLayouts = &descriptors_;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &push;
    VK_OK(vkCreatePipelineLayout(d, &li, nullptr, &layout_));
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    create_pipeline(history_, flow_history, sizeof(flow_history));
    create_pipeline(flow_, flow_match, sizeof(flow_match));
#else
    create_pipeline(history_, pan_history, sizeof(pan_history));
#endif
    create_pipeline(search_, pan_match, sizeof(pan_match));
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = c_->pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_OK(vkAllocateCommandBuffers(d, &ai, &cmd_));
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_OK(vkCreateFence(d, &fi, nullptr, &fence_));
    VkQueryPoolCreateInfo qi = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = 3;
    VK_OK(vkCreateQueryPool(d, &qi, nullptr, &queries_));
}

bool PanGpu::submit(const Estimate &e)
{
    if (!c_)
        return false;
    const auto d = c_->device;
    if (pending_)
    {
        const auto status = vkGetFenceStatus(d, fence_);
        if (status == VK_NOT_READY)
            return false;
        VK_OK(status);
        pending_ = false;
    }
    VK_OK(vkResetCommandBuffer(cmd_, 0));
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_OK(vkBeginCommandBuffer(cmd_, &bi));
    vkCmdResetQueryPool(cmd_, queries_, 0, 3);
    vkCmdWriteTimestamp(cmd_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries_, 0);
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkImageMemoryBarrier first[2]{};
    if (!initialized_)
    {
        for (unsigned i = 0; i < 2; ++i)
        {
            auto &b = first[i];
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.image = images_[i].image;
            b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, depth, 0, 1};
        }
    }
    // Visibility of the decoder's Y write and the previous history. The next
    // real Output::prepare uses ALL_COMMANDS before overwriting its planes.
    VkMemoryBarrier memory = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    memory.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    memory.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, compute, 0, 1, &memory, 0,
                         nullptr, initialized_ ? 0 : 2, first);
    const unsigned slot = 1 - slot_;
    vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, history_);
    vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &sets_[slot], 0,
                            nullptr);
    const Pair pair{e.forecast, unsigned(e.paired), unsigned(e.tested)};
    vkCmdPushConstants(cmd_, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pair), &pair);
    vkCmdDispatch(cmd_, (history_width + 7) / 8, (history_height + 7) / 8, 1);
    vkCmdWriteTimestamp(cmd_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries_, 1);
    memory.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    memory.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    if (e.paired)
    {
        vkCmdPipelineBarrier(cmd_, compute, compute, 0, 1, &memory, 0, nullptr, 0, nullptr);
        vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, search_);
        vkCmdDispatch(cmd_, tile_columns, tile_rows, 1);
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        // The sparse global fit and dense local field have disjoint ranges.
        // Both read the same two real luma histories.
        vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, flow_);
        vkCmdDispatch(cmd_, (flow_columns + 7) / 8, (flow_rows + 7) / 8, 1);
#endif
    }
    memory.dstAccessMask |= VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd_, compute,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                         &memory, 0, nullptr, 0, nullptr);
    vkCmdWriteTimestamp(cmd_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries_, 2);
    VK_OK(vkEndCommandBuffer(cmd_));
    VK_OK(vkResetFences(d, 1, &fence_));
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd_;
    VK_OK(vkQueueSubmit(c_->queue, 1, &si, fence_));
    sceAgcSuspendPoint();
    slot_ = slot;
    initialized_ = pending_ = true;
    return true;
}

bool PanGpu::collect(Estimate &e)
{
    if (!pending_)
        return false;
    const auto d = c_->device;
    const auto status = vkGetFenceStatus(d, fence_);
    if (status == VK_NOT_READY)
        return false;
    VK_OK(status);
    pending_ = false;
    uint64_t t[3]{};
    VK_OK(vkGetQueryPoolResults(d, queries_, 0, 3, sizeof(t), t, sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT));
    const uint64_t mask = UINT64_MAX >> (64u - c_->timestamp_bits);
    const double scale = c_->props.limits.timestampPeriod / 1000.0;
    e.history_us = uint64_t(double((t[1] - t[0]) & mask) * scale + 0.5);
    e.search_us = uint64_t(double((t[2] - t[1]) & mask) * scale + 0.5);
    if (e.paired && !coherent_)
    {
        VkMappedMemoryRange range = {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory = grid_memory_;
        range.size = VK_WHOLE_SIZE;
        VK_OK(vkInvalidateMappedMemoryRanges(d, 1, &range));
    }
    return true;
}

void PanGpu::shutdown()
{
    if (!c_)
        return;
    const auto d = c_->device;
    if (cmd_)
        vkFreeCommandBuffers(d, c_->pool, 1, &cmd_);
    vkDestroyFence(d, fence_, nullptr);
    vkDestroyQueryPool(d, queries_, nullptr);
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    vkDestroyPipeline(d, flow_, nullptr);
#endif
    vkDestroyPipeline(d, search_, nullptr);
    vkDestroyPipeline(d, history_, nullptr);
    vkDestroyPipelineLayout(d, layout_, nullptr);
    vkDestroyDescriptorPool(d, pool_, nullptr);
    vkDestroyDescriptorSetLayout(d, descriptors_, nullptr);
    if (mapped_)
        vkUnmapMemory(d, grid_memory_);
    vkDestroyBuffer(d, grid_, nullptr);
    vkFreeMemory(d, grid_memory_, nullptr);
    for (auto h : images_)
    {
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        for (auto v : h.storage)
            vkDestroyImageView(d, v, nullptr);
#endif
        vkDestroyImageView(d, h.view, nullptr);
        vkDestroyImage(d, h.image, nullptr);
        vkFreeMemory(d, h.memory, nullptr);
    }
    *this = {};
}
} // namespace prosperolight::pyrowave::probe
#endif
