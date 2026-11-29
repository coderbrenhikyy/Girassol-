// Projeto Girassol v3.1.0 — world.cpp
// Orquestração do passo acoplado (ordem causal): astro -> clima -> eventos -> ecologia
// -> patógenos -> cidadãos -> rollover diário. Mundo inicia com terreno vazio + mata nativa.
#include "girassol/detmath.hpp"
#include "girassol/llm_bridge.hpp"
#include "girassol/lifesystems.hpp"

#include <algorithm>
#include <sstream>

namespace girassol {
using namespace phys;

const char* terrainName(Terrain t) noexcept {
    static const char* k[] = {"oceano", "lago", "rio", "brejo", "planicie", "colina", "montanha", "vulcao"};
    const auto i = static_cast<int>(t); return (i >= 0 && i < 8) ? k[i] : "?";
}

namespace {
double latticeNoise(std::uint64_t seed, int x, int y) {
    std::uint64_t h = seed ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) * 0x9E3779B97F4A7C15ULL) ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) * 0xC2B2AE3D27D4EB4FULL);
    h ^= h >> 33; h *= 0xFF51AFD7ED558CCDULL; h ^= h >> 33; h *= 0xC4CEB9FE1A85EC53ULL; h ^= h >> 33;
    return static_cast<double>(h >> 11) * 0x1.0p-53;
}
double valueNoise(std::uint64_t seed, double x, double y) {
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const double fx = x - x0, fy = y - y0;
    const double sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const double a = latticeNoise(seed, x0, y0), b = latticeNoise(seed, x0 + 1, y0), c = latticeNoise(seed, x0, y0 + 1), d = latticeNoise(seed, x0 + 1, y0 + 1);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}
double fbm(std::uint64_t seed, double x, double y) {
    double s = 0, amp = 0.5, f = 1.0;
    for (int o = 0; o < 5; ++o) { s += amp * valueNoise(seed + static_cast<std::uint64_t>(o) * 101, x * f, y * f); amp *= 0.5; f *= 2.0; }
    return s;
}

void jsonStr(std::ostringstream& o, const std::string& s) {
    o << '"';
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': o << "\\\""; break; case '\\': o << "\\\\"; break; case '\n': o << "\\n"; break;
            case '\r': o << "\\r"; break; case '\t': o << "\\t"; break;
            default:
                if (ch < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", ch); o << b; }
                else o << static_cast<char>(ch);
        }
    }
    o << '"';
}
std::string num(double v, int prec = 3) {
    if (!std::isfinite(v)) return "0";
    char b[48]; std::snprintf(b, sizeof b, "%.*f", prec, v); return b;
}
} // namespace

World::World(const WorldConfig& c) : cfg(c), scales(c.seed), rng(c.seed) {
    n_ = std::clamp(cfg.gridSide, 16, 512);
    cfg.gridSide = n_;
    climate.co2ppm = cfg.co2ppm;
    cells_.assign(static_cast<std::size_t>(n_) * static_cast<std::size_t>(n_), Cell{});
    generateTerrain();
    seedNativeForestAndFauna();
    // spin-up climático/ecológico (sem humanos): 72 h para equilibrar camada limite
    // (o relógio avança durante o spin-up para haver ciclo diurno real e depois volta a zero)
    for (int i = 0; i < 72; ++i) { stepClimate(*this, 3600.0); stepEcology(*this, 3600.0); ++tick_; }
    tick_ = 0;
    climate.totalPrecip = 0;
    climate.ensoHistory.clear();
    foundSettlement();
}

World::~World() = default;

double World::dayOfYear() const noexcept { return std::fmod(cfg.startDayOfYear + static_cast<double>(tick_) / 24.0, 365.25); }

void World::log(LogKind k, std::uint32_t actor, std::string text) {
    LogEntry e{tick_, k, actor, std::move(text)};
    logToday.push_back(e);
    history.push_back(std::move(e));
    while (history.size() > std::max<std::uint64_t>(64, cfg.historyCapacity)) history.pop_front();
}

