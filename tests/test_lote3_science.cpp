// Projeto Girassol v3.1.0 — Lote 3: testes científicos do GiraV10OmegaEngine
// (GiraStrata, Rothermel em mata e coberturas, Gompertz–Makeham, coevolução, Leontief termodinâmico).
#include "girassol/omega.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <numeric>

using namespace girassol;
using namespace girassol::omega;

// ───────────── V2 Rothermel ─────────────
TEST(rothermel_fm1_referencia_e_unidades) {
    // FM1 (capim curto), Mf = 6 %, vento a meia chama 5 mi/h (2,235 m/s), plano.
    // Referência BehavePlus/Andrews (2018) ≈ 60–110 ft/min; aceitamos a faixa física [40, 160].
    const auto fb = fire_math::rothermel(fire_math::anderson(1), 0.06, 2.235, 0.0);
    CHECK_MSG(fb.rosFtMin > 40.0 && fb.rosFtMin < 160.0, std::to_string(fb.rosFtMin));
    CHECK_NEAR(fb.rosMMin, fb.rosFtMin * 0.3048, 1e-9);
    CHECK(fb.reactionKwM2 > 0.0 && fb.byramKwM > 0.0);
    CHECK_NEAR(fb.flameM, 0.0775 * std::pow(fb.byramKwM, 0.46), 1e-6 * (1.0 + fb.flameM));
    CHECK(fb.lengthToWidth >= 1.0);
    CHECK_NEAR(fb.residenceMin, 384.0 / fire_math::anderson(1).sigma, 1e-12);
}

TEST(rothermel_monotonia_vento_declive_umidade) {
    for (int m : {1, 3, 8, 10, 14}) {
        const auto& f = fire_math::anderson(m);
        double prev = -1;
        for (double wnd = 0; wnd <= 12.0; wnd += 0.5) {
            const double r = fire_math::rothermel(f, 0.06, wnd, 0.0).rosFtMin;
            CHECK_FINITE(r); CHECK_MSG(r >= prev - 1e-9, std::to_string(m)); prev = r;
        }
        prev = -1;
        for (double s = 0; s <= 1.0; s += 0.05) {
            const double r = fire_math::rothermel(f, 0.06, 1.0, s).rosFtMin;
            CHECK(r >= prev - 1e-9); prev = r;
        }
        prev = 1e30;
        for (double mf = 0.02; mf < f.mx; mf += 0.005) {
            const double r = fire_math::rothermel(f, mf, 2.0, 0.1).rosFtMin;
            CHECK(r <= prev + 1e-9); prev = r;
        }
        CHECK(fire_math::rothermel(f, f.mx, 5.0, 0.3).rosFtMin == 0.0);
        CHECK(fire_math::rothermel(f, f.mx + 0.2, 5.0, 0.3).rosFtMin == 0.0);
    }
    // Capim (FM1) propaga mais rápido que serapilheira compacta (FM8) nas mesmas condições.
    CHECK(fire_math::rothermel(fire_math::anderson(1), 0.06, 2.0, 0.0).rosFtMin >
          fire_math::rothermel(fire_math::anderson(8), 0.06, 2.0, 0.0).rosFtMin);
}

TEST(rothermel_umidade_de_equilibrio_simard) {
    for (double T = 270; T <= 320; T += 5)
        for (double rh = 0.0; rh <= 1.0; rh += 0.05) {
            const double e = fire_math::equilibriumMoisture(T, rh);
            CHECK_FINITE(e); CHECK(e >= 0.0 && e <= 0.40);
        }
    CHECK(fire_math::equilibriumMoisture(300, 0.2) < fire_math::equilibriumMoisture(300, 0.8));
}

