// Projeto Girassol — mesoscale_weather.cpp: frentes, teoria da parcela, SRH, tornados, trombas d'água e furacões.
#include "girassol/GirassolMesoscaleWeather.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace girassol::meso {
namespace {
constexpr double kPi = 3.14159265358979323846;
inline double sstep(double a, double b, double x) { const double t = std::clamp((x - a) / (b - a), 0.0, 1.0); return t * t * (3 - 2 * t); }
inline double gauss(double x, double s) { return std::exp(-(x / s) * (x / s)); }
inline double pressureHpa(double zM) { return 1013.25 * std::exp(-zM / 8400.0); }
constexpr double kRd = 287.04, kCp = 1005.7, kLv = 2.501e6, kEps = 0.622;
}

// ───────────────────────── vórtices e escalas ─────────────────────────
double BurgersRott::tangential(double r) const noexcept {
    if (r < 1e-6) return 0.0;
    return circulation / (2.0 * kPi * r) * (1.0 - std::exp(-(r * r) / (coreRadius * coreRadius)));
}
double BurgersRott::vmax() const noexcept { return tangential(radiusOfMax()); }
BurgersRott BurgersRott::fromVmax(double vmax, double rc, double a) {
    BurgersRott b; b.coreRadius = rc; b.inflow = a;
    // v(x·r_c) = Γ/(2π r_c)·(1 − e^{−x²})/x, máximo em x* = 1,1209064 (raiz de 1 + 2x² = e^{x²})
    constexpr double xs = 1.1209064;
    const double k = (1.0 - std::exp(-xs * xs)) / xs;
    b.circulation = vmax * 2.0 * kPi * rc / k;
    return b;
}
void BurgersRott::velocity(double dx, double dy, double z, double& u, double& v, double& w) const noexcept {
    const double r = std::sqrt(dx * dx + dy * dy);
    if (r < 1e-6) { u = v = 0; w = vertical(z); return; }
    const double vt = tangential(r), vr = radial(r);
    const double ex = dx / r, ey = dy / r;            // radial unitário
    u = vr * ex - vt * ey;                             // rotação anti-horária (ciclônica no HN)
    v = vr * ey + vt * ex;
    w = vertical(std::max(0.0, z)) * std::exp(-(r * r) / (4.0 * coreRadius * coreRadius));   // ascensão no núcleo
}

double sprayCollarHeight(double vmaxMs) noexcept {
    // h = v²/(2g): gotículas lançadas com a velocidade tangencial; limitado a 60 m (topo observado do anel de spray)
    return std::min(vmaxMs * vmaxMs / (2.0 * kG), 60.0);
}
int efScale(double v) noexcept {   // rajada de 3 s (m/s), EF aprimorada
    if (v < 29.0) return -1;
    if (v < 38.0) return 0;
    if (v < 49.6) return 1;
    if (v < 60.8) return 2;
    if (v < 74.3) return 3;
    if (v < 89.4) return 4;
    return 5;
}
int saffirSimpson(double v) noexcept {   // vento sustentado de 1 min (m/s)
    if (v < 33.0) return 0;
    if (v < 43.0) return 1;
    if (v < 50.0) return 2;
    if (v < 58.0) return 3;
    if (v < 70.0) return 4;
    return 5;
}
double hollandWind(double r, double rmax, double vmax, double latDeg, double B) noexcept {
    if (r < 1.0) return 0.0;
    const double f = 2.0 * 7.2921e-5 * std::sin(latDeg * kPi / 180.0);
    const double rho = 1.15;
    const double dp = rho * std::exp(1.0) * vmax * vmax / B;   // Vmax² = B·Δp/(ρ e)
    const double x = std::pow(rmax / r, B);
    const double vg = std::sqrt(std::max(0.0, B / rho * x * dp * std::exp(-x) + 0.25 * r * r * f * f)) - 0.5 * r * f;
    return std::max(0.0, vg);
}
double satVaporHpa(double tC) noexcept { return 6.112 * std::exp(17.67 * tC / (tC + 243.5)); }
double mixingRatio(double tdC, double p) noexcept { const double e = satVaporHpa(tdC); return kEps * e / std::max(1.0, p - e); }

