// Projeto Girassol v3.1.0 — hunting.cpp (Lote 2)
// Caça como máquina de estados: Detecção (busca de Koopman) → Rastreamento (rastro com decaimento por chuva)
// → Abordagem (vigilância × furtividade × odor a favor do vento) → Abate (eficácia da arma, risco de ferimento)
// → Processamento (carne/couro/ossos, conservação de massa) → Transporte (capacidade de carga) → consumo.
// Retroalimentação: decremento de densidade da fauna (1/(K0·km²)) e carcaças para necrófagos (Teorema T14).
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"

namespace girassol {
using namespace phys;

const char* huntPhaseName(HuntPhase p) noexcept {
    static const char* k[] = {"nenhuma", "detecção", "rastreamento", "abordagem", "abate", "processamento", "transporte"};
    const auto i = static_cast<int>(p); return (i >= 0 && i < static_cast<int>(HuntPhase::Count)) ? k[i] : "?";
}

namespace hunt_math {
double detectionProbability(double x, double vis, double skill, double d) noexcept {
    return 1.0 - girassol::dm::exp(-1.2 * std::max(0.0, x) * clampSafe(vis, 0.0, 1.0) * (0.5 + clampSafe(skill, 0.0, 1.0)) / (1.0 + std::max(0.0, d)));
}
double trailDecay(double trail, double precip, double dtH) noexcept {
    const double tau = 12.0 / (1.0 + std::max(0.0, precip) / 2.0);
    return clampSafe(trail, 0.0, 1.0) * girassol::dm::exp(-dtH / tau);
}
double scentFactor(double wu, double wv, double dx, double dy) noexcept {
    const double a = girassol::dm::hypot(wu, wv), b = girassol::dm::hypot(dx, dy);
    if (a < 0.5 || b < 1e-9) return 1.0;
    const double cosv = (wu * dx + wv * dy) / (a * b);            // > 0: vento leva o cheiro do caçador até a presa
    return 1.0 + 0.5 * cosv;
}
double killProbability(double eff, double skill, double vis, double m) noexcept {
    const double size = 1.2 - 0.4 * std::min(1.0, std::max(0.0, m) / 50.0);
    return 1.0 - girassol::dm::exp(-(0.2 + 0.8 * clampSafe(skill, 0.0, 1.0) + 1.5 * std::max(0.0, eff)) * clampSafe(vis, 0.0, 1.0) * size);
}
CarcassYield carcassYield(double m, bool knife) noexcept {
    CarcassYield y;
    m = std::max(0.0, m);
    y.meatKg = (knife ? 0.50 : 0.45) * m;
    y.hideKg = 0.07 * m;
    y.boneKg = 0.15 * m;
    y.offalKg = m - y.meatKg - y.hideKg - y.boneKg;               // fechamento exato do balanço de massa
    return y;
}
double processingHours(double m, bool knife) noexcept { return std::max(1.0, 0.35 * girassol::dm::pow(std::max(0.0, m), 0.75) / (knife ? 1.6 : 1.0)); }
double carryCapacityKg(double age, double health) noexcept {
    const double ageF = age < 16 ? std::max(0.2, age / 16.0) : (age > 60 ? std::max(0.4, 1.0 - (age - 60) / 40.0) : 1.0);
    return 25.0 * ageF * (0.5 + 0.5 * clampSafe(health, 0.0, 1.0));
}
double preyVigilance(Taxon t) noexcept {
    switch (t) {
        case Taxon::MamiferoHerbivoro: return 0.55; case Taxon::Roedor: return 0.6; case Taxon::Primata: return 0.7;
        case Taxon::AveFrugivora: return 0.65; case Taxon::AveAquatica: return 0.7; case Taxon::Reptil: return 0.3;
        default: return 0.5;
    }
}
double preyDanger(Taxon t) noexcept {
    switch (t) {
        case Taxon::MamiferoHerbivoro: return 0.15; case Taxon::Reptil: return 0.20; case Taxon::Primata: return 0.05;
        default: return 0.02;
    }
}
} // namespace hunt_math

namespace {
using namespace hunt_math;
constexpr Taxon kPrey[] = {Taxon::MamiferoHerbivoro, Taxon::Roedor, Taxon::Primata, Taxon::AveFrugivora, Taxon::Reptil, Taxon::AveAquatica};

double visibility(const World& w, const Cell& c) {
    double v = 1.0;
    if (c.weather == CellWeather::Neblina) v = 0.5;
    if (c.weather == CellWeather::ChuvaForte || c.weather == CellWeather::ChuvaTorrencial) v *= 0.6;
    const double h = w.hourOfDay();
    if (h < 5 || h > 19) v *= 0.4;
    return v;
}

void phase(World& w, Citizen& z, HuntPhase p, const std::string& detail) {
    z.hunt.phase = p; z.hunt.hours = 0.0;
    w.huntStagesToday.push_back({w.tick(), z.id, p, z.hunt.target, z.x, z.y, detail});
}

void finish(Citizen& z) { const Taxon t = z.hunt.target; z.hunt = HuntState{}; z.hunt.target = t; }

double cellKm2(const World& w) { return w.cfg.cellSizeM * w.cfg.cellSizeM / 1e6; }
} // namespace

void stepHunt(World& w, Citizen& z) {
    auto& H = z.hunt;
    const Cell& here = w.cell(z.x, z.y);
    const double vis = visibility(w, here);
    const auto& wt = weaponTable()[static_cast<std::size_t>(z.weapon)];
    H.hours += 1.0;
    switch (H.phase) {
        case HuntPhase::Nenhuma:
            phase(w, z, HuntPhase::Deteccao, "procurando sinais de caça");
            [[fallthrough]];
        case HuntPhase::Deteccao: {
            int bx = 0, by = 0; Taxon bt = Taxon::MamiferoHerbivoro; double bv = -1.0, bd = 0.0;
            for (int dy = -2; dy <= 2; ++dy) for (int dx = -2; dx <= 2; ++dx) {
                const int x = z.x + dx, y = z.y + dy;
                if (!w.inBounds(x, y)) continue;
                const Cell& c = w.cell(x, y);
                const double d = std::max(std::abs(dx), std::abs(dy));
                for (Taxon t : kPrey) {
                    const double xi = c.fauna[static_cast<std::size_t>(t)];
                    const double val = xi * std::sqrt(taxonTable()[static_cast<std::size_t>(t)].massKg) / (1.0 + d);
                    if (val > bv) { bv = val; bx = x; by = y; bt = t; bd = d; }
                }
            }
            const double pD = bv > 0 ? detectionProbability(w.cell(bx, by).fauna[static_cast<std::size_t>(bt)], vis, z.skillHunt, bd) : 0.0;
            const double u = w.rng.uniform();
            if (u < pD) {
                H.target = bt; H.tx = bx; H.ty = by;
                H.trail = clampSafe(0.5 + 0.5 * w.cell(bx, by).fauna[static_cast<std::size_t>(bt)], 0.0, 1.0);
                phase(w, z, HuntPhase::Rastreamento, std::string("rastro de ") + taxonTable()[static_cast<std::size_t>(bt)].nome);
            } else if (H.hours > 3.0) {
                finish(z);
                const int d = static_cast<int>(w.rng.below(8));
                moveCitizenToward(w, z, z.x + (d % 3) - 1, z.y + (d / 3) - 1);
            }
            break;
        }
        case HuntPhase::Rastreamento: {
            const Cell& tc = w.cell(H.tx, H.ty);
            const double xt = tc.fauna[static_cast<std::size_t>(H.target)];
            H.trail = clampSafe(trailDecay(H.trail, tc.precipMmH, 1.0) + 0.3 * xt * (0.5 + z.skillHunt), 0.0, 1.0);
            if (H.trail < 0.1 || xt < 1e-4 || H.hours > 8.0) { phase(w, z, HuntPhase::Nenhuma, "rastro perdido"); finish(z); break; }
            if (std::max(std::abs(H.tx - z.x), std::abs(H.ty - z.y)) <= 1) phase(w, z, HuntPhase::Abordagem, "presa à vista");
            else moveCitizenToward(w, z, H.tx, H.ty);
            break;
        }
        case HuntPhase::Abordagem: {
            const double scent = scentFactor(here.u, here.v, H.tx - z.x, H.ty - z.y);
            const double pAlert = clampSafe(preyVigilance(H.target) * (1.0 - 0.6 * wt.stealth - 0.3 * z.skillHunt) * scent, 0.0, 0.95);
            const double u = w.rng.uniform();
            if (u < pAlert) {
                const int d = static_cast<int>(w.rng.below(8));
                const int nx = std::clamp(H.tx + 2 * ((d % 3) - 1), 0, w.side() - 1), ny = std::clamp(H.ty + 2 * ((d / 3) - 1), 0, w.side() - 1);
                H.tx = nx; H.ty = ny; H.trail *= 0.7;
                phase(w, z, HuntPhase::Rastreamento, "a presa percebeu e fugiu");
            } else {
                phase(w, z, HuntPhase::Abate, "aproximação silenciosa");
            }
            break;
        }
        case HuntPhase::Abate: {
            Cell& tc = w.cell(H.tx, H.ty);
            const auto& sp = taxonTable()[static_cast<std::size_t>(H.target)];
            const double eff = craft_math::weaponEffectiveness(wt.hunt, std::max(0.3, z.weaponQuality), z.weaponDurability);
            const double pK = killProbability(z.weapon == WeaponType::Nenhuma ? 0.0 : eff, z.skillHunt, vis, sp.massKg);
            const double uK = w.rng.uniform();
            const double uInj = w.rng.uniform();
            const double uMag = w.rng.uniform();
            const bool ok = uK < pK && tc.fauna[static_cast<std::size_t>(H.target)] > 1e-4;
            if (z.weapon != WeaponType::Nenhuma) {
                z.weaponDurability -= craft_math::wearPerUse(wt.wear, sp.massKg, tc.precipMmH > 0.5);
                if (z.weaponDurability <= 0) { w.log(LogKind::Fabricacao, z.id, z.name + " quebrou a " + weaponName(z.weapon)); z.weapon = WeaponType::Nenhuma; z.weaponDurability = 0; z.weaponQuality = 0; }
            }
            z.skillHunt = clampSafe(z.skillHunt + 0.01, 0.0, 1.0);
            if (uInj < preyDanger(H.target) * (1.0 - wt.defense)) {
                harmCitizen(w, z, 0.1 + 0.25 * uMag, H.target == Taxon::Reptil ? "picada de jararaca" : "ferimento na caça", true);
                if (!z.alive) return;
            }
            double kcalRec = 0.0;
            if (ok) {
                auto& x = tc.fauna[static_cast<std::size_t>(H.target)];
                x = std::max(0.0, x - 1.0 / (sp.k0PerKm2 * cellKm2(w)));
                H.carcassKg = sp.massKg; H.workH = 0.0;
                z.kills++;
                kcalRec = sp.massKg * 1500.0 * (z.boneKnife > 0 ? 0.5 : 0.45);
                if (H.target == Taxon::Roedor && z.inf[5].st == InfState::S && w.rng.chance(0.05 * w.zoonoticPrevalence[static_cast<std::size_t>(Taxon::Roedor)]))
                    z.inf[5] = Infection{InfState::E, 0.f, 1.f};
                w.log(LogKind::Caca, z.id, z.name + " caçou " + sp.nome + " com " + weaponName(z.weapon));
                phase(w, z, HuntPhase::Processamento, "abate de " + std::string(sp.nome));
            } else {
                H.trail *= 0.6;
                phase(w, z, HuntPhase::Rastreamento, "errou o golpe");
            }
            w.huntsToday.push_back({w.tick(), z.id, H.target, ok, kcalRec, z.weapon});
            break;
        }
        case HuntPhase::Processamento: {
            const bool knife = z.boneKnife > 0.0;
            H.workH += 1.0 * (0.7 + 0.6 * z.mood);
            if (H.workH >= processingHours(H.carcassKg, knife)) {
                const CarcassYield y = carcassYield(H.carcassKg, knife);
                const double cap = carryCapacityKg(z.ageYears, z.health);
                // prioridade de carga: carne > couro > osso; excedente fica como carcaça
                const double meat = std::min(y.meatKg, cap);
                const double hide = std::min(y.hideKg, std::max(0.0, cap - meat));
                const double bone = std::min(y.boneKg, std::max(0.0, cap - meat - hide));
                H.meatKg = meat; H.hideKg = hide; H.boneKg = bone;
                Cell& c = w.cell(z.x, z.y);
                c.carrionKg += y.offalKg + (y.meatKg - meat) + (y.hideKg - hide) + (y.boneKg - bone);
                if (knife) { z.boneKnife = std::max(0.0, z.boneKnife - 0.05); }
                H.carcassKg = 0.0;
                phase(w, z, HuntPhase::Transporte, "carregando " + std::to_string(static_cast<int>(meat + hide + bone)) + " kg");
            }
            break;
        }
        case HuntPhase::Transporte: {
            const Structure* home = structureById(w, z.homeId);
            const bool atHome = !home || home->destroyed || (home->x == z.x && home->y == z.y) || std::abs(home->x - z.x) + std::abs(home->y - z.y) > 12;
            if (!atHome && H.hours < 12.0) { moveCitizenToward(w, z, home->x, home->y); break; }
            const double kcal = H.meatKg * 1500.0;
            const double eat = std::min(std::max(0.0, 2500.0 - z.gutKcal), kcal);
            z.gutKcal += eat; z.foodKcal += kcal - eat;
            z.hideKg += H.hideKg; z.boneKg += H.boneKg;
            phase(w, z, HuntPhase::Nenhuma, "carne guardada em casa");
            finish(z);
            break;
        }
        case HuntPhase::Count: finish(z); break;
    }
}

} // namespace girassol
