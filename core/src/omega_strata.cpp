// Projeto Girassol v3.1.0 — omega_strata.cpp (Lote 3, V1 GiraStrata)
// Solo em 3 camadas + aquífero, infiltração de Green–Ampt, percolação de Brooks–Corey com limitador
// de fluxo, reservatório linear exato, escoamento D8 com "run-on", bacias e erosão tipo RUSLE com
// capacidade de transporte e conservação de sedimento. Ver DOCS_LOTE3 §2 e Teorema T16.
#include "girassol/detmath.hpp"
#include "girassol/omega.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace girassol::omega {

namespace strata_math {
double greenAmptRate(double ksat, double psiM, double dTheta, double cumF) noexcept {
    const double F = std::max(cumF, 1e-4);
    return std::max(0.0, ksat * (1.0 + psiM * std::max(0.0, dTheta) / F));
}
double brooksCoreyK(const SoilLayer& L) noexcept {
    const double se = clampSafe((L.theta - L.residual) / std::max(1e-9, L.porosity - L.residual), 0.0, 1.0);
    return L.ksatMH * girassol::dm::pow(se, L.bcExponent);
}
double rainKineticEnergy(double i) noexcept { return 0.29 * (1.0 - 0.72 * girassol::dm::exp(-0.05 * std::max(0.0, i))); }
double lsFactor(double as, double slopeDeg) noexcept {
    const double s = girassol::dm::sin(clampSafe(slopeDeg, 0.0, 80.0) * phys::kPi / 180.0);
    return girassol::dm::pow(std::max(0.0, as) / 22.13, 0.4) * girassol::dm::pow(s / 0.0896, 1.3);
}
double linearReservoirOutflow(double storage, double tauH, double dtH) noexcept {
    return std::max(0.0, storage) * (1.0 - girassol::dm::exp(-dtH / std::max(1e-9, tauH)));
}
} // namespace strata_math

namespace {
constexpr double kPsiM = 0.11;          // sucção na frente de umedecimento (franco) [m]
constexpr double kDepressionM = 0.002;  // armazenamento em depressões
constexpr double kAquiferTauH = 240.0;  // constante do reservatório linear
constexpr double kSpecificYield = 0.15;
constexpr double kAquiferBaseM = 10.0;  // profundidade de referência do aquífero livre
constexpr double kBulkDensity = 1300.0; // kg/m³
constexpr double kErodibility = 0.03;   // K [t·h/(MJ·mm)]
bool sink(const Cell& c) { return isWater(c.terrain); }
} // namespace

void GiraStrata::init(const World& w) {
    n_ = w.side();
    cellM_ = w.cfg.cellSizeM;
    c_.assign(static_cast<std::size_t>(n_ * n_), StrataCell{});
    for (int i = 0; i < n_ * n_; ++i) {
        const Cell& wc = w.cells_[static_cast<std::size_t>(i)];
        StrataCell& s = c_[static_cast<std::size_t>(i)];
        double phi = 0.45, ksMul = 1.0;
        switch (wc.terrain) {
            case Terrain::Wetland: phi = 0.55; ksMul = 0.3; break;
            case Terrain::Hill: phi = 0.40; ksMul = 1.2; break;
            case Terrain::Mountain: phi = 0.30; ksMul = 1.5; break;
            case Terrain::Volcano: phi = 0.35; ksMul = 2.0; break;
            default: break;
        }
        const std::array<double, 3> depth{0.3, 0.7, 2.0}, ks{0.02, 0.008, 0.002};
        for (int k = 0; k < 3; ++k) {
            auto& L = s.layer[static_cast<std::size_t>(k)];
            L.depthM = depth[static_cast<std::size_t>(k)];
            L.porosity = phi - 0.03 * k;
            L.residual = 0.05;
            L.ksatMH = ks[static_cast<std::size_t>(k)] * ksMul;
            L.theta = clampSafe(wc.soilMoisture + 0.03 * k, L.residual, L.porosity);
        }
        s.aquiferM = sink(wc) ? 0.0 : 0.6;
        s.waterTableDepthM = std::max(0.0, kAquiferBaseM - s.aquiferM / kSpecificYield);
    }
    recomputeDrainage(w);
}

