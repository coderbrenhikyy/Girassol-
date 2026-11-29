// Projeto Girassol v3.1.0 — citizens.cpp
// Cidadãos homeostáticos: balanço energético (Mifflin–St Jeor), balanço hídrico com sudorese,
// estresse térmico (WBGT, com microclima interno de casas/ocas), fadiga, imunidade, curiosidade (busca de
// novidade) e seleção de ação por utilidade. Lote 2: sintomas e feridas limitam mobilidade e apetite, caça em
// etapas, obra por etapas, receitas de armas/remédios, vínculos afetivos com bem-estar, alertas acessíveis e
// pedidos de socorro (voz/LIBRAS/toque). Ver DOCS §6–7 e DOCS_LOTE_2_TEOREMAS.
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"
#include "girassol/llm_bridge.hpp"
#include "girassol/voice_ptbr.hpp"

namespace girassol {
using namespace phys;

const char* techName(int bit) noexcept {
    static const char* k[] = {"fogo", "ferramentas de pedra", "cordoaria de cipó", "lança", "arco e flecha", "zarabatana",
        "ervas medicinais", "casca amarga antimalárica", "soro caseiro", "cerâmica", "construção de oca", "casa de taipa",
        "pesca com rede e anzol", "LIBRAS (língua de sinais)", "latrina", "armadilha",
        "cataplasma de folhas", "vermífugo de erva-de-santa-maria", "meliponicultura (abelhas sem ferrão)", "curtume de couro", "ferramentas de osso"};
    return (bit >= 0 && bit < kTechCount) ? k[bit] : "?";
}
const char* actionName(Action a) noexcept {
    static const char* k[] = {"dormir", "beber", "coletar", "caçar", "pescar", "coletar material", "construir", "fabricar arma",
        "fabricar remédio", "tratar", "conversar", "namorar", "explorar", "abrigar", "descansar"};
    const auto i = static_cast<int>(a); return (i >= 0 && i < static_cast<int>(Action::Count)) ? k[i] : "?";
}

namespace {
const char* kFemale[] = {"Jaci", "Iara", "Moema", "Potira", "Aracy", "Maiara", "Jurema", "Tainá", "Yara", "Luana", "Ana", "Beatriz", "Cecília", "Inaê", "Juçara", "Raíssa"};
const char* kMale[] = {"Raoni", "Iberê", "Kauã", "Peri", "Guaraci", "Caio", "Pedro", "Tiago", "Ubiratã", "Anhangá", "Cauê", "Rudá", "Ravi", "Joaquim", "Tabajara", "Apoena"};

constexpr double kAccessArea = 2.0e5;   // m² efetivamente acessados por hora de coleta (patch local)

bool walkable(const World& w, int x, int y) {
    if (!w.inBounds(x, y)) return false;
    const auto t = w.cell(x, y).terrain;
    return t != Terrain::Ocean && t != Terrain::Lake && t != Terrain::Volcano;
}

void markVisited(World& w, Citizen& z) {
    const auto i = static_cast<std::size_t>(w.idx(z.x, z.y));
    if (z.visited.size() * 8 < w.cells_.size()) z.visited.assign((w.cells_.size() + 7) / 8, 0);
    const bool seen = (z.visited[i / 8] >> (i % 8)) & 1u;
    if (!seen) { z.visited[i / 8] |= static_cast<std::uint8_t>(1u << (i % 8)); z.curiosity = clampSafe(z.curiosity - 0.12, 0.0, 1.0); }
}

/// Gate de mobilidade: cada passo consome 1 crédito; o crédito cresce `mobility` por hora (sintomas/feridas < 1).
bool spendMove(Citizen& z) {
    if (z.moveCredit + 1e-9 < 1.0) return false;
    z.moveCredit -= 1.0; z.canMove = false;
    return true;
}

void stepToward(World& w, Citizen& z, int tx, int ty) {
    const int dx = (tx > z.x) - (tx < z.x), dy = (ty > z.y) - (ty < z.y);
    if (!(dx || dy)) return;
    const int cand[3][2] = {{dx, dy}, {dx, 0}, {0, dy}};
    for (const auto& c : cand) {
        if (!(c[0] || c[1])) continue;
        if (walkable(w, z.x + c[0], z.y + c[1])) { if (!spendMove(z)) return; z.x += c[0]; z.y += c[1]; markVisited(w, z); return; }
    }
    // contorno de obstáculo: tenta as direções perpendiculares (evita ficar preso atrás de lago/oceano)
    const int alt[4][2] = {{-dy, dx}, {dy, -dx}, {-dx, dy}, {dx, -dy}};
    for (const auto& c : alt) {
        if (!(c[0] || c[1])) continue;
        if (walkable(w, z.x + c[0], z.y + c[1])) { if (!spendMove(z)) return; z.x += c[0]; z.y += c[1]; markVisited(w, z); return; }
    }
}

bool freshWaterAt(const World& w, int x, int y) {
    if (!w.inBounds(x, y)) return false;
    const Cell& c = w.cell(x, y);
    return c.terrain == Terrain::River || c.terrain == Terrain::Lake || c.terrain == Terrain::Wetland || c.surfaceWaterMm > 10.0 || c.precipMmH > 1.0;
}

/// Água doce na própria célula ou em uma vizinha (margem de rio/lago: ninguém precisa entrar no lago para beber).
bool drinkableNear(const World& w, int x, int y) {
    for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) if (freshWaterAt(w, x + dx, y + dy)) return true;
    return false;
}

/// BFS sobre células caminháveis até a margem de água doce mais próxima (raio Chebyshev ≤ maxR).
/// Retorna o primeiro passo do caminho mínimo; complexidade O((2R+1)^2) por chamada.
bool bfsStepToWater(const World& w, const Citizen& z, int maxR, int& sx, int& sy) {
    const int side = 2 * maxR + 1;
    std::vector<int> parent(static_cast<std::size_t>(side * side), -1);
    std::vector<int> q; q.reserve(static_cast<std::size_t>(side * side));
    auto li = [&](int x, int y) { return (y - z.y + maxR) * side + (x - z.x + maxR); };
    const int start = li(z.x, z.y);
    parent[static_cast<std::size_t>(start)] = start; q.push_back(start);
    for (std::size_t h = 0; h < q.size(); ++h) {
        const int cur = q[h];
        const int cx = cur % side - maxR + z.x, cy = cur / side - maxR + z.y;
        if (cur != start && drinkableNear(w, cx, cy)) {
            int n = cur;
            while (parent[static_cast<std::size_t>(n)] != start) n = parent[static_cast<std::size_t>(n)];
            sx = n % side - maxR + z.x; sy = n / side - maxR + z.y; return true;
        }
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            if (!(dx || dy)) continue;
            const int nx = cx + dx, ny = cy + dy;
            if (std::abs(nx - z.x) > maxR || std::abs(ny - z.y) > maxR || !walkable(w, nx, ny)) continue;
            const int k = li(nx, ny);
            if (parent[static_cast<std::size_t>(k)] >= 0) continue;
            parent[static_cast<std::size_t>(k)] = cur; q.push_back(k);
        }
    }
    return false;
}