ParcelResult liftParcel(const Sounding& s) noexcept {
    ParcelResult r;
    auto envT = [&](double z) {   // z acima da superfície [m] → °C
        const double zk = z / 1000.0, z15 = 1.5, z56 = std::max(1.6, 5.6 - s.z0 / 1000.0);
        const double t15 = s.t2C - s.lapseLow * z15;
        if (zk <= z15) return s.t2C - s.lapseLow * zk;
        if (zk <= z56) return t15 + (s.t500C - t15) * (zk - z15) / (z56 - z15);
        if (zk <= 12.0) return s.t500C - 7.5 * (zk - z56);   // troposfera superior
        return s.t500C - 7.5 * (12.0 - z56);                 // tropopausa isotérmica
    };
    const double td = std::min(s.td2C, s.t2C);
    // NCL (Bolton 1980) e subida adiabática seca até ele
    const double tk = s.t2C + 273.15, tdk = td + 273.15;
    const double tlcl = 1.0 / (1.0 / (tdk - 56.0) + std::log(tk / tdk) / 800.0) + 56.0;
    r.lclM = std::max(0.0, (tk - tlcl) / 0.0098);
    double tp = s.t2C, buoyPrev = 0;
    bool aboveLfc = false;
    const double dz = 200.0;
    for (double z = 0; z < 14000.0; z += dz) {
        const double zMid = z + 0.5 * dz;
        const double p = pressureHpa(s.z0 + zMid);
        if (zMid < r.lclM) tp -= 9.8e-3 * dz;
        else {   // gradiente pseudoadiabático Γm(T, p)
            const double t = tp + 273.15, rs = mixingRatio(tp, p);
            const double gm = kG * (1.0 + kLv * rs / (kRd * t)) / (kCp + kLv * kLv * rs * kEps / (kRd * t * t));
            tp -= gm * dz;
        }
        const double te = envT(z + dz);
        const double b = kG * (tp - te) / (te + 273.15);
        if (b > 0) {
            if (!aboveLfc && z + dz > r.lclM * 0.9) { aboveLfc = true; r.lfcM = z + dz; }
            if (aboveLfc) { r.cape += 0.5 * (b + std::max(buoyPrev, 0.0)) * dz; r.elM = z + dz; }
        } else if (!aboveLfc) r.cin += b * dz;
        buoyPrev = b;
        if (std::fabs(z + dz - (5600.0 - s.z0)) < dz * 0.5) r.liK = te - tp;
    }
    if (!aboveLfc) r.cin = 0;   // sem LFC: CIN indefinida
    return r;
}

double stormRelativeHelicity(double u0, double v0, double u1, double v1, double u6, double v6) noexcept {
    // vento médio 0–6 km (perfil linear por partes) e desvio de Bunkers de 7,5 m/s à direita do cisalhamento
    const double mu = (1.0 * (u0 + u1) * 0.5 + 5.0 * (u1 + u6) * 0.5) / 6.0, mv = (1.0 * (v0 + v1) * 0.5 + 5.0 * (v1 + v6) * 0.5) / 6.0;
    const double sx = u6 - u0, sy = v6 - v0, sl = std::sqrt(sx * sx + sy * sy);
    const double cx = mu + (sl > 1e-6 ? 7.5 * sy / sl : 0.0), cy = mv + (sl > 1e-6 ? -7.5 * sx / sl : 0.0);
    double srh = 0;
    for (int i = 0; i < 4; ++i) {   // camadas de 250 m entre 0 e 1 km; hodógrafa em espiral (vento gira com a altura)
        auto at = [&](double f, double& u, double& v) {
            const double a0 = std::atan2(v0, u0), a1 = std::atan2(v1, u1);
            double da = a1 - a0; while (da > kPi) da -= 2 * kPi; while (da < -kPi) da += 2 * kPi;
            const double m0 = std::hypot(u0, v0), m1 = std::hypot(u1, v1);
            const double a = a0 + da * f, m = m0 + (m1 - m0) * f;
            u = m * std::cos(a); v = m * std::sin(a);
        };
        double ua, va, ub, vb;
        at(i / 4.0, ua, va); at((i + 1) / 4.0, ub, vb);
        srh += (ub - cx) * (va - cy) - (ua - cx) * (vb - cy);
    }
    return srh;
}

const char* eventName(EventType t) noexcept {
    switch (t) { case EventType::Tornado: return "Tornado"; case EventType::Waterspout: return "Tromba d'água"; case EventType::Hurricane: return "Furacão"; }
    return "?";
}

// ───────────────────────── modelo ─────────────────────────
MesoscaleWeather::MesoscaleWeather(const japan::JapanWorld& world, std::uint64_t seed) : world_(world), rng_(seed * 0x9E3779B97F4A7C15ULL + 0xD1B54A32D192ED03ULL) {
    const std::size_t n = static_cast<std::size_t>(kGrid) * kGrid;
    cells_.resize(n); elev_.resize(n); landFrac_.resize(n); shallow_.resize(n); sst_.resize(n);
    for (int j = 0; j < kGrid; ++j)
        for (int i = 0; i < kGrid; ++i) {
            const std::size_t k = static_cast<std::size_t>(j) * kGrid + i;
            double e = 0, land = 0, sh = 0;
            for (int b = 0; b < 3; ++b) for (int a = 0; a < 3; ++a) {
                const double x = (i + (a + 0.5) / 3.0) * kCellM, y = (j + (b + 0.5) / 3.0) * kCellM;
                const japan::Sample s = world.sample(x, y, 3000.0);
                e += std::max(0.0, s.elevation) / 9.0;
                land += (s.elevation > 0 && s.biome != japan::Biome::Lake) ? 1.0 / 9.0 : 0.0;
                sh += (s.biome == japan::Biome::ShallowBay || s.biome == japan::Biome::Lake) ? 1.0 / 9.0 : 0.0;
            }
            elev_[k] = static_cast<float>(e); landFrac_[k] = static_cast<float>(land); shallow_[k] = static_cast<float>(sh);
            sst_[k] = static_cast<float>(world.sstC((i + 0.5) * kCellM, (j + 0.5) * kCellM));
        }
    nextFrontH_ = 6.0 + 30.0 * rnd();
    updateFields();
}

