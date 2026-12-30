// ps5-native-app-boilerplate / ProsperoLight - offscreen PyroWave motion checks.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// No decoder, display or PS5 needed. Use the actual plane allocation, motion
// pipelines, projection, YUV shader and overlay on a Vulkan 1.3 CPU driver.
#define VOLK_IMPLEMENTATION
#include "pyrowave/video/pyrowave_renderer.hpp"
#include "pyrowave/frame_probe.hpp"
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "pyrowave/video/nv12_source.hpp"
#endif
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif
#if TEST_PYROWAVE_CODEC
#include "pyrowave/pyrowave/pyrowave_decoder.hpp"
#endif
#include "spatial.hpp"
#include <chrono>
#include <cassert>
#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <thread>

using namespace prosperolight::pyrowave::probe;
using namespace std::literals;

void log_line(const char *fmt, ...)
{
    if (!std::getenv("PL_VERBOSE"))
        return;
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}
[[noreturn]] void fail(const char *reason)
{
    throw std::runtime_error(reason);
}
#include "offscreen_stubs.hpp"

namespace
{
constexpr unsigned width = 1920, height = 1080, pixels = width * height;
using Image = std::vector<uint8_t>;
PFN_vkCreateRenderPass create_pass;
VkResult offscreen_pass(VkDevice device, const VkRenderPassCreateInfo *info,
                        const VkAllocationCallbacks *alloc, VkRenderPass *pass)
{
    assert(info->attachmentCount == 1);
    auto target = info->pAttachments[0];
    if (target.finalLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
        target.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    auto copy = *info;
    copy.pAttachments = &target;
    return create_pass(device, &copy, alloc, pass);
}

struct Fixture
{
    VulkanContext &c;
    Output source;
    PyroWaveRenderer renderer;
    VkImage target{};
    VkImageView view{};
    VkDeviceMemory image_memory{}, staging_memory{};
    VkBuffer staging{};
    uint8_t *data{};
    PanPredictor predictor;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    prosperolight::postdecode::RegionalMotion regional;
#endif
    uint32_t number{};
    size_t frame_bytes{}, cap{256 * 1024};
    bool profiling{};
    double decode_us{}, render_us{}, draw_us{};
    void begin_queries()
    {
        if (profiling)
        {
            vkCmdResetQueryPool(c.cmd, c.queries, 0, 3);
            timestamp(0);
        }
    }
    void timestamp(unsigned index)
    {
        if (profiling)
            vkCmdWriteTimestamp(c.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, c.queries, index);
    }
    void read_queries(bool single)
    {
        if (!profiling)
            return;
        uint64_t t[3]{};
        VK_OK(vkGetQueryPoolResults(c.device, c.queries, 0, single ? 2 : 3, sizeof(t), t,
                                    sizeof(t[0]), VK_QUERY_RESULT_64_BIT));
        const auto mask = UINT64_MAX >> (64u - c.timestamp_bits);
        const auto diff = [&](unsigned k)
        { return double((t[k + 1] - t[k]) & mask) * c.props.limits.timestampPeriod / 1000.; };
        if (single)
            draw_us = diff(0);
        else
        {
            decode_us = diff(0);
            render_us = diff(1);
        }
    }
#if TEST_PYROWAVE_CODEC
    pyrowave_encoder encoder{};
    PyroWaveDecoder decoder;
#endif

    explicit Fixture(VulkanContext &ctx, unsigned depth = 8, bool hdr = false)
        : c(ctx), source(ctx, width, height, depth)
    {
        auto d = c.device;
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.extent = {width, height, 1};
        ii.format = hdr ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : VK_FORMAT_R8G8B8A8_UNORM;
        ii.mipLevels = ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VK_OK(vkCreateImage(d, &ii, nullptr, &target));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(d, target, &req);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = c.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK_OK(vkAllocateMemory(d, &ai, nullptr, &image_memory));
        VK_OK(vkBindImageMemory(d, target, image_memory, 0));
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = ii.format;
        vi.image = target;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_OK(vkCreateImageView(d, &vi, nullptr, &view));
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = pixels * 4;
#if PROSPEROLIGHT_UPSCALE
        bi.size *= 5; // 2160p scanout plus the 1080p image before filtering.
#endif
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK_OK(vkCreateBuffer(d, &bi, nullptr, &staging));
        vkGetBufferMemoryRequirements(d, staging, &req);
        ai.memoryTypeIndex =
            c.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        // Prefer a cached mapping for the benchmark's CPU readback.
        // Production presentation never reads an image back to the host.
        constexpr auto cached = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        for (unsigned i = 0; i < c.memory.memoryTypeCount; ++i)
            if ((req.memoryTypeBits & (1u << i)) &&
                (c.memory.memoryTypes[i].propertyFlags & cached) == cached)
            {
                ai.memoryTypeIndex = i;
                break;
            }
        ai.allocationSize = req.size;
        VK_OK(vkAllocateMemory(d, &ai, nullptr, &staging_memory));
        VK_OK(vkBindBufferMemory(d, staging, staging_memory, 0));
        void *mapped = nullptr;
        VK_OK(vkMapMemory(d, staging_memory, 0, VK_WHOLE_SIZE, 0, &mapped));
        data = static_cast<uint8_t *>(mapped);
        // The console's PRESENT_SRC is replaced by a readable offscreen target.
        create_pass = vkCreateRenderPass;
        vkCreateRenderPass = offscreen_pass;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        renderer.conversion.set_signal(depth == 10, hdr, false);
#endif
        renderer.initialize(c, source, ii.format, {view}, width, height);
        vkCreateRenderPass = create_pass;
        if (depth == 8)
            assert(renderer.enable_motion(true));
#if TEST_PYROWAVE_CODEC
        pyrowave_encoder_create_info info{};
        info.device = c.pyro;
        info.width = width;
        info.height = height;
        info.chroma = PYROWAVE_CHROMA_SUBSAMPLING_420;
        PW_OK(pyrowave_encoder_create(&info, &encoder));
        assert(decoder.initialize(c, width, height, false));
#endif
    }

    ~Fixture()
    {
        auto d = c.device;
        vkDeviceWaitIdle(d);
        renderer.shutdown();
#if TEST_PYROWAVE_CODEC
        decoder.shutdown();
        pyrowave_encoder_destroy(encoder);
#endif
        vkUnmapMemory(d, staging_memory);
        vkDestroyBuffer(d, staging, nullptr);
        vkFreeMemory(d, staging_memory, nullptr);
        vkDestroyImageView(d, view, nullptr);
        vkDestroyImage(d, target, nullptr);
        vkFreeMemory(d, image_memory, nullptr);
    }

#if TEST_PYROWAVE_CODEC
    // The packing boundary is a target. A single complete 32x32 block
    // can exceed it. Keep intact codec blocks, independent of transport.
    static constexpr size_t packet_size = 1200, block_limit = 16384;
    static constexpr unsigned group_limit = (width / 32) * ((height + 31) / 32) + 1;
    void encode()
    {
        pyrowave_cpu_buffer planes{};
        planes.format = PYROWAVE_CPU_BUFFER_FORMAT_YUV420P;
        planes.width = width;
        planes.height = height;
        for (unsigned i = 0; i < 3; ++i)
        {
            planes.row_stride_in_bytes[i] = i ? width / 2 : width;
            planes.plane_size_in_bytes[i] = i ? pixels / 4 : pixels;
            planes.data[i] = data + (i ? pixels + (i - 1) * pixels / 4 : 0);
        }
        const pyrowave_rate_control rate{cap};
        PW_OK(pyrowave_encoder_encode_cpu(encoder, &planes, &rate));
        size_t count{};
        PW_OK(pyrowave_encoder_compute_num_packets(encoder, packet_size, &count));
        assert(count);
        std::vector<pyrowave_packet> packets(count);
        Image bytes(pixels * 2);
        PW_OK(pyrowave_encoder_packetize(encoder, packets.data(), packet_size, &count, bytes.data(),
                                         bytes.size()));
        const uint32_t n = uint32_t(count);
        assert(n == count && n > 0 && n <= group_limit && n <= packets.size());
        packets.resize(n);
        for (const auto &p : packets)
        {
            const uint32_t len = uint32_t(p.size);
            assert(len && len <= block_limit && p.offset + len <= bytes.size());
            const auto *packet = bytes.data() + p.offset;
            frame_bytes += len;
            assert(decoder.push_packet(packet, len));
        }
    }
    // Discrete encoders and software Vulkan drivers expose different
    // memory types. Split only this offline image test at decoded 4:2:0.
    // Keep the actual byte count alongside each reconstructed picture.
    int decoded_stream()
    {
#if defined(_WIN32)
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        cap = 200000000 / 8 / 60;
        Image input(pixels * 3 / 2);
        unsigned frames = 0;
        while (auto n = fread(input.data(), 1, input.size(), stdin))
        {
            if (n != input.size())
                return 2;
            upload(input);
            c.begin();
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            for (unsigned i = 0; i < 3; ++i)
            {
                const auto &p = source.planes[i];
                b.image = p.image;
                b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
                b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                     &b);
                VkBufferImageCopy region{};
                region.bufferOffset = i ? pixels + (i - 1) * pixels / 4 : 0;
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                region.imageExtent = {p.width, p.height, 1};
                vkCmdCopyImageToBuffer(c.cmd, p.image, b.newLayout, staging, 1, &region);
                std::swap(b.oldLayout, b.newLayout);
                b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                     VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0,
                                     nullptr, 1, &b);
                std::swap(b.oldLayout, b.newLayout);
            }
            VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                 0, 1, &host, 0, nullptr, 0, nullptr);
            c.submit_wait();
            const uint32_t count = uint32_t(frame_bytes);
            if (!count || fwrite(&count, sizeof(count), 1, stdout) != 1 ||
                fwrite(data, 1, input.size(), stdout) != input.size())
                return 2;
            ++frames;
        }
        return frames && !(frames % 2) && feof(stdin) && !fflush(stdout) ? 0 : 2;
    }