void GiraStrata::recomputeDrainage(const World& w) {
    const int N = n_ * n_;
    order_.resize(static_cast<std::size_t>(N));
    std::iota(order_.begin(), order_.end(), 0);
    std::stable_sort(order_.begin(), order_.end(), [&](int a, int b) {
        return w.cells_[static_cast<std::size_t>(a)].elevation > w.cells_[static_cast<std::size_t>(b)].elevation;
    });
    for (int i = 0; i < N; ++i) {
        auto& s = c_[static_cast<std::size_t>(i)];
        s.down = -1; s.accumCells = 1.0; s.basin = -1;
        const Cell& here = w.cells_[static_cast<std::size_t>(i)];
        if (sink(here)) continue;
        const int x = i % n_, y = i / n_;
        double best = 0.0;
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            const int nx = x + dx, ny = y + dy;
            if (!w.inBounds(nx, ny)) continue;
            const int j = w.idx(nx, ny);
            const double drop = (here.elevation - w.cells_[static_cast<std::size_t>(j)].elevation) / ((dx && dy) ? 1.41421356 : 1.0);
            if (drop > best) { best = drop; s.down = j; }
        }
    }
    // Acumulação: em ordem decrescente de elevação o receptor (estritamente mais baixo) vem depois. (Lema L11)
    for (int i : order_) {
        const int d = c_[static_cast<std::size_t>(i)].down;
        if (d >= 0) c_[static_cast<std::size_t>(d)].accumCells += c_[static_cast<std::size_t>(i)].accumCells;
    }
    // Bacias: rótulo do exutório final (sumidouro de água ou depressão).
    nBasins_ = 0;
    std::vector<int> outletLabel(static_cast<std::size_t>(N), -1);
    for (int i = 0; i < N; ++i) {
        int j = i, guard = 0;
        while (c_[static_cast<std::size_t>(j)].down >= 0 && guard++ < N) j = c_[static_cast<std::size_t>(j)].down;
        if (outletLabel[static_cast<std::size_t>(j)] < 0) outletLabel[static_cast<std::size_t>(j)] = nBasins_++;
        c_[static_cast<std::size_t>(i)].basin = outletLabel[static_cast<std::size_t>(j)];
    }
}

double GiraStrata::totalStorageM() const noexcept {
    double s = 0;
    for (const auto& c : c_) {
        for (const auto& L : c.layer) s += L.theta * L.depthM;
        s += c.pondedM + c.aquiferM;
    }
    return s;
}
double GiraStrata::maxDischarge() const noexcept {
    double m = 0; for (const auto& c : c_) m = std::max(m, c.dischargeM3s); return m;
}
double GiraStrata::meanWaterTableDepth() const noexcept {
    double s = 0; int k = 0;
    for (const auto& c : c_) if (c.aquiferM > 0 || c.layer[0].theta > 0) { s += c.waterTableDepthM; ++k; }
    return k ? s / k : 0.0;
}