void World::generateTerrain() {
    const std::uint64_t s = cfg.seed;
    for (int y = 0; y < n_; ++y)
        for (int x = 0; x < n_; ++x) {
            const double fxn = static_cast<double>(x) / n_, fyn = static_cast<double>(y) / n_;
            // Serra do Mar a oeste, baixada e oceano a leste (geomorfologia fluminense estilizada)
            const double base = 1100.0 * girassol::dm::pow(std::max(0.0, 0.85 - fxn), 1.3) - 120.0 * fxn;
            const double nz = fbm(s, fxn * 6.0, fyn * 6.0) - 0.5;
            double e = base + 380.0 * nz + 60.0 * girassol::dm::sin(fyn * 7.0);
            if (fxn > 0.82) e = std::min(e, -20.0 - 300.0 * (fxn - 0.82));
            Cell& c = cell(x, y);
            c.elevation = static_cast<float>(e);
            if (e < 0) c.terrain = Terrain::Ocean;
            else if (e < 25) c.terrain = Terrain::Plain;
            else if (e < 300) c.terrain = Terrain::Plain;
            else if (e < 700) c.terrain = Terrain::Hill;
            else c.terrain = Terrain::Mountain;
        }
    // acumulação de fluxo D8 -> rios; depressões -> lagos; baixadas úmidas -> brejos
    std::vector<int> order(cells_.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return cells_[static_cast<std::size_t>(a)].elevation > cells_[static_cast<std::size_t>(b)].elevation; });
    std::vector<double> acc(cells_.size(), 1.0);
    for (int i : order) {
        const int x = i % n_, y = i / n_;
        int bx = -1, by = -1; float be = cells_[static_cast<std::size_t>(i)].elevation;
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx)
            if ((dx || dy) && inBounds(x + dx, y + dy) && cell(x + dx, y + dy).elevation < be) { be = cell(x + dx, y + dy).elevation; bx = x + dx; by = y + dy; }
        if (bx >= 0) acc[static_cast<std::size_t>(idx(bx, by))] += acc[static_cast<std::size_t>(i)];
        else if (cells_[static_cast<std::size_t>(i)].terrain != Terrain::Ocean && cells_[static_cast<std::size_t>(i)].elevation < 600) cells_[static_cast<std::size_t>(i)].terrain = Terrain::Lake;
    }
    const double riverT = n_ * 0.9;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        Cell& c = cells_[i];
        if (c.terrain == Terrain::Ocean || c.terrain == Terrain::Lake) continue;
        if (acc[i] > riverT) c.terrain = Terrain::River;
        else if (c.elevation < 15 && acc[i] > riverT * 0.3) c.terrain = Terrain::Wetland;
    }
    // declividade, falha tectônica (diagonal NE–SW) e vulcão opcional (ponto quente)
    const double dxm = cfg.cellSizeM;
    for (int y = 0; y < n_; ++y)
        for (int x = 0; x < n_; ++x) {
            auto E = [&](int xx, int yy) { xx = std::clamp(xx, 0, n_ - 1); yy = std::clamp(yy, 0, n_ - 1); return static_cast<double>(std::max(0.0f, cell(xx, yy).elevation)); };
            const double gx = (E(x + 1, y) - E(x - 1, y)) / (2 * dxm), gy = (E(x, y + 1) - E(x, y - 1)) / (2 * dxm);
            // subgrade: relevo local da serra é mais íngreme que a média da célula (fator 8)
            cell(x, y).slopeDeg = static_cast<float>(girassol::dm::atan(8.0 * girassol::dm::hypot(gx, gy)) * 180.0 / kPi);
            if (std::abs((x - n_ / 3) - (n_ - y) / 2) == 0) cell(x, y).faultStress = static_cast<float>(rng.uniform(0.0, 8.0));
        }
    if (cfg.allowVolcano && rng.chance(0.5)) {
        for (int k = 0; k < 200; ++k) {
            const int x = static_cast<int>(rng.below(static_cast<std::uint32_t>(n_ / 3))), y = static_cast<int>(rng.below(static_cast<std::uint32_t>(n_)));
            if (cell(x, y).terrain == Terrain::Mountain) { cell(x, y).terrain = Terrain::Volcano; cell(x, y).magmaPressure = static_cast<float>(rng.uniform(0.0, 0.5)); break; }
        }
    }
}

void World::seedNativeForestAndFauna() {
    const auto& tbl = taxonTable();
    for (auto& c : cells_) {
        const bool water = isWater(c.terrain);
        c.T = 297.0 - 6.5e-3 * std::max(0.0f, c.elevation);
        c.q = 0.7 * climate_math::saturationSpecificHumidity(c.T, kP0);
        c.soilMoisture = water ? 0.45 : 0.28 + 0.05 * rng.uniform();
        c.surfaceWaterMm = (c.terrain == Terrain::Lake) ? 800.0 : (c.terrain == Terrain::River ? 300.0 : 0.0);
        if (!water) {
            const double bmax = std::max(2.0, 30.0 * (1.0 - std::max(0.0f, c.elevation - 1200.0f) / 1500.0));
            c.biomass = (c.terrain == Terrain::Wetland ? 0.35 : 0.8) * bmax * rng.uniform(0.85, 1.0);   // Mata Atlântica madura
            c.litter = 1.5; c.herbs = 0.15; c.fruit = 5.0; c.nitrogen = 10.0;
            if (c.terrain == Terrain::Volcano) { c.biomass = 0.5; c.litter = 0.1; }
        }
        c.tMean30d = c.T; c.soilMean30d = c.soilMoisture;
        for (int i = 0; i < kTaxa; ++i) {
            const auto& s = tbl[static_cast<std::size_t>(i)];
            double x0 = 0.0;
            if (s.aquatico) x0 = (water || c.terrain == Terrain::Wetland) ? 0.6 : 0.0;
            else x0 = water ? ((s.id == Taxon::Odonato || s.id == Taxon::Diptero) ? 0.3 : 0.0) : 0.6;
            c.fauna[static_cast<std::size_t>(i)] = x0 * rng.uniform(0.8, 1.2);
        }
    }
    for (auto& p : zoonoticPrevalence) p = 0.05;
}