#endif

    void upload(const Image &luma, [[maybe_unused]] bool raw = false)
    {
        const unsigned bytes = source.bit_depth == 10 ? 2 : 1;
        const bool color = luma.size() == bytes * pixels * 3 / 2;
        assert(color || luma.size() == pixels);
        memcpy(data, luma.data(), luma.size());
        if (!color)
            memset(data + pixels, 128, pixels / 2);
#if TEST_PYROWAVE_CODEC
        if (!raw)
        {
            // Compress the reference as well as the input. This exercises the
            // production packet decoder and compute-to-history dependencies.
            decoder.reset_frame();
            frame_bytes = 0;
            encode();
            assert(decoder.frame_ready());
            c.begin();
            source.prepare();
            begin_queries();
            assert(decoder.decode(c.cmd, source));
            timestamp(1);
#if PROSPEROLIGHT_PYROWAVE_SPATIAL || PROSPEROLIGHT_POST_DECODE_FRAMEGEN
            // Render the real frame before the optional analysis.
            renderer.render(c.cmd, source, 0);
            timestamp(2);
#endif
        }
        else
#endif
        {
            c.begin();
            for (unsigned p = 0; p < 3; ++p)
            {
                const auto &plane = source.planes[p];
                VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                b.image = source.views.planes[p].image;
                b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                     &b);
                VkBufferImageCopy region{};
                region.bufferOffset = p ? bytes * (pixels + (p - 1) * pixels / 4) : 0;
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                region.imageExtent = {plane.width, plane.height, 1};
                vkCmdCopyBufferToImage(c.cmd, staging, b.image, b.newLayout, 1, &region);
                b.oldLayout = b.newLayout;
                b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT;
                vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                                         VK_PIPELINE_STAGE_HOST_BIT,
                                     0, 0, nullptr, 0, nullptr, 1, &b);
            }
        }
        c.submit_wait();
        read_queries(false);
    }

    Estimate analyze(const Image &luma, uint64_t pts = 0)
    {
        upload(luma);
        return analyze_planes(pts);
    }

    Estimate analyze_planes(uint64_t pts = 0)
    {
        Estimate e{};
        ++number;
        predictor.begin(e, number, pts ? pts : uint64_t(number) * 1000000 / 60, 16667);
        auto &gpu = renderer.motion;
        assert(gpu.submit(e));
        // Only the offline test waits for a result. A software driver cannot
        // satisfy the real console's opportunity and cost limits.
        VK_OK(vkQueueWaitIdle(c.queue));
        assert(gpu.collect(e));
        predictor.finish(e, gpu.tiles(), 8333);
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        const auto tick = std::chrono::steady_clock::now();
        regional.update(e.regions, number, e, gpu.vectors(), 8333);
        e.fit_us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - tick)
                                .count());
