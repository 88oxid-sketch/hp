#pragma once
#include "skin.hpp"

// Оцінка 7 точок за пропорціями голови. Поточний вигляд камери вважається "спереду"
inline bool autoPoints(const Mesh& m, const Cam& cam, V3 pts[7]) {
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (auto& t : m.pos3) for (auto& v : t) {
        V3 r = cam.rotate(v);
        for (int c = 0; c < 3; ++c) { lo[c] = std::min(lo[c], r[c]); hi[c] = std::max(hi[c], r[c]); }
    }
    const float H = hi[1] - lo[1], cx = (lo[0] + hi[0]) / 2;
    V3 nose{0, 0, -1e30f};
    for (auto& t : m.pos3) for (auto& v : t) {
        V3 r = cam.rotate(v);
        if (std::fabs(r[0] - cx) < .03f * H && r[1] > lo[1] + .4f * H && r[1] < lo[1] + .75f * H && r[2] > nose[2]) {
            nose = r; pts[2] = v;
        }
    }
    if (nose[2] < -1e29f) return false;
    float left = 1e30f, right = -1e30f; V3 earL{}, earR{};
    for (auto& t : m.pos3) for (auto& v : t) {
        V3 r = cam.rotate(v);
        if (std::fabs(r[1] - nose[1]) > .06f * H) continue;
        if (r[0] < left) { left = r[0]; earL = v; }
        if (r[0] > right) { right = r[0]; earR = v; }
    }
    if (right <= left) return false;
    const float u = (right - left) / 175;                     // одиниць моделі в 1 мм
    auto surface = [&](float x, float y) {                    // точка на передній поверхні
        float best = -1e30f; V3 out{};
        for (auto& t : m.pos3) {
            V3 a = cam.rotate(t[0]), b = cam.rotate(t[1]), c = cam.rotate(t[2]);
            float det = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
            if (std::fabs(det) < 1e-20f) continue;
            float s = ((x - a[0]) * (c[1] - a[1]) - (y - a[1]) * (c[0] - a[0])) / det;
            float q = ((y - a[1]) * (b[0] - a[0]) - (x - a[0]) * (b[1] - a[1])) / det;
            if (s < 0 || q < 0 || s + q > 1) continue;
            float z = a[2] + (b[2] - a[2]) * s + (c[2] - a[2]) * q;
            if (z > best) { best = z; for (int k = 0; k < 3; ++k) out[k] = t[0][k] + (t[1][k] - t[0][k]) * s + (t[2][k] - t[0][k]) * q; }
        }
        if (best < nose[2] - 60 * u) {                        // отвір ока: беремо типову глибину
            float z = nose[2] - 30 * u;
            float zz = -y * std::sin(cam.pitch) + z * std::cos(cam.pitch);
            float yy = y * std::cos(cam.pitch) + z * std::sin(cam.pitch);
            out = {x * std::cos(cam.yaw) - zz * std::sin(cam.yaw), yy, x * std::sin(cam.yaw) + zz * std::cos(cam.yaw)};
        }
        return out;
    };
    pts[0] = surface(nose[0] - 45 * u, nose[1] + 38 * u);
    pts[1] = surface(nose[0] + 45 * u, nose[1] + 38 * u);
    pts[3] = surface(nose[0], nose[1] - 33 * u);
    pts[4] = surface(nose[0], nose[1] - 68 * u);
    pts[5] = earL; pts[6] = earR;
    return true;
}