double MesoscaleWeather::rnd() noexcept {   // splitmix64 → [0,1)
    std::uint64_t z = (rng_ += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; z ^= z >> 31;
    return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
}

bool MesoscaleWeather::isLand(double x, double y) const noexcept { return world_.elevation(x, y, 200.0) > 0.0 && !(world_.sample(x, y, 200.0).biome == japan::Biome::Lake); }
bool MesoscaleWeather::isShallowWater(double x, double y) const noexcept {
    const japan::Sample s = world_.sample(x, y, 200.0);
    return s.biome == japan::Biome::ShallowBay || s.biome == japan::Biome::Lake;
}

void MesoscaleWeather::updateFields() {
    const double nx = 0.6, ny = -0.8;                        // a frente avança para SE (perpendicular ao arco)
    const double hod = std::fmod(hours_ + 9.0, 24.0);         // hora local
    const double heat = std::max(0.0, std::sin(kPi * (hod - 6.0) / 12.0));
    for (int j = 0; j < kGrid; ++j)
        for (int i = 0; i < kGrid; ++i) {
            const std::size_t k = static_cast<std::size_t>(j) * kGrid + i;
            CellState& c = cells_[k];
            const double x = (i + 0.5) * kCellM, y = (j + 0.5) * kCellM, lat = latitude(y);
            const double land = landFrac_[k], zk = elev_[k] / 1000.0, sst = sst_[k];
            const double xi = x * nx + y * ny, d = xi - frontXi_;   // d > 0: setor quente (à frente)
            const double warm = sstep(-60e3, 60e3, d);
            const double behind = 1.0 - warm;
            const double fresh = behind * std::exp(-std::max(0.0, -d) / 450e3);   // ar frio ainda não modificado pelo mar
            const double near = gauss(d - 120e3, 260e3);                           // faixa pré-frontal (jato de baixos níveis)
            // temperatura e umidade de superfície
            const double tSea = sst - 1.0;
            const double tLand = 29.5 - 0.55 * (lat - 20.0) + 6.5 * heat - 3.0 * (1.0 - heat) - 6.5 * zk;
            double t2 = land * tLand + (1.0 - land) * tSea;
            t2 -= 12.5 * fresh;
            double dep = land * (2.5 + 6.0 * heat + 4.0 * zk) + (1.0 - land) * 1.8;   // depressão do ponto de orvalho
            dep = dep * warm + 15.0 * behind;
            if (zk > 0.8) dep += (zk - 0.8) * 6.0;
            c.t2 = t2; c.td2 = t2 - dep; c.sst = land > 0.5 ? -99.0 : sst;
            // 500 hPa: núcleo frio em altitude logo atrás da frente (gradiente vertical íngreme no setor quente)
            c.t500 = -6.0 - 0.35 * (lat - 20.0) - 8.5 * gauss(d + 120e3, 300e3);
            // ventos (u leste, v norte)
            c.u10 = warm * 1.5 + behind * (-5.0); c.v10 = warm * 6.5 + behind * (-5.5);
            c.u1 = warm * (7.0 + 6.0 * near) + behind * (-7.0); c.v1 = warm * (9.0 + 9.0 * near) + behind * (-6.0);
            const double u6 = 12.0 + 12.0 * (lat - 20.0) / 14.4;
            c.u6 = u6 + 13.0 * near * 0.8; c.v6 = 4.0 + 13.0 * near * 0.6;
            const double lapseLow = land * (6.0 + 3.6 * heat) + (1.0 - land) * 7.0;
            // parcela integrada em blocos 2×2 (25 km): 4× menos custo; terra e água rasa sempre na resolução cheia
            const bool parcelHour = std::fmod(hours_, 3.0) < 1.0 || hours_ < 1.0;   // CAPE varia devagar: integra a cada 3 h
            if (!parcelHour) {
                // mantém c.cape/c.cin do último cálculo
            } else if ((i % 2 == 0 && j % 2 == 0) || land > 0.3 || shallow_[k] > 0.1) {
                const ParcelResult pr = liftParcel({c.t2, c.td2, elev_[k], c.t500, lapseLow});
                c.cape = pr.cape; c.cin = pr.cin;
            } else {
                const CellState& rep = cells_[static_cast<std::size_t>(j & ~1) * kGrid + static_cast<std::size_t>(i & ~1)];
                c.cape = rep.cape; c.cin = rep.cin;
            }
            c.srh = stormRelativeHelicity(c.u10, c.v10, c.u1, c.v1, c.u6, c.v6);
            c.shear06 = std::hypot(c.u6 - c.u10, c.v6 - c.v10);
            // gradiente 0–3 km sobre a água: superfície aquecida pela SST sob a massa de ar frio
            const double t3 = c.t2 - 7.0 * 3.0;
            c.lapse03 = land > 0.5 ? lapseLow : (std::max(sst, c.t2) - t3) / 3.0;
            const double coastal = (land > 0.12 && land < 0.88) ? 1.0 : 0.0;
            c.convergence = gauss(d, 55e3) + 0.8 * coastal * heat + 0.5 * shallow_[k] * coastal;
            c.cloud = std::clamp(0.18 + 0.65 * gauss(d + 60e3, 200e3) + 0.25 * sstep(800.0, 3000.0, c.cape) * heat + 0.15 * zk, 0.0, 1.0);
            c.rain = 6.0 * gauss(d + 30e3, 90e3) * warm + 2.0 * sstep(1500.0, 3500.0, c.cape) * heat * c.convergence;
        }
}

void MesoscaleWeather::spawnEvents() {
    const double hod = std::fmod(hours_ + 9.0, 24.0);
    // ── tornados: planícies e vales do corredor, tarde/início da noite
    if (hours_ - lastTornadoH_ > 20.0 && hod >= 12.0 && hod <= 21.0) {
        double best = 0; int bi = -1, bj = -1;
        for (int j = 0; j < kGrid; ++j) for (int i = 0; i < kGrid; ++i) {
            const std::size_t k = static_cast<std::size_t>(j) * kGrid + i;
            const CellState& c = cells_[k];
            if (landFrac_[k] < 0.7 || elev_[k] > 700.0) continue;
            if (c.cape > 2400.0 && c.srh > 250.0 && c.cin > -120.0) {
                const double score = (c.cape / 2400.0) * (c.srh / 250.0);
                if (score > best) { best = score; bi = i; bj = j; }
            }
        }
        if (bi >= 0 && rnd() < 0.30) {
            const CellState& c = cells_[static_cast<std::size_t>(bj) * kGrid + bi];
            SevereEvent e; e.type = EventType::Tornado;
            e.x = (bi + rnd()) * kCellM; e.y = (bj + rnd()) * kCellM;
            if (!isLand(e.x, e.y)) { e.x = (bi + 0.5) * kCellM; e.y = (bj + 0.5) * kCellM; }
            e.vmax = std::clamp(46.0 + 16.0 * std::log2(best) + 14.0 * rnd(), 45.0, 92.0);   // 162–331 km/h
            e.rating = efScale(e.vmax);
            e.vortex = BurgersRott::fromVmax(e.vmax, 60.0 + 230.0 * rnd() * (e.vmax / 92.0), 0.012);
            e.heading = std::atan2(c.v6 * 0.6 + c.v1 * 0.4, c.u6 * 0.6 + c.u1 * 0.4) - 0.35;   // desvio à direita
            e.speed = 10.0 + 8.0 * rnd();
            e.lifeH = 0.25 + 0.95 * rnd();
            e.maxCape = c.cape; e.maxSrh = c.srh;
            inject(e);
            lastTornadoH_ = hours_;
        }
    }
    // ── trombas d'água: ar frio sobre baía rasa/lago quente, gradiente 0–3 km instável, convergência
    if (hours_ - lastSpoutH_ > 72.0) {
        double best = 0; int bi = -1, bj = -1;
        for (int j = 0; j < kGrid; ++j) for (int i = 0; i < kGrid; ++i) {
            const std::size_t k = static_cast<std::size_t>(j) * kGrid + i;
            if (shallow_[k] < 0.25) continue;
            const CellState& c = cells_[k];
            const double dT = sst_[k] - c.t2;
            if (dT > 12.0 && c.lapse03 > 8.5 && c.convergence > 0.25) {
                const double score = dT * c.convergence;
                if (score > best) { best = score; bi = i; bj = j; }
            }
        }
        if (bi >= 0 && rnd() < 0.018) {
            const CellState& c = cells_[static_cast<std::size_t>(bj) * kGrid + bi];
            SevereEvent e; e.type = EventType::Waterspout;
            // posição exata sobre água rasa dentro da célula
            for (int tries = 0; tries < 40; ++tries) {
                e.x = (bi + rnd()) * kCellM; e.y = (bj + rnd()) * kCellM;
                if (isShallowWater(e.x, e.y)) break;
            }
            e.tornadic = c.srh > 150.0 && c.cape > 1500.0;
            e.vmax = e.tornadic ? 33.0 + 6.0 * rnd() : 26.3 + 8.0 * rnd();
            e.rating = efScale(e.vmax);
            e.vortex = BurgersRott::fromVmax(e.vmax, 15.0 + 35.0 * rnd(), 0.02);
            e.sprayHeight = sprayCollarHeight(e.vmax);
            // trombas seguem o vento de baixos níveis; sob brisa marítima, em direção à costa
            e.heading = std::atan2(c.v10, c.u10) + (rnd() - 0.5) * 1.2;
            e.speed = 4.0 + 5.0 * rnd();
            e.lifeH = 0.2 + 0.45 * rnd();
            e.maxCape = c.cape; e.maxSrh = c.srh; e.deltaTWaterAir = sst_[static_cast<std::size_t>(bj) * kGrid + bi] - c.t2;
            inject(e);
            lastSpoutH_ = hours_;
        }
    }
    // ── furacões: verificação diária na bacia sul
    if (std::fmod(hours_, 24.0) < 1.0 && hours_ - lastHurricaneH_ > 11.0 * 24.0) {
        bool active = false; for (const auto& e : active_) active = active || e.type == EventType::Hurricane;
        double sstSum = 0, shear = 0; int n = 0;
        for (int j = 0; j < kGrid; ++j) for (int i = 0; i < kGrid; ++i) {
            const std::size_t k = static_cast<std::size_t>(j) * kGrid + i;
            if ((j + 0.5) * kCellM > 450e3 || landFrac_[k] > 0.0) continue;
            sstSum += sst_[k]; shear += std::hypot(cells_[k].u6 - cells_[k].u10, cells_[k].v6 - cells_[k].v10) * 0.5; ++n;
        }
        const double sstMean = n ? sstSum / n : 0, shearMean = n ? shear / n : 99;
        const double p = sstMean >= 28.5 && shearMean < 14.0 ? 0.022 * (sstMean - 27.5) : 0.0;
        if (!active && rnd() < p) {
            SevereEvent e; e.type = EventType::Hurricane;
            e.x = 1150e3 + 350e3 * rnd(); e.y = 60e3 + 140e3 * rnd();   // leste da bacia: >800 km de pista quente a oeste
            e.vmax = 22.0; e.lifeH = 24.0 * (7.0 + 3.0 * rnd());
            e.centralPressureHpa = 1000;
            inject(e);
            lastHurricaneH_ = hours_;
        }
    }
}

std::uint32_t MesoscaleWeather::inject(SevereEvent e) {
    e.id = nextId_++;
    e.track.push_back({e.x, e.y, 0});
    if (e.type == EventType::Tornado) { stats_.tornadoes++; e.vortex = e.vortex.circulation > 0 ? e.vortex : BurgersRott::fromVmax(e.vmax, 120.0, 0.012); e.rating = efScale(e.vmax); }
    else if (e.type == EventType::Waterspout) { stats_.waterspouts++; if (e.sprayHeight <= 0) e.sprayHeight = sprayCollarHeight(e.vmax); }
    else if (e.vmax >= 33.0) stats_.hurricanes++;   // furacões só contam ao atingir a categoria 1
    active_.push_back(std::move(e));
    return nextId_ - 1;
}

void MesoscaleWeather::advanceEvents(double dt) {
    std::vector<SevereEvent> keep;
    for (auto& e : active_) {
        e.ageH += dt;
        if (e.type == EventType::Hurricane) {
            const double lat = latitude(e.y);
            // trajetória: alísios de leste ao sul, oeste ao norte, deriva beta para o polo → recurvatura sobre a ilha
            // alísios levam para oeste-noroeste; ao norte de ~24° a corrente de oeste recurva o sistema sobre a ilha
            const double u = 1.3 * (lat - 24.5) - 1.0, v = 0.4 + 0.02 * e.vmax + 0.6 * std::max(0.0, lat - 21.8);
            e.heading = std::atan2(v, u); e.speed = std::hypot(u, v);
            e.x += u * dt * 3600.0; e.y += v * dt * 3600.0;
            const bool overLand = world_.elevation(e.x, e.y, 2000.0) > 0.0;
            const double sst = world_.sstC(std::clamp(e.x, 0.0, japan::kDomainM), std::clamp(e.y, 0.0, japan::kDomainM));
            const double vpi = std::max(0.0, 18.0 + 11.0 * (sst - 26.5));   // intensidade potencial (m/s) pela SST
            const bool wasHurricane = e.vmax >= 33.0;
            if (overLand) {   // Kaplan & DeMaria (1995): V(t) = Vb + (V0 − Vb)·e^{−αt}
                e.vmax = 13.5 + (e.vmax - 13.5) * std::exp(-0.095 * dt);
                if (!e.landfall && wasHurricane) {
                    e.landfall = true;
                    const int cat = saffirSimpson(e.vmax);
                    e.surgeM = std::clamp(1.6 + 0.9 * cat, 2.5, 6.0);          // plataforma rasa e larga (ajuste empírico SLOSH)
                    e.waveHeightM = std::clamp(0.18 * e.vmax, 6.0, 12.0);       // Hs no litoral exposto
                }
            } else if (sst >= 26.0) e.vmax += (vpi - e.vmax) * (1.0 - std::exp(-dt / 16.0));
            else e.vmax *= std::exp(-dt / 24.0);
            if (!wasHurricane && e.vmax >= 33.0) stats_.hurricanes++;
            e.rating = saffirSimpson(e.vmax);
            e.rmax = std::clamp(55e3 - 450.0 * (e.vmax - 33.0), 15e3, 60e3);
            e.eyeRadius = 0.5 * e.rmax;
            double r17 = e.rmax;
            while (r17 < 600e3 && hollandWind(r17, e.rmax, e.vmax, lat) > 17.0) r17 += 2e3;
            e.outerRadius = std::clamp(r17, 90e3, 225e3);                     // diâmetro 180–450 km
            e.centralPressureHpa = 1010.0 - 1.15 * std::exp(1.0) * e.vmax * e.vmax / 1.6 / 100.0;
            if (std::fmod(e.ageH, 3.0) < dt) e.track.push_back({e.x, e.y, 0});
            const bool gone = e.ageH > e.lifeH || e.vmax < 15.0 || e.x < -300e3 || e.x > japan::kDomainM + 300e3 || e.y > japan::kDomainM + 300e3;
            if (gone) history_.push_back(e); else keep.push_back(e);
            continue;
        }
        // tornados e trombas: deslocamento com subpassos (cicatriz contínua no solo)
        const int sub = std::max(1, static_cast<int>(dt * 3600.0 * e.speed / 200.0));
        for (int s = 0; s < sub; ++s) {
            const double h = dt * 3600.0 / sub;
            e.x += std::cos(e.heading) * e.speed * h; e.y += std::sin(e.heading) * e.speed * h;
            e.track.push_back({e.x, e.y, 0});
            if (e.type == EventType::Waterspout && isLand(e.x, e.y)) {
                // landfall: a tromba vira tornado terrestre (carrega lama e folhagem)
                e.type = EventType::Tornado; e.fromLandfall = true;
                e.vmax = std::max(e.vmax * 0.95, 30.0);
                e.vortex = BurgersRott::fromVmax(e.vmax, e.vortex.coreRadius * 1.6, 0.012);
                e.rating = efScale(e.vmax); e.sprayHeight = 0;
                e.lifeH = std::min(e.lifeH, e.ageH + 0.25);
                stats_.landfallConversions++;
            }
        }
        // ciclo de vida: intensifica no primeiro terço, decai no fim
        const double f = e.ageH / std::max(1e-3, e.lifeH);
        const double env = std::sin(kPi * std::clamp(f, 0.0, 1.0));
        e.vortex.inflow = (e.type == EventType::Tornado ? 0.012 : 0.02) * (0.4 + 0.6 * env);
        if (e.ageH > e.lifeH) history_.push_back(e); else keep.push_back(e);
    }
    active_.swap(keep);
    if (history_.size() > 200) history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(history_.size() - 200));
}