#endif
        assert(!gpu.collect(e));
        printf("%2u %-11s %+5.2f %+5.2f  %3u/%3u  error %.4f -> %.4f\n", number, e.state,
               e.measured.x, e.measured.y, e.inliers, e.useful, e.hold_mae, e.forecast_mae);
        return e;
    }

    Image draw(const Estimate *e = nullptr, bool spatial = false, bool rgba = false)
    {
        c.begin();
        return finish_draw(e, spatial, rgba);
    }

    // LSFG records history, flow and display in the same submission as on PS5.
    Image finish_draw(const Estimate *e, bool spatial, bool rgba)
    {
        const auto step = e ? e->step : Shift{};
        PyroWaveProjection projection{step.x / history_width, step.y / history_height};
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
        if (e && spatial && e->regions.active())
            projection.regions = e->regions;
#endif
        begin_queries();
        renderer.render(c.cmd, source, 0, e ? &projection : nullptr, spatial);
        timestamp(1);
        VkImageMemoryBarrier copy = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        copy.image = target;
        copy.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        copy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        copy.srcQueueFamilyIndex = copy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        copy.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        copy.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        copy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &copy);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {width, height, 1};
        vkCmdCopyImageToBuffer(c.cmd, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1,
                               &region);
        VkMemoryBarrier barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                             1, &barrier, 0, nullptr, 0, nullptr);
        c.submit_wait();
        read_queries(true);
        if (rgba)
            return Image(data, data + pixels * 4);
        Image out(pixels);
        for (unsigned i = 0; i < pixels; ++i)
            out[i] = data[4 * i + 1];
        return out;
    }
};

