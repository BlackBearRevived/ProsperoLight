// ps5-native-app-boilerplate / ProsperoLight - Offscreen NV12 integration check.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Included alongside the offscreen Fixture. Exercise the production converter,
// renderer and estimator. Copies and readback exist only in this test.
#if !TEST_PYROWAVE_CODEC
void check_planes(Fixture &f, const Image &expected)
{
    auto &c = f.c;
    c.begin();
    VkImageMemoryBarrier barriers[3]{};
    for (unsigned p = 0; p < 3; ++p)
    {
        auto &b = barriers[p];
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.image = f.source.planes[p].image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    }
    vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 3, barriers);
    for (unsigned p = 0; p < 3; ++p)
    {
        const auto &plane = f.source.planes[p];
        VkBufferImageCopy region{};
        region.bufferOffset = p ? pixels + (p - 1) * pixels / 4 : 0;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {plane.width, plane.height, 1};
        vkCmdCopyImageToBuffer(c.cmd, plane.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, f.staging,
                               1, &region);
        auto &b = barriers[p];
        std::swap(b.oldLayout, b.newLayout);
        b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    }
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(c.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                         &host, 0, nullptr, 3, barriers);
    c.submit_wait();
    assert(!memcmp(f.data, expected.data(), expected.size()));
}

struct TestPool
{
    static constexpr unsigned pitch = 2048, rows = 1088, slots = 7;
    static constexpr size_t stride = pitch * rows * 3 / 2;
    static constexpr size_t bytes = slots * stride;
    Image storage;
    uint8_t *base;
    prosperolight::postdecode::Nv12Source input;

    explicit TestPool(Fixture &f)
        : storage(bytes + 16384, 0xa5),
          base(storage.data() + ((-uintptr_t(storage.data())) & 16383)), input(f.c)
    {
        input.initialize({base, bytes, stride, width, height}, f.source);
    }

    void upload(Fixture &f, const Image &planar)
    {
        using prosperolight::postdecode::Nv12Frame;
        const auto slot = (f.number * 3 + 6) % slots;
        auto *dst = base + slot * stride;
        for (unsigned row = 0; row < height; ++row)
            memcpy(dst + row * pitch, planar.data() + row * width, width);
        for (unsigned i = 0; i < pixels / 4; ++i)
        {
            const unsigned index = (rows + i / (width / 2)) * pitch + (i * 2) % width;
            dst[index] = planar[pixels + i];
            dst[index + 1] = planar[pixels + pixels / 4 + i];
        }
        const Nv12Frame frame{dst, stride, slot, pitch, rows};
        auto &c = f.c;
        c.begin();
        f.source.prepare();
        f.begin_queries();
        input.record(c.cmd, frame);
        f.timestamp(1);
        f.renderer.render(c.cmd, f.source, 0);
        f.timestamp(2);
        c.submit_wait();
        f.read_queries(false);
        // Once the real draw completes the decoder may overwrite its slot.
        memset(dst, 0x5a, stride);
    }
};

int nv12_test(Fixture &f, bool from_stdin)
{
    TestPool test(f);
    Fixture reference(f.c);
    Image planar(pixels * 3 / 2);
    unsigned predicted = 0;
    for (;;)
    {
        if (from_stdin)
        {
            const size_t count = fread(planar.data(), 1, planar.size(), stdin);
            if (!count && feof(stdin))
                break;
            if (count != planar.size())
                return 2;
        }
        else
        {
            if (f.number == 16)
                break;
            const auto y = scene(int(std::min(f.number, 10u)) * 12, 0);
            std::copy(y.begin(), y.end(), planar.begin());
            for (unsigned i = pixels; i < planar.size(); ++i)
                planar[i] = uint8_t((i * 17 + f.number * 3) ^ (i >> 12));
        }
        test.upload(f, planar);
        check_planes(f, planar);
        const auto control = reference.analyze(planar);
        const auto e = f.analyze_planes();
        assert(e.state == std::string_view(control.state) && e.accepted == control.accepted);
        assert(e.step.x == control.step.x && e.step.y == control.step.y);
        assert(f.draw(nullptr, false, true) == reference.draw(nullptr, false, true));
        if (e.accepted)
        {
            ++predicted;
            assert(f.draw(&e, false, true) == reference.draw(&control, false, true));
        }
    }
    if (f.number < TestPool::slots || (!from_stdin && !predicted))
        return 2;
    printf("NV12 matched %u real pictures, %u predictions and %llu YUV bytes\n", f.number,
           predicted, static_cast<unsigned long long>(f.number * planar.size()));
    return 0;
}
#endif