void MesoscaleWeather::step(double dtHours) {
    while (dtHours > 1e-9) {
        const double dt = std::min(1.0, dtHours);
        dtHours -= dt;
        hours_ += dt;
        frontXi_ += frontSpeed_ * dt * 3600.0;
        if (hours_ >= nextFrontH_) {   // nova frente fria entra pelo noroeste
            frontXi_ = -1.35e6 - 100e3 * rnd();
            frontSpeed_ = 8.0 + 3.0 * rnd();
            nextFrontH_ = hours_ + 24.0 * (3.4 + 1.6 * rnd());
        }
        updateFields();
        spawnEvents();
        advanceEvents(dt);
    }
}

CellState MesoscaleWeather::sampleAt(double x, double y) const noexcept {
    const double fx = std::clamp(x / kCellM - 0.5, 0.0, kGrid - 1.001), fy = std::clamp(y / kCellM - 0.5, 0.0, kGrid - 1.001);
    const int i = static_cast<int>(fx), j = static_cast<int>(fy);
    const double a = fx - i, b = fy - j;
    const CellState& c00 = cell(i, j); const CellState& c10 = cell(i + 1, j); const CellState& c01 = cell(i, j + 1); const CellState& c11 = cell(i + 1, j + 1);
    auto L = [&](double CellState::*m) { return (c00.*m * (1 - a) + c10.*m * a) * (1 - b) + (c01.*m * (1 - a) + c11.*m * a) * b; };
    CellState o;
    o.t2 = L(&CellState::t2); o.td2 = L(&CellState::td2); o.t500 = L(&CellState::t500);
    o.u10 = L(&CellState::u10); o.v10 = L(&CellState::v10); o.u1 = L(&CellState::u1); o.v1 = L(&CellState::v1); o.u6 = L(&CellState::u6); o.v6 = L(&CellState::v6);
    o.cape = L(&CellState::cape); o.cin = L(&CellState::cin); o.srh = L(&CellState::srh); o.shear06 = L(&CellState::shear06);
    o.lapse03 = L(&CellState::lapse03); o.convergence = L(&CellState::convergence); o.cloud = L(&CellState::cloud); o.rain = L(&CellState::rain);
    o.sst = L(&CellState::sst);
    return o;
}