unsigned mix(unsigned x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

bool hud(unsigned x, unsigned y)
{
    return (x >= 80 && x < 304 && y >= 60 && y < 116) ||
           (x >= 940 && x < 980 && y >= 536 && y < 544) ||
           (x >= 956 && x < 964 && y >= 520 && y < 560);
}

// Seeded, nonperiodic fine and coarse detail with a fixed screen-space
// gauge and reticle. Coordinates are in full-resolution source pixels.
Image scene(int dx, int dy, unsigned seed = 17)
{
    Image image(pixels);
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x)
        {
            const auto u = unsigned(int(x) + 256 - dx);
            const auto v = unsigned(int(y) + 256 - dy);
            const auto fine = mix((u / 9u) + 65537u * (v / 13u) + seed);
            const auto coarse = mix((u / 37u) + 65537u * (v / 49u) + seed);
            const auto value = 38u + (fine % 82u) + (coarse % 88u);
            image[y * width + x] = hud(x, y) ? (x < 304 && (x & 8u) ? 20 : 234) : uint8_t(value);
        }
    return image;
}

void midpoint(Fixture &f, const Estimate &e, int dx, int dy, int x, int y)
{
    const auto hold = f.draw();
    const auto prediction = f.draw(&e);
    assert(f.draw() == hold);
    // Withheld 120 Hz picture, available only after both outputs are saved.
    f.upload(scene(x + dx / 2, y + dy / 2));
    const auto truth = f.draw();
    uint64_t held = 0, warped = 0, error_ui = 0, samples_ui = 0;
    for (unsigned i = 0; i < pixels; ++i)
    {
        const auto error = unsigned(std::abs(int(prediction[i]) - truth[i]));
        held += unsigned(std::abs(int(hold[i]) - truth[i]));
        warped += error;
        if (hud(i % width, i / width))
        {
            error_ui += error;
            ++samples_ui;
        }
    }
    printf("pan %+d,%+d midpoint MAE %.3f -> %.3f, game HUD %.3f\n", dx, dy, double(held) / pixels,
           double(warped) / pixels, double(error_ui) / samples_ui);
    assert(held > 0 && warped < held * 0.60);
    assert(double(error_ui) / samples_ui < 4.0);
}

