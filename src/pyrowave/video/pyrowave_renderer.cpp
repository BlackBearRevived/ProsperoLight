// SPDX-License-Identifier: MIT
#include "pyrowave_renderer.hpp"
#include "native_agc_present.hpp"
#include "stream_overlay.hpp"
#include "yuv_spirv.hpp"
#if PROSPEROLIGHT_PYROWAVE_PROBE
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "regional_spirv.hpp"
#else
#include "pan_spirv.hpp"
#endif
#include <exception>
#endif
#include <algorithm>
#include <cmath>
void PyroWaveRenderer::initialize(VulkanContext &c, const std::vector<const Output *> &planes,
                                  VkFormat format, const std::vector<VkImageView> &targets,
                                  unsigned out_width, unsigned out_height)
{
    initialize_target(c, planes, format, targets, out_width, out_height, false);
}
#if PROSPEROLIGHT_LSFG
void PyroWaveRenderer::initialize_history(VulkanContext &c, const Output &output,
                                          const std::vector<VkImageView> &targets)
{
    // Interpolate calibrated RGB codes. Tone mapping and SDR dithering belong
    // to the final display pass only, including after a host metadata update.
    conversion.tone[0] = 1.f;
    conversion.tone[1] = conversion.tone[2] = conversion.tone[3] = 0.f;
    initialize_target(c, {&output}, history_format(output), targets, 1920, 1080, true);
}
#endif
void PyroWaveRenderer::initialize_target(VulkanContext &c,
                                         const std::vector<const Output *> &planes, VkFormat format,
                                         const std::vector<VkImageView> &targets,
                                         unsigned out_width, unsigned out_height, bool history,
                                         bool intermediate, VkImageView rgb,
                                         const uint32_t *fragment, size_t bytes,
                                         VkImageView reference)
{
    shutdown();
    c_ = &c;
#if PROSPEROLIGHT_UPSCALE
    resolve_midpoint_ = intermediate && !rgb;
#endif
    out_width_ = out_width;
    out_height_ = out_height;
    conversion.blue_extent[1] = float(out_width);
    conversion.blue_extent[2] = float(out_height);
    VkDescriptorSetLayoutBinding bindings[5] = {};
    for (unsigned p = 0; p < 3; ++p)
        bindings[p] = {p, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                       VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    bindings[3] = {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    dl.bindingCount = 4;
#if PROSPEROLIGHT_LSFG
    if (c.lsfg_supported && !history && !rgb)
    {
        for (unsigned i = 0; i < 3; ++i)
            bindings[i].stageFlags |= VK_SHADER_STAGE_COMPUTE_BIT;
        bindings[4] = {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                       VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        dl.bindingCount = 5;
    }
#endif
    dl.pBindings = bindings;
    VK_OK(vkCreateDescriptorSetLayout(c.device, &dl, nullptr, &descriptors_));
    VkPushConstantRange push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PlaneConversion)};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount = 1;
    li.pSetLayouts = &descriptors_;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &push;
    VK_OK(vkCreatePipelineLayout(c.device, &li, nullptr, &layout_));
    const uint32_t sets = uint32_t(planes.size());
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * sets},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets}};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = sets;
#if PROSPEROLIGHT_LSFG
    if (c.lsfg_supported && !history && !rgb)
    {
        // The two midpoint sets. Each set also has the choice buffer.
        dpi.maxSets += 2;
        ps[0].descriptorCount = 3 * dpi.maxSets;
        ps[1].descriptorCount = 2 * dpi.maxSets;
    }
#endif
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = ps;
    VK_OK(vkCreateDescriptorPool(c.device, &dpi, nullptr, &pool_));
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    // Only the motion history has more than one level.
    si.maxLod = 3;
#else
    si.maxLod = 0;
