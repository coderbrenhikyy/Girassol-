// Projeto Girassol — japan_world.cpp: geografia continental procedural (double) e quadtree CDLOD restrita.
#include "girassol/GirassolJapanWorldScale.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace girassol::japan {
namespace {
constexpr double kPi = 3.14159265358979323846;
inline double smoothstep(double a, double b, double x) { const double t = std::clamp((x - a) / (b - a), 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }
inline double bump(double x, double a, double b, double soft) { return smoothstep(a - soft, a + soft, x) * (1.0 - smoothstep(b - soft, b + soft, x)); }
inline std::uint32_t mix32(std::uint32_t h) { h ^= h >> 16; h *= 0x7feb352dU; h ^= h >> 15; h *= 0x846ca68bU; h ^= h >> 16; return h; }
inline double hypot2(double x, double y) { return std::sqrt(x * x + y * y); }
// Pontos de controle do arco (SO → NE), inspirados na curvatura de Honshu.
constexpr double kCtrl[][2] = {{340.5e3, 437.8e3}, {649.9e3, 710.8e3}, {941.1e3, 892.8e3}, {1159.5e3, 1202.2e3}};   // arco ≈ 1.135 km + pontas ≈ 1.450 km
constexpr double kBaseHalfWidth = 135e3;
constexpr double kSouthBasinY = 450e3;      // abaixo disso: bacia tropical (furacões)
}

const char* biomeName(Biome b) noexcept {
    switch (b) {
        case Biome::DeepOcean: return "Oceano profundo";
        case Biome::SouthTropicalSea: return "Mar tropical do sul";
        case Biome::Shelf: return "Plataforma continental";
        case Biome::ShallowBay: return "Baía rasa";
        case Biome::Beach: return "Praia";
        case Biome::CorridorPlain: return "Planície do corredor central";
        case Biome::ForestHills: return "Colinas florestadas";
        case Biome::Alpine: return "Cordilheira alpina";
        case Biome::Volcanic: return "Vulcão";
        case Biome::Lake: return "Lago";
    }
    return "?";
}

JapanWorld::JapanWorld(std::uint64_t seed) : seed_(seed) {
    buildSpine();
    buildDistanceField();
    // Fuji: no arco em t = 0,68, deslocado 40 km para o sul (lado do Pacífico)
    const D3 f = spinePoint(0.68);
    fujiX_ = f.x + 25e3; fujiY_ = f.y - 32e3;
    // ilhotas do arquipélago (x, y, raio)
    const double isl[][3] = {{231e3, 374e3, 22e3}, {450e3, 310e3, 16e3}, {759e3, 583e3, 14e3}, {1278e3, 1366e3, 28e3},
                             {1050e3, 765e3, 12e3}, {577e3, 893e3, 17e3}};
    for (const auto& i : isl) islets_.push_back({i[0], i[1], i[2]});
    calibrateArea();
    // lagos: caldeira vulcânica (t=0,22) e lagos glaciais na cordilheira norte (t=0,74..0,9)
    auto addLake = [&](double t, double off, double radius, double depth, bool volcanic) {
        const D3 p = spinePoint(t);
        const double x = p.x + off, y = p.y - off * 0.4;
        lakes_.push_back({x, y, radius, 0.0, depth, volcanic});
        Lake& L = lakes_.back();
        L.surface = -1e9;   // ainda sem lago: avalia o terreno bruto
        double minRim = 1e9;
        for (int k = 0; k < 24; ++k) {
            const double a = 2.0 * kPi * k / 24.0;
            minRim = std::min(minRim, elevation(x + std::cos(a) * radius * 1.3, y + std::sin(a) * radius * 1.3, 200.0));
        }
        L.surface = std::max(minRim - 25.0, 5.0);
    };
    addLake(0.22, 0.0, 5200.0, 260.0, true);
    addLake(0.76, -18e3, 3800.0, 90.0, false);
    addLake(0.81, 12e3, 2600.0, 60.0, false);
    addLake(0.86, -6e3, 4400.0, 110.0, false);
    addLake(0.50, 30e3, 7000.0, 18.0, false);   // lago grande raso na planície (trombas sobre lago)
}

void JapanWorld::buildSpine() {
    // Catmull-Rom por 4 pontos (extremos extrapolados), 400 amostras
    auto P = [](int i) -> D3 {
        if (i < 0) return {2 * kCtrl[0][0] - kCtrl[1][0], 2 * kCtrl[0][1] - kCtrl[1][1], 0};
        if (i > 3) return {2 * kCtrl[3][0] - kCtrl[2][0], 2 * kCtrl[3][1] - kCtrl[2][1], 0};
        return {kCtrl[i][0], kCtrl[i][1], 0};
    };
    for (int seg = 0; seg < 3; ++seg)
        for (int k = 0; k < 134; ++k) {
            const double u = k / 134.0;
            const D3 p0 = P(seg - 1), p1 = P(seg), p2 = P(seg + 1), p3 = P(seg + 2);
            auto cr = [u](double a, double b, double c, double d) {
                return 0.5 * ((2 * b) + (-a + c) * u + (2 * a - 5 * b + 4 * c - d) * u * u + (-a + 3 * b - 3 * c + d) * u * u * u);
            };
            spine_.push_back({cr(p0.x, p1.x, p2.x, p3.x), cr(p0.y, p1.y, p2.y, p3.y), 0});
        }
    spine_.push_back({kCtrl[3][0], kCtrl[3][1], 0});
    spineS_.assign(spine_.size(), 0.0);
    for (std::size_t i = 1; i < spine_.size(); ++i) spineS_[i] = spineS_[i - 1] + hypot2(spine_[i].x - spine_[i - 1].x, spine_[i].y - spine_[i - 1].y);
    const double L = spineS_.back();
    for (double& s : spineS_) s /= L;
}

D3 JapanWorld::spinePoint(double t) const noexcept {
    t = std::clamp(t, 0.0, 1.0);
    const auto it = std::lower_bound(spineS_.begin(), spineS_.end(), t);
    const std::size_t i = static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, it - spineS_.begin()));
    const double a = spineS_[i - 1], b = spineS_[i];
    const double u = b > a ? (t - a) / (b - a) : 0.0;
    return {spine_[i - 1].x + (spine_[i].x - spine_[i - 1].x) * u, spine_[i - 1].y + (spine_[i].y - spine_[i - 1].y) * u, 0};
}