bool findNearest(const World& w, const Citizen& z, int radius, int& ox, int& oy, bool (*pred)(const World&, int, int)) {
    for (int r = 0; r <= radius; ++r)
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                if (pred(w, z.x + dx, z.y + dy)) { ox = z.x + dx; oy = z.y + dy; return true; }
            }
    return false;
}

bool fishWaterAt(const World& w, int x, int y) {
    if (!w.inBounds(x, y)) return false;
    const Cell& c = w.cell(x, y);
    return isWater(c.terrain) && c.fauna[static_cast<std::size_t>(Taxon::Peixe)] > 0.05;
}

double hungerDrive(const Citizen& z) { return clampSafe(1.0 - 0.6 * z.gutKcal / 2500.0 - 0.4 * z.reserveKcal / 90000.0, 0.0, 1.0); }

const WeatherEvent* eventById(const World& w, std::int64_t id) {
    if (id < 0) return nullptr;
    for (const auto& e : w.events) if (static_cast<std::int64_t>(e.id) == id) return &e;
    return nullptr;
}

Citizen* neighborFor(World& w, Citizen& z, bool needAwake) {
    Citizen* best = nullptr; double bestAff = -2.0;
    for (auto& o : w.citizens) {
        if (!o.alive || o.id == z.id) continue;
        if (std::abs(o.x - z.x) > 1 || std::abs(o.y - z.y) > 1) continue;
        if (needAwake && o.lastAction == Action::Dormir) continue;
        double a = 0.0; for (const auto& f : z.affinities) if (f.other == o.id) a = f.value;
        a += 0.05 * w.rng.uniform();
        if (a > bestAff) { bestAff = a; best = &o; }
    }
    return best;
}


int worstInfection(const Citizen& o, double* sev) {
    int best = -1; double bs = 0.0;
    for (int p = 0; p < kPathogens; ++p) {
        const auto& f = o.inf[static_cast<std::size_t>(p)];
        if (f.st != InfState::I) continue;
        const double s = static_cast<double>(f.load) * f.virulence + 1e-3;
        if (s > bs) { bs = s; best = p; }
    }
    if (sev) *sev = bs;
    return best;
}

/// Paciente adjacente (raio 1) mais grave: infecção ativa ou ferida aberta. Prioriza quem pediu socorro.
Citizen* patientNear(World& w, const Citizen& z, int* pathogen) {
    Citizen* best = nullptr; double bs = 0.0; int bp = -1;
    for (auto& o : w.citizens) {
        if (!o.alive || std::abs(o.x - z.x) > 1 || std::abs(o.y - z.y) > 1) continue;
        double sev = 0.0; const int p = worstInfection(o, &sev);
        double score = sev; int pp = p;
        if (o.wound > 0.15 && o.wound * 1.2 > score) { score = o.wound * 1.2; pp = -1; }
        if (static_cast<std::int64_t>(o.id) == z.helpTarget) score += 1.0;
        if ((p >= 0 || o.wound > 0.15) && score > bs) { bs = score; best = &o; bp = pp; }
    }
    if (pathogen) *pathogen = bp;
    return best;
}