void pan(Fixture &f, int dx, int dy)
{
    f.predictor.reset();
    // Give the slow pan one extra real pair to seed the velocity filter.
    if (dx == 6 && dy == 0)
    {
        assert(f.analyze(scene(-dx, 0)).state == "prime"sv);
        assert(f.analyze(scene(0, 0)).state == "arming"sv);
        assert(f.analyze(scene(dx, 0)).accepted);
    }
    else
    {
        assert(f.analyze(scene(0, 0)).state == "prime"sv);
        assert(f.analyze(scene(dx, dy)).state == "arming"sv);
    }
    auto e = f.analyze(scene(2 * dx, 2 * dy));
    if (dx == 6 && dy == 0)
        assert(e.filtered);
    assert(e.accepted && e.state == "ready"sv);
    assert(std::abs(e.measured.x * 4 - dx) < 1.0f);
    assert(std::abs(e.measured.y * 4 - dy) < 1.0f);
    midpoint(f, e, dx, dy, 2 * dx, 2 * dy);
    assert(!f.analyze(scene(dx, dy)).accepted);    // reversal
    assert(!f.analyze(scene(dx, dy)).accepted);    // duplicate
    assert(!f.analyze(scene(0, 0, 812)).accepted); // cut
}

// Use the same 120 Hz display for both policies. Shadow handles the
// original cases. The reservation fixture also models prediction flips.
struct Policy
{
    Cadence cadence{};
    SlotClock clock{};
    Sample last{};

    bool accept(unsigned n, const Estimate &e, bool trend, unsigned flip_us, bool contested,
                bool field_ready = false)
    {
        Sample s{};
        s.frame = int(n);
        s.measured_x100 = 12000;
        s.interval_us = 16667;
        s.arrival_us = 1000000 + uint64_t(n) * 1000000 / 60;
        // In the contested fixture, move submission 300 us earlier on
        // every eighth picture. Keep the same 120 Hz edges for both arms.
        const auto arg =
            contested && n > 1 ? std::max(last.real.argument, last.redraw.argument) + 1 : n;
        s.real = {arg, s.arrival_us + 1000 + (contested && n % 8 ? 300 : 0)};
        if (flip_us != 4000)
            s.ready_us = s.real.submit_us;
        s.motion = e;
        uint64_t t = s.real.submit_us;
        const auto poll = [&]
        {
            PresentationStats out{};
            out.available = out.vblank_available = true;
            if (contested)
            {
                const auto edge = s.arrival_us + flip_us;
                const unsigned tick = t < edge ? 0 : t < edge + 8333 ? 1 : 2;
                out.shown = arg - 1 + tick;
                out.vblanks = 2 * n - 1 + tick;
                return out;
            }
            out.shown = t >= s.arrival_us + flip_us ? n : n - 1;
            out.vblanks = 2 * n;
            return out;
        };
        const auto idle = [&](unsigned us)
        {
            t += us;
            return true;
        };
        const auto draw = [&](Sample &row, uint64_t)
        {
            if (!row.projects() && !row.spatial_draw)
                throw std::logic_error("Missing projection during submission");
            row.start_us = t;
            row.redraw = {arg + 1, t += 500};
            row.end_us = t;
            return "drawn";
        };
        measure(
            s, contested ? Mode::Predict : Mode::Shadow, 12000, 100, [&] { return t; }, poll, idle,
            draw, cadence, NoAnalysis{}, n == 1 ? nullptr : &last, &clock, true, true, true, true,
            true, true, true, !trend, !trend, !trend, trend, field_ready);
        last = s;
        return contested ? s.redraw.argument != 0 : s.decision == "shadow"sv;
    }
};

double error(const Image &picture, const Image &truth)
{
    uint64_t sum = 0;
    for (unsigned i = 0; i < pixels; ++i)
        sum += unsigned(std::abs(int(picture[i]) - int(truth[i])));
    return double(sum) / pixels;
}

