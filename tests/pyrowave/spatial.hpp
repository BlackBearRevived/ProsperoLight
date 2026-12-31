// ProsperoLight - causal spatial projection reference for offline evaluation.
// ps5-native-app-boilerplate
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace spatial
{
using Image = std::vector<uint8_t>;
constexpr int W = 1920, H = 1080, D = 4, w = W / D, h = H / D, S = 12, N = w / S, M = h / S;
struct Vector
{
    float x{}, y{}, confidence{};
};
using Field = std::array<Vector, N * M>;
struct Stats
{
    unsigned valid{}, occluded{}, pinned{}, changed{};
};
inline float delta(Vector a, Vector b)
{
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}
inline Image reduce(const Image &image)
{
    Image small(w * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            int sum = 0;
            for (int j = 0; j < D; ++j)
                for (int i = 0; i < D; ++i)
                    sum += image[(D * y + j) * W + D * x + i];
            small[y * w + x] = (sum + 8) / 16;
        }
    return small;
}
// Backward patch search in quarter resolution. Ignore a runner-up
// immediately beside the winner when measuring match uniqueness.
template <class Batch = std::nullptr_t>
inline Field search(const Image &now, const Image &old, Batch batch = nullptr)
{
    Field out{};
    constexpr int R = 10, L = 2 * R + 1;
#ifdef PYROWAVE_CPU_WORKER
#pragma omp parallel for schedule(static)
#endif
    for (int y = 1; y < M - 1; ++y)
        for (int x = 1; x < N - 1; ++x)
        {
            const int base = (y * S + 2) * w + x * S + 2;
            const auto cost = [&](int offset)
            {
                int sum = 0;
                for (int j = 0; j < 8; ++j)
                {
                    const auto *p = now.data() + base + j * w;
                    const auto *q = old.data() + base + j * w + offset;
                    for (int i = 0; i < 8; ++i)
                        sum += std::abs(int(p[i]) - int(q[i]));
                }
                return sum;
            };
            int stationary = cost(0);
            if (stationary < 192)
                continue;
            int best = stationary, bx = 0, by = 0;
            int costs[L * L];
            if constexpr (!std::is_same_v<Batch, std::nullptr_t>)
                batch(now.data() + base, old.data() + base, costs);
            for (int j = -R; j <= R; ++j)
                for (int i = -R; i <= R; ++i)
                {
                    auto &c = costs[(j + R) * L + i + R];
                    if constexpr (std::is_same_v<Batch, std::nullptr_t>)
                        c = cost(j * w + i);
                    if (c < best)
                    {
                        best = c;
                        bx = i;
                        by = j;
                    }
                }
            if (std::abs(bx) == R || std::abs(by) == R || best > 16 * 64 ||
                best * 5 >= stationary * 4)
                continue;
            int second = stationary;
            for (int j = -R; j <= R; ++j)
                for (int i = -R; i <= R; ++i)
                    if (std::abs(i - bx) > 1 || std::abs(j - by) > 1)
                        second = std::min(second, costs[(j + R) * L + i + R]);
            const auto refine = [&](int stride)
            {
                const int idx = (by + R) * L + bx + R;
                const int left = costs[idx - stride], right = costs[idx + stride];
                return std::clamp(0.5f * (left - right) / std::max(1, left + right - 2 * best),
                                  -0.5f, 0.5f);
            };
            float quality = std::clamp((second - best) / float(second + 32) * 2, 0.f, 1.f);
            if (quality > 0.22f)
                out[y * N + x] = {-bx - refine(1), -by - refine(L), quality};
        }
    return out;
}
inline Vector nearest(const Field &f, float x, float y)
{
    if (x < 0 || y < 0 || x >= N * S || y >= M * S)
        return {};
    return f[int(y / S) * N + int(x / S)];
}
// Reject motion not supported at the corresponding earlier location.
// The second comparison uses only the previous real pair, never the output.
inline Field check(const Field &current, const Field &reverse, const Field &past, Stats &stats)
{
    Field out{};
    for (int y = 1; y < M - 1; ++y)
        for (int x = 1; x < N - 1; ++x)
        {
            const auto v = current[y * N + x];
            if (!v.confidence)
                continue;
            const float px = x * S + S / 2 - v.x, py = y * S + S / 2 - v.y;
            const auto back = nearest(reverse, px, py);
            const auto prev = nearest(past, px, py);
            if (!back.confidence || delta(v, {-back.x, -back.y}) > 1.44f)
            {
                ++stats.occluded;
                continue;
            }
            if (!prev.confidence || delta(v, prev) > 1.44f || v.x * prev.x + v.y * prev.y <= 0)
                continue;
            int support = 0;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i)
                {
                    const auto a = current[(y + j) * N + x + i];
                    support += a.confidence && delta(v, a) < 1.44f;
                }
            if (support < 3)
                continue;
            auto &a = out[y * N + x];
            a = v;
            a.confidence *= std::min(1.f, support / 5.f) * std::min(1.f, back.confidence * 2);
            ++stats.valid;
        }
    return out;
}