void JapanWorld::buildDistanceField() {
    distField_.assign(static_cast<std::size_t>(kField) * kField, 0.f);
    tField_.assign(distField_.size(), 0.f);
    const double cell = kDomainM / kField;
    for (int j = 0; j < kField; ++j)
        for (int i = 0; i < kField; ++i) {
            const double x = (i + 0.5) * cell, y = (j + 0.5) * cell;
            double best = 1e30, bt = 0;
            for (std::size_t k = 1; k < spine_.size(); ++k) {
                const double ax = spine_[k - 1].x, ay = spine_[k - 1].y, bx = spine_[k].x, by = spine_[k].y;
                const double vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
                const double u = std::clamp(((x - ax) * vx + (y - ay) * vy) / l2, 0.0, 1.0);
                const double dx = x - (ax + vx * u), dy = y - (ay + vy * u), d2 = dx * dx + dy * dy;
                if (d2 < best) { best = d2; bt = spineS_[k - 1] + (spineS_[k] - spineS_[k - 1]) * u; }
            }
            distField_[static_cast<std::size_t>(j) * kField + i] = static_cast<float>(std::sqrt(best));
            tField_[static_cast<std::size_t>(j) * kField + i] = static_cast<float>(bt);
        }
}

double JapanWorld::grad(double x, double y, std::uint32_t salt) const noexcept {
    const double fx0 = std::floor(x), fy0 = std::floor(y);
    const auto xi = static_cast<std::int64_t>(fx0), yi = static_cast<std::int64_t>(fy0);
    const double fx = x - fx0, fy = y - fy0;
    const std::uint32_t s = salt * 0x9E3779B9U ^ static_cast<std::uint32_t>(seed_) ^ static_cast<std::uint32_t>(seed_ >> 32);
    auto g = [&](std::int64_t ix, std::int64_t iy, double dx, double dy) {
        const std::uint32_t h = mix32(static_cast<std::uint32_t>(ix) * 0x8da6b343U ^ static_cast<std::uint32_t>(iy) * 0xd8163841U ^ s);
        const double a = (h & 0xFFFFU) * (2.0 * kPi / 65536.0);
        return std::cos(a) * dx + std::sin(a) * dy;
    };
    const double ux = fx * fx * fx * (fx * (fx * 6 - 15) + 10), uy = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
    const double n00 = g(xi, yi, fx, fy), n10 = g(xi + 1, yi, fx - 1, fy), n01 = g(xi, yi + 1, fx, fy - 1), n11 = g(xi + 1, yi + 1, fx - 1, fy - 1);
    return 1.41421356 * ((n00 + (n10 - n00) * ux) + ((n01 + (n11 - n01) * ux) - (n00 + (n10 - n00) * ux)) * uy);
}

