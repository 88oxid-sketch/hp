#pragma once
#include "highpass.hpp"

// Аналіз albedo: напрямок ліній (structure tensor), видимі пори (Гессіан), локальна фактура
struct Analysis {
    int w = 0, h = 0;
    std::vector<float> xx, yy, xy, pore, detail;
    float meanDetail = 1;
    float at(const std::vector<float>& m, float u, float v) const {     // u,v у 0..1
        float x = std::clamp(u * w - .5f, 0.f, w - 1.001f), y = std::clamp(v * h - .5f, 0.f, h - 1.001f);
        int i = (int)x, j = (int)y; float fx = x - i, fy = y - j;
        const float* p = &m[(size_t)j * w + i];
        return (p[0] * (1 - fx) + p[1] * fx) * (1 - fy) + (p[w] * (1 - fx) + p[w + 1] * fx) * fy;
    }
};

inline Analysis analyze(const Image& src) {
    Analysis a;
    const float k = std::min(1.f, 4096.f / std::max(src.w, src.h));
    a.w = std::max(2, int(src.w * k)); a.h = std::max(2, int(src.h * k));
    const int w = a.w, h = a.h;
    const size_t N = (size_t)w * h;
    std::vector<float> L(N), t(N);
    #pragma omp parallel for
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = &src.px[((size_t)(y * src.h / h) * src.w + x * src.w / w) * 3];
            L[(size_t)y * w + x] = .2126f * p[0] + .7152f * p[1] + .0722f * p[2];
        }
    blur(L, t, w, h, 1);                                 // прибираємо шум
    a.xx.assign(N, 0); a.yy.assign(N, 0); a.xy.assign(N, 0); a.pore.assign(N, 0);
    double poreSum = 0;
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            size_t i = (size_t)y * w + x;
            float gx = (L[i + 1] - L[i - 1]) / 2, gy = (L[i + w] - L[i - w]) / 2;
            a.xx[i] = gx * gx; a.yy[i] = gy * gy; a.xy[i] = gx * gy;
            float hx = L[i + 1] - 2 * L[i] + L[i - 1], hy = L[i + w] - 2 * L[i] + L[i - w];
            float hxy = (L[i + w + 1] - L[i + w - 1] - L[i - w + 1] + L[i - w - 1]) / 4;
            float det = hx * hy - hxy * hxy;
            if (hx + hy > 0 && det > 0) { a.pore[i] = std::sqrt(det); poreSum += a.pore[i]; } // темна крапка
        }
    float thr = std::max(2.f, float(4 * poreSum / N));
    for (float& v : a.pore) v = std::clamp(v / thr - .5f, 0.f, 1.f);
    a.detail.resize(N);
    double sum = 0;
    for (size_t i = 0; i < N; ++i) { a.detail[i] = a.xx[i] + a.yy[i]; sum += std::sqrt(a.detail[i]); }
    a.meanDetail = std::max(.1f, float(sum / N));
    blur(a.xx, t, w, h, 8); blur(a.yy, t, w, h, 8); blur(a.xy, t, w, h, 8);
    blur(a.detail, t, w, h, 16);
    return a;
}
