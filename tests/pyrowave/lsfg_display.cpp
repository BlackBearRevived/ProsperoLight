// ps5-native-app-boilerplate / ProsperoLight - Offscreen Vulkan LSFG checks.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Reuse ProsperoLight's offscreen plane upload and presentation readback.
#define PL_OFFSCREEN_FIXTURE_ONLY
#include "pan_vulkan.cpp"
#include "pyrowave/lsfg/engine.hpp"
int main(int argc, char **argv)
{
    assert(argc == 2);
    selected = Mode::Lsfg;
    VulkanContext c;
    c.init(false, true);
    pl_lsfg::Vulkan::Engine engine(c.device, c.physical, argv[1], {width, height});
    Fixture f(c);
    PyroWaveRenderer history;
    history.conversion = f.renderer.conversion;
    history.initialize_history(c, f.source,
                               {engine.chain.Input(0).View(), engine.chain.Input(1).View()});
    engine.attach(f.renderer);
    // The first displayed midpoint after a reset may use only the new
    // sequence. Poison the three-slot history with two different old scenes.
    const auto reset_history = [&](int seed)
    {
        Image out;
        engine.reset();
        for (int i = 0; i < 7; ++i)
        {
            if (i == 4)
                engine.reset();
            f.upload(scene(12 * i, -2 * i, (i < 4 && seed) ? 317 : 17));
            c.begin();
            history.render(c.cmd, f.source, unsigned(engine.count % 2));
            const bool generated = engine.dispatch(c.cmd);
            c.submit_wait();
            if (i == 6)
            {
                assert(generated);
                engine.select(f.renderer, true);
                out = f.draw(nullptr, false, true);
                assert(!engine.use_real());
                f.renderer.show_midpoint = false;
            }
        }
        return out;
    };
    const auto first = reset_history(0);
    const auto second = reset_history(1);
    size_t mismatch = 0;
    for (size_t i = 0; i < first.size(); i++)
        mismatch += first[i] != second[i];
    fprintf(stderr, "changed bytes from stale history %zu of %zu\n", mismatch, first.size());
    assert(!mismatch);
    engine.reset();
    for (unsigned i = 0; i < 12; i++)
    {
        if (i == 6)
            engine.reset();
        int left = 600 + int(i < 6 ? i : 12 - i) * 12;
        Image luma(pixels, 16);
        for (int y = 0; y < int(height); ++y)
            std::fill_n(luma.begin() + y * width + left, 480, 235);
        f.upload(luma);
        c.begin();
        history.render(c.cmd, f.source, engine.count % 2);
        bool generated = engine.dispatch(c.cmd, i != 4);
        c.submit_wait();
        assert(generated == (i % 6 >= 2 && i != 4));
        auto position = [&](bool extra)
        {
            engine.select(f.renderer, extra);
            const auto out = f.draw();
            double sum = 0, n = 0;
            for (unsigned y = 300; y < 780; y++)
                for (unsigned x = 0; x < width; x++)
                    if (out[y * width + x] > 128)
                    {
                        sum += x;
                        n++;
                    }
            assert(n > 220000 && n < 240000);
            return sum / n - 239.5;
        };
        if (generated)
        {
            double x = position(true);
            assert(!engine.use_real());
            printf("mid %.2f ", x);
            assert(std::abs(x - left + (i < 6 ? 6 : -6)) < 2);
        }
        auto x = position(false);
        printf("real %.2f expected %d\n", x, left);
        assert(std::abs(x - left) < .1);
    }

    // Feedback and output are derived from the same command buffer. A
    // rejected interpolation must display B, then suppress exactly B-C.
    const auto check = [&](bool cut, auto input)
    {
        engine.reset();
        for (int i = 0; i <= 6; i += 2)
        {
            f.upload(input(i));
            c.begin();
            history.render(c.cmd, f.source, unsigned(engine.count % 2));
            const auto draw = engine.dispatch(c.cmd);
            engine.select(f.renderer, draw);
            const Image shown = f.finish_draw(nullptr, false, true);
            assert(draw == (i >= 4));
            const bool real = draw && engine.use_real();
            assert(real == (cut && i == 6));
            f.renderer.show_midpoint = false;
            if (real)
                assert(f.draw(nullptr, false, true) == shown);
        }
        for (int i = 0; i < 2; i++)
        {
            f.upload(input(6));
            c.begin();
            history.render(c.cmd, f.source, unsigned(engine.count % 2));
            const bool draw = engine.dispatch(c.cmd);
            assert(draw == (!cut || i));
            engine.select(f.renderer, draw);
            f.finish_draw(nullptr, false, true);
            if (draw)
                assert(!engine.use_real());
            f.renderer.show_midpoint = false;
        }
    };
    check(true, [](int i) { return Image(pixels, i == 6 ? 235 : 16); });
    check(true, [](int i) { return i == 6 ? Image(pixels, 16) : scene(0, 0); });
    check(true, [](int i) { return scene(6 * i, 0, i == 6 ? 711 : 17); });
    check(false, [](int i) { return Image(pixels, 16 + 36 * i); });
    check(false, [](int i) { return scene(32 * i, 0); });
    check(false, [](int i) { return scene(6 * (i < 4 ? i : 8 - i), 0); });
    for (int w : {1, 4, 16, 48})
        check(false,
              [=](int i)
              {
                  Image luma(pixels, 28);
                  for (int y = 40; y < 1040; ++y)
                      std::fill_n(luma.begin() + y * width + 400 + i * 14, w, 223);
                  return luma;
              });
    // Check the RGBA history parity, signed motion, partial bottom row
    // and a one-pixel screen-space gauge over a translating texture.
    const auto motion = [&](int dx, int dy)
    {
        engine.reset();
        const auto picture = [&](int t)
        {
            auto input = scene(t * dx, t * dy);
            for (unsigned x = 63; x < width - 63; ++x)
                input[305 * width + x] = 235;
            return input;
        };
        Image prior, mid;
        for (int t : {0, 2, 4})
        {
            f.upload(picture(t));
            c.begin();
            history.render(c.cmd, f.source, unsigned(engine.count % 2));
            const bool generated = engine.dispatch(c.cmd);
            assert(generated == (t == 4));
            engine.select(f.renderer, generated);
            auto image = f.finish_draw(nullptr, false, false);
            if (t == 2)
                prior = std::move(image);
            if (t == 4)
            {
                mid = std::move(image);
                assert(!engine.use_real());
                const auto tiles = engine.assisted_tiles();
                assert(tiles >= 0 && tiles <= 510);
                assert(dx || dy ? tiles > 350 : tiles == 0);
            }
            f.renderer.show_midpoint = false;
        }
        f.upload(picture(3));
        const auto truth = f.draw();
        uint64_t hold = 0, generated = 0;
        for (size_t i = 0; i < truth.size(); ++i)
        {
            hold += std::abs(int(prior[i]) - truth[i]);
            generated += std::abs(int(mid[i]) - truth[i]);
        }
        printf("Signed motion (%d, %d), absolute error %lu vs %lu\n", dx, dy,
               static_cast<unsigned long>(generated), static_cast<unsigned long>(hold));
        assert(dx || dy ? generated * 4 < hold : generated == 0 && !hold);
        for (unsigned x = 64; x < width - 64; ++x)
            assert(std::abs(int(mid[305 * width + x]) - truth[305 * width + x]) <= 6);
    };
    motion(5, -3);
    motion(-7, 7);
    motion(0, 0);
    // Compression noise can change an apparently stationary stroke. Put
    // the same high-contrast marks on a fixed plane and a moving plane.
    // A rule that indiscriminately holds both would fail the moving case.
    const auto marks = [&](int dx, int dy)
    {
        engine.reset();
        Image fixed(pixels), moving(pixels);
        const auto picture = [&](int t)
        {
            auto input = scene(t * dx, t * dy);
            for (int layer = 0; layer < 2; layer++)
                for (int q = 0; q < 7; q++)
                {
                    int stroke = 1 + q % 3;
                    int cx = 170 + q * 248 + (layer ? t * dx : 0);
                    int cy = 242 + (q * 29) % 83 + (layer ? 500 + t * dy : 0);
                    for (int v = -43; v < 43; v++)
                        for (int u = -43; u < 43; u++)
                        {
                            int s = std::min(std::abs(u), std::abs(v));
                            if (s >= stroke + 2)
                                continue;
                            int tone = s < stroke ? 217 : 32;
                            int noise = t == 3 ? 0 : (t == 2 ? -4 : 4);
                            auto idx = (cy + v) * width + cx + u;
                            input[idx] = uint8_t(tone + noise);
                            if (t == 3)
                                (layer ? moving : fixed)[idx] = 1;
                        }
                }
            return input;
        };
        Image prior, middle;
        for (int t : {0, 2, 4})
        {
            f.upload(picture(t));
            c.begin();
            history.render(c.cmd, f.source, unsigned(engine.count % 2));
            const bool generated = engine.dispatch(c.cmd);
            assert(generated == (t == 4));
            engine.select(f.renderer, generated);
            auto image = f.finish_draw(nullptr, false, false);
            if (t == 2)
                prior = std::move(image);
            if (t == 4)
            {
                middle = std::move(image);
                assert(!engine.use_real());
            }
            f.renderer.show_midpoint = false;
        }
        f.upload(picture(3));
        const auto truth = f.draw();
        for (auto mask : {&fixed, &moving})
        {
            uint64_t n = 0, absolute = 0, severe = 0, old = 0;
            for (size_t p = 0; p < truth.size(); p++)
                if ((*mask)[p])
                {
                    auto error = std::abs(int(middle[p]) - truth[p]);
                    n++;
                    absolute += error;
                    severe += error >= 64;
                    old += std::abs(int(prior[p]) - truth[p]);
                }
            printf("Marks %d %d %s %lu %lu %lu %lu\n", dx, dy, mask == &fixed ? "still" : "moving",
                   static_cast<unsigned long>(n), static_cast<unsigned long>(absolute),
                   static_cast<unsigned long>(severe), static_cast<unsigned long>(old));
            assert(n > 6000);
            if (mask == &fixed)
            {
                // Small codec changes must not turn into a displaced edge.
                assert(absolute < 16 * n && severe * 9 < n);
            }
            else
            {
                // Allow motion even when both endpoints have similar colors.
                assert(absolute * 4 < old && absolute < 8 * n && severe * 100 < n);
            }
        }
    };
    marks(4, 0);
    marks(0, -5);
    marks(-5, 3);
    marks(7, -7);

    // Toggle the local overlay around a *fixed* pair. History must never
    // include the client's own text. Disabling it restores the exact output.
    native_agc_metrics_t metrics{};
    metrics.stream_width = width;
    metrics.stream_height = height;
    metrics.output_refresh_x100 = 11988;
    for (bool extra : {true, false})
    {
        engine.select(f.renderer, extra);
        const auto before = f.draw(nullptr, false, true);
        f.renderer.update_hud(&metrics, true);
        assert(f.renderer.hud_visible());
        const auto with_hud = f.draw(nullptr, false, true);
        assert(before != with_hud);
        f.renderer.update_hud(nullptr, false);
        assert(!f.renderer.hud_visible() && before == f.draw(nullptr, false, true));
    }
    puts("Cuts, settling, rapid pans, thin objects and local overlay passed");

    // Compare planar YUV and a pitched NV12 pool with asymmetric chroma.
    // Each pool slot is overwritten as soon as the unpack completes.
    auto replay = [&](TestPool *pool)
    {
        engine.reset();
        std::vector<Image> displays;
        for (unsigned t = 0; t < 4; t++)
        {
            Image input = scene(6 * int(t), -4 * int(t));
            input.resize(pixels * 3 / 2);
            for (unsigned y = 0; y < height / 2; y++)
                for (unsigned x = 0; x < width / 2; x++)
                {
                    auto offset = y * (width / 2) + x;
                    input[pixels + offset] = uint8_t(85 + ((x + 128 - 3 * t) / 13) % 49);
                    input[pixels + pixels / 4 + offset] = uint8_t(125 + ((y + 2 * t) / 7) % 50);
                }
            f.number = t + 1;
            if (pool)
                pool->upload(f, input);
            else
                f.upload(input, true);
            c.begin();
            history.render(c.cmd, f.source, unsigned(engine.count % 2));
            const auto generated = engine.dispatch(c.cmd);
            assert(generated == (t >= 2));
            engine.select(f.renderer, generated);
            displays.emplace_back(f.finish_draw(nullptr, false, true));
            if (generated)
            {
                assert(!engine.use_real());
                f.renderer.show_midpoint = false;
                displays.emplace_back(f.draw(nullptr, false, true));
            }
        }
        return displays;
    };
    const auto planar = replay(nullptr);
    TestPool pool(f);
    const auto decoded = replay(&pool);
    assert(planar.size() == 6 && planar == decoded);
    puts("Planar and pitched NV12 match on four real pictures and two LSFG midpoints");
}