// Pin stationary detail, including text and reticles. Dilate at both
// endpoints to avoid leaving a copy of the HUD in the displaced image.
inline Image pins(const Image &now, const Image &prev)
{
    Image mask(W * H);
    for (int y = 2; y < H - 2; y++)
        for (int x = 2; x < W - 2; x++)
        {
            int i = y * W + x;
            if (std::abs(now[i] - prev[i]) > 4)
                continue;
            for (int d : {-1, 1, -W, W})
            {
                if (std::abs(now[i] - now[i + d]) > 18 && std::abs(now[i + d] - prev[i + d]) <= 4)
                {
                    for (int j = -2; j <= 2; ++j)
                        std::fill_n(mask.data() + i + j * W - 2, 5, 1);
                    break;
                }
            }
        }
    return mask;
}
inline void project_rows(const Field &field, const Image &now, const Image &prev, Image &out,
                         Stats &stats, const Image &mask, int stripe, int stripes)
{
    // Test each small patch against the preceding real image. Leave
    // unmatched areas, field boundaries and uncovered borders unchanged.
    for (int y = 64 + stripe * 8; y < H - 64; y += 8 * stripes)
        for (int x = 64; x < W - 64; x += 8)
        {
            const float u = (x + 4.f) / D, v = (y + 4.f) / D;
            auto m = nearest(field, u, v);
            if (!m.confidence)
                continue;
            const auto src = nearest(field, u - 0.5f * m.x, v - 0.5f * m.y);
            if (!src.confidence || delta(src, m) > 1.0f)
            {
                ++stats.occluded;
                continue;
            }
            const int mx = int(std::round(m.x * D)), my = int(std::round(m.y * D));
            const int move = mx + my * W;
            const int step = int(std::round(m.x * D * 0.5f)) + W * int(std::round(m.y * D * 0.5f));
            int same = 0, aligned = 0;
            for (int j = 0; j < 8; j += 2)
                for (int i = 0; i < 8; i += 2)
                {
                    const int k = x + i + (y + j) * W - step;
                    same += std::abs(now[k] - prev[k]);
                    aligned += std::abs(now[k] - prev[k - move]);
                }
            if (same < 48 || aligned >= same * 0.88f || aligned > 16 * 24)
            {
                ++stats.occluded;
                continue;
            }
            const float weight = std::min(m.confidence, src.confidence) *
                                 std::min(1.f, 1.5f * (1.f - float(aligned) / same));
            const int alpha = int(256 * weight);
            for (int j = 0; j < 8; ++j)
                for (int i = 0; i < 8; ++i)
                {
                    int k = x + i + (y + j) * W;
                    if (mask[k] || mask[k - step])
                    {
                        ++stats.pinned;
                        continue;
                    }
                    out[k] = uint8_t(((256 - alpha) * now[k] + alpha * now[k - step] + 128) / 256);
                    stats.changed += out[k] != now[k];
                }
        }
}
inline bool project(const Field &field, const Image &now, const Image &prev, Image &out,
                    Stats &stats)
{
    out = now;
    project_rows(field, now, prev, out, stats, pins(now, prev), 0, 1);
    return stats.changed >= W * H / 100;
}
class Reference
{
    Image last, small;
    Field past{};

  public:
    Stats stats{};
    Image prediction;
    bool push(const Image &real, bool eligible)
    {
        stats = {};
        auto current = reduce(real);
        bool ready = false;
        if (!last.empty())
        {
            const auto motion = search(current, small);
            if (eligible)
            {
                const auto reverse = search(small, current);
                const auto field = check(motion, reverse, past, stats);
                if (stats.valid >= 12)
                    ready = project(field, real, last, prediction, stats);
            }
            past = motion;
        }
        small = std::move(current);
        last = real;
        return ready;
    }
};
} // namespace spatial
