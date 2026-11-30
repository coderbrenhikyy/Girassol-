// Projeto Girassol — botanical_system.cpp: árvores pela Lei de Murray, folhas individuais, grama e Euler–Bernoulli.
#include "girassol/GirassolBotanicalSystem.hpp"

#include <algorithm>
#include <cmath>

namespace girassol::bot {
namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kGolden = 2.39996323f;   // ângulo áureo (137,5°) em radianos

V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 mul(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 norm(V3 a) { const float l = std::sqrt(dot(a, a)); return l > 1e-9f ? mul(a, 1.0f / l) : V3{0, 1, 0}; }
/// Base ortonormal (t, b) perpendicular a d.
void basis(V3 d, V3& t, V3& b) {
    const V3 up = std::fabs(d.y) < 0.95f ? V3{0, 1, 0} : V3{1, 0, 0};
    t = norm(cross(up, d)); b = cross(d, t);
}
/// Gira d por ângulo `tilt` afastando-se do eixo, no azimute `az`.
V3 deflect(V3 d, float tilt, float az) {
    V3 t, b; basis(d, t, b);
    const V3 side = add(mul(t, std::cos(az)), mul(b, std::sin(az)));
    return norm(add(mul(d, std::cos(tilt)), mul(side, std::sin(tilt))));
}

struct Rng {
    std::uint32_t s;
    float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return static_cast<float>(s & 0xFFFFFF) / 16777216.0f; }
    float range(float a, float b) { return a + (b - a) * next(); }
};

struct Builder {
    TreeModel& m;
    const TreeParams& p;
    Rng rng;
    float minRadius;
    float vAccum = 0;

    void tube(V3 a, V3 dir, float length, float r0, float r1, int rings, int sides, float sway0, float sway1, V3 color) {
        V3 t, b; basis(dir, t, b);
        const std::uint32_t base = static_cast<std::uint32_t>(m.bark.size());
        for (int i = 0; i <= rings; ++i) {
            const float f = static_cast<float>(i) / static_cast<float>(rings);
            const V3 c = add(a, mul(dir, length * f));
            const float r = r0 + (r1 - r0) * f;
            const float vcoord = (vAccum + length * f) / std::max(0.05f, 2.0f * kPi * r0);   // texel quadrado na casca
            for (int s = 0; s <= sides; ++s) {
                const float ang = 2.0f * kPi * static_cast<float>(s) / static_cast<float>(sides);
                const V3 n = add(mul(t, std::cos(ang)), mul(b, std::sin(ang)));
                Vertex v; v.pos = add(c, mul(n, r)); v.normal = n;
                v.u = static_cast<float>(s) / static_cast<float>(sides); v.v = vcoord;
                const float shade = 0.85f + 0.3f * rng.next();
                v.r = color.x * shade; v.g = color.y * shade; v.b = color.z * shade;
                v.sway = sway0 + (sway1 - sway0) * f;
                m.bark.push_back(v);
            }
        }
        for (int i = 0; i < rings; ++i)
            for (int s = 0; s < sides; ++s) {
                const std::uint32_t a0 = base + static_cast<std::uint32_t>(i * (sides + 1) + s), a1 = a0 + 1;
                const std::uint32_t b0 = a0 + static_cast<std::uint32_t>(sides + 1), b1 = b0 + 1;
                m.barkIndices.insert(m.barkIndices.end(), {a0, b0, a1, a1, b0, b1});
            }
        m.branchCount++;
    }

