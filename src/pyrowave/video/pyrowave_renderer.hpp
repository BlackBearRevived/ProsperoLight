// SPDX-License-Identifier: MIT
#pragma once
#include "../vulkan/vulkan_context.hpp"
#include "pan_gpu.hpp"
#include "native_agc_present.hpp"
struct PyroWaveProjection
{
    float u{}, v{};
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    prosperolight::pyrowave::probe::RegionalGrid regions{};
#endif
};
struct PlaneConversion
{
    void set_signal(bool ten_bit, bool hdr, bool tv_safe)
    {
        red_green[0] = hdr ? 1.4746f : 1.5748f;
        red_green[1] = hdr ? -0.164553f : -0.187324f;
        red_green[2] = hdr ? -0.571353f : -0.468124f;
        red_green[3] = ten_bit ? 512.0f / 1023.0f : 128.0f / 255.0f;
        blue_extent[0] = hdr ? 1.8814f : 1.8556f;
        blue_extent[3] = hdr ? 1.0f : 0.0f;
        range[0] = ten_bit ? 64.0f / 1023.0f : 16.0f / 255.0f;
        range[1] = ten_bit ? 1023.0f / 876.0f : 255.0f / 219.0f;
        range[2] = ten_bit ? 1023.0f / 896.0f : 255.0f / 224.0f;
        range[3] = tv_safe ? 1792.0f / 1920.0f : 1.0f;
        tone[3] = ten_bit && !hdr ? 1.0f / 255.0f : 0.0f;
    }
    float red_green[4] = {1.5748f, -0.187324f, -0.468124f, 512.0f / 1023.0f};
    float blue_extent[4] = {1.8556f, 3840.0f, 2160.0f, 0};
    float range[4] = {16.0f / 255.0f, 255.0f / 219.0f, 255.0f / 224.0f, 1.0f};
    float adjust[4] = {1.0f, 1.0f, 1.0f, 0.0f}; // calibration gains (R, G, B) and bias
    float tone[4] = {1.0f, 0.0f, 0.0f, 0.0f};   // HDR tone mapping: knee, inverse, third
};
static_assert(sizeof(PlaneConversion) == 80, "yuv.frag push constant layout");
static_assert(sizeof(PlaneConversion) + sizeof(PyroWaveProjection) <= 128);
// The overlay buffer starts with width, height, kind, alpha (thousandths), x, y, scale and
// a spare word (yuv.frag), then the NV12 surface.
inline constexpr unsigned kHudHeaderWords = 8;
// Consumes decoded planes; has no compressed-frame, file or VideoOut logic.
class PyroWaveRenderer
{
  public:
    // Each entry of planes is one set of decoded images; render() takes any of them.
    void initialize(VulkanContext &context, const std::vector<const Output *> &planes,
                    VkFormat format, const std::vector<VkImageView> &targets,
                    unsigned out_width = 3840, unsigned out_height = 2160);
    void initialize(VulkanContext &context, const Output &planes, VkFormat format,
                    const std::vector<VkImageView> &targets, unsigned out_width = 3840,
                    unsigned out_height = 2160)
    {
        initialize(context, std::vector<const Output *>{&planes}, format, targets, out_width,
                   out_height);
    }
#if PROSPEROLIGHT_LSFG
    static constexpr VkFormat history_format(const Output &output)
    {
        return output.bit_depth == 10 ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    }
    void initialize_history(VulkanContext &context, const Output &planes,
                            const std::vector<VkImageView> &targets);
#endif
    void render(VkCommandBuffer cmd, const Output &planes, unsigned target,
                const PyroWaveProjection *projection = nullptr, bool spatial_draw = false);
#if PROSPEROLIGHT_PYROWAVE_PROBE
    bool enable_motion(bool visible);
    prosperolight::pyrowave::probe::PanGpu motion;
#endif
#if PROSPEROLIGHT_LSFG
    void attach_midpoint(VkImageView generated, VkImageView first, VkImageView second,
                         VkBuffer choice);
    unsigned midpoint_slot{};
    bool show_midpoint{};
#endif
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
    prosperolight::hdr::Signal display_signal{};
    PlaneConversion conversion;
#if PROSPEROLIGHT_UPSCALE
    UpscaleStats upscale{};
#endif

  private:
    friend struct OutputScaler;
    void draw(VkCommandBuffer cmd, unsigned target, VkDescriptorSet source,
              const PyroWaveProjection *projection);
    void initialize_target(VulkanContext &context, const std::vector<const Output *> &planes,
                           VkFormat format, const std::vector<VkImageView> &targets,
                           unsigned out_width, unsigned out_height, bool history,
                           bool intermediate = false, VkImageView rgb = VK_NULL_HANDLE,
                           const uint32_t *fragment = nullptr, size_t bytes = 0,
                           VkImageView reference = VK_NULL_HANDLE);
    void create_pipeline(VkPipelineLayout layout, VkPipeline &pipeline, const uint32_t *fragment,
                         size_t fragment_bytes);
#if PROSPEROLIGHT_PYROWAVE_PROBE
    void release_motion();
    VkPipelineLayout projection_layout_{};
    VkPipeline projection_pipeline_{};
#endif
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
#if PROSPEROLIGHT_LSFG
#if PROSPEROLIGHT_UPSCALE
    bool resolve_midpoint_{};
#endif
    VkPipeline midpoint_pipeline_{};
    VkPipeline scene_pipeline_{};
    VkDescriptorSet midpoint_set_[2]{};
#endif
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