// Mean absolute error in display RGB against the original withheld picture.
// Never read this reference until the real draw and optional forecast finish.
uint64_t rgb_error(const Image &picture, const Image &truth)
{
    uint64_t sum = 0;
    for (size_t i = 0; i < picture.size(); i += 4)
        for (size_t c = 0; c < 3; ++c)
            sum += unsigned(std::abs(int(picture[i + c]) - int(truth[i + c])));
    return sum;
}

#if !TEST_PYROWAVE_CODEC
// Opposing constant pans with a static HUD, followed by a stop, a reversal
// and a cut. Use real estimator output, including the quantized vectors.
// The wide case exceeds the global search reach of seven history texels.
static int split_motion_test(Fixture &f, int speed)
{
    const auto split = [](int dx, unsigned seed = 17)
    {
        auto left = scene(dx, 0, seed);
        const auto right = scene(-dx, 0, seed + 1);
        for (unsigned y = 0; y < height; ++y)
            memcpy(left.data() + y * width + width / 2, right.data() + y * width + width / 2,
                   width / 2);
        left.resize(pixels * 3 / 2, 128);
        return left;
    };
    TestPool test(f);
    Fixture control(f.c);
    Fixture reference(f.c);
    Policy policy;
    unsigned local = 0;
    uint64_t loss = 0, base = 0, worst = 0, stable_pixels = 0, stable_error = 0;
    unsigned sudden = 0;
    for (int n = 0; n < 20; ++n)
    {
        const int dx = (n < 10 ? n : n < 13 ? 9 : 21 - n) * speed - (speed > 12 ? 4 * speed : 0);
        const auto pair = split(dx, n < 18 ? 17u : 707u);
        test.upload(f, pair);
        auto e = f.analyze_planes();
        auto other = control.analyze(pair);
        assert(e.regions.cells == other.regions.cells && e.regions.mask == other.regions.mask &&
               e.regions.fraction == other.regions.fraction);
        const bool draw = policy.accept(f.number, e, false, 4000, true);
        if (n < 2 || (n >= 10 && n < 14) || n >= 18)
            assert(!draw && !e.regions.active());
        if (!draw)
            continue;
        assert(policy.last.spatial_draw && !e.accepted && e.regions.active());
        const auto hold = f.draw(nullptr, false, true);
        const auto projection = f.draw(&e, true, true);
        assert(projection == control.draw(&other, true, true));
        // At n=9 we also score the case in which motion ends immediately
        // after the last real frame. No prior-only method can observe this.
        if (n == 9)
        {
            worst = rgb_error(projection, hold);
            ++sudden;
        }
        reference.upload(split(dx + (n < 10 ? speed / 2 : -speed / 2)), true);
        const auto target = reference.draw(nullptr, false, true);
        const auto held = rgb_error(hold, target);
        const auto shown = rgb_error(projection, target);
        assert(held && shown < held);
        loss += shown;
        base += held;
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width; ++x)
                if (hud(x, y))
                    for (unsigned channel = 0; channel < 3; ++channel)
                    {
                        const size_t i = (y * width + x) * 4 + channel;
                        stable_pixels++;
                        stable_error += unsigned(std::abs(int(projection[i]) - int(hold[i])));
                    }
        ++local;
    }
    printf("Test %d pixels, draws %u, mean error %.4f -> %.4f, HUD %.4f, unexpected stop draws %u, "
           "error %.4f\n",
           speed, local, double(base) / (pixels * 3 * std::max(1u, local)),
           double(loss) / (pixels * 3 * std::max(1u, local)),
           double(stable_error) / std::max<uint64_t>(1, stable_pixels), sudden,
           double(worst) / (pixels * 3));
    assert(local >= 6 && (speed > 12 ? loss < base : loss * 2 < base));
    printf("Split motion matched %u regional forecasts, stop, reversal and cut passed\n", local);
    return 0;
}
#endif