void World::foundSettlement() {
    // Terreno vazio: remove qualquer estrutura humana (fundação inicial / rollover com população zerada).
    for (auto& c : cells_) c.structureId = -1;
    structures.clear();
    citizens.clear();
    const int count = std::max(0, std::min(cfg.foundingCitizens, std::max(0, cfg.maxCitizens)));
    if (count == 0) {
        log(LogKind::Rollover, 0, "Mundo criado sem cidadãos ou estruturas; a população inicial não é semeada automaticamente");
        return;
    }
    int sx = n_ / 2, sy = n_ / 2; double best = -1e9;
    for (int y = 1; y < n_ - 1; ++y)
        for (int x = 1; x < n_ - 1; ++x) {
            const Cell& c = cell(x, y);
            if (isWater(c.terrain) || c.terrain == Terrain::Volcano || c.terrain == Terrain::Mountain) continue;
            bool water = false;
            for (int dy = -2; dy <= 2; ++dy) for (int dx = -2; dx <= 2; ++dx)
                if (inBounds(x + dx, y + dy) && (cell(x + dx, y + dy).terrain == Terrain::River || cell(x + dx, y + dy).terrain == Terrain::Lake)) water = true;
            const double score = (water ? 50.0 : 0.0) + c.biomass - 0.02 * girassol::dm::hypot(x - n_ / 2.0, y - n_ / 2.0) - c.slopeDeg * 0.5;
            if (score > best) { best = score; sx = x; sy = y; }
        }
    for (int k = 0; k < count; ++k) {
        int x = sx + static_cast<int>(rng.below(3)) - 1, y = sy + static_cast<int>(rng.below(3)) - 1;
        if (!inBounds(x, y) || isWater(cell(x, y).terrain)) { x = sx; y = sy; }
        const double age = 16.0 + 24.0 * rng.uniform();
        // k = 0 mulher, k = 1 homem: garante viabilidade reprodutiva mínima da fundação
        Citizen z = makeCitizen(*this, x, y, age, nullptr, nullptr, k == 0 ? 1 : (k == 1 ? 0 : -1));
        citizens.push_back(std::move(z));
    }
    for (auto& a : citizens) for (auto& b : citizens) if (a.id != b.id && a.affinities.size() < 24) a.affinities.push_back({b.id, 0.05 + 0.15 * rng.uniform()});
    log(LogKind::Rollover, 0, "Fundação: " + std::to_string(count) + " cidadãos chegam à mata nativa em (" + std::to_string(sx) + "," + std::to_string(sy) + "), sem nenhuma construção");
}

int World::population() const noexcept {
    int p = 0; for (const auto& z : citizens) p += z.alive ? 1 : 0; return p;
}

void World::step() {
    constexpr double dt = 3600.0;
    stepClimate(*this, dt);
    stepWeatherEvents(*this, dt);
    stepStructures(*this, dt);
    stepEcology(*this, dt);
    stepPathogens(*this, dt);
    stepCitizens(*this, dt);
    ++tick_;
    if (tick_ % 24 == 0) dailyRollover();
}

void World::dailyRollover() {
    DailySummary d;
    d.day = tick_ / 24 - 1;
    d.meanT = climate.meanT; d.meanRh = climate.meanRh; d.totalPrecipMm = climate.totalPrecip / static_cast<double>(cells_.size());
    d.meanWind = climate.meanWind;
    double b = 0; for (const auto& c : cells_) { b += c.biomass; for (int i = 0; i < kTaxa; ++i) d.fauna[static_cast<std::size_t>(i)] += c.fauna[static_cast<std::size_t>(i)]; }
    d.meanBiomass = b / static_cast<double>(cells_.size());
    for (auto& f : d.fauna) f /= static_cast<double>(cells_.size());
    d.population = population(); d.births = birthsToday; d.deaths = deathsToday; d.events = eventsToday;
    for (const auto& s : structures) d.structures += s.destroyed ? 0 : 1;
    for (const auto& z : citizens) if (z.alive) for (int p = 0; p < kPathogens; ++p) d.infected[static_cast<std::size_t>(p)] += z.inf[static_cast<std::size_t>(p)].st == InfState::I;
    if (d.population == 0 && cfg.foundingCitizens > 0) {
        d.refounded = true;
        ++refoundations;
        log(LogKind::Rollover, 0, "Rollover: população zerada; o terreno volta a ser apenas mata nativa");
    }
    stepResistanceDaily(*this);                 // Lote 2: seleção de cepas resistentes pela pressão de tratamento
    summaries.push_back(d);
    if (summaries.size() > 400) summaries.erase(summaries.begin());
    perceptionLastDay = perceptionToday;
    if (onDayEnd) onDayEnd(*this, d);
    conversationsToday.clear(); logToday.clear(); huntsToday.clear();
    huntStagesToday.clear(); craftedToday.clear(); treatmentsToday.fill(0); perceptionToday = PerceptionStats{};
    birthsToday = deathsToday = eventsToday = 0;
    climate.totalPrecip = 0;
    // remove mortos antigos da memória (mantém histórico no SQLite)
    std::erase_if(citizens, [](const Citizen& z) { return !z.alive; });
    if (d.refounded) foundSettlement();
}