double JapanWorld::fbm(double x, double y, double wl, int octaves, double minF, std::uint32_t salt) const noexcept {
    double s = 0, amp = 0.5;
    for (int o = 0; o < octaves; ++o, wl *= 0.5, amp *= 0.5) {
        if (minF > 0 && wl < 2.0 * minF) {   // oitavas abaixo da resolução são atenuadas suavemente (sem "pop")
            const double fade = std::clamp(wl / (2.0 * minF) * 2.0 - 1.0, 0.0, 1.0);
            if (fade <= 0) break;
            s += amp * fade * grad(x / wl, y / wl, salt + static_cast<std::uint32_t>(o) * 131U);
            break;
        }
        s += amp * grad(x / wl, y / wl, salt + static_cast<std::uint32_t>(o) * 131U);
    }
    return s;
}

double JapanWorld::ridged(double x, double y, double wl, int octaves, double minF, std::uint32_t salt) const noexcept {
    double s = 0, amp = 0.5, w = 1.0;
    for (int o = 0; o < octaves; ++o, wl *= 0.5, amp *= 0.5) {
        double fade = 1.0;
        if (minF > 0 && wl < 2.0 * minF) { fade = std::clamp(wl / (2.0 * minF) * 2.0 - 1.0, 0.0, 1.0); if (fade <= 0) break; }
        double r = 1.0 - std::fabs(grad(x / wl, y / wl, salt + static_cast<std::uint32_t>(o) * 977U));
        r *= r;
        r *= w;
        w = std::clamp(r * 2.0, 0.0, 1.0);
        s += amp * r * fade;
        if (fade < 1.0) break;
    }
    return s;   // ≈ [0, 1]
}

