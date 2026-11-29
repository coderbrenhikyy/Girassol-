// Projeto Girassol v3.1.0 — omega_science.cpp (Lote 3)
// V2 Rothermel (1972) + Albini (1976) + Anderson (1982/1983) + Byram (1959) + Simard (1968)
// V3 Gompertz–Makeham (tábua de vida e MLE com censura/truncamento)
// V4 coevolução (Anderson & May 1982; corrida armamentista; casamento de traços)
// V5 Leontief em energia + dual de preços + produção de entropia
#include "girassol/detmath.hpp"
#include "girassol/omega.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace girassol::omega {

// ═════════════ V2 Rothermel ═════════════
namespace fire_math {
namespace {
const FuelModel kFm1{"FM1 Capim baixo", 0.034, 3500, 1.0, 0.12, 8000};
const FuelModel kFm3{"FM3 Capim alto", 0.138, 1500, 2.5, 0.25, 8000};
const FuelModel kFm8{"FM8 Serrapilheira de mata fechada", 0.069, 2000, 0.2, 0.30, 8000};
const FuelModel kFm10{"FM10 Serrapilheira + sub-bosque", 0.138, 2000, 1.0, 0.25, 8000};
const FuelModel kThatch{"Cobertura de palha (oca)", 0.25, 1500, 1.0, 0.25, 8000};
} // namespace

const FuelModel& anderson(int m) noexcept {
    switch (m) { case 1: return kFm1; case 3: return kFm3; case 8: return kFm8; case 10: return kFm10; default: return kThatch; }
}

FireBehavior rothermel(const FuelModel& f, double Mf, double windMs, double slopeTan) noexcept {
    FireBehavior r;
    constexpr double ST = 0.0555, Se = 0.010, rhoP = 32.0;
    const double sigma = f.sigma, w0 = f.w0, delta = f.depth;
    const double wn = w0 * (1.0 - ST);
    const double rhoB = w0 / delta;
    const double beta = rhoB / rhoP;
    const double betaOp = 3.348 * girassol::dm::pow(sigma, -0.8189);
    const double s15 = girassol::dm::pow(sigma, 1.5);
    const double gMax = s15 / (495.0 + 0.0594 * s15);
    const double A = 133.0 * girassol::dm::pow(sigma, -0.7913);
    const double rb = beta / betaOp;
    const double gamma = gMax * girassol::dm::pow(rb, A) * girassol::dm::exp(A * (1.0 - rb));
    const double rm = std::min(1.0, std::max(0.0, Mf) / f.mx);
    const double etaM = clampSafe(1.0 - 2.59 * rm + 5.11 * rm * rm - 3.52 * rm * rm * rm, 0.0, 1.0);
    const double etaS = std::min(1.0, 0.174 * girassol::dm::pow(Se, -0.19));
    const double IR = gamma * wn * f.heat * etaM * etaS;                     // BTU/ft²/min
    const double xi = girassol::dm::exp((0.792 + 0.681 * std::sqrt(sigma)) * (beta + 0.1)) / (192.0 + 0.2595 * sigma);
    const double C = 7.47 * girassol::dm::exp(-0.133 * girassol::dm::pow(sigma, 0.55));
    const double B = 0.02526 * girassol::dm::pow(sigma, 0.54);
    const double E = 0.715 * girassol::dm::exp(-3.59e-4 * sigma);
    double U = std::max(0.0, windMs) * 196.850394;                          // ft/min
    U = std::min(U, 0.9 * IR);                                               // limite de vento (Rothermel 1972)
    r.phiW = (U > 0.0) ? C * girassol::dm::pow(U, B) * girassol::dm::pow(rb, -E) : 0.0;
    r.phiS = 5.275 * girassol::dm::pow(beta, -0.3) * slopeTan * slopeTan;
    const double eps = girassol::dm::exp(-138.0 / sigma);
    const double Qig = 250.0 + 1116.0 * std::max(0.0, Mf);
    const double R = (rm >= 1.0) ? 0.0 : IR * xi * (1.0 + r.phiW + r.phiS) / (rhoB * eps * Qig);
    r.rosFtMin = std::isfinite(R) ? std::max(0.0, R) : 0.0;
    r.rosMMin = r.rosFtMin * 0.3048;
    r.reactionKwM2 = IR * 0.18925;
    // Byram: I = H·w_a·R  (kJ/kg · kg/m² · m/s = kW/m)
    const double HkJ = f.heat * 2.326, waKg = wn * 4.88243;
    r.byramKwM = HkJ * waKg * (r.rosMMin / 60.0);
    r.flameM = r.byramKwM > 0 ? 0.0775 * girassol::dm::pow(r.byramKwM, 0.46) : 0.0;
    r.residenceMin = 384.0 / sigma;
    const double mph = std::max(0.0, windMs) * 2.23694;
    r.lengthToWidth = std::max(1.0, 0.936 * girassol::dm::exp(0.2566 * mph) + 0.461 * girassol::dm::exp(-0.1548 * mph) - 0.397);
    return r;
}

double equilibriumMoisture(double tempK, double rh) noexcept {
    const double H = clampSafe(rh, 0.0, 1.0) * 100.0;
    const double T = (tempK - phys::kT0) * 9.0 / 5.0 + 32.0;
    double m;
    if (H < 10.0) m = 0.03229 + 0.281073 * H - 0.000578 * H * T;
    else if (H < 50.0) m = 2.22749 + 0.160107 * H - 0.01478 * T;
    else m = 21.0606 + 0.005565 * H * H - 0.00035 * H * T - 0.483199 * H;
    return clampSafe(m / 100.0, 0.01, 0.40);
}

FuelModel fuelForCell(const Cell& c) noexcept {
    if (c.biomass > 15.0) return kFm10;
    if (c.biomass > 5.0) return kFm8;
    if (c.biomass > 2.0) return kFm3;
    return kFm1;
}
} // namespace fire_math