// Compare the actual 16x9 grid with the 40x22 forward/reverse estimator.
// Score nearest-tile projections with exactly the same patch and pin tests.
int reuse(Fixture &f, const char *path, const char *ramp)
{
    using namespace spatial;
    std::ifstream lookup(ramp);
    std::string header;
    std::getline(lookup, header);
    int lut[256];
    for (auto &v : lut)
        if (!(lookup >> v) || v < 0 || v > 255)
            return 2;
    std::ofstream csv(path);
    csv << "pair,usable,valid,covered,close,changed,pinned,hold,coarse,dense\n";
    Image luma(pixels), prior, small, expected, projected, truth(pixels);
    Field past{};
    for (int i = 1; i <= 300; ++i)
    {
        if (fread(luma.data(), 1, pixels, stdin) != pixels)
            return 2;
        const auto e = f.analyze(luma, 1000000 + uint64_t(i) * 1000000 / 60);
        for (auto &v : luma)
            v = lut[v];
        auto current = reduce(luma);
        if (i == 1)
        {
            prior = luma;
            small = current;
        }
        auto forward = search(current, small);
        Stats s{}, t{};
        const auto field = check(forward, search(small, current), past, s);
        Field coarse{};
        unsigned usable = 0, covered = 0, close = 0;
        if (e.paired)
            for (int y = 1; y < M - 1; ++y)
                for (int x = 1; x < N - 1; ++x)
                {
                    const auto &tile =
                        f.renderer.motion
                            .tiles()[((y * S + 6) / 30) * tile_columns + (x * S + 6) / 30];
                    if (tile.texture < 0.018f || tile.best >= 0.075f ||
                        tile.alternative <= 1.12f * tile.best + 0.003f ||
                        tile.best >= 0.88f * tile.stationary || std::abs(tile.motion.x) > 7 ||
                        std::abs(tile.motion.y) > 7)
                        continue;
                    ++usable;
                    const int k = y * N + x;
                    coarse[k] = {tile.motion.x, tile.motion.y, 1};
                    if (field[k].confidence)
                    {
                        ++covered;
                        close += delta(field[k], coarse[k]) <= 0.25f;
                    }
                }
        project(field, luma, prior, expected, s);
        project(coarse, luma, prior, projected, t);
        if (fread(truth.data(), 1, pixels, stdin) != pixels)
            return 2;
        unsigned hold = 0, reuse_error = 0, dense = 0;
        for (unsigned k = 0; k < pixels; ++k)
        {
            int real = lut[truth[k]];
            hold += std::abs(luma[k] - real);
            reuse_error += std::abs(projected[k] - real);
            dense += std::abs(expected[k] - real);
        }
        csv << i << ',' << usable << ',' << s.valid << ',' << covered << ',' << close << ','
            << t.changed << ',' << t.pinned << ',' << hold << ',' << reuse_error << ',' << dense
            << '\n';
        small.swap(current);
        prior.swap(luma);
        past = forward;
    }
    csv.close();
    return csv && std::getchar() == EOF ? 0 : 3;
}