// Compare changes on both sides of a midpoint after the following REAL
// draw is available. The saved images never feed either controller. We
// discard the last pair because it has no right endpoint. Fixture only.
struct StepAudit
{
    Image a, x, target;
    std::ofstream csv;
    unsigned frame{};
    void open(const std::string &path)
    {
        csv.open(path + ".steps.csv");
        if (!csv)
            throw std::runtime_error("Cannot write step audit");
        csv << "frame,ab,ax,xb,at,tb,xt,stable_pixels,changed_stable_pixels,changed_pixels\n";
    }
    void add(unsigned n, Image &&real, Image &&projection, Image &&truth)
    {
        if (frame)
        {
            // A and B bracket the midpoint. X is what the viewer would see
            // in the spare refresh. T is the original withheld picture.
            const auto &b = real;
            const auto &shown = x.empty() ? a : x;
            uint64_t ab = 0, ax = 0, xb = 0, at = 0, tb = 0, xt = 0;
            uint64_t stable = 0, damaged = 0, changed = 0;
            for (size_t i = 0; i < a.size(); i += 4)
            {
                int variation = 0, moved = 0;
                for (unsigned k = 0; k < 3; ++k)
                {
                    const auto p = i + k;
                    const int u = a[p], v = b[p], w = shown[p], t = target[p];
                    ab += std::abs(u - v);
                    ax += std::abs(u - w);
                    xb += std::abs(w - v);
                    at += std::abs(u - t);
                    tb += std::abs(t - v);
                    xt += std::abs(w - t);
                    variation = std::max(variation, std::max({u, v, t}) - std::min({u, v, t}));
                    moved = std::max(moved, std::abs(u - w));
                }
                stable += variation <= 2;
                damaged += variation <= 2 && moved >= 16;
                changed += moved >= 16;
            }
            csv << frame << ',' << ab << ',' << ax << ',' << xb << ',' << at << ',' << tb << ','
                << xt << ',' << stable << ',' << damaged << ',' << changed << '\n';
        }
        frame = n;
        a = std::move(real);
        x = std::move(projection);
        target = std::move(truth);
    }
};

int decoded_score(Fixture &f, const char *path, bool audit)
{
    std::ofstream out(path);
    if (!out)
        return 2;
    out << "frame,motion,decision,projected,held_rgb_abs,shown_rgb_abs,source_us,real_us,"
           "history_us,search_us,extra_us,bytes,control,control_rgb_abs,regions,regional,fit_us\n";
    Fixture reference(f.c);
    StepAudit steps;
    if (audit)
        steps.open(path);
    Policy policy, control;
    Image planar(pixels * 3 / 2);
    f.profiling = true;
#if TEST_PYROWAVE_CODEC
    f.cap = 200000000 / 8 / 60;
#else
    TestPool test(f);
#endif
    while (const auto got = fread(planar.data(), 1, planar.size(), stdin))
    {
        if (got != planar.size())
            return 2;
#if TEST_PYROWAVE_CODEC
        f.upload(planar);
#else
        test.upload(f, planar);
#endif
        const auto estimate = f.analyze_planes();
        // Fixed 4 ms real flip in the fixture. Timing comes from the
        // simulated display. Desktop GPU costs are recorded independently.
        auto pan = estimate;
        pan.regions = {};
        const bool original = control.accept(f.number, pan, false, 4000, true);
        const bool allowed = policy.accept(f.number, estimate, false, 4000, true);
        const bool region = allowed && policy.last.spatial_draw;
        auto real = f.draw(nullptr, false, true);
        auto projected = allowed ? f.draw(&policy.last.motion, region, true) : Image{};
        const auto extra = allowed ? f.draw_us : 0;
        const bool same = original && allowed && !region &&
                          control.last.motion.step.x == policy.last.motion.step.x &&
                          control.last.motion.step.y == policy.last.motion.step.y;
        const auto prior = original && !same ? f.draw(&control.last.motion, false, true) : Image{};
        if (fread(planar.data(), 1, planar.size(), stdin) != planar.size())
            return 2;
        reference.upload(planar, true);
        auto truth = reference.draw(nullptr, false, true);
        const auto held = rgb_error(real, truth);
        const auto shown = allowed ? rgb_error(projected, truth) : held;
        const auto before = !original ? held : same ? shown : rgb_error(prior, truth);
        out << f.number << ',' << estimate.state << ',' << policy.last.decision << ',' << allowed
            << ',' << held << ',' << shown << ',' << f.decode_us << ',' << f.render_us << ','
            << estimate.history_us << ',' << estimate.search_us << ',' << extra << ','
            << f.frame_bytes << ',' << original << ',' << before << ',' << estimate.regions.cells
            << ',' << region << ',' << estimate.fit_us << '\n';
        if (audit)
            steps.add(f.number, std::move(real), std::move(projected), std::move(truth));
    }
    if (audit)
    {
        steps.csv.close();
        if (!steps.csv)
            return 2;
    }
    out.close();
    return out && feof(stdin) && f.number ? 0 : 2;
}