double JapanWorld::landness(double x, double y, double* tOut, double minF) const noexcept {
    // campo de distância ao arco (bilinear) → normalizado pela meia-largura variável
    const double cell = kDomainM / kField;
    const double fx = std::clamp(x / cell - 0.5, 0.0, kField - 1.001), fy = std::clamp(y / cell - 0.5, 0.0, kField - 1.001);
    const int i = static_cast<int>(fx), j = static_cast<int>(fy);
    const double ax = fx - i, ay = fy - j;
    auto at = [&](const std::vector<float>& f, int ii, int jj) { return static_cast<double>(f[static_cast<std::size_t>(jj) * kField + ii]); };
    double d = (at(distField_, i, j) * (1 - ax) + at(distField_, i + 1, j) * ax) * (1 - ay) + (at(distField_, i, j + 1) * (1 - ax) + at(distField_, i + 1, j + 1) * ax) * ay;
    const double t = (at(tField_, i, j) * (1 - ax) + at(tField_, i + 1, j) * ax) * (1 - ay) + (at(tField_, i, j + 1) * (1 - ax) + at(tField_, i + 1, j + 1) * ax) * ay;
    // fora do domínio: afasta (o oceano continua até o horizonte)
    const double ox = std::max({0.0, -x, x - kDomainM}), oy = std::max({0.0, -y, y - kDomainM});
    d += hypot2(ox, oy);
    if (tOut) *tOut = t;
    const double hw = kBaseHalfWidth * (1.0 + 0.16 * std::sin(2 * kPi * (1.7 * t + 0.15)) + 0.08 * std::sin(2 * kPi * (4.3 * t + 0.6)));
    double s = 1.0 - d / hw;
    // costa fractal: penínsulas, enseadas e recortes até ~1 km
    s += 0.30 * fbm(x, y, 260e3, 3, minF, 11) + 0.10 * fbm(x, y, 45e3, 4, minF, 12) + 0.025 * fbm(x, y, 6e3, 6, minF, 13);
    // baías rasas no litoral sul do corredor central (e uma no sudoeste)
    static constexpr double bays[][3] = {{0.30, 1.0, 55e3}, {0.43, 0.95, 70e3}, {0.53, 0.9, 62e3}, {0.61, 0.85, 48e3}};
    for (const auto& b : bays) {
        const D3 p = spinePoint(b[0]);
        // normal do arco apontando para o sudeste (lado do Pacífico)
        const D3 q = spinePoint(std::min(1.0, b[0] + 0.01));
        double nx = q.y - p.y, ny = -(q.x - p.x); const double nl = hypot2(nx, ny); nx /= nl; ny /= nl;
        const double cx = p.x + nx * hw * b[1], cy = p.y + ny * hw * b[1];
        const double r = hypot2(x - cx, y - cy) / b[2];
        s -= 0.55 * std::exp(-r * r);
    }
    return s;
}

