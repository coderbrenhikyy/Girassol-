// Projeto Girassol v3.1.0 — construction.cpp (Lote 2)
// Casas de taipa e ocas por etapas: Coleta → Fundação → Estrutura → Cobertura → Isolamento → Ocupada,
// com manutenção e degradação contínua (idade, chuva, vento, cupins, chuva ácida) até Ruína.
// Térmica interna: modelo RC de um nó resolvido exatamente (Teorema T9, DOCS_LOTE_2).
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"

namespace girassol {
using namespace phys;

const char* buildStageName(BuildStage s) noexcept {
    static const char* k[] = {"coleta", "fundação", "estrutura", "cobertura", "isolamento", "ocupada", "ruína"};
    const auto i = static_cast<int>(s); return (i >= 0 && i < static_cast<int>(BuildStage::Count)) ? k[i] : "?";
}

StageReq stageRequirement(StructureType t, BuildStage s) noexcept {
    // Oca (tupi): esteios de madeira, trama de cipó, cobertura de sapê/pindoba (fibra).
    // Casa de taipa (pau-a-pique): alicerce de pedra, trama de madeira e cipó, barreamento (barro ≈ "pedra").
    if (t == StructureType::Oca) {
        switch (s) {
            case BuildStage::Coleta: return {10, 5, 0, 2};
            case BuildStage::Fundacao: return {8, 0, 0, 6};
            case BuildStage::Estrutura: return {24, 6, 0, 16};
            case BuildStage::Cobertura: return {0, 24, 0, 12};
            case BuildStage::Isolamento: return {0, 8, 0, 6};
            default: return {0, 0, 0, 1};
        }
    }
    switch (s) {
        case BuildStage::Coleta: return {10, 0, 10, 2};
        case BuildStage::Fundacao: return {0, 0, 25, 10};
        case BuildStage::Estrutura: return {40, 8, 0, 24};
        case BuildStage::Cobertura: return {10, 20, 0, 16};
        case BuildStage::Isolamento: return {0, 0, 20, 20};
        default: return {0, 0, 0, 1};
    }
}

namespace build_math {
double envelopeAreaM2(StructureType t) noexcept { return t == StructureType::Oca ? 150.0 : 110.0; }
double thermalMassJK(StructureType t) noexcept { return t == StructureType::Oca ? 3.0e6 : 2.5e7; }   // taipa: ~30 t de terra

double envelopeR(StructureType t, BuildStage s, double hideKg, double integrity) noexcept {
    if (s < BuildStage::Cobertura || s == BuildStage::Ruina) return 0.0;      // sem teto: sem envoltória
    double r = t == StructureType::Oca ? 0.5 : 0.3;                            // palha com infiltração / taipa nua
    if (s == BuildStage::Ocupada) r += (t == StructureType::Oca ? 0.6 : 0.35) + std::min(0.4, 0.04 * std::max(0.0, hideKg));
    return 0.15 + r * clampSafe(integrity, 0.0, 1.0);                          // filmes superficiais + paredes
}

double indoorEquilibrium(double tOut, double qW, double ua) noexcept { return ua > 0 ? tOut + qW / ua : tOut; }

double indoorStep(double tIn, double tOut, double qW, double ua, double c, double dt) noexcept {
    if (ua <= 0 || c <= 0) return tOut;
    const double teq = indoorEquilibrium(tOut, qW, ua);
    return teq + (tIn - teq) * girassol::dm::exp(-dt * ua / c);
}

double degradationRate(StructureType t, double precip, double wind, double termites, double ph, double wet) noexcept {
    const bool oca = t == StructureType::Oca;
    const double age = 1.0 / ((oca ? 3.0 : 15.0) * 8766.0);                   // τ_idade: palha 3 anos, taipa 15
    const double rain = 4e-4 * std::max(0.0, precip) * (oca ? 1.5 : 1.0) * (1.0 + wet);
    const double w = 2e-5 * sq(std::max(0.0, wind - 8.0));
    const double term = 3e-5 * std::max(0.0, termites);
    const double acid = 1e-4 * std::max(0.0, 5.6 - ph) * std::max(0.0, precip);
    return age + rain + w + term + acid;
}

double decayStep(double integrity, double k, double dtH) noexcept { return clampSafe(integrity, 0.0, 1.0) * girassol::dm::exp(-std::max(0.0, k) * dtH); }
} // namespace build_math

Structure* structureById(World& w, std::int32_t id) noexcept {
    if (id < 0) return nullptr;
    for (auto& s : w.structures) if (static_cast<std::int32_t>(s.id) == id) return &s;
    return nullptr;
}
const Structure* structureById(const World& w, std::int32_t id) noexcept {
    if (id < 0) return nullptr;
    for (const auto& s : w.structures) if (static_cast<std::int32_t>(s.id) == id) return &s;
    return nullptr;
}

double perceivedTemperature(const World& w, const Citizen& z, bool* sheltered) noexcept {
    const Structure* s = structureById(w, z.homeId);
    const bool in = s && !s->destroyed && s->stage >= BuildStage::Cobertura && s->stage != BuildStage::Ruina && s->x == z.x && s->y == z.y && s->integrity > 0.4;
    if (sheltered) *sheltered = in && s->stage == BuildStage::Ocupada;
    return in ? s->indoorT : w.cell(z.x, z.y).T;
}

void missingMaterials(const Structure& s, const Citizen& z, double& wood, double& fiber, double& stone) noexcept {
    wood = fiber = stone = 0;
    if (s.destroyed) return;
    if (s.stage == BuildStage::Ocupada) {
        if (s.integrity < 0.85) {
            if (s.type == StructureType::Oca) { fiber = std::max(0.0, 2.0 - z.fiber); wood = std::max(0.0, 1.0 - z.wood); }
            else { stone = std::max(0.0, 2.0 - z.stone); wood = std::max(0.0, 1.0 - z.wood); }
        }
        return;
    }
    if (s.stagePaid || s.stage == BuildStage::Ruina) return;
    const StageReq r = stageRequirement(s.type, s.stage);
    wood = std::max(0.0, r.wood - s.stockWood - z.wood);
    fiber = std::max(0.0, r.fiber - s.stockFiber - z.fiber);
    stone = std::max(0.0, r.stone - s.stockStone - z.stone);
}

Structure* startStructure(World& w, Citizen& z) {
    const bool casa = (z.knowledge & TechTaipa) && z.stone >= 10 && z.wood >= 10;
    const bool oca = (z.knowledge & TechOca) && z.wood >= 10 && z.fiber >= 5;
    if (!casa && !oca) return nullptr;
    auto okSite = [&](int x, int y) {
        if (!w.inBounds(x, y)) return false;
        const Cell& c = w.cell(x, y);
        return c.structureId < 0 && !isWater(c.terrain) && c.terrain != Terrain::Volcano && c.terrain != Terrain::Mountain;
    };
    int bx = z.x, by = z.y; bool found = okSite(bx, by);
    for (int r = 1; r <= 3 && !found; ++r)
        for (int dy = -r; dy <= r && !found; ++dy)
            for (int dx = -r; dx <= r; ++dx) if (okSite(z.x + dx, z.y + dy)) { bx = z.x + dx; by = z.y + dy; found = true; break; }
    if (!found) return nullptr;
    Structure ns;
    ns.id = w.nextStructureId++; ns.type = casa ? StructureType::Casa : StructureType::Oca; ns.x = bx; ns.y = by;
    ns.ownerId = z.id; ns.capacity = casa ? 5 : 8; ns.progress = 0.0; ns.integrity = 1.0;
    ns.stage = BuildStage::Coleta; ns.indoorT = w.cell(bx, by).T;
    w.structures.push_back(ns);
    w.cell(bx, by).structureId = static_cast<std::int32_t>(ns.id);
    z.homeId = static_cast<std::int32_t>(ns.id);
    for (auto& o : w.citizens) if (o.alive && static_cast<std::int64_t>(o.id) == z.partnerId && o.homeId < 0) o.homeId = z.homeId;
    // clareira: 0.5 ha de mata removida (Δbiomassa média = 0.5e4 m² · B / área da célula); 30% vira serrapilheira
    Cell& c = w.cell(bx, by);
    const double cleared = std::min(c.biomass, c.biomass * 0.5e4 / (w.cfg.cellSizeM * w.cfg.cellSizeM));
    c.biomass -= cleared; c.litter += 0.3 * cleared;
    w.log(LogKind::Construcao, z.id, z.name + " abriu o canteiro de uma " + (casa ? "casa de taipa" : "oca") + " (etapa: coleta)");
    return &w.structures.back();
}

namespace {
void deposit(Structure& s, Citizen& z) {
    const StageReq r = stageRequirement(s.type, s.stage);
    auto mv = [](double need, double& stock, double& inv) { const double d = std::clamp(need - stock, 0.0, inv); stock += d; inv -= d; };
    mv(r.wood, s.stockWood, z.wood); mv(r.fiber, s.stockFiber, z.fiber); mv(r.stone, s.stockStone, z.stone);
}
} // namespace

bool workOnStructure(World& w, Citizen& z, Structure& s) {
    if (s.destroyed || s.stage == BuildStage::Ruina) return false;
    if (s.stage == BuildStage::Ocupada) {
        // manutenção: palha nova (oca) ou barreamento (casa)
        if (s.integrity >= 0.98) return false;
        const bool oca = s.type == StructureType::Oca;
        if (z.wood < 0.5 || (oca ? z.fiber < 1.0 : z.stone < 1.0)) return false;
        z.wood -= 0.5; if (oca) z.fiber -= 1.0; else z.stone -= 1.0;
        s.integrity = std::min(1.0, s.integrity + 0.08 * (0.5 + z.skillBuild));
        s.wetness *= 0.5;
        if (z.hideKg >= 1.0 && (z.knowledge & TechCurtume) && s.hideKg < 10.0) { z.hideKg -= 1.0; s.hideKg += 1.0; }
        z.skillBuild = clampSafe(z.skillBuild + 0.003, 0.0, 1.0);
        return true;
    }
    if (!s.stagePaid) {
        deposit(s, z);
        const StageReq r = stageRequirement(s.type, s.stage);
        if (s.stockWood + 1e-9 < r.wood || s.stockFiber + 1e-9 < r.fiber || s.stockStone + 1e-9 < r.stone) return false;
        s.stockWood -= r.wood; s.stockFiber -= r.fiber; s.stockStone -= r.stone;
        s.stagePaid = true;
    }
    int helpers = 1;
    for (const auto& o : w.citizens) if (o.alive && o.id != z.id && o.homeId == static_cast<std::int32_t>(s.id) && o.x == s.x && o.y == s.y && o.ageYears >= 12) ++helpers;
    const StageReq r = stageRequirement(s.type, s.stage);
    const double motivation = 0.7 + 0.6 * clampSafe(z.mood, 0.0, 1.0);
    s.stageProgress += (0.5 + z.skillBuild) * std::sqrt(static_cast<double>(helpers)) * motivation / std::max(1.0, r.hours);
    z.skillBuild = clampSafe(z.skillBuild + 0.01, 0.0, 1.0);
    if (s.stageProgress >= 1.0) {
        s.stageProgress = 0.0; s.stagePaid = false;
        s.stage = static_cast<BuildStage>(static_cast<int>(s.stage) + 1);
        const char* nm = s.type == StructureType::Casa ? "casa de taipa" : "oca";
        if (s.stage == BuildStage::Ocupada) {
            s.integrity = 1.0;
            w.log(LogKind::Construcao, z.id, z.name + " terminou a " + nm + " e a família se mudou");
        } else {
            w.log(LogKind::Construcao, z.id, z.name + " concluiu a etapa anterior da " + nm + "; agora: " + buildStageName(s.stage));
        }
    }
    s.progress = s.stage == BuildStage::Ocupada ? 1.0 : clampSafe((static_cast<int>(s.stage) + s.stageProgress) / 5.0, 0.0, 0.999);
    return true;
}

void stepStructures(World& w, double dt) {
    const double hrs = dt / 3600.0;
    const double hour = w.hourOfDay();
    const bool night = hour >= 18 || hour < 6;
    for (auto& s : w.structures) {
        if (s.destroyed) continue;
        Cell& c = w.cell(s.x, s.y);
        s.ageDays += hrs / 24.0;
        int occ = 0; bool fire = false;
        for (const auto& z : w.citizens)
            if (z.alive && z.homeId == static_cast<std::int32_t>(s.id) && z.x == s.x && z.y == s.y) { ++occ; fire |= (z.knowledge & TechFogo) != 0; }
        s.occupants = occ;
        // ── Térmica RC: ganhos internos (metabolismo 100 W/pessoa; fogueira 800 W à noite se fria)
        const double rEff = build_math::envelopeR(s.type, s.stage, s.hideKg, s.integrity);
        if (rEff > 0) {
            const double ua = build_math::envelopeAreaM2(s.type) / rEff;
            const double q = 100.0 * occ + ((fire && night && c.T < kT0 + 20.0 && occ > 0) ? 800.0 : 0.0);
            s.indoorT = build_math::indoorStep(s.indoorT, c.T, q, ua, build_math::thermalMassJK(s.type), dt);
        } else {
            s.indoorT = c.T;
        }
        // ── Umidade da cobertura (palha encharca com chuva, seca com calor/vento)
        if (s.type == StructureType::Oca && s.stage >= BuildStage::Cobertura) {
            const double wind = girassol::dm::hypot(c.u, c.v);
            const double dry = 0.04 * (1.0 + 0.1 * wind) * std::max(0.2, (c.T - kT0) / 25.0);
            s.wetness = clampSafe(s.wetness + 0.05 * c.precipMmH * hrs - dry * s.wetness * hrs, 0.0, 1.0);
        }
        // ── Degradação contínua (exata, exponencial)
        const double k = build_math::degradationRate(s.type, c.precipMmH, girassol::dm::hypot(c.u, c.v),
                                                     c.fauna[static_cast<std::size_t>(Taxon::Isoptero)], c.rainPh, s.wetness);
        s.integrity = build_math::decayStep(s.integrity, k, hrs);
        if (s.integrity < 0.1) {
            s.destroyed = true; s.stage = BuildStage::Ruina; c.structureId = -1;
            c.litter += 0.02;                                        // madeira/palha voltam ao solo
            w.log(LogKind::Construcao, s.ownerId, std::string("A ") + (s.type == StructureType::Oca ? "oca" : "casa") + " #" + std::to_string(s.id) + " virou ruína");
        }
    }
}

} // namespace girassol
