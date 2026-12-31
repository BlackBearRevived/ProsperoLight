// ps5-native-app-boilerplate / ProsperoLight - VideoDec2 input for the Vulkan presenter.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "decoded_surface.hpp"
#include "../vulkan/vulkan_context.hpp"

namespace prosperolight::postdecode
{
class Nv12Source
{
  public:
    explicit Nv12Source(VulkanContext &c) : c_(c)
    {
    }
    Nv12Source(const Nv12Source &) = delete;
    Nv12Source &operator=(const Nv12Source &) = delete;
    ~Nv12Source();

    void initialize(const Nv12Pool &pool, const Output &out);
    void record(VkCommandBuffer cmd, const Nv12Frame &frame) const;

  private:
    VulkanContext &c_;
    Nv12Pool pool_{};
    VkBuffer buffer_{};
    VkDeviceMemory memory_{};
    VkImageView planes_[3]{};
    VkDescriptorSetLayout layout_{};
    VkPipelineLayout pipeline_layout_{};
    VkDescriptorPool descriptors_{};
    VkDescriptorSet set_{};
    VkPipeline pipeline_{};

    void import_pool();
};
} // namespace prosperolight::postdecode
#endif