int footage(Fixture &f, const char *path, bool jitter, unsigned flip_us, bool contested, bool local)
{
    std::ofstream csv(path);
    if (local)
        csv << "pair,pts_us,motion,r20,r22,hold_mae,r20_mae,r22_mae,spatial,valid,occluded,pinned,"
               "changed,cpu_us\n";
    else
        csv << "pair,pts_us,motion,dx,dy,inliers,useful,r20,r21,fit_span,hold_mae,r20_mae,r21_mae,"
               "steady_return,settling,gap_fill,fresh_resume,sustained,bound_release,pair_recovery,"
               "pair_resume,cycle_draw,cycle_resume,change_recovery,trend_draw,trend_resume\n";
    Policy old, candidate;
    spatial::Reference field;
    Image luma(pixels);
    unsigned n = 0;
    for (;;)
    {
        const auto count = fread(luma.data(), 1, pixels, stdin);
        if (!count && feof(stdin))
            break;
        if (count != pixels)
            return 2;
        ++n;
        // Periodic 3/5 tick capture timestamps on a regular delivery clock.
        const auto pts = 1000000 + uint64_t(n) * 1000000 / 60 - (jitter && n % 12 == 6 ? 4167 : 0);
        const auto e = f.analyze(luma, pts);
        const bool a = old.accept(n, e, false, flip_us, contested);
        const auto hold = f.draw();
        const auto start = std::chrono::steady_clock::now();
        const bool ready =
            local && field.push(hold, !a && (e.state == "local"sv || e.state == "ambiguous"sv));
        const auto cpu = std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
        const bool b = candidate.accept(n, e, !local, flip_us, contested, ready);
        const bool extra = candidate.last.spatial_draw;
        const auto first = a ? f.draw(&old.last.motion) : Image{};
        const bool shared = !extra && a && b &&
                            old.last.motion.step.x == candidate.last.motion.step.x &&
                            old.last.motion.step.y == candidate.last.motion.step.y;
        const auto second = !extra && b && !shared ? f.draw(&candidate.last.motion) : Image{};
        // Read the next 120 Hz image only after both submissions and readbacks.
        // upload() does not advance the predictor or its GPU history.
        if (fread(luma.data(), 1, pixels, stdin) != pixels)
            return 2;
        f.upload(luma);
        const auto truth = f.draw();
        const auto base = error(hold, truth);
        const auto before = a ? error(first, truth) : base;
        const auto after = extra    ? error(field.prediction, truth)
                           : shared ? before
                           : b      ? error(second, truth)
                                    : base;
        if (local)
        {
            const auto &s = field.stats;
            csv << n << ',' << pts << ',' << e.state << ',' << a << ',' << b << ',' << base << ','
                << before << ',' << after << ',' << extra << ',' << s.valid << ',' << s.occluded
                << ',' << s.pinned << ',' << (extra ? s.changed : 0) << ',' << cpu << '\n';
            continue;
        }
        csv << n << ',' << pts << ',' << e.state << ',' << e.measured.x << ',' << e.measured.y
            << ',' << e.inliers << ',' << e.useful << ',' << a << ',' << b << ','
            << candidate.last.fit_span << ',' << base << ',' << before << ',' << after << ','
            << candidate.last.steady_return << ',' << candidate.last.settling << ','
            << candidate.last.gap_fill << ',' << candidate.last.fresh_resume << ','
            << candidate.last.sustained << ',' << candidate.last.bound_release << ','
            << candidate.last.pair_recovery << ',' << candidate.last.pair_resume << ','
            << candidate.last.cycle_draw << ',' << candidate.last.cycle_resume << ','
            << candidate.last.change_recovery << ',' << candidate.last.trend_draw << ','
            << candidate.last.trend_resume << '\n';
    }
    csv.close();
    return n >= 2 && csv ? 0 : 2;
}