void MesoscaleWeather::windAt(double x, double y, double z, double& u, double& v, double& w) const noexcept {
    const CellState c = sampleAt(x, y);
    const double f = std::clamp(z / 1000.0, 0.0, 1.0);
    u = c.u10 + (c.u1 - c.u10) * f; v = c.v10 + (c.v1 - c.v10) * f; w = 0;
    for (const auto& e : active_) {
        const double dx = x - e.x, dy = y - e.y, r = std::hypot(dx, dy);
        if (e.type == EventType::Hurricane) {
            if (r > e.outerRadius * 2.0) continue;
            const double vt = hollandWind(r, e.rmax, e.vmax, latitude(e.y));
            const double inflow = 20.0 * kPi / 180.0;   // ângulo de entrada
            const double ex = dx / std::max(r, 1.0), ey = dy / std::max(r, 1.0);
            u += vt * (-ey * std::cos(inflow) - ex * std::sin(inflow));
            v += vt * (ex * std::cos(inflow) - ey * std::sin(inflow));
        } else if (r < 40.0 * e.vortex.coreRadius) {
            double uu, vv, ww; e.vortex.velocity(dx, dy, z, uu, vv, ww);
            u += uu; v += vv; w += ww;
        }
    }
}

double MesoscaleWeather::surgeAt(double x, double y) const noexcept {
    double s = 0;
    for (const auto& e : active_) if (e.type == EventType::Hurricane && e.surgeM > 0) s = std::max(s, e.surgeM * gauss(std::hypot(x - e.x, y - e.y), 2.0 * e.rmax));
    return s;
}