namespace {
double cellFuelMoisture(const Cell& c) {
    const double rh = climate_math::relativeHumidity(c.q, c.T, c.p);
    return fire_math::equilibriumMoisture(c.T, rh) + 0.3 * clampSafe(c.precipMmH / 5.0, 0.0, 1.0)
         + 0.2 * std::max(0.0, c.soilMoisture - 0.2);
}
} // namespace

void GiraV10OmegaEngine::stepFire(World& w) {
    const int n = w.side();
    FireStats st; st.burnedHaToday = fire_.burnedHaToday; st.roofIgnitions = fire_.roofIgnitions; st.structuresDamaged = fire_.structuresDamaged;
    double flameSum = 0;
    std::vector<double> ros(static_cast<std::size_t>(n * n), 0.0);
    std::vector<double> byram(static_cast<std::size_t>(n * n), 0.0);
    const double cellHa = w.cfg.cellSizeM * w.cfg.cellSizeM / 1e4;
    for (int i = 0; i < n * n; ++i) {
        const Cell& c = w.cells_[static_cast<std::size_t>(i)];
        if (c.fire <= 0.01 || isWater(c.terrain)) continue;
        const double wind = 0.4 * girassol::dm::hypot(c.u, c.v);   // fator de ajuste vento a 10 m → meia-chama
        const auto fb = fire_math::rothermel(fire_math::fuelForCell(c), cellFuelMoisture(c), wind,
                                             girassol::dm::tan(clampSafe(static_cast<double>(c.slopeDeg), 0.0, 60.0) * phys::kPi / 180.0));
        ros[static_cast<std::size_t>(i)] = fb.rosMMin; byram[static_cast<std::size_t>(i)] = fb.byramKwM * c.fire;
        ++st.burningCells;
        st.maxRosMMin = std::max(st.maxRosMMin, fb.rosMMin);
        st.maxByramKwM = std::max(st.maxByramKwM, fb.byramKwM * c.fire);
        flameSum += fb.flameM;
        // Elipse de crescimento em 1 h (Anderson 1983): A = π/4 · (R t)² / LW
        const double len = fb.rosMMin * 60.0;
        st.burnedHaToday += std::min(cellHa * c.fire, phys::kPi / 4.0 * len * len / fb.lengthToWidth / 1e4);
    }
    st.meanFlameM = st.burningCells ? flameSum / st.burningCells : 0.0;
    // Ignição de coberturas (ocas/casas) por exposição a frentes VIZINHAS (o dano do fogo na própria célula
    // já é aplicado por weather.cpp — sem dupla contagem).
    if (feedbackEnabled && st.burningCells > 0) {
        const auto& thatch = fire_math::anderson(14);
        for (auto& s : w.structures) {
            if (s.destroyed || s.stage < BuildStage::Cobertura) continue;
            if (!w.inBounds(s.x, s.y)) continue;
            Cell& c = w.cell(s.x, s.y);
            double exposure = 0.0;
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy) continue;
                const int nx = s.x + dx, ny = s.y + dy;
                if (!w.inBounds(nx, ny)) continue;
                const Cell& o = w.cell(nx, ny);
                if (o.fire <= 0.01) continue;
                // vento soprando da frente para a estrutura amplifica (1 + cos θ)
                const double wl = girassol::dm::hypot(o.u, o.v);
                const double align = wl > 1e-6 ? (-(dx * o.u + dy * o.v) / (wl * girassol::dm::hypot(dx, dy))) : 0.0;
                exposure = std::max(exposure, o.fire * (1.0 + align) * std::min(1.0, byram[static_cast<std::size_t>(w.idx(nx, ny))] / 2000.0 + 0.2));
            }
            if (exposure <= 0) continue;
            const double mf = 0.06 + 0.4 * clampSafe(s.wetness, 0.0, 1.0) + 0.3 * clampSafe(c.precipMmH / 5.0, 0.0, 1.0);
            const auto fb = fire_math::rothermel(thatch, mf, 0.4 * girassol::dm::hypot(c.u, c.v), 0.0);
            if (fb.rosMMin <= 0) continue;
            const double typeF = s.type == StructureType::Oca ? 1.0 : 0.3;   // casa de taipa/barro resiste mais
            const double pIgn = 1.0 - girassol::dm::exp(-0.08 * exposure * typeF * std::min(3.0, fb.rosMMin / 5.0));
            const double u = rng_.uniform();
            if (u >= pIgn) continue;
            ++st.roofIgnitions; ++st.structuresDamaged;
            s.integrity = clampSafe(s.integrity - 0.35 * typeF * (1.0 - mf / thatch.mx), 0.0, 1.0);
            if (!isWater(c.terrain)) c.fire = std::max(c.fire, 0.2);
            if (s.integrity <= 0.05) {
                s.destroyed = true; s.stage = BuildStage::Ruina; c.structureId = -1;
                for (auto& z : w.citizens) if (z.homeId == static_cast<std::int32_t>(s.id)) z.homeId = -1;
                w.log(LogKind::Evento, s.ownerId, std::string(s.type == StructureType::Oca ? "Oca" : "Casa") + " consumida pelo fogo (ignição da cobertura, Rothermel)");
            } else {
                w.log(LogKind::Evento, s.ownerId, std::string("Cobertura da ") + (s.type == StructureType::Oca ? "oca" : "casa") + " pegou fogo com a frente vizinha");
            }
        }
    }
    fire_ = st;
}

