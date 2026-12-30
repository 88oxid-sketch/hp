#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

struct V2 {
    float x = 0, y = 0;
    V2 operator+(V2 o) const { return {x + o.x, y + o.y}; }
    V2 operator-(V2 o) const { return {x - o.x, y - o.y}; }
    V2 operator*(float s) const { return {x * s, y * s}; }
};
inline float dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
inline float len(V2 a) { return std::sqrt(dot(a, a)); }

struct Image { int w = 0, h = 0; std::vector<uint8_t> px; };   // RGB
struct Edge  { V2 a, b, in; int island = 0, mate = -1; };      // UV-шов
struct Mesh {
    std::vector<std::array<V2, 3>> tris;   // UV, v перевернуто (0 = верх)
    std::vector<int> island;               // номер острова (з 1)
    std::vector<std::array<std::array<float, 3>, 3>> pos3;
    std::vector<Edge> edges;
    std::vector<std::vector<int>> islandTris, islandEdges;
    int seams = 0;
};

inline Mesh loadObj(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path));
    if (!f) throw std::runtime_error("Не вдалося відкрити OBJ");
    std::vector<std::array<float, 3>> P;
    std::vector<V2> T;
    std::vector<std::array<std::pair<int, int>, 3>> F;
    std::string line, tag, tok;
    while (std::getline(f, line)) {
        std::istringstream s(line);
        tag.clear(); s >> tag;
        if (tag == "v") { std::array<float, 3> p{}; s >> p[0] >> p[1] >> p[2]; P.push_back(p); }
        else if (tag == "vt") { V2 t; s >> t.x >> t.y; T.push_back({t.x, 1 - t.y}); }
        else if (tag == "f") {
            std::vector<std::pair<int, int>> c;
            while (s >> tok) {
                size_t sl = tok.find('/');
                if (sl == std::string::npos || tok[sl + 1] == '/')
                    throw std::runtime_error("У моделі є грані без UV");
                int v = std::stoi(tok), t = std::stoi(tok.substr(sl + 1));
                v = v < 0 ? (int)P.size() + v : v - 1;
                t = t < 0 ? (int)T.size() + t : t - 1;
                if (v < 0 || t < 0 || v >= (int)P.size() || t >= (int)T.size())
                    throw std::runtime_error("Пошкоджені індекси в OBJ");
                c.push_back({v, t});
            }
            for (size_t i = 2; i < c.size(); ++i) F.push_back({c[0], c[i - 1], c[i]});
        }
    }
    if (F.empty()) throw std::runtime_error("У OBJ немає граней з UV");

    using K = std::array<long long, 3>;
    auto q = [](float v) { return std::llround((double)v * 1e5); };
    auto uvKey = [&](V2 t) { return K{q(t.x), q(t.y), 0}; };

    // ребро в UV -> (грань, локальне ребро)
    std::map<std::pair<K, K>, std::vector<std::pair<int, int>>> uv;
    for (int i = 0; i < (int)F.size(); ++i)
        for (int e = 0; e < 3; ++e) {
            K a = uvKey(T[F[i][e].second]), b = uvKey(T[F[i][(e + 1) % 3].second]);
            if (b < a) std::swap(a, b);
            uv[{a, b}].push_back({i, e});
        }

    std::vector<int> par(F.size());
    std::iota(par.begin(), par.end(), 0);
    auto root = [&](int x) { while (par[x] != x) x = par[x] = par[par[x]]; return x; };
    for (auto& kv : uv)
        for (auto& r : kv.second) par[root(r.first)] = root(kv.second[0].first);

    Mesh m;
    std::vector<int> id(F.size(), 0);
    for (int i = 0; i < (int)F.size(); ++i) {
        int r = root(i);
        if (!id[r]) { id[r] = (int)m.islandTris.size() + 1; m.islandTris.emplace_back(); }
        m.island.push_back(id[r]);
        m.islandTris[id[r] - 1].push_back(i);
        m.pos3.push_back({P[F[i][0].first], P[F[i][1].first], P[F[i][2].first]});
        m.tris.push_back({T[F[i][0].second], T[F[i][1].second], T[F[i][2].second]});
    }
    m.islandEdges.resize(m.islandTris.size());

    std::map<std::pair<K, K>, std::vector<int>> geo;   // ребро в 3D -> межові ребра UV
    for (auto& kv : uv) {
        // межове ребро: усі сусідні трикутники лежать по один бік
        int pos = 0, neg = 0;
        for (auto& r : kv.second) {
            V2 a = m.tris[r.first][r.second], b = m.tris[r.first][(r.second + 1) % 3];
            V2 c = m.tris[r.first][(r.second + 2) % 3], d = b - a;
            if (kv.first.first != uvKey(a)) { a = b; d = d * -1; }
            (d.x * (c.y - a.y) - d.y * (c.x - a.x) > 0 ? pos : neg)++;
        }
        if (pos && neg) continue;
        auto [fi, e] = kv.second[0];
        int i0 = e, i1 = (e + 1) % 3;
        auto pk = [&](int k) { auto& p = P[F[fi][k].first]; return K{q(p[0]), q(p[1]), q(p[2])}; };
        K p0 = pk(i0), p1 = pk(i1);
        if (p1 < p0) { std::swap(p0, p1); std::swap(i0, i1); }   // a↔a, b↔b у пари
        Edge ed;
        ed.a = m.tris[fi][i0]; ed.b = m.tris[fi][i1]; ed.island = m.island[fi];
        V2 d = ed.b - ed.a, c = m.tris[fi][(e + 2) % 3] - ed.a;
        V2 n{-d.y, d.x};
        ed.in = dot(n, c) < 0 ? n * -1 : n;
        geo[{p0, p1}].push_back((int)m.edges.size());
        m.islandEdges[ed.island - 1].push_back((int)m.edges.size());
        m.edges.push_back(ed);
    }
    for (auto& kv : geo)
        if (kv.second.size() == 2) {
            m.edges[kv.second[0]].mate = kv.second[1];
            m.edges[kv.second[1]].mate = kv.second[0];
            ++m.seams;
        }
    return m;
}