#endif
    VK_OK(vkCreateSampler(c.device, &si, nullptr, &sampler_));
    sources_.resize(sets);
    for (uint32_t s = 0; s < sets; ++s)
    {
        auto &source = sources_[s];
        source.output = planes[s];
        VkDescriptorSetAllocateInfo dai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dai.descriptorPool = pool_;
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &descriptors_;
        VK_OK(vkAllocateDescriptorSets(c.device, &dai, &source.descriptors));
        VkDescriptorImageInfo infos[3] = {};
        VkWriteDescriptorSet writes[3] = {};
        for (unsigned p = 0; p < 3; ++p)
        {
            if (!rgb)
            {
                VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                vi.image = source.output->planes[p].image;
                vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
                vi.format = source.output->views.planes[p].view_format;
                vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                VK_OK(vkCreateImageView(c.device, &vi, nullptr, &source.views[p]));
            }
            infos[p] = {sampler_,
                        p == 1 && reference ? reference
                        : rgb               ? rgb
                                            : source.views[p],
                        VK_IMAGE_LAYOUT_GENERAL};
            writes[p].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[p].dstSet = source.descriptors;
            writes[p].dstBinding = p;
            writes[p].descriptorCount = 1;
            writes[p].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[p].pImageInfo = &infos[p];
        }
        vkUpdateDescriptorSets(c.device, 3, writes, 0, nullptr);
    }
    VkBufferCreateInfo buffer_info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = kHudHeaderWords * sizeof(uint32_t) + OVERLAY_SURFACE_BYTES;
    buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VK_OK(vkCreateBuffer(c.device, &buffer_info, nullptr, &hud_buffer_));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(c.device, hud_buffer_, &req);
    VkMemoryAllocateInfo alloc = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = c.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    hud_coherent_ = (c.memory.memoryTypes[alloc.memoryTypeIndex].propertyFlags &
                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    VK_OK(vkAllocateMemory(c.device, &alloc, nullptr, &hud_memory_));
    VK_OK(vkBindBufferMemory(c.device, hud_buffer_, hud_memory_, 0));
    VK_OK(vkMapMemory(c.device, hud_memory_, 0, VK_WHOLE_SIZE, 0,
                      reinterpret_cast<void **>(&hud_mapped_)));
    memset(hud_mapped_, 0, buffer_info.size);
    VkDescriptorBufferInfo buffer_descriptor = {hud_buffer_, 0, buffer_info.size};
    for (const auto &source : sources_)
    {
        VkWriteDescriptorSet hud_write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        hud_write.dstSet = source.descriptors;
        hud_write.dstBinding = 3;
        hud_write.descriptorCount = 1;
        hud_write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        hud_write.pBufferInfo = &buffer_descriptor;
        vkUpdateDescriptorSets(c.device, 1, &hud_write, 0, nullptr);
    }
    stream_overlay::graph = {};
    if (!history && !intermediate)
        update_hud(nullptr, false);
    else if (!hud_coherent_)
    {
        VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory = hud_memory_;
        range.size = VK_WHOLE_SIZE;
        VK_OK(vkFlushMappedMemoryRanges(c.device, 1, &range));
    }
    VkAttachmentDescription attachment = {};
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout =
        history || intermediate ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency dependency = {};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = dependency.dstStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (intermediate)
    {
        dependency.srcStageMask |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependency.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    }
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo ri = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ri.attachmentCount = 1;
    ri.pAttachments = &attachment;
    ri.subpassCount = 1;
    ri.pSubpasses = &sub;
    ri.dependencyCount = 1;
    ri.pDependencies = &dependency;
    VK_OK(vkCreateRenderPass(c.device, &ri, nullptr, &pass_));
    if (fragment)
        create_pipeline(layout_, pipeline_, fragment, bytes);
    else
        create_pipeline(layout_, pipeline_, yuv_frag, sizeof(yuv_frag));
    for (auto view : targets)
    {
        VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = pass_;
        fi.attachmentCount = 1;
        fi.pAttachments = &view;
        fi.width = out_width;
        fi.height = out_height;
        fi.layers = 1;
        VkFramebuffer fb;
        VK_OK(vkCreateFramebuffer(c.device, &fi, nullptr, &fb));
        framebuffers_.push_back(fb);
    }
}
#if PROSPEROLIGHT_LSFG
#include "../lsfg/layout.hpp"
#include "../../../build/lsfg/display.inc"
#include "../../../build/lsfg/scene.inc"
void PyroWaveRenderer::attach_midpoint(VkImageView generated, VkImageView first, VkImageView second,
                                       VkBuffer choice)
{
    const VkDescriptorSetLayout sets[] = {descriptors_, descriptors_};
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = pool_;
    ai.descriptorSetCount = 2;
    ai.pSetLayouts = sets;
    VK_OK(vkAllocateDescriptorSets(c_->device, &ai, midpoint_set_));
    // Immutable parity sets. Never update a descriptor while a queue may read it.
    const VkDescriptorBufferInfo buffers[] = {{hud_buffer_, 0, VK_WHOLE_SIZE},
                                              {choice, 0, VK_WHOLE_SIZE}};
    for (unsigned slot = 0; slot < 2; ++slot)
    {
        const VkDescriptorImageInfo images[] = {
            {sampler_, generated, VK_IMAGE_LAYOUT_GENERAL},
            {sampler_, slot ? first : second, VK_IMAGE_LAYOUT_GENERAL},
            {sampler_, slot ? second : first, VK_IMAGE_LAYOUT_GENERAL}};
        VkWriteDescriptorSet w[5]{};
        for (unsigned i = 0; i < 5; ++i)
        {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = midpoint_set_[slot];
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = i < 3 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                        : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            if (i < 3)
                w[i].pImageInfo = &images[i];
            else
                w[i].pBufferInfo = &buffers[i - 3];
        }
        vkUpdateDescriptorSets(c_->device, 5, w, 0, nullptr);
    }
    VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    code.codeSize = sizeof(scene_comp);
    code.pCode = scene_comp;
    VkShaderModule module{};
    VK_OK(vkCreateShaderModule(c_->device, &code, nullptr, &module));
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                nullptr,
                0,
                VK_SHADER_STAGE_COMPUTE_BIT,
                module,
                "main",
                nullptr};
    ci.layout = layout_;
    const auto status =
        vkCreateComputePipelines(c_->device, VK_NULL_HANDLE, 1, &ci, nullptr, &scene_pipeline_);
    vkDestroyShaderModule(c_->device, module, nullptr);
    VK_OK(status);