double JapanWorld::elevation(double x, double y, double minF) const noexcept {
    double t = 0;
    double s0 = landness(x, y, &t, minF);
    double isl = -1e9;
    for (const auto& c : islets_) isl = std::max(isl, 1.0 - hypot2(x - c.x, y - c.y) / c.z + 0.15 * fbm(x, y, 9e3, 4, minF, 21));
    const double s = std::max(s0 - seaOffset_, isl * 0.6);
    double h;
    if (s <= 0.0) {
        // ── mar: baías rasas largas, plataforma, talude, bacia profunda (mais funda ao sul)
        const double dc = -s * kBaseHalfWidth;                      // distância aproximada à costa [m]
        const double south = 1.0 - smoothstep(kSouthBasinY - 150e3, kSouthBasinY + 250e3, y);
        const double corridor = bump(t, 0.28, 0.66, 0.05);
        const double shallowW = 18e3 + 42e3 * corridor;             // baías e estreitos do corredor: rasos e largos
        double depth;
        if (dc < shallowW) depth = 0.5 + 24.5 * std::pow(dc / shallowW, 1.25);
        else if (dc < shallowW + 45e3) depth = 25.0 + 175.0 * (dc - shallowW) / 45e3;
        else depth = 200.0 + (3800.0 + 1700.0 * south - 200.0) * smoothstep(0.0, 260e3, dc - shallowW - 45e3);
        depth *= std::min(1.0, dc / 150.0 + 0.002);                 // contínuo na linha de costa
        h = -depth + (depth > 30 ? 25.0 * fbm(x, y, 40e3, 4, minF, 31) : 0.25 * fbm(x, y, 400.0, 4, minF, 32));
        if (h > -0.05) h = -0.05;
    } else {
        // ── terra
        const double interior = smoothstep(0.02, 0.85, s);
        const double corridor = bump(t, 0.40, 0.63, 0.05);
        const double coast = 1.0 - std::exp(-s * 40.0);              // praia → planície costeira
        double base = 1.5 * coast + 40.0 * interior;
        const double hills = (70.0 + 300.0 * interior) * (0.55 + 0.45 * fbm(x, y, 25e3, 7, minF, 41)) * (1.0 - 0.8 * corridor);
        const double mm = smoothstep(0.22, 0.72, s) * (1.0 - 0.93 * corridor);
        const double R = ridged(x, y, 170e3, 12, minF, 42);
        const double hm = 3350.0 * mm * std::pow(std::max(R, 0.0), 1.45) * (0.65 + 0.35 * fbm(x, y, 420e3, 2, 0.0, 43));
        const double plain = 4.0 + 170.0 * interior * (0.5 + 0.5 * fbm(x, y, 60e3, 4, minF, 44));
        h = base + std::max(hills + hm, 0.0) * (1.0 - corridor) + plain * corridor * 0.6 + hills * corridor * 0.25;
        // relevo alpino: cristas e vales glaciais (7 km e 1,8 km) e bandas de paredões em estratos resistentes (degraus
        // de 70 m com espelho íngreme) — encostas típicas de 25–35° e paredões > 45° acima de ~900 m
        const double alp = mm * smoothstep(250.0, 1100.0, h);
        if (alp > 1e-3) {
            const double d1 = ridged(x, y, 7000.0, 6, minF, 47), d2 = ridged(x, y, 1800.0, 5, minF, 48);
            h += alp * (900.0 * (d1 - 0.35) + 220.0 * (d2 - 0.35));
            // estratos mergulham e ondulam (deformação por ruído de 2,5 km e 600 m): bandas irregulares, não terraços
            const double warp = 45.0 * fbm(x, y, 2500.0, 3, minF, 49) + 15.0 * fbm(x, y, 600.0, 2, minF, 50) + 0.004 * (x - y);
            const double stepM = 70.0, q = (h + warp) / stepM, fq = q - std::floor(q);
            const double terr = (std::floor(q) + smoothstep(0.50, 0.90, fq)) * stepM - warp;
            const double band = smoothstep(0.1, 0.6, 0.5 + 0.5 * fbm(x, y, 4000.0, 2, minF, 52));   // nem toda encosta tem estratos
            h += (terr - h) * 0.45 * alp * band * smoothstep(800.0, 1300.0, h);
        }
        h += 2.0 * fbm(x, y, 60.0, 7, minF, 45) * coast;              // micro-relevo (até ~0,5 m)
        h = std::min(h, 3600.0);
        // vulcão principal (Fuji): cone côncavo com cratera; borda = 3.776 m (máximo global)
        const double rf = hypot2(x - fujiX_, y - fujiY_), Rf = 38e3, rc = 400.0;
        if (rf < Rf) {
            double cone = rf >= rc ? kPeakM * std::pow((1.0 - rf / Rf) / (1.0 - rc / Rf), 1.7) : kPeakM - 150.0 * (1.0 - (rf / rc) * (rf / rc));
            if (rf >= rc) cone *= 1.0 + 0.012 * fbm(x, y, 2e3, 5, minF, 46) * smoothstep(rc, 3e3, rf);
            h = std::max(h, std::min(cone, kPeakM));
        }
    }
    // lagos: fundo parabólico; fora da linha d'água, margem natural escavada no terreno (praia de 3° com 40–120 m e
    // barranco de ~12° até reencontrar o relevo) — sem paredão — e piso mínimo de contenção (sem água "flutuando")
    for (const auto& L : lakes_) {
        if (L.surface < -1e8) continue;
        const double r = hypot2(x - L.x, y - L.y);
        if (r < L.radius) { h = std::min(h, L.surface - L.depth * (1.0 - (r / L.radius) * (r / L.radius))); continue; }
        const double dr = r - L.radius;
        if (dr > 3000.0) continue;
        const double beach = 40.0 + 80.0 * (0.5 + 0.5 * fbm(x, y, 900.0, 3, std::max(minF, 50.0), 61));
        const double bank = L.surface + 0.05 * dr + 0.21 * std::max(0.0, dr - beach);
        const double floor = L.surface + 0.03 * dr;   // sempre abaixo de `bank`: a água nunca transborda
        h = std::max(std::min(h, bank), floor);
    }
    return h;
}

