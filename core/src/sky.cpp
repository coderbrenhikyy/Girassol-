// Projeto Girassol — sky.cpp: modelo de céu procedural compartilhado (Filament skybox/IBL, testes, ferramentas).
// RGB linear relativo (1.0 ≈ céu azul de meio-dia). Gradiente Rayleigh/Mie simplificado, crepúsculo, nuvens, sol,
// lua e estrelas. Sem estado e sem alocação além dos vetores devolvidos.
#include "girassol/graphics.hpp"
#include "girassol/GirassolAstronomy.hpp"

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
inline Vec3f sunDirection(const SunState& s) { return s.ephemeris ? s.sunDir : (s.moon ? Vec3f{-s.dir.x, -s.dir.y, -s.dir.z} : s.dir); }
// densidade da camada de cúmulos na direção d (mesma fórmula do skyRadiance: estrelas e Via Láctea somem atrás dela)
float cloudLayerDensity(Vec3f d, float cc) {
    if (d.y <= 0.0f || cc <= 0.02f) return 0.0f;
    const float k2 = 1.0f / (d.y + 0.06f);
    const float n = cloudFbm(d.x * k2 * 1.6f + 31.0f, d.z * k2 * 1.6f + 17.0f);
    const float cover = 0.25f + 0.65f * cc;
    return std::clamp(sstep(1.0f - cover - 0.12f, 1.0f - cover + 0.18f, n) * sstep(0.0f, 0.18f, d.y) * (0.75f + 0.25f * cc), 0.0f, 1.0f);
}
inline float sunElev(const SunState& s) { return s.elevation; }   // altitude (seno) do SOL, mesmo abaixo do horizonte
}