void GiraStrata::step(World& w, double dtH) {
    using namespace strata_math;
    if (static_cast<int>(c_.size()) != w.side() * w.side()) init(w);
    const int N = n_ * n_;
    const double areaM2 = cellM_ * cellM_, areaHa = areaM2 / 1e4;
    bal_ = {};
    // Armazenamento é contado sobre todas as células; em sumidouros (água) o solo não participa
    // (θ fixo) e toda a entrada é exportada.
    bal_.storageBeforeM = totalStorageM();
    std::vector<double> runOn(static_cast<std::size_t>(N), 0.0), channel(static_cast<std::size_t>(N), 0.0), sedIn(static_cast<std::size_t>(N), 0.0);
    const double hour = w.hourOfDay();
    const double daylight = std::max(0.0, girassol::dm::sin((hour - 6.0) / 12.0 * phys::kPi));
    for (int i : order_) {
        const auto ui = static_cast<std::size_t>(i);
        Cell& wc = w.cells_[ui];
        StrataCell& s = c_[ui];
        const double rainMmH = std::max(0.0, wc.precipMmH);
        const double P = rainMmH * dtH / 1000.0;
        bal_.precipM += P;
        s.runoffM = 0; s.baseflowM = 0; s.erosionNetM = 0;
        if (sink(wc)) {
            const double out = P + runOn[ui] + channel[ui];
            bal_.exportM += out;
            bal_.sedimentExportKg += sedIn[ui];
            s.dischargeM3s = (runOn[ui] + channel[ui]) * areaM2 / (3600.0 * dtH);
            s.sedimentLoadKg = sedIn[ui];
            continue;
        }
        // 1) superfície: chuva + escoamento vindo de montante
        s.pondedM += P + runOn[ui];
        // 2) evaporação potencial (Hargreaves simplificado, mm/h) — primeiro da lâmina, depois do solo superficial
        const double tC = wc.T - phys::kT0;
        double pet = std::max(0.0, 0.012 * (tC + 5.0)) * daylight * dtH / 1000.0;
        const double evPond = std::min(s.pondedM, pet);
        s.pondedM -= evPond; pet -= evPond; bal_.etM += evPond;
        // 3) infiltração de Green–Ampt
        auto& L0 = s.layer[0];
        const double space0 = (L0.porosity - L0.theta) * L0.depthM;
        const double fcap = greenAmptRate(L0.ksatMH, kPsiM, L0.porosity - L0.theta, s.cumInfilM) * dtH;
        const double inf = std::min({s.pondedM, fcap, std::max(0.0, space0)});
        L0.theta += inf / L0.depthM; s.pondedM -= inf; s.cumInfilM += inf;
        if (P <= 0.0) s.cumInfilM *= 0.9;
        // 4) transpiração/evaporação do solo limitada pela água disponível e pelo estresse (Se)
        const double se0 = clampSafe((L0.theta - L0.residual) / (L0.porosity - L0.residual), 0.0, 1.0);
        const double et = std::min(pet * se0, std::max(0.0, (L0.theta - L0.residual) * L0.depthM));
        L0.theta -= et / L0.depthM; bal_.etM += et;
        // 5) percolação com limitador: q ≤ disponível acima e ≤ espaço abaixo  (T16: θ ∈ [θr, φ])
        for (int k = 0; k < 3; ++k) {
            auto& A = s.layer[static_cast<std::size_t>(k)];
            const double avail = std::max(0.0, (A.theta - A.residual) * A.depthM);
            double q = std::min(brooksCoreyK(A) * dtH, avail);
            if (k < 2) {
                auto& B = s.layer[static_cast<std::size_t>(k + 1)];
                q = std::min(q, std::max(0.0, (B.porosity - B.theta) * B.depthM));
                B.theta += q / B.depthM;
            } else {
                s.aquiferM += q;
            }
            A.theta -= q / A.depthM;
            A.theta = clampSafe(A.theta, A.residual, A.porosity);
        }
        // 6) aquífero: reservatório linear (solução exata) → fluxo de base no canal
        const double b = linearReservoirOutflow(s.aquiferM, kAquiferTauH, dtH);
        s.aquiferM -= b; s.baseflowM = b;
        s.waterTableDepthM = std::max(0.0, kAquiferBaseM - s.aquiferM / kSpecificYield);
        // 7) escoamento superficial acima do armazenamento em depressões
        const double R = std::max(0.0, s.pondedM - kDepressionM);
        s.pondedM -= R; s.runoffM = R;
        const double chan = channel[ui] + b;
        s.dischargeM3s = (R + chan) * areaM2 / (3600.0 * dtH);
        // 8) erosão (RUSLE horária) limitada pela capacidade de transporte
        double det = 0.0;
        if (R > 0.0 && rainMmH > 0.0) {
            const double E = rainKineticEnergy(rainMmH) * rainMmH * dtH;      // MJ/ha
            const double Rf = E * rainMmH;                                     // MJ·mm/(ha·h)
            const double as = std::min(300.0, 30.0 * std::sqrt(s.accumCells));
            const double C = 0.45 * girassol::dm::exp(-0.3 * std::max(0.0, wc.biomass)) + 0.001;
            det = Rf * kErodibility * lsFactor(as, wc.slopeDeg) * C * areaHa * 1000.0;   // kg
        }
        const double sinB = girassol::dm::sin(clampSafe(static_cast<double>(wc.slopeDeg), 0.0, 80.0) * phys::kPi / 180.0);
        const double tc = 4.0e6 * (R + chan) * (sinB + 0.005);                // capacidade [kg]
        const double total = sedIn[ui] + det;
        double out = std::min(total, tc), dep = total - out;
        if (s.down < 0) { dep = total; out = 0.0; }                            // depressão: tudo deposita
        bal_.sedimentDetachedKg += det; bal_.sedimentDepositedKg += dep;
        const double dz = (dep - det) / (kBulkDensity * areaM2);
        s.erosionNetM = -dz;
        wc.elevation = static_cast<float>(wc.elevation + clampSafe(dz, -0.05, 0.05));
        s.sedimentLoadKg = out;
        // 9) roteamento para jusante
        if (s.down >= 0) {
            const auto ud = static_cast<std::size_t>(s.down);
            runOn[ud] += R; channel[ud] += chan; sedIn[ud] += out;
        } else {
            s.pondedM += R + chan;                                             // depressão acumula (lagoa temporária)
        }
    }
    bal_.storageAfterM = totalStorageM();
    // Retroalimentação branda: umidade do solo da célula do World relaxa para θ da camada superficial
    // (constante de 24 h) — o World continua dono da sua dinâmica, a Strata só a corrige.
    const double a = 1.0 - girassol::dm::exp(-dtH / 24.0);
    for (int i = 0; i < N; ++i) {
        Cell& wc = w.cells_[static_cast<std::size_t>(i)];
        if (sink(wc)) continue;
        wc.soilMoisture += a * (c_[static_cast<std::size_t>(i)].layer[0].theta - wc.soilMoisture);
    }
}