double JapanWorld::waterSurface(double x, double y) const noexcept {
    for (const auto& L : lakes_) if (hypot2(x - L.x, y - L.y) < L.radius) return L.surface;
    return elevation(x, y, 500.0) < 0.0 ? 0.0 : std::numeric_limits<double>::quiet_NaN();
}

double JapanWorld::sstC(double x, double y) const noexcept {
    double sst = y < kSouthBasinY ? 31.5 - 3.0 * (y / kSouthBasinY) : 28.5 - 14.0 * (y - kSouthBasinY) / (kDomainM - kSouthBasinY);
    sst += 0.4 * fbm(x, y, 300e3, 2, 0.0, 51);
    const double e = elevation(x, y, 2000.0);
    if (e < 0 && e > -25) sst += 1.5;   // baías rasas aquecem mais
    return std::clamp(sst, 10.0, 31.5);
}

D3 JapanWorld::normal(double x, double y, double hh) const noexcept {
    const double ex = elevation(x + hh, y, hh * 0.5) - elevation(x - hh, y, hh * 0.5);
    const double ey = elevation(x, y + hh, hh * 0.5) - elevation(x, y - hh, hh * 0.5);
    D3 n{-ex / (2 * hh), -ey / (2 * hh), 1.0};
    const double l = std::sqrt(n.x * n.x + n.y * n.y + 1.0);
    return {n.x / l, n.y / l, 1.0 / l};
}

double JapanWorld::slopeDeg(double x, double y, double hh) const noexcept {
    const D3 n = normal(x, y, hh);
    return std::acos(std::clamp(n.z, -1.0, 1.0)) * 180.0 / kPi;
}

Sample JapanWorld::sample(double x, double y, double minF) const noexcept {
    Sample o;
    double t = 0;
    o.landness = landness(x, y, &t, minF) - seaOffset_;
    o.spineT = t;
    o.elevation = elevation(x, y, minF);
    o.waterSurface = std::numeric_limits<double>::quiet_NaN();
    for (const auto& L : lakes_) if (hypot2(x - L.x, y - L.y) < L.radius) { o.waterSurface = L.surface; o.biome = Biome::Lake; return o; }
    if (o.elevation < 0) {
        o.waterSurface = 0;
        const double depth = -o.elevation;
        if (depth <= 25.0 && o.landness > -0.5) o.biome = Biome::ShallowBay;
        else if (depth < 200.0) o.biome = Biome::Shelf;
        else o.biome = y < kSouthBasinY ? Biome::SouthTropicalSea : Biome::DeepOcean;
        return o;
    }
    const double rf = hypot2(x - fujiX_, y - fujiY_);
    const bool caldera = !lakes_.empty() && hypot2(x - lakes_[0].x, y - lakes_[0].y) < lakes_[0].radius * 3.0;
    if (o.elevation < 4.0 && o.landness < 0.03) o.biome = Biome::Beach;
    else if (rf < 30e3 || caldera) o.biome = Biome::Volcanic;
    else if (o.elevation > 1500.0) o.biome = Biome::Alpine;
    else if (bump(t, 0.40, 0.63, 0.05) > 0.5 && o.elevation < 450.0) o.biome = Biome::CorridorPlain;
    else o.biome = Biome::ForestHills;
    return o;
}