#if PROSPEROLIGHT_UPSCALE
#include "../../../build/upscale/mid.inc"
    if (resolve_midpoint_)
        create_pipeline(layout_, midpoint_pipeline_, mid_frag, sizeof(mid_frag));
    else
#endif
        create_pipeline(layout_, midpoint_pipeline_, midpoint_frag, sizeof(midpoint_frag));
}
#endif
void PyroWaveRenderer::create_pipeline(VkPipelineLayout layout, VkPipeline &pipeline,
                                       const uint32_t *fragment, size_t fragment_bytes)
{
    const auto &c = *c_;
    VkShaderModule shaders[2] = {};
    const uint32_t *code[] = {yuv_vert, fragment};
    size_t bytes[] = {sizeof(yuv_vert), fragment_bytes};
    VkPipelineShaderStageCreateInfo stages[2] = {};
    for (unsigned i = 0; i < 2; ++i)
    {
        VkShaderModuleCreateInfo sm = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sm.codeSize = bytes[i];
        sm.pCode = code[i];
        auto result = vkCreateShaderModule(c.device, &sm, nullptr, &shaders[i]);
        if (result != VK_SUCCESS && i)
            vkDestroyShaderModule(c.device, shaders[0], nullptr);
        VK_OK(result);
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].module = shaders[i];
        stages[i].pName = "main";
    }
    VkPipelineVertexInputStateCreateInfo vertex = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly = {
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport viewport = {0, 0, float(out_width_), float(out_height_), 0, 1};
    VkRect2D scissor = {{0, 0}, {out_width_, out_height_}};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.pViewports = &viewport;
    vp.scissorCount = 1;
    vp.pScissors = &scissor;
    VkPipelineRasterizationStateCreateInfo raster = {
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms = {
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend = {};
    blend.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo cb = {
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    VkGraphicsPipelineCreateInfo pi = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.stageCount = 2;
    pi.pStages = stages;
    pi.pVertexInputState = &vertex;
    pi.pInputAssemblyState = &assembly;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &raster;
    pi.pMultisampleState = &ms;
    pi.pColorBlendState = &cb;
    pi.layout = layout;
    pi.renderPass = pass_;
    auto result = vkCreateGraphicsPipelines(c.device, VK_NULL_HANDLE, 1, &pi, nullptr, &pipeline);
    for (auto module : shaders)
        vkDestroyShaderModule(c.device, module, nullptr);
    VK_OK(result);
}
#if PROSPEROLIGHT_PYROWAVE_PROBE
bool PyroWaveRenderer::enable_motion(bool visible)
{
    try
    {
        // Motion estimation needs a paced mode, which has one set of planes.
        motion.initialize(*c_, sources_.at(0).views[0], sampler_);
        if (visible)
        {
            const VkDescriptorSetLayout sets[] = {descriptors_, motion.descriptors()};
            VkPushConstantRange push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                        sizeof(PlaneConversion) + sizeof(PyroWaveProjection)};
            VkPipelineLayoutCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            info.setLayoutCount = 2;
            info.pSetLayouts = sets;
            info.pushConstantRangeCount = 1;
            info.pPushConstantRanges = &push;
            VK_OK(vkCreatePipelineLayout(c_->device, &info, nullptr, &projection_layout_));
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            create_pipeline(projection_layout_, projection_pipeline_, regional_frag,
                            sizeof(regional_frag));
#else
            create_pipeline(projection_layout_, projection_pipeline_, pan_frag, sizeof(pan_frag));
#endif
        }
        return true;
    }
    catch (const std::exception &e)
    {
        log_line("PyroWave motion disabled: %s", e.what());
        release_motion();
        return false;
    }
}
void PyroWaveRenderer::release_motion()
{
    vkDestroyPipeline(c_->device, projection_pipeline_, nullptr);
    vkDestroyPipelineLayout(c_->device, projection_layout_, nullptr);
    projection_pipeline_ = VK_NULL_HANDLE;
    projection_layout_ = VK_NULL_HANDLE;
    motion.shutdown();
}
#endif
void PyroWaveRenderer::render(VkCommandBuffer cmd, const Output &output, unsigned target,
                              [[maybe_unused]] const PyroWaveProjection *projection,
                              [[maybe_unused]] bool spatial_draw)
{
    const auto set = std::find_if(sources_.begin(), sources_.end(),
                                  [&](const Source &s) { return s.output == &output; });
    if (set == sources_.end())
        fail("render from unknown planes");
    // The decode may be in an earlier submission: a barrier also covers those on the same queue.
    VkImageMemoryBarrier barriers[3] = {};
    for (unsigned p = 0; p < 3; ++p)
    {
        auto &b = barriers[p];
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.image = output.planes[p].image;
        b.oldLayout = b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    }
    auto source = set->descriptors;
    VkPipelineStageFlags from = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkPipelineStageFlags to = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    vkCmdPipelineBarrier(cmd, from, to, 0, 0, nullptr, 0, nullptr, 3, barriers);
#if PROSPEROLIGHT_LSFG
    if (show_midpoint)
    {
        source = midpoint_set_[midpoint_slot];
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, scene_pipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &source, 0,
                                nullptr);
        vkCmdDispatch(cmd, pl_lsfg::choice_words(out_width_, out_height_), 1, 1);
        VkMemoryBarrier choice{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        choice.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        choice.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0,
                             1, &choice, 0, nullptr, 0, nullptr);
    }
#endif
    draw(cmd, target, source, projection);
}
void PyroWaveRenderer::draw(VkCommandBuffer cmd, unsigned target, VkDescriptorSet source,
                            [[maybe_unused]] const PyroWaveProjection *projection)
{
    VkRenderPassBeginInfo begin = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = pass_;
    begin.framebuffer = framebuffers_.at(target);
    begin.renderArea = {{0, 0}, {out_width_, out_height_}};
    vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkPipeline pipeline = pipeline_;
#if PROSPEROLIGHT_LSFG
    if (show_midpoint)
        pipeline = midpoint_pipeline_;
#endif
    VkPipelineLayout layout = layout_;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    if (projection && projection_pipeline_)
    {
        layout = projection_layout_;
        pipeline = projection_pipeline_;
        const auto set = motion.current();
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &set, 0,
                                nullptr);
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(conversion),
                           sizeof(*projection), projection);
    }
