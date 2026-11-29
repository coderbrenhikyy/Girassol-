// Projeto Girassol v3.1.0 — immunity.cpp (Lote 2)
// Dinâmica intra-hospedeiro (carga patogênica L × resposta efetora E), farmacocinética/farmacodinâmica dos
// remédios, feridas com contaminação bacteriana, sintomas (febre, anorexia, diarreia, tosse, dor) que
// acoplam a doença à fome, sede, curiosidade e mobilidade. Integração por passos exatos (Teoremas T10–T11).
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"

namespace girassol {
using namespace phys;

namespace immune_math {
HostParams hostParams(const PathogenSpec& sp, double immunity) noexcept {
    const double D = std::max(0.5, sp.infectDays);
    HostParams h;
    h.rho = 13.0 / D;                                            // replicação [1/dia]
    h.kappa = 38.0 / D;                                          // eliminação pela resposta efetora
    h.alpha = 5.0 / D * (0.4 + 0.8 * clampSafe(immunity, 0.0, 1.0));   // ativação imune (estado nutricional/fadiga)
    h.delta = 0.16 / D;                                          // contração da resposta
    return h;
}

double loadStep(double L, double r, double rho, double dt) noexcept {
    L = std::max(0.0, L);
    if (L == 0.0 || dt <= 0) return L;
    if (std::fabs(r) < 1e-12) return L / (1.0 + rho * L * dt);
    const double e = girassol::dm::exp(std::clamp(r * dt, -60.0, 60.0));
    const double den = r + rho * L * (e - 1.0);
    if (!(std::fabs(den) > 1e-300)) return L;
    return std::max(0.0, r * L * e / den);
}

double effectorStep(double E, double L, double alpha, double delta, double dt) noexcept {
    const double a = alpha * std::max(0.0, L) + delta;
    if (a <= 0) return clampSafe(E, 0.0, 1.0);
    const double es = alpha * std::max(0.0, L) / a;
    return clampSafe(es + (clampSafe(E, 0.0, 1.0) - es) * girassol::dm::exp(-a * dt), 0.0, 1.0);
}

double drugDecay(double C, double halfLifeH, double dtH) noexcept {
    return std::max(0.0, C) * girassol::dm::exp(-girassol::dm::log(2.0) * dtH / std::max(1e-6, halfLifeH));
}

double drugKill(double C, double eff, double res) noexcept {
    C = std::max(0.0, C);
    return 3.0 * clampSafe(eff, 0.0, 1.0) * (1.0 - clampSafe(res, 0.0, 1.0)) * C / (0.5 + C);
}
} // namespace immune_math

namespace {
// pesos sintomáticos por patógeno: febre, diarreia, tosse, dor
struct SymW { double fever, diarrhea, cough, pain; };
SymW symWeights(int p) noexcept {
    switch (p) {
        case 0: return {0.7, 0.0, 1.0, 0.4};
        case 1: return {1.0, 0.1, 0.0, 1.0};
        case 2: return {0.2, 1.0, 0.0, 0.3};
        case 3: return {1.0, 0.1, 0.0, 0.6};
        case 4: return {0.0, 0.5, 0.2, 0.4};
        case 5: return {0.9, 0.2, 0.1, 0.9};
        case 6: return {0.3, 0.6, 0.0, 0.5};
        case 7: return {0.4, 0.0, 0.0, 0.3};
        case 8: return {0.8, 0.0, 0.0, 1.0};
        default: return {0, 0, 0, 0};
    }
}
} // namespace

Symptoms symptomsOf(const Citizen& z) noexcept {
    Symptoms s;
    double ns = 1, nf = 1, nd = 1, nc = 1, np = 1;
    for (int p = 0; p < kPathogens; ++p) {
        const auto& f = z.inf[static_cast<std::size_t>(p)];
        if (f.st != InfState::I) continue;
        const double sev = clampSafe(static_cast<double>(f.load) * f.virulence, 0.0, 1.0);
        const SymW wgt = symWeights(p);
        ns *= 1 - sev; nf *= 1 - sev * wgt.fever; nd *= 1 - sev * wgt.diarrhea; nc *= 1 - sev * wgt.cough; np *= 1 - sev * wgt.pain;
    }
    s.severity = 1 - ns; s.fever = 1 - nf; s.diarrhea = 1 - nd; s.cough = 1 - nc; s.pain = 1 - np;
    s.anorexia = 0.5 * s.severity;
    s.mobility = std::max(0.1, 1.0 - 0.6 * s.severity - 0.5 * clampSafe(z.wound, 0.0, 1.0));
    return s;
}

const char* symptomSummary(const Symptoms& s) noexcept {
    if (s.severity < 0.05) return "sem sintomas";
    if (s.diarrhea > 0.3) return "diarreia e fraqueza";
    if (s.fever > 0.4 && s.pain > 0.4) return "febre alta e dores no corpo";
    if (s.cough > 0.3) return "tosse e febre";
    if (s.fever > 0.2) return "febre";
    return "mal-estar";
}

bool stepWithinHost(World& w, Citizen& z, int p, double hrs) {
    auto& f = z.inf[static_cast<std::size_t>(p)];
    const auto& sp = pathogenTable()[static_cast<std::size_t>(p)];
    const auto hp = immune_math::hostParams(sp, z.immunity);
    const double dtD = hrs / 24.0;
    const double res = resistanceApplies(p) ? w.resistance[static_cast<std::size_t>(p)] : 0.0;
    const double kill = immune_math::drugKill(f.drug, f.drugEff, res);
    const double r = hp.rho - hp.kappa * f.effector - kill;
    const double L1 = immune_math::loadStep(f.load, r, hp.rho, dtD);
    const double E1 = immune_math::effectorStep(f.effector, f.load, hp.alpha, hp.delta, dtD);
    f.load = static_cast<float>(clampSafe(L1, 0.0, 1.0));
    f.effector = static_cast<float>(E1);
    f.drug = static_cast<float>(immune_math::drugDecay(f.drug, 12.0, hrs));
    if (f.drug < 1e-3f) { f.drug = 0.f; f.drugEff = 0.f; }
    const double D = sp.infectDays * 24.0;
    return (f.load < 0.01f && f.timerH >= 0.25 * D) || f.timerH >= 3.0 * D;
}

double administerRemedy(World& w, Citizen& healer, Citizen& patient, RemedyType r, int p) {
    auto& stock = healer.remedies[static_cast<std::size_t>(r)];
    if (stock <= 0) return 0.0;
    stock--;
    const double skill = 0.7 + 0.3 * clampSafe(healer.skillHeal, 0.0, 1.0);
    double eff = 0.0;
    if (p >= 0 && p < kPathogens) {
        auto& f = patient.inf[static_cast<std::size_t>(p)];
        eff = remedyEfficacy(r, p) * skill;
        f.drug += 1.0f;
        f.drugEff = static_cast<float>(std::max(static_cast<double>(f.drugEff), eff));
        w.treatmentsToday[static_cast<std::size_t>(p)]++;
        // alívio sintomático imediato (antitérmico/analgésico)
        patient.health = clampSafe(patient.health + 0.05 * remedyTargetEfficacy(r, Target::Sintoma), 0.0, 1.0);
    } else {
        eff = remedyTargetEfficacy(r, Target::Ferimento) * skill;
        patient.dressing = std::max(patient.dressing, eff);
        patient.woundLoad *= 1.0 - 0.5 * remedyTargetEfficacy(r, Target::Bacteria);
    }
    if (r == RemedyType::SoroCaseiro) patient.waterDeficitL = std::max(0.0, patient.waterDeficitL - 1.5);
    healer.skillHeal = clampSafe(healer.skillHeal + 0.02, 0.0, 1.0);
    return eff;
}

void stepWounds(World& w, Citizen& z, double hrs) {
    if (z.wound <= 0.0) { z.wound = 0.0; z.woundLoad = 0.0; z.dressing *= girassol::dm::exp(-hrs / 48.0); return; }
    const double dtD = hrs / 24.0;
    // contaminação bacteriana da ferida: Bernoulli exato b' = b (ρ_b − κ_b − k_d − ρ_b b)
    const double rhoB = 1.5 * z.wound;
    const double rB = rhoB - 1.2 * z.immunity - 2.0 * z.dressing;
    if (z.woundLoad > 0 && rhoB > 0) z.woundLoad = clampSafe(immune_math::loadStep(z.woundLoad, rB, rhoB, dtD), 0.0, 1.0);
    // cicatrização exponencial exata
    const double h = (0.5 + z.immunity) / 4.0 * (1.0 - 0.7 * z.woundLoad) * (1.0 + 1.5 * z.dressing);
    z.wound *= girassol::dm::exp(-h * dtD);
    z.dressing *= girassol::dm::exp(-hrs / 48.0);
    if (z.woundLoad > 0.5) {
        z.health = clampSafe(z.health - 0.01 * (z.woundLoad - 0.5) * hrs, 0.0, 1.0);
        if (z.health <= 0.0) { killCitizen(w, z, "infecção de ferida (sepse)"); return; }
    }
    if (z.wound < 0.01) { z.wound = 0.0; z.woundLoad = 0.0; }
}

void stepResistanceDaily(World& w) {
    std::array<int, kPathogens> infected{};
    for (const auto& z : w.citizens) if (z.alive) for (int p = 0; p < kPathogens; ++p) infected[static_cast<std::size_t>(p)] += z.inf[static_cast<std::size_t>(p)].st == InfState::I;
    for (int p = 0; p < kPathogens; ++p) {
        const auto i = static_cast<std::size_t>(p);
        if (!resistanceApplies(p)) { w.resistance[i] = 0.0; continue; }
        if (w.resistance[i] <= 0.0) w.resistance[i] = 0.01;      // frequência basal de mutantes resistentes
        const double u = infected[i] > 0 ? std::min(1.0, static_cast<double>(w.treatmentsToday[i]) / infected[i]) : (w.treatmentsToday[i] > 0 ? 1.0 : 0.0);
        w.resistance[i] = craft_math::resistanceStep(w.resistance[i], u, 0.25, 0.02, 1.0);
    }
}

} // namespace girassol
