// ps5-native-app-boilerplate / ProsperoLight - Offscreen Vulkan LSFG checks.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Offscreen LSFG validation. Supply a private DLL path, no assets are written.
#include <vulkan/vulkan.h>
#include "../../src/pyrowave/lsfg/engine.hpp"
#include <cassert>
#include <cmath>
using namespace pl_lsfg::Vulkan;
int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    const unsigned w = argc >= 3 ? 1920 : 512, h = argc >= 3 ? 1080 : 288;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    VkInstance instance;
    check(vkCreateInstance(&ci, nullptr, &instance));
    VkPhysicalDevice physical;
    uint32_t n = 1;
    check(vkEnumeratePhysicalDevices(instance, &n, &physical));
    float priority = 1;
    VkDeviceQueueCreateInfo qi{
        VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &priority};
    VkPhysicalDeviceRobustness2FeaturesEXT robust{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
    robust.nullDescriptor = true;
    VkPhysicalDeviceVulkan12Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                              &robust};
    features.shaderFloat16 = features.vulkanMemoryModel = true;
    VkPhysicalDeviceFeatures base{};
    base.shaderStorageImageExtendedFormats = base.shaderStorageImageWriteWithoutFormat = true;
    const char *ext = VK_EXT_ROBUSTNESS_2_EXTENSION_NAME;
    VkDeviceCreateInfo info{
        VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features, 0, 1, &qi, 0, nullptr, 1, &ext, &base};
    VkDevice d;
    check(vkCreateDevice(physical, &info, nullptr, &d));
    VkQueue q;
    vkGetDeviceQueue(d, 0, 0, &q);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                               VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0};
    VkCommandPool pool;
    check(vkCreateCommandPool(d, &pi, nullptr, &pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                   VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer c;
    check(vkAllocateCommandBuffers(d, &ai, &c));
    {
        Engine e(d, physical, argv[1], {w, h}, argc > 3 ? 0.5f : 1.0f);
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = w * h * 4;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        auto buf = e.allocator.CreateBuffer(bi, MemoryUsage::Upload);
        auto data = buf.Mapped().data();
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {w, h, 1};
        for (int frame = 0; frame < 8; frame++)
        {
            int left = int(w / 4) + frame * 12;
            for (unsigned y = 0; y < h; y++)
                for (unsigned x = 0; x < w; x++)
                {
                    auto p = data + 4 * (y * w + x);
                    bool bright = x >= unsigned(left) && x < unsigned(left) + w / 4;
                    p[0] = p[1] = p[2] = bright ? 230 : 15;
                    p[3] = 255;
                }
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            check(vkBeginCommandBuffer(c, &begin));
            auto &in = e.chain.Input(frame);
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.image = in.Handle();
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
            vkCmdCopyBufferToImage(c, *buf, in.Handle(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            bool generated = e.dispatch(c);
            assert(generated == (frame >= 2));
            if (generated)
                vkCmdCopyImageToBuffer(c, e.result.Handle(), VK_IMAGE_LAYOUT_GENERAL, *buf, 1,
                                       &region);
            check(vkEndCommandBuffer(c));
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &c;
            check(vkQueueSubmit(q, 1, &submit, VK_NULL_HANDLE));
            check(vkQueueWaitIdle(q));
            if (generated)
            {
                double center = 0, weight = 0;
                for (unsigned y = h / 4; y < 3 * h / 4; y++)
                    for (unsigned x = 0; x < w; x++)
                        if (data[(y * w + x) * 4] > 128)
                        {
                            center += x;
                            weight++;
                        }
                double shift = center / weight - (left + w / 8 - .5);
                printf("frame %d midpoint shift %.3f expected -6.0 area %.3f\n", frame, shift,
                       weight / (w * h / 8));
                fflush(stdout);
                assert(weight > 0 && std::abs(shift + 6) < 5.0);
            }
        }
    }
    vkDestroyCommandPool(d, pool, nullptr);
    vkDestroyDevice(d, nullptr);
    vkDestroyInstance(instance, nullptr);
}