double MesoscaleWeather::cloudAt(double x, double y) const noexcept {
    double c = sampleAt(x, y).cloud;
    for (const auto& e : active_) {
        const double dx = x - e.x, dy = y - e.y, r = std::hypot(dx, dy);
        if (e.type == EventType::Hurricane) {
            if (r > e.outerRadius * 1.3) continue;
            if (r < e.eyeRadius) return 0.0;                                  // olho: céu azul visível
            const double eyewall = gauss(r - e.rmax, 0.35 * e.rmax);
            const double th = std::atan2(dy, dx);
            const double spiral = 0.5 + 0.5 * std::cos(2.0 * th - 3.2 * std::log(std::max(r, 1.0) / e.rmax));   // bandas espirais
            c = std::max(c, std::clamp(eyewall + spiral * (1.0 - r / (1.3 * e.outerRadius)), 0.0, 1.0));
        } else if (r < 8e3) c = std::max(c, 0.95);                             // nuvem-parede / cumulus congestus
    }
    return std::clamp(c, 0.0, 1.0);
}

double MesoscaleWeather::rainAt(double x, double y) const noexcept {
    double rr = sampleAt(x, y).rain;
    for (const auto& e : active_) {
        const double r = std::hypot(x - e.x, y - e.y);
        if (e.type == EventType::Hurricane) {
            if (r < e.eyeRadius || r > e.outerRadius * 1.3) continue;
            rr = std::max(rr, cloudAt(x, y) * (25.0 + 1.2 * e.vmax) * (r < 1.5 * e.rmax ? 1.6 : 1.0));   // chuva torrencial
        } else if (r < 6e3) rr = std::max(rr, 30.0);
    }
    return rr;
}