struct Params {
    int size = 8192;
    float radius = 64;      // середні деталі, пікселі вихідної карти
    float fineRadius = 8;   // дрібні деталі (пори)
    float fineGain = 1.2f, midGain = .6f;
    float limit = 32;       // мʼяка межа для різких плям (родимки, брови)
    int dilation = 16;
    float strength = 1;
    bool mono = true;
};

inline void sample(const Image& s, V2 p, int size, float out[3]) {
    float x = std::clamp(p.x / size * s.w - .5f, 0.f, s.w - 1.f);
    float y = std::clamp(p.y / size * s.h - .5f, 0.f, s.h - 1.f);
    int x0 = (int)x, y0 = (int)y, x1 = std::min(x0 + 1, s.w - 1), y1 = std::min(y0 + 1, s.h - 1);
    float fx = x - x0, fy = y - y0;
    for (int c = 0; c < 3; ++c) {
        auto v = [&](int X, int Y) { return (float)s.px[((size_t)Y * s.w + X) * 3 + c]; };
        out[c] = (v(x0, y0) * (1 - fx) + v(x1, y0) * fx) * (1 - fy) +
                 (v(x0, y1) * (1 - fx) + v(x1, y1) * fx) * fy;
    }
}

// Ковзне середнє вздовж однієї лінії
inline void boxLine(const float* in, float* out, int n, size_t step, int r) {
    auto at = [&](int i) { return in[(size_t)std::clamp(i, 0, n - 1) * step]; };
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += at(i);
    for (int i = 0; i < n; ++i) {
        out[(size_t)i * step] = float(sum / (2 * r + 1));
        sum += at(i + r + 1) - at(i - r);
    }
}
// Три box-проходи ≈ Gaussian, час не залежить від радіуса
inline void blur(std::vector<float>& a, std::vector<float>& t, int w, int h, int r) {
    for (int pass = 0; pass < 3; ++pass) {
        #pragma omp parallel for
        for (int y = 0; y < h; ++y) boxLine(&a[(size_t)y * w], &t[(size_t)y * w], w, 1, r);
        #pragma omp parallel for
        for (int x = 0; x < w; ++x) boxLine(&t[x], &a[x], h, w, r);
    }
}