void tryDiscover(World& w, Citizen& z) {
    const double p = 0.03 * z.curiosity * (0.4 + z.intelligence);
    if (!w.rng.chance(p)) return;
    const Cell& c = w.cell(z.x, z.y);
    bool fireNear = false;
    for (int dy = -3; dy <= 3 && !fireNear; ++dy) for (int dx = -3; dx <= 3; ++dx) if (w.inBounds(z.x + dx, z.y + dy) && w.cell(z.x + dx, z.y + dy).fire > 0) { fireNear = true; break; }
    int malaria = 0, cholera = 0, worms = 0, wounded = 0;
    for (const auto& o : w.citizens) if (o.alive) {
        malaria += o.inf[3].st == InfState::I; cholera += o.inf[2].st == InfState::I;
        worms += (o.inf[4].st == InfState::I) + (o.inf[6].st == InfState::I); wounded += o.wound > 0.1;
    }
    const std::uint32_t k = z.knowledge;
    auto has = [&](std::uint32_t t) { return (k & t) != 0; };
    std::vector<std::pair<std::uint32_t, double>> opts;
    if (!has(TechFogo)) opts.push_back({TechFogo, fireNear ? 3.0 : 0.6});
    if (!has(TechPedra)) opts.push_back({TechPedra, (c.terrain == Terrain::Hill || c.terrain == Terrain::Mountain || c.terrain == Terrain::River) ? 2.0 : 0.6});
    if (!has(TechCordoaria)) opts.push_back({TechCordoaria, c.biomass > 5 ? 1.5 : 0.3});
    if (!has(TechLanca) && has(TechPedra)) opts.push_back({TechLanca, 1.5});
    if (!has(TechArco) && has(TechCordoaria) && has(TechLanca)) opts.push_back({TechArco, 1.0});
    if (!has(TechZarabatana) && has(TechCordoaria)) opts.push_back({TechZarabatana, 0.6});
    if (!has(TechArmadilha) && has(TechCordoaria)) opts.push_back({TechArmadilha, 0.8});
    if (!has(TechErvas) && c.herbs > 0.05) opts.push_back({TechErvas, 1.2});
    if (!has(TechCascaAmarga) && has(TechErvas)) opts.push_back({TechCascaAmarga, malaria > 0 ? 2.5 : 0.3});
    if (!has(TechCeramica) && has(TechFogo)) opts.push_back({TechCeramica, (c.terrain == Terrain::River || c.terrain == Terrain::Wetland) ? 1.5 : 0.5});
    if (!has(TechSoro) && has(TechErvas) && has(TechCeramica)) opts.push_back({TechSoro, cholera > 0 ? 3.0 : 0.3});
    if (!has(TechOca) && has(TechCordoaria)) opts.push_back({TechOca, 2.0});
    if (!has(TechTaipa) && has(TechOca) && has(TechPedra) && has(TechCeramica)) opts.push_back({TechTaipa, 1.0});
    if (!has(TechPesca) && has(TechCordoaria)) opts.push_back({TechPesca, 1.0});
    if (!has(TechLatrina) && has(TechPedra) && has(TechOca)) opts.push_back({TechLatrina, 0.5});
    // Lote 2
    if (!has(TechCataplasma) && has(TechErvas)) opts.push_back({TechCataplasma, wounded > 0 ? 2.0 : 0.4});
    if (!has(TechVermifugo) && has(TechErvas)) opts.push_back({TechVermifugo, worms > 0 ? 2.0 : 0.3});
    if (!has(TechMeliponicultura) && c.fauna[static_cast<std::size_t>(Taxon::Himenoptero)] > 0.3) opts.push_back({TechMeliponicultura, 0.8});
    if (!has(TechCurtume) && has(TechFogo) && z.hideKg > 0.0) opts.push_back({TechCurtume, 1.5});
    if (!has(TechOsso) && has(TechPedra) && z.boneKg > 0.0) opts.push_back({TechOsso, 1.5});
    if (opts.empty()) return;
    double tot = 0; for (const auto& o : opts) tot += o.second;
    double u = w.rng.uniform() * tot;
    for (const auto& o : opts) {
        u -= o.second;
        if (u <= 0) {
            z.knowledge |= o.first;
            int bit = 0; while ((1u << bit) != o.first) ++bit;
            z.curiosity = clampSafe(z.curiosity - 0.3, 0.0, 1.0);
            w.log(LogKind::Descoberta, z.id, z.name + " descobriu " + techName(bit));
            return;
        }
    }
}

void doFish(World& w, Citizen& z, int fx, int fy) {
    Cell& c = w.cell(fx, fy);
    const double tool = (z.knowledge & TechPesca) ? 0.8 : 0.0;
    const double x = c.fauna[static_cast<std::size_t>(Taxon::Peixe)];
    const bool ok = w.rng.chance(1.0 - girassol::dm::exp(-(0.2 + z.skillHunt + tool) * x));
    double kcal = 0;
    if (ok) {
        const int nfish = 1 + static_cast<int>(3 * tool * w.rng.uniform());
        kcal = nfish * 0.3 * 1000.0;
        const double cellKm2 = w.cfg.cellSizeM * w.cfg.cellSizeM / 1e6;
        c.fauna[static_cast<std::size_t>(Taxon::Peixe)] = std::max(0.0, x - nfish / (5000.0 * cellKm2));
        if (c.fauna[static_cast<std::size_t>(Taxon::Crustaceo)] > 0.1 && w.rng.chance(0.3)) { kcal += 150; c.fauna[static_cast<std::size_t>(Taxon::Crustaceo)] -= 1.0 / (1e4 * cellKm2); }
        const double eat = std::min(2500.0 - z.gutKcal, kcal);
        z.gutKcal += eat; z.foodKcal += kcal - eat;
        w.log(LogKind::Caca, z.id, z.name + " pescou " + std::to_string(nfish) + " peixe(s)");
    }
    z.skillHunt = clampSafe(z.skillHunt + 0.005, 0.0, 1.0);
    w.huntsToday.push_back({w.tick(), z.id, Taxon::Peixe, ok, kcal, z.weapon});
}

bool weaponCraftable(const Citizen& z, const Cell& c) {
    for (const auto& r : recipeTable()) if (r.kind != RecipeKind::Remedio && canCraft(z, r, c)) {
        if (r.kind == RecipeKind::Ferramenta && z.boneKnife > 0.0) continue;
        return true;
    }
    return false;
}

void doCraftWeapon(World& w, Citizen& z) {
    const Cell& c = w.cell(z.x, z.y);
    // faca de osso primeiro (melhora rendimento de carne e acelera o processamento)
    for (const auto& r : recipeTable())
        if (r.kind == RecipeKind::Ferramenta && z.boneKnife <= 0.0 && canCraft(z, r, c)) { craft(w, z, r); return; }
    for (const auto& r : recipeTable())
        if (r.kind == RecipeKind::Arma && canCraft(z, r, c)) { craft(w, z, r); return; }
}

/// Necessidade local (raio 3): peso por patógeno ativo e por ferida aberta.
void localNeeds(const World& w, const Citizen& z, std::array<double, kPathogens>& need, double& woundNeed) {
    need.fill(0.0); woundNeed = 0.0;
    for (const auto& o : w.citizens) {
        if (!o.alive || std::max(std::abs(o.x - z.x), std::abs(o.y - z.y)) > 3) continue;
        for (int p = 0; p < kPathogens; ++p) if (o.inf[static_cast<std::size_t>(p)].st == InfState::I) need[static_cast<std::size_t>(p)] += 1.0;
        woundNeed += o.wound;
    }
}

void doCraftRemedy(World& w, Citizen& z) {
    const Cell& c = w.cell(z.x, z.y);
    std::array<double, kPathogens> need{}; double woundNeed = 0.0;
    localNeeds(w, z, need, woundNeed);
    const Recipe* best = nullptr; double bs = 0.0;
    for (const auto& r : recipeTable()) {
        if (r.kind != RecipeKind::Remedio || !canCraft(z, r, c)) continue;
        const auto rt = static_cast<RemedyType>(r.output);
        double sc = 0.05 + woundNeed * remedyTargetEfficacy(rt, Target::Ferimento);
        for (int p = 0; p < kPathogens; ++p) sc += need[static_cast<std::size_t>(p)] * remedyEfficacy(rt, p);
        sc /= 1.0 + 0.5 * z.remedies[static_cast<std::size_t>(r.output)];      // diversifica o estoque
        if (sc > bs) { bs = sc; best = &r; }
    }
    if (best) craft(w, z, *best);
}