std::string MesoscaleWeather::json(int maxHistory) const {
    std::ostringstream o;
    o.precision(6);
    auto ev = [&](const SevereEvent& e) {
        o << "{\"id\":" << e.id << ",\"tipo\":\"" << eventName(e.type) << "\",\"x\":" << e.x << ",\"y\":" << e.y << ",\"vmax\":" << e.vmax
          << ",\"kmh\":" << e.vmax * 3.6 << ",\"rating\":" << e.rating << ",\"idadeH\":" << e.ageH << ",\"tornadica\":" << (e.tornadic ? "true" : "false")
          << ",\"landfall\":" << (e.landfall || e.fromLandfall ? "true" : "false") << ",\"spray\":" << e.sprayHeight
          << ",\"rmax\":" << e.rmax << ",\"raio\":" << e.outerRadius << ",\"olho\":" << e.eyeRadius << ",\"pressao\":" << e.centralPressureHpa
          << ",\"mare\":" << e.surgeM << ",\"ondas\":" << e.waveHeightM << ",\"cape\":" << e.maxCape << ",\"srh\":" << e.maxSrh << "}";
    };
    o << "{\"horas\":" << hours_ << ",\"dia\":" << static_cast<int>(hours_ / 24.0) << ",\"ativos\":[";
    for (std::size_t i = 0; i < active_.size(); ++i) { if (i) o << ","; ev(active_[i]); }
    o << "],\"historico\":[";
    const std::size_t start = history_.size() > static_cast<std::size_t>(maxHistory) ? history_.size() - static_cast<std::size_t>(maxHistory) : 0;
    for (std::size_t i = start; i < history_.size(); ++i) { if (i > start) o << ","; ev(history_[i]); }
    o << "],\"contagem\":{\"tornados\":" << stats_.tornadoes << ",\"trombas\":" << stats_.waterspouts << ",\"furacoes\":" << stats_.hurricanes
      << ",\"landfalls\":" << stats_.landfallConversions << "}}";
    return o.str();
}