inline Image highPass(const Image& src, const Mesh& m, const Params& p, std::atomic<float>& progress) {
    const int S = p.size;
    const float scale = (float)S;
    std::vector<int32_t> ids((size_t)S * S, 0);
    auto idAt = [&](V2 q) {
        int x = (int)std::floor(q.x), y = (int)std::floor(q.y);
        return x < 0 || y < 0 || x >= S || y >= S ? 0 : ids[(size_t)y * S + x];
    };
    // Растеризація: спершу точно по центрах, потім піввікселя запасу на краях
    for (float tol : {0.f, .7f})
        for (size_t i = 0; i < m.tris.size(); ++i) {
            V2 v[3] = {m.tris[i][0] * scale, m.tris[i][1] * scale, m.tris[i][2] * scale};
            float area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[1].y - v[0].y) * (v[2].x - v[0].x);
            if (std::fabs(area) < 1e-6f) continue;
            float sg = area > 0 ? 1.f : -1.f;
            int x0 = std::max(0, (int)std::min({v[0].x, v[1].x, v[2].x}) - 1);
            int y0 = std::max(0, (int)std::min({v[0].y, v[1].y, v[2].y}) - 1);
            int x1 = std::min(S - 1, (int)std::max({v[0].x, v[1].x, v[2].x}) + 1);
            int y1 = std::min(S - 1, (int)std::max({v[0].y, v[1].y, v[2].y}) + 1);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    V2 c{x + .5f, y + .5f};
                    bool inside = true;
                    for (int e = 0; e < 3 && inside; ++e) {
                        V2 d = v[(e + 1) % 3] - v[e], r = c - v[e];
                        inside = sg * (d.x * r.y - d.y * r.x) >= -tol * len(d);
                    }
                    auto& cell = ids[(size_t)y * S + x];
                    if (inside && !cell) cell = m.island[i];
                }
        }

    Image out{S, S, std::vector<uint8_t>((size_t)S * S * 3, 128)};
    std::vector<uint8_t> best((size_t)S * S, 255);     // відстань dilation
    const int r = std::max(1, (int)std::lround(p.radius / 2));
    const int rf = std::clamp((int)std::lround(p.fineRadius / 2), 1, r);
    const int M = std::max(3 * r, p.dilation) + 2;

    for (int k = 1; k <= (int)m.islandTris.size(); ++k) {
        progress = float(k - 1) / m.islandTris.size();
        float lx = 1e9f, ly = 1e9f, hx = -1e9f, hy = -1e9f;
        for (int t : m.islandTris[k - 1])
            for (V2 v : m.tris[t]) {
                lx = std::min(lx, v.x * S); ly = std::min(ly, v.y * S);
                hx = std::max(hx, v.x * S); hy = std::max(hy, v.y * S);
            }
        if (hx < 0 || hy < 0 || lx > S || ly > S) continue;   // поза 0..1
        lx = std::max(lx, 0.f); ly = std::max(ly, 0.f);
        hx = std::min(hx, scale); hy = std::min(hy, scale);
        const int X = (int)lx - M, Y = (int)ly - M;
        const int w = (int)hx - X + M + 1, h = (int)hy - Y + M + 1;
        const size_t N = (size_t)w * h;

        // Найближчий шов для кожного пікселя патча
        std::vector<int32_t> lab(N, -1);
        auto dist = [&](int e, int x, int y) {
            V2 a = m.edges[e].a * scale, d = m.edges[e].b * scale - a, q{X + x + .5f, Y + y + .5f};
            float t = std::clamp(dot(q - a, d) / std::max(dot(d, d), 1e-9f), 0.f, 1.f);
            return len(q - (a + d * t));
        };
        for (int e : m.islandEdges[k - 1]) {
            V2 a = m.edges[e].a * scale, d = m.edges[e].b * scale - a;
            int n = (int)(len(d) * 2) + 1;
            for (int i = 0; i <= n; ++i) {
                V2 q = a + d * (float(i) / n);
                int x = (int)std::floor(q.x) - X, y = (int)std::floor(q.y) - Y;
                if (x >= 0 && y >= 0 && x < w && y < h) lab[(size_t)y * w + x] = e;
            }
        }
        auto relax = [&](int x, int y, int nx, int ny) {
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) return;
            int o = lab[(size_t)ny * w + nx];
            int& c = lab[(size_t)y * w + x];
            if (o >= 0 && o != c && (c < 0 || dist(o, x, y) < dist(c, x, y))) c = o;
        };
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) { relax(x, y, x - 1, y); relax(x, y, x, y - 1); }
            for (int x = w - 1; x >= 0; --x) relax(x, y, x + 1, y);
        }
        for (int y = h - 1; y >= 0; --y) {
            for (int x = w - 1; x >= 0; --x) { relax(x, y, x + 1, y); relax(x, y, x, y + 1); }
            for (int x = 0; x < w; ++x) relax(x, y, x - 1, y);
        }

        // Звідки брати колір: всередині — сам піксель, зовні — з-за шва
        std::vector<V2> pos(N);
        #pragma omp parallel for
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                V2 c{X + x + .5f, Y + y + .5f}, q = c;
                int e = lab[(size_t)y * w + x];
                if (idAt(c) != k && e >= 0) {
                    const Edge& A = m.edges[e];
                    V2 a = A.a * scale, ea = A.b * scale - a;
                    V2 nA = A.in * (1 / std::max(len(A.in), 1e-12f));
                    float d = -dot(c - a, nA);
                    bool found = false;
                    if (A.mate >= 0) {
                        const Edge& B = m.edges[A.mate];
                        V2 b = B.a * scale, eb = B.b * scale - b;
                        V2 nB = B.in * (1 / std::max(len(B.in), 1e-12f));
                        float LA = std::max(len(ea), 1e-6f), s = dot(c - a, ea) / (LA * LA);
                        q = b + eb * s + nB * std::max(d * len(eb) / LA, .75f);
                        found = idAt(q) == B.island;
                    }
                    if (!found) {                      // відкритий край: дзеркало
                        q = c + nA * (2 * d);
                        if (idAt(q) != k) {
                            float t = std::clamp(dot(c - a, ea) / std::max(dot(ea, ea), 1e-9f), 0.f, 1.f);
                            q = a + ea * t + nA * .75f;
                        }
                    }
                }
                pos[(size_t)y * w + x] = q;
            }

        std::vector<float> a(N), b(N), t(N);
        std::vector<uint8_t> mine(N, 0);                  // які пікселі пише цей острів
        for (int y = std::max(0, -Y); y < std::min(h, S - Y); ++y)
            for (int x = std::max(0, -X); x < std::min(w, S - X); ++x) {
                size_t i = (size_t)y * w + x, g = (size_t)(Y + y) * S + X + x;
                int d = 0;
                if (ids[g] != k) {
                    if (ids[g] || lab[i] < 0) continue;
                    d = (int)std::ceil(dist(lab[i], x, y));
                    if (d > p.dilation || d >= best[g]) continue;
                }
                best[g] = (uint8_t)d;
                mine[i] = 1;
            }
        for (int ch = 0; ch < (p.mono ? 1 : 3); ++ch) {
            auto value = [&](size_t i) {
                float c[3]; sample(src, pos[i], S, c);
                return p.mono ? .2126f * c[0] + .7152f * c[1] + .0722f * c[2] : c[ch];
            };
            #pragma omp parallel for
            for (long long i = 0; i < (long long)N; ++i) a[i] = value(i);
            b = a;
            blur(a, t, w, h, r);       // великий масштаб
            blur(b, t, w, h, rf);      // дрібний масштаб
            #pragma omp parallel for
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    size_t i = (size_t)y * w + x;
                    if (!mine[i]) continue;
                    size_t g = (size_t)(Y + y) * S + X + x;
                    float fine = (value(i) - b[i]) * p.fineGain, mid = (b[i] - a[i]) * p.midGain;
                    float detail = p.limit * std::tanh((fine + mid) * p.strength / p.limit);
                    uint8_t v = (uint8_t)std::clamp(detail + 128.5f, 0.f, 255.f);
                    if (p.mono) out.px[g * 3] = out.px[g * 3 + 1] = out.px[g * 3 + 2] = v;
                    else out.px[g * 3 + ch] = v;
                }
        }
    }
    progress = 1;
    return out;
}
