// Projeto Girassol v3.1.0 — climate.cpp
// Balanço radiativo semi-implícito, transporte de Budyko–Sellers, Priestley–Taylor,
// ajuste de saturação + autoconversão de Kessler, convecção Betts–Miller simplificada,
// advecção upwind (CFL<=0.9 com subpassos), difusão explícita estável (d<=0.24),
// hidrologia de balde com roteamento D8. Ver DOCS §2 e Teoremas T1–T5.
#include "girassol/detmath.hpp"
#include "girassol/world.hpp"

#include <vector>

namespace girassol {
using namespace phys;

namespace climate_math {

double saturationVaporPressure(double T) noexcept {
    const double tc = clampSafe(T - kT0, -90.0, 70.0);
    if (tc >= 0.0) return 610.94 * girassol::dm::exp(17.625 * tc / (tc + 243.04));   // sobre água
    return 611.21 * girassol::dm::exp(22.587 * tc / (tc + 273.86));                  // sobre gelo
}

double saturationSpecificHumidity(double T, double p) noexcept {
    const double es = std::min(saturationVaporPressure(T), 0.5 * p);   // garante denominador > 0
    return kEps * es / (p - (1.0 - kEps) * es);
}

double relativeHumidity(double q, double T, double p) noexcept {
    const double qs = saturationSpecificHumidity(T, p);
    return clampSafe(q / std::max(qs, 1e-9), 0.0, 1.5);
}

double dewPoint(double q, double p) noexcept {
    // Inversa exata de saturationVaporPressure: ramo líquido para e >= e_s(0 °C), senão ponto de geada (gelo).
    const double qq = clampSafe(q, 1e-9, 0.25);
    const double e = qq * p / (kEps + (1.0 - kEps) * qq);
    if (e >= 610.94) { const double g = girassol::dm::log(e / 610.94); return kT0 + 243.04 * g / (17.625 - g); }
    const double g = girassol::dm::log(e / 611.21);
    return kT0 + 273.86 * g / (22.587 - g);
}

double moistLapseRate(double T, double p) noexcept {
    const double es = std::min(saturationVaporPressure(T), 0.5 * p);
    const double rs = kEps * es / (p - es);
    const double num = kG * (1.0 + kLv * rs / (kRd * T));
    const double den = kCp + kLv * kLv * rs * kEps / (kRd * T * T);
    return num / den;
}

double priestleyTaylorEt(double rn, double T, double p) noexcept {
    const double tc = clampSafe(T - kT0, -40.0, 60.0);
    const double es = saturationVaporPressure(T);
    const double delta = es * 17.625 * 243.04 / sq(tc + 243.04);  // de_s/dT [Pa/K]
    const double gamma = kCp * p / (kEps * kLv);                    // psicrométrica [Pa/K]
    return 1.26 * delta / (delta + gamma) * std::max(0.0, rn) / kLv;
}

double leafAreaIndex(double B) noexcept { return 0.5 + 5.5 * (1.0 - girassol::dm::exp(-0.12 * std::max(0.0, B))); }
double canopyHeight(double B) noexcept { return 2.0 + 25.0 * (1.0 - girassol::dm::exp(-0.1 * std::max(0.0, B))); }

double penmanMonteithEt(double rn, double T, double p, double q, double wind, double lai, double h, bool daylight) noexcept {
    // FAO-56 (Allen et al. 1998): λE = [Δ (Rn − G) + ρ_a c_p VPD / r_a] / [Δ + γ (1 + r_s / r_a)]
    const double tc = clampSafe(T - kT0, -40.0, 60.0);
    const double es = saturationVaporPressure(T);
    const double qq = std::max(0.0, q);
    const double ea = std::min(es, qq * p / (kEps + (1.0 - kEps) * qq));
    const double vpd = std::max(0.0, es - ea);
    const double delta = es * 17.625 * 243.04 / sq(tc + 243.04);
    const double gamma = kCp * p / (kEps * kLv);
    const double rhoA = p / (kRd * std::max(200.0, T));
    h = std::max(0.1, h);
    const double z = h + 2.0, d = 0.67 * h, z0m = 0.123 * h, z0h = 0.1 * z0m;
    const double uz = std::max(0.5, std::fabs(wind));
    const double ra = girassol::dm::log((z - d) / z0m) * girassol::dm::log((z - d) / z0h) / (0.41 * 0.41 * uz);   // s/m
    const double rs = daylight ? 200.0 / std::max(0.1, lai) : 2000.0;                            // s/m
    const double G = daylight ? 0.1 * std::max(0.0, rn) : 0.0;
    const double le = (delta * std::max(0.0, rn - G) + rhoA * kCp * vpd / ra) / (delta + gamma * (1.0 + rs / ra));
    return std::max(0.0, le) / kLv;
}

double understoryTemperature(double T, double B, double daylight) noexcept {
    // Dossel amortece extremos: resfria até 3 K ao meio-dia, aquece até 1 K à noite (De Frenne et al. 2019).
    const double cov = 1.0 - girassol::dm::exp(-0.15 * std::max(0.0, B));
    const double dl = clampSafe(daylight, 0.0, 1.0);
    return T - cov * (3.0 * dl - 1.0 * (1.0 - dl));
}

double semiImplicitRadiativeT(double T, double F, double eps, double C, double dt) noexcept {
    // Linearização de Newton de T^4 em torno de T_n: incondicionalmente estável (Teorema T1).
    const double t3 = T * T * T;
    const double num = F - eps * kSigmaSB * t3 * T;
    return T + dt * num / (C + 4.0 * eps * kSigmaSB * t3 * dt);
}

ColumnResult columnMoistureStep(double T, double p, double q, double qc, double M, double dt) noexcept {
    ColumnResult r{std::max(0.0, q), std::max(0.0, qc), 0.0, 0.0};
    const double qs = saturationSpecificHumidity(T, p);
    const double fac = 1.0 + kLv * kLv * qs / (kCp * kRv * T * T);   // correção de Clausius–Clapeyron
    if (r.q > qs) {
        const double dq = (r.q - qs) / fac;
        r.q -= dq; r.qc += dq; r.latentJm2 += kLv * dq * M;
    } else if (r.qc > 0.0) {
        const double de = std::min(r.qc, (qs - r.q) / fac);
        r.q += de; r.qc -= de; r.latentJm2 -= kLv * de * M;
    }
    constexpr double qc0 = 5e-4, kAuto = 1e-3;                        // Kessler (1969)
    if (r.qc > qc0) {
        const double dp = (r.qc - qc0) * (1.0 - girassol::dm::exp(-kAuto * dt));
        r.qc -= dp; r.precipKgM2 = dp * M;
    }
    return r;
}

double capeEstimate(double Ts, double qsurf, double p0, double envLapse) noexcept {
    const double Td = std::min(Ts, dewPoint(qsurf, p0));
    const double zLcl = 125.0 * (Ts - Td);
    double Tp = Ts - 9.8e-3 * zLcl;
    double cape = 0.0;
    constexpr double dz = 250.0;
    for (double z = zLcl; z < 12000.0; z += dz) {
        const double pz = p0 * girassol::dm::exp(-z / 8000.0);
        const double Te = Ts - envLapse * z;
        if (Te < 180.0) break;
        const double buoy = kG * (Tp - Te) / Te;
        if (buoy > 0) cape += buoy * dz;
        else if (cape > 0 && z > zLcl + 3000) break;                   // nível de equilíbrio
        Tp -= moistLapseRate(Tp, pz) * dz;
    }
    return clampSafe(cape, 0.0, 7000.0);
}

double hailDiameterCm(double cape) noexcept {
    const double w = 0.5 * std::sqrt(2.0 * std::max(0.0, cape));     // corrente ascendente c/ entranhamento
    return girassol::dm::pow(w / 9.0, 1.25);                                   // v_t = 9 D^0.8 (D em cm)
}

double potentialIntensity(double sst, double Ta, double qa, double p) noexcept {
    constexpr double ckcd = 0.8, To = 210.0;
    const double dk = kCp * (sst - Ta) + kLv * (saturationSpecificHumidity(sst, p) - qa);
    const double v2 = ckcd * (sst - To) / To * std::max(0.0, dk);
    return 0.8 * std::sqrt(v2);                                       // redução ao nível de 10 m
}

double hollandWind(double vmax, double rmax, double r, double B) noexcept {
    if (r <= 1e-6 || rmax <= 0) return 0.0;
    const double x = girassol::dm::pow(rmax / r, B);
    return vmax * std::sqrt(x * girassol::dm::exp(1.0 - x));
}

double rankineWind(double vmax, double rmax, double r) noexcept {
    if (rmax <= 0) return 0.0;
    return r < rmax ? vmax * r / rmax : vmax * rmax / std::max(r, 1e-9);
}

const char* enhancedFujita(double v) noexcept {
    if (v < 29) return "abaixo de EF0";
    if (v < 38) return "EF0";
    if (v < 50) return "EF1";
    if (v < 61) return "EF2";
    if (v < 74) return "EF3";
    if (v < 90) return "EF4";
    return "EF5";
}

const char* saffirSimpson(double v) noexcept {
    if (v < 18) return "Depressao Tropical";
    if (v < 33) return "Tempestade Tropical";
    if (v < 43) return "Categoria 1";
    if (v < 50) return "Categoria 2";
    if (v < 58) return "Categoria 3";
    if (v < 70) return "Categoria 4";
    return "Categoria 5";
}

double gutenbergRichterSample(double u, double mMin, double mMax, double b) noexcept {
    const double uu = clampSafe(u, 0.0, 1.0 - 1e-12);
    const double span = 1.0 - girassol::dm::pow(10.0, -b * (mMax - mMin));
    return mMin - girassol::dm::log10(1.0 - uu * span) / b;
}

double mercalliIntensity(double M, double distKm, double depthKm) noexcept {
    const double R = std::max(1.0, std::sqrt(distKm * distKm + depthKm * depthKm));
    return clampSafe(1.5 + 1.5 * M - 3.0 * girassol::dm::log10(R), 1.0, 12.0);
}

double tsunamiHeight(double M, double distKm) noexcept {
    if (M < 6.5) return 0.0;
    return girassol::dm::pow(10.0, 0.5 * M - 3.0) / std::sqrt(1.0 + std::max(0.0, distKm) / 100.0);
}

double slopeFactorOfSafety(double slopeDeg, double wet) noexcept {
    const double b = slopeDeg * kPi / 180.0;
    if (b < 1e-3) return 10.0;
    constexpr double c = 5000.0, gam = 18000.0, gamW = 9810.0, z = 2.0, phi = 32.0 * kPi / 180.0;
    const double m = clampSafe(wet, 0.0, 1.0);
    return c / (gam * z * girassol::dm::sin(b) * girassol::dm::cos(b)) + (1.0 - m * gamW / gam) * girassol::dm::tan(phi) / girassol::dm::tan(b);
}

double bagnoldThreshold(double d, double theta) noexcept {
    const double ust = 0.1 * std::sqrt((2650.0 - 1.2) / 1.2 * kG * d);
    const double moist = 1.0 + 20.0 * std::max(0.0, theta - 0.02);
    return ust * moist / 0.4 * girassol::dm::log(10.0 / 1e-3);                 // converte u* -> U10
}

double lightningFlashRate(double H) noexcept { return 3.44e-5 * girassol::dm::pow(std::max(0.0, H), 4.9); }

} // namespace climate_math

namespace {
using namespace climate_math;

double surfaceAlbedo(const Cell& c) {
    if (c.snowMm > 5.0) return 0.75;
    if (c.terrain == Terrain::Ocean || c.terrain == Terrain::Lake || c.terrain == Terrain::River) return 0.06;
    const double cover = 1.0 - girassol::dm::exp(-0.15 * c.biomass);
    return 0.25 * (1.0 - cover) + 0.13 * cover;
}
double heatCapacity(const Cell& c) {
    switch (c.terrain) {
        case Terrain::Ocean: return 4.0e7;
        case Terrain::Lake: case Terrain::River: return 1.5e7;
        case Terrain::Wetland: return 4.0e6;
        default: return 1.5e6;
    }
}
double referenceTemperature(const World& w, const Cell& c) {
    const double doy = w.dayOfYear();
    // Climatologia regional (Rio de Janeiro ~ 23.5 °C média anual, amplitude sazonal ~ 3 K).
    return 296.7 + 3.0 * girassol::dm::cos(2.0 * kPi * (doy - 40.0) / 365.25) - 6.5e-3 * c.elevation
           + 1.2 * w.climate.enso;
}

/// Advecção upwind (donor-cell), forma advectiva monótona: com CFL_x + CFL_y <= 0.9 cada valor novo é
/// combinação convexa de valores antigos (princípio do máximo discreto, Lema L3). Fronteira aberta:
/// o ar que entra pelo lado a barlavento traz o estado do ambiente de grande escala (média do domínio no
/// início do passo), evitando que anomalias na borda virem reservatórios infinitos.
void advect(World& w, std::vector<double>& f, const std::vector<double>& U, const std::vector<double>& V,
            double dt, double dx) {
    const int n = w.side();
    double env = 0.0;
    for (double v : f) env += v;
    env /= static_cast<double>(std::max<std::size_t>(1, f.size()));
    double vmax = 1e-9;
    for (std::size_t i = 0; i < U.size(); ++i) vmax = std::max(vmax, std::max(std::fabs(U[i]), std::fabs(V[i])));
    const int nsub = std::max(1, static_cast<int>(std::ceil(2.0 * vmax * dt / dx / 0.9)));
    const double c = dt / nsub / dx;
    std::vector<double> g(f.size());
    for (int s = 0; s < nsub; ++s) {
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                const int i = w.idx(x, y);
                auto at = [&](int xx, int yy) { return (xx < 0 || yy < 0 || xx >= n || yy >= n) ? env : f[static_cast<std::size_t>(w.idx(xx, yy))]; };
                const double u = U[static_cast<std::size_t>(i)], v = V[static_cast<std::size_t>(i)];
                const double fx = u > 0 ? (f[static_cast<std::size_t>(i)] - at(x - 1, y)) : (at(x + 1, y) - f[static_cast<std::size_t>(i)]);
                const double fy = v > 0 ? (f[static_cast<std::size_t>(i)] - at(x, y - 1)) : (at(x, y + 1) - f[static_cast<std::size_t>(i)]);
                g[static_cast<std::size_t>(i)] = f[static_cast<std::size_t>(i)] - c * (u * fx + v * fy);
            }
        }
        f.swap(g);
    }
}

