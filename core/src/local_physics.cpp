// Projeto Girassol — local_physics.cpp: modelo de dutos (erosão hidráulica), talude, desgaste, UV e musgo.
#include "girassol/GirassolLocalPhysics.hpp"

#include <algorithm>
#include <cmath>

namespace girassol::phys {
namespace {
constexpr std::size_t kCells = static_cast<std::size_t>(kN) * kN;
}

LocalPhysics::LocalPhysics(const japan::JapanWorld& w, double cx, double cy, bool closed)
    : world_(w), x0_(cx - kWindowM / 2), y0_(cy - kWindowM / 2), closed_(closed) {
    for (auto* f : {&b_, &base_, &d_, &s_, &fl_, &fr_, &ft_, &fb_, &u_, &v_, &uv_, &moss_, &wear_}) f->assign(kCells, 0.0);
    sampleRows(0, kN, 0, kN);
}

void LocalPhysics::sampleRows(int i0, int i1, int j0, int j1) {
    for (int j = j0; j < j1; ++j)
        for (int i = i0; i < i1; ++i) {
            const double e = world_.elevation(x0_ + (i + 0.5) * kDx, y0_ + (j + 0.5) * kDx, kDx * 0.5);
            const std::size_t k = at(i, j);
            b_[k] = base_[k] = e;
            d_[k] = s_[k] = fl_[k] = fr_[k] = ft_[k] = fb_[k] = u_[k] = v_[k] = uv_[k] = moss_[k] = wear_[k] = 0.0;
        }
}

void LocalPhysics::recenter(double cx, double cy) {
    const double mx = x0_ + kWindowM / 2, my = y0_ + kWindowM / 2;
    if (std::fabs(cx - mx) < 300.0 && std::fabs(cy - my) < 300.0) return;
    const int di = static_cast<int>(std::lround((cx - mx) / kDx)), dj = static_cast<int>(std::lround((cy - my) / kDx));
    if (std::abs(di) >= kN || std::abs(dj) >= kN) { x0_ += di * kDx; y0_ += dj * kDx; sampleRows(0, kN, 0, kN); return; }
    std::vector<double>* fields[] = {&b_, &base_, &d_, &s_, &fl_, &fr_, &ft_, &fb_, &u_, &v_, &uv_, &moss_, &wear_};
    for (auto* f : fields) {
        std::vector<double> n(kCells, 0.0);
        for (int j = 0; j < kN; ++j) for (int i = 0; i < kN; ++i) {
            const int si = i + di, sj = j + dj;
            if (si >= 0 && si < kN && sj >= 0 && sj < kN) n[at(i, j)] = (*f)[at(si, sj)];
        }
        f->swap(n);
    }
    x0_ += di * kDx; y0_ += dj * kDx;
    // amostra só as faixas novas
    if (di > 0) sampleRows(kN - di, kN, 0, kN); else if (di < 0) sampleRows(0, -di, 0, kN);
    if (dj > 0) sampleRows(0, kN, kN - dj, kN); else if (dj < 0) sampleRows(0, kN, 0, -dj);
}

void LocalPhysics::step(double dt, double rainMmH, double sun) {
    // passo estável: CFL da onda de gravidade em água rasa (≤ 1 m) e limite do modelo de dutos
    double dmax = 0; for (double d : d_) dmax = std::max(dmax, d);
    const double cfl = 0.25 * kDx / std::sqrt(kGravity * std::max(dmax, 0.05) + 1e-9);
    const double h = std::clamp(cfl, 0.05, 2.0);
    if (rainMmH > 0.0 || dmax > 1e-5) {   // hidráulica só quando há água
        // tempo real: no máximo maxSubsteps por chamada; se o passo estável exigir mais, a hidráulica anda em câmera
        // lenta (estável) em vez de travar o quadro
        const int n = std::clamp(static_cast<int>(std::ceil(dt / h)), 1, params.maxSubsteps);
        const double sub = std::min(h, dt / n);
        for (int k = 0; k < n; ++k) subStep(sub, rainMmH * (dt / (sub * n)), sun);
    } else {
        const int n = std::clamp(static_cast<int>(std::ceil(dt / 2.0)), 1, 64);
        for (int k = 0; k < n; ++k) thermal();
    }
    weathering(dt, rainMmH, sun);
}

void LocalPhysics::weathering(double dt, double rainMmH, double sun) {
    sun = std::clamp(sun, 0.0, 1.0);
    for (std::size_t q = 0; q < kCells; ++q) {
        const double wet = std::clamp(d_[q] / 0.01 + rainMmH / 5.0, 0.0, 1.0);
        // UV: du/dt = k·sol·(1 − u)  ⇒  u(t) = 1 − (1 − u0)·e^{−k·sol·t}
        const double kUv = params.uvRate * sun * (1.0 - 0.5 * moss_[q]);
        uv_[q] = 1.0 - (1.0 - uv_[q]) * std::exp(-kUv * dt);
        // musgo: dm/dt = a(1 − m) − c·m  ⇒  relaxa para m* = a/(a + c) com taxa (a + c)
        const double a = params.mossRate * wet * (1.0 - 0.7 * sun), c = params.mossRate * 0.3 * sun * (1.0 - wet) + params.mossRate * 0.02 * wear_[q];
        if (a + c > 0) { const double eq = a / (a + c); moss_[q] = eq + (moss_[q] - eq) * std::exp(-(a + c) * dt); }
    }
}

void LocalPhysics::subStep(double dt, double rainMmH, double /*sun*/) {
    const double area = kDx * kDx;
    const ErosionParams& P = params;
    // 1) chuva
    const double rain = std::max(0.0, rainMmH) / 3.6e6 * dt;   // mm/h → m por passo
    for (double& d : d_) d += rain;
    rainIn_ += rain * area * static_cast<double>(kCells);
    // 2) fluxos virtuais (dutos) com limite para não esvaziar a célula
    auto H = [&](int i, int j) { const std::size_t q = at(i, j); return b_[q] + d_[q]; };
    for (int j = 0; j < kN; ++j) for (int i = 0; i < kN; ++i) {
        const std::size_t q = at(i, j); const double hq = H(i, j);
        auto flux = [&](double f, int ni, int nj) {
            if (ni < 0 || nj < 0 || ni >= kN || nj >= kN) return closed_ ? 0.0 : std::max(0.0, f + dt * P.pipeArea * kGravity * d_[q] / kDx);
            return std::max(0.0, f + dt * P.pipeArea * kGravity * (hq - H(ni, nj)) / kDx);
        };
        fl_[q] = flux(fl_[q], i - 1, j); fr_[q] = flux(fr_[q], i + 1, j); fb_[q] = flux(fb_[q], i, j - 1); ft_[q] = flux(ft_[q], i, j + 1);
        const double out = (fl_[q] + fr_[q] + fb_[q] + ft_[q]) * dt;
        if (out > 1e-12) { const double K = std::min(1.0, d_[q] * area / out); fl_[q] *= K; fr_[q] *= K; fb_[q] *= K; ft_[q] *= K; }
    }
    // 3) volume, velocidade e transporte conservativo do sedimento (acompanha a água que sai)
    std::vector<double> dn(d_), sn(s_);
    for (int j = 0; j < kN; ++j) for (int i = 0; i < kN; ++i) {
        const std::size_t q = at(i, j);
        const double outV = (fl_[q] + fr_[q] + fb_[q] + ft_[q]) * dt;
        const double waterV = d_[q] * area;
        const double frac = waterV > 1e-12 ? std::min(1.0, outV / waterV) : 0.0;
        dn[q] -= outV / area;
        sn[q] -= s_[q] * frac;
        auto give = [&](double f, int ni, int nj) {
            if (ni < 0 || nj < 0 || ni >= kN || nj >= kN) return;   // borda aberta: sai do domínio
            const std::size_t r = at(ni, nj);
            dn[r] += f * dt / area;
            if (outV > 1e-12) sn[r] += s_[q] * frac * (f * dt / outV);
        };
        give(fl_[q], i - 1, j); give(fr_[q], i + 1, j); give(fb_[q], i, j - 1); give(ft_[q], i, j + 1);
    }
    for (int j = 0; j < kN; ++j) for (int i = 0; i < kN; ++i) {
        const std::size_t q = at(i, j);
        auto F = [&](const std::vector<double>& f, int ii, int jj) { return (ii < 0 || jj < 0 || ii >= kN || jj >= kN) ? 0.0 : f[at(ii, jj)]; };
        const double dWx = 0.5 * (F(fr_, i - 1, j) - fl_[q] + fr_[q] - F(fl_, i + 1, j));
        const double dWy = 0.5 * (F(ft_, i, j - 1) - fb_[q] + ft_[q] - F(fb_, i, j + 1));
        const double dm = 0.5 * (d_[q] + std::max(0.0, dn[q]));
        u_[q] = dm > 1e-4 ? dWx / (kDx * dm) : 0.0; v_[q] = dm > 1e-4 ? dWy / (kDx * dm) : 0.0;
    }
    d_.swap(dn); s_.swap(sn);
    for (double& d : d_) d = std::max(0.0, d);
    // 4) erosão / deposição pela capacidade de transporte
    for (int j = 0; j < kN; ++j) for (int i = 0; i < kN; ++i) {
        const std::size_t q = at(i, j);
        const int il = std::max(0, i - 1), ir = std::min(kN - 1, i + 1), jb = std::max(0, j - 1), jt = std::min(kN - 1, j + 1);
        const double gx = (b_[at(ir, j)] - b_[at(il, j)]) / ((ir - il) * kDx), gy = (b_[at(i, jt)] - b_[at(i, jb)]) / ((jt - jb) * kDx);
        const double sl = std::sqrt(gx * gx + gy * gy), sinA = std::max(0.01, sl / std::sqrt(1.0 + sl * sl));
        const double C = P.capacity * sinA * std::hypot(u_[q], v_[q]) * std::min(1.0, d_[q] / 0.02);
        if (C > s_[q]) { const double a = std::min(P.dissolve * (C - s_[q]) * dt, 0.05); b_[q] -= a; s_[q] += a; }
        else { const double a = std::min(P.deposit * (s_[q] - C) * dt, s_[q]); b_[q] += a; s_[q] -= a; }
    }
    // 5) evaporação (o sedimento de células secas deposita)
    for (std::size_t q = 0; q < kCells; ++q) {
        const double e = d_[q] * P.evaporation * dt;
        d_[q] -= e; evapOut_ += e * area;
        if (d_[q] < 1e-6 && s_[q] > 0) { b_[q] += s_[q]; s_[q] = 0; }
    }
    // 6) talude (deslizamento acima de 34°)
    thermal();
}

void LocalPhysics::thermal() {
    const double maxDh = kDx * std::tan(kReposeDeg * 3.14159265358979 / 180.0);
    std::vector<double> delta(kCells, 0.0);
    for (int j = 0; j < kN; ++j) for (int i = 0; i < kN; ++i) {
        const std::size_t q = at(i, j);
        const int ni[4] = {i - 1, i + 1, i, i}, nj[4] = {j, j, j - 1, j + 1};
        for (int e = 0; e < 4; ++e) {
            if (ni[e] < 0 || nj[e] < 0 || ni[e] >= kN || nj[e] >= kN) continue;
            const std::size_t r = at(ni[e], nj[e]);
            const double dh = b_[q] - b_[r];
            if (dh > maxDh) { const double m = 0.25 * params.talusRate * (dh - maxDh) * 0.5; delta[q] -= m; delta[r] += m; }
        }
    }
    for (std::size_t q = 0; q < kCells; ++q) b_[q] += delta[q];
}

void LocalPhysics::applyWear(double x, double y, double radius, double depth) {
    // retira material no sulco e o empilha como berma de lama no anel 1–1,5 r (massa conservada)
    const int ci = static_cast<int>((x - x0_) / kDx), cj = static_cast<int>((y - y0_) / kDx);
    const int R = static_cast<int>(std::ceil(1.5 * radius / kDx)) + 1;
    double removed = 0, ringW = 0;
    std::vector<std::pair<std::size_t, double>> ring;
    for (int j = cj - R; j <= cj + R; ++j) for (int i = ci - R; i <= ci + R; ++i) {
        if (i < 0 || j < 0 || i >= kN || j >= kN) continue;
        const double r = std::hypot(x0_ + (i + 0.5) * kDx - x, y0_ + (j + 0.5) * kDx - y);
        const std::size_t q = at(i, j);
        if (r < radius) { const double a = depth * (1.0 - (r / radius) * (r / radius)); b_[q] -= a; removed += a; wear_[q] = std::min(1.0, wear_[q] + 0.5); }
        else if (r < 1.5 * radius) { const double w = 1.0 - std::fabs(r - 1.25 * radius) / (0.25 * radius); if (w > 0) { ring.push_back({q, w}); ringW += w; } }
    }
    if (ringW > 0) for (auto& [q, w] : ring) b_[q] += removed * w / ringW;
    else if (!ring.empty() || removed > 0) {   // sem anel dentro da janela: devolve ao centro (não cria nem destrói massa)
        if (ci >= 0 && cj >= 0 && ci < kN && cj < kN) b_[at(ci, cj)] += removed;
    }
}

void LocalPhysics::applyScar(const std::vector<japan::D3>& track, double halfWidth, double depth) {
    for (std::size_t k = 1; k < track.size(); ++k) {
        const double len = std::hypot(track[k].x - track[k - 1].x, track[k].y - track[k - 1].y);
        const int n = std::max(1, static_cast<int>(len / (kDx * 2)));
        for (int s = 0; s < n; ++s) {
            const double f = static_cast<double>(s) / n;
            const double x = track[k - 1].x + (track[k].x - track[k - 1].x) * f, y = track[k - 1].y + (track[k].y - track[k - 1].y) * f;
            if (contains(x, y)) applyWear(x, y, halfWidth, depth);
        }
    }
}

bool LocalPhysics::contains(double x, double y) const noexcept { return x >= x0_ && y >= y0_ && x < x0_ + kWindowM && y < y0_ + kWindowM; }

double LocalPhysics::bilinear(const std::vector<double>& f, double x, double y) const noexcept {
    const double fx = std::clamp((x - x0_) / kDx - 0.5, 0.0, kN - 1.001), fy = std::clamp((y - y0_) / kDx - 0.5, 0.0, kN - 1.001);
    const int i = static_cast<int>(fx), j = static_cast<int>(fy);
    const double a = fx - i, b = fy - j;
    return (f[at(i, j)] * (1 - a) + f[at(i + 1, j)] * a) * (1 - b) + (f[at(i, j + 1)] * (1 - a) + f[at(i + 1, j + 1)] * a) * b;
}
double LocalPhysics::heightAt(double x, double y) const noexcept { return bilinear(b_, x, y); }
double LocalPhysics::deltaAt(double x, double y) const noexcept {
    if (!contains(x, y)) return 0.0;
    // atenua perto da borda para emendar sem degrau com o terreno procedural
    const double ex = std::min(x - x0_, x0_ + kWindowM - x), ey = std::min(y - y0_, y0_ + kWindowM - y);
    const double fade = std::clamp(std::min(ex, ey) / 60.0, 0.0, 1.0);
    return fade * (bilinear(b_, x, y) - bilinear(base_, x, y));
}
double LocalPhysics::waterAt(double x, double y) const noexcept { return contains(x, y) ? bilinear(d_, x, y) : 0.0; }
double LocalPhysics::uvAt(double x, double y) const noexcept { return contains(x, y) ? bilinear(uv_, x, y) : 0.0; }
double LocalPhysics::mossAt(double x, double y) const noexcept { return contains(x, y) ? bilinear(moss_, x, y) : 0.0; }
double LocalPhysics::wearAt(double x, double y) const noexcept { return contains(x, y) ? bilinear(wear_, x, y) : 0.0; }

double LocalPhysics::maxSlopeDeg() const noexcept {
    double m = 0;
    for (int j = 0; j < kN; ++j) for (int i = 0; i + 1 < kN; ++i) {
        m = std::max(m, std::fabs(b_[at(i + 1, j)] - b_[at(i, j)]));
        if (j + 1 < kN) m = std::max(m, std::fabs(b_[at(i, j + 1)] - b_[at(i, j)]));
    }
    return std::atan(m / kDx) * 180.0 / 3.14159265358979;
}
double LocalPhysics::soilVolume() const noexcept { double s = 0; for (std::size_t q = 0; q < kCells; ++q) s += b_[q] + s_[q]; return s * kDx * kDx; }
double LocalPhysics::waterVolume() const noexcept { double s = 0; for (double d : d_) s += d; return s * kDx * kDx; }

DropletStats LocalPhysics::dropletErosion(int count, std::uint64_t seed, const DropletParams& P) {
    DropletStats st;
    std::uint64_t z = seed * 0x9E3779B97F4A7C15ULL + 0x632BE59BD9B4E019ULL;
    auto rnd = [&z]() { z += 0x9E3779B97F4A7C15ULL; std::uint64_t q = z; q = (q ^ (q >> 30)) * 0xBF58476D1CE4E5B9ULL; q = (q ^ (q >> 27)) * 0x94D049BB133111EBULL; q ^= q >> 31; return static_cast<double>(q >> 11) * (1.0 / 9007199254740992.0); };
    // pincel radial normalizado (pesos somam 1)
    std::vector<std::pair<int, int>> bo; std::vector<double> bw; double wsum = 0;
    const int R = std::max(0, P.brushRadius);
    for (int j = -R; j <= R; ++j) for (int i = -R; i <= R; ++i) {
        const double r = std::hypot(i, j);
        if (r <= R + 1e-9) { bo.push_back({i, j}); bw.push_back(std::max(0.0, R + 1.0 - r)); wsum += bw.back(); }
    }
    for (double& w : bw) w /= wsum;
    // altura e gradiente bilinear (em células: h em metros, gradiente em m/m)
    auto hg = [&](double px, double py, double& gx, double& gy) {
        const int i = static_cast<int>(px), j = static_cast<int>(py);
        const double fx = px - i, fy = py - j;
        const double h00 = b_[at(i, j)], h10 = b_[at(i + 1, j)], h01 = b_[at(i, j + 1)], h11 = b_[at(i + 1, j + 1)];
        gx = ((h10 - h00) * (1 - fy) + (h11 - h01) * fy) / kDx;
        gy = ((h01 - h00) * (1 - fx) + (h11 - h10) * fx) / kDx;
        return h00 * (1 - fx) * (1 - fy) + h10 * fx * (1 - fy) + h01 * (1 - fx) * fy + h11 * fx * fy;
    };
    const double lo = R + 1.0, hi = kN - R - 2.0;
    auto deposit = [&](double px, double py, double vol) {   // volume [m³] nos 4 vizinhos (bilinear)
        const int i = static_cast<int>(px), j = static_cast<int>(py);
        const double fx = px - i, fy = py - j, dh = vol / (kDx * kDx);
        b_[at(i, j)] += dh * (1 - fx) * (1 - fy); b_[at(i + 1, j)] += dh * fx * (1 - fy);
        b_[at(i, j + 1)] += dh * (1 - fx) * fy; b_[at(i + 1, j + 1)] += dh * fx * fy;
    };
    for (int n = 0; n < count; ++n) {
        double px = lo + rnd() * (hi - lo), py = lo + rnd() * (hi - lo);
        double dx = 0, dy = 0, speed = 1.0, water = 1.0, sed = 0.0;   // sed em m³
        ++st.droplets;
        bool left = false;
        for (int k = 0; k < P.maxSteps; ++k) {
            double gx, gy;
            const double h = hg(px, py, gx, gy);
            dx = dx * P.inertia - gx * (1 - P.inertia); dy = dy * P.inertia - gy * (1 - P.inertia);
            const double len = std::hypot(dx, dy);
            if (len < 1e-12) break;
            dx /= len; dy /= len;
            const double nx = px + dx, ny = py + dy;   // passo de 1 célula
            if (nx < lo || ny < lo || nx >= hi || ny >= hi) { left = true; break; }
            double g2x, g2y;
            const double dh = hg(nx, ny, g2x, g2y) - h;   // [m] em 1 célula
            const double cap = std::max(-dh / kDx, P.minSlope) * speed * water * P.capacity * kDx * kDx * 0.04;   // [m³]
            if (sed > cap || dh > 0) {
                // subindo: preenche a depressão (até dh); descendo saturada: deposita o excesso
                const double amt = dh > 0 ? std::min(dh * kDx * kDx, sed) : (sed - cap) * P.depositRate;
                sed -= amt; deposit(px, py, amt); st.deposited += amt;
            } else {
                // erode pelo pincel, sem cavar mais que o desnível à frente (não cria poços)
                const double want = std::min((cap - sed) * P.erodeRate, -dh * kDx * kDx);
                const int ci = static_cast<int>(px), cj = static_cast<int>(py);
                double got = 0;
                for (std::size_t q = 0; q < bo.size(); ++q) {
                    const std::size_t c = at(ci + bo[q].first, cj + bo[q].second);
                    const double take = std::min(want * bw[q] / (kDx * kDx), std::max(0.0, b_[c] - (base_[c] - 50.0)));   // limite de 50 m abaixo do original
                    b_[c] -= take; got += take * kDx * kDx;
                }
                sed += got; st.eroded += got;
            }
            speed = std::sqrt(std::max(0.0, speed * speed - dh * kGravity * 0.1));
            water *= 1.0 - P.evaporate;
            px = nx; py = ny;
            if (water < 0.01) break;
        }
        if (!left && sed > 0) { deposit(px, py, sed); st.deposited += sed; }
        else if (left && closed_ && sed > 0) { deposit(std::clamp(px, lo, hi - 1e-6), std::clamp(py, lo, hi - 1e-6), sed); st.deposited += sed; }
    }
    return st;
}

} // namespace girassol::phys
