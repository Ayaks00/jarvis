#include "orb.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <utility>
#include <vector>

namespace {
constexpr int W = ORB_W, H = ORB_H, N = 2600;
constexpr float CX = ORB_CX, CY = ORB_CY;

std::mt19937 rng{12345};
float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
int rndi(int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); }
float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// ---------- случайное вращение с плавным дрейфом ----------
struct Rotor { float ry = 0, rx = 0, vy = 0, vx = 0, ty = 0, tx = 0, roll = 0; };
void step(Rotor& r, float dt, float speed) {
    r.roll -= dt;
    if (r.roll <= 0) {
        r.ty = rnd(-speed, speed);
        r.tx = rnd(-speed * 0.6f, speed * 0.6f);
        r.roll = rnd(0.8f, 3.5f);
    }
    r.vy += (r.ty - r.vy) * dt * 0.9f;
    r.vx += (r.tx - r.vx) * dt * 0.9f;
    r.ry += r.vy * dt;
    r.rx += r.vx * dt;
}

struct Term { float fx, fy, fz, phase, speed, weight, wspeed, wphase; };
struct Mote { float a[3], s[3], ph[3], rs, rp, ramp; };  // своё блуждание каждой частицы
struct Strand { std::vector<int> idx; float speed, phase, power; };
struct Ember { float x, y, vx, vy, life, max, size, heat; };

constexpr int TERMS = 7;
struct Scene {
    std::vector<float> radius, jitter, spark;
    std::vector<Mote> motes;
    std::vector<std::pair<int, int>> links;
    std::vector<Strand> strands;
    Rotor rot;
    Term terms[TERMS];
} scene;

// Постоянная геометрия: точки на сфере по спирали Фибоначчи и ближайшие соседи каждой.
std::vector<float> ux, uy, uz;
std::vector<std::array<int, 6>> nbr;
bool geometryReady = false;

void buildGeometry() {
    ux.resize(N); uy.resize(N); uz.resize(N);
    for (int i = 0; i < N; ++i) {
        float y = 1 - 2 * (i + 0.5f) / N, ring = std::sqrt(1 - y * y), th = 2.39996323f * i;
        ux[i] = std::cos(th) * ring;
        uy[i] = y;
        uz[i] = std::sin(th) * ring;
    }
    nbr.resize(N);
    for (int i = 0; i < N; ++i) {
        float bd[6];
        int bi[6];
        for (int k = 0; k < 6; ++k) { bd[k] = -2; bi[k] = i; }
        for (int j = 0; j < N; ++j) {
            if (j == i) continue;
            float d = ux[i] * ux[j] + uy[i] * uy[j] + uz[i] * uz[j];
            if (d <= bd[5]) continue;
            int k = 5;
            while (k > 0 && d > bd[k - 1]) { bd[k] = bd[k - 1]; bi[k] = bi[k - 1]; --k; }
            bd[k] = d;
            bi[k] = j;
        }
        for (int k = 0; k < 6; ++k) nbr[i][k] = bi[k];
    }
    geometryReady = true;
}

// ---------- вид состояний ----------
struct Look { float hot[3], cool[3], flow, power, amp; };
const Look LOOKS[] = {
    /*Loading*/ {{255, 190, 90}, {220, 100, 15}, 1.1f, 0.95f, 0.62f},
    /*Listen */ {{255, 205, 110}, {255, 120, 12}, 1.0f, 1.30f, 0.62f},
    /*Think  */ {{255, 190, 90}, {255, 80, 6}, 2.3f, 1.40f, 0.70f},
    /*Done   */ {{255, 230, 150}, {255, 170, 40}, 1.0f, 1.45f, 0.62f},
    /*Error  */ {{255, 180, 180}, {255, 40, 70}, 1.5f, 1.20f, 0.66f},
    /*Speak  */ {{255, 215, 120}, {255, 130, 18}, 1.3f, 1.40f, 0.64f},
};
Look cur = LOOKS[0];
OrbMode mode = OrbMode::Loading;
float t = 0, lvl = 0, lvlTarget = 0, emberDebt = 0;
std::vector<Ember> embers;