void JapanWorld::calibrateArea() {
    // amostra s0 (sem deslocamento) e ilhotas uma vez; busca binária no deslocamento do nível do mar
    constexpr int G = 384;
    const double cell = kDomainM / G;
    std::vector<double> s0(static_cast<std::size_t>(G) * G), isl(s0.size());
    for (int j = 0; j < G; ++j)
        for (int i = 0; i < G; ++i) {
            const double x = (i + 0.5) * cell, y = (j + 0.5) * cell;
            const std::size_t k = static_cast<std::size_t>(j) * G + i;
            s0[k] = landness(x, y, nullptr, 2000.0);
            double b = -1e9;
            for (const auto& c : islets_) b = std::max(b, 1.0 - hypot2(x - c.x, y - c.y) / c.z + 0.15 * fbm(x, y, 9e3, 4, 2000.0, 21));
            isl[k] = b * 0.6;
        }
    const double cellKm2 = (cell / 1000.0) * (cell / 1000.0);
    double lo = -0.8, hi = 0.8;
    for (int it = 0; it < 40; ++it) {
        const double mid = 0.5 * (lo + hi);
        std::size_t n = 0;
        for (std::size_t k = 0; k < s0.size(); ++k) n += (std::max(s0[k] - mid, isl[k]) > 0.0) ? 1U : 0U;
        if (static_cast<double>(n) * cellKm2 > kTargetLandKm2) lo = mid; else hi = mid;
    }
    seaOffset_ = 0.5 * (lo + hi);
}

double JapanWorld::landAreaKm2(int grid) const {
    const double cell = kDomainM / grid;
    std::size_t n = 0;
    for (int j = 0; j < grid; ++j)
        for (int i = 0; i < grid; ++i) {
            const double x = (i + 0.5) * cell, y = (j + 0.5) * cell;
            double b = -1e9;
            for (const auto& c : islets_) b = std::max(b, 1.0 - hypot2(x - c.x, y - c.y) / c.z + 0.15 * fbm(x, y, 9e3, 4, 2000.0, 21));
            n += (std::max(landness(x, y, nullptr, 2000.0) - seaOffset_, b * 0.6) > 0.0) ? 1U : 0U;
        }
    return static_cast<double>(n) * (cell / 1000.0) * (cell / 1000.0);
}

D3 JapanWorld::regionAnchor(Biome b) const noexcept {
    switch (b) {
        case Biome::Alpine: { D3 p = spinePoint(0.82); return {p.x, p.y, elevation(p.x, p.y, 50.0)}; }
        case Biome::CorridorPlain: { D3 p = spinePoint(0.50); return {p.x, p.y - 40e3, elevation(p.x, p.y - 40e3, 50.0)}; }
        case Biome::ShallowBay: {
            // procura o ponto de baía rasa mais próximo da baía central (t=0,43), andando para o sudeste
            D3 p = spinePoint(0.43);
            for (int k = 0; k < 400; ++k) { const double x = p.x + k * 600.0, y = p.y - k * 600.0; const double e = elevation(x, y, 100.0); if (e < -2.0 && e > -12.0) return {x, y, e}; }
            return p;
        }
        case Biome::SouthTropicalSea: return {800e3, 220e3, elevation(800e3, 220e3, 500.0)};
        case Biome::Volcanic: return {fujiX_, fujiY_, kPeakM};
        case Biome::Lake: return lakes_.empty() ? D3{} : D3{lakes_[1 % lakes_.size()].x, lakes_[1 % lakes_.size()].y, lakes_[1 % lakes_.size()].surface};
        default: return spinePoint(0.5);
    }
}

