// Projeto Girassol v3.1.0 — pathogens.cpp
// SEIRS individual-baseado com rotas direta, vetorial (Ross–Macdonald), hídrica, solo e zoonótica.
// Probabilidade por passo p = 1 − exp(−λ Δt) (Teorema T8: p ∈ [0,1)). Mutação com trade-off
// transmissão–virulência (Anderson & May 1982). Ver DOCS §5.
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"

namespace girassol {
using namespace phys;

const std::array<PathogenSpec, kPathogens>& pathogenTable() {
    using R = Route; using K = PathogenKind; using T = Taxon;
    static const std::array<PathogenSpec, kPathogens> k = {{
        {0, "Síndrome gripal (vírus respiratório)", K::Virus, R::Direta, 0.020, 2, 5, 180, 0.002, -1, T::Primata, 0},
        {1, "Dengue (arbovírus, Aedes)", K::Virus, R::Vetorial, 0.60, 6, 6, 3650, 0.001, 0, T::Diptero, 2},
        {2, "Cólera (Vibrio cholerae)", K::Bacteria, R::Hidrica, 0.050, 1, 5, 365, 0.050, -1, T::Peixe, 2},
        {3, "Malária (Plasmodium, Anopheles)", K::Parasita, R::Vetorial, 0.40, 12, 20, 200, 0.004, 1, T::Diptero, 1},
        {4, "Helmintíase (Ascaris, ancilostomídeos)", K::Parasita, R::Solo, 0.010, 30, 120, 30, 0.0002, -1, T::Anelideo, 4},
        {5, "Leptospirose (Leptospira)", K::Bacteria, R::Zoonotica, 0.030, 7, 10, 365, 0.010, -1, T::Roedor, 5},
        {6, "Esquistossomose (Schistosoma mansoni)", K::Parasita, R::Hidrica, 0.004, 35, 365, 30, 0.0003, -1, T::Molusco, 4},
        {7, "Doença de Chagas (Trypanosoma cruzi)", K::Parasita, R::Vetorial, 0.050, 10, 60, 100000, 0.001, 2, T::Hemiptero, 0},
        {8, "Raiva (Lyssavirus, morcegos)", K::Virus, R::Zoonotica, 0.002, 45, 7, 0, 0.500, -1, T::Quiroptero, 0},
    }};
    return k;
}

namespace {
bool inHouse(const World& w, const Citizen& z, StructureType* type) {
    if (z.homeId < 0) return false;
    for (const auto& s : w.structures)
        if (static_cast<std::int32_t>(s.id) == z.homeId && !s.destroyed && s.progress >= 1.0 && s.x == z.x && s.y == z.y) {
            if (type) *type = s.type;
            return true;
        }
    return false;
}
} // namespace

void stepPathogens(World& w, double dt) {
    using namespace ecology_math;
    const double hrs = dt / 3600.0;
    const int n = w.side();
    const auto& P = pathogenTable();
    const auto cells = w.cells_.size();
    std::vector<int> alive(cells, 0);
    std::vector<std::array<int, kPathogens>> inf(cells, std::array<int, kPathogens>{});
    for (const auto& z : w.citizens) if (z.alive) {
        const auto i = static_cast<std::size_t>(w.idx(z.x, z.y));
        alive[i]++;
        for (int p = 0; p < kPathogens; ++p) if (z.inf[static_cast<std::size_t>(p)].st == InfState::I) inf[i][static_cast<std::size_t>(p)]++;
    }
    // ── Prevalência em vetores (Ross–Macdonald), incluindo ciclos silvestres.
    const double a = 0.3, c = 0.5, mu = 0.12;  // picadas/dia, competência, mortalidade diária
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            Cell& cl = w.cell(x, y);
            const auto i = static_cast<std::size_t>(w.idx(x, y));
            const double eip = degreeDayEip(cl.T);
            const double surv = girassol::dm::exp(-mu * eip);
            const double nh = std::max(1, alive[i]);
            const double yD = inf[i][1] / nh + 0.002 * w.zoonoticPrevalence[static_cast<std::size_t>(Taxon::Primata)];
            const double yM = inf[i][3] / nh + 0.002 * w.zoonoticPrevalence[static_cast<std::size_t>(Taxon::Primata)];  // P. simium
            // Chagas silvestre: gambás (Didelphis) são o principal reservatório de T. cruzi
            const double yC = inf[i][7] / nh + 0.05 * w.zoonoticPrevalence[static_cast<std::size_t>(Taxon::Marsupial)] * std::min(1.0, cl.fauna[static_cast<std::size_t>(Taxon::Marsupial)] * 2.0);
            const double ys[3] = {yD, yM, yC};
            for (int s = 0; s < 3; ++s) {
                auto& zv = cl.vectorInfected[static_cast<std::size_t>(s)];
                const double muS = (s == 2) ? 0.01 : mu;        // triatomíneos vivem meses
                const double rate = a * c * ys[s] * (s == 2 ? 1.0 : surv);
                // integração exata da EDO linear em z no passo: z' = rate(1−z) − μ z
                const double tot = rate + muS;
                const double zs = tot > 0 ? rate / tot : 0.0;
                zv = zs + (zv - zs) * girassol::dm::exp(-tot * hrs / 24.0);
                zv = clampSafe(zv, 0.0, 1.0);
            }
        }
    // ── Introdução rara (spillover) de síndrome gripal
    if (!w.citizens.empty() && w.rng.chance(1.5e-4 * hrs)) {
        auto& z = w.citizens[w.rng.below(static_cast<std::uint32_t>(w.citizens.size()))];
        if (z.alive && z.inf[0].st == InfState::S) { z.inf[0] = Infection{InfState::E, 0.f, 1.0f}; w.log(LogKind::Doenca, z.id, "Novo vírus respiratório surgiu na aldeia"); }
    }
    // ── Infecções individuais
    for (auto& z : w.citizens) {
        if (!z.alive) continue;
        Cell& cl = w.cell(z.x, z.y);
        StructureType st = StructureType::Oca;
        const bool home = inHouse(w, z, &st);
        int nbAlive = 0; std::array<int, kPathogens> nbInf{};
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) if (w.inBounds(z.x + dx, z.y + dy)) {
            const auto i = static_cast<std::size_t>(w.idx(z.x + dx, z.y + dy));
            nbAlive += alive[i];
            for (int p = 0; p < kPathogens; ++p) nbInf[static_cast<std::size_t>(p)] += inf[i][static_cast<std::size_t>(p)];
        }
        const bool boils = (z.knowledge & TechCeramica) && (z.knowledge & TechFogo);
        const bool latrine = (z.knowledge & TechLatrina) != 0;
        const double hunger = 1.0 - clampSafe(z.reserveKcal / 60000.0, 0.0, 1.0);
        for (int p = 0; p < kPathogens; ++p) {
            auto& f = z.inf[static_cast<std::size_t>(p)];
            const auto& sp = P[static_cast<std::size_t>(p)];
            switch (f.st) {
                case InfState::S: {
                    double lambda = 0.0;
                    switch (sp.route) {
                        case Route::Direta: {
                            const double cold = 1.0 + 0.5 * (1.0 - smoothstep(288.0, 300.0, cl.T));
                            lambda = sp.beta * nbInf[static_cast<std::size_t>(p)] / std::max(1.0, static_cast<double>(nbAlive)) * cold * 24.0;
                            break;
                        }
                        case Route::Vetorial: {
                            double bite = 1.0;
                            if (home) bite = (st == StructureType::Casa) ? 0.4 : (p == 7 ? 1.6 : 0.85);
                            const double vd = cl.fauna[static_cast<std::size_t>(sp.vector)];
                            lambda = sp.beta * vd * cl.vectorInfected[static_cast<std::size_t>(sp.vectorSlot)] * bite;
                            break;
                        }
                        case Route::Hidrica:
                            if (p == 2) lambda = sp.beta * cl.waterPathogen / (cl.waterPathogen + 0.3) * (boils ? 0.15 : 1.0) * (z.lastAction == Action::Beber ? 4.0 : 0.3);
                            else {
                                double snail = cl.fauna[static_cast<std::size_t>(Taxon::Molusco)];
                                lambda = sp.beta * snail * ((isWater(cl.terrain) || cl.terrain == Terrain::Wetland || z.lastAction == Action::Pescar) ? 1.0 : 0.05);
                            }
                            break;
                        case Route::Solo:
                            lambda = sp.beta * cl.soilEggs / (cl.soilEggs + 1.0) * (latrine ? 0.3 : 1.0) * 24.0;
                            break;
                        case Route::Zoonotica:
                            if (p == 5) lambda = sp.beta * w.zoonoticPrevalence[static_cast<std::size_t>(Taxon::Roedor)] * std::min(1.0, cl.fauna[static_cast<std::size_t>(Taxon::Roedor)] * 2.0) * (cl.surfaceWaterMm > 50 ? 3.0 : 0.1);
                            else lambda = sp.beta * cl.fauna[static_cast<std::size_t>(Taxon::Quiroptero)] * w.zoonoticPrevalence[static_cast<std::size_t>(Taxon::Quiroptero)]
                                          * ((home && st == StructureType::Casa) ? 0.1 : 1.0) * 0.05;
                            break;
                    }
                    const double pInf = 1.0 - girassol::dm::exp(-lambda * (1.2 - z.immunity) * hrs / 24.0);
                    if (lambda > 0 && w.rng.chance(pInf)) {
                        f.st = InfState::E; f.timerH = 0; f.load = 0.f; f.effector = 0.f;
                        // virulência herdada com mutação (passeio aleatório log-normal)
                        f.virulence = static_cast<float>(clampSafe(girassol::dm::exp(0.08 * w.rng.normal()), 0.3, 3.0));
                    }
                    break;
                }
                case InfState::E:
                    f.timerH += static_cast<float>(hrs);
                    if (f.timerH >= sp.incubDays * 24.0) {
                        f.st = InfState::I; f.timerH = 0;
                        f.load = 0.05f; f.effector = 0.0f;        // inóculo inicial (Lote 2: dinâmica intra-hospedeiro)
                        w.log(LogKind::Doenca, z.id, z.name + " adoeceu: " + sp.nome);
                    }
                    break;
                case InfState::I: {
                    f.timerH += static_cast<float>(hrs);
                    const bool resolved = stepWithinHost(w, z, p, hrs);
                    const double L = f.load;
                    const double sev = clampSafe(L * f.virulence, 0.0, 1.0);
                    const double hazard = sp.mortalityPerDay * f.virulence * 2.0 * L * (1.5 - z.immunity) * (1.0 + 1.5 * hunger) / 24.0 * hrs;
                    z.health = clampSafe(z.health - 0.01 * sev * hrs - (p == 2 ? 0.02 * sev * hrs : 0.0), 0.0, 1.0);
                    if (p == 2) z.waterDeficitL += 0.3 * sev * hrs;   // diarreia: perda hídrica (acopla com sede)
                    if (p == 2) cl.waterPathogen = clampSafe(cl.waterPathogen + 0.002 * hrs * (latrine ? 0.2 : 1.0), 0.0, 1.0);
                    if (p == 4 && !latrine) cl.soilEggs += 0.01 * hrs;
                    if (p == 6 && !latrine && (isWater(cl.terrain) || cl.terrain == Terrain::Wetland)) cl.waterPathogen = clampSafe(cl.waterPathogen + 1e-4 * hrs, 0.0, 1.0);
                    if (w.rng.chance(clampSafe(hazard, 0.0, 1.0)) || z.health <= 0.0) { killCitizen(w, z, sp.nome); break; }
                    if (resolved) {
                        f.st = InfState::R; f.timerH = 0; f.load = 0.f; f.effector = 0.f; f.drug = 0.f; f.drugEff = 0.f;
                        z.immunity = clampSafe(z.immunity + 0.05, 0.0, 1.0);
                    }
                    break;
                }
                case InfState::R:
                    f.timerH += static_cast<float>(hrs);
                    if (f.timerH >= sp.immunityDays * 24.0) { f.st = InfState::S; f.timerH = 0; }
                    break;
            }
            if (!z.alive) break;
        }
    }
}

} // namespace girassol