// ---------- кадр ----------
std::vector<float> acc(W * H * 3);
constexpr int B1W = W / 4, B1H = H / 4, B2W = W / 8, B2H = H / 8;
std::vector<float> b1(B1W * B1H * 3), b2(B2W * B2H * 3), tmp(B1W * B1H * 3);

struct Pt { float x, y, z, heat, f; };
std::vector<Pt> pts(N);

inline void plot(int x, int y, float r, float g, float b) {
    if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return;
    float* p = &acc[((size_t)y * W + x) * 3];
    p[0] += r; p[1] += g; p[2] += b;
}

void splat(float x, float y, float rad, float inten, const float* c) {
    int x0 = (int)std::floor(x - rad), x1 = (int)std::ceil(x + rad);
    int y0 = (int)std::floor(y - rad), y1 = (int)std::ceil(y + rad);
    float inv = 1.0f / (rad * rad);
    for (int yy = y0; yy <= y1; ++yy) {
        float dy = yy - y;
        for (int xx = x0; xx <= x1; ++xx) {
            float dx = xx - x, q = 1 - (dx * dx + dy * dy) * inv;
            if (q <= 0) continue;
            float w = q * q * inten;
            plot(xx, yy, c[0] * w, c[1] * w, c[2] * w);
        }
    }
}

void line(float x0, float y0, float x1, float y1, float inten, const float* c) {
    float dx = x1 - x0, dy = y1 - y0;
    if (dx * dx + dy * dy > 90000.0f || dx * dx + dy * dy < 0.25f) return;
    bool steep = std::fabs(dy) > std::fabs(dx);
    if (steep) { std::swap(x0, y0); std::swap(x1, y1); }
    if (x0 > x1) { std::swap(x0, x1); std::swap(y0, y1); }
    float grad = (x1 - x0) < 1e-4f ? 0 : (y1 - y0) / (x1 - x0);
    for (int x = (int)std::ceil(x0); x <= (int)std::floor(x1); ++x) {
        float y = y0 + grad * (x - x0);
        int yi = (int)std::floor(y);
        float f = y - yi;
        float a = (1 - f) * inten, b = f * inten;
        if (steep) {
            plot(yi, x, c[0] * a, c[1] * a, c[2] * a);
            plot(yi + 1, x, c[0] * b, c[1] * b, c[2] * b);
        } else {
            plot(x, yi, c[0] * a, c[1] * a, c[2] * a);
            plot(x, yi + 1, c[0] * b, c[1] * b, c[2] * b);
        }
    }
}

void colorAt(float heat, float* out) {
    heat = clamp01(heat);
    for (int k = 0; k < 3; ++k) out[k] = (cur.cool[k] + (cur.hot[k] - cur.cool[k]) * heat) / 255.0f;
}

void downsample(const std::vector<float>& src, int sw, int sh, std::vector<float>& dst, int dw, int dh, int f) {
    float inv = 1.0f / (f * f);
    for (int y = 0; y < dh; ++y)
        for (int x = 0; x < dw; ++x) {
            float s[3] = {0, 0, 0};
            for (int j = 0; j < f; ++j)
                for (int i = 0; i < f; ++i) {
                    const float* p = &src[((size_t)(y * f + j) * sw + (x * f + i)) * 3];
                    s[0] += p[0]; s[1] += p[1]; s[2] += p[2];
                }
            float* o = &dst[((size_t)y * dw + x) * 3];
            o[0] = s[0] * inv; o[1] = s[1] * inv; o[2] = s[2] * inv;
        }
    (void)sh;
}

