// Projeto Girassol — sky.cpp: modelo de céu procedural compartilhado (Filament skybox/IBL, testes, ferramentas).
// RGB linear relativo (1.0 ≈ céu azul de meio-dia). Gradiente Rayleigh/Mie simplificado, crepúsculo, nuvens, sol,
// lua e estrelas. Sem estado e sem alocação além dos vetores devolvidos.
#include "girassol/graphics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace girassol::gfx {
namespace {
inline float sstep(float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline std::uint32_t h32(std::uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
inline float spow(float x, float e) { return std::pow(std::max(x, 0.0f), e); }
float vhash(int x, int y) { std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393U + static_cast<std::uint32_t>(y) * 668265263U; h = (h ^ (h >> 13)) * 1274126177U; return static_cast<float>((h ^ (h >> 16)) & 0xFFFFU) / 65535.0f; }
float vnoise(float x, float y) {
    const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(xi), fy = y - static_cast<float>(yi);
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = vhash(xi, yi), b = vhash(xi + 1, yi), c = vhash(xi, yi + 1), d = vhash(xi + 1, yi + 1);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}
float cloudFbm(float x, float y) { float s = 0, a = 0.5f; for (int i = 0; i < 5; ++i) { s += a * vnoise(x, y); x = x * 2.02f + 13.1f; y = y * 2.02f + 7.7f; a *= 0.5f; } return s / 0.96875f; }
}

SunState sunForHour(double hour, double dayOfYear, double latitudeDeg, float cloudCover) {
    constexpr double kPi = 3.14159265358979323846;
    const double decl = -23.44 * kPi / 180.0 * std::cos(2.0 * kPi * (dayOfYear + 10.0) / 365.0);
    const double lat = latitudeDeg * kPi / 180.0;
    const double ha = (hour - 12.0) * 15.0 * kPi / 180.0;
    const double sinAlt = std::clamp(std::sin(lat) * std::sin(decl) + std::cos(lat) * std::cos(decl) * std::cos(ha), -1.0, 1.0);
    const double cosAlt = std::sqrt(std::max(0.0, 1.0 - sinAlt * sinAlt));
    double cosAz = cosAlt > 1e-6 ? (std::sin(decl) - std::sin(lat) * sinAlt) / (std::cos(lat) * cosAlt + 1e-12) : 0.0;
    cosAz = std::clamp(cosAz, -1.0, 1.0);
    double az = std::acos(cosAz);          // 0 = norte, π = sul
    if (ha > 0) az = 2.0 * kPi - az;       // tarde: oeste
    SunState s;
    s.dir = {static_cast<float>(std::sin(az) * cosAlt), static_cast<float>(sinAlt), static_cast<float>(-std::cos(az) * cosAlt)};
    s.elevation = static_cast<float>(sinAlt);
    const float el = s.elevation, cc = std::clamp(cloudCover, 0.0f, 1.0f);
    const float day = sstep(-0.02f, 0.30f, el);
    const float warm = 1.0f - sstep(0.0f, 0.45f, el);
    s.r = 1.0f; s.g = mixf(0.97f, 0.58f, warm); s.b = mixf(0.90f, 0.30f, warm);
    s.lux = 110000.0f * day * (1.0f - 0.8f * cc);
    if (el < -0.03f) {                     // noite: luar vindo da direção oposta ao sol, fraco e azulado
        s.moon = true;
        s.dir = {-s.dir.x, -s.dir.y, -s.dir.z};
        s.lux = 1800.0f * (1.0f - 0.7f * cc);
        s.r = 0.55f; s.g = 0.66f; s.b = 1.0f;
    }
    return s;
}

namespace {
inline Vec3f sunDirection(const SunState& s) { return s.moon ? Vec3f{-s.dir.x, -s.dir.y, -s.dir.z} : s.dir; }
inline float sunElev(const SunState& s) { return s.elevation; }   // altitude (seno) do SOL, mesmo abaixo do horizonte
}

SkySample skyHorizon(const SunState& sun, float cloudCover, float humidity) {
    const float el = sunElev(sun);
    const float dayF = sstep(-0.14f, 0.25f, el);
    const float twi = std::exp(-std::pow(el / 0.16f, 2.0f));
    float r = mixf(0.012f, 0.66f, dayF), g = mixf(0.018f, 0.77f, dayF), b = mixf(0.040f, 0.92f, dayF);
    const float tw = 0.75f * twi * dayF;
    r = mixf(r, 1.00f, tw); g = mixf(g, 0.52f, tw); b = mixf(b, 0.26f, tw);
    const float grey = mixf(0.02f, 0.62f, dayF);
    const float c = std::clamp(cloudCover, 0.0f, 1.0f) * 0.85f + 0.075f * std::clamp(humidity, 0.0f, 1.0f);
    return {mixf(r, grey, c), mixf(g, grey, c), mixf(b, grey * 1.02f, c)};
}

SkySample skyRadiance(Vec3f d, const SunState& sun, float cloudCover, float humidity) {
    const float el = sunElev(sun);
    const float dayF = sstep(-0.14f, 0.25f, el);
    const float twi = std::exp(-std::pow(el / 0.16f, 2.0f));
    const float cc = std::clamp(cloudCover, 0.0f, 1.0f);
    const SkySample hz = skyHorizon(sun, cc, humidity);
    const float grey = mixf(0.02f, 0.55f, dayF);
    float zr = mixf(0.004f, 0.09f, dayF), zg = mixf(0.008f, 0.27f, dayF), zb = mixf(0.024f, 0.78f, dayF);
    zr = mixf(zr, grey, cc * 0.45f); zg = mixf(zg, grey, cc * 0.45f); zb = mixf(zb, grey * 1.04f, cc * 0.45f);   // o resto da cobertura vem da camada de nuvens abaixo
    const float t = std::clamp(d.y, 0.0f, 1.0f);
    const float k = std::pow(t, 0.45f);
    SkySample c{mixf(hz.r, zr, k), mixf(hz.g, zg, k), mixf(hz.b, zb, k)};
    const Vec3f sd = sunDirection(sun);
    const float cosS = d.x * sd.x + d.y * sd.y + d.z * sd.z;
    const float warmSide = spow(cosS, 3.0f) * twi * dayF * (1.0f - 0.6f * t) * (1.0f - cc);
    c.r += 0.55f * warmSide; c.g += 0.22f * warmSide; c.b += 0.05f * warmSide;
    const float vis = (1.0f - 0.92f * cc) * sstep(-0.06f, 0.02f, el);
    if (vis > 0.0f) {
        const float disc = spow(cosS, 2000.0f) * 3.5f + spow(cosS, 60.0f) * 0.35f + spow(cosS, 6.0f) * 0.06f;
        c.r += disc * vis * sun.r; c.g += disc * vis * std::min(sun.g + 0.04f, 1.0f); c.b += disc * vis * std::min(sun.b + 0.08f, 1.0f);
    }
    const float nightF = 1.0f - sstep(-0.18f, 0.02f, el);
    if (nightF > 0.01f) {
        const float moon = nightF * (1.0f - cc) * spow(-cosS, 1400.0f) * 3.0f;
        c.r += moon; c.g += moon * 1.03f; c.b += moon * 1.1f;
        const auto qx = static_cast<std::int32_t>(std::floor(d.x * 90.0f)), qy = static_cast<std::int32_t>(std::floor(d.y * 90.0f)),
                   qz = static_cast<std::int32_t>(std::floor(d.z * 90.0f));
        const std::uint32_t hh = h32(static_cast<std::uint32_t>(qx) * 73856093U ^ static_cast<std::uint32_t>(qy) * 19349663U ^ static_cast<std::uint32_t>(qz) * 83492791U);
        if ((hh & 0xFFU) == 0U && d.y > 0.02f) {
            const float m = 0.25f + 0.75f * static_cast<float>((hh >> 10) & 0xFFU) / 255.0f;
            const float s = nightF * (1.0f - cc) * m * 0.3f;   // estrelas tênues: um texel do cubemap ocupa vários pixels
            c.r += s; c.g += s; c.b += s * 1.05f;
        }
    }
    // camada de nuvens cúmulos: fBm projetado num plano a ~2 km, cobertura = cloudCover, iluminada pelo sol
    if (d.y > 0.0f && cc > 0.02f) {
        const float k2 = 1.0f / (d.y + 0.06f);
        const float u = d.x * k2 * 1.6f + 31.0f, w = d.z * k2 * 1.6f + 17.0f;
        const float n = cloudFbm(u, w);
        const float cover = 0.25f + 0.65f * cc;                      // fração do céu coberta
        const float dens = sstep(1.0f - cover - 0.12f, 1.0f - cover + 0.18f, n) * sstep(0.0f, 0.18f, d.y);
        if (dens > 0.0f) {
            const float lit = mixf(0.015f, 0.95f, dayF) * (1.0f - 0.55f * cc);                 // nuvens densas escurecem
            const float silver = spow(cosS, 8.0f) * 0.8f * dayF * (1.0f - cc);                 // borda prateada perto do sol
            const float base = lit * (0.72f + 0.28f * n) + silver;
            const float wr = 1.0f + 0.25f * twi * dayF, wg = 1.0f - 0.05f * twi * dayF, wb = 1.0f - 0.25f * twi * dayF;   // crepúsculo dourado
            const float a = std::clamp(dens * (0.75f + 0.25f * cc), 0.0f, 1.0f);
            c = {mixf(c.r, base * wr, a), mixf(c.g, base * wg, a), mixf(c.b, base * wb * 1.03f, a)};
        }
    }
    if (d.y < 0.0f) {                      // abaixo do horizonte: solo difuso escuro
        const float f = sstep(0.0f, -0.35f, d.y);
        const float gl = mixf(0.012f, 0.20f, dayF) * (1.0f - 0.4f * cc);
        c = {mixf(c.r, gl * 0.95f, f), mixf(c.g, gl * 0.90f, f), mixf(c.b, gl * 0.78f, f)};
    }
    return c;
}

namespace {
Vec3f faceDir(int face, float u, float v) {   // u,v ∈ [-1,1]; v cresce para baixo na imagem (convenção OpenGL)
    Vec3f d;
    switch (face) {
        case 0: d = {1.0f, -v, -u}; break;
        case 1: d = {-1.0f, -v, u}; break;
        case 2: d = {u, 1.0f, v}; break;
        case 3: d = {u, -1.0f, -v}; break;
        case 4: d = {u, -v, 1.0f}; break;
        default: d = {-u, -v, -1.0f}; break;
    }
    const float l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    return {d.x / l, d.y / l, d.z / l};
}
}

std::vector<float> skyCubemap(int size, const SunState& sun, float cloudCover, float humidity, bool irradiance) {
    size = std::clamp(size, 2, 256);
    std::vector<float> out(static_cast<std::size_t>(6) * static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 3U);
    std::vector<Vec3f> dirs; std::vector<SkySample> rad;
    if (irradiance) {   // espiral de Fibonacci sobre a esfera → convolução com o lóbulo de cosseno (a luz do SUN já é direta)
        constexpr int N = 256;
        for (int i = 0; i < N; ++i) {
            const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(N);
            const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
            const float phi = 2.399963229728653f * static_cast<float>(i);
            const Vec3f d{r * std::cos(phi), y, r * std::sin(phi)};
            dirs.push_back(d);
            SkySample s = skyRadiance(d, sun, cloudCover, humidity);
            s.r = std::min(s.r, 1.5f); s.g = std::min(s.g, 1.5f); s.b = std::min(s.b, 1.5f);
            rad.push_back(s);
        }
    }
    std::size_t o = 0;
    for (int face = 0; face < 6; ++face)
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const float u = 2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(size) - 1.0f;
                const float v = 2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(size) - 1.0f;
                const Vec3f d = faceDir(face, u, v);
                if (!irradiance) {
                    const SkySample s = skyRadiance(d, sun, cloudCover, humidity);
                    out[o++] = s.r; out[o++] = s.g; out[o++] = s.b;
                } else {
                    double ar = 0, ag = 0, ab = 0, wsum = 0;
                    for (std::size_t i = 0; i < dirs.size(); ++i) {
                        const float c = d.x * dirs[i].x + d.y * dirs[i].y + d.z * dirs[i].z;
                        if (c <= 0.0f) continue;
                        ar += static_cast<double>(rad[i].r) * c; ag += static_cast<double>(rad[i].g) * c; ab += static_cast<double>(rad[i].b) * c; wsum += c;
                    }
                    const double inv = wsum > 0 ? 1.0 / wsum : 0.0;   // média ponderada por cosseno = E/π
                    out[o++] = static_cast<float>(ar * inv); out[o++] = static_cast<float>(ag * inv); out[o++] = static_cast<float>(ab * inv);
                }
            }
    return out;
}
} // namespace girassol::gfx