namespace {
// Escolhe uma célula de terra cujos 8 vizinhos também são terra.
bool findInland(const World& w, int& ox, int& oy) {
    for (int y = 2; y < w.side() - 2; ++y)
        for (int x = 2; x < w.side() - 2; ++x) {
            bool ok = true;
            for (int dy = -1; dy <= 1 && ok; ++dy) for (int dx = -1; dx <= 1 && ok; ++dx) ok = !isWater(w.cell(x + dx, y + dy).terrain);
            if (ok && w.cell(x, y).structureId < 0) { ox = x; oy = y; return true; }
        }
    return false;
}
int roofTrial(std::uint64_t seed, StructureType type, double wetness, int hours) {
    World w(tu::smallCfg(seed, 20));
    int x = 0, y = 0;
    if (!findInland(w, x, y)) return -1;
    Structure s; s.id = 9001; s.type = type; s.x = x; s.y = y; s.stage = BuildStage::Ocupada; s.progress = 1.0; s.integrity = 1.0; s.wetness = wetness;
    w.structures.push_back(s);
    w.cell(x, y).structureId = static_cast<std::int32_t>(w.structures.size() - 1);
    GiraV10OmegaEngine om(w);
    int ign = 0;
    for (int h = 0; h < hours; ++h) {
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            Cell& c = w.cell(x + dx, y + dy);
            c.fire = 1.0; c.litter = std::max(c.litter, 2.0); c.u = 6.0; c.v = 0.0;
        }
        w.cell(x, y).precipMmH = 0.0;
        om.step(w);
        ign += om.fire().roofIgnitions;
    }
    return ign;
}
} // namespace

TEST(rothermel_ignicao_de_cobertura_oca_e_casa) {
    const int seca = roofTrial(11, StructureType::Oca, 0.0, 40);
    CHECK_MSG(seca > 0, std::to_string(seca));
    // Palha encharcada: Mf = 0,06 + 0,4 = 0,46 > Mx(FM14) ⇒ ROS = 0 ⇒ nunca acende (mesmo cercada de fogo).
    CHECK(roofTrial(11, StructureType::Oca, 1.0, 40) == 0);
    // Casa de taipa resiste mais que oca: soma de ignições em várias sementes.
    int oca = 0, casa = 0;
    for (std::uint64_t s = 1; s <= 6; ++s) { oca += roofTrial(100 + s, StructureType::Oca, 0.0, 12); casa += roofTrial(100 + s, StructureType::Casa, 0.0, 12); }
    CHECK_MSG(oca > casa, std::to_string(oca) + " vs " + std::to_string(casa));
}

// ───────────── V3 Gompertz–Makeham ─────────────
TEST(gompertz_makeham_identidades) {
    const GmParams p{0.005, 5e-5, 0.09};
    for (double x = 0; x <= 110; x += 1.0) {
        CHECK_NEAR(demo_math::survival(p, x), std::exp(-demo_math::cumHazard(p, x)), 1e-12);
        const double q = demo_math::intervalDeathProb(p, x, 1.0);
        const double viaS = 1.0 - demo_math::survival(p, x + 1.0) / std::max(1e-300, demo_math::survival(p, x));
        if (demo_math::survival(p, x) > 1e-200) CHECK_NEAR(q, viaS, 1e-9);
        CHECK(q >= 0.0 && q <= 1.0);
        // dH/dx = μ(x) (diferença central)
        const double h = 1e-4;
        CHECK_NEAR((demo_math::cumHazard(p, x + h) - demo_math::cumHazard(p, std::max(0.0, x - h))) / (x >= h ? 2 * h : h + x),
                   demo_math::hazard(p, x), 1e-4 * (1 + demo_math::hazard(p, x)));
    }
    const double e0 = demo_math::lifeExpectancy(p, 0.0);
    CHECK_MSG(e0 > 40.0 && e0 < 95.0, std::to_string(e0));
    CHECK(demo_math::lifeExpectancy(p, 60.0) < e0);
    for (double u = 0.01; u < 1.0; u += 0.07) {
        const double t = demo_math::sampleLifetime(p, u);
        CHECK_NEAR(demo_math::survival(p, t), 1.0 - u, 1e-6);
    }
}