// ═════════════ V3 Gompertz–Makeham ═════════════
namespace demo_math {
double hazard(const GmParams& p, double x) noexcept { return p.lambda + p.alpha * girassol::dm::exp(p.beta * x); }
double cumHazard(const GmParams& p, double x) noexcept {
    return p.lambda * x + (p.alpha / p.beta) * girassol::dm::expm1(p.beta * x);
}
double survival(const GmParams& p, double x) noexcept { return girassol::dm::exp(-cumHazard(p, x)); }
double intervalDeathProb(const GmParams& p, double x, double h) noexcept {
    return -girassol::dm::expm1(-(cumHazard(p, x + h) - cumHazard(p, x)));
}
double lifeExpectancy(const GmParams& p, double a) noexcept {
    // e(a) = ∫_a^∞ S(x)/S(a) dx — Simpson composto até S/S(a) < 1e-9 (no máx. 200 anos)
    const double Ha = cumHazard(p, a);
    const double h = 0.25; double sum = 0.0;
    const int n = 800;
    for (int k = 0; k <= n; ++k) {
        const double x = a + k * h;
        const double f = girassol::dm::exp(-(cumHazard(p, x) - Ha));
        const double wgt = (k == 0 || k == n) ? 1.0 : (k % 2 ? 4.0 : 2.0);
        sum += wgt * f;
        if (f < 1e-9 && k % 2 == 0) { sum -= wgt * f; sum += f; return sum * h / 3.0; }
    }
    return sum * h / 3.0;
}
double sampleLifetime(const GmParams& p, double u) noexcept {
    const double target = -girassol::dm::log(std::max(1e-300, 1.0 - u));
    double lo = 0, hi = 250;
    for (int it = 0; it < 100; ++it) { const double m = 0.5 * (lo + hi); (cumHazard(p, m) < target ? lo : hi) = m; }
    return 0.5 * (lo + hi);
}
double logLik(const GmParams& p, const std::vector<Obs>& obs) noexcept {
    double ll = 0;
    for (const auto& o : obs) {
        if (o.exit < o.entry) continue;
        ll -= cumHazard(p, o.exit) - cumHazard(p, o.entry);
        if (o.died) ll += girassol::dm::log(std::max(1e-300, hazard(p, o.exit)));
    }
    return ll;
}
GmParams fitMle(const std::vector<Obs>& obs, GmParams start) {
    using V = std::array<double, 3>;
    auto toP = [](const V& v) { return GmParams{girassol::dm::exp(v[0]), girassol::dm::exp(v[1]), girassol::dm::exp(v[2])}; };
    auto f = [&](const V& v) {
        if (v[2] > girassol::dm::log(0.5) || v[2] < girassol::dm::log(1e-3) || v[0] < girassol::dm::log(1e-7) || v[1] < girassol::dm::log(1e-9)) return 1e300;
        const double ll = logLik(toP(v), obs);
        return std::isfinite(ll) ? -ll : 1e300;
    };
    std::array<V, 4> s{};
    s[0] = {girassol::dm::log(start.lambda), girassol::dm::log(start.alpha), girassol::dm::log(start.beta)};
    for (int i = 1; i < 4; ++i) { s[static_cast<std::size_t>(i)] = s[0]; s[static_cast<std::size_t>(i)][static_cast<std::size_t>(i - 1)] += 0.5; }
    std::array<double, 4> fv{};
    for (int i = 0; i < 4; ++i) fv[static_cast<std::size_t>(i)] = f(s[static_cast<std::size_t>(i)]);
    for (int it = 0; it < 600; ++it) {
        std::array<int, 4> id{0, 1, 2, 3};
        std::sort(id.begin(), id.end(), [&](int a, int b) { return fv[static_cast<std::size_t>(a)] < fv[static_cast<std::size_t>(b)]; });
        std::array<V, 4> s2{}; std::array<double, 4> f2{};
        for (int i = 0; i < 4; ++i) { s2[static_cast<std::size_t>(i)] = s[static_cast<std::size_t>(id[static_cast<std::size_t>(i)])]; f2[static_cast<std::size_t>(i)] = fv[static_cast<std::size_t>(id[static_cast<std::size_t>(i)])]; }
        s = s2; fv = f2;
        if (std::fabs(fv[3] - fv[0]) < 1e-10 * (1.0 + std::fabs(fv[0]))) break;
        V c{}; for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) c[static_cast<std::size_t>(k)] += s[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)] / 3.0;
        auto lerp = [&](double t) { V r{}; for (int k = 0; k < 3; ++k) r[static_cast<std::size_t>(k)] = c[static_cast<std::size_t>(k)] + t * (s[3][static_cast<std::size_t>(k)] - c[static_cast<std::size_t>(k)]); return r; };
        const V xr = lerp(-1.0); const double fr = f(xr);
        if (fr < fv[0]) {
            const V xe = lerp(-2.0); const double fe = f(xe);
            if (fe < fr) { s[3] = xe; fv[3] = fe; } else { s[3] = xr; fv[3] = fr; }
        } else if (fr < fv[2]) { s[3] = xr; fv[3] = fr; }
        else {
            const V xc = lerp(fr < fv[3] ? -0.5 : 0.5); const double fc = f(xc);
            if (fc < std::min(fr, fv[3])) { s[3] = xc; fv[3] = fc; }
            else {
                for (int i = 1; i < 4; ++i) {
                    for (int k = 0; k < 3; ++k) s[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)] = s[0][static_cast<std::size_t>(k)] + 0.5 * (s[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)] - s[0][static_cast<std::size_t>(k)]);
                    fv[static_cast<std::size_t>(i)] = f(s[static_cast<std::size_t>(i)]);
                }
            }
        }
    }
    std::size_t best = 0; for (std::size_t i = 1; i < 4; ++i) if (fv[i] < fv[best]) best = i;
    return toP(s[best]);
}
} // namespace demo_math