bool remedyCraftable(const Citizen& z, const Cell& c) {
    for (const auto& r : recipeTable()) if (r.kind == RecipeKind::Remedio && canCraft(z, r, c)) return true;
    return false;
}

void doTreat(World& w, Citizen& z) {
    int p = -1;
    Citizen* who = patientNear(w, z, &p);
    if (!who) {
        if (Citizen* t = citizenById(w, z.helpTarget); t && t->alive) stepToward(w, z, t->x, t->y);
        return;
    }
    int use = -1; double be = 0.0;
    for (int r = 0; r < kRemedyTypes; ++r) {
        if (z.remedies[static_cast<std::size_t>(r)] <= 0) continue;
        const double e = p >= 0 ? remedyEfficacy(static_cast<RemedyType>(r), p) : remedyTargetEfficacy(static_cast<RemedyType>(r), Target::Ferimento);
        if (e > be) { be = e; use = r; }
    }
    if (use < 0 || be < 0.05) return;
    const double eff = administerRemedy(w, z, *who, static_cast<RemedyType>(use), p);
    Affinity& g = bond(*who, z.id);
    g.value = clampSafe(g.value + 0.1, -1.0, 1.0); g.trust = clampSafe(g.trust + 0.05 * (1.0 - g.trust), 0.0, 1.0);
    if (who->id != z.id) { Affinity& h = bond(z, who->id); h.value = clampSafe(h.value + 0.03, -1.0, 1.0); }
    w.log(LogKind::Doenca, z.id, z.name + " tratou " + (who->id == z.id ? std::string("a si mesmo") : who->name) + " com " + remedyName(static_cast<RemedyType>(use))
                                 + (p >= 0 ? std::string(" (") + pathogenTable()[static_cast<std::size_t>(p)].nome + ")" : std::string(" (ferida)"))
                                 + ", eficácia " + std::to_string(static_cast<int>(100 * eff)) + "%");
}

void doBuild(World& w, Citizen& z) {
    Structure* s = structureById(w, z.homeId);
    if (!s || s->destroyed) { startStructure(w, z); return; }
    if (s->x != z.x || s->y != z.y) { stepToward(w, z, s->x, s->y); return; }
    workOnStructure(w, z, *s);
}

double wbgtAt(double T, const Cell& c) {
    const double tc = T - kT0;
    const double e = c.q * c.p / (kEps + (1 - kEps) * c.q) / 100.0;   // hPa
    return 0.567 * tc + 0.393 * e + 3.94;                              // BoM (Austrália), aproximação de sombra
}

bool canStartBuild(const Citizen& z) {
    return ((z.knowledge & TechTaipa) && z.stone >= 10 && z.wood >= 10) || ((z.knowledge & TechOca) && z.wood >= 10 && z.fiber >= 5);
}

} // namespace

bool moveCitizenToward(World& w, Citizen& z, int tx, int ty) {
    const int ox = z.x, oy = z.y;
    stepToward(w, z, tx, ty);
    return z.x != ox || z.y != oy;
}

void harmCitizen(World& w, Citizen& z, double dmg, const char* cause, bool trauma) {
    if (!z.alive || dmg <= 0) return;
    z.health = clampSafe(z.health - dmg, 0.0, 1.0);
    if (trauma) {
        z.wound = clampSafe(z.wound + 1.5 * dmg, 0.0, 1.0);
        const double dirt = 0.05 + 0.1 * clampSafe(w.cell(z.x, z.y).soilMoisture / 0.4, 0.0, 1.0);
        z.woundLoad = clampSafe(std::max(z.woundLoad, dirt), 0.0, 1.0);
    }
    if (z.health <= 0.0) killCitizen(w, z, cause ? cause : "ferimentos");
}

void killCitizen(World& w, Citizen& z, const std::string& cause) {
    if (!z.alive) return;
    z.alive = false; z.causeOfDeath = cause; z.health = 0.0;
    w.deathsToday++;
    for (auto& o : w.citizens) {
        if (!o.alive) continue;
        if (o.partnerId == static_cast<std::int64_t>(z.id)) { o.partnerId = -1; o.grief = 1.0; }
        else if (o.motherId == static_cast<std::int64_t>(z.id) || z.motherId == static_cast<std::int64_t>(o.id)) o.grief = std::max(o.grief, 0.6);
    }
    w.log(LogKind::Morte, z.id, z.name + " morreu (" + cause + ") aos " + std::to_string(static_cast<int>(z.ageYears)) + " anos");
}

Citizen makeCitizen(World& w, int x, int y, double age, const Citizen* mother, const Citizen* father, int forceSex) {
    Citizen z;
    z.id = w.nextCitizenId++;
    const bool drawn = w.rng.chance(0.5);   // sorteio sempre consumido: mantém a sequência do RNG estável
    z.female = forceSex < 0 ? drawn : forceSex == 1;
    z.name = z.female ? kFemale[w.rng.below(16)] : kMale[w.rng.below(16)];
    z.ageYears = age; z.x = x; z.y = y;
    auto trait = [&](double a, double b) {
        if (a >= 0 && b >= 0) return clampSafe(0.5 * (a + b) + 0.1 * w.rng.normal(), 0.05, 1.0);
        return clampSafe(0.5 + 0.18 * w.rng.normal(), 0.05, 1.0);
    };
    z.intelligence = trait(mother ? mother->intelligence : -1, father ? father->intelligence : -1);
    z.sociability = trait(mother ? mother->sociability : -1, father ? father->sociability : -1);
    z.curiosity = clampSafe(0.5 + 0.2 * w.rng.normal(), 0.1, 1.0);
    z.mute = w.rng.chance(0.03);
    z.deaf = w.rng.chance(0.04);
    const double uo = w.rng.uniform();
    z.orientation = static_cast<std::uint8_t>(uo < 0.90 ? 0 : (uo < 0.95 ? 1 : 2));
    z.voice = voice::profileFor(z.female, age, z.id);
    if (mother && father) {   // herança vocal parcial (fator de forma do trato vocal)
        z.voice.formantScale = clampSafe(0.5 * (z.voice.formantScale + 0.5 * (mother->voice.formantScale + father->voice.formantScale)), 0.9, 1.35);
    }
    z.visited.assign((w.cells_.size() + 7) / 8, 0);
    if (age < 1.0) { z.gutKcal = 400; z.reserveKcal = 8000; }
    if (mother) { z.homeId = mother->homeId; z.motherId = static_cast<std::int64_t>(mother->id); }
    return z;
}

