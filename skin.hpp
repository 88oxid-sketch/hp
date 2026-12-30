#pragma once
#include "highpass.hpp"
#include <cstdio>

struct Skin {
    int male = 1;
    float age = 30, sizeMm = 250;                       // найбільший габарит моделі
    float pores = 1, furrows = 1, albedo = 1;
};
constexpr float RANGE = .3f;                            // мм: повний діапазон висоти ±RANGE
struct Micro { float h, pore, furrow; };

inline uint32_t hsh(int x, int y, int z, int s) {
    uint32_t h = x * 374761393u + y * 668265263u + z * 2147483647u + s * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
// Клітинний (Worley) шум: дві найближчі відстані та випадкове число клітини
inline void worley(const float p[3], int seed, float& f1, float& f2, float& rnd) {
    int c[3] = {(int)std::floor(p[0]), (int)std::floor(p[1]), (int)std::floor(p[2])};
    f1 = f2 = 9;
    for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        uint32_t h = hsh(c[0] + x, c[1] + y, c[2] + z, seed);
        float dx = c[0] + x + (h & 255) / 255.f - p[0];
        float dy = c[1] + y + ((h >> 8) & 255) / 255.f - p[1];
        float dz = c[2] + z + ((h >> 16) & 255) / 255.f - p[2];
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d < f1) { f2 = f1; f1 = d; rnd = (h >> 24) / 255.f; }
        else f2 = std::min(f2, d);
    }
}
// p — точка на поверхні в мм. Стать і вік змінюють розмір, глибину й витягнутість
inline Micro micro(const float p[3], const Skin& s) {
    float a = std::clamp((s.age - 20) / 60.f, -.2f, 1.f);
    float cell = .55f * (1 + .5f * a), stretch = 1.15f + .9f * std::max(a, 0.f);
    float f1, f2, rnd = 0, warp[3];
    for (int i = 0; i < 3; ++i) {                       // органічне викривлення
        float q[3] = {p[0] / 1.7f, p[1] / 1.7f, p[2] / 1.7f};
        worley(q, 11 + i, f1, f2, rnd);
        warp[i] = p[i] + (f1 - .5f) * .35f;
    }
    float furrow = 0;
    for (int o = 0; o < 2; ++o) {                       // первинні та вторинні борозенки
        float k = cell * (o ? .45f : 1.f);
        float q[3] = {warp[0] / k, warp[1] * stretch / k, warp[2] / k};
        worley(q, 1 + o, f1, f2, rnd);
        float e = std::clamp(1 - (f2 - f1) / .22f, 0.f, 1.f);
        furrow += e * e * (o ? .4f : 1.f);
    }
    float spacing = .85f, radius = (s.male ? .14f : .10f) * (1 + .3f * a);
    float q[3] = {warp[0] / spacing, warp[1] / spacing, warp[2] / spacing};
    worley(q, 7, f1, f2, rnd);
    float d = f1 * spacing / (radius * (.6f + .8f * rnd));
    float pore = std::exp(-d * d * d * d);
    float h = -furrow * .035f * (1 + a) * s.furrows - pore * (s.male ? .085f : .055f) * s.pores;
    return {h, pore, std::min(furrow, 1.f)};
}

inline uint8_t u8(float v) { return (uint8_t)std::clamp(v + .5f, 0.f, 255.f); }

inline Image swatch(const Skin& s) {                    // зразок 10×10 мм з боковим світлом
    const int N = 512;
    std::vector<float> H((size_t)N * N);
    #pragma omp parallel for
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            float p[3] = {x * 10.f / N, -y * 10.f / N, 0};
            H[(size_t)y * N + x] = micro(p, s).h;
        }
    Image im{N, N, std::vector<uint8_t>((size_t)N * N * 3)};
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            size_t i = (size_t)y * N + x;
            float dx = (H[i] - H[x ? i - 1 : i]) * N / 10, dy = (H[i] - H[y ? i - N : i]) * N / 10;
            uint8_t v = u8(150 - 110 * (dx + dy));
            im.px[i * 3] = v; im.px[i * 3 + 1] = u8(v * .8f); im.px[i * 3 + 2] = u8(v * .7f);
        }
    return im;
}

// Нестиснений TIFF, 1 канал, 16 біт
inline bool writeTiff16(const std::filesystem::path& path, int w, int h, const std::vector<uint16_t>& px) {
    std::ofstream f(path, std::ios::binary);
    auto w16 = [&](uint16_t v) { f.write((char*)&v, 2); };
    auto w32 = [&](uint32_t v) { f.write((char*)&v, 4); };
    auto tag = [&](int id, int type, uint32_t v) { w16(id); w16(type); w32(1); w32(v); };
    f.write("II", 2); w16(42); w32(8);
    const uint32_t data = 8 + 2 + 9 * 12 + 4;
    w16(9);
    tag(256, 4, w); tag(257, 4, h); tag(258, 3, 16); tag(259, 3, 1); tag(262, 3, 1);
    tag(273, 4, data); tag(277, 3, 1); tag(278, 4, h); tag(279, 4, (uint32_t)(px.size() * 2));
    w32(0);
    f.write((const char*)px.data(), px.size() * 2);
    return (bool)f;
}

