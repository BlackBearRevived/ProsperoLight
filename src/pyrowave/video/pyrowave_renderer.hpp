// SPDX-License-Identifier: MIT
#pragma once
#include "../vulkan/vulkan_context.hpp"
#include "native_agc_present.hpp"
struct PlaneConversion
{
    float red_green[4] = {1.5748f, -0.187324f, -0.468124f, 512.0f / 1023.0f};
    float blue_extent[4] = {1.8556f, 3840.0f, 2160.0f, 0};
    float range[4] = {16.0f / 255.0f, 255.0f / 219.0f, 255.0f / 224.0f, 1.0f};
    float adjust[4] = {1.0f, 1.0f, 1.0f, 0.0f}; // calibration gains (R, G, B) and bias
    float tone[4] = {1.0f, 0.0f, 0.0f, 0.0f};   // HDR tone mapping: knee, inverse, third
};
static_assert(sizeof(PlaneConversion) == 80, "yuv.frag push constant layout");
// The overlay buffer starts with width, height, kind, alpha (thousandths), x, y, scale and
// a spare word (yuv.frag), then the NV12 surface.
inline constexpr unsigned kHudHeaderWords = 8;
// Consumes decoded planes; has no compressed-frame, file or VideoOut logic.
class PyroWaveRenderer
{
  public:
    // Each entry of planes is one set of decoded images; render() names it by its index.
    void initialize(VulkanContext &context, const std::vector<const Output *> &planes,
                    VkFormat format, const std::vector<VkImageView> &targets,
                    unsigned out_width = 3840, unsigned out_height = 2160);
    void render(VkCommandBuffer cmd, unsigned set, unsigned target);
    // The GPU reads the overlay while it renders, so before_write must wait for
    // submitted renders. It is called only when the overlay is about to change.
    void update_hud(const native_agc_metrics_t *metrics, bool enabled,
                    void (*before_write)(void *) = nullptr, void *context = nullptr);
    bool hud_visible() const
    {
        return overlay_kind_ == 1;
    }
    void shutdown();
    ~PyroWaveRenderer()
    {
        shutdown();
    }
    PlaneConversion conversion;

  private:
    VulkanContext *c_ = nullptr;
    unsigned out_width_ = 3840, out_height_ = 2160;
    VkBuffer hud_buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory hud_memory_ = VK_NULL_HANDLE;
    uint32_t *hud_mapped_ = nullptr;
    bool hud_coherent_ = false;
    native_agc_metrics_t hud_metrics_{};
    unsigned overlay_tick_ = 0;
    uint32_t last_panel_generation_ = UINT32_MAX;
    unsigned overlay_kind_ = 0;
    VkRenderPass pass_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptors_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    struct Source
    {
        const Output *output = nullptr;
        VkDescriptorSet descriptors = VK_NULL_HANDLE;
        VkImageView views[3] = {};
    };
    std::vector<Source> sources_;
    VkSampler sampler_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;
};