TEST(gompertz_makeham_mle_recupera_parametros_com_censura) {
    const GmParams truth{0.004, 6e-5, 0.085};
    Rng rng(77);
    std::vector<demo_math::Obs> obs;
    while (obs.size() < 2500) {
        const double entry = rng.uniform(0.0, 30.0);
        const double u = rng.uniform();
        const double t = demo_math::sampleLifetime(truth, u);
        if (t <= entry) continue;                      // truncamento à esquerda
        const double cens = entry + rng.uniform(10.0, 90.0);
        demo_math::Obs o; o.entry = entry; o.exit = std::min(t, cens); o.died = t <= cens;
        obs.push_back(o);
    }
    const GmParams fit = demo_math::fitMle(obs, GmParams{0.01, 3e-4, 0.07});
    CHECK(demo_math::logLik(fit, obs) >= demo_math::logLik(GmParams{0.01, 3e-4, 0.07}, obs));
    CHECK(demo_math::logLik(fit, obs) >= demo_math::logLik(truth, obs) - 1e-6);
    CHECK_MSG(std::fabs(fit.beta - truth.beta) / truth.beta < 0.15, std::to_string(fit.beta));
    const double eT = demo_math::lifeExpectancy(truth, 0), eF = demo_math::lifeExpectancy(fit, 0);
    CHECK_MSG(std::fabs(eF - eT) / eT < 0.05, std::to_string(eF) + " vs " + std::to_string(eT));
}

// ───────────── V4 Coevolução ─────────────
TEST(coevolucao_virulencia_otima_e_convergencia) {
    for (double g : {0.05, 0.1, 0.3}) for (double mu : {0.001, 0.01}) {
        const double a = coevo_math::optimalVirulence(g, mu);
        CHECK_NEAR(a, g + mu, 1e-12);
        CHECK_NEAR(coevo_math::virulenceGradient(a, g, mu), 0.0, 1e-9);
        CHECK(coevo_math::virulenceGradient(0.5 * a, g, mu) > 0.0);
        CHECK(coevo_math::virulenceGradient(2.0 * a, g, mu) < 0.0);
        // dinâmica adaptativa dα/dt = η α² ∂ ln R0/∂α converge para α* a partir de ambos os lados
        for (double a0 : {0.1 * a, 5.0 * a}) {
            double al = a0;
            for (int k = 0; k < 20000; ++k) al += 0.02 * al * al * coevo_math::virulenceGradient(al, g, mu) / a;
            CHECK_NEAR(al, a, 1e-3 * a);
        }
    }
}

// ───────────── V5 Leontief termodinâmico ─────────────
TEST(leontief_solucao_neumann_dualidade) {
    using namespace econ_math;
    const Mat& A = technicalCoefficients();
    CHECK(spectralRadiusBound(A) < 1.0);   // Hawkins–Simon (cota pela soma de coluna)
    for (const auto& row : A) for (double a : row) CHECK(a >= 0.0);
    Rng rng(3);
    for (int trial = 0; trial < 50; ++trial) {
        Vec d{}; for (auto& v : d) v = rng.uniform(0.0, 100.0);
        Vec x{};
        CHECK(solveLeontief(A, d, x));
        const Vec xn = neumann(A, d, 400);
        for (int i = 0; i < kSectors; ++i) {
            CHECK_NEAR(x[static_cast<std::size_t>(i)], xn[static_cast<std::size_t>(i)], 1e-8 * (1 + x[static_cast<std::size_t>(i)]));
            CHECK(x[static_cast<std::size_t>(i)] >= d[static_cast<std::size_t>(i)] - 1e-9);   // x = d + A x ≥ d
            double r = x[static_cast<std::size_t>(i)] - d[static_cast<std::size_t>(i)];
            for (int j = 0; j < kSectors; ++j) r -= A[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] * x[static_cast<std::size_t>(j)];
            CHECK_NEAR(r, 0.0, 1e-9 * (1 + x[static_cast<std::size_t>(i)]));
        }
        Vec v{}; for (auto& e : v) e = rng.uniform(0.01, 1.0);
        Vec p{};
        CHECK(solveDual(A, v, p));
        double pd = 0, vx = 0;
        for (int i = 0; i < kSectors; ++i) { pd += p[static_cast<std::size_t>(i)] * d[static_cast<std::size_t>(i)]; vx += v[static_cast<std::size_t>(i)] * x[static_cast<std::size_t>(i)]; }
        CHECK_NEAR(pd, vx, 1e-8 * (1 + vx));   // p·d = v·x (dualidade valor-energia)
        for (int i = 0; i < kSectors; ++i) CHECK(p[static_cast<std::size_t>(i)] >= v[static_cast<std::size_t>(i)] - 1e-12);
    }
    for (int s = 0; s < kSectors; ++s) CHECK(sectorName(s) != nullptr && sectorName(s)[0] != '\0');
}