void GiraStrata::write(tlv::Writer& o) const {
    o.u32(static_cast<std::uint32_t>(n_));
    for (const auto& s : c_) {
        for (const auto& L : s.layer) o.f64(L.theta);
        o.f64(s.pondedM); o.f64(s.aquiferM); o.f64(s.cumInfilM);
    }
}
bool GiraStrata::read(tlv::Reader& r) {
    const auto n = static_cast<int>(r.u32());
    if (!r.ok() || n != n_ || static_cast<int>(c_.size()) != n * n) return false;
    std::vector<StrataCell> tmp = c_;
    for (auto& s : tmp) {
        for (auto& L : s.layer) L.theta = r.f64();
        s.pondedM = r.f64(); s.aquiferM = r.f64(); s.cumInfilM = r.f64();
    }
    if (!r.ok()) return false;
    for (auto& s : tmp) {
        for (auto& L : s.layer) L.theta = clampSafe(L.theta, L.residual, L.porosity);
        s.pondedM = std::max(0.0, s.pondedM); s.aquiferM = std::max(0.0, s.aquiferM);
        s.waterTableDepthM = std::max(0.0, kAquiferBaseM - s.aquiferM / kSpecificYield);
    }
    c_ = std::move(tmp);
    return true;
}

} // namespace girassol::omega
