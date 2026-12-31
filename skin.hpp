#pragma once
#include "highpass.hpp"
#include "analyze.hpp"
#include "patch.hpp"
#include <cstdio>

struct Skin {
    int male = 1;
    float age = 30, pores = .25f, furrows = .25f, albedo = 1, analysis = 0;
    Patches patches;                                    // мікрорельєф зі скану (по зонах)
    float tileMm = 20;                                  // реальний розмір шматка
    float foldPx = 140, foldGain = 2;               // складки з фото (px для 4K)
    float cell = 1.2f, width = 1.6f, plump = .2f;       // розмір клітин, ширина борозенок, об'єм
};
constexpr float RANGE = .3f;                            // мм: повний діапазон висоти ±RANGE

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
// Фіксована фільтрація albedo для рельєфу: не залежить від повзунків High-pass
inline Params detailParams(Params p) {
    float k = p.size / 4096.f;
    p.fineRadius = 6 * k; p.radius = 40 * k;
    p.fineGain = 1.1f; p.midGain = .9f; p.limit = 90; p.strength = 1; p.mono = true;
    return p;
}
inline float smooth(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
inline uint8_t u8(float v) { return (uint8_t)std::clamp(v + .5f, 0.f, 255.f); }
using V3 = std::array<float, 3>;
inline V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline float dot3(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V3 norm(V3 a) { float l = std::max(std::sqrt(dot3(a, a)), 1e-9f); return {a[0] / l, a[1] / l, a[2] / l}; }
inline V3 cross(V3 a, V3 b) { return {a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0]}; }

enum { SKIN, FOREHEAD, NOSE, CHEEK, LIPS, CHIN, EYELID, NECK, EAR, ZONES };
//                        комірка борозна пора радіус крок витяг. кут
struct Style { float cell, furrow, pore, radius, spacing, stretch, angle; };
inline const Style STYLE[ZONES] = {
    {.55f, .035f, .06f, .11f, .85f, 1.3f, 0},  {.6f, .035f, .075f, .12f, .8f, 1.8f, 0},
    {.45f, .012f, .13f, .17f, .75f, 1.f, 0},   {.55f, .03f, .09f, .13f, .9f, 1.6f, 45},
    {.7f, .045f, 0, .1f, 1.f, 3.5f, 90},        {.5f, .03f, .1f, .13f, .7f, 1.1f, 0},
    {.35f, .03f, .012f, .07f, .9f, 2.2f, 0},   {.9f, .055f, .03f, .1f, 1.2f, 2.4f, 0},   {.4f, .012f, .025f, .08f, .9f, 1.2f, 0}};

// Анатомічна система координат у мм. Точки: око зліва на екрані, око справа, ніс, рот, підборіддя
struct Face {
    V3 o, r, u, f, eyeA, eyeB, mouth, chin, earA, earB;
    float mm = 1, skinRed = .15f;
    V3 local(V3 p) const { V3 d = sub(p, o); return {dot3(d, r) * mm, dot3(d, u) * mm, dot3(d, f) * mm}; }
    void build(const V3 pt[7]) {
        o = pt[2];
        V3 e = sub(pt[1], pt[0]);
        float iod = std::max(std::sqrt(dot3(e, e)), 1e-9f);
        mm = 90 / iod;                  // між зовнішніми кутиками очей ≈ 90 мм
        r = norm(e);
        V3 mid{(pt[0][0] + pt[1][0]) / 2, (pt[0][1] + pt[1][1]) / 2, (pt[0][2] + pt[1][2]) / 2};
        V3 up = sub(mid, pt[4]);
        float k = dot3(up, r);
        u = norm({up[0] - r[0] * k, up[1] - r[1] * k, up[2] - r[2] * k});
        f = cross(r, u);
        eyeA = local(pt[0]); eyeB = local(pt[1]);
        eyeA[0] *= .7f; eyeB[0] *= .7f;                 // від кутика до центру ока mouth = local(pt[3]); chin = local(pt[4]);
        earA = local(pt[5]); earB = local(pt[6]);
    }
};

inline float redness(const float c[3]) { return (c[0] - c[1]) / (c[0] + c[1] + 1); }

// Вага кожної зони в точці p (мм). Губи уточнюються за кольором текстури
inline void zoneWeights(const Face& F, V3 p, float red, float w[ZONES]) {
    auto blob = [&](V3 c, float x, float y, float z) {
        float a = (p[0] - c[0]) / x, b = (p[1] - c[1]) / y, d = (p[2] - c[2]) / z;
        return smooth(1.3f, .7f, std::sqrt(a * a + b * b + d * d));
    };
    float ey = (F.eyeA[1] + F.eyeB[1]) / 2;
    for (int i = 0; i < ZONES; ++i) w[i] = 0;
    w[LIPS] = blob(F.mouth, 28, 13, 22) * std::clamp((red - F.skinRed) / .04f + .3f, 0.f, 1.f);
    w[NOSE] = blob({0, ey * .35f, -12}, 19, std::max(ey * .75f, 15.f), 24);
    w[EYELID] = std::max(blob(F.eyeA, 22, 15, 25), blob(F.eyeB, 22, 15, 25));
    w[FOREHEAD] = smooth(ey + 14, ey + 28, p[1]) * smooth(ey + 90, ey + 65, p[1]) * smooth(-95, -60, p[2]);
    w[CHIN] = blob({F.chin[0], F.chin[1] + 8, F.chin[2] - 5}, 30, 22, 30);
    w[NECK] = smooth(F.chin[1] - 4, F.chin[1] - 20, p[1]);
    w[CHEEK] = std::max(blob({-45, 2, -35}, 30, 38, 40), blob({45, 2, -35}, 30, 38, 40));
    w[EAR] = std::max(blob(F.earA, 20, 36, 26), blob(F.earB, 20, 36, 26));
    float sum = 0;
    for (int i = 0; i < ZONES; ++i) { if (i != LIPS && i != EAR) w[i] *= (1 - w[LIPS]) * (1 - w[EAR]); sum += w[i]; }
    if (sum < 1) w[SKIN] = 1 - sum;
    else for (int i = 0; i < ZONES; ++i) w[i] /= sum;
}

// Висота мікрорельєфу (мм) одного типу шкіри в точці p
// dir/coh: напрямок ліній з текстури та впевненість у ньому (0..1)
inline float micro(V3 p, int zone, const Skin& s, V3 dir, float coh) {
    const Style& z = STYLE[zone];
    float a = std::clamp((s.age - 20) / 60.f, -.2f, 1.f);
    float f1, f2, rnd = 0, warp[3];
    for (int i = 0; i < 3; ++i) {
        float q[3] = {p[0] / 1.7f, p[1] / 1.7f, p[2] / 1.7f};
        worley(q, 11 + i, f1, f2, rnd);
        warp[i] = p[i] + (f1 - .5f) * .35f;
    }
    // напрямок борозенок дзеркальний для лівої та правої половин
    float ang = z.angle * .0174533f;
    float tx = std::cos(ang), ty = std::sin(ang) * (p[0] < 0 ? 1.f : -1.f);
    if (zone == LIPS) { tx = 0; ty = 1; }
    auto lines = [&](V3 T, float stretch) {             // клітини, витягнуті вздовж T
        float along = (warp[0] * T[0] + warp[1] * T[1] + warp[2] * T[2]) * (1 / stretch - 1);
        float sum = 0;
        for (int o = 0; o < 2; ++o) {
            float k = z.cell * s.cell * (1 + .4f * a) * (o ? .45f : 1.f);
            float q[3] = {(warp[0] + T[0] * along) / k, (warp[1] + T[1] * along) / k, (warp[2] + T[2] * along) / k};
            worley(q, 1 + o, f1, f2, rnd);
            float edge = f2 - f1;                       // 0 на межі клітин
            float groove = 1 - smooth(0, .22f * s.width, edge);          // м'яка широка борозна
            float dome = std::sin(1.5708f * std::clamp(edge / .7f, 0.f, 1.f));  // випукла "подушечка"
            sum += (groove - .7f * s.plump * dome) * (o ? .3f : 1.3f);
        }
        return sum;
    };
    const float stretch = z.stretch * (1 + .3f * std::max(a, 0.f));
    float furrow = coh < .99f ? lines({tx, ty, 0}, stretch) * (1 - coh) : 0;
    if (coh > .01f) {
        // мішаємо кілька фіксованих напрямків: так візерунок не "закручується"
        static const V3 D[6] = {{1,0,0},{0,1,0},{0,0,1},{.707f,.707f,0},{.707f,-.707f,0},{0,.707f,.707f}};
        float wd[6], total = 0, sum = 0;
        for (int i = 0; i < 6; ++i) { wd[i] = std::pow(std::fabs(dot3(dir, D[i])), 12.f); total += wd[i]; }
        float used = 0;
        for (int i = 0; i < 6; ++i) {
            float k = wd[i] / std::max(total, 1e-9f);
            if (k > .1f) { sum += k * lines(D[i], std::max(stretch, 2.2f)); used += k; }
        }
        if (used > 0) furrow += coh * sum / used;
    }
    float m3[3] = {warp[0] / 3.2f, warp[1] / 3.2f, warp[2] / 3.2f};   // середні нерівності
    worley(m3, 23, f1, f2, rnd);
    float bumps = (.5f - f1) * .035f * s.plump;
    float q[3] = {warp[0] / z.spacing, warp[1] / z.spacing, warp[2] / z.spacing};
    worley(q, 7, f1, f2, rnd);
    float d = f1 * z.spacing / (z.radius * (s.male ? 1.15f : 1.f) * (1 + .3f * a) * (.6f + .8f * rnd));
    return bumps - furrow * z.furrow * (1 + a) * s.furrows
           - std::exp(-d * d * d * d) * z.pore * (s.male ? 1.25f : 1.f) * s.pores * (.2f + 1.2f * rnd);   // пори різні
}

// Камера: обертання, масштаб і зсув (ортографічна проєкція)
struct Cam {
    float yaw = 0, pitch = 0, zoom = 1, panX = 0, panY = 0;
    V3 rotate(V3 p) const {
        float x = p[0] * std::cos(yaw) + p[2] * std::sin(yaw);
        float z = -p[0] * std::sin(yaw) + p[2] * std::cos(yaw);
        return {x, p[1] * std::cos(pitch) - z * std::sin(pitch), p[1] * std::sin(pitch) + z * std::cos(pitch)};
    }
};

struct View {
    Image img; std::vector<V3> pos; std::vector<uint8_t> hit; std::vector<float> red;
    Cam cam; V3 center{}; float k = 1;
    V2 project(V3 p) const {                            // точка моделі -> піксель вигляду
        V3 q = cam.rotate(sub(p, center));
        return {img.w / 2 + q[0] * k * cam.zoom + cam.panX, img.h / 2 - q[1] * k * cam.zoom + cam.panY};
    }
};
inline View renderView(const Mesh& m, const Image& tex, const Cam& cam, const Face* zones) {
    const int N = 768;
    View v{{N, N, std::vector<uint8_t>((size_t)N * N * 3, 30)}, std::vector<V3>((size_t)N * N),
           std::vector<uint8_t>((size_t)N * N, 0), std::vector<float>((size_t)N * N, 0)};
    std::vector<float> depth((size_t)N * N, -1e30f);
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (auto& t : m.pos3) for (auto& p : t)
        for (int c = 0; c < 3; ++c) { lo[c] = std::min(lo[c], p[c]); hi[c] = std::max(hi[c], p[c]); }
    v.cam = cam;
    v.center = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
    v.k = (N - 20) / std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-9f});
    static const float COL[ZONES][3] = {{150,150,150},{230,190,60},{220,70,70},{70,180,90},
                                        {230,60,200},{60,130,230},{60,210,210},{150,100,220},{240,130,40}};
    for (size_t i = 0; i < m.tris.size(); ++i) {
        const auto& P = m.pos3[i];
        V3 R[3]; V2 s[3];
        for (int j = 0; j < 3; ++j) { R[j] = cam.rotate(sub(P[j], v.center)); s[j] = v.project(P[j]); }
        float det = (s[1].x - s[0].x) * (s[2].y - s[0].y) - (s[1].y - s[0].y) * (s[2].x - s[0].x);
        if (std::fabs(det) < 1e-9f) continue;
        float nz = norm(cross(sub(R[1], R[0]), sub(R[2], R[0])))[2];
        bool front = nz > 0;                            // виворіт темний і не клікається
        float light = front ? .35f + .65f * nz : .12f;
        for (int y = std::max(0, (int)std::min({s[0].y, s[1].y, s[2].y})); y <= std::min(N - 1, (int)std::max({s[0].y, s[1].y, s[2].y})); ++y)
            for (int x = std::max(0, (int)std::min({s[0].x, s[1].x, s[2].x})); x <= std::min(N - 1, (int)std::max({s[0].x, s[1].x, s[2].x})); ++x) {
                float px = x + .5f - s[0].x, py = y + .5f - s[0].y;
                float b = (px * (s[2].y - s[0].y) - py * (s[2].x - s[0].x)) / det;
                float c = (py * (s[1].x - s[0].x) - px * (s[1].y - s[0].y)) / det;
                if (b < -.001f || c < -.001f || b + c > 1.001f) continue;
                V3 p;
                for (int j = 0; j < 3; ++j) p[j] = P[0][j] + (P[1][j] - P[0][j]) * b + (P[2][j] - P[0][j]) * c;
                size_t g = (size_t)y * N + x;
                float z = R[0][2] + (R[1][2] - R[0][2]) * b + (R[2][2] - R[0][2]) * c;
                if (z <= depth[g]) continue;
                depth[g] = z; v.pos[g] = p; v.hit[g] = front;
                V2 t = m.tris[i][0] + (m.tris[i][1] - m.tris[i][0]) * b + (m.tris[i][2] - m.tris[i][0]) * c;
                float col[3];
                sample(tex, t, 1, col);
                v.red[g] = redness(col);
                if (zones) {
                    float w[ZONES], mix[3] = {0, 0, 0};
                    zoneWeights(*zones, zones->local(p), v.red[g], w);
                    for (int z = 0; z < ZONES; ++z) for (int j = 0; j < 3; ++j) mix[j] += w[z] * COL[z][j];
                    for (int j = 0; j < 3; ++j) col[j] = col[j] * .45f + mix[j] * .55f;
                }
                for (int j = 0; j < 3; ++j) v.img.px[g * 3 + j] = u8(col[j] * light);
            }
    }
    return v;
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