void blur(std::vector<float>& a, int w, int h, int passes) {
    for (int p = 0; p < passes; ++p) {
        for (int y = 0; y < h; ++y)  // по горизонтали
            for (int x = 0; x < w; ++x)
                for (int k = 0; k < 3; ++k) {
                    int xm = std::max(x - 1, 0), xp = std::min(x + 1, w - 1);
                    tmp[((size_t)y * w + x) * 3 + k] = 0.25f * a[((size_t)y * w + xm) * 3 + k] +
                        0.5f * a[((size_t)y * w + x) * 3 + k] + 0.25f * a[((size_t)y * w + xp) * 3 + k];
                }
        for (int y = 0; y < h; ++y)  // по вертикали
            for (int x = 0; x < w; ++x)
                for (int k = 0; k < 3; ++k) {
                    int ym = std::max(y - 1, 0), yp = std::min(y + 1, h - 1);
                    a[((size_t)y * w + x) * 3 + k] = 0.25f * tmp[((size_t)ym * w + x) * 3 + k] +
                        0.5f * tmp[((size_t)y * w + x) * 3 + k] + 0.25f * tmp[((size_t)yp * w + x) * 3 + k];
                }
    }
}

struct Axis { std::vector<int> i0, i1; std::vector<float> w; };
Axis makeAxis(int n, int src, int f) {
    Axis a;
    a.i0.resize(n); a.i1.resize(n); a.w.resize(n);
    for (int x = 0; x < n; ++x) {
        float fx = std::min(std::max((x + 0.5f) / f - 0.5f, 0.0f), (float)(src - 1));
        a.i0[x] = (int)fx;
        a.i1[x] = std::min(a.i0[x] + 1, src - 1);
        a.w[x] = fx - a.i0[x];
    }
    return a;
}

float smooth01(float v) { v = clamp01(v); return v * v * (3 - 2 * v); }
}  // namespace

void orbReset(unsigned seed) {
    if (!geometryReady) buildGeometry();
    rng.seed(seed);
    scene = Scene{};
    for (int i = 0; i < N; ++i) {
        // почти все точки у поверхности, часть внутри: центр полый и тёмный
        scene.radius.push_back(rnd(0, 1) < 0.84f ? rnd(0.78f, 1.0f) : rnd(0.4f, 0.78f));
        scene.jitter.push_back(rnd(0, 6.28f));
        scene.spark.push_back(rnd(0, 1) < 0.07f ? rnd(0.6f, 1.0f) : rnd(0.0f, 0.25f));
        Mote m;
        for (int k = 0; k < 3; ++k) {
            m.a[k] = rnd(0.03f, 0.2f);
            m.s[k] = rnd(-2.4f, 2.4f);
            m.ph[k] = rnd(0, 6.28f);
        }
        m.rs = rnd(0.4f, 3.2f);
        m.rp = rnd(0, 6.28f);
        m.ramp = rnd(0.04f, 0.26f);
        scene.motes.push_back(m);
    }
    auto shell = [&](int j) { return scene.radius[j] > 0.76f; };
    for (int i = 0; i < N; ++i)  // короткие нити к соседям
        for (int k = 0; k < 2; ++k)
            if (rnd(0, 1) < 0.5f) {
                int j = nbr[i][rndi(0, 5)];
                if (shell(i) || shell(j)) scene.links.push_back({i, j});
            }
    for (int s = 0; s < 110; ++s) {  // длинные нити: блуждание по соседям вдоль поверхности
        Strand st;
        st.speed = rnd(0.12f, 0.45f) * (rndi(0, 1) ? 1 : -1);
        st.phase = rnd(0, 1);
        st.power = rnd(0.5f, 1.0f);
        int cur = rndi(0, N - 1), prev = -1, len = rndi(10, 30);
        float dx = 0, dy = 0, dz = 0;
        st.idx.push_back(cur);
        for (int n = 0; n < len; ++n) {
            int best = -1;
            float score = -1e9f;
            for (int k = 0; k < 6; ++k) {
                int j = nbr[cur][k];
                if (j == prev) continue;
                float vx = ux[j] - ux[cur], vy = uy[j] - uy[cur], vz = uz[j] - uz[cur];
                float vl = std::sqrt(vx * vx + vy * vy + vz * vz) + 1e-6f;
                float sc = (prev < 0 ? 0 : (vx * dx + vy * dy + vz * dz) / vl) + (shell(j) ? 0.6f : -1.0f) + rnd(0, 0.5f);
                if (sc > score) { score = sc; best = j; }
            }
            if (best < 0) break;
            float vx = ux[best] - ux[cur], vy = uy[best] - uy[cur], vz = uz[best] - uz[cur];
            float vl = std::sqrt(vx * vx + vy * vy + vz * vz) + 1e-6f;
            dx = 0.5f * dx + 0.5f * vx / vl; dy = 0.5f * dy + 0.5f * vy / vl; dz = 0.5f * dz + 0.5f * vz / vl;
            prev = cur;
            cur = best;
            st.idx.push_back(cur);
        }
        scene.strands.push_back(std::move(st));
    }
    scene.rot.ry = rnd(0, 6.28f);
    scene.rot.rx = rnd(-1.4f, 1.4f);
    scene.rot.vy = rnd(-1.2f, 1.2f);
    scene.rot.vx = rnd(-0.6f, 0.6f);
    scene.rot.ty = scene.rot.vy;
    scene.rot.tx = scene.rot.vx;
    scene.rot.roll = rnd(0.2f, 2.0f);
    float sum = 0;
    for (Term& k : scene.terms) {
        auto freq = [] { return (rndi(0, 1) ? 1 : -1) * rnd(0.8f, 5.5f); };
        k = {freq(), freq(), freq(), rnd(0, 6.28f), rnd(-2.6f, 2.6f), rnd(0.3f, 0.6f), rnd(0.3f, 1.4f), rnd(0, 6.28f)};
        sum += k.weight;
    }
    for (Term& k : scene.terms) k.weight /= sum;
    embers.clear();
    emberDebt = 0;
}