// Для кожної зони знаходить у текстурі найчіткіший квадрат без плям і волосся
inline Patches autoPatches(const Mesh& m, const Image& tex, const Face& face) {
    const int L = 1024, W = 48;
    std::vector<int8_t> zone((size_t)L * L, -1);
    std::vector<float> lum((size_t)L * L, 0);
    double mm[ZONES] = {}, cnt[ZONES] = {};
    for (size_t i = 0; i < m.tris.size(); ++i) {
        V2 a = m.tris[i][0] * L, b = m.tris[i][1] * L, c = m.tris[i][2] * L;
        float det = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::fabs(det) < 1e-6f) continue;
        V3 P[3];
        for (int k = 0; k < 3; ++k) P[k] = face.local(m.pos3[i][k]);
        V3 n = cross(sub(P[1], P[0]), sub(P[2], P[0]));
        float mmPx = std::sqrt(std::sqrt(dot3(n, n)) / std::fabs(det));
        for (int y = std::max(0, (int)std::min({a.y, b.y, c.y})); y <= std::min(L - 1, (int)std::max({a.y, b.y, c.y})); ++y)
            for (int x = std::max(0, (int)std::min({a.x, b.x, c.x})); x <= std::min(L - 1, (int)std::max({a.x, b.x, c.x})); ++x) {
                float px = x + .5f - a.x, py = y + .5f - a.y;
                float s = (px * (c.y - a.y) - py * (c.x - a.x)) / det, q = (py * (b.x - a.x) - px * (b.y - a.y)) / det;
                if (s < 0 || q < 0 || s + q > 1) continue;
                V3 p;
                for (int k = 0; k < 3; ++k) p[k] = P[0][k] + (P[1][k] - P[0][k]) * s + (P[2][k] - P[0][k]) * q;
                float col[3], w[ZONES];
                sample(tex, {x + .5f, y + .5f}, L, col);
                zoneWeights(face, p, redness(col), w);
                int best = (int)(std::max_element(w, w + ZONES) - w);
                size_t g = (size_t)y * L + x;
                lum[g] = (col[0] + col[1] + col[2]) / 3;
                if (w[best] > .55f) { zone[g] = (int8_t)best; mm[best] += mmPx; cnt[best]++; }
            }
    }
    float score[ZONES] = {}; int bx[ZONES], by[ZONES];
    for (int y = 0; y + W < L; y += 12)
        for (int x = 0; x + W < L; x += 12) {
            int z = zone[(size_t)(y + W / 2) * L + x + W / 2];
            if (z < 0) continue;
            int in = 0; double mean = 0, grad = 0, var = 0;
            for (int j = 0; j < W; ++j) for (int i = 0; i < W; ++i) {
                size_t g = (size_t)(y + j) * L + x + i;
                in += zone[g] == z; mean += lum[g];
                if (i) grad += std::fabs(lum[g] - lum[g - 1]);
            }
            if (in < .9 * W * W) continue;
            mean /= W * W;
            for (int j = 0; j < W; ++j) for (int i = 0; i < W; ++i) {
                double d = lum[(size_t)(y + j) * L + x + i] - mean; var += d * d;
            }
            float s = float((grad / (W * W)) / (1 + std::sqrt(var / (W * W)) / 6));
            if (s > score[z]) { score[z] = s; bx[z] = x; by[z] = y; }
        }
    auto set = std::make_shared<std::vector<Patch>>(ZONES);
    int any = -1;
    for (int z = 0; z < ZONES; ++z) {
        if (score[z] <= 0) continue;
        int w = std::max(8, W * tex.w / L), h = std::max(8, W * tex.h / L);
        std::vector<uint16_t> d((size_t)w * h);
        for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
            const uint8_t* p = &tex.px[((size_t)(by[z] * tex.h / L + j) * tex.w + bx[z] * tex.w / L + i) * 3];
            d[(size_t)j * w + i] = uint16_t((p[0] + p[1] + p[2]) * 85);
        }
        (*set)[z] = makePatch(d.data(), w, h);
        (*set)[z].mm = float(W * mm[z] / cnt[z]);
        if (any < 0 || z == CHEEK) any = z;
    }
    if (any < 0) return {};                                   // не знайшлося: синтетичний режим
    if ((*set)[SKIN].v.empty()) (*set)[SKIN] = (*set)[any];
    return set;
}
