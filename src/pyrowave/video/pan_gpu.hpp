// SPDX-License-Identifier: MIT
#pragma once
#if PROSPEROLIGHT_PYROWAVE_PROBE
#include "../vulkan/vulkan_context.hpp"
#include "pan_prediction.hpp"

namespace prosperolight::pyrowave::probe
{
// One in-flight analysis on the existing graphics+compute queue. Its command
// buffer, fence and timestamps are independent of decode and presentation.
// The renderer drains the queue before releasing this object and its Y view.
class PanGpu
{
  public:
    void initialize(VulkanContext &context, VkImageView luma, VkSampler sampler);
    void shutdown();
    bool submit(const Estimate &e);
    bool collect(Estimate &e);
    const Tile *tiles() const
    {
        return mapped_;
    }
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    const uint32_t *vectors() const
    {
        return vectors_;
    }
#endif
    VkDescriptorSetLayout descriptors() const
    {
        return descriptors_;
    }
    VkDescriptorSet current() const
    {
        return sets_[slot_];
    }

  private:
    struct History
    {
        VkImage image{};
        VkImageView view{};
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        VkImageView storage[4]{};
#endif
        VkDeviceMemory memory{};
    };
    VulkanContext *c_{};
    History images_[2]{};
    VkBuffer grid_{};
    VkDeviceMemory grid_memory_{};
    Tile *mapped_{};
    bool coherent_{}, initialized_{}, pending_{};
    unsigned slot_{};
    VkDescriptorSetLayout descriptors_{};
    VkDescriptorPool pool_{};
    VkDescriptorSet sets_[2]{};
    VkPipelineLayout layout_{};
    VkPipeline history_{}, search_{};
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    VkPipeline flow_{};
    const uint32_t *vectors_{};
#endif
    VkCommandBuffer cmd_{};
    VkFence fence_{};
    VkQueryPool queries_{};
    void create_buffers();
    void create_sets(VkImageView luma, VkSampler sampler);
    void create_pipeline(VkPipeline &pipeline, const uint32_t *code, size_t bytes);
};
} // namespace prosperolight::pyrowave::probe
#endif
