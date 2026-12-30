#pragma once
#include "highpass.hpp"

struct Hair {
    bool on = true, light = false;          // light: сиві та світлі волоски
    int width = 3;                          // товщина волоска, px текстури
    float sens = 18, minLen = 14, height = 1;
};

// Маска волосків: black-hat (морфологія) + відбір тонких видовжених компонент
inline Image hairMask(const Image& src, const Hair& p) {
    const int w = src.w, h = src.h;
    const size_t N = (size_t)w * h;
    std::vector<uint8_t> L(N), a(N), t(N);
    for (size_t i = 0; i < N; ++i) {
        int v = (src.px[i * 3] * 54 + src.px[i * 3 + 1] * 183 + src.px[i * 3 + 2] * 19) >> 8;
        L[i] = (uint8_t)(p.light ? 255 - v : v);
    }
    auto filter = [&](const std::vector<uint8_t>& in, std::vector<uint8_t>& out, bool horiz, bool mx) {
        #pragma omp parallel for
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                int v = mx ? 0 : 255;
                for (int d = -p.width; d <= p.width; ++d) {
                    int X = horiz ? std::clamp(x + d, 0, w - 1) : x, Y = horiz ? y : std::clamp(y + d, 0, h - 1);
                    int s = in[(size_t)Y * w + X];
                    v = mx ? std::max(v, s) : std::min(v, s);
                }
                out[(size_t)y * w + x] = (uint8_t)v;
            }
    };
    filter(L, t, true, true);  filter(t, a, false, true);     // closing прибирає тонкі темні лінії
    filter(a, t, true, false); filter(t, a, false, false);
    for (size_t i = 0; i < N; ++i) a[i] = (uint8_t)std::max(0, a[i] - L[i]);

    Image mask{w, h, std::vector<uint8_t>(N * 3, 0)};
    std::vector<uint8_t> seen(N, 0);
    std::vector<size_t> comp;
    for (size_t start = 0; start < N; ++start) {
        if (seen[start] || a[start] < p.sens) continue;
        comp.assign(1, start); seen[start] = 1;
        double sx = 0, sy = 0, xx = 0, yy = 0, xy = 0, contrast = 0;
        for (size_t k = 0; k < comp.size(); ++k) {
            int x = int(comp[k] % w), y = int(comp[k] / w);
            sx += x; sy += y; xx += (double)x * x; yy += (double)y * y; xy += (double)x * y;
            contrast += a[comp[k]];
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int X = x + dx, Y = y + dy;
                    if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                    size_t n = (size_t)Y * w + X;
                    if (!seen[n] && a[n] >= p.sens) { seen[n] = 1; comp.push_back(n); }
                }
        }
        double n = (double)comp.size();
        double cx = xx / n - (sx / n) * (sx / n), cy = yy / n - (sy / n) * (sy / n), c = xy / n - (sx / n) * (sy / n);
        double root = std::sqrt((cx - cy) * (cx - cy) + 4 * c * c);
        double l1 = (cx + cy + root) / 2, l2 = std::max((cx + cy - root) / 2, .08);
        double length = std::sqrt(12 * l1);
        bool single = length >= p.minLen && l1 / l2 > 7 && n / std::max(length, 1.0) <= 2 * p.width + 1;
        bool dense = contrast / n > 2 * p.sens && n > 4 * p.minLen;      // брови, пучки
        if (single || dense)
            for (size_t i : comp) mask.px[i * 3] = mask.px[i * 3 + 1] = mask.px[i * 3 + 2] = 255;
    }
    return mask;
}
