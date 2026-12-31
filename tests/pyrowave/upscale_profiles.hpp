// ps5-native-app-boilerplate / ProsperoLight - 4K output compatibility checks.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "hdr_tone_mapping.hpp"

// The PyroWave boundary is three normalized planes. Replay their contents in
// the same submission as production instead of requiring an encoder or PS5.
class PlanarReplay final : public DecodedPresenter
{
  public:
    explicit PlanarReplay(VulkanContext &c) : DecodedPresenter(c)
    {
    }
    ~PlanarReplay()
    {
        shutdown();
    }

  private:
    void open_source(unsigned w, unsigned h, bool, bool ten) override
    {
        output_ = std::make_unique<Output>(c_, w, h, ten ? 10 : 8);
    }
    void close_source() override
    {
    }
    void record_source(VkCommandBuffer cmd, Output &out) override
    {
        const unsigned bytes = out.bit_depth == 10 ? 2 : 1;
        for (unsigned p = 0; p < 3; ++p)
        {
            auto &plane = out.planes[p];
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.image = plane.image;
            b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
            VkBufferImageCopy r{};
            r.bufferOffset = p ? bytes * (pixels + (p - 1) * pixels / 4) : 0;
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            r.imageExtent = {plane.width, plane.height, 1};
            vkCmdCopyBufferToImage(cmd, screen.ref->staging, b.image, b.newLayout, 1, &r);
            std::swap(b.oldLayout, b.newLayout);
            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
                                 1, &b);
        }
    }
};