void diffuse(World& w, std::vector<double>& f, double K, double dt, double dx) {
    const int n = w.side();
    const double dTotal = K * dt / (dx * dx);
    const int nsub = std::max(1, static_cast<int>(std::ceil(dTotal / 0.24)));
    const double d = dTotal / nsub;
    std::vector<double> g(f.size());
    for (int s = 0; s < nsub; ++s) {
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                auto at = [&](int xx, int yy) { xx = std::clamp(xx, 0, n - 1); yy = std::clamp(yy, 0, n - 1); return f[static_cast<std::size_t>(w.idx(xx, yy))]; };
                const double c0 = at(x, y);
                g[static_cast<std::size_t>(w.idx(x, y))] = c0 + d * (at(x - 1, y) + at(x + 1, y) + at(x, y - 1) + at(x, y + 1) - 4.0 * c0);
            }
        f.swap(g);
    }
}
} // namespace

double climate_math::cellHeatCapacity(const Cell& c) noexcept { return heatCapacity(c); }

void climate_math::forcedAscent(Cell& c, double dqc) noexcept {
    if (!(dqc > 0.0)) return;
    constexpr double airMass = 1200.0;
    const double conv = 0.5 * dqc;                                   // convergência de umidade (vapor importado)
    const double fromVapor = std::min(0.5 * c.q, dqc - conv);        // condensação do vapor local
    c.q += conv;                                                     // o vapor importado entra na coluna...
    const double dq = std::min(c.q, conv + fromVapor);               // ...e condensa junto com o local
    c.q -= dq; c.qc += dq;
    c.T += kLv * airMass * dq / heatCapacity(c);
}