    void leafQuad(V3 center, V3 normal, V3 along, float len, float wid, V3 color, float sway) {
        const V3 side = norm(cross(normal, along));
        const std::uint32_t base = static_cast<std::uint32_t>(m.leaves.size());
        const V3 corners[4] = {add(center, mul(side, -0.5f * wid)), add(center, mul(side, 0.5f * wid)),
                               add(add(center, mul(along, len)), mul(side, -0.5f * wid)), add(add(center, mul(along, len)), mul(side, 0.5f * wid))};
        const float uv[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        const float tint = 0.82f + 0.36f * rng.next();
        for (int k = 0; k < 4; ++k) {
            Vertex v; v.pos = corners[k]; v.normal = normal; v.u = uv[k][0]; v.v = uv[k][1];
            v.r = color.x * tint; v.g = color.y * tint; v.b = color.z * tint; v.sway = sway;
            m.leaves.push_back(v);
        }
        m.leafIndices.insert(m.leafIndices.end(), {base, base + 2, base + 1, base + 1, base + 2, base + 3});
    }

    void foliage(V3 tip, V3 dir, float twigLen) {
        const bool conifer = p.species != Species::Broadleaf;
        const V3 green = p.species == Species::AlpinePine ? V3{0.11f, 0.22f, 0.10f}
                        : p.species == Species::Cedar ? V3{0.09f, 0.20f, 0.12f} : V3{0.20f, 0.36f, 0.09f};
        const int n = conifer ? std::max(3, p.leavesPerTwig / 2) : std::max(3, p.leavesPerTwig * 3 / 5);
        for (int i = 0; i < n; ++i) {
            const float f = static_cast<float>(i) / static_cast<float>(n);
            const V3 at = sub(tip, mul(dir, twigLen * 0.95f * f));                      // distribuídas ao longo de todo o galho
            const float az = kGolden * static_cast<float>(i) + rng.range(-0.3f, 0.3f);
            V3 along = deflect(dir, conifer ? rng.range(0.6f, 1.1f) : rng.range(0.7f, 1.3f), az);
            if (!conifer) along = norm(add(along, V3{0, -0.25f, 0}));                     // pecíolo pende um pouco
            V3 t, b; basis(along, t, b);
            V3 normal = norm(add(mul(b, 0.6f), V3{0, 0.8f, 0}));                         // lâmina voltada para o céu
            if (dot(normal, normal) < 0.5f) normal = V3{0, 1, 0};
            const float ls = p.leafScale;
            // cada quad é um raminho recortado no shader: 7 folhas ovadas (folhosa) ou 24 acículas (conífera)
            if (conifer) leafQuad(at, normal, along, rng.range(0.55f, 0.8f) * ls, rng.range(0.32f, 0.42f) * ls, green, 1.0f);
            else leafQuad(at, normal, along, rng.range(0.75f, 1.05f) * ls, rng.range(0.55f, 0.72f) * ls, green, 1.0f);
        }
    }

    // Folhosa simpodial: cada ramo termina numa bifurcação de 2–3 filhos com raios por Murray
    void broadleaf(V3 start, V3 dir, float r0, float length, int depth) {
        const float rEnd = r0 * 0.88f;
        const int sides = std::max(4, p.radialSegments - depth);
        tube(start, dir, length, r0, rEnd, depth == 0 ? 4 : 2, sides, depth * 0.15f, (depth + 1) * 0.15f, V3{0.30f, 0.23f, 0.17f});
        vAccum += length;
        const V3 end = add(start, mul(dir, length));
        if (depth >= p.maxDepth || rEnd < minRadius) { foliage(end, dir, length); return; }
        if (depth >= p.maxDepth - 2) foliage(end, dir, length * 0.8f);   // folhagem também nos ramos intermediários (copa cheia)
        const int k = rng.next() < 0.3f ? 3 : 2;
        float frac[3] = {rng.range(0.55f, 0.72f), 0, 0};
        if (k == 2) frac[1] = 1.0f - frac[0];
        else { frac[1] = (1.0f - frac[0]) * rng.range(0.45f, 0.6f); frac[2] = 1.0f - frac[0] - frac[1]; }
        Fork fk; fk.parentRadius = rEnd;
        const float baseAz = rng.range(0.0f, 2.0f * kPi);
        for (int i = 0; i < k; ++i) {
            const float rc = rEnd * std::cbrt(frac[i]);                                   // Murray: Σ r_c³ = r_p³
            fk.childRadii.push_back(rc);
            const float tilt = i == 0 ? rng.range(0.20f, 0.42f) : rng.range(0.55f, 0.95f);
            V3 d = deflect(dir, tilt, baseAz + kGolden * static_cast<float>(i));
            d = norm(add(d, V3{0, 0.18f, 0}));                                            // fototropismo
            const float lc = length * std::pow(rc / rEnd, 2.0f / 3.0f) * rng.range(0.82f, 0.95f);   // alometria L ∝ r^{2/3}
            const float saved = vAccum;
            broadleaf(end, d, rc, lc, depth + 1);
            vAccum = saved;
        }
        m.forks.push_back(fk);
    }

    // Conífera monopodial: tronco contínuo com verticilos de ramos laterais
    void conifer(V3 base, float height, float r0) {
        const bool cedar = p.species == Species::Cedar;
        const float firstWhorl = height * (cedar ? 0.18f : 0.32f);
        const float spacing = cedar ? 0.55f : 0.8f;
        V3 pos = base; float r = r0; float h = 0;
        const V3 up{0, 1, 0};
        // primeiro trecho até o primeiro verticilo
        tube(pos, up, firstWhorl, r, r * 0.93f, 3, p.radialSegments, 0.0f, 0.05f, V3{0.27f, 0.19f, 0.14f});
        pos = add(pos, mul(up, firstWhorl)); h = firstWhorl; r *= 0.93f;
        int whorl = 0;
        while (h < height - spacing * 0.5f && r > minRadius) {
            const int nLat = cedar ? 5 : 4;
            const float latFrac = cedar ? 0.30f : 0.26f;                                  // fração de r³ que sai nos ramos
            Fork fk; fk.parentRadius = r;
            const float rCont = r * std::cbrt(1.0f - latFrac);
            fk.childRadii.push_back(rCont);
            const float hf = h / height;
            const float crown = (cedar ? 0.38f : 0.30f) * height * (1.0f - hf) + 0.3f;   // copa cônica
            for (int i = 0; i < nLat; ++i) {
                const float rl = r * std::cbrt(latFrac / static_cast<float>(nLat));
                fk.childRadii.push_back(rl);
                const float az = kGolden * static_cast<float>(whorl * nLat + i);
                const float tilt = cedar ? rng.range(1.65f, 1.85f) : rng.range(1.25f, 1.45f);   // cedro pende; pinheiro quase horizontal
                const V3 d = deflect(up, tilt, az);
                lateral(pos, d, rl, crown, 1, cedar);
            }
            m.forks.push_back(fk);
            const float seg = std::min(spacing, height - h);
            tube(pos, up, seg, rCont, rCont * 0.96f, 1, std::max(4, p.radialSegments - 1), hf * 0.3f, (h + seg) / height * 0.3f, V3{0.27f, 0.19f, 0.14f});
            pos = add(pos, mul(up, seg)); h += seg; r = rCont * 0.96f; ++whorl;
        }
        foliage(pos, up, 0.6f);   // broto terminal
    }

    void lateral(V3 start, V3 dir, float r0, float length, int depth, bool cedar) {
        const float rEnd = r0 * 0.75f;
        tube(start, dir, length, r0, rEnd, 1, 4, 0.3f, 0.6f, V3{0.25f, 0.18f, 0.13f});
        const V3 end = add(start, mul(dir, length));
        if (depth >= 2 || rEnd < minRadius * 0.6f) { foliage(end, dir, length); return; }
        // sub-ramos em pares ao longo do ramo (cada um sai de um ponto com Murray local)
        const int pairs = 2;
        for (int k = 0; k < pairs; ++k) {
            const float f = 0.35f + 0.35f * static_cast<float>(k);
            const V3 at = add(start, mul(dir, length * f));
            const float rHere = r0 + (rEnd - r0) * f;
            Fork fk; fk.parentRadius = rHere;
            const float rSide = rHere * std::cbrt(0.18f), rMain = rHere * std::cbrt(1.0f - 2.0f * 0.18f);
            fk.childRadii = {rMain, rSide, rSide};
            m.forks.push_back(fk);
            for (int s = -1; s <= 1; s += 2) {
                V3 d = deflect(dir, 0.75f, static_cast<float>(s) * 1.5708f + rng.range(-0.2f, 0.2f));
                if (cedar) d = norm(add(d, V3{0, -0.35f, 0}));
                lateral(at, d, rSide, length * 0.42f * (1.0f - f * 0.4f), depth + 1, cedar);
            }
        }
        foliage(end, dir, length * 0.5f);
    }
};
}

const char* speciesName(Species s) noexcept {
    switch (s) { case Species::AlpinePine: return "Pinheiro alpino"; case Species::Cedar: return "Cedro"; case Species::Broadleaf: return "Folhosa"; }
    return "?";
}

TreeModel generateTree(const TreeParams& p) {
    TreeModel m; m.species = p.species; m.height = p.height;
    Builder b{m, p, Rng{p.seed * 2654435761U + 0x9E3779B9U}, 0.006f};
    const float r0 = std::max(0.08f, p.height * (p.species == Species::Broadleaf ? 0.022f : 0.018f));
    m.trunkRadius = r0;
    if (p.species == Species::Broadleaf) b.broadleaf({0, 0, 0}, {0, 1, 0}, r0, p.height * 0.36f, 0);
    else b.conifer({0, 0, 0}, p.height, r0);
    // dimensões reais da copa a partir das folhas
    float maxR = 0, maxY = 0;
    for (const auto& v : m.leaves) { maxR = std::max(maxR, std::sqrt(v.pos.x * v.pos.x + v.pos.z * v.pos.z)); maxY = std::max(maxY, v.pos.y); }
    m.crownRadius = maxR;
    m.height = std::max(maxY, p.height * 0.5f);
    return m;
}

GrassPatch generateGrassPatch(std::uint32_t blades, float size, std::uint32_t seed) {
    GrassPatch g; g.blades = blades;
    Rng rng{seed * 747796405U + 2891336453U};
    g.vertices.reserve(blades * 8U); g.indices.reserve(blades * 18U);
    for (std::uint32_t i = 0; i < blades; ++i) {
        const float x = rng.range(-0.5f, 0.5f) * size, z = rng.range(-0.5f, 0.5f) * size;
        const float h = rng.range(0.25f, 0.75f), w = rng.range(0.012f, 0.028f);
        const float az = rng.range(0.0f, 2.0f * kPi), bend = rng.range(0.15f, 0.6f);
        const V3 face{std::cos(az), 0, std::sin(az)}, lean{-std::sin(az), 0, std::cos(az)};
        const std::uint32_t base = static_cast<std::uint32_t>(g.vertices.size());
        for (int k = 0; k <= 3; ++k) {
            const float f = static_cast<float>(k) / 3.0f;
            const float y = h * f, off = bend * h * f * f;                                    // curvatura parabólica
            const V3 c{x + lean.x * off, y, z + lean.z * off};
            const float ww = w * (1.0f - 0.85f * f);
            const V3 n = norm(add(mul(face, 1.0f), V3{0, 0.6f, 0}));
            const V3 col{0.10f + 0.22f * f, 0.24f + 0.20f * f, 0.05f + 0.04f * f};             // base escura → ponta dourada
            for (int s = -1; s <= 1; s += 2) {
                Vertex v; v.pos = add(c, mul(face, 0.5f * ww * static_cast<float>(s))); v.normal = n;
                v.u = s < 0 ? 0.0f : 1.0f; v.v = f; v.r = col.x; v.g = col.y; v.b = col.z; v.sway = f * f;
                g.vertices.push_back(v);
            }
        }
        for (std::uint32_t k = 0; k < 3; ++k) {
            const std::uint32_t a = base + k * 2;
            g.indices.insert(g.indices.end(), {a, a + 2, a + 1, a + 1, a + 2, a + 3});
        }
    }
    return g;
}

double cantileverTipDeflection(double F, double L, double r, double E) noexcept {
    const double I = 3.14159265358979 * r * r * r * r / 4.0;
    return F * L * L * L / (3.0 * E * I);
}

WindLoad windOnTrunk(double v, double H, double r, double area, const WoodProperties& w) noexcept {
    WindLoad o;
    o.force = 0.5 * 1.225 * w.dragCoeff * area * v * v;          // arrasto aerodinâmico na copa
    const double L = H * 2.0 / 3.0;                               // centro de pressão da copa
    const double I = 3.14159265358979 * r * r * r * r / 4.0;
    o.deflection = cantileverTipDeflection(o.force, L, r, w.youngModulusPa);
    o.bendAngleRad = std::atan(o.force * L * L / (2.0 * w.youngModulusPa * I));   // inclinação na ponta θ = F L²/(2EI)
    o.stressPa = o.force * L * r / I;                              // σ = M c / I
    o.snaps = o.stressPa > w.modulusOfRupturePa;
    return o;
}

} // namespace girassol::bot