namespace girassol::gfx {
SkySample waterTransmittance(double L) noexcept {
    L = std::max(0.0, L);
    return {static_cast<float>(std::exp(-0.45 * L)), static_cast<float>(std::exp(-0.065 * L)), static_cast<float>(std::exp(-0.028 * L))};
}

ContinentalTier continentalTierForRam(double ramGb, bool throttled) {
    ContinentalTier t;
    if (ramGb < 6.0) {          // 4 GB — ex.: Moto G62 5G / Adreno 619
        t.name = "4 GB"; t.maxLodLevel = 13; t.meshStride = 2; t.lodRange = 1.15; t.instanceBudget = 65000; t.volumetricSteps = 28; t.pomSteps = 6;
        t.shadowMapSize = 1024; t.shadowCascades = 2; t.ssr = false; t.gtao = false; t.contactShadows = false; t.dynResMin = 0.60f; t.dynResMax = 0.85f;
        t.treeNear = 60.0f; t.treeFar = 350.0f; t.grassRadius = 60.0f; t.bladesPerPatch = 120; t.maxNodes = 280;
    } else if (ramGb < 11.0) {  // 8 GB — Exynos/Mali
        t.name = "8 GB"; t.maxLodLevel = 14; t.meshStride = 1; t.lodRange = 1.25; t.maxNodes = 420; t.instanceBudget = 260000; t.volumetricSteps = 56; t.pomSteps = 16;
        t.shadowMapSize = 2048; t.shadowCascades = 3; t.ssr = true; t.gtao = true; t.contactShadows = true; t.taa = true; t.dynResMin = 0.80f; t.dynResMax = 1.0f;
        t.treeNear = 140.0f; t.treeFar = 700.0f; t.grassRadius = 140.0f; t.bladesPerPatch = 260;
    } else {                    // 12 GB+ — Dimensity/Immortalis
        t.name = "12 GB+"; t.maxLodLevel = 15; t.meshStride = 1; t.lodRange = 1.5; t.maxNodes = 600; t.instanceBudget = 850000; t.volumetricSteps = 96; t.pomSteps = 32;
        t.shadowMapSize = 4096; t.shadowCascades = 4; t.ssr = true; t.gtao = true; t.contactShadows = true; t.taa = true; t.dynResMin = 0.95f; t.dynResMax = 1.0f;
        t.treeNear = 250.0f; t.treeFar = 1200.0f; t.grassRadius = 140.0f; t.bladesPerPatch = 420;
    }
    // SSR e resolução dinâmica são exclusivos (no Filament 1.81 o SSR reprojeta o histórico com a escala errada quando ela
    // muda: reflexos de outras partes da tela no chão molhado). Sem aquecimento os perfis 8/12 GB usam SSR em resolução
    // cheia; aquecido (throttled), o SSR desliga e a resolução dinâmica na faixa do perfil assume.
    if (throttled) { t.dynResMin *= 0.85f; t.volumetricSteps = t.volumetricSteps * 2 / 3; t.instanceBudget = t.instanceBudget * 2 / 3; t.ssr = false; }
    return t;
}
} // namespace girassol::gfx