using Profile = UpscaleProfile;
static bool refuse_enlarged;
static VkResult refuse_target(VkDevice d, const VkImageCreateInfo *info,
                              const VkAllocationCallbacks *a, VkImage *out)
{
    if (refuse_enlarged && info->extent.width == out_w &&
        (info->usage & VK_IMAGE_USAGE_SAMPLED_BIT))
    {
        refuse_enlarged = false;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return create_image(d, info, a, out);
}

static std::vector<Image> profile_run(VulkanContext &c, Profile profile, bool ten, bool hdr,
                                      bool planar, bool fallback = false, unsigned hz = 119880,
                                      bool missing_cache = false, bool high = true,
                                      bool lsfg = true, bool early = false)
{
    auto *ref = screen.ref;
    auto copy = screen.copy;
    auto file = screen.file;
    screen = {};
    screen.ref = ref;
    screen.copy = copy;
    screen.file = file;
    screen.refresh = hz;
    screen.high = high;
    screen.hdr = hdr;
    namespace tone = prosperolight::hdr;
    tone::stream_source = 0;
    tone::stream_target = hdr ? 400 : 0;
    std::vector<Image> frames;
    screen.frames = &frames;
    const unsigned pitch = ten ? width : 2048, rows = 1088,
                   stride = pitch * rows * 3 / (ten ? 1 : 2);
    Image storage(2 * stride + 16384, 0xa5);
    auto *base = storage.data() + ((-uintptr_t(storage.data())) & 16383);
    HardwarePresenter native(c);
    PlanarReplay planes(c);
    if (!planar)
        native.preflight({base, 2 * stride, stride, width, height, ten, hdr});
    auto &p =
        planar ? static_cast<DecodedPresenter &>(planes) : static_cast<DecodedPresenter &>(native);
    assert(p.set_upscale_profile(profile));
    vkCreateRenderPass = offscreen_pass;
    refuse_enlarged = fallback;
    create_image = vkCreateImage;
    vkCreateImage = refuse_target;
    p.initialize(width, height, 60, false, hdr, ten, true, false, 1, out_w, out_h, false, high,
                 lsfg);
    vkCreateImage = create_image;
    vkCreateRenderPass = create_pass;
    assert(!refuse_enlarged && !p.set_upscale_profile({Profile::Linear}));
    auto *active = p.active_upscale_profile();
    const bool pairs = lsfg && hz == 119880;
    if (profile.filter == Profile::Off && !pairs)
        assert(!active);
    else
        assert(active &&
               active->filter == ((fallback || missing_cache || profile.filter == Profile::Off)
                                      ? Profile::Linear
                                      : profile.effective(ten, hdr).filter));
    if (lsfg)
        assert(p.enable_lsfg() == pairs);
    if (!pairs && !profile.ls1())
        assert(!screen.opens);
    for (unsigned n = 0; n < 3; n++)
    {
        auto store = [&](unsigned pos, unsigned index, unsigned code)
        {
            if (ten)
            {
                reinterpret_cast<uint16_t *>(base)[pos] = code;
                reinterpret_cast<uint16_t *>(ref->data)[index] = (code * 65535 + 511) / 1023;
            }
            else
            {
                base[pos] = ref->data[index] = code;
            }
        };
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width; ++x)
            {
                unsigned ramp = ten ? 64 + (x % 877) : 16 + (x % 220);
                // Neutral ramp above a moving colored bar with poisoned pitch padding.
                if (y >= height / 2 && x >= 400 + n * 6 && x < 700 + n * 6)
                    ramp = ten ? 700 : 175;
                store(y * pitch + x, y * width + x, ramp);
            }
        for (unsigned i = 0; i < pixels / 4; ++i)
        {
            auto uv = pitch * (rows + i / (width / 2)) + 2 * (i % (width / 2));
            store(uv, pixels + i, (i < pixels / 8 ? 128 : 103) * (ten ? 4 : 1));
            store(uv + 1, pixels + pixels / 4 + i, (i < pixels / 8 ? 128 : 148) * (ten ? 4 : 1));
        }
        // Late source metadata must affect both displays of the last pair
        // without changing history or applying the same curve twice.
        if (hdr && n == 2)
            tone::stream_source = 2000;
        auto at = 1000000ull + n * 16667;
        screen.time = at + 2500;
        screen.calls = screen.polls = 0;
        screen.presenting = true;
        p.begin_pair(n + 1, at, at, false, false, at + 2400);
        auto pace = [](void *) { ++screen.calls; };
        if (early)
        {
            // PyroWave: the decode is submitted before a display image is free.
            screen.refused = 1;
            planes.decode(n + 1, at);
            assert(!planes.acquire(0) && planes.acquire(0));
        }
        if (planar)
            planes.present(pace, nullptr);
        else
            native.real({base, stride, 0, pitch, rows}, pace, nullptr);
        screen.presenting = false;
        assert(screen.calls == 1);
        CompletedPicture done;
        assert(planes.completed(done) == early && (!early || done.frame == int(n) + 1));
        assert(!planes.completion_pending());
    }
    const unsigned draws = 3 + unsigned(pairs);
    assert(frames.size() == draws && screen.generated == unsigned(pairs) &&
           screen.waits == draws + (early ? 3 : 0) && screen.acquired == draws);
    for (unsigned draw = 0; draw < frames.size(); ++draw)
    {
        auto &frame = frames[draw];
        auto level = [&](unsigned x)
        {
            uint32_t word;
            memcpy(&word, &frame[4 * (out_w * 128 + x)], 4);
            return int(hdr ? word & 1023 : (word >> 8) & 255);
        };
        assert(level(0) <= 2);
        if (hdr)
        {
            auto curve = tone::curve(draw < 2 ? 0 : 2000, 400);
            for (int x : {565, 680, 810})
                assert(std::abs(level(2 * x) - 1023.f * tone::apply(curve, (x - .25f) / 876.f)) <
                       3.f);
        }
        for (int x = 10; x < 200; ++x)
        {
            const auto expected = double(x) * (hdr ? 1023 : 255) / (ten ? 876 : 219);
            assert(std::abs(level(2 * x) - expected) < 4.);
        }
    }
    tone::stream_target = 0;
    tone::stream_source = 0;
    screen.frames = nullptr;
    return frames;
}
static void check_profiles(VulkanContext &c)
{
    // Confirmed midpoints can be fewer than rendered midpoints. Hold must clear
    // the previous window without reporting stale GPU cost or generated FPS.
    {
        OutputScaler scaler;
        scaler.report(1000000);
        scaler.confirmed = 48;
        scaler.sum_us[0] = 6000;
        scaler.draws[0] = 60;
        scaler.sum_us[1] = 12500;
        scaler.draws[1] = 50;
        auto &stats = scaler.display.upscale;
        scaler.report(1999999);
        assert(!stats.generated_fps_x100 && !stats.real_us);
        scaler.report(2000000);
        assert(stats.generated_fps_x100 == 4800 && stats.real_us == 100 &&
               stats.midpoint_us == 250);
        scaler.report(3000000);
        assert(!stats.generated_fps_x100 && !stats.midpoint_us && !stats.real_us);
    }
    for (auto mode : {Profile::Linear, Profile::Fsr, Profile::Luma})
        for (bool ten : {false, true})
        {
            auto native = profile_run(c, {mode}, ten, false, false);
            assert(native == profile_run(c, {mode}, ten, false, true));
            printf("4K filter %d SDR %d-bit: native and planar real + midpoint exact\n", int(mode),
                   ten ? 10 : 8);
        }
    auto hdr = profile_run(c, {Profile::Fsr}, true, true, false);
    assert(hdr == profile_run(c, {Profile::Luma}, true, true, true));
    auto control = profile_run(c, {Profile::Linear}, false, false, false);
    std::vector<Profile::Filter> filters{Profile::Fsr, Profile::Luma};
    if (getenv("PL_TEST_LS1"))
    {
        filters.push_back(Profile::Ls1Performance);
        filters.push_back(Profile::Ls1Quality);
    }
    for (auto filter : filters)
    {
        auto filtered = profile_run(c, {filter, 50, true, false}, false, false, false);
        auto split = profile_run(c, {filter, 50, true, true}, false, false, false);
        if (Profile{filter}.ls1())
        {
            assert(filtered == profile_run(c, {filter, 50, true, false}, false, false, true));
            if (!getenv("PL_TEST_PERFORMANCE"))
            {
                std::vector<Image> previous;
                for (unsigned strength : {0u, 25u, 50u, 75u, 100u})
                {
                    auto current = profile_run(c, {filter, strength}, false, false, false);
                    assert(current != previous);
                    previous = std::move(current);
                }
            }
            assert(profile_run(c, {filter}, true, false, true) ==
                   profile_run(c, {Profile::Linear}, true, false, false));
        }
        assert(control != filtered);
        printf("split preview check %d\n", int(filter));
        for (size_t i = 0; i < split.size(); ++i)
            for (size_t y = 0; y < out_h; ++y)
            {
                size_t at = y * out_w * 4, half = out_w * 2;
                assert(!memcmp(split[i].data() + at, control[i].data() + at, half));
                assert(!memcmp(split[i].data() + at + half, filtered[i].data() + at + half, half));
            }
    }
    std::string cache = getenv("PL_TEST_LS1") ? getenv("PL_TEST_LS1") : "";
    unsetenv("PL_TEST_LS1");
    assert(control ==
           profile_run(c, {Profile::Ls1Quality}, false, false, false, false, 119880, true));
    if (!cache.empty())
        setenv("PL_TEST_LS1", cache.c_str(), 1);
    assert(control == profile_run(c, {Profile::Fsr}, false, false, false, true));
    assert(control == profile_run(c, {Profile::Luma, 0, false}, false, false, false));
    auto raw = profile_run(c, {Profile::Fsr, 0, false}, true, false, false);
    auto sharp = profile_run(c, {Profile::Fsr, 90, false}, true, false, false);
    assert(raw != sharp);
    assert(sharp != profile_run(c, {Profile::Fsr, 90, true}, true, false, false));
    assert(profile_run(c, {Profile::Luma, 75, true}, true, false, false) != raw);
    assert(control == profile_run(c, {Profile::Off}, false, false, false));
    profile_run(c, {Profile::Off}, false, false, false, false, 119880, false, true, false);
    profile_run(c, {Profile::Fsr}, false, false, false, false, 59940);
    puts("HDR control, sharpness, deband, profile switches, allocation and 60 Hz fallbacks passed");
}