void orbUpdate(float dt, OrbMode m, float level) {
    if (!geometryReady) orbReset(12345);
    dt = std::min(dt, 0.05f);
    mode = m;
    t += dt;
    const Look& target = LOOKS[(int)m];
    float k = std::min(1.0f, dt * 4);
    for (int i = 0; i < 3; ++i) {
        cur.hot[i] += (target.hot[i] - cur.hot[i]) * k;
        cur.cool[i] += (target.cool[i] - cur.cool[i]) * k;
    }
    cur.flow += (target.flow - cur.flow) * k;
    cur.power += (target.power - cur.power) * k;
    cur.amp += (target.amp - cur.amp) * k;
    if (m == OrbMode::Listen || m == OrbMode::Speak) lvlTarget = level;
    else if (m == OrbMode::Loading || m == OrbMode::Think) lvlTarget = 0.22f + 0.1f * std::sin(t * 2.4f);
    else lvlTarget = 0.18f;
    lvl += (lvlTarget - lvl) * std::min(1.0f, dt * 9);
    step(scene.rot, dt, m == OrbMode::Think || m == OrbMode::Loading ? 3.0f : 1.5f);

    // искры, разлетающиеся от поверхности
    float rate = 18 + (m == OrbMode::Think ? 80 : 0) + (m == OrbMode::Loading ? 12 : 0) + (m == OrbMode::Done ? 40 : 0) +
                 ((m == OrbMode::Listen || m == OrbMode::Speak) ? 220 * lvl : 0);
    emberDebt += rate * dt;
    while (emberDebt >= 1 && embers.size() < 600) {
        emberDebt -= 1;
        const Pt& p = pts[rndi(0, N - 1)];
        float ox = p.x - CX, oy = p.y - CY, len = std::sqrt(ox * ox + oy * oy) + 1e-3f, sp = rnd(18, 80);
        Ember e{p.x, p.y, ox / len * sp + rnd(-14, 14), oy / len * sp + rnd(-14, 14), 0, rnd(0.7f, 2.0f), rnd(1.1f, 2.4f), rnd(0.3f, 1.0f)};
        e.life = e.max;
        embers.push_back(e);
    }
    emberDebt = std::min(emberDebt, 4.0f);
    for (Ember& e : embers) {
        e.life -= dt;
        e.x += e.vx * dt;
        e.y += e.vy * dt;
        float drag = 1 - 0.7f * dt;
        e.vx = e.vx * drag + rnd(-30, 30) * dt;
        e.vy = e.vy * drag + rnd(-30, 30) * dt - 6 * dt;
    }
    embers.erase(std::remove_if(embers.begin(), embers.end(), [](const Ember& e) { return e.life <= 0; }), embers.end());
}