// ───────────── V1 GiraStrata ─────────────
TEST(strata_funcoes_constitutivas) {
    double prev = 1e30;
    for (double F = 0.001; F < 0.5; F += 0.01) {
        const double f = strata_math::greenAmptRate(0.02, 0.11, 0.3, F);
        CHECK(f >= 0.02 && f <= prev + 1e-15); prev = f;
    }
    SoilLayer L; double kp = -1;
    for (double th = L.residual; th <= L.porosity; th += 0.01) { L.theta = th; const double k = strata_math::brooksCoreyK(L); CHECK(k >= kp - 1e-18 && k <= L.ksatMH + 1e-15); kp = k; }
    L.theta = L.porosity; CHECK_NEAR(strata_math::brooksCoreyK(L), L.ksatMH, 1e-12);
    double lp = -1;
    for (double s = 0.5; s < 45; s += 0.5) { const double v = strata_math::lsFactor(1000.0, s); CHECK(v >= lp); lp = v; }
    CHECK(strata_math::rainKineticEnergy(50) > strata_math::rainKineticEnergy(5));
    CHECK(strata_math::rainKineticEnergy(5) > 0.0 && strata_math::rainKineticEnergy(500) < 0.3);
    for (double S = 0; S < 5; S += 0.25) {
        const double q = strata_math::linearReservoirOutflow(S, 240.0, 1.0);
        CHECK(q >= 0.0 && q <= S + 1e-15);
        CHECK_NEAR(q, S * (1 - std::exp(-1.0 / 240.0)), 1e-12);
    }
}

TEST(strata_balanco_hidrico_exato_e_limites_de_umidade) {
    World w(tu::smallCfg(31, 24));
    GiraV10OmegaEngine om(w);
    double worst = 0, sedWorst = 0; int rainH = 0; double peakQ = 0;
    for (int h = 0; h < 120; ++h) {
        const bool storm = h >= 6 && h < 18;
        for (auto& c : w.cells_) c.precipMmH = storm ? (isWater(c.terrain) ? 20.0 : 35.0) : 0.0;
        om.step(w);
        const auto& b = om.strata().lastBalance();
        const double scale = 1.0 + std::fabs(b.storageAfterM) + b.precipM;
        worst = std::max(worst, std::fabs(b.residual()) / scale);
        const double sedScale = 1.0 + b.sedimentDetachedKg;
        sedWorst = std::max(sedWorst, std::fabs(b.sedimentDetachedKg - b.sedimentDepositedKg - b.sedimentExportKg) / sedScale);
        if (storm) { ++rainH; CHECK(b.precipM > 0.0); }
        peakQ = std::max(peakQ, om.strata().maxDischarge());
        for (const auto& sc : om.strata().cells())
            for (const auto& L : sc.layer) { CHECK(L.theta >= L.residual - 1e-12 && L.theta <= L.porosity + 1e-12); }
        for (const auto& sc : om.strata().cells()) { CHECK(sc.pondedM >= 0.0 && sc.aquiferM >= 0.0 && std::isfinite(sc.dischargeM3s)); }
        CHECK(tu::checkInvariants(w) == 0);
    }
    CHECK_MSG(worst < 1e-9, std::to_string(worst));
    CHECK_MSG(sedWorst < 1e-6, std::to_string(sedWorst));
    CHECK(rainH == 12 && peakQ > 0.0);
    CHECK(om.strata().basins() >= 1);
    CHECK(om.strata().meanWaterTableDepth() > 0.0);
}

TEST(strata_d8_aciclico_e_acumulacao) {
    World w(tu::smallCfg(9, 24));
    GiraV10OmegaEngine om(w);
    om.strata().recomputeDrainage(w);
    const auto& cs = om.strata().cells();
    const int n = static_cast<int>(cs.size());
    // Lema L11: seguir receptores D8 termina num exutório em ≤ n passos (sem ciclos).
    for (int i = 0; i < n; ++i) {
        int k = i, steps = 0;
        while (cs[static_cast<std::size_t>(k)].down >= 0 && steps <= n) { k = cs[static_cast<std::size_t>(k)].down; ++steps; }
        CHECK(steps <= n);
    }
    double outlets = 0;
    for (const auto& c : cs) { CHECK(c.accumCells >= 1.0); if (c.down < 0) outlets += c.accumCells; }
    CHECK_NEAR(outlets, static_cast<double>(n), 1e-6);   // toda área drena para algum exutório
}
