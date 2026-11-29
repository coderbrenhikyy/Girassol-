// Projeto Girassol v3.1.0 — romance.cpp (Lote 2)
// Vínculos afetivos: compatibilidade (personalidade, idade, cultura), encontros com sinais/conversas por voz ou
// LIBRAS, atração com crescimento saturante, confiança, conflitos (escassez, ciúme) com decaimento exponencial,
// apoio mútuo (partilha de comida), luto e bem-estar (mood) com relaxação exata. Transições de status com
// histerese (Teorema T13: ausência de oscilação de alta frequência).
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"
#include "girassol/llm_bridge.hpp"

#include <bit>

namespace girassol {
using namespace phys;

const char* romanceStatusName(RomanceStatus s) noexcept {
    static const char* k[] = {"conhecido", "amizade", "interesse", "namoro", "parceria", "rompido"};
    const auto i = static_cast<int>(s); return (i >= 0 && i < static_cast<int>(RomanceStatus::Count)) ? k[i] : "?";
}

namespace romance_math {
double compatibility(const Citizen& a, const Citizen& b) noexcept {
    const std::uint32_t uni = a.knowledge | b.knowledge, inter = a.knowledge & b.knowledge;
    const double jac = uni == 0 ? 0.5 : static_cast<double>(std::popcount(inter)) / std::popcount(uni);
    const double dAge = (a.ageYears - b.ageYears) / 8.0;
    return clampSafe(0.35 * (1.0 - std::fabs(a.sociability - b.sociability)) + 0.25 * (1.0 - std::fabs(a.curiosity - b.curiosity))
                     + 0.2 * girassol::dm::exp(-dAge * dAge) + 0.2 * jac, 0.0, 1.0);
}
bool attractedTo(const Citizen& a, const Citizen& b) noexcept {
    switch (a.orientation) { case 0: return a.female != b.female; case 1: return a.female == b.female; default: return true; }
}
double attractionStep(double a, double comp, double eff, double gain) noexcept {
    a = clampSafe(a, 0.0, 1.0);
    const double d = comp - 0.3;
    return clampSafe(a + gain * clampSafe(eff, 0.0, 1.0) * d * (d > 0 ? (1.0 - a) : a), 0.0, 1.0);
}
RomanceStatus nextStatus(RomanceStatus cur, const Affinity& ab, const Affinity& ba, bool eligible, bool bothFree) noexcept {
    const double v = std::min(ab.value, ba.value), at = std::min(ab.attraction, ba.attraction);
    const double tr = std::min(ab.trust, ba.trust), cf = std::max(ab.conflict, ba.conflict);
    const double hrs = std::min(ab.hoursTogether, ba.hoursTogether);
    switch (cur) {
        case RomanceStatus::Conhecido: return v >= 0.35 ? RomanceStatus::Amizade : cur;
        case RomanceStatus::Amizade:
            if (v < 0.15) return RomanceStatus::Conhecido;
            return (eligible && at >= 0.40) ? RomanceStatus::Interesse : cur;
        case RomanceStatus::Interesse:
            if (at < 0.25) return RomanceStatus::Amizade;
            return (eligible && bothFree && at >= 0.60 && v >= 0.55) ? RomanceStatus::Namoro : cur;
        case RomanceStatus::Namoro:
            if (cf >= 0.70 && tr < 0.35) return RomanceStatus::Rompido;
            return (tr >= 0.65 && hrs >= 300.0) ? RomanceStatus::Parceria : cur;
        case RomanceStatus::Parceria: return (cf >= 0.80 && tr < 0.35) ? RomanceStatus::Rompido : cur;
        case RomanceStatus::Rompido: return cf < 0.15 ? RomanceStatus::Amizade : cur;
        default: return cur;
    }
}
double relax(double x, double target, double tauH, double dtH) noexcept { return target + (x - target) * girassol::dm::exp(-dtH / std::max(1e-6, tauH)); }
} // namespace romance_math

Affinity* findBond(Citizen& a, std::uint32_t b) noexcept { for (auto& f : a.affinities) if (f.other == b) return &f; return nullptr; }
const Affinity* findBond(const Citizen& a, std::uint32_t b) noexcept { for (const auto& f : a.affinities) if (f.other == b) return &f; return nullptr; }

Affinity& bond(Citizen& a, std::uint32_t b) {
    if (Affinity* f = findBond(a, b)) return *f;
    if (a.affinities.size() < 24) { a.affinities.push_back(Affinity{}); a.affinities.back().other = b; return a.affinities.back(); }
    // memória social limitada (Dunbar): substitui o vínculo mais fraco que não seja o parceiro
    std::size_t k = 0; double wv = 1e9;
    for (std::size_t i = 0; i < a.affinities.size(); ++i) {
        const auto& f = a.affinities[i];
        if (static_cast<std::int64_t>(f.other) == a.partnerId) continue;
        if (std::fabs(f.value) < wv) { wv = std::fabs(f.value); k = i; }
    }
    a.affinities[k] = Affinity{}; a.affinities[k].other = b;
    return a.affinities[k];
}

Citizen* citizenById(World& w, std::int64_t id) noexcept {
    if (id < 0) return nullptr;
    for (auto& c : w.citizens) if (static_cast<std::int64_t>(c.id) == id) return &c;
    return nullptr;
}
const Citizen* citizenById(const World& w, std::int64_t id) noexcept {
    if (id < 0) return nullptr;
    for (const auto& c : w.citizens) if (static_cast<std::int64_t>(c.id) == id) return &c;
    return nullptr;
}

namespace {
bool kin(const Citizen& a, const Citizen& b) {
    if (static_cast<std::int64_t>(a.id) == b.motherId || static_cast<std::int64_t>(b.id) == a.motherId) return true;
    return a.motherId >= 0 && a.motherId == b.motherId;
}
void setStatus(World& w, Citizen& a, Citizen& b, Affinity& ab, Affinity& ba, RomanceStatus ns) {
    const RomanceStatus old = ab.status;
    if (ns == old) return;
    ab.status = ns; ba.status = ns;
    switch (ns) {
        case RomanceStatus::Namoro:
            a.partnerId = b.id; b.partnerId = a.id;
            if (b.homeId < 0) b.homeId = a.homeId;
            if (a.homeId < 0) a.homeId = b.homeId;
            w.log(LogKind::Namoro, a.id, a.name + " e " + b.name + " começaram a namorar");
            break;
        case RomanceStatus::Parceria: w.log(LogKind::Namoro, a.id, a.name + " e " + b.name + " firmaram parceria de vida"); break;
        case RomanceStatus::Rompido:
            if (a.partnerId == static_cast<std::int64_t>(b.id)) a.partnerId = -1;
            if (b.partnerId == static_cast<std::int64_t>(a.id)) b.partnerId = -1;
            ab.attraction *= 0.3; ba.attraction *= 0.3;
            a.mood = clampSafe(a.mood - 0.15, 0.0, 1.0); b.mood = clampSafe(b.mood - 0.15, 0.0, 1.0);
            w.log(LogKind::Namoro, a.id, a.name + " e " + b.name + " terminaram o namoro");
            break;
        case RomanceStatus::Interesse: w.log(LogKind::Namoro, a.id, a.name + " e " + b.name + " estão interessados um no outro"); break;
        default: break;
    }
}
} // namespace

void courtEncounter(World& w, Citizen& z, Citizen& o) {
    using namespace romance_math;
    const bool eligible = z.ageYears >= 16 && o.ageYears >= 16 && attractedTo(z, o) && attractedTo(o, z) && !kin(z, o);
    const bool needsSign = z.mute || o.deaf;
    const bool bothSign = (z.knowledge & TechLibras) && (o.knowledge & TechLibras);
    const double eff = needsSign ? (bothSign ? 0.95 : 0.35) : 1.0;
    // sinais/conversa (voz PT-BR ou LIBRAS), com efeitos sociais da própria conversa
    auto line = dialogue::converseAbout(w, z, o, Topic::Namoro);
    w.log(LogKind::Conversa, z.id, z.name + " -> " + o.name + ": " + line.text);
    w.conversationsToday.push_back(std::move(line));
    Affinity& ab = bond(z, o.id);
    Affinity& ba = bond(o, z.id);
    const double comp = compatibility(z, o);
    ab.value = clampSafe(ab.value + 0.04 + 0.03 * z.sociability, -1.0, 1.0);
    ba.value = clampSafe(ba.value + 0.035 + 0.03 * o.sociability, -1.0, 1.0);
    if (eligible) {
        ab.attraction = attractionStep(ab.attraction, comp, eff, 0.10);
        ba.attraction = attractionStep(ba.attraction, comp, eff, 0.10);
    }
    ab.trust = clampSafe(ab.trust + 0.02 * eff * (1.0 - ab.trust), 0.0, 1.0);
    ba.trust = clampSafe(ba.trust + 0.02 * eff * (1.0 - ba.trust), 0.0, 1.0);
    ab.hoursTogether += 1.0; ba.hoursTogether += 1.0;
    const bool zFree = z.partnerId < 0 || z.partnerId == static_cast<std::int64_t>(o.id);
    const bool oFree = o.partnerId < 0 || o.partnerId == static_cast<std::int64_t>(z.id);
    setStatus(w, z, o, ab, ba, nextStatus(ab.status, ab, ba, eligible, zFree && oFree));
    z.mood = clampSafe(z.mood + 0.02 * eff, 0.0, 1.0); o.mood = clampSafe(o.mood + 0.02 * eff, 0.0, 1.0);
    // gravidez apenas em namoro/parceria heterossexual
    if ((ab.status == RomanceStatus::Namoro || ab.status == RomanceStatus::Parceria) && z.female != o.female && z.partnerId == static_cast<std::int64_t>(o.id)) {
        Citizen& f = z.female ? z : o; Citizen& m = z.female ? o : z;
        int pop = 0; for (const auto& c : w.citizens) pop += c.alive;
        const double u = w.rng.uniform();
        if (f.pregnancyH < 0 && f.ageYears >= 16 && f.ageYears <= 45 && f.health > 0.5 && m.health > 0.5 && f.homeId >= 0
            && f.reserveKcal > 30000 && pop < w.cfg.maxCitizens && u < 0.03 * (0.7 + 0.6 * f.mood)) {
            f.pregnancyH = 0.0;
            w.log(LogKind::Namoro, f.id, f.name + " está grávida de " + m.name);
        }
    }
}

void stepRelationships(World& w, Citizen& z, double hrs) {
    using namespace romance_math;
    for (auto& f : z.affinities) {
        f.conflict *= girassol::dm::exp(-hrs / 72.0);
        if (f.status == RomanceStatus::Rompido && f.conflict < 0.15) f.status = RomanceStatus::Amizade;
    }
    z.grief *= girassol::dm::exp(-hrs / (30.0 * 24.0));
    double support = 0.0, conflict = 0.0;
    Citizen* p = citizenById(w, z.partnerId);
    if (p && p->alive) {
        Affinity& ab = bond(z, p->id);
        Affinity& ba = bond(*p, z.id);
        const bool near = std::max(std::abs(p->x - z.x), std::abs(p->y - z.y)) <= 1;
        if (near) {
            ab.hoursTogether += hrs;
            support = 1.0;
            // apoio mútuo: partilha de comida com o parceiro faminto
            if (p->gutKcal < 500 && z.foodKcal > 600) {
                z.foodKcal -= 500; p->gutKcal += 500;
                ba.trust = clampSafe(ba.trust + 0.05 * (1.0 - ba.trust), 0.0, 1.0);
                ba.value = clampSafe(ba.value + 0.02, -1.0, 1.0);
                ab.trust = clampSafe(ab.trust + 0.02 * (1.0 - ab.trust), 0.0, 1.0);
            }
            // conflito por escassez: ambos famintos e sedentos
            const double hz = 1.0 - clampSafe(z.gutKcal / 2500.0, 0.0, 1.0), hp = 1.0 - clampSafe(p->gutKcal / 2500.0, 0.0, 1.0);
            if (hz > 0.8 && hp > 0.8 && z.foodKcal < 100) ab.conflict = clampSafe(ab.conflict + 0.01 * hrs, 0.0, 1.0);
            // ciúme: parceiro adjacente a terceiro por quem sente atração
            for (const auto& o : w.citizens) {
                if (!o.alive || o.id == z.id || o.id == p->id) continue;
                if (std::max(std::abs(o.x - p->x), std::abs(o.y - p->y)) > 1) continue;
                const Affinity* pf = findBond(*p, o.id);
                if (pf && pf->attraction > 0.45) { ab.conflict = clampSafe(ab.conflict + 0.02 * hrs, 0.0, 1.0); ab.trust = clampSafe(ab.trust - 0.005 * hrs, 0.0, 1.0); break; }
            }
            // confiança cresce lentamente na convivência
            ab.trust = clampSafe(ab.trust + 0.002 * hrs * (1.0 - ab.trust) * (1.0 - ab.conflict), 0.0, 1.0);
        }
        conflict = ab.conflict;
        const bool eligible = attractedTo(z, *p) && attractedTo(*p, z);
        setStatus(w, z, *p, ab, ba, nextStatus(ab.status, ab, ba, eligible, true));
    }
    // bem-estar: relaxação exponencial (τ = 24 h) para o alvo determinado pelo mundo
    const double hunger = 1.0 - clampSafe(0.6 * z.gutKcal / 2500.0 + 0.4 * z.reserveKcal / 90000.0, 0.0, 1.0);
    const double thirst = clampSafe(z.waterDeficitL / 4.0, 0.0, 1.0);
    bool sheltered = false; (void)perceivedTemperature(w, z, &sheltered);
    const double target = clampSafe(0.55 + 0.15 * support - 0.3 * conflict - 0.3 * z.sickness - 0.2 * hunger - 0.2 * thirst - 0.4 * z.grief
                                    + (sheltered ? 0.05 : 0.0) + 0.05 * std::min(1.0, z.conversations / 50.0), 0.0, 1.0);
    z.mood = clampSafe(relax(z.mood, target, 24.0, hrs), 0.0, 1.0);
}

} // namespace girassol