void orbRender(uint32_t* out) {
    if (!geometryReady) orbReset(12345);
    std::fill(acc.begin(), acc.end(), 0.0f);

    const float baseR = 72 + 14 * lvl;
    const float amp = cur.amp + 0.2f * lvl;
    const float flow = cur.flow;

    struct V { float x, y, z; };
    auto rotate = [](V v, float ry, float rx) {
        float x = v.x * std::cos(ry) + v.z * std::sin(ry);
        float z = -v.x * std::sin(ry) + v.z * std::cos(ry);
        float y = v.y * std::cos(rx) - z * std::sin(rx);
        z = v.y * std::sin(rx) + z * std::cos(rx);
        return V{x, y, z};
    };
    auto blob = [&](V p) {
        float n = 0;
        for (const Term& k : scene.terms) {
            float arg = k.fx * p.x + k.fy * p.y + k.fz * p.z + k.phase + t * flow * k.speed;
            n += k.weight * (0.6f + 0.4f * std::sin(t * k.wspeed + k.wphase)) * std::sin(arg);
        }
        return 1 + amp * n;
    };

    for (int i = 0; i < N; ++i) {
        const Mote& m = scene.motes[i];
        V p{ux[i] + m.a[0] * std::sin(t * m.s[0] * flow + m.ph[0]),
            uy[i] + m.a[1] * std::sin(t * m.s[1] * flow + m.ph[1]),
            uz[i] + m.a[2] * std::sin(t * m.s[2] * flow + m.ph[2])};
        float d = scene.radius[i] * blob(p) * (1 + m.ramp * std::sin(t * m.rs * flow + m.rp));
        V q = rotate(p, scene.rot.ry, scene.rot.rx);
        float persp = 1 + 0.16f * std::max(-1.0f, std::min(1.0f, q.z));
        float ox = q.x * baseR * d * persp, oy = q.y * baseR * d * persp;
        const float rr = std::hypot(ox, oy), rmax = 150;
        if (rr > 1e-3f) {
            float k = rmax * std::tanh(rr / rmax) / rr;
            ox *= k;
            oy *= k;
        }
        float z = std::max(-1.0f, std::min(1.0f, q.z));
        pts[i] = {CX + ox, CY + oy, z, 1.0f - 0.6f * scene.radius[i] + 0.5f * scene.spark[i], (z + 1) * 0.5f};
    }

    const float P = cur.power;
    float c[3];
    // тонкие нити между соседями
    for (const auto& l : scene.links) {
        const Pt &a = pts[l.first], &b = pts[l.second];
        float f = (a.f + b.f) * 0.5f;
        float tw = 0.6f + 0.4f * std::sin(t * 2.1f + scene.jitter[l.first]);
        colorAt((a.heat + b.heat) * 0.5f, c);
        line(a.x, a.y, b.x, b.y, P * (0.025f + 0.07f * f) * tw, c);
    }
    // длинные нити с бегущими вспышками
    for (const Strand& s : scene.strands) {
        const int n = (int)s.idx.size();
        float head = t * s.speed + s.phase;
        head -= std::floor(head);
        for (int k = 0; k + 1 < n; ++k) {
            const Pt &a = pts[s.idx[k]], &b = pts[s.idx[k + 1]];
            float u = (k + 0.5f) / n, du = std::fabs(u - head);
            du = std::min(du, 1 - du);
            float pulse = std::max(0.0f, 1 - du * 5.0f);
            pulse *= pulse;
            float f = (a.f + b.f) * 0.5f;
            colorAt(0.35f + 0.65f * pulse, c);
            line(a.x, a.y, b.x, b.y, P * s.power * (0.05f + 0.10f * f + 0.75f * pulse), c);
        }
    }
    // частицы
    for (int i = 0; i < N; ++i) {
        const Pt& p = pts[i];
        float tw = 0.65f + 0.35f * std::sin(t * 3.0f + scene.jitter[i]);
        float sp = scene.spark[i];
        float rad = 1.1f + 1.2f * p.f + 2.8f * sp * tw;
        float inten = P * ((0.07f + 0.20f * p.f) * tw + 0.9f * sp * sp * tw);
        colorAt(p.heat, c);
        splat(p.x, p.y, rad, inten, c);
    }
    // летящие искры
    for (const Ember& e : embers) {
        float a = e.life / e.max;
        colorAt(e.heat, c);
        splat(e.x, e.y, e.size, P * 0.8f * a * a, c);
    }

    // ---------- свечение ----------
    downsample(acc, W, H, b1, B1W, B1H, 4);
    blur(b1, B1W, B1H, 3);
    downsample(b1, B1W, B1H, b2, B2W, B2H, 2);
    blur(b2, B2W, B2H, 4);
    {   // общий ореол вокруг сферы
        float hr = (baseR * 2.3f) / 8, inv = 1.0f / (hr * hr), halo = 0.07f + 0.08f * lvl;
        float hc[3];
        colorAt(0.2f, hc);
        for (int y = 0; y < B2H; ++y)
            for (int x = 0; x < B2W; ++x) {
                float dx = x + 0.5f - CX / 8, dy = y + 0.5f - CY / 8, q = std::exp(-(dx * dx + dy * dy) * inv * 1.3f);
                float* p = &b2[((size_t)y * B2W + x) * 3];
                p[0] += hc[0] * halo * q; p[1] += hc[1] * halo * q; p[2] += hc[2] * halo * q;
            }
    }
    static const Axis ax1 = makeAxis(W, B1W, 4), ay1 = makeAxis(H, B1H, 4);
    static const Axis ax2 = makeAxis(W, B2W, 8), ay2 = makeAxis(H, B2H, 8);
    const float g1 = 0.55f, g2 = 0.45f, exposure = 1.0f;
    const float coreR = baseR * 0.62f, coreAlpha = 0.42f;

    for (int y = 0; y < H; ++y) {
        const int y10 = ay1.i0[y], y11 = ay1.i1[y], y20 = ay2.i0[y], y21 = ay2.i1[y];
        const float wy1 = ay1.w[y], wy2 = ay2.w[y];
        for (int x = 0; x < W; ++x) {
            float v[3];
            const float* a = &acc[((size_t)y * W + x) * 3];
            const int x10 = ax1.i0[x], x11 = ax1.i1[x], x20 = ax2.i0[x], x21 = ax2.i1[x];
            const float wx1 = ax1.w[x], wx2 = ax2.w[x];
            for (int k = 0; k < 3; ++k) {
                float s1 = (b1[((size_t)y10 * B1W + x10) * 3 + k] * (1 - wx1) + b1[((size_t)y10 * B1W + x11) * 3 + k] * wx1) * (1 - wy1) +
                           (b1[((size_t)y11 * B1W + x10) * 3 + k] * (1 - wx1) + b1[((size_t)y11 * B1W + x11) * 3 + k] * wx1) * wy1;
                float s2 = (b2[((size_t)y20 * B2W + x20) * 3 + k] * (1 - wx2) + b2[((size_t)y20 * B2W + x21) * 3 + k] * wx2) * (1 - wy2) +
                           (b2[((size_t)y21 * B2W + x20) * 3 + k] * (1 - wx2) + b2[((size_t)y21 * B2W + x21) * 3 + k] * wx2) * wy2;
                v[k] = (a[k] + g1 * s1 + g2 * s2) * exposure;
            }
            float r = v[0] / (1 + v[0]), g = v[1] / (1 + v[1]), b = v[2] / (1 + v[2]);
            float alpha = std::max(r, std::max(g, b));
            float dx = x - CX, dy = y - CY;
            if (std::fabs(dx) < coreR && std::fabs(dy) < coreR) {  // тёмная полость в центре
                float q = 1 - std::sqrt(dx * dx + dy * dy) / coreR;
                if (q > 0) alpha = std::max(alpha, coreAlpha * smooth01(q) * (0.85f + 0.15f * std::sin(t * 1.7f)));
            }
            out[(size_t)y * W + x] = ((uint32_t)(alpha * 255 + 0.5f) << 24) | ((uint32_t)(r * 255 + 0.5f) << 16) |
                                     ((uint32_t)(g * 255 + 0.5f) << 8) | (uint32_t)(b * 255 + 0.5f);
        }
    }
}
