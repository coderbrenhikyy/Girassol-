// Projeto Girassol — proctex.cpp: ruído periódico (valor + fBm + Voronoi) para rocha e casca de árvore.
#include "girassol/proctex.hpp"

#include <algorithm>
#include <cmath>

namespace girassol::gfx {
namespace {
float hash2p(int x, int y, int px, int py) {
    x = ((x % px) + px) % px; y = ((y % py) + py) % py;
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393U + static_cast<std::uint32_t>(y) * 668265263U;
    h = (h ^ (h >> 13)) * 1274126177U;
    return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFFU) / 16777215.0f;
}
float hash2(int x, int y, int period) { return hash2p(x, y, period, period); }
/// Ruído de valor periódico com períodos independentes em u e v (anisotrópico e ainda sem emendas).
float tileNoise2(float u, float v, int pu, int pv) {
    const float x = u * static_cast<float>(pu), y = v * static_cast<float>(pv);
    const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(xi), fy = y - static_cast<float>(yi);
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = hash2p(xi, yi, pu, pv), b = hash2p(xi + 1, yi, pu, pv), c = hash2p(xi, yi + 1, pu, pv), d = hash2p(xi + 1, yi + 1, pu, pv);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}
float tileFbm2(float u, float v, int pu, int pv, int octaves) {
    float s = 0, amp = 0.5f, norm = 0;
    for (int o = 0; o < octaves; ++o) { s += amp * tileNoise2(u, v, pu, pv); norm += amp; amp *= 0.5f; pu *= 2; pv *= 2; }
    return s / norm;
}
float tileNoise(float u, float v, int period) {
    const float x = u * static_cast<float>(period), y = v * static_cast<float>(period);
    const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(xi), fy = y - static_cast<float>(yi);
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = hash2(xi, yi, period), b = hash2(xi + 1, yi, period), c = hash2(xi, yi + 1, period), d = hash2(xi + 1, yi + 1, period);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}
float tileFbm(float u, float v, int basePeriod, int octaves) {
    float s = 0, amp = 0.5f, norm = 0; int p = basePeriod;
    for (int o = 0; o < octaves; ++o) { s += amp * tileNoise(u, v, p); norm += amp; amp *= 0.5f; p *= 2; }
    return s / norm;
}
float tileVoronoi(float u, float v, int cells) {
    const float x = u * static_cast<float>(cells), y = v * static_cast<float>(cells);
    const int xi = static_cast<int>(std::floor(x)), yi = static_cast<int>(std::floor(y));
    float best = 9.0f;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int cx = xi + dx, cy = yi + dy;
            const float px = static_cast<float>(cx) + hash2(cx, cy, cells), py = static_cast<float>(cy) + hash2(cy + 97, cx + 31, cells);
            const float ddx = px - x, ddy = py - y;
            best = std::min(best, ddx * ddx + ddy * ddy);
        }
    return std::clamp(std::sqrt(best), 0.0f, 1.0f);
}
std::uint8_t u8(float x) { return static_cast<std::uint8_t>(std::clamp(x, 0.0f, 1.0f) * 255.0f + 0.5f); }
}

ProcTexture synthesizeSurface(ProcSurface kind, std::uint32_t res) {
    res = std::clamp<std::uint32_t>(res, 16U, 2048U);
    const std::size_t n = static_cast<std::size_t>(res) * res;
    ProcTexture t; t.res = res; t.albedo.assign(n * 4, 255); t.detail.assign(n * 4, 255);
    std::vector<float> h(n), rough(n), ao(n);
    for (std::uint32_t y = 0; y < res; ++y)
        for (std::uint32_t x = 0; x < res; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(res), v = static_cast<float>(y) / static_cast<float>(res);
            const std::size_t i = static_cast<std::size_t>(y) * res + x;
            float r, g, b;
            if (kind == ProcSurface::Bark) {
                // sulcos verticais (fBm esticado) + grão fino
                const float ridge = std::abs(tileFbm2(u, v, 24, 4, 5) * 2.0f - 1.0f);   // 24 ciclos em u, 4 em v: sulcos verticais, sem emenda
                const float grain = tileFbm2(u, v, 32, 32, 3);
                h[i] = std::clamp(ridge * 0.82f + grain * 0.18f, 0.0f, 1.0f);
                r = 0.18f + 0.22f * h[i]; g = 0.14f + 0.17f * h[i]; b = 0.10f + 0.12f * h[i];
                rough[i] = 0.78f + 0.2f * (1.0f - h[i]); ao[i] = 0.35f + 0.65f * h[i];
            } else {
                // rocha: fBm + células de Voronoi (fraturas)
                const float vor = tileVoronoi(u, v, 12), fbm = tileFbm(u, v, 8, 5);
                h[i] = std::clamp(fbm * 0.68f + vor * 0.32f, 0.0f, 1.0f);
                r = 0.26f + 0.24f * h[i]; g = 0.24f + 0.22f * h[i]; b = 0.21f + 0.20f * h[i];
                rough[i] = 0.72f + 0.24f * (1.0f - h[i]); ao[i] = 0.45f + 0.55f * h[i];
            }
            t.albedo[i * 4 + 0] = u8(r); t.albedo[i * 4 + 1] = u8(g); t.albedo[i * 4 + 2] = u8(b); t.albedo[i * 4 + 3] = u8(h[i]);
        }
    const float strength = 4.2f;
    for (std::uint32_t y = 0; y < res; ++y)
        for (std::uint32_t x = 0; x < res; ++x) {
            const std::uint32_t xm = (x + res - 1) % res, xp = (x + 1) % res, ym = (y + res - 1) % res, yp = (y + 1) % res;
            const float dx = (h[static_cast<std::size_t>(y) * res + xp] - h[static_cast<std::size_t>(y) * res + xm]) * strength;
            const float dy = (h[static_cast<std::size_t>(yp) * res + x] - h[static_cast<std::size_t>(ym) * res + x]) * strength;
            const float inv = 1.0f / std::sqrt(dx * dx + dy * dy + 1.0f);
            const std::size_t i = static_cast<std::size_t>(y) * res + x;
            t.detail[i * 4 + 0] = u8(-dx * inv * 0.5f + 0.5f);
            t.detail[i * 4 + 1] = u8(-dy * inv * 0.5f + 0.5f);
            t.detail[i * 4 + 2] = u8(ao[i]);
            t.detail[i * 4 + 3] = u8(rough[i]);
        }
    return t;
}

} // namespace girassol::gfx
