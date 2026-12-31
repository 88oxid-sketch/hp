#pragma once
#include "highpass.hpp"
#include <memory>

// Квадратний шматок displacement зі справжнього скану
struct Patch { int n = 0, m = 0; std::vector<float> v; float mm = 0; };
using Patches = std::shared_ptr<const std::vector<Patch>>;

inline Patch makePatch(const uint16_t* d, int w, int h) {
    Patch p{w, h, std::vector<float>(d, d + (size_t)w * h)};
    std::vector<float> low = p.v, t = p.v;
    blur(low, t, w, h, std::max(2, std::min(w, h) / 24));   // прибираємо форму, лишаємо мікрорельєф
    double sq = 0;
    for (size_t i = 0; i < p.v.size(); ++i) { p.v[i] -= low[i]; sq += (double)p.v[i] * p.v[i]; }
    float k = 1 / std::max((float)std::sqrt(sq / p.v.size()), 1e-3f);
    for (float& x : p.v) x *= k;
    return p;
}

inline float fetch(const Patch& p, float u, float v) {      // дзеркальне повторення
    auto wrap = [](float x) { x = std::fabs(std::fmod(x, 2.f)); return x > 1 ? 2 - x : x; };
    float x = wrap(u) * (p.n - 1), y = wrap(v) * (p.m - 1);
    int i = std::min((int)x, p.n - 2), j = std::min((int)y, p.m - 2);
    float fx = x - i, fy = y - j;
    const float* q = &p.v[(size_t)j * p.n + i];
    return (q[0] * (1 - fx) + q[1] * fx) * (1 - fy) + (q[p.n] * (1 - fx) + q[p.n + 1] * fx) * fy;
}

// Випадкові зсуви з плавним змішуванням: повторів не видно, контраст зберігається
inline float stochastic(const Patch& p, float u, float v) {
    float gx = u * 2, gy = v * 2, sum = 0, norm = 0;
    int i = (int)std::floor(gx), j = (int)std::floor(gy);
    float fx = gx - i, fy = gy - j;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    for (int b = 0; b < 2; ++b)
        for (int a = 0; a < 2; ++a) {
            float w = (a ? fx : 1 - fx) * (b ? fy : 1 - fy);
            uint32_t h = (uint32_t)(i + a) * 374761393u + (uint32_t)(j + b) * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            sum += w * fetch(p, u + (h & 1023) / 512.f, v + ((h >> 10) & 1023) / 512.f);
            norm += w * w;
        }
    return sum / std::sqrt(std::max(norm, 1e-6f));
}

// Триплanарна проєкція в 3D: без швів і незалежно від UV
inline float triplanar(const Patch& p, const float q[3], const float n[3], float tileMm) {
    float w[3], total = 0, sum = 0, sq = 0;
    for (int k = 0; k < 3; ++k) { w[k] = n[k] * n[k] * n[k] * n[k]; total += w[k]; }
    for (int k = 0; k < 3; ++k) {
        float a = w[k] / std::max(total, 1e-20f);
        if (a < .02f) continue;
        int i = k == 0 ? 2 : 0, j = k == 1 ? 2 : 1;
        sum += a * stochastic(p, q[i] / tileMm, -q[j] / tileMm);
        sq += a * a;
    }
    return sum / std::sqrt(std::max(sq, 1e-6f));
}