void GiraV10OmegaEngine::stepDemography(World& w) {
    for (const auto& z : w.citizens) {
        auto it = lifeIndex_.find(z.id);
        if (it == lifeIndex_.end()) {
            lifeIndex_[z.id] = lifeObs_.size();
            lifeObs_.push_back({z.ageYears, z.ageYears, !z.alive});
            continue;
        }
        auto& o = lifeObs_[it->second];
        if (o.died) continue;
        o.exit = std::max(o.exit, z.ageYears);
        if (!z.alive) o.died = true;
    }
    // Cidadãos removidos do vetor sem marca de morte são tratados como censurados (já registrados).
    if (lifeObs_.size() > 4096) {
        std::vector<demo_math::Obs> keep; keep.reserve(lifeObs_.size());
        std::unordered_map<std::uint32_t, std::size_t> idx;
        std::size_t dropped = 0;
        std::vector<std::pair<std::uint32_t, std::size_t>> pairs(lifeIndex_.begin(), lifeIndex_.end());  // det-ok: std::sort logo abaixo
        std::sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        for (const auto& [id, k] : pairs) {
            if (lifeObs_[k].died && dropped < 1024) { ++dropped; continue; }
            idx[id] = keep.size(); keep.push_back(lifeObs_[k]);
        }
        lifeObs_ = std::move(keep); lifeIndex_ = std::move(idx);
    }
}
const std::vector<demo_math::Obs>& GiraV10OmegaEngine::lifeObservations() const noexcept { return lifeObs_; }