std::string World::snapshotJson(int maxCit, int maxLines) const {
    std::ostringstream o;
    const int cx = n_ / 2, cy = n_ / 2;
    const Cell* ref = &cell(cx, cy);
    for (const auto& z : citizens) if (z.alive) { ref = &cell(z.x, z.y); break; }
    o << "{\"versao\":\"" << kVersion << "\",\"tick\":" << tick_ << ",\"dia\":" << day() << ",\"hora\":" << static_cast<int>(hourOfDay())
      << ",\"diaDoAno\":" << num(dayOfYear(), 1) << ",\"grade\":" << n_;
    o << ",\"clima\":{\"tMediaC\":" << num(climate.meanT - kT0, 2) << ",\"umidadeRel\":" << num(climate.meanRh, 3) << ",\"ventoMedio\":" << num(climate.meanWind, 2)
      << ",\"tLocalC\":" << num(ref->T - kT0, 2) << ",\"umidadeLocal\":" << num(climate_math::relativeHumidity(ref->q, ref->T, ref->p), 3)
      << ",\"pontoOrvalhoC\":" << num(climate_math::dewPoint(ref->q, ref->p) - kT0, 2) << ",\"pressaoHpa\":" << num(ref->p / 100.0, 1)
      << ",\"precipLocalMmH\":" << num(ref->precipMmH, 2) << ",\"ventoLocal\":" << num(girassol::dm::hypot(ref->u, ref->v), 2)
      << ",\"phChuva\":" << num(ref->rainPh, 2) << ",\"tempo\":"; jsonStr(o, cellWeatherName(ref->weather));
    o << ",\"enso\":" << num(climate.enso, 3) << ",\"co2ppm\":" << num(climate.co2ppm, 2) << ",\"S0\":" << num(scales.solarConstant(), 2) << "}";
    const auto& st = scales.state();
    o << ",\"astro\":{\"idadeGa\":" << num(st.ageGyr, 6) << ",\"luminosidadeW\":" << st.luminosity << ",\"distUA\":" << num(st.distanceAU, 5)
      << ",\"flares\":" << num(st.flareActivity, 3) << ",\"entropia\":" << num(st.entropyProduced, 1) << "}";
    o << ",\"eventos\":[";
    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto& e = events[i];
        if (i) o << ',';
        o << "{\"id\":" << e.id << ",\"tipo\":"; jsonStr(o, weatherEventName(e.type));
        o << ",\"escala\":"; jsonStr(o, e.scale);
        o << ",\"x\":" << num(e.x, 1) << ",\"y\":" << num(e.y, 1) << ",\"raio\":" << num(e.radiusCells, 1) << ",\"idadeH\":" << e.ageHours << "}";
    }
    o << "],\"contagemEventos\":{";
    for (int t = 0; t < kWeatherEventTypes; ++t) { if (t) o << ','; jsonStr(o, weatherEventName(static_cast<WeatherEventType>(t))); o << ':' << eventCounts[static_cast<std::size_t>(t)]; }
    double bm = 0, lt = 0, hb = 0, fr = 0; int fires = 0;
    std::array<double, kTaxa> fa{};
    for (const auto& c : cells_) { bm += c.biomass; lt += c.litter; hb += c.herbs; fr += c.fruit; fires += c.fire > 0; for (int i = 0; i < kTaxa; ++i) fa[static_cast<std::size_t>(i)] += c.fauna[static_cast<std::size_t>(i)]; }
    const double N = static_cast<double>(cells_.size());
    o << "},\"mata\":{\"biomassaMedia\":" << num(bm / N, 3) << ",\"serrapilheira\":" << num(lt / N, 3) << ",\"ervas\":" << num(hb / N, 4)
      << ",\"frutos\":" << num(fr / N, 3) << ",\"focosIncendio\":" << fires << "}";
    o << ",\"fauna\":[";
    for (int i = 0; i < kTaxa; ++i) {
        const auto& s = taxonTable()[static_cast<std::size_t>(i)];
        if (i) o << ',';
        o << "{\"grupo\":"; jsonStr(o, s.nome); o << ",\"exemplos\":"; jsonStr(o, s.exemplos);
        o << ",\"densidade\":" << num(fa[static_cast<std::size_t>(i)] / N, 4) << ",\"zoonose\":" << num(zoonoticPrevalence[static_cast<std::size_t>(i)], 4) << "}";
    }
    int ocas = 0, casas = 0, obra = 0, destr = 0;
    for (const auto& s : structures) { if (s.destroyed || s.stage == BuildStage::Ruina) { ++destr; continue; } if (s.stage != BuildStage::Ocupada) ++obra; else if (s.type == StructureType::Oca) ++ocas; else ++casas; }
    o << "],\"estruturas\":{\"ocas\":" << ocas << ",\"casas\":" << casas << ",\"emConstrucao\":" << obra << ",\"destruidas\":" << destr << "}";
    o << ",\"estruturasLista\":[";
    { int j = 0;
      for (const auto& s : structures) {
          if (s.destroyed) continue;
          if (j >= 24) break;
          if (j++) o << ',';
          o << "{\"id\":" << s.id << ",\"tipo\":" << (s.type == StructureType::Oca ? "\"oca\"" : "\"casa\"") << ",\"x\":" << s.x << ",\"y\":" << s.y
            << ",\"etapa\":"; jsonStr(o, buildStageName(s.stage));
          o << ",\"progresso\":" << num(s.progress, 3) << ",\"integridade\":" << num(s.integrity, 3) << ",\"tInternaC\":" << num(s.indoorT - kT0, 2)
            << ",\"R\":" << num(build_math::envelopeR(s.type, s.stage, s.hideKg, s.integrity), 3) << ",\"idadeDias\":" << num(s.ageDays, 1)
            << ",\"ocupantes\":" << s.occupants << "}";
      } }
    o << "]";
    o << ",\"populacao\":" << population() << ",\"nascimentosHoje\":" << birthsToday << ",\"mortesHoje\":" << deathsToday << ",\"refundacoes\":" << refoundations;
    o << ",\"cidadaos\":[";
    int k = 0;
    for (const auto& z : citizens) {
        if (!z.alive) continue;
        if (k >= maxCit) break;
        if (k++) o << ',';
        int rem = 0; for (int r : z.remedies) rem += r;
        o << "{\"id\":" << z.id << ",\"nome\":"; jsonStr(o, z.name);
        o << ",\"sexo\":\"" << (z.female ? 'F' : 'M') << "\",\"idade\":" << num(z.ageYears, 1) << ",\"x\":" << z.x << ",\"y\":" << z.y
          << ",\"acao\":"; jsonStr(o, actionName(z.lastAction));
        o << ",\"fome\":" << num(1.0 - 0.6 * z.gutKcal / 2500.0 - 0.4 * z.reserveKcal / 90000.0, 3) << ",\"sede\":" << num(std::min(1.0, z.waterDeficitL / 3.0), 3)
          << ",\"curiosidade\":" << num(z.curiosity, 3) << ",\"saude\":" << num(z.health, 3) << ",\"imunidade\":" << num(z.immunity, 3)
          << ",\"mudo\":" << (z.mute ? "true" : "false") << ",\"surdo\":" << (z.deaf ? "true" : "false") << ",\"arma\":"; jsonStr(o, weaponName(z.weapon));
        o << ",\"remedios\":" << rem << ",\"parceiro\":" << z.partnerId << ",\"casa\":" << z.homeId << ",\"gravida\":" << (z.pregnancyH >= 0 ? "true" : "false")
          << ",\"conhecimentos\":" << z.knowledge << ",\"doencas\":[";
        bool first = true;
        for (int p = 0; p < kPathogens; ++p) if (z.inf[static_cast<std::size_t>(p)].st == InfState::I || z.inf[static_cast<std::size_t>(p)].st == InfState::E) {
            if (!first) { o << ','; }
            first = false; jsonStr(o, pathogenTable()[static_cast<std::size_t>(p)].nome);
        }
        o << "],\"voz\":{\"f0\":" << num(z.voice.f0Hz, 1) << ",\"formantes\":" << num(z.voice.formantScale, 3) << ",\"ritmo\":" << num(z.voice.rate, 3)
          << ",\"soprosidade\":" << num(z.voice.breathiness, 3) << "}";
        // Lote 2: bem-estar, ferida, sintomas, caça, obra, vínculo afetivo, alerta acessível, materiais e arma
        const Symptoms sy = symptomsOf(z);
        const Structure* hs = structureById(*this, z.homeId);
        const Affinity* pb = z.partnerId >= 0 ? findBond(z, static_cast<std::uint32_t>(z.partnerId)) : nullptr;
        RomanceStatus rs = RomanceStatus::Conhecido;
        if (pb) rs = pb->status;
        else for (const auto& f : z.affinities) if (f.status > rs && f.status != RomanceStatus::Rompido) rs = f.status;
        o << ",\"humor\":" << num(z.mood, 3) << ",\"luto\":" << num(z.grief, 3) << ",\"ferida\":" << num(z.wound, 3) << ",\"infeccaoFerida\":" << num(z.woundLoad, 3)
          << ",\"sintomas\":{\"gravidade\":" << num(sy.severity, 3) << ",\"febre\":" << num(sy.fever, 3) << ",\"diarreia\":" << num(sy.diarrhea, 3)
          << ",\"tosse\":" << num(sy.cough, 3) << ",\"mobilidade\":" << num(sy.mobility, 3) << ",\"resumo\":"; jsonStr(o, symptomSummary(sy));
        o << "},\"caca\":"; jsonStr(o, huntPhaseName(z.hunt.phase));
        o << ",\"estagioCasa\":"; jsonStr(o, hs ? buildStageName(hs->stage) : "sem casa");
        o << ",\"statusAfetivo\":"; jsonStr(o, romanceStatusName(rs));
        o << ",\"orientacao\":" << static_cast<int>(z.orientation) << ",\"alerta\":"; jsonStr(o, channelName(z.alertChannel));
        o << ",\"couro\":" << num(z.hideKg, 2) << ",\"osso\":" << num(z.boneKg, 2) << ",\"facaOsso\":" << (z.boneKnife > 0 ? "true" : "false")
          << ",\"qualidadeArma\":" << num(z.weaponQuality, 3) << ",\"durabilidadeArma\":" << num(z.weaponDurability, 3)
          << ",\"madeira\":" << num(z.wood, 1) << ",\"fibra\":" << num(z.fiber, 1) << ",\"pedra\":" << num(z.stone, 1) << ",\"ervasKg\":" << num(z.herbsKg, 2)
          << ",\"estoqueRemedios\":[";
        for (int r = 0; r < kRemedyTypes; ++r) { if (r) o << ','; o << z.remedies[static_cast<std::size_t>(r)]; }
        o << "]}";
    }
    o << "],\"doencas\":[";
    for (int p = 0; p < kPathogens; ++p) {
        int S = 0, E = 0, I = 0, R = 0;
        for (const auto& z : citizens) if (z.alive) { const auto s = z.inf[static_cast<std::size_t>(p)].st; S += s == InfState::S; E += s == InfState::E; I += s == InfState::I; R += s == InfState::R; }
        if (p) o << ',';
        o << "{\"nome\":"; jsonStr(o, pathogenTable()[static_cast<std::size_t>(p)].nome);
        o << ",\"S\":" << S << ",\"E\":" << E << ",\"I\":" << I << ",\"R\":" << R << "}";
    }
    o << "],\"conversas\":[";
    const int nc = static_cast<int>(conversationsToday.size());
    for (int i = std::max(0, nc - maxLines), j = 0; i < nc; ++i, ++j) {
        const auto& l = conversationsToday[static_cast<std::size_t>(i)];
        if (j) o << ',';
        o << "{\"falante\":" << l.speaker << ",\"ouvinte\":" << l.listener << ",\"texto\":"; jsonStr(o, l.text);
        o << ",\"libras\":" << (l.libras ? "true" : "false") << ",\"tema\":"; jsonStr(o, l.topic);
        o << ",\"llm\":" << (l.fromLlm ? "true" : "false") << "}";
    }
    int tent = 0, suc = 0; double kc = 0;
    for (const auto& h : huntsToday) { ++tent; suc += h.success; kc += h.kcal; }
    o << "],\"caca\":{\"tentativas\":" << tent << ",\"sucessos\":" << suc << ",\"kcal\":" << num(kc, 0) << ",\"etapasHoje\":" << huntStagesToday.size() << "}";
    o << ",\"resistencia\":[";
    for (int p = 0; p < kPathogens; ++p) { if (p) o << ','; o << num(resistance[static_cast<std::size_t>(p)], 4); }
    const auto& pc = perceptionToday;
    o << "],\"percepcao\":{\"audicao\":" << pc.audio << ",\"visao\":" << pc.visual << ",\"tato\":" << pc.tactile << ",\"voz\":" << pc.social
      << ",\"libras\":" << pc.libras << ",\"perdidos\":" << pc.missed << "}";
    std::array<int, static_cast<std::size_t>(RomanceStatus::Count)> rel{};
    for (const auto& z : citizens) if (z.alive) for (const auto& f : z.affinities) if (z.id < f.other) rel[static_cast<std::size_t>(f.status)]++;
    o << ",\"relacoes\":{";
    for (int r = 0; r < static_cast<int>(RomanceStatus::Count); ++r) { if (r) o << ','; jsonStr(o, romanceStatusName(static_cast<RomanceStatus>(r))); o << ':' << rel[static_cast<std::size_t>(r)]; }
    o << "},\"itensHoje\":[";
    { const int ni = static_cast<int>(craftedToday.size());
      for (int i = std::max(0, ni - maxLines), j = 0; i < ni; ++i, ++j) {
          const auto& it = craftedToday[static_cast<std::size_t>(i)];
          if (j) o << ',';
          o << "{\"cidadao\":" << it.citizen << ",\"item\":"; jsonStr(o, it.recipe);
          o << ",\"arma\":" << (it.weapon ? "true" : "false") << ",\"qualidade\":" << num(it.quality, 3) << "}";
      } }
    o << "],\"log\":[";
    const int nl = static_cast<int>(history.size());
    for (int i = std::max(0, nl - maxLines), j = 0; i < nl; ++i, ++j) { if (j) o << ','; jsonStr(o, history[static_cast<std::size_t>(i)].text); }
    o << "]}";
    return o.str();
}