void stepCitizens(World& w, double dt) {
    const double hrs = dt / 3600.0;
    const double hour = w.hourOfDay();
    const bool night = hour >= 22 || hour < 6;
    const bool daylight = hour >= 6 && hour < 18;
    std::vector<Citizen> births;
    // efeitos perceptivos de eventos (curiosidade)
    for (const auto& e : w.events) {
        if (e.type == WeatherEventType::ArcoIris || e.type == WeatherEventType::TempestadeGeomagnetica || e.type == WeatherEventType::Meteoro)
            for (auto& z : w.citizens) if (z.alive && girassol::dm::hypot(e.x - z.x, e.y - z.y) <= e.radiusCells + 3) z.curiosity = clampSafe(z.curiosity + 0.08, 0.0, 1.0);
    }
    // ── Alertas acessíveis (percepção direta + voz/LIBRAS/toque)
    propagateAlerts(w);
    // ── Pedidos de socorro: doentes graves/feridos chamam curandeiros ao alcance do seu canal
    for (auto& h : w.citizens) h.helpTarget = -1;
    for (const auto& caller : w.citizens) {
        if (!caller.alive || (caller.sickness < 0.35 && caller.wound < 0.3)) continue;
        for (auto& h : w.citizens) {
            if (!h.alive || h.id == caller.id || h.ageYears < 12 || h.helpTarget >= 0) continue;
            int rem = 0; for (int r : h.remedies) rem += r;
            if (rem <= 0) continue;
            const int d = std::max(std::abs(h.x - caller.x), std::abs(h.y - caller.y));
            if (helpReaches(caller, h, d, daylight)) h.helpTarget = static_cast<std::int64_t>(caller.id);
        }
    }
    for (std::size_t idx = 0; idx < w.citizens.size(); ++idx) {
        Citizen& z = w.citizens[idx];
        if (!z.alive) continue;
        Cell& c = w.cell(z.x, z.y);
        bool sheltered = false;
        const double Tfelt = perceivedTemperature(w, z, &sheltered);
        // ── Sintomas e mobilidade (acoplamento doença → fome/sede/curiosidade/movimento)
        const Symptoms sym = symptomsOf(z);
        z.sickness = sym.severity;
        z.mobility = sym.mobility;
        z.moveCredit = std::min(1.0, z.moveCredit + z.mobility * hrs);
        z.canMove = z.moveCredit >= 1.0;
        // ── Fisiologia: Mifflin–St Jeor (kcal/dia)
        const double mass = z.ageYears < 16 ? 10.0 + 3.0 * z.ageYears : (z.female ? 58.0 : 68.0);
        const double height = z.ageYears < 16 ? 75.0 + 6.0 * z.ageYears : (z.female ? 160.0 : 172.0);
        const double bmr = std::max(300.0, 10.0 * mass + 6.25 * height - 5.0 * std::max(1.0, z.ageYears) + (z.female ? -161.0 : 5.0));
        double af = 1.2;
        switch (z.lastAction) {
            case Action::Dormir: af = 0.95; break; case Action::Cacar: af = 5.0; break; case Action::Construir: af = 4.0; break;
            case Action::Explorar: case Action::Coletar: case Action::ColetarMaterial: case Action::Pescar: af = 3.0; break;
            case Action::FabricarArma: case Action::FabricarRemedio: af = 1.8; break; default: af = 1.3; break;
        }
        const double tc = Tfelt - kT0;
        double thermo = 0.0;
        if (tc < 18.0) {
            thermo = 0.02 * (18.0 - tc) * ((z.knowledge & TechFogo) ? 0.5 : 1.0);
            if ((z.knowledge & TechCurtume) && z.hideKg >= 2.0) thermo *= 0.6;          // roupa de couro
        }
        // febre: +10–13% de gasto metabólico por °C (Du Bois); 1 °C por unidade de "fever"
        const double spend = bmr * (af + thermo) * (1.0 + 0.12 * sym.fever) / 24.0 * hrs + (z.pregnancyH >= 0 ? 300.0 / 24.0 * hrs : 0.0);
        const double digest = std::min(z.gutKcal, 250.0 * hrs);
        z.gutKcal -= digest; z.reserveKcal += digest - spend;
        z.reserveKcal = std::min(z.reserveKcal, 90000.0);
        // ── Água: perdas basais + sudorese (Sawka et al. 2007) + febre
        double sweat = 0.0;
        if (tc > 26.0) sweat = 0.08 * (tc - 26.0) / 10.0 * af;
        z.waterDeficitL += (0.06 + sweat + 0.03 * sym.fever) * hrs;
        // ── Estresse térmico (WBGT) e hipotermia, com microclima interno
        const double wb = wbgtAt(Tfelt, c);
        if (wb > 30.0 && af > 2.0) z.bodyTempStress += 0.05 * (wb - 30.0) * hrs;
        else if (tc < 8.0 && !(z.knowledge & TechFogo)) z.bodyTempStress += 0.02 * (8.0 - tc) * hrs;
        else z.bodyTempStress -= 0.1 * hrs;
        z.bodyTempStress = clampSafe(z.bodyTempStress, 0.0, 1.0);
        if (z.bodyTempStress > 0.7) harmCitizen(w, z, 0.02 * hrs, wb > 30 ? "insolação (onda de calor)" : "hipotermia");
        // ── Fadiga, imunidade, saúde, curiosidade
        z.fatigue = clampSafe(z.fatigue + (z.lastAction == Action::Dormir ? -0.12 : 0.035 * af / 2.0) * hrs + 0.03 * sym.severity * hrs, 0.0, 1.0);
        const double nutrition = clampSafe(z.reserveKcal / 60000.0, 0.0, 1.0);
        const double immTarget = clampSafe(0.35 + 0.35 * nutrition + 0.2 * (1.0 - z.fatigue) + (z.ageYears > 5 && z.ageYears < 60 ? 0.1 : 0.0)
                                           + 0.1 * (z.mood - 0.5), 0.0, 1.0);
        z.immunity += (immTarget - z.immunity) * (1.0 - girassol::dm::exp(-hrs / 72.0));
        bool sick = false; for (const auto& f : z.inf) sick |= f.st == InfState::I;
        if (!sick && z.wound < 0.2 && nutrition > 0.3 && z.waterDeficitL < 2.0) z.health = clampSafe(z.health + 0.008 * hrs, 0.0, 1.0);
        if (z.waterDeficitL > 4.5) z.health = clampSafe(z.health - 0.01 * hrs * (z.waterDeficitL - 4.5), 0.0, 1.0);
        if (z.reserveKcal < 5000) z.health = clampSafe(z.health - 0.004 * hrs, 0.0, 1.0);
        z.curiosity = clampSafe(z.curiosity + 0.008 * (1.0 - z.curiosity) * (1.0 - sym.severity) * hrs, 0.0, 1.0);
        z.ageYears += hrs / 8766.0;
        stepWounds(w, z, hrs);
        if (!z.alive) continue;
        stepRelationships(w, z, hrs);
        // ── Mortalidade intrínseca: Gompertz μ(a) = A e^{B a} (A = 2e-4/ano, B = 0.085/ano)
        const double mu = 2e-4 * girassol::dm::exp(0.085 * z.ageYears) / 8766.0 * hrs;
        if (z.reserveKcal <= 0) { killCitizen(w, z, "inanição (fome)"); continue; }
        if (z.waterDeficitL >= 7.0) { killCitizen(w, z, "desidratação (sede)"); continue; }
        if (z.health <= 0) { killCitizen(w, z, "doença e fraqueza"); continue; }
        if (w.rng.chance(mu)) { killCitizen(w, z, "velhice"); continue; }
        // comer do estoque e conservação de alimento (defumação com fogo)
        if (z.gutKcal < 800 * (1.0 - sym.anorexia) && z.foodKcal > 0) { const double e = std::min(z.foodKcal, 900.0); z.foodKcal -= e; z.gutKcal += e; }
        z.foodKcal *= girassol::dm::exp(-((z.knowledge & TechFogo) ? 0.003 : 0.02) * hrs);
        if (z.waterDeficitL > 0.8 && z.waterL > 0) { const double d = std::min(z.waterL, z.waterDeficitL); z.waterL -= d; z.waterDeficitL -= d; }
        // ── Gravidez e parto
        if (z.pregnancyH >= 0) {
            z.pregnancyH += hrs;
            if (z.pregnancyH >= 6570.0) {
                z.pregnancyH = -1.0;
                const Citizen* father = nullptr;
                for (const auto& o : w.citizens) if (static_cast<std::int64_t>(o.id) == z.partnerId) father = &o;
                births.push_back(makeCitizen(w, z.x, z.y, 0.0, &z, father));
                w.birthsToday++;
                w.log(LogKind::Nascimento, z.id, z.name + " deu à luz " + births.back().name);
                if (w.rng.chance(0.005 + 0.05 * (1.0 - z.health))) { killCitizen(w, z, "complicações no parto"); continue; }
            }
        }
        // ── Crianças acompanham a mãe/casa
        if (z.ageYears < 8.0) {
            // cuidador: mãe viva > adulto da mesma casa > adulto mais próximo
            Citizen* carer = nullptr; int bestD = 1 << 30;
            for (auto& o : w.citizens) {
                if (!o.alive || o.id == z.id || o.ageYears < 15) continue;
                const int d = std::max(std::abs(o.x - z.x), std::abs(o.y - z.y));
                const int rank = (static_cast<std::int64_t>(o.id) == z.motherId) ? 0 : (o.homeId == z.homeId && o.homeId >= 0 ? 1 : 2);
                const int key = rank * 100000 + d;
                if (key < bestD) { bestD = key; carer = &o; }
            }
            if (carer) {
                Citizen& o = *carer;
                if (o.x != z.x || o.y != z.y) stepToward(w, z, o.x, o.y);
                if (z.ageYears < 2.0 && static_cast<std::int64_t>(o.id) == z.motherId) {
                    // lactação: ~500 kcal/dia de leite cobre energia e água do lactente (WHO 2009)
                    const double milk = std::min(2500.0 - z.gutKcal, 40.0 * hrs);
                    if (milk > 0) { z.gutKcal += milk; o.reserveKcal -= 1.25 * milk; }
                    z.waterDeficitL = std::max(0.0, z.waterDeficitL - 0.08 * hrs);
                } else {
                    if (z.gutKcal < 600 && o.foodKcal > 300) { o.foodKcal -= 300; z.gutKcal += 300; }
                    else if (z.gutKcal < 300 && o.gutKcal > 900) { o.gutKcal -= 300; z.gutKcal += 300; }
                    if (z.waterDeficitL > 0.5 && o.waterL > 0.5) { o.waterL -= 0.5; z.waterDeficitL = std::max(0.0, z.waterDeficitL - 0.5); }
                }
            }
            if (z.waterDeficitL > 0.5 && drinkableNear(w, z.x, z.y)) z.waterDeficitL = std::max(0.0, z.waterDeficitL - 1.0);
            if (z.gutKcal < 400 && c.fruit > 0.1) { const double got = std::min(300.0, c.fruit * kAccessArea * 0.005); c.fruit = std::max(0.0, c.fruit - got / kAccessArea); z.gutKcal += got; }
            z.lastAction = night ? Action::Dormir : Action::Explorar;
            if (!night) markVisited(w, z);
            continue;
        }
        // ── Seleção de ação por utilidade
        const double H = hungerDrive(z) * (1.0 - sym.anorexia), Th = clampSafe(z.waterDeficitL / 3.0, 0.0, 1.5);
        const WeatherEvent* danger = eventById(w, z.alertEventId);
        Citizen* nb = neighborFor(w, z, true);
        int wx = 0, wy = 0; const bool waterKnown = findNearest(w, z, 10, wx, wy, freshWaterAt);
        int fx = 0, fy = 0; const bool fishKnown = findNearest(w, z, 2, fx, fy, fishWaterAt);
        Structure* home = structureById(w, z.homeId);
        const bool homeless = !home || home->destroyed;
        const bool canBuild = (z.knowledge & (TechOca | TechTaipa)) != 0;
        int sp = -1; Citizen* patient = patientNear(w, z, &sp);
        int remTotal = 0; for (int r : z.remedies) remTotal += r;
        std::array<double, static_cast<std::size_t>(Action::Count)> U{};
        auto u = [&](Action a) -> double& { return U[static_cast<std::size_t>(a)]; };
        if (danger) {
            const bool flee = danger->type == WeatherEventType::Incendio || danger->type == WeatherEventType::Enchente || danger->type == WeatherEventType::Tsunami
                           || danger->type == WeatherEventType::CabecaDagua || danger->type == WeatherEventType::Deslizamento;
            const bool close = girassol::dm::hypot(danger->x - z.x, danger->y - z.y) <= danger->radiusCells + 1.0;
            u(Action::Abrigar) = flee ? (close ? 3.5 : 1.2) : (sheltered ? 0.0 : (close ? 3.0 : 1.2));
        }
        u(Action::Beber) = Th * Th * 3.0 + (Th > 0.3 ? 0.3 : 0.0);
        u(Action::Coletar) = H * (0.4 + std::min(1.0, c.fruit / 2.0));
        const double prey = c.fauna[static_cast<std::size_t>(Taxon::MamiferoHerbivoro)] + c.fauna[static_cast<std::size_t>(Taxon::Roedor)]
                          + c.fauna[static_cast<std::size_t>(Taxon::Primata)] + c.fauna[static_cast<std::size_t>(Taxon::AveFrugivora)];
        u(Action::Cacar) = H * 1.1 * (z.weapon != WeaponType::Nenhuma ? 1.0 : 0.45) * std::min(1.0, prey) * (0.4 + 0.6 * z.mobility);
        if (z.hunt.phase == HuntPhase::Processamento || z.hunt.phase == HuntPhase::Transporte) u(Action::Cacar) = std::max(u(Action::Cacar), 1.6);
        else if (z.hunt.phase != HuntPhase::Nenhuma) u(Action::Cacar) = std::max(u(Action::Cacar), 0.9 * (0.3 + H));
        u(Action::Pescar) = fishKnown ? H * ((z.knowledge & TechPesca) ? 1.1 : 0.5) : 0.0;
        u(Action::Dormir) = night ? (0.8 + z.fatigue) * 1.5 : (z.fatigue > 0.85 ? 1.2 : 0.0);
        // obra por etapas / manutenção
        double mW = 0, mF = 0, mS = 0;
        bool workPossible = false, needMat = false;
        if (canBuild) {
            if (homeless) { workPossible = canStartBuild(z); needMat = !workPossible; }
            else {
                missingMaterials(*home, z, mW, mF, mS);
                const bool pending = home->stage != BuildStage::Ocupada || home->integrity < 0.85;
                workPossible = pending && (mW + mF + mS) <= 1e-9 && (home->stage != BuildStage::Ocupada || home->integrity < 0.98);
                needMat = pending && !workPossible;
            }
        }
        u(Action::Construir) = workPossible ? (homeless ? 0.55 : 0.85) : 0.0;
        const bool wantsWeapon = (z.weapon == WeaponType::Nenhuma || z.weaponDurability < 0.25);
        u(Action::ColetarMaterial) = (needMat ? 0.6 : 0.0) + ((wantsWeapon && !weaponCraftable(z, c)) ? 0.25 : 0.0);
        u(Action::FabricarArma) = ((wantsWeapon || ((z.knowledge & TechOsso) && z.boneKnife <= 0.0)) && weaponCraftable(z, c)) ? 0.7 : 0.0;
        const bool sickNear = patient != nullptr || z.helpTarget >= 0;
        u(Action::FabricarRemedio) = (remedyCraftable(z, c) && (sickNear || remTotal < 2)) ? (sickNear ? 0.9 : 0.4) : 0.0;
        u(Action::Tratar) = (sickNear && remTotal > 0) ? (z.helpTarget >= 0 ? 1.4 : 1.3) : 0.0;
        u(Action::Conversar) = nb ? 0.35 + 0.5 * z.sociability : 0.0;
        if (nb && nb->ageYears >= 16 && z.mood < 0.4) u(Action::Conversar) += 0.2;              // busca de apoio
        if (nb && nb->ageYears >= 16) {
            const Affinity* f = findBond(z, nb->id);
            const bool free = z.partnerId < 0 ? nb->partnerId < 0 : z.partnerId == static_cast<std::int64_t>(nb->id);
            if (f && free && f->status != RomanceStatus::Rompido && f->value > 0.3 && romance_math::attractedTo(z, *nb)) u(Action::Namorar) = 0.75;
        }
        u(Action::Explorar) = z.curiosity * 0.9 * z.mobility;
        u(Action::Descansar) = 0.15 + 0.3 * z.fatigue + 0.8 * sym.severity + 0.5 * z.wound;
        if (night) for (auto a : {Action::Cacar, Action::Coletar, Action::Explorar, Action::ColetarMaterial, Action::Construir, Action::Pescar}) u(a) *= 0.2;
        Action best = Action::Descansar; double bu = -1;
        for (int a = 0; a < static_cast<int>(Action::Count); ++a) {
            const double val = U[static_cast<std::size_t>(a)] + 0.08 * w.rng.uniform();
            if (val > bu) { bu = val; best = static_cast<Action>(a); }
        }
        z.lastAction = best;
        // ── Execução
        switch (best) {
            case Action::Abrigar:
                if (danger && (danger->type == WeatherEventType::Incendio || danger->type == WeatherEventType::Enchente || danger->type == WeatherEventType::Tsunami
                               || danger->type == WeatherEventType::CabecaDagua || danger->type == WeatherEventType::Deslizamento)) {
                    const int tx = z.x + (z.x >= danger->x ? 2 : -2), ty = z.y + (z.y >= danger->y ? 2 : -2);
                    stepToward(w, z, tx, ty);
                } else if (!homeless) stepToward(w, z, home->x, home->y);
                // quem está alertado avisa os vizinhos (fala ou sinais): conversa de alerta
                if (nb && w.rng.chance(0.3)) {
                    auto line = dialogue::converseAbout(w, z, *nb, Topic::Evento);
                    w.conversationsToday.push_back(std::move(line));
                }
                break;
            case Action::Beber:
                if (drinkableNear(w, z.x, z.y)) {
                    z.waterDeficitL = std::max(0.0, z.waterDeficitL - 1.5);
                    if (z.knowledge & TechCeramica) z.waterL = 3.0;
                } else if (int sx = 0, sy = 0; bfsStepToWater(w, z, 14, sx, sy)) { if (spendMove(z)) { z.x = sx; z.y = sy; markVisited(w, z); } }
                else if (waterKnown) stepToward(w, z, wx, wy);
                else { const int d = static_cast<int>(w.rng.below(8)); stepToward(w, z, z.x + (d % 3) - 1, z.y + (d / 3) - 1); }
                break;
            case Action::Coletar: {
                const double got = std::min(1200.0, c.fruit * kAccessArea * 0.01);
                c.fruit = std::max(0.0, c.fruit - got / kAccessArea);
                z.gutKcal = std::min(2500.0, z.gutKcal + got);
                if (z.knowledge & TechErvas) { const double hb = std::min(0.3, c.herbs * 0.5); z.herbsKg += hb; c.herbs -= hb * 0.01; }
                if (got < 100) { const int d = static_cast<int>(w.rng.below(8)); stepToward(w, z, z.x + (d % 3) - 1, z.y + (d / 3) - 1); }
                break;
            }
            case Action::Cacar:
                stepHunt(w, z);
                if (!z.alive) continue;
                // riscos de mata: onça, jararaca; raiva por mordida de morcego
                if (w.rng.chance(0.01 * c.fauna[static_cast<std::size_t>(Taxon::MamiferoCarnivoro)] * (1.0 - weaponTable()[static_cast<std::size_t>(z.weapon)].defense)))
                    harmCitizen(w, z, 0.3 + 0.4 * w.rng.uniform(), "ataque de onça", true);
                if (!z.alive) continue;
                if (w.rng.chance(0.002 * w.zoonoticPrevalence[static_cast<std::size_t>(Taxon::Quiroptero)]) && z.inf[8].st == InfState::S) z.inf[8] = Infection{InfState::E, 0.f, 1.f};
                break;
            case Action::Pescar: doFish(w, z, fx, fy); break;
            case Action::ColetarMaterial: {
                const double wood = std::min(10.0, c.biomass * 2.0);
                z.wood += wood; c.biomass = std::max(0.0, c.biomass - wood / kAccessArea);
                z.fiber += std::min(4.0, c.biomass * 0.5);
                z.stone += (c.terrain == Terrain::Hill || c.terrain == Terrain::Mountain || c.terrain == Terrain::River) ? 6.0 : 2.0;
                if (z.knowledge & TechErvas) z.herbsKg += std::min(0.2, c.herbs);
                break;
            }
            case Action::Construir: doBuild(w, z); break;
            case Action::FabricarArma: doCraftWeapon(w, z); break;
            case Action::FabricarRemedio: doCraftRemedy(w, z); break;
            case Action::Tratar: doTreat(w, z); break;
            case Action::Conversar:
                if (nb) {
                    auto line = dialogue::converse(w, z, *nb);
                    w.log(LogKind::Conversa, z.id, z.name + " -> " + nb->name + ": " + line.text);
                    w.conversationsToday.push_back(std::move(line));
                    if (nb->mood < 0.4) { nb->mood = clampSafe(nb->mood + 0.03, 0.0, 1.0); Affinity& f = bond(*nb, z.id); f.trust = clampSafe(f.trust + 0.01, 0.0, 1.0); }
                }
                break;
            case Action::Namorar: if (nb) courtEncounter(w, z, *nb); break;
            case Action::Explorar: {
                // direção à célula vizinha não visitada mais "interessante" (novidade + recursos)
                int bx = z.x, by = z.y; double bs = -1;
                for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                    if (!(dx || dy) || !walkable(w, z.x + dx, z.y + dy)) continue;
                    const auto i = static_cast<std::size_t>(w.idx(z.x + dx, z.y + dy));
                    const bool seen = z.visited.size() > i / 8 && ((z.visited[i / 8] >> (i % 8)) & 1u);
                    const double sc = (seen ? 0.0 : 1.0) + 0.05 * w.cell(z.x + dx, z.y + dy).biomass / 30.0 + 0.3 * w.rng.uniform();
                    if (sc > bs) { bs = sc; bx = z.x + dx; by = z.y + dy; }
                }
                stepToward(w, z, bx, by);
                tryDiscover(w, z);
                break;
            }
            case Action::Dormir: case Action::Descansar:
                if (!homeless && best == Action::Dormir && (home->x != z.x || home->y != z.y) && std::abs(home->x - z.x) + std::abs(home->y - z.y) < 4) stepToward(w, z, home->x, home->y);
                if (best == Action::Descansar) z.fatigue = clampSafe(z.fatigue - 0.03 * hrs, 0.0, 1.0);
                break;
            case Action::Count: break;
        }
        // fogo de cozinha (consome lenha local, aquece, gera aerossol)
        if ((z.knowledge & TechFogo) && night && z.wood >= 0.5) { z.wood -= 0.5; c.aerosolAod = std::min(5.0, c.aerosolAod + 1e-4); }
    }
    for (auto& b : births) w.citizens.push_back(std::move(b));
}

} // namespace girassol