// ═════════════ V4 Coevolução ═════════════
namespace coevo_math {
double optimalVirulence(double gamma, double mu) noexcept { return gamma + mu; }
double virulenceGradient(double a, double gamma, double mu) noexcept {
    const double al = std::max(1e-9, a);
    return 1.0 / (2.0 * al) - 1.0 / (gamma + mu + al);
}
} // namespace coevo_math

void GiraV10OmegaEngine::stepCoevolutionDaily(World& w) {
    const auto& P = pathogenTable();
    const int pop = std::max(1, w.population());
    std::array<int, kPathogens> infected{};
    for (const auto& z : w.citizens) if (z.alive)
        for (int p = 0; p < kPathogens; ++p) if (z.inf[static_cast<std::size_t>(p)].st == InfState::I || z.inf[static_cast<std::size_t>(p)].st == InfState::E) ++infected[static_cast<std::size_t>(p)];
    const double e0 = std::max(10.0, demo_math::lifeExpectancy(gm_, 0.0));
    const double mu = 1.0 / (e0 * 365.0);
    for (int p = 0; p < kPathogens; ++p) {
        const auto up = static_cast<std::size_t>(p);
        const double prev = static_cast<double>(infected[up]) / pop;
        auto& r = coevo_.hostResistance[up];
        r = clampSafe(r + 0.02 * prev * (1.0 - r) - 0.002 * r, 0.0, 1.0);      // seleção − custo
        auto& a = coevo_.virulence[up];
        if (a <= 0) a = 0.5 / std::max(1.0, P[up].infectDays);
        const double gamma = 1.0 / std::max(0.5, P[up].infectDays);
        // dinâmica adaptativa: dα/dt = η α² ∂ ln R0/∂α  (η pequeno; ponto fixo estável em α* = γ+μ)
        a = clampSafe(a + 0.05 * a * a * coevo_math::virulenceGradient(a, gamma, mu) * (0.2 + prev), 1e-4, 5.0);
    }
    int hunts = 0, ok = 0;
    for (const auto& h : w.huntsToday) { ++hunts; ok += h.success ? 1 : 0; }
    double skill = 0; int nz = 0;
    for (const auto& z : w.citizens) if (z.alive) { skill += z.skillHunt; ++nz; }
    coevo_.hunterSkill = nz ? skill / nz : coevo_.hunterSkill;
    if (hunts > 0) {
        const double s = static_cast<double>(ok) / hunts;
        coevo_.preyVigilance = clampSafe(coevo_.preyVigilance + 0.02 * (s - 0.3) - 0.002 * (coevo_.preyVigilance - 0.2), 0.0, 1.0);
    }
    double poll = 0; int land = 0;
    for (const auto& c : w.cells_) if (!isWater(c.terrain)) {
        poll += c.fauna[static_cast<std::size_t>(Taxon::Himenoptero)] + c.fauna[static_cast<std::size_t>(Taxon::Lepidoptero)]; ++land;
    }
    poll = land ? clampSafe(poll / (2.0 * land), 0.0, 2.0) : 0.0;
    const double d = coevo_.flowerDepth, t = coevo_.pollinatorTongue;
    coevo_.flowerDepth = clampSafe(d + 0.01 * poll * (t - d + 0.02), 0.0, 3.0);   // flores "fogem" levemente (exploração)
    coevo_.pollinatorTongue = clampSafe(t + 0.01 * poll * (d - t), 0.0, 3.0);
    ++coevo_.days;
}