// ───────────────────────── CDLOD ─────────────────────────
namespace {
constexpr double kRootOrigin = kDomainM * 0.5 - 1.5 * kRootNodeM;
struct Key { int level; std::int64_t ix, iy; };
inline std::uint64_t pack(int level, std::int64_t ix, std::int64_t iy) {
    return (static_cast<std::uint64_t>(level) << 58) ^ (static_cast<std::uint64_t>(ix & 0x1FFFFFFF) << 29) ^ static_cast<std::uint64_t>(iy & 0x1FFFFFFF);
}
inline double nodeSize(int level) { return kRootNodeM / static_cast<double>(1ULL << level); }
inline LodNode toNode(const Key& k) {
    const double s = nodeSize(k.level);
    return {kRootOrigin + (static_cast<double>(k.ix) + 0.5) * s, kRootOrigin + (static_cast<double>(k.iy) + 0.5) * s, s, k.level};
}
double boxDistance(const D3& c, const Key& k) {
    const LodNode n = toNode(k);
    const double dx = std::max(0.0, std::fabs(c.x - n.cx) - n.size * 0.5);
    const double dy = std::max(0.0, std::fabs(c.y - n.cy) - n.size * 0.5);
    const double dz = std::max(0.0, c.z - 3800.0);   // terreno vai até ~3.776 m
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
}

std::array<LodNode, 9> lodRoots() noexcept {
    std::array<LodNode, 9> r{};
    for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) r[static_cast<std::size_t>(j * 3 + i)] = toNode({0, i, j});
    return r;
}

std::vector<LodNode> selectLod(const D3& camera, const LodSettings& st) {
    const int maxLevel = std::clamp(st.maxLevel, 0, kLodLevels - 1);
    std::unordered_map<std::uint64_t, Key> leaves;
    std::vector<Key> stack;
    for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) stack.push_back({0, i, j});
    while (!stack.empty()) {
        const Key k = stack.back(); stack.pop_back();
        if (k.level < maxLevel && boxDistance(camera, k) < st.rangeFactor * nodeSize(k.level) &&
            static_cast<int>(leaves.size() + stack.size()) < st.maxNodes - 3) {
            for (int c = 0; c < 4; ++c) stack.push_back({k.level + 1, k.ix * 2 + (c & 1), k.iy * 2 + (c >> 1)});
        } else {
            leaves[pack(k.level, k.ix, k.iy)] = k;
        }
    }
    // restrição: um nó não pode ter vizinho mais de 1 nível mais grosso (evita frestas grandes; as saias cobrem 1 nível)
    auto leafAt = [&](int level, std::int64_t ix, std::int64_t iy) -> const Key* {
        for (int L = level; L >= 0; --L) {
            const auto it = leaves.find(pack(L, ix >> (level - L), iy >> (level - L)));
            if (it != leaves.end()) return &it->second;
        }
        return nullptr;
    };
    for (int pass = 0; pass < 32; ++pass) {
        std::vector<Key> split;
        for (const auto& [h, k] : leaves) {
            (void)h;
            const std::int64_t nx[4] = {k.ix - 1, k.ix + 1, k.ix, k.ix}, ny[4] = {k.iy, k.iy, k.iy - 1, k.iy + 1};
            const std::int64_t lim = 3LL << k.level;
            for (int e = 0; e < 4; ++e) {
                if (nx[e] < 0 || ny[e] < 0 || nx[e] >= lim || ny[e] >= lim) continue;
                const Key* nb = leafAt(k.level, nx[e], ny[e]);
                if (nb && nb->level < k.level - 1) split.push_back(*nb);
            }
        }
        if (split.empty()) break;
        for (const auto& s : split) {
            if (leaves.erase(pack(s.level, s.ix, s.iy)) == 0) continue;
            for (int c = 0; c < 4; ++c) { const Key ch{s.level + 1, s.ix * 2 + (c & 1), s.iy * 2 + (c >> 1)}; leaves[pack(ch.level, ch.ix, ch.iy)] = ch; }
        }
    }
    std::vector<LodNode> out;
    out.reserve(leaves.size());
    for (const auto& [h, k] : leaves) { (void)h; out.push_back(toNode(k)); }
    std::sort(out.begin(), out.end(), [](const LodNode& a, const LodNode& b) {
        return a.level != b.level ? a.level > b.level : (a.cy != b.cy ? a.cy < b.cy : a.cx < b.cx);
    });
    return out;
}

} // namespace girassol::japan