std::string World::citizenDetailJson(std::uint32_t id) const {
    const Citizen* zp = nullptr;
    for (const auto& c : citizens) if (c.id == id) { zp = &c; break; }
    if (!zp) return "{}";
    const Citizen& z = *zp;
    std::ostringstream o;
    const Symptoms sy = symptomsOf(z);
    o << "{\"id\":" << z.id << ",\"nome\":"; jsonStr(o, z.name);
    o << ",\"vivo\":" << (z.alive ? "true" : "false") << ",\"sexo\":\"" << (z.female ? 'F' : 'M') << "\",\"idade\":" << num(z.ageYears, 2)
      << ",\"x\":" << z.x << ",\"y\":" << z.y << ",\"acao\":"; jsonStr(o, actionName(z.lastAction));
    o << ",\"causaMorte\":"; jsonStr(o, z.causeOfDeath);
    o << ",\"homeostase\":{\"estomagoKcal\":" << num(z.gutKcal, 0) << ",\"reservaKcal\":" << num(z.reserveKcal, 0) << ",\"deficitHidricoL\":" << num(z.waterDeficitL, 2)
      << ",\"fadiga\":" << num(z.fatigue, 3) << ",\"estresseTermico\":" << num(z.bodyTempStress, 3) << ",\"saude\":" << num(z.health, 3)
      << ",\"imunidade\":" << num(z.immunity, 3) << ",\"curiosidade\":" << num(z.curiosity, 3) << ",\"humor\":" << num(z.mood, 3) << ",\"luto\":" << num(z.grief, 3)
      << ",\"mobilidade\":" << num(z.mobility, 3) << "}";
    o << ",\"ferida\":{\"gravidade\":" << num(z.wound, 3) << ",\"contaminacao\":" << num(z.woundLoad, 3) << ",\"curativo\":" << num(z.dressing, 3) << "}";
    o << ",\"sintomas\":{\"gravidade\":" << num(sy.severity, 3) << ",\"febre\":" << num(sy.fever, 3) << ",\"diarreia\":" << num(sy.diarrhea, 3)
      << ",\"tosse\":" << num(sy.cough, 3) << ",\"resumo\":"; jsonStr(o, symptomSummary(sy));
    o << "},\"habilidades\":{\"caca\":" << num(z.skillHunt, 3) << ",\"construcao\":" << num(z.skillBuild, 3) << ",\"artesanato\":" << num(z.skillCraft, 3)
      << ",\"cura\":" << num(z.skillHeal, 3) << ",\"inteligencia\":" << num(z.intelligence, 3) << ",\"sociabilidade\":" << num(z.sociability, 3) << "}";
    o << ",\"acessibilidade\":{\"mudo\":" << (z.mute ? "true" : "false") << ",\"surdo\":" << (z.deaf ? "true" : "false")
      << ",\"libras\":" << ((z.knowledge & TechLibras) ? "true" : "false") << ",\"ultimoAlerta\":"; jsonStr(o, channelName(z.alertChannel));
    o << "},\"voz\":{\"f0\":" << num(z.voice.f0Hz, 1) << ",\"formantes\":" << num(z.voice.formantScale, 3) << ",\"ritmo\":" << num(z.voice.rate, 3)
      << ",\"soprosidade\":" << num(z.voice.breathiness, 3) << ",\"jitter\":" << num(z.voice.jitter, 4) << "}";
    o << ",\"conhecimentos\":[";
    { bool first = true; for (int b = 0; b < kTechCount; ++b) if (z.knowledge & (1u << b)) { if (!first) o << ','; first = false; jsonStr(o, techName(b)); } }
    o << "],\"inventario\":{\"comidaKcal\":" << num(z.foodKcal, 0) << ",\"aguaL\":" << num(z.waterL, 2) << ",\"madeira\":" << num(z.wood, 1)
      << ",\"fibra\":" << num(z.fiber, 1) << ",\"pedra\":" << num(z.stone, 1) << ",\"ervasKg\":" << num(z.herbsKg, 2) << ",\"couro\":" << num(z.hideKg, 2)
      << ",\"osso\":" << num(z.boneKg, 2) << ",\"facaOsso\":" << num(z.boneKnife, 3) << ",\"arma\":"; jsonStr(o, weaponName(z.weapon));
    o << ",\"qualidadeArma\":" << num(z.weaponQuality, 3) << ",\"durabilidadeArma\":" << num(z.weaponDurability, 3) << ",\"remedios\":{";
    for (int r = 0; r < kRemedyTypes; ++r) { if (r) o << ','; jsonStr(o, remedyName(static_cast<RemedyType>(r))); o << ':' << z.remedies[static_cast<std::size_t>(r)]; }
    o << "}},\"caca\":{\"fase\":"; jsonStr(o, huntPhaseName(z.hunt.phase));
    o << ",\"alvo\":"; jsonStr(o, taxonTable()[static_cast<std::size_t>(z.hunt.target)].nome);
    o << ",\"rastro\":" << num(z.hunt.trail, 3) << ",\"carcacaKg\":" << num(z.hunt.carcassKg, 1) << ",\"carneKg\":" << num(z.hunt.meatKg, 1)
      << ",\"abates\":" << z.kills << "}";
    const Structure* hs = structureById(*this, z.homeId);
    o << ",\"casa\":";
    if (hs) {
        o << "{\"id\":" << hs->id << ",\"tipo\":" << (hs->type == StructureType::Oca ? "\"oca\"" : "\"casa\"") << ",\"etapa\":"; jsonStr(o, buildStageName(hs->stage));
        o << ",\"integridade\":" << num(hs->integrity, 3) << ",\"tInternaC\":" << num(hs->indoorT - kT0, 2) << "}";
    } else o << "null";
    o << ",\"parceiro\":" << z.partnerId << ",\"mae\":" << z.motherId << ",\"gravidaH\":" << num(z.pregnancyH, 1) << ",\"vinculos\":[";
    {
        std::vector<const Affinity*> v;
        for (const auto& f : z.affinities) v.push_back(&f);
        std::sort(v.begin(), v.end(), [](const Affinity* a, const Affinity* b) { return a->value != b->value ? a->value > b->value : a->other < b->other; });
        for (std::size_t i = 0; i < v.size() && i < 12; ++i) {
            const auto& f = *v[i];
            const Citizen* oc = citizenById(*this, f.other);
            if (i) o << ',';
            o << "{\"id\":" << f.other << ",\"nome\":"; jsonStr(o, oc ? oc->name : std::string("?"));
            o << ",\"afinidade\":" << num(f.value, 3) << ",\"confianca\":" << num(f.trust, 3) << ",\"atracao\":" << num(f.attraction, 3)
              << ",\"conflito\":" << num(f.conflict, 3) << ",\"status\":"; jsonStr(o, romanceStatusName(f.status));
            o << "}";
        }
    }
    o << "],\"infeccoes\":[";
    {
        bool first = true;
        for (int p = 0; p < kPathogens; ++p) {
            const auto& f = z.inf[static_cast<std::size_t>(p)];
            if (f.st == InfState::S) continue;
            if (!first) o << ',';
            first = false;
            o << "{\"patogeno\":"; jsonStr(o, pathogenTable()[static_cast<std::size_t>(p)].nome);
            o << ",\"estado\":\"" << (f.st == InfState::E ? "E" : f.st == InfState::I ? "I" : "R") << "\",\"carga\":" << num(f.load, 4)
              << ",\"efetores\":" << num(f.effector, 4) << ",\"farmaco\":" << num(f.drug, 4) << ",\"horas\":" << num(f.timerH, 1) << "}";
        }
    }
    o << "],\"falas\":[";
    {
        int j = 0;
        for (auto it = conversationsToday.rbegin(); it != conversationsToday.rend() && j < 8; ++it)
            if (it->speaker == z.id || it->listener == z.id) {
                if (j++) o << ',';
                o << "{\"falante\":" << it->speaker << ",\"ouvinte\":" << it->listener << ",\"texto\":"; jsonStr(o, it->text);
                o << ",\"libras\":" << (it->libras ? "true" : "false") << "}";
            }
    }
    o << "]}";
    return o.str();
}