struct Maps { int size; std::vector<float> h; std::vector<uint8_t> pore, furrow; float mmPerPx; };

// detail — карта high-pass з albedo (моно), вона додає зморшки й плями конкретної людини
inline Maps skinMaps(const Mesh& m, const Image& detail, const Skin& s, int dilation,
                     std::atomic<float>& progress) {
    const int S = detail.w;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (auto& t : m.pos3) for (auto& v : t)
        for (int c = 0; c < 3; ++c) { lo[c] = std::min(lo[c], v[c]); hi[c] = std::max(hi[c], v[c]); }
    float mm = s.sizeMm / std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-9f});

    Maps out{S, std::vector<float>((size_t)S * S, 0), std::vector<uint8_t>((size_t)S * S, 0),
             std::vector<uint8_t>((size_t)S * S, 0), 0};
    std::vector<uint8_t> done((size_t)S * S, 0);
    double area3 = 0, areaPx = 0;
    for (size_t i = 0; i < m.tris.size(); ++i) {
        if (i % 256 == 0) progress = float(i) / m.tris.size();
        V2 a = m.tris[i][0] * (float)S, b = m.tris[i][1] * (float)S, c = m.tris[i][2] * (float)S;
        float det = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::fabs(det) < 1e-9f) continue;
        auto& P = m.pos3[i];
        float u[3], v[3];
        for (int k = 0; k < 3; ++k) { u[k] = (P[1][k] - P[0][k]) * mm; v[k] = (P[2][k] - P[0][k]) * mm; }
        float cx = u[1] * v[2] - u[2] * v[1], cy = u[2] * v[0] - u[0] * v[2], cz = u[0] * v[1] - u[1] * v[0];
        area3 += std::sqrt(cx * cx + cy * cy + cz * cz); areaPx += std::fabs(det);
        int x0 = std::max(0, (int)std::min({a.x, b.x, c.x})), x1 = std::min(S - 1, (int)std::max({a.x, b.x, c.x}));
        int y0 = std::max(0, (int)std::min({a.y, b.y, c.y})), y1 = std::min(S - 1, (int)std::max({a.y, b.y, c.y}));
        #pragma omp parallel for if ((y1 - y0) > 32)
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                float px = x + .5f - a.x, py = y + .5f - a.y;
                float s1 = (px * (c.y - a.y) - py * (c.x - a.x)) / det;
                float s2 = (py * (b.x - a.x) - px * (b.y - a.y)) / det;
                if (s1 < -.02f || s2 < -.02f || s1 + s2 > 1.02f) continue;
                float p[3];
                for (int k = 0; k < 3; ++k) p[k] = (P[0][k] + (P[1][k] - P[0][k]) * s1 + (P[2][k] - P[0][k]) * s2) * mm;
                Micro q = micro(p, s);
                size_t g = (size_t)y * S + x;
                float tone = (detail.px[g * 3] - 128) / 127.f;      // темне = заглиблення
                out.h[g] = q.h + tone * .12f * s.albedo;
                out.pore[g] = u8(q.pore * 255); out.furrow[g] = u8(q.furrow * 255);
                done[g] = 1;
            }
    }
    out.mmPerPx = areaPx > 0 ? (float)std::sqrt(area3 / areaPx) : 1;

    // Dilation: розширюємо острови на dilation пікселів
    std::vector<size_t> front, next;
    const long long nb[4] = {1, -1, S, -(long long)S};
    auto push = [&](size_t g, std::vector<size_t>& list) {
        for (long long o : nb) {
            long long n = (long long)g + o;
            if (n >= 0 && n < (long long)done.size() && !done[n]) { done[n] = 2; list.push_back(n); }
        }
    };
    for (size_t g = 0; g < done.size(); ++g) if (done[g] == 1) push(g, front);
    for (int it = 0; it < dilation && !front.empty(); ++it) {
        for (size_t g : front)
            for (long long o : nb) {
                long long n = (long long)g + o;
                if (n >= 0 && n < (long long)done.size() && done[n] == 1) {
                    out.h[g] = out.h[n]; out.pore[g] = out.pore[n]; out.furrow[g] = out.furrow[n];
                    break;
                }
            }
        for (size_t g : front) done[g] = 1;
        next.clear();
        for (size_t g : front) push(g, next);
        front.swap(next);
    }
    return out;
}