// ───────────────────────── Relâmpagos ─────────────────────────
namespace {
inline std::uint64_t mixLightning(std::uint64_t z) noexcept {
    z += 0x9E3779B97F4A7C15ULL; z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; return z ^ (z >> 31);
}
inline double u01(std::uint64_t h) noexcept { return static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0); }
constexpr double kBinS = 0.25;          // largura do intervalo de sorteio [s]
constexpr double kStrokeDecayS = 0.035; // decaimento luminoso de cada descarga de retorno
}

double stormCloudTopKm(const SevereEvent& e) noexcept {
    switch (e.type) {
        case EventType::Tornado: return 14.0 + std::min(2.0, e.maxCape / 2500.0);    // supercélula: topo sobe com a CAPE
        case EventType::Waterspout: return e.tornadic ? 10.0 : 7.0;                  // congestus (tromba de bom tempo) ou CB
        case EventType::Hurricane: return 15.0;
    }
    return 10.0;
}

double stormLightningRate(const SevereEvent& e) noexcept {
    const double H = stormCloudTopKm(e);
    if (e.type == EventType::Hurricane) {
        // células convectivas na parede do olho + bandas espirais (~1 por 25 km de raio externo)
        const double cells = std::clamp(e.outerRadius / 25e3, 4.0, 20.0);
        return 6.4e-4 * std::pow(H, 1.73) * cells;
    }
    if (e.type == EventType::Waterspout && !e.tornadic) return 6.4e-4 * std::pow(H, 1.73);   // sobre a água: fórmula marinha
    return 3.44e-5 * std::pow(H, 4.9);
}

LightningFlash lightningAt(const std::vector<SevereEvent>& active, double timeSec, double camX, double camY, std::uint64_t seed) noexcept {
    LightningFlash best;
    const auto bin0 = static_cast<std::int64_t>(std::floor(timeSec / kBinS));
    for (const auto& e : active) {
        const double dc = std::hypot(e.x - camX, e.y - camY);
        const double reach = e.type == EventType::Hurricane ? e.outerRadius + 120e3 : 120e3;
        if (dc > reach) continue;
        const double rate = stormLightningRate(e);
        best.ratePerMin += rate;
        const double p = 1.0 - std::exp(-rate * kBinS / 60.0);
        // um flash dura < 0,4 s: basta olhar os 2 intervalos anteriores e o atual
        for (std::int64_t b = bin0 - 2; b <= bin0; ++b) {
            const std::uint64_t h = mixLightning(seed ^ (static_cast<std::uint64_t>(e.id) * 0xD1B54A32D192ED03ULL) ^ static_cast<std::uint64_t>(b) * 0x9E3779B97F4A7C15ULL);
            if (u01(h) >= p) continue;
            const std::uint64_t h2 = mixLightning(h), h3 = mixLightning(h2), h4 = mixLightning(h3);
            const double t0 = (static_cast<double>(b) + u01(h2)) * kBinS;
            const bool cg = u01(h3) < (e.type == EventType::Hurricane ? 0.10 : 0.25);   // fração nuvem-solo
            const int strokes = cg ? 1 + static_cast<int>(u01(h4) * 4.0) : 1;           // CG: 1–4 descargas de retorno
            // posição: supercélula → flanco dianteiro, 2–15 km do mesociclone; furacão → parede (rmax) e bandas
            double r, th = u01(mixLightning(h4)) * 6.283185307179586;
            const double ur = u01(mixLightning(h4 ^ 0x51ED27ULL));
            if (e.type == EventType::Hurricane) r = ur < 0.7 ? e.rmax * (0.85 + 0.4 * ur) : e.rmax + (e.outerRadius * 0.6 - e.rmax) * ur;
            else { r = 2e3 + 13e3 * ur * ur; th = e.heading + (th - 3.14159) * 0.6; }
            const double fx = e.x + r * std::cos(th), fy = e.y + r * std::sin(th);
            const double d = std::hypot(fx - camX, fy - camY);
            // descarga mais forte nas primeiras; brilho visto cai com a distância (atenuação ~1/(1 + (d/5 km)²))
            const double atten = 1.0 / (1.0 + (d / 5e3) * (d / 5e3)) * (cg ? 1.0 : 0.55);
            for (int k = 0; k < strokes; ++k) {
                const double ts = t0 + k * (0.04 + 0.04 * u01(mixLightning(h4 + static_cast<std::uint64_t>(k) + 7)));
                if (timeSec < ts) break;
                const double env = std::exp(-(timeSec - ts) / kStrokeDecayS) * (k == 0 ? 1.0 : 0.75);
                const double I = env * atten * 2.0;   // 1,0 ≈ descarga de retorno nuvem-solo a 5 km
                if (I > best.intensity) {
                    best.intensity = I; best.x = fx; best.y = fy; best.cloudToGround = cg; best.stroke = k; best.eventId = e.id;
                }
            }
        }
    }
    return best;
}

} // namespace girassol::meso