void stepClimate(World& w, double dt) {
    auto& g = w.climate;
    const int n = w.side();
    const double dx = w.cfg.cellSizeM;
    const double doy = w.dayOfYear();
    const double hour = w.hourOfDay();
    w.scales.step(dt, doy);

    // ── Processos de grande escala: Ornstein–Uhlenbeck para vento sinótico, lapse rate e cisalhamento.
    const double th = dt / (3.0 * 86400.0);
    const double sqt = std::sqrt(th);
    g.synopticU += th * (2.5 - g.synopticU) + 1.2 * sqt * w.rng.normal();
    g.synopticV += th * (-1.0 - g.synopticV) + 1.2 * sqt * w.rng.normal();
    g.lapseRate = clampSafe(g.lapseRate + th * (6.5e-3 - g.lapseRate) + 4e-4 * sqt * w.rng.normal(), 5.0e-3, 8.5e-3);
    g.shear06 = clampSafe(g.shear06 + th * (10.0 - g.shear06) + 4.0 * sqt * w.rng.normal(), 0.0, 40.0);
    // ── ENSO: oscilador atrasado de Suarez–Schopf (1988): dT/dτ = T − T³ − α T(τ−δ).
    {
        const double tau = dt / (120.0 * 86400.0);
        const std::size_t lag = 180;  // δ = 1.5 unidades ≈ 180 dias
        const double delayed = g.ensoHistory.size() >= lag ? g.ensoHistory.front() : 0.0;
        g.enso = clampSafe(g.enso + tau * (g.enso - g.enso * g.enso * g.enso - 0.75 * delayed), -1.5, 1.5);
        if (w.tick() % 24 == 0) {
            g.ensoHistory.push_back(g.enso);
            while (g.ensoHistory.size() > lag) g.ensoHistory.pop_front();
        }
        g.sstAnomaly = 1.2 * g.enso;
    }

    // ── Pressão térmica e vento local (equilíbrio Coriolis + atrito de Rayleigh).
    double tMean = 0; for (const auto& c : w.cells_) tMean += c.T; tMean /= static_cast<double>(w.cells_.size());
    std::vector<double> pPrime(w.cells_.size());
    for (std::size_t i = 0; i < w.cells_.size(); ++i) pPrime[i] = -1.2 * kG * 500.0 * (w.cells_[i].T - tMean) / tMean;
    const double f = 2.0 * kOmega * girassol::dm::sin(w.cfg.latitudeDeg * kPi / 180.0);
    constexpr double r = 5e-4, rho = 1.2;
    std::vector<double> U(w.cells_.size()), V(w.cells_.size());
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            auto P = [&](int xx, int yy) { xx = std::clamp(xx, 0, n - 1); yy = std::clamp(yy, 0, n - 1); return pPrime[static_cast<std::size_t>(w.idx(xx, yy))]; };
            const double px = (P(x + 1, y) - P(x - 1, y)) / (2 * dx), py = (P(x, y + 1) - P(x, y - 1)) / (2 * dx);
            const double den = rho * (r * r + f * f);
            Cell& c = w.cell(x, y);
            const double rough = 1.0 / (1.0 + 0.02 * c.biomass + (c.terrain == Terrain::Mountain ? 0.3 : 0.0));
            double u = (g.synopticU - (r * px + f * py) / den) * rough;
            double v = (g.synopticV - (r * py - f * px) / den) * rough;
            const double sp = girassol::dm::hypot(u, v);
            if (sp > 45.0) { u *= 45.0 / sp; v *= 45.0 / sp; }
            c.u = u; c.v = v;
            // Transporte: só a parte não divergente (sinótico uniforme + componente geostrófica, ∇·u_g = 0 no
            // plano f). A componente ageostrófica de atrito (r ∇p) é divergente e, na forma advectiva, criaria
            // fontes espúrias de anomalia (o "domo" frio cresceria sem perder massa) — ver Lema L3.
            const double ug = -f * py / den, vg = f * px / den;
            U[static_cast<std::size_t>(w.idx(x, y))] = (g.synopticU + ug) * rough;
            V[static_cast<std::size_t>(w.idx(x, y))] = (g.synopticV + vg) * rough;
            c.p = (kP0 + P(x, y)) * girassol::dm::exp(-std::max(0.0f, c.elevation) / 8400.0);
        }

    // ── Coluna: radiação, ET, umidade, condensação, precipitação, neve, solo.
    const double co2Forcing = 5.35 * girassol::dm::log(std::max(1.0, g.co2ppm) / 280.0); // Myhre et al. (1998)
    constexpr double airMass = 1200.0;                                          // kg m^-2 (camada limite ~1 km)
    double sumT = 0, sumRh = 0, sumW = 0, sumP = 0, sumSw = 0;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            Cell& c = w.cell(x, y);
            const double lat = w.cfg.latitudeDeg + (static_cast<double>(n / 2 - y) * dx) / 111000.0;
            const double toa = w.scales.toaInsolation(lat, doy, hour + 0.5);
            const double rh0 = relativeHumidity(c.q, c.T, c.p);
            c.cloudFrac = clampSafe(std::max(c.qc / 5e-4, sq(clampSafe((rh0 - 0.6) / 0.4, 0.0, 1.0))), 0.0, 1.0);
            const double trans = 0.75 * (1.0 - 0.6 * c.cloudFrac) * girassol::dm::exp(-c.aerosolAod);
            const double sw = toa * trans * (1.0 - surfaceAlbedo(c));
            sumSw += sw;
            const double eps = clampSafe(0.46 - 1.5 * (c.q - 0.012), 0.38, 0.55);
            const double lwDown = 25.0 * c.cloudFrac + co2Forcing;
            // ET potencial por Priestley–Taylor com Rn ~ 0.8 SW (noite ~ 0).
            double et = priestleyTaylorEt(0.8 * sw, c.T, c.p);
            if (!isWater(c.terrain)) {
                // Lote 2: Penman–Monteith com dossel (IAF e altura dependem da biomassa da mata nativa),
                // limitado por umidade do solo (β) e pelo teto energético de Priestley–Taylor ×1.5.
                const double beta = clampSafe((c.soilMoisture - 0.08) / (0.30 - 0.08), 0.0, 1.0);
                const double pm = penmanMonteithEt(0.8 * sw, c.T, c.p, c.q, girassol::dm::hypot(c.u, c.v),
                                                   leafAreaIndex(c.biomass), canopyHeight(c.biomass), sw > 5.0);
                et = std::min(pm, 1.5 * et + 2e-6) * beta;
                const double maxEt = std::max(0.0, (c.soilMoisture - 0.05) * 1000.0) / dt;  // kg m^-2 s^-1
                et = std::min(et, maxEt);
                c.soilMoisture -= et * dt / 1000.0;
            }
            const double le = kLv * et;
            const double C = heatCapacity(c);
            c.T = semiImplicitRadiativeT(c.T, sw + lwDown - le, eps, C, dt);
            // Transporte meridional de Budyko–Sellers: relaxação exata, incondicionalmente estável.
            double tref = referenceTemperature(w, c);
            double tau = 5.0 * 86400.0;
            if (c.terrain == Terrain::Ocean) { tref = 298.0 + 2.0 * girassol::dm::cos(2 * kPi * (doy - 60) / 365.25) + g.sstAnomaly; tau = 2.0 * 86400.0; }
            c.T += (tref - c.T) * (1.0 - girassol::dm::exp(-dt / tau));
            c.q += et * dt / airMass;

            // Convecção (Betts–Miller): relaxa q para RH_c*q_s quando instável e úmido.
            const double qs = saturationSpecificHumidity(c.T, c.p);
            const double rhc = 0.80;
            const double lift = std::max(0.0, (c.u * 0.0 + 1.0) * (hour > 11 && hour < 19 ? 1.0 : 0.4))
                              + (c.terrain == Terrain::Hill || c.terrain == Terrain::Mountain ? 0.5 : 0.0);
            double convPrecip = 0.0;
            if (c.q > rhc * qs) {
                // Betts–Miller: o excesso sobre RH_c q_s condensa; 70% precipita (chuva convectiva) e 30% vira
                // bigorna (q_c). Energia: o calor latente da fração retida aquece a coluna; da fração precipitada,
                // metade retorna à superfície por radiação de onda longa descendente (metade escapa ao espaço).
                const double dq = (c.q - rhc * qs) * (1.0 - girassol::dm::exp(-dt * lift / (2.0 * 3600.0)));
                const double rainOut = 0.7 * dq;
                c.q -= dq; c.qc += dq - rainOut;
                convPrecip = rainOut * airMass;
                c.T += kLv * airMass * ((dq - rainOut) + 0.5 * rainOut) / C;
            }
            const auto col = columnMoistureStep(c.T, c.p, c.q, c.qc, airMass, dt);
            c.q = col.q; c.qc = col.qc;
            c.T += col.latentJm2 / C;
            double precip = col.precipKgM2 + convPrecip;             // mm na hora
            c.T -= clampSafe(0.05 * precip, 0.0, 3.0);               // resfriamento evaporativo de downdrafts
            // Chuva ácida: pH por equilíbrio CO2 + sulfato/nitrato; lavagem (washout) proporcional.
            if (precip > 0.01) {
                c.rainPh = chem::rainPh(g.co2ppm, c.sulfate, c.nitrate, c.T);
                const double wash = 1.0 - girassol::dm::exp(-0.3 * precip);
                const double acid = (c.sulfate * 2.0 + c.nitrate) * wash;
                c.sulfate *= 1.0 - wash; c.nitrate *= 1.0 - wash; c.aerosolAod *= 1.0 - 0.3 * wash;
                if (!isWater(c.terrain)) c.soilPh = clampSafe(c.soilPh - 3e3 * acid * precip / (1.0 + c.litter), 3.0, 8.5);
            } else {
                c.rainPh = chem::rainPh(g.co2ppm, c.sulfate, c.nitrate, c.T);
            }
            // Neve e derretimento (graus-dia).
            if (c.T < kT0 + 1.0 && precip > 0) { c.snowMm += precip; precip = 0; }
            if (c.snowMm > 0 && c.T > kT0) {
                const double melt = std::min(c.snowMm, 0.125 * (c.T - kT0) * dt / 3600.0);
                c.snowMm -= melt; precip += melt; c.T -= kLf * melt / C;
            }
            c.precipMmH = precip;
            // Infiltração (balde) e escoamento superficial.
            if (!isWater(c.terrain)) {
                const double input = precip + c.surfaceWaterMm;
                const double ks = 20.0 * (1.0 + 0.05 * c.biomass) * dt / 3600.0;
                const double room = std::max(0.0, (0.45 - c.soilMoisture) * 1000.0);
                const double inf = std::min({input, ks, room});
                c.soilMoisture += inf / 1000.0;
                c.surfaceWaterMm = input - inf;
                // tampão de pH pelo calcário/serrapilheira: retorno lento ao pH natural 5.5
                c.soilPh += (5.5 - c.soilPh) * (1.0 - girassol::dm::exp(-dt / (200.0 * 86400.0)));
            } else {
                c.surfaceWaterMm += precip;
            }
            c.aerosolAod += (0.02 - c.aerosolAod) * (1.0 - girassol::dm::exp(-dt / (10.0 * 86400.0)));
            c.tMean30d += (c.T - c.tMean30d) * (1.0 - girassol::dm::exp(-dt / (30.0 * 86400.0)));
            c.soilMean30d += (c.soilMoisture - c.soilMean30d) * (1.0 - girassol::dm::exp(-dt / (30.0 * 86400.0)));
            sumT += c.T; sumRh += relativeHumidity(c.q, c.T, c.p); sumW += girassol::dm::hypot(c.u, c.v); sumP += precip;
        }

    // ── Roteamento D8 da água superficial e drenagem de base.
    std::vector<double> inflow(w.cells_.size(), 0.0);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            Cell& c = w.cell(x, y);
            if (c.terrain == Terrain::Ocean) { c.surfaceWaterMm = 0.0; continue; }
            double drain = 0.0;
            if (!isWater(c.terrain) && c.soilMoisture > 0.30) {
                drain = (c.soilMoisture - 0.30) * 0.02 * dt / 3600.0;
                c.soilMoisture -= drain; drain *= 1000.0;
            }
            int bx = x, by = y; float be = c.elevation + static_cast<float>(c.surfaceWaterMm * 1e-3);
            for (int dy = -1; dy <= 1; ++dy)
                for (int dxx = -1; dxx <= 1; ++dxx) {
                    const int xx = x + dxx, yy = y + dy;
                    if ((dxx || dy) && w.inBounds(xx, yy)) {
                        const Cell& o = w.cell(xx, yy);
                        const float e = o.elevation + static_cast<float>(o.surfaceWaterMm * 1e-3);
                        if (e < be) { be = e; bx = xx; by = yy; }
                    }
                }
            const double keep = (c.terrain == Terrain::Lake) ? 400.0 : 0.0;   // lâmina mínima de lago
            const double movable = std::max(0.0, c.surfaceWaterMm - keep);
            const double moved = (bx != x || by != y) ? 0.5 * movable : 0.0;
            c.surfaceWaterMm -= moved;
            if (bx != x || by != y) inflow[static_cast<std::size_t>(w.idx(bx, by))] += moved + drain;
            else c.surfaceWaterMm += drain;
            // evaporação de lâmina livre (rios/lagos/poças) ~ 0.2 mm/h máximo
            c.surfaceWaterMm = std::max(0.0, c.surfaceWaterMm - (isWater(c.terrain) ? 0.0 : 0.05) * dt / 3600.0);
        }
    for (std::size_t i = 0; i < w.cells_.size(); ++i) w.cells_[i].surfaceWaterMm += inflow[i];

    // ── Advecção + difusão dos escalares atmosféricos (q, qc, θ, aerossóis, sulfato, nitrato).
    std::vector<double> th2(w.cells_.size()), q(w.cells_.size()), qc(w.cells_.size()), ae(w.cells_.size()), so(w.cells_.size()), no(w.cells_.size());
    for (std::size_t i = 0; i < w.cells_.size(); ++i) {
        const Cell& c = w.cells_[i];
        th2[i] = c.T + g.lapseRate * std::max(0.0f, c.elevation);
        q[i] = c.q; qc[i] = c.qc; ae[i] = c.aerosolAod; so[i] = c.sulfate; no[i] = c.nitrate;
    }
    for (auto* fld : {&th2, &q, &qc, &ae, &so, &no}) { advect(w, *fld, U, V, dt, dx); diffuse(w, *fld, 500.0, dt, dx); }
    for (std::size_t i = 0; i < w.cells_.size(); ++i) {
        Cell& c = w.cells_[i];
        c.T = clampSafe(th2[i] - g.lapseRate * std::max(0.0f, c.elevation), 200.0, 335.0);
        c.q = clampSafe(q[i], 1e-6, 0.040); c.qc = clampSafe(qc[i], 0.0, 0.01);
        c.aerosolAod = clampSafe(ae[i], 0.0, 5.0); c.sulfate = clampSafe(so[i], 0.0, 1e-3); c.nitrate = clampSafe(no[i], 0.0, 1e-3);
        c.soilMoisture = clampSafe(c.soilMoisture, 0.02, 0.45);
        c.surfaceWaterMm = clampSafe(c.surfaceWaterMm, 0.0, 20000.0);
        // Classificação do tempo na célula.
        const double rh = relativeHumidity(c.q, c.T, c.p);
        const double sp = girassol::dm::hypot(c.u, c.v);
        if (c.precipMmH > 0 && c.T < kT0 + 1.0) c.weather = CellWeather::Neve;
        else if (c.precipMmH > 50) c.weather = CellWeather::ChuvaTorrencial;
        else if (c.precipMmH > 4) c.weather = CellWeather::ChuvaForte;
        else if (c.precipMmH > 0.5) c.weather = CellWeather::Chuva;
        else if (c.precipMmH > 0.02) c.weather = CellWeather::Garoa;
        else if (rh > 0.97 && sp < 3.0) c.weather = CellWeather::Neblina;
        else if (c.T < kT0 + 2.0 && c.cloudFrac < 0.3 && (hour < 7 || hour > 21)) c.weather = CellWeather::Geada;
        else if (c.cloudFrac > 0.5) c.weather = CellWeather::Nublado;
        else c.weather = CellWeather::CeuLimpo;
    }
    const double N = static_cast<double>(w.cells_.size());
    g.meanT = sumT / N; g.meanRh = sumRh / N; g.meanWind = sumW / N; g.totalPrecip += sumP; g.absorbedSw = sumSw / N;
    w.scales.accumulateEntropy(g.absorbedSw, g.meanT, dt);
}

} // namespace girassol
