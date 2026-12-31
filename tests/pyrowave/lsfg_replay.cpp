// ps5-native-app-boilerplate / ProsperoLight - Score LSFG against held-out 120 Hz frames.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#define PL_OFFSCREEN_FIXTURE_ONLY
#include "pan_vulkan.cpp"
#include "pyrowave/lsfg/engine.hpp"

namespace
{
// One observation per consecutive interval. T never enters the LSFG pipeline.
// A and B are real post-decode displays, X is a midpoint or A during warmup.
void score(std::ostream &out, const Image &a, const Image &b, const Image &x, const Image &t)
{
    uint64_t ab = 0, ax = 0, xb = 0, at = 0, tb = 0, xt = 0, blend = 0, stable = 0, damage = 0,
             large = 0, severe = 0, hold_severe = 0, squared = 0, hold_squared = 0;
    for (size_t i = 0; i < a.size(); i += 4)
    {
        int variation = 0, moved = 0, wrong = 0, held = 0;
        for (size_t k = 0; k < 3; k++)
        {
            const int u = a[i + k], v = b[i + k], w = x[i + k], truth = t[i + k];
            ab += std::abs(u - v);
            ax += std::abs(u - w);
            xb += std::abs(w - v);
            at += std::abs(u - truth);
            tb += std::abs(v - truth);
            xt += std::abs(w - truth);
            blend += std::abs((u + v + 1) / 2 - truth);
            squared += (w - truth) * (w - truth);
            hold_squared += (u - truth) * (u - truth);
            wrong = std::max(wrong, std::abs(w - truth));
            held = std::max(held, std::abs(u - truth));
            variation = std::max(variation, std::max({u, v, truth}) - std::min({u, v, truth}));
            moved = std::max(moved, std::abs(w - u));
        }
        stable += variation <= 2;
        damage += variation <= 2 && moved >= 16;
        large += variation <= 2 && moved >= 64;
        severe += wrong >= 64;
        hold_severe += held >= 64;
    }
    out << ab << ',' << ax << ',' << xb << ',' << at << ',' << tb << ',' << xt << ',' << blend
        << ',' << stable << ',' << damage << ',' << large << ',' << severe << ',' << hold_severe
        << ',' << squared << ',' << hold_squared;
}

int run(const char *dll, const char *path, unsigned scale)
{
    std::ofstream out(path);
    if (!out || scale < 25 || scale > 100)
        return 2;
    selected = Mode::Lsfg;
    VulkanContext c;
#if TEST_PYROWAVE_CODEC
    c.init(false);
#else
    c.init(false, true);
#endif
    pl_lsfg::Vulkan::Engine engine(c.device, c.physical, dll, {width, height}, scale / 100.f);
    std::fprintf(stderr, "LSFG flow %u%% resource bytes %llu\n", scale,
                 static_cast<unsigned long long>(engine.allocator.bytes));
    Fixture f(c), reference(c);
    PyroWaveRenderer history;
    history.conversion = f.renderer.conversion;
    history.initialize_history(c, f.source,
                               {engine.chain.Input(0).View(), engine.chain.Input(1).View()});
    engine.attach(f.renderer);
#if TEST_PYROWAVE_CODEC
    f.cap = 200000000 / 8 / 60;
#else
    TestPool pool(f);
#endif
    Image planar(pixels * 3 / 2), previous, truth;
    out << "frame,draw,bytes,ab,ax,xb,at,tb,xt,blend,stable,damage,large,severe,hold_severe,"
           "squared,hold_squared,cut,settling,tiles\n";
    while (const auto got = fread(planar.data(), 1, planar.size(), stdin))
    {
        if (got != planar.size())
            return 3;
        ++f.number;
#if TEST_PYROWAVE_CODEC
        f.upload(planar);
#else
        pool.upload(f, planar);
#endif
        c.begin();
        history.render(c.cmd, f.source, unsigned(engine.count % 2));
        const bool settling = engine.settling;
        const bool generated = engine.dispatch(c.cmd);
        engine.select(f.renderer, generated);
        Image midpoint = f.finish_draw(nullptr, false, true);
        const bool cut = generated && engine.use_real();
        f.renderer.show_midpoint = false;
        auto real = generated ? f.draw(nullptr, false, true) : std::move(midpoint);
        if (!previous.empty())
        {
            // When a cut uses the prepared real, it must equal the ordinary
            // draw byte for byte. No manufactured midpoint gets scored.
            if (cut && real != midpoint)
                throw std::runtime_error("LSFG cut differs from the real frame");
            const bool visible = generated && !cut;
            out << f.number - 1 << ',' << visible << ',' << f.frame_bytes << ',';
            score(out, previous, real, visible ? midpoint : previous, truth);
            // Inspect tile decisions only in this offline fixture, after the draw fence.
            unsigned tiles = 0;
            if (visible)
            {
                auto words = engine.choice.Mapped();
                for (size_t off = sizeof(uint32_t); off < words.size(); off += sizeof(uint32_t))
                {
                    uint32_t shift{};
                    std::memcpy(&shift, words.data() + off, sizeof(shift));
                    const auto code = shift & 1023u;
                    if (shift && (!(code & 31u) || code < 32 || code == 528 || !(shift >> 10) ||
                                  (shift >> 10) > 255))
                        throw std::runtime_error("Invalid LSFG tile");
                    tiles += shift != 0;
                }
            }
            if (visible && int(tiles) != engine.assisted_tiles())
                throw std::runtime_error("LSFG tile sample differs from readback");
            out << ',' << cut << ',' << settling << ',' << tiles << '\n';
            if (f.number % 30 == 0)
                out.flush();
        }
        previous = std::move(real);
        if (fread(planar.data(), 1, planar.size(), stdin) != planar.size())
            return 4;
        reference.upload(planar, true);
        truth = reference.draw(nullptr, false, true);
    }
    out.close();
    return out && feof(stdin) && f.number >= 3 ? 0 : 5;
}
} // namespace
int main(int argc, char **argv)
{
    if (argc != 4)
        return 1;
    try
    {
        return run(argv[1], argv[2], std::stoul(argv[3]));
    }
    catch (const std::exception &e)
    {
        fprintf(stderr, "LSFG replay failed: %s\n", e.what());
        return 6;
    }
}