#endif
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &source, 0,
                            nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(conversion),
                       &conversion);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}
void PyroWaveRenderer::update_hud(const native_agc_metrics_t *metrics, bool enabled,
                                  void (*before_write)(void *), void *context)
{
    if (!hud_mapped_)
        return;
    if (metrics)
        hud_metrics_ = *metrics;
    hud_metrics_.display_signal = display_signal;
#if PROSPEROLIGHT_UPSCALE
    hud_metrics_.upscale = upscale;
#endif
    const int keyboard = stream_panel::visible();
    const uint32_t panel_generation = stream_panel::generation();
    const unsigned kind = keyboard ? 2u : enabled ? 1u : 0u;
    if (!kind && !overlay_kind_)
        return;
    const bool changed =
        kind != overlay_kind_ || (keyboard && panel_generation != last_panel_generation_);
    if (!changed && (!enabled || ++overlay_tick_ % 6u != 0))
        return;
    if (before_write)
        before_write(context);
    auto *surface = reinterpret_cast<uint8_t *>(hud_mapped_ + kHudHeaderWords);
    // The display area shrinks into the TV-safe area when that is on.
    const bool tv_safe = conversion.range[3] < 0.999f;
    const int hdr = conversion.blue_extent[3] > .5f;
    if (keyboard)
    {
        static stream_panel::Snapshot panel;
        static prosperolight::shortcuts::CustomList shortcuts;
        stream_panel::read(panel, shortcuts);
        stream_overlay::refresh_panel_surface(surface, panel, shortcuts, hdr, tv_safe);
    }
    else if (enabled)
        stream_overlay::refresh_hud_surface(surface, &hud_metrics_, hud_metrics_.stream_width,
                                            hud_metrics_.stream_height, out_width_, out_height_,
                                            hud_metrics_.output_refresh_x100, hdr, tv_safe);
    // Each overlay is sized for what it shows once drawn; yuv.frag places and blends it.
    const stream_overlay::SurfaceLayout layout =
        keyboard ? stream_overlay::panel_surface : stream_overlay::hud.surface();
    const stream_overlay::Placement placement =
        stream_overlay::place(layout, out_width_, out_height_, tv_safe);
    hud_mapped_[0] = layout.width;
    hud_mapped_[1] = layout.height;
    hud_mapped_[2] = kind;
    hud_mapped_[3] = (uint32_t)std::lround(layout.alpha * 1000.0f);
    hud_mapped_[4] = placement.x;
    hud_mapped_[5] = placement.y;
    hud_mapped_[6] = placement.scale;
    overlay_kind_ = kind;
    last_panel_generation_ = panel_generation;
    if (!hud_coherent_)
    {
        VkMappedMemoryRange range = {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory = hud_memory_;
        range.size = VK_WHOLE_SIZE;
        VK_OK(vkFlushMappedMemoryRanges(c_->device, 1, &range));
    }
}
void PyroWaveRenderer::shutdown()
{
    if (!c_)
        return;
    auto d = c_->device;
#if PROSPEROLIGHT_PYROWAVE_PROBE
    release_motion();
#endif
    for (auto fb : framebuffers_)
        vkDestroyFramebuffer(d, fb, nullptr);
    framebuffers_.clear();
    if (hud_mapped_)
        vkUnmapMemory(d, hud_memory_);
    if (hud_buffer_)
        vkDestroyBuffer(d, hud_buffer_, nullptr);
    if (hud_memory_)
        vkFreeMemory(d, hud_memory_, nullptr);
    hud_mapped_ = nullptr;
    hud_buffer_ = VK_NULL_HANDLE;
    hud_memory_ = VK_NULL_HANDLE;
#if PROSPEROLIGHT_LSFG
    if (midpoint_pipeline_)
        vkDestroyPipeline(d, midpoint_pipeline_, nullptr);
    if (scene_pipeline_)
        vkDestroyPipeline(d, scene_pipeline_, nullptr);
    scene_pipeline_ = {};
    midpoint_pipeline_ = {};
    show_midpoint = false;
#endif
    if (pipeline_)
        vkDestroyPipeline(d, pipeline_, nullptr);
    if (pass_)
        vkDestroyRenderPass(d, pass_, nullptr);
    if (layout_)
        vkDestroyPipelineLayout(d, layout_, nullptr);
    if (pool_)
        vkDestroyDescriptorPool(d, pool_, nullptr);
    for (const auto &source : sources_)
        for (auto view : source.views)
            if (view)
                vkDestroyImageView(d, view, nullptr);
    sources_.clear();
    if (sampler_)
        vkDestroySampler(d, sampler_, nullptr);
    if (descriptors_)
        vkDestroyDescriptorSetLayout(d, descriptors_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
    pass_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    descriptors_ = VK_NULL_HANDLE;
    c_ = nullptr;
}