// ═════════════ V5 Economia termodinâmica ═════════════
const char* sectorName(int s) noexcept {
    static const char* k[kSectors] = {"Água", "Alimento", "Madeira", "Fibra", "Pedra", "Ervas", "Ferramentas", "Remédios", "Abrigo"};
    return (s >= 0 && s < kSectors) ? k[s] : "?";
}
namespace econ_math {
const Mat& technicalCoefficients() noexcept {
    // A[i][j] = MJ do setor i consumidos por MJ produzido no setor j (colunas somam < 1 ⇒ Hawkins–Simon)
    static const Mat A = [] {
        Mat m{};
        auto set = [&](int i, int j, double v) { m[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = v; };
        set(6, 0, 0.02);
        set(0, 1, 0.05); set(1, 1, 0.05); set(2, 1, 0.10); set(3, 1, 0.02); set(6, 1, 0.06); set(8, 1, 0.02);
        set(0, 2, 0.01); set(1, 2, 0.08); set(6, 2, 0.10);
        set(0, 3, 0.02); set(1, 3, 0.06); set(6, 3, 0.04);
        set(1, 4, 0.10); set(2, 4, 0.02); set(6, 4, 0.08);
        set(0, 5, 0.03); set(1, 5, 0.05);
        set(1, 6, 0.08); set(2, 6, 0.20); set(3, 6, 0.10); set(4, 6, 0.25);
        set(0, 7, 0.10); set(1, 7, 0.04); set(2, 7, 0.05); set(5, 7, 0.40); set(6, 7, 0.03);
        set(0, 8, 0.02); set(1, 8, 0.08); set(2, 8, 0.30); set(3, 8, 0.15); set(4, 8, 0.10); set(6, 8, 0.05);
        return m;
    }();
    return A;
}
namespace {
bool gauss(Mat M, Vec b, Vec& x) noexcept {
    for (int c = 0; c < kSectors; ++c) {
        int piv = c;
        for (int r = c + 1; r < kSectors; ++r)
            if (std::fabs(M[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]) > std::fabs(M[static_cast<std::size_t>(piv)][static_cast<std::size_t>(c)])) piv = r;
        if (std::fabs(M[static_cast<std::size_t>(piv)][static_cast<std::size_t>(c)]) < 1e-12) return false;
        std::swap(M[static_cast<std::size_t>(c)], M[static_cast<std::size_t>(piv)]);
        std::swap(b[static_cast<std::size_t>(c)], b[static_cast<std::size_t>(piv)]);
        for (int r = c + 1; r < kSectors; ++r) {
            const double f = M[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] / M[static_cast<std::size_t>(c)][static_cast<std::size_t>(c)];
            for (int k = c; k < kSectors; ++k) M[static_cast<std::size_t>(r)][static_cast<std::size_t>(k)] -= f * M[static_cast<std::size_t>(c)][static_cast<std::size_t>(k)];
            b[static_cast<std::size_t>(r)] -= f * b[static_cast<std::size_t>(c)];
        }
    }
    for (int r = kSectors - 1; r >= 0; --r) {
        double s = b[static_cast<std::size_t>(r)];
        for (int k = r + 1; k < kSectors; ++k) s -= M[static_cast<std::size_t>(r)][static_cast<std::size_t>(k)] * x[static_cast<std::size_t>(k)];
        x[static_cast<std::size_t>(r)] = s / M[static_cast<std::size_t>(r)][static_cast<std::size_t>(r)];
    }
    return true;
}
} // namespace
bool solveLeontief(const Mat& A, const Vec& d, Vec& x) noexcept {
    Mat M{};
    for (int i = 0; i < kSectors; ++i) for (int j = 0; j < kSectors; ++j)
        M[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = (i == j ? 1.0 : 0.0) - A[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
    return gauss(M, d, x);
}
bool solveDual(const Mat& A, const Vec& v, Vec& p) noexcept {
    Mat M{};
    for (int i = 0; i < kSectors; ++i) for (int j = 0; j < kSectors; ++j)
        M[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = (i == j ? 1.0 : 0.0) - A[static_cast<std::size_t>(j)][static_cast<std::size_t>(i)];
    return gauss(M, v, p);
}
Vec neumann(const Mat& A, const Vec& d, int terms) noexcept {
    Vec sum = d, term = d;
    for (int t = 1; t < terms; ++t) {
        Vec nx{};
        for (int i = 0; i < kSectors; ++i) for (int j = 0; j < kSectors; ++j)
            nx[static_cast<std::size_t>(i)] += A[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] * term[static_cast<std::size_t>(j)];
        term = nx;
        for (int i = 0; i < kSectors; ++i) sum[static_cast<std::size_t>(i)] += term[static_cast<std::size_t>(i)];
    }
    return sum;
}
double spectralRadiusBound(const Mat& A) noexcept {
    double m = 0;
    for (int j = 0; j < kSectors; ++j) {
        double s = 0; for (int i = 0; i < kSectors; ++i) s += std::fabs(A[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]);
        m = std::max(m, s);
    }
    return m;
}
} // namespace econ_math

void GiraV10OmegaEngine::stepEconomyDaily(World& w, const DailySummary& d) {
    using namespace econ_math;
    const double pop = std::max(0, d.population);
    int built = 0; for (const auto& s : w.structures) if (!s.destroyed && s.stage == BuildStage::Ocupada) ++built;
    int treat = 0; for (int t : w.treatmentsToday) treat += t;
    int weapons = 0; for (const auto& c : w.craftedToday) weapons += c.weapon ? 1 : 0;
    Vec dem{};
    // demanda final diária em MJ (2150 kcal ≈ 9 MJ de alimento por pessoa; lenha para cocção e aquecimento)
    const double cold = clampSafe((295.0 - d.meanT) / 15.0, 0.0, 1.0);
    dem[0] = 0.3 * pop; dem[1] = 9.0 * pop; dem[2] = (3.0 + 4.0 * cold) * pop; dem[3] = 0.2 * pop;
    dem[4] = 0.1 * pop; dem[5] = 0.05 * pop; dem[6] = 0.1 * pop + 0.5 * weapons;
    dem[7] = 0.05 * pop + 0.2 * treat; dem[8] = 0.5 * pop + 0.1 * built;
    static constexpr Vec v{0.05, 0.25, 0.15, 0.30, 0.40, 0.30, 0.60, 0.50, 0.35};   // trabalho metabólico direto [MJ/MJ]
    econ_.finalDemand = dem;
    econ_.solved = solveLeontief(technicalCoefficients(), dem, econ_.grossOutput) && solveDual(technicalCoefficients(), v, econ_.embodiedIntensity);
    if (!econ_.solved) return;
    double metab = 0, sx = 0, sd = 0;
    for (int i = 0; i < kSectors; ++i) {
        metab += v[static_cast<std::size_t>(i)] * econ_.grossOutput[static_cast<std::size_t>(i)];
        sx += econ_.grossOutput[static_cast<std::size_t>(i)]; sd += dem[static_cast<std::size_t>(i)];
    }
    econ_.metabolicMJDay = metab;
    econ_.exergyEfficiency = sx > 0 ? sd / sx : 0.0;
    const double tEnv = std::max(250.0, d.meanT), tBody = 310.15;
    // Calor dissipado (trabalho + consumo final) transferido do corpo (310 K) para o ambiente: σ = Q(1/T_env − 1/T_body) ≥ 0
    econ_.entropyJPerKDay = (metab + sd) * 1e6 * std::max(0.0, 1.0 / tEnv - 1.0 / tBody);
    econ_.cumulativeOutputMJ += sx;
}

} // namespace girassol::omega