#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#include "nv12_vulkan.hpp"
#endif
} // namespace
#ifndef PL_OFFSCREEN_FIXTURE_ONLY
int main(int argc, char **argv)
{
    setbuf(stdout, nullptr);
    VulkanContext c;
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    if ((argc == 3 || argc == 4) && (argv[1] == "--post-score"sv || argv[1] == "--post-steps"sv))
    {
        if (argc == 4 && !freopen(argv[3], "rb", stdin))
            return 2;
#if TEST_PYROWAVE_CODEC
        c.init(false);
#else
        c.init(false, true);
#endif
        fprintf(stderr, "Vulkan post-decode device %s\n", c.props.deviceName);
        Fixture f(c);
        return decoded_score(f, argv[2], argv[1] == "--post-steps"sv);
    }
#if !TEST_PYROWAVE_CODEC
    if (argc == 2 && (argv[1] == "--nv12"sv || argv[1] == "--nv12-stdin"sv ||
                      argv[1] == "--nv12-split"sv || argv[1] == "--nv12-wide"sv))
    {
        c.init(false, true);
        fprintf(stderr, "Vulkan NV12 device %s\n", c.props.deviceName);
        Fixture f(c);
        if (argv[1] == "--nv12-split"sv)
            return split_motion_test(f, 12);
        if (argv[1] == "--nv12-wide"sv)
            return split_motion_test(f, 40);
        return nv12_test(f, argv[1] == "--nv12-stdin"sv);
    }
#endif
#endif
    c.init(false);
    fprintf(stderr, "Vulkan device %s\n", c.props.deviceName);
    Fixture f(c);
#if TEST_PYROWAVE_CODEC && PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    if (argc == 4 && argv[1] == "--export-decoded"sv)
    {
        if (!freopen(argv[2], "rb", stdin) || !freopen(argv[3], "wb", stdout))
            return 2;
        return f.decoded_stream();
    }
#endif
    if (argc == 4 && argv[1] == "--reuse"sv)
        return reuse(f, argv[2], argv[3]);
    if (argc == 2 && argv[1] == "--luma-lut"sv)
    {
        Image ramp(pixels);
        for (unsigned i = 0; i < pixels; ++i)
            ramp[i] = uint8_t(i % width / 7);
        f.upload(ramp);
        const auto out = f.draw();
        for (unsigned i = 0; i < 256; ++i)
            printf("%u\n", unsigned(out[height / 2 * width + i * 7 + 3]));
        return 0;
    }
    const bool local = argc >= 4 && argv[argc - 1] == "--spatial"sv;
    if (local)
        --argc;
    if ((argc == 3 || (argc == 4 && (argv[3] == "--edge"sv || argv[3] == "--tail"sv ||
                                     argv[3] == "--bound"sv || argv[3] == "--resolved"sv))) &&
        (argv[1] == "--footage"sv || argv[1] == "--jitter"sv))
        return footage(f, argv[2], argv[1] == "--jitter"sv,
                       argc == 3                   ? 4000
                       : argv[3] == "--edge"sv     ? 1600
                       : argv[3] == "--bound"sv    ? 8965
                       : argv[3] == "--resolved"sv ? 8950
                                                   : 7000,
                       argc == 4 && (argv[3] == "--bound"sv || argv[3] == "--resolved"sv), local);
    if (argc != 1)
        return 2;
    pan(f, 12, -8);
    pan(f, -8, 0);
    pan(f, 0, 16);
    pan(f, 10, -6);
    pan(f, 6, 0);
    for (int dx : {-12, 12})
    {
        f.predictor.reset();
        f.analyze(scene(0, 0), 1000000);
        f.analyze(scene(dx, 0), 1016667);
        f.analyze(scene(dx * 2, 0), 1033334);
        f.analyze(scene(dx * 3, 0), 1045834);
        f.analyze(scene(dx * 4, 0), 1066667);
        const auto first = f.analyze(scene(dx * 5, 0), 1083334);
        const auto second = f.analyze(scene(dx * 6, 0), 1100000);
        assert(first.accepted && second.accepted && first.confident() && second.confident());
        assert(PanContinuity::agrees(first.measured, second.measured, 0.15f));
        midpoint(f, second, dx, 0, dx * 6, 0);
        assert(!f.analyze(scene(dx * 5, 0), 1116667).accepted);
    }
    // Same visual displacement across a complementary 25 / 8.33 ms pair.
    f.predictor.reset();
    f.analyze(scene(0, 0), 1000000);
    f.analyze(scene(12, 0), 1016667);
    assert(f.analyze(scene(24, 0), 1033334).accepted);
    const auto uncertain = f.analyze(scene(36, 0), 1058334);
    assert(uncertain.normalized && !uncertain.accepted);
    const auto corrected = f.analyze(scene(48, 0), 1066667);
    assert(corrected.clock_confirmed && corrected.accepted);
    assert(std::abs(corrected.step.x - 1.5f) < 0.15f);
    assert(!f.analyze(scene(36, 0), 1091667).accepted);
    f.predictor.reset();
    auto base = scene(0, 0);
    for (int i = 0; i < 4; ++i)
    {
        auto local = scene(12 * i, 0);
        for (unsigned y = 360; y < 720; ++y)
            std::copy_n(local.data() + y * width + 640, 640, base.data() + y * width + 640);
        assert(!f.analyze(base).accepted);
    }
    assert(!f.analyze(Image(pixels, 70)).accepted);
    assert(!f.analyze(Image(pixels, 128)).accepted);
    puts("PyroWave offscreen prediction checks passed.");
}
#endif