// Unpaced keeps up to three pictures in progress and does not wait for the GPU.
// A picture that a newer one replaced must never be drawn or reported.
static void check_unpaced(VulkanContext &c)
{
    auto *ref = screen.ref;
    auto copy = screen.copy;
    auto file = screen.file;
    screen = {};
    screen.ref = ref;
    screen.copy = copy;
    screen.file = file;
    screen.refresh = 59940;
    screen.high = false;
    screen.pacing = 0;
    screen.presenting = true;
    std::vector<Image> frames;
    screen.frames = &frames;
    PlanarReplay p(c);
    assert(p.set_upscale_profile({Profile::Off}));
    vkCreateRenderPass = offscreen_pass;
    p.initialize(width, height, 60, false, false, false, true, false, 0, out_w, out_h);
    vkCreateRenderPass = create_pass;
    const auto decode = [&](int frame)
    {
        // The fixture has one upload buffer; the next picture reuses it.
        VK_OK(vkQueueWaitIdle(c.queue));
        std::fill_n(ref->data, pixels, uint8_t(20 + 10 * frame));
        std::fill_n(ref->data + pixels, pixels / 2, uint8_t(128));
        p.decode(frame, uint64_t(frame) * 1000);
    };
    const auto pace = [](void *) { ++screen.calls; };
    const auto show = [&](int frame, bool repeat)
    {
        screen.calls = 0;
        p.present(pace, nullptr, false, repeat);
        const int expected = ((4 + 10 * frame) * 255 + 109) / 219;
        for (size_t at : {size_t(1), size_t(out_w) * out_h * 2 + 1, frames.back().size() - 3})
            assert(std::abs(int(frames.back()[at]) - expected) <= 1);
        CompletedPicture done;
        assert(p.completion_pending() == !repeat && p.completed(done) == !repeat);
        assert(repeat || (done.frame == frame && done.source_us == uint64_t(frame) * 1000));
        assert(!p.completed(done) && !p.completion_pending());
    };
    int frame = 0;
    // More superseded pictures than there are sets, so every set is reused.
    for (int replaced : {4, 0, 1, 2, 3})
    {
        for (int i = 0; i < replaced; ++i)
        {
            decode(++frame);
            screen.refused = 1;
            assert(!p.acquire(0));
        }
        decode(++frame);
        assert(p.acquire(0));
        show(frame, false);
        if (replaced % 2 == 0)
            show(frame, true);
    }
    assert(frames.size() == 8 && screen.acquired == 8);
    screen.frames = nullptr;
    screen.pacing = 1;
    puts("Unpaced: superseded pictures skipped, newest and repeated pictures exact");
}

// Open a fresh device without enabling LSFG's optional Vulkan features.
static void check_standalone(VulkanContext &c)
{
    check_unpaced(c);
    std::vector<Profile::Filter> filters{Profile::Off, Profile::Linear, Profile::Fsr,
                                         Profile::Luma};
    if (getenv("PL_TEST_LS1"))
    {
        filters.push_back(Profile::Ls1Performance);
        filters.push_back(Profile::Ls1Quality);
    }
    for (auto filter : filters)
    {
        auto real =
            profile_run(c, {filter}, false, false, false, false, 59940, false, false, false);
        assert(real ==
               profile_run(c, {filter}, false, false, true, false, 59940, false, false, false));
        assert(real == profile_run(c, {filter}, false, false, true, false, 59940, false, false,
                                   false, true));
        printf("4K60 standalone filter %d: native, planar and early decode exact, three real "
               "draws\n",
               int(filter));
    }
    profile_run(c, {Profile::Fsr}, true, true, false, false, 59940, false, false, false);
    profile_run(c, {Profile::Luma}, true, false, true, false, 59940, false, false, false);
}