SkySample skyHorizon(const SunState& sun, float cloudCover, float humidity) {
    const float el = sunElev(sun);
    const float dayF = sstep(-0.14f, 0.25f, el);
    const float twi = std::exp(-std::pow(el / 0.16f, 2.0f));
    const float moonSky = sun.ephemeris ? sstep(-2.0f, 12.0f, sun.moonAltDeg) * sun.moonIllum : 1.0f;
    const float nk = mixf(0.22f, 1.0f, moonSky);
    float r = mixf(0.012f * nk, 0.66f, dayF), g = mixf(0.018f * nk, 0.77f, dayF), b = mixf(0.040f * nk, 0.92f, dayF);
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
    // noite: o azul do céu noturno é luar espalhado; sem lua o céu é quase preto (airglow esverdeado tênue)
    const float moonSky = sun.ephemeris ? sstep(-2.0f, 12.0f, sun.moonAltDeg) * sun.moonIllum : 1.0f;
    const float nk = mixf(0.16f, 1.0f, moonSky);
    float zr = mixf(0.004f * nk, 0.09f, dayF), zg = mixf(0.008f * nk + 0.0006f * (1.0f - moonSky), 0.27f, dayF), zb = mixf(0.024f * nk, 0.78f, dayF);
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
    if (sun.ephemeris) {
        // Lua real: disco (para os reflexos/IBL; o disco nítido é um billboard no renderizador) e halo de espalhamento
        if (sun.moonAltDeg > -1.5f && sun.moonIllum > 0.005f) {
            const float cm = d.x * sun.moonDir.x + d.y * sun.moonDir.y + d.z * sun.moonDir.z;
            const float mvis = (1.0f - 0.9f * cc);
            const float disc = spow(cm, 26000.0f) * 0.6f * sun.moonIllum;   // só para reflexos; o disco nítido é o billboard
            const float halo = (spow(cm, 900.0f) * 0.05f + spow(cm, 40.0f) * 0.004f * (0.5f + std::clamp(humidity, 0.0f, 1.0f))) * sun.moonIllum * nightF;
            c.r += (disc + halo) * mvis * 0.95f; c.g += (disc + halo) * mvis; c.b += (disc + halo) * mvis * 1.06f;
        }
    } else if (nightF > 0.01f) {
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

std::vector<float> skyCubemap(int size, const SunState& sun, float cloudCover, float humidity, bool irradiance, const SkyAstro* astro) {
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
    const float nightF = 1.0f - sstep(-0.18f, 0.02f, sun.elevation);
    const bool mwOn = astro && astro->valid && !irradiance && nightF > 0.01f && astro->milkyWayGain > 0.01f;
    const float mwGain = mwOn ? nightF * astro->milkyWayGain : 0.0f;
    std::size_t o = 0;
    for (int face = 0; face < 6; ++face)
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const float u = 2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(size) - 1.0f;
                const float v = 2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(size) - 1.0f;
                const Vec3f d = faceDir(face, u, v);
                if (!irradiance) {
                    SkySample s = skyRadiance(d, sun, cloudCover, humidity);
                    if (mwOn && d.y > -0.05f) {   // Via Láctea + Nuvens de Magalhães (céu escuro, atrás das nuvens)
                        const float* M = astro->toGalactic;
                        const float gx = M[0] * d.x + M[1] * d.y + M[2] * d.z, gy = M[3] * d.x + M[4] * d.y + M[5] * d.z, gz = M[6] * d.x + M[7] * d.y + M[8] * d.z;
                        const double l = std::atan2(static_cast<double>(gy), static_cast<double>(gx)) * 57.29577951308232;
                        const double b = std::asin(std::clamp(static_cast<double>(gz), -1.0, 1.0)) * 57.29577951308232;
                        float mw = static_cast<float>(astro::milkyWayDisk(l, b));
                        auto near = [&](Vec3f c, float rDeg) { const float k = d.x * c.x + d.y * c.y + d.z * c.z; const float ang = std::acos(std::clamp(k, -1.0f, 1.0f)) * 57.29578f; return std::exp(-(ang / rDeg) * (ang / rDeg)); };
                        mw *= 1.0f - 0.75f * near(astro->coalsack, 3.2f);
                        mw += 0.55f * near(astro->lmc, 4.2f) + 0.32f * near(astro->smc, 2.2f);
                        const float k = mw * mwGain * (1.0f - cloudLayerDensity(d, cloudCover)) * sstep(-0.05f, 0.12f, d.y);
                        s.r += k * 0.026f; s.g += k * 0.025f; s.b += k * 0.024f;
                    }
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
    // estrelas e planetas: cada ponto é espalhado (bilinear, fluxo conservado) nos 4 texels vizinhos da sua face
    if (astro && astro->valid && astro->splatPoints && !irradiance && nightF > 0.01f) {
        for (const SkyPoint& p : astro->points) {
            const Vec3f d = p.dir;
            if (d.y < -0.02f) continue;
            const float att = nightF * (1.0f - cloudLayerDensity(d, cloudCover)) * sstep(-0.02f, 0.03f, d.y)
                            * static_cast<float>(std::pow(10.0, -0.4 * p.mag)) * 0.55f * p.fade;
            if (att <= 1e-5f) continue;
            const float ax = std::fabs(d.x), ay = std::fabs(d.y), az = std::fabs(d.z);
            int face; float u, v;
            if (ax >= ay && ax >= az) { face = d.x > 0 ? 0 : 1; u = d.x > 0 ? -d.z / ax : d.z / ax; v = -d.y / ax; }
            else if (ay >= az) { face = d.y > 0 ? 2 : 3; u = d.x / ay; v = d.y > 0 ? d.z / ay : -d.z / ay; }
            else { face = d.z > 0 ? 4 : 5; u = d.z > 0 ? d.x / az : -d.x / az; v = -d.y / az; }
            const float fx = (u + 1.0f) * 0.5f * static_cast<float>(size) - 0.5f, fy = (v + 1.0f) * 0.5f * static_cast<float>(size) - 0.5f;
            const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
            const float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
            for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
                const int xx = std::clamp(x0 + i, 0, size - 1), yy = std::clamp(y0 + j, 0, size - 1);
                const float w = (i ? tx : 1.0f - tx) * (j ? ty : 1.0f - ty) * att;
                const std::size_t k = ((static_cast<std::size_t>(face) * static_cast<std::size_t>(size) + static_cast<std::size_t>(yy)) * static_cast<std::size_t>(size) + static_cast<std::size_t>(xx)) * 3U;
                out[k] += p.r * w; out[k + 1] += p.g * w; out[k + 2] += p.b * w;
            }
        }
    }
    return out;
}

float skyCloudDensity(Vec3f d, float cloudCover) { return cloudLayerDensity(d, cloudCover); }

SunState sunMoonLight(double jdUT, double latDeg, double lonDeg, float cloudCover, bool mirrorNS) {
    const astro::SkyNow k = astro::skyNow(jdUT, latDeg, lonDeg);
    SunState s;
    s.ephemeris = true;
    auto toV = [&](const astro::Hz& h) { const astro::V3 v = astro::dirFromHz(h.az, h.alt, mirrorNS); return Vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; };
    s.sunDir = toV(k.sun);
    s.moonDir = toV(k.moon);
    s.moonIllum = static_cast<float>(k.phase.illuminated);
    s.moonSemiDeg = static_cast<float>(k.phase.semidiameterDeg);
    s.moonAltDeg = static_cast<float>(k.moon.alt);
    s.elevation = s.sunDir.y;
    const float cc = std::clamp(cloudCover, 0.0f, 1.0f);
    if (k.sun.alt > -1.5) {
        const astro::SunLight sl = astro::sunLight(k.sun.alt);
        s.dir = s.sunDir;
        s.r = sl.r; s.g = sl.g; s.b = sl.b;
        s.lux = static_cast<float>(sl.dniLux) * (1.0f - 0.8f * cc) * sstep(-1.5f, 1.0f, static_cast<float>(k.sun.alt));
    } else {
        // noite: luar proporcional à iluminância real (fase + distância + extinção), na escala de exposição noturna do
        // app (lua cheia alta ≈ 1800); sem lua no céu, luz das estrelas/airglow (~1/200 da lua cheia), vinda do zênite
        s.moon = true;
        s.r = 0.55f; s.g = 0.66f; s.b = 1.0f;
        if (k.moon.alt > 0.0) {
            s.dir = s.moonDir;
            s.lux = static_cast<float>(1800.0 * std::min(k.moonLuxGround / 0.26, 1.3)) * (1.0f - 0.7f * cc) + 10.0f;
        } else {
            s.dir = Vec3f{0.0f, 1.0f, 0.0f};
            s.lux = 10.0f * (1.0f - 0.5f * cc);
        }
    }
    return s;
}

SkyAstro buildSkyAstro(double jdUT, double latDeg, double lonDeg, bool mirrorNS) {
    SkyAstro a;
    const astro::SkyNow k = astro::skyNow(jdUT, latDeg, lonDeg);
    a.valid = true;
    a.limitingMag = static_cast<float>(k.limitingMag);
    a.milkyWayGain = std::clamp((a.limitingMag - 3.8f) / 2.7f, 0.0f, 1.0f);
    const double jdTT = jdUT + astro::kDeltaTSeconds / 86400.0;
    auto toV = [&](const astro::Hz& h) { const astro::V3 v = astro::dirFromHz(h.az, h.alt, mirrorNS); return Vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; };
    auto addPoint = [&](double ra, double dec, double vmag, float cr, float cg, float cb, bool precess) {
        const astro::Eq e = precess ? astro::precessFromJ2000(ra, dec, jdTT) : astro::Eq{ra, dec, 0.0};
        const astro::Hz h = astro::horizontal(astro::Eq{e.ra, e.dec, 0.0}, jdUT, latDeg, lonDeg, true);
        if (h.alt < -1.0) return;
        const double X = astro::sunLight(std::max(h.alt, 0.0)).airmass;
        const double m = vmag + 0.25 * X;                                  // extinção: 0,25 mag por massa de ar
        if (m > a.limitingMag + 0.5) return;
        const float fade = sstep(a.limitingMag + 0.5f, a.limitingMag - 0.5f, static_cast<float>(m));
        a.points.push_back(SkyPoint{toV(h), cr, cg, cb, static_cast<float>(m), fade, static_cast<float>(h.alt)});
    };
    for (const auto* list : {&astro::brightStars(), &astro::faintStars()})
        for (const auto& st : *list) {
            float r, g, b; astro::bvToRgb(st.bv, r, g, b);
            // o olho vê as cores das estrelas bem dessaturadas
            addPoint(st.raDeg, st.decDeg, st.vmag, mixf(1.0f, r, 0.55f), mixf(1.0f, g, 0.55f), mixf(1.0f, b, 0.55f), true);
        }
    for (const auto& p : astro::planets(jdUT)) addPoint(p.eq.ra, p.eq.dec, p.magnitude, p.r, p.g, p.b, false);
    // direção do renderizador → ENU → equatorial de data → galáctico (J2000; a precessão de ~0,4° é desprezível aqui)
    const double ph = latDeg * astro::kDeg, L = k.lstDeg * astro::kDeg, sz = mirrorNS ? 1.0 : -1.0;
    const double E[3][3] = {{-std::sin(L), -std::sin(ph) * std::cos(L), std::cos(ph) * std::cos(L)},
                            {std::cos(L), -std::sin(ph) * std::sin(L), std::cos(ph) * std::sin(L)},
                            {0.0, std::cos(ph), std::sin(ph)}};
    const double F[3][3] = {{1, 0, 0}, {0, 0, sz}, {0, 1, 0}};   // (x, y, z) → (leste, norte, cima)
    const double G[3][3] = {{-0.0548755604, -0.8734370902, -0.4838350155},
                            {0.4941094279, -0.4448296300, 0.7469822445},
                            {-0.8676661490, -0.1980763734, 0.4559837762}};
    double EF[3][3], M[3][3];
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { EF[i][j] = 0; for (int q = 0; q < 3; ++q) EF[i][j] += E[i][q] * F[q][j]; }
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { M[i][j] = 0; for (int q = 0; q < 3; ++q) M[i][j] += G[i][q] * EF[q][j]; }
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) a.toGalactic[i * 3 + j] = static_cast<float>(M[i][j]);
    auto dirOf = [&](double ra, double dec) { return toV(astro::horizontal(astro::Eq{ra, dec, 0.0}, jdUT, latDeg, lonDeg, false)); };
    a.lmc = dirOf(80.9, -69.76); a.smc = dirOf(13.2, -72.8); a.coalsack = dirOf(192.8, -62.8);
    return a;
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