struct Maps { int size; std::vector<float> h; float mmPerPx; };

// detail — карта high-pass з albedo (моно), вона додає зморшки й плями конкретної людини
inline Maps skinMaps(const Mesh& m, const Image& detail, const Image& tex, const Face& face,
                     const Skin& s, int dilation, const Image& hair, float hairMm,
                     std::atomic<float>& progress) {
    const int S = detail.w;
    Maps out{S, std::vector<float>((size_t)S * S, 0), 0};
    std::vector<uint8_t> done((size_t)S * S, 0);
    const Analysis an = analyze(tex);
    double area3 = 0, areaPx = 0;
    for (size_t i = 0; i < m.tris.size(); ++i) {
        if (i % 256 == 0) progress = float(i) / m.tris.size();
        V2 a = m.tris[i][0] * (float)S, b = m.tris[i][1] * (float)S, c = m.tris[i][2] * (float)S;
        float det = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::fabs(det) < 1e-9f) continue;
        V3 P[3];
        for (int k = 0; k < 3; ++k) P[k] = face.local(m.pos3[i][k]);
        float u[3], v[3];
        for (int k = 0; k < 3; ++k) { u[k] = P[1][k] - P[0][k]; v[k] = P[2][k] - P[0][k]; }
        float cx = u[1] * v[2] - u[2] * v[1], cy = u[2] * v[0] - u[0] * v[2], cz = u[0] * v[1] - u[1] * v[0];
        area3 += std::sqrt(cx * cx + cy * cy + cz * cz); areaPx += std::fabs(det);
        V3 dx, dy;                                       // 3D-зсув на піксель UV
        for (int k = 0; k < 3; ++k) {
            dx[k] = (u[k] * (c.y - a.y) - v[k] * (b.y - a.y)) / det;
            dy[k] = (v[k] * (b.x - a.x) - u[k] * (c.x - a.x)) / det;
        }
        int x0 = std::max(0, (int)std::min({a.x, b.x, c.x})), x1 = std::min(S - 1, (int)std::max({a.x, b.x, c.x}));
        int y0 = std::max(0, (int)std::min({a.y, b.y, c.y})), y1 = std::min(S - 1, (int)std::max({a.y, b.y, c.y}));
        #pragma omp parallel for if ((y1 - y0) > 32)
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                float px = x + .5f - a.x, py = y + .5f - a.y;
                float s1 = (px * (c.y - a.y) - py * (c.x - a.x)) / det;
                float s2 = (py * (b.x - a.x) - px * (b.y - a.y)) / det;
                if (s1 < -.02f || s2 < -.02f || s1 + s2 > 1.02f) continue;
                V3 p;
                for (int k = 0; k < 3; ++k) p[k] = P[0][k] + (P[1][k] - P[0][k]) * s1 + (P[2][k] - P[0][k]) * s2;
                size_t g = (size_t)y * S + x;
                float col[3], w[ZONES], h = 0;
                sample(tex, {x + .5f, y + .5f}, S, col);
                zoneWeights(face, p, redness(col), w);
                const float uu = (x + .5f) / S, vv = (y + .5f) / S;
                float jxx = an.at(an.xx, uu, vv), jyy = an.at(an.yy, uu, vv), jxy = an.at(an.xy, uu, vv);
                float theta = .5f * std::atan2(2 * jxy, jxx - jyy) + 1.5708f;   // уздовж лінії
                float ox = std::cos(theta) / tex.w, oy = std::sin(theta) / tex.h;
                V3 dir = norm({dx[0] * ox + dy[0] * oy, dx[1] * ox + dy[1] * oy, dx[2] * ox + dy[2] * oy});
                float coh = std::sqrt((jxx - jyy) * (jxx - jyy) + 4 * jxy * jxy) / (jxx + jyy + 1e-6f);
                coh = smooth(.15f, .6f, coh) * std::clamp(s.analysis, 0.f, 1.f);
                float nrm[3] = {cx, cy, cz}, len3 = std::max(std::sqrt(cx * cx + cy * cy + cz * cz), 1e-12f);
                for (float& c3 : nrm) c3 /= len3;
                for (int z = 0; z < ZONES; ++z) {
                    if (w[z] <= .01f) continue;
                    const Patch* pt = nullptr;
                    if (s.patches) {
                        pt = &(*s.patches)[z];
                        if (pt->v.empty()) pt = &(*s.patches)[SKIN];
                    }
                    if (pt && !pt->v.empty()) h += w[z] * triplanar(*pt, p.data(), nrm, pt->mm > 0 ? pt->mm : s.tileMm) * .025f * s.furrows;
                    else h += w[z] * micro(p, z, s, dir, coh);
                }
                // фактура з фото підсилює рельєф, гладкі ділянки лишаються гладшими
                float tex_k = std::clamp(std::sqrt(an.at(an.detail, uu, vv)) / an.meanDetail, .6f, 1.5f);
                h *= 1 + (tex_k - 1) * s.analysis;
                h -= an.at(an.pore, uu, vv) * .025f * s.pores * s.analysis * (1 - w[LIPS]); // реальні пори
                float tone = (detail.px[g * 3] - 128) / 127.f;
                tone = .35f * std::tanh(tone / .35f);            // гасимо різкі крапки з фото
                h += tone * .28f * s.albedo;
                if (!hair.px.empty()) {                 // волоски випуклі; на губах не шукаємо
                    float m3[3];
                    sample(hair, {x + .5f, y + .5f}, S, m3);
                    float k = m3[0] / 255 * (1 - w[LIPS]);
                    h += (hairMm - h) * k;
                }
                out.h[g] = h;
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
                    out.h[g] = out.h[n];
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

// Середні складки з фото: окремий широкий шар зі своєю глибиною (пори сюди не потрапляють)
inline void addFolds(Maps& out, const Mesh& m, const Image& tex, Params p, const Skin& s,
                     std::atomic<float>& progress) {
    if (s.foldGain <= 0) return;
    float k = p.size / 4096.f;
    p.fineRadius = 10 * k; p.radius = std::max(s.foldPx, 20.f) * k;
    p.fineGain = 0; p.midGain = 1; p.limit = 60; p.strength = 1; p.mono = true;
    Image f = highPass(tex, m, p, progress);
    for (size_t i = 0; i < out.h.size(); ++i)
        out.h[i] += (f.px[i * 3] - 128) / 127.f * .45f * s.foldGain;
}