std::vector<float> World::mapLayers() const {
    std::vector<float> out;
    out.reserve(cells_.size() * 8);
    for (const auto& c : cells_) {
        float st = 0.f;
        if (c.structureId >= 0) for (const auto& s : structures) if (static_cast<std::int32_t>(s.id) == c.structureId) { st = s.type == StructureType::Oca ? 1.f : 2.f; break; }
        out.push_back(c.elevation); out.push_back(static_cast<float>(c.biomass)); out.push_back(static_cast<float>(c.T - kT0));
        out.push_back(static_cast<float>(c.precipMmH)); out.push_back(static_cast<float>(c.surfaceWaterMm)); out.push_back(static_cast<float>(c.fire));
        out.push_back(st); out.push_back(static_cast<float>(static_cast<int>(c.terrain)));
    }
    return out;
}

std::uint64_t World::stateHash() const {
    Fnv1a h;
    for (const auto& c : cells_) {
        h.addDouble(c.T); h.addDouble(c.q); h.addDouble(c.biomass); h.addDouble(c.soilMoisture); h.addDouble(c.surfaceWaterMm);
        for (double f : c.fauna) h.addDouble(f);
    }
    for (const auto& z : citizens) { h.add(&z.id, sizeof z.id); h.add(&z.x, sizeof z.x); h.add(&z.y, sizeof z.y); h.addDouble(z.reserveKcal); h.addDouble(z.health); }
    const auto s = rng.state();
    h.add(s.data(), sizeof(std::uint64_t) * s.size());
    return h.value();
}

} // namespace girassol
