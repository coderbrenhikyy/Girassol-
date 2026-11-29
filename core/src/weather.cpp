// Projeto Girassol v3.1.0 — weather.cpp
// Clima dinâmico: 27 fenômenos reais com gatilhos físicos e efeitos acoplados a
// solo, mata nativa, fauna, estruturas, cidadãos e patógenos. Ver DOCS §3.
#include <string_view>
#include "girassol/detmath.hpp"
#include "girassol/scales.hpp"
#include "girassol/world.hpp"

#include <string>

namespace girassol {
using namespace phys;
using namespace climate_math;

const char* weatherEventName(WeatherEventType t) noexcept {
    static const char* k[] = {"Tempestade com raios", "Granizo", "Tornado", "Tromba d'água marinha",
        "Cabeça d'água (tromba d'água fluvial)", "Furacão", "Ciclone extratropical", "Frente fria",
        "Terremoto", "Tsunami", "Chuva ácida", "Nevasca", "Geada", "Neblina", "Seca", "Onda de calor",
        "Onda de frio", "Enchente", "Deslizamento de terra", "Incêndio florestal", "Tempestade de areia",
        "Erupção vulcânica", "Microexplosão", "Vendaval", "Tempestade geomagnética (aurora)", "Arco-íris", "Meteoro (bólido)"};
    const auto i = static_cast<int>(t);
    return (i >= 0 && i < kWeatherEventTypes) ? k[i] : "?";
}

const char* cellWeatherName(CellWeather w) noexcept {
    static const char* k[] = {"Céu limpo", "Nublado", "Garoa", "Chuva", "Chuva forte", "Chuva torrencial", "Neve", "Neblina", "Geada", "Granizo"};
    const auto i = static_cast<int>(w);
    return (i >= 0 && i < 10) ? k[i] : "?";
}

namespace {

std::string fmt1(const char* pre, double v, const char* post = "") {
    char b[96]; std::snprintf(b, sizeof b, "%s%.1f%s", pre, v, post); return b;
}

template <class F> void forCells(World& w, double cx, double cy, double rad, F&& fn) {
    const int n = w.side();
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - rad))), x1 = std::min(n - 1, static_cast<int>(std::ceil(cx + rad)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - rad))), y1 = std::min(n - 1, static_cast<int>(std::ceil(cy + rad)));
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const double d = girassol::dm::hypot(x - cx, y - cy);
            if (d <= rad) fn(w.cell(x, y), x, y, d);
        }
}

bool coastal(const World& w, int x, int y) {
    if (isWater(w.cell(x, y).terrain)) return false;
    for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx)
        if (w.inBounds(x + dx, y + dy) && w.cell(x + dx, y + dy).terrain == Terrain::Ocean) return true;
    return false;
}

/// Vulnerabilidade: oca (madeira+palha, flexível, leve) x casa de taipa (pesada, rígida).
void damageStructure(World& w, Cell& c, double windMs, double mmi, double floodMm, double fire) {
    if (c.structureId < 0) return;
    for (auto& s : w.structures) {
        if (static_cast<std::int32_t>(s.id) != c.structureId || s.destroyed) continue;
        double dmg = 0.0;
        if (s.type == StructureType::Oca) {
            dmg += smoothstep(25.0, 50.0, windMs) + smoothstep(7.5, 10.5, mmi) + smoothstep(600.0, 2500.0, floodMm) + smoothstep(0.15, 0.7, fire);
        } else {
            dmg += smoothstep(40.0, 70.0, windMs) + smoothstep(6.0, 9.5, mmi) + smoothstep(300.0, 1500.0, floodMm) + 0.3 * smoothstep(0.4, 1.0, fire);
        }
        s.integrity = clampSafe(s.integrity - dmg, 0.0, 1.0);
        if (s.integrity <= 0.05) {
            s.destroyed = true; s.stage = BuildStage::Ruina; c.structureId = -1;
            for (auto& z : w.citizens) if (z.homeId == static_cast<std::int32_t>(s.id)) z.homeId = -1;
            w.log(LogKind::Evento, s.ownerId, std::string(s.type == StructureType::Oca ? "Oca" : "Casa") + " destruída por evento extremo");
        }
        return;
    }
}

bool sheltered(const World& w, const Citizen& z) {
    if (z.homeId < 0) return false;
    for (const auto& s : w.structures)
        if (static_cast<std::int32_t>(s.id) == z.homeId)
            return !s.destroyed && s.progress >= 1.0 && s.x == z.x && s.y == z.y && s.integrity > 0.4;
    return false;
}

/// Lote 2: causas mecânicas (impacto, queda, estilhaço, queimadura) abrem ferida sujeita a infecção bacteriana;
/// causas sistêmicas (hipotermia, chuva ácida, poeira, cinzas, afogamento) causam dano sem ferida.
bool traumaCause(const char* c) noexcept {
    const std::string_view v(c ? c : "");
    for (std::string_view k : {"hipotermia", "chuva ácida", "respiratoria", "cinzas", "afogamento", "raio"}) if (v.find(k) != std::string_view::npos) return false;
    return true;
}

void harmAt(World& w, int x, int y, double sev, const char* cause, bool shelterHelps, double shelterRisk = 0.0) {
    for (auto& z : w.citizens) {
        if (!z.alive || z.x != x || z.y != y) continue;
        const bool sh = sheltered(w, z);
        double s = sev;
        if (sh) s = shelterHelps ? sev * 0.15 : sev + shelterRisk;
        if (s <= 0) continue;
        const double u = w.rng.uniform();
        harmCitizen(w, z, s * (0.5 + u), cause, traumaCause(cause) && s > 0.02);
    }
}

void hitVegetation(Cell& c, double frac) {
    frac = clampSafe(frac, 0.0, 1.0);
    const double lost = c.biomass * frac;
    c.biomass -= lost; c.litter += 0.7 * lost;
    c.herbs *= 1.0 - frac; c.fruit *= 1.0 - frac;
}

void hitFauna(Cell& c, std::initializer_list<Taxon> taxa, double frac) {
    for (auto t : taxa) c.fauna[static_cast<std::size_t>(t)] *= 1.0 - clampSafe(frac, 0.0, 1.0);
}

bool nearSameEvent(const World& w, WeatherEventType t, double x, double y, double r) {
    for (const auto& e : w.events) if (e.active && e.type == t && girassol::dm::hypot(e.x - x, e.y - y) < r + e.radiusCells) return true;
    return false;
}

/// Limites físicos observados para a intensidade de cada fenômeno (unidades na escala do evento).
/// Garante que eventos forçados pela UI/testes permaneçam no domínio físico (ex.: M_w ≤ 9.5, Valdivia 1960).
double clampIntensity(WeatherEventType t, double I) noexcept {
    using W = WeatherEventType;
    if (!std::isfinite(I)) I = 0.0;
    switch (t) {
        case W::Tempestade: return clampSafe(I, 100.0, 7000.0);          // CAPE J/kg
        case W::Granizo: return clampSafe(I, 0.5, 20.0);                 // diâmetro cm (recorde ≈ 20 cm, Vivian 2010)
        case W::Tornado: case W::TrombaDaguaMarinha: return clampSafe(I, 18.0, 135.0);   // m/s (EF0..EF5)
        case W::CabecaDagua: return clampSafe(I, 10.0, 300.0);           // mm/h
        case W::Furacao: return clampSafe(I, 33.0, 95.0);                // m/s (cat 1..5+)
        case W::CicloneExtratropical: return clampSafe(I, 15.0, 50.0);   // m/s
        case W::FrenteFria: return clampSafe(I, 1.0, 15.0);              // K
        case W::Terremoto: return clampSafe(I, 1.0, 9.5);                // M_w
        case W::Tsunami: return clampSafe(I, 0.1, 40.0);                 // m
        case W::ChuvaAcida: return clampSafe(I, 2.5, 5.6);               // pH
        case W::Nevasca: return clampSafe(I, 5.0, 40.0);                 // m/s
        case W::Geada: return clampSafe(I, 230.0, 275.0);                // K
        case W::Seca: return clampSafe(I, 1.0, 365.0);                   // dias
        case W::OndaDeCalor: case W::OndaDeFrio: return clampSafe(I, 1.0, 12.0);   // K de anomalia
        case W::Enchente: return clampSafe(I, 10.0, 3000.0);             // mm
        case W::Deslizamento: return clampSafe(I, 0.1, 1.5);             // fator de segurança
        case W::Incendio: return clampSafe(I, 0.05, 1.0);
        case W::TempestadeDeAreia: return clampSafe(I, 5.0, 40.0);       // m/s
        case W::ErupcaoVulcanica: return clampSafe(I, 0.0, 8.0);         // VEI
        case W::Microexplosao: return clampSafe(I, 10.0, 75.0);          // m/s
        case W::Vendaval: return clampSafe(I, 17.2, 60.0);               // m/s
        case W::TempestadeGeomagnetica: return clampSafe(I, 1.0, 9.0);   // índice Kp
        case W::Meteoro: return clampSafe(I, 0.1, 50.0);                 // m de diâmetro
        default: return clampSafe(I, 0.0, 1e6);
    }
}

WeatherEvent& spawn(World& w, WeatherEventType t, double x, double y, double I) {
    I = clampIntensity(t, I);
    x = clampSafe(x, 0.0, w.side() - 1.0); y = clampSafe(y, 0.0, w.side() - 1.0);
    WeatherEvent e;
    e.id = w.nextEventId++; e.type = t; e.x = x; e.y = y; e.intensity = I;
    const double cellsPerHour = 3600.0 / w.cfg.cellSizeM;
    e.vx = w.climate.synopticU * cellsPerHour; e.vy = -w.climate.synopticV * cellsPerHour; // y cresce para o sul
    switch (t) {
        case WeatherEventType::Tempestade: e.radiusCells = 2.5; e.durationHours = 3; e.scale = fmt1("CAPE ", I, " J/kg"); break;
        case WeatherEventType::Granizo: e.radiusCells = 1.5; e.durationHours = 1; e.scale = fmt1("D=", I, " cm"); break;
        case WeatherEventType::Tornado: e.radiusCells = 1.0; e.durationHours = 2; e.scale = enhancedFujita(I); break;
        case WeatherEventType::TrombaDaguaMarinha: e.radiusCells = 0.8; e.durationHours = 1; e.scale = enhancedFujita(I); break;
        case WeatherEventType::CabecaDagua: e.radiusCells = 1.0; e.durationHours = 3; e.vx = e.vy = 0; e.scale = fmt1("", I, " mm/h"); break;
        case WeatherEventType::Furacao: e.radiusCells = std::max(4.0, 240000.0 / w.cfg.cellSizeM); e.durationHours = 120;
            e.vx = (w.climate.synopticU - 2.5) * cellsPerHour - 0.5; e.vy = 0.3; e.scale = saffirSimpson(I); break;
        case WeatherEventType::CicloneExtratropical: e.radiusCells = w.side() * 0.6; e.durationHours = 36; e.scale = fmt1("", I, " m/s"); break;
        case WeatherEventType::FrenteFria: e.x = w.side() / 2.0; e.y = w.side() - 1.0; e.vx = 0; e.vy = -1.5; e.radiusCells = w.side();
            e.durationHours = static_cast<int>(w.side() / 1.5) + 2; e.scale = fmt1("dT=-", I, " K"); break;
        case WeatherEventType::Terremoto: e.radiusCells = w.side(); e.durationHours = 1; e.vx = e.vy = 0; e.scale = fmt1("M", I); break;
        case WeatherEventType::Tsunami: e.radiusCells = w.side(); e.durationHours = 2; e.vx = e.vy = 0; e.scale = fmt1("H=", I, " m"); break;
        case WeatherEventType::ChuvaAcida: e.radiusCells = 3; e.durationHours = 4; e.scale = fmt1("pH ", I); break;
        case WeatherEventType::Nevasca: e.radiusCells = 4; e.durationHours = 12; e.scale = fmt1("", I, " m/s"); break;
        case WeatherEventType::Geada: e.radiusCells = 6; e.durationHours = 4; e.vx = e.vy = 0; e.scale = fmt1("", I - kT0, " C"); break;
        case WeatherEventType::Neblina: e.radiusCells = 4; e.durationHours = 5; e.vx *= 0.2; e.vy *= 0.2; e.scale = "visibilidade < 1 km"; break;
        case WeatherEventType::Seca: e.radiusCells = w.side(); e.durationHours = 24 * 7; e.vx = e.vy = 0; e.scale = fmt1("", I, " dias secos"); break;
        case WeatherEventType::OndaDeCalor: e.radiusCells = w.side(); e.durationHours = 72; e.vx = e.vy = 0; e.scale = fmt1("+", I, " K"); break;
        case WeatherEventType::OndaDeFrio: e.radiusCells = w.side(); e.durationHours = 72; e.vx = e.vy = 0; e.scale = fmt1("-", I, " K"); break;
        case WeatherEventType::Enchente: e.radiusCells = 3; e.durationHours = 12; e.vx = e.vy = 0; e.scale = fmt1("", I, " mm"); break;
        case WeatherEventType::Deslizamento: e.radiusCells = 0.5; e.durationHours = 1; e.vx = e.vy = 0; e.scale = fmt1("FS=", I); break;
        case WeatherEventType::Incendio: e.radiusCells = 3; e.durationHours = 48; e.vx = e.vy = 0; e.scale = fmt1("I=", I); break;
        case WeatherEventType::TempestadeDeAreia: e.radiusCells = 5; e.durationHours = 6; e.scale = fmt1("", I, " m/s"); break;
        case WeatherEventType::ErupcaoVulcanica: e.radiusCells = 3; e.durationHours = std::max(6, static_cast<int>(I) * 6); e.vx = e.vy = 0;
            e.scale = "VEI " + std::to_string(static_cast<int>(I)); break;
        case WeatherEventType::Microexplosao: e.radiusCells = 0.8; e.durationHours = 1; e.scale = fmt1("", I, " m/s"); break;
        case WeatherEventType::Vendaval: e.radiusCells = 3; e.durationHours = 3; e.scale = fmt1("", I, " m/s"); break;
        case WeatherEventType::TempestadeGeomagnetica: e.radiusCells = w.side(); e.durationHours = 8; e.vx = e.vy = 0; e.scale = fmt1("Kp ", I); break;
        case WeatherEventType::ArcoIris: e.radiusCells = 2; e.durationHours = 1; e.vx = e.vy = 0; e.scale = "42 graus"; break;
        case WeatherEventType::Meteoro: e.radiusCells = 1; e.durationHours = 1; e.vx = e.vy = 0; e.scale = fmt1("", I, " kt TNT"); break;
        case WeatherEventType::Count: break;
    }
    w.eventCounts[static_cast<std::size_t>(t)]++;
    w.eventsToday++;
    w.events.push_back(e);
    w.log(LogKind::Evento, 0, std::string(weatherEventName(t)) + " (" + e.scale + ") em (" + std::to_string(static_cast<int>(x)) + "," + std::to_string(static_cast<int>(y)) + ")");
    return w.events.back();
}

void updateDailyCounters(World& w) {
    for (auto& c : w.cells_) {
        c.heatDays = (c.T > c.tMean30d + 4.0) ? c.heatDays + 1 : 0;
        c.coldDays = (c.T < c.tMean30d - 5.0) ? c.coldDays + 1 : 0;
        c.dryDays = (!isWater(c.terrain) && c.soilMoisture < 0.12) ? c.dryDays + 1 : 0;
    }
}

void detect(World& w) {
    if (w.events.size() >= 64) return;
    const int n = w.side();
    const double hour = w.hourOfDay();
    auto& g = w.climate;
    int capeBudget = 8;
    int fogCells = 0, frostCells = 0, heatCells = 0, coldCells = 0, dryCells = 0, land = 0;
    double sstMax = 0; int sx = 0, sy = 0;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            Cell& c = w.cell(x, y);
            const bool water = isWater(c.terrain);
            if (!water) ++land;
            if (c.weather == CellWeather::Neblina) ++fogCells;
            if (c.weather == CellWeather::Geada || c.T < kT0) ++frostCells;
            if (c.heatDays >= 3) ++heatCells;
            if (c.coldDays >= 3) ++coldCells;
            if (c.dryDays >= 20) ++dryCells;
            if (c.terrain == Terrain::Ocean && c.T > sstMax) { sstMax = c.T; sx = x; sy = y; }
            const double rh = relativeHumidity(c.q, c.T, c.p);
            const double wind = girassol::dm::hypot(c.u, c.v);
            // convecção profunda
            if (capeBudget > 0 && rh > 0.78 && (c.qc > 2e-4 || c.precipMmH > 1.0) && w.rng.chance(0.15)) {
                --capeBudget;
                const double cape = capeEstimate(c.T, c.q, c.p, g.lapseRate);
                if (cape > 800 && !nearSameEvent(w, WeatherEventType::Tempestade, x, y, 3) && w.rng.chance(0.5)) {
                    spawn(w, WeatherEventType::Tempestade, x, y, cape);
                    const double fl = (c.T - kT0) / g.lapseRate;            // nível de congelamento [m]
                    const double D = hailDiameterCm(cape);
                    if (cape > 1800 && fl < 4800 && D > 0.5 && w.rng.chance(0.35)) spawn(w, WeatherEventType::Granizo, x, y, D);
                    const double lcl = 125.0 * (c.T - dewPoint(c.q, c.p));
                    const double stp = (cape / 1500.0) * (g.shear06 / 20.0) * clampSafe((2000.0 - lcl) / 1000.0, 0.0, 1.0);
                    if (stp > 1.0 && w.rng.chance(0.25 * std::min(3.0, stp))) {
                        const double v = clampSafe(30.0 + 0.012 * cape * g.shear06 / 20.0 + 8.0 * w.rng.normal(), 29.0, 120.0);
                        spawn(w, water ? WeatherEventType::TrombaDaguaMarinha : WeatherEventType::Tornado, x, y, v);
                    }
                    if (lcl > 1500 && w.rng.chance(0.2)) spawn(w, WeatherEventType::Microexplosao, x, y, clampSafe(25.0 + std::sqrt(cape) * 0.4, 20.0, 60.0));
                }
            }
            // tromba d'água marinha de bom tempo (índice de Szilagyi: T_agua - T_850 >= 13 K)
            if (water && c.terrain != Terrain::River && (c.T - (c.T - g.lapseRate * 1500.0 - 4.0)) >= 13.5 && rh > 0.85 && w.rng.chance(2e-5))
                spawn(w, WeatherEventType::TrombaDaguaMarinha, x, y, 30.0);
            // cabeça d'água: chuva intensa em encosta
            if (!water && (c.terrain == Terrain::Hill || c.terrain == Terrain::Mountain) && c.precipMmH > 30.0 && !nearSameEvent(w, WeatherEventType::CabecaDagua, x, y, 2))
                spawn(w, WeatherEventType::CabecaDagua, x, y, c.precipMmH);
            // enchente
            if (!water && c.surfaceWaterMm > 150.0 && !nearSameEvent(w, WeatherEventType::Enchente, x, y, 3)) spawn(w, WeatherEventType::Enchente, x, y, c.surfaceWaterMm);
            // deslizamento
            if (!water && c.slopeDeg > 18.0) {
                const double fs = slopeFactorOfSafety(c.slopeDeg, clampSafe((c.soilMoisture - 0.2) / 0.25 + c.surfaceWaterMm / 200.0, 0.0, 1.0));
                if (fs < 1.0 && w.rng.chance(0.05)) spawn(w, WeatherEventType::Deslizamento, x, y, fs);
            }
            // chuva ácida
            if (c.precipMmH > 1.0 && c.rainPh < 5.0 && !nearSameEvent(w, WeatherEventType::ChuvaAcida, x, y, 3)) spawn(w, WeatherEventType::ChuvaAcida, x, y, c.rainPh);
            // nevasca
            if (c.weather == CellWeather::Neve && wind > 12.0 && !nearSameEvent(w, WeatherEventType::Nevasca, x, y, 4)) spawn(w, WeatherEventType::Nevasca, x, y, wind);
            // tempestade de areia: solo seco, pouca vegetação, vento acima do limiar de Bagnold
            if (!water && c.biomass < 1.0 && wind > bagnoldThreshold(2e-4, c.soilMoisture) && !nearSameEvent(w, WeatherEventType::TempestadeDeAreia, x, y, 5))
                spawn(w, WeatherEventType::TempestadeDeAreia, x, y, wind);
            // vendaval (Beaufort >= 8)
            if (wind > 17.2 && !nearSameEvent(w, WeatherEventType::Vendaval, x, y, 3)) spawn(w, WeatherEventType::Vendaval, x, y, wind);
            // arco-íris: chuva com sol baixo (elevação solar < 42°) e céu parcialmente aberto
            if (c.precipMmH > 0.2 && c.cloudFrac < 0.85 && ((hour >= 7 && hour <= 9) || (hour >= 16 && hour <= 17)) && w.rng.chance(0.002)
                && !nearSameEvent(w, WeatherEventType::ArcoIris, x, y, 6))
                spawn(w, WeatherEventType::ArcoIris, x, y, 1.0);
            // incêndio espontâneo raro (combustão de serrapilheira seca em calor extremo)
            if (!water && c.dryDays > 15 && c.T > 306 && c.litter > 1.0 && c.fire <= 0 && w.rng.chance(1e-5)) { c.fire = 0.3; spawn(w, WeatherEventType::Incendio, x, y, 0.3); }
            // falhas tectônicas: carregamento constante (stick-slip de Burridge–Knopoff)
            if (c.faultStress > 0.0f) {
                c.faultStress += 2e-4f;   // carregamento tectônico: tau_c/rate ~ 5.7 anos
                const float tauC = 10.0f;
                if (c.faultStress > tauC * (0.9f + 0.2f * static_cast<float>(w.rng.uniform()))) {
                    const double mmax = 5.0 + 3.0 * std::min(1.0, static_cast<double>(c.faultStress) / 15.0);
                    const double M = gutenbergRichterSample(w.rng.uniform(), 3.0, mmax, 1.0);
                    c.faultStress = 0.5f;
                    spawn(w, WeatherEventType::Terremoto, x, y, M);
                }
            }
            if (c.terrain == Terrain::Volcano) {
                c.magmaPressure = std::min(1.2f, c.magmaPressure + 1.5e-5f);
                if (c.magmaPressure >= 1.0f && w.cfg.allowVolcano) {
                    const double vei = std::clamp(std::floor(gutenbergRichterSample(w.rng.uniform(), 1.0, 6.0, 1.0)), 1.0, 6.0);
                    c.magmaPressure = 0.1f;
                    spawn(w, WeatherEventType::ErupcaoVulcanica, x, y, vei);
                }
            }
        }
    const double landN = std::max(1, land);
    if (fogCells > landN * 0.15 && !nearSameEvent(w, WeatherEventType::Neblina, n / 2.0, n / 2.0, n)) spawn(w, WeatherEventType::Neblina, n / 2.0, n / 2.0, fogCells);
    if (frostCells > landN * 0.10 && hour < 8 && !nearSameEvent(w, WeatherEventType::Geada, n / 2.0, n / 2.0, n)) spawn(w, WeatherEventType::Geada, n / 2.0, n / 2.0, g.meanT - 4.0);
    if (heatCells > landN * 0.3 && !nearSameEvent(w, WeatherEventType::OndaDeCalor, n / 2.0, n / 2.0, n)) spawn(w, WeatherEventType::OndaDeCalor, n / 2.0, n / 2.0, 4.0);
    if (coldCells > landN * 0.3 && !nearSameEvent(w, WeatherEventType::OndaDeFrio, n / 2.0, n / 2.0, n)) spawn(w, WeatherEventType::OndaDeFrio, n / 2.0, n / 2.0, 5.0);
    if (dryCells > landN * 0.3 && !nearSameEvent(w, WeatherEventType::Seca, n / 2.0, n / 2.0, n)) spawn(w, WeatherEventType::Seca, n / 2.0, n / 2.0, 20.0);
    // ciclogênese tropical (Gray 1968): SST > 26.5 °C, |lat| > 5°, cisalhamento < 10 m/s, RH média > 0.6
    if (sstMax > kT0 + 26.5 && std::fabs(w.cfg.latitudeDeg) > 5 && g.shear06 < 10.0 && g.meanRh > 0.6 && w.rng.chance(4e-4)
        && !nearSameEvent(w, WeatherEventType::Furacao, sx, sy, n)) {
        spawn(w, WeatherEventType::Furacao, sx, sy, 18.0);
    }
    // ciclone extratropical (inverno austral, baroclinia ~ cisalhamento alto)
    const double doy = w.dayOfYear();
    if (doy > 140 && doy < 260 && g.shear06 > 18 && w.rng.chance(3e-4) && !nearSameEvent(w, WeatherEventType::CicloneExtratropical, n / 2.0, n / 2.0, n))
        spawn(w, WeatherEventType::CicloneExtratropical, n * 0.8, n * 0.9, 22.0 + 6.0 * w.rng.uniform());
    // frentes frias periódicas (5–9 dias), típicas do Sudeste brasileiro
    g.frontTimerH -= 1.0;
    if (g.frontTimerH <= 0) { spawn(w, WeatherEventType::FrenteFria, n / 2.0, n - 1.0, 3.0 + 3.0 * w.rng.uniform()); g.frontTimerH = 24.0 * (5.0 + 4.0 * w.rng.uniform()); }
    // atividade estelar -> tempestade geomagnética
    if (w.scales.state().flareActivity > 0.8 && !nearSameEvent(w, WeatherEventType::TempestadeGeomagnetica, n / 2.0, n / 2.0, n))
        spawn(w, WeatherEventType::TempestadeGeomagnetica, n / 2.0, n / 2.0, 5.0 + 4.0 * w.scales.state().flareActivity);
    // bólidos: taxa ~ 1e-4 por hora sobre a região
    if (w.rng.chance(1e-4)) {
        // sorteios sequenciados explicitamente: a ordem de avaliação de argumentos não é especificada em C++
        // (GCC e Clang diferem) e quebraria o determinismo entre compiladores.
        const double mx = w.rng.below(static_cast<std::uint32_t>(n)), my = w.rng.below(static_cast<std::uint32_t>(n));
        const double md = 0.1 + 5.0 * w.rng.uniform();
        spawn(w, WeatherEventType::Meteoro, mx, my, md);
    }
}

} // namespace

WeatherEvent& World::forceEvent(WeatherEventType t, double x, double y, double intensity) {
    return spawn(*this, t, clampSafe(x, 0, n_ - 1), clampSafe(y, 0, n_ - 1), intensity);
}

void applyWeatherEvent(World& w, WeatherEvent& e, double dt) {
    const double hrs = dt / 3600.0;
    const double dx = w.cfg.cellSizeM;
    auto& g = w.climate;
    switch (e.type) {
        case WeatherEventType::Tempestade: {
            const double cape = e.intensity;
            const double top = clampSafe(8.0 + cape / 500.0, 6.0, 17.0);
            const double flashes = lightningFlashRate(top) * 60.0 * hrs;     // por hora
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double d) {
                forcedAscent(c, 1.5e-3 * (1.0 - d / (e.radiusCells + 1)));
                c.nitrate += 2e-8 * flashes;                                   // NOx de raios
                harmAt(w, x, y, 0.0005 * flashes / 50.0, "raio", true);
            });
            const int ign = static_cast<int>(std::min(5.0, flashes * 0.002));
            for (int k = 0; k <= ign; ++k) {
                const int x = std::clamp(static_cast<int>(e.x + w.rng.uniform(-e.radiusCells, e.radiusCells)), 0, w.side() - 1);
                const int y = std::clamp(static_cast<int>(e.y + w.rng.uniform(-e.radiusCells, e.radiusCells)), 0, w.side() - 1);
                Cell& c = w.cell(x, y);
                const double dry = clampSafe(1.0 - c.soilMoisture / 0.25, 0.0, 1.0);
                if (!isWater(c.terrain) && c.precipMmH < 2.0 && w.rng.chance(0.05 * dry * std::min(1.0, (c.litter + c.biomass) / 10.0))) {
                    c.fire = std::max(c.fire, 0.3);
                    if (!nearSameEvent(w, WeatherEventType::Incendio, x, y, 2)) spawn(w, WeatherEventType::Incendio, x, y, 0.3);
                }
            }
            break;
        }
        case WeatherEventType::Granizo: {
            const double D = e.intensity;
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double) {
                c.weather = CellWeather::Granizo;
                hitVegetation(c, 0.004 * D * D);
                c.herbs *= 1.0 - clampSafe(0.08 * D, 0.0, 0.9);
                hitFauna(c, {Taxon::Lepidoptero, Taxon::Himenoptero, Taxon::Ortoptero, Taxon::AveFrugivora, Taxon::Odonato}, 0.02 * D);
                damageStructure(w, c, 8.0 * D, 0, 0, 0);
                harmAt(w, x, y, 0.004 * D * D, "granizo", true);
            });
            break;
        }
        case WeatherEventType::Tornado:
        case WeatherEventType::TrombaDaguaMarinha:
        case WeatherEventType::Microexplosao: {
            const int x = std::clamp(static_cast<int>(std::lround(e.x)), 0, w.side() - 1);
            const int y = std::clamp(static_cast<int>(std::lround(e.y)), 0, w.side() - 1);
            Cell& c = w.cell(x, y);
            if (e.type == WeatherEventType::TrombaDaguaMarinha) {
                if (!isWater(c.terrain)) { e.type = WeatherEventType::Tornado; e.scale = enhancedFujita(e.intensity); w.log(LogKind::Evento, 0, "Tromba d'água tocou a terra e virou tornado"); }
                else {
                    const double lifted = c.fauna[static_cast<std::size_t>(Taxon::Peixe)] * 0.1;
                    c.fauna[static_cast<std::size_t>(Taxon::Peixe)] -= lifted;
                    const int dxn = std::clamp(x + (e.vx > 0 ? 1 : -1), 0, w.side() - 1);
                    if (lifted > 0.01) { w.cell(dxn, y).fruit += 50.0 * lifted; w.log(LogKind::Evento, 0, "Chuva de peixes após tromba d'água"); }
                    break;
                }
            }
            const double pathFrac = (e.type == WeatherEventType::Microexplosao) ? 0.6 : clampSafe(400.0 / dx, 0.02, 1.0);
            const double V = e.intensity;
            hitVegetation(c, pathFrac * smoothstep(25.0, 90.0, V));
            hitFauna(c, {Taxon::AveFrugivora, Taxon::Primata, Taxon::Quiroptero, Taxon::Lepidoptero}, pathFrac * 0.5);
            damageStructure(w, c, V * (0.5 + 0.5 * pathFrac), 0, 0, 0);
            harmAt(w, x, y, pathFrac * smoothstep(30.0, 90.0, V), e.type == WeatherEventType::Tornado ? "tornado" : "microexplosao", true);
            // anel externo (Rankine): r = 1 célula
            forCells(w, e.x, e.y, 1.5, [&](Cell& o, int, int, double d) {
                if (d < 0.5) return;
                const double vr = rankineWind(V, 300.0, d * dx) + girassol::dm::hypot(o.u, o.v);
                damageStructure(w, o, vr, 0, 0, 0);
            });
            e.intensity *= 0.85;   // decaimento ao longo do ciclo de vida
            break;
        }
        case WeatherEventType::CabecaDagua: {
            int x = std::clamp(static_cast<int>(e.x), 0, w.side() - 1), y = std::clamp(static_cast<int>(e.y), 0, w.side() - 1);
            double pulse = e.intensity * 3.0;
            for (int k = 0; k < 8 && pulse > 5.0; ++k) {
                Cell& c = w.cell(x, y);
                c.surfaceWaterMm += pulse;
                harmAt(w, x, y, smoothstep(100.0, 800.0, pulse) * 0.6, "cabeça d'água", false);
                damageStructure(w, c, 0, 0, pulse * 2.0, 0);
                hitFauna(c, {Taxon::Anfibio, Taxon::Crustaceo, Taxon::Anelideo}, 0.05);
                int bx = x, by = y; float be = c.elevation;
                for (int dy = -1; dy <= 1; ++dy) for (int dd = -1; dd <= 1; ++dd)
                    if (w.inBounds(x + dd, y + dy) && w.cell(x + dd, y + dy).elevation < be) { be = w.cell(x + dd, y + dy).elevation; bx = x + dd; by = y + dy; }
                if (bx == x && by == y) break;
                x = bx; y = by; pulse *= 0.8;
            }
            e.intensity *= 0.5;
            break;
        }
        case WeatherEventType::Furacao: {
            const int cx = std::clamp(static_cast<int>(e.x), 0, w.side() - 1), cy = std::clamp(static_cast<int>(e.y), 0, w.side() - 1);
            const Cell& cc = w.cell(cx, cy);
            if (cc.terrain == Terrain::Ocean && cc.T > kT0 + 26.0) {
                const double vpi = potentialIntensity(cc.T + 1.0, cc.T - 1.0, cc.q, cc.p);
                e.intensity += (vpi - e.intensity) * (1.0 - girassol::dm::exp(-hrs / 36.0));
            } else if (cc.terrain == Terrain::Ocean) {
                e.intensity *= girassol::dm::exp(-hrs / 48.0);
            } else {
                const double vb = 13.6;                                   // Kaplan & DeMaria (1995)
                e.intensity = vb + (e.intensity - vb) * girassol::dm::exp(-0.095 * hrs);
            }
            e.scale = saffirSimpson(e.intensity);
            const double rm = 30000.0;
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double d) {
                const double r = std::max(1.0, d * dx);
                const double V = hollandWind(e.intensity, rm, r, 1.5);
                forcedAscent(c, 2e-3 * smoothstep(0.0, 40.0, V));
                c.p -= 1.2 * girassol::dm::exp(1.0) * e.intensity * e.intensity / 1.5 * girassol::dm::exp(-r / (3 * rm)) * 0.1;
                if (coastal(w, x, y)) c.surfaceWaterMm += 1000.0 * 0.0015 * V * V / (1.0 + r / rm) * hrs;   // maré de tempestade
                hitVegetation(c, 0.15 * smoothstep(30.0, 75.0, V) * hrs);
                hitFauna(c, {Taxon::AveFrugivora, Taxon::AveRapina, Taxon::Quiroptero, Taxon::Lepidoptero, Taxon::Himenoptero}, 0.05 * smoothstep(30.0, 70.0, V));
                damageStructure(w, c, V, 0, c.surfaceWaterMm, 0);
                harmAt(w, x, y, 0.3 * smoothstep(35.0, 75.0, V), "furacão", true);
            });
            if (e.intensity < 15.0) e.durationHours = e.ageHours;   // dissipou
            break;
        }
        case WeatherEventType::CicloneExtratropical: {
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double d) {
                const double V = e.intensity * girassol::dm::exp(-d / e.radiusCells);
                forcedAscent(c, 6e-4); c.T -= 0.2 * hrs;
                if (coastal(w, x, y)) c.surfaceWaterMm += 0.8 * V * V * hrs;        // ressaca
                damageStructure(w, c, V, 0, c.surfaceWaterMm, 0);
                hitVegetation(c, 0.01 * smoothstep(20.0, 40.0, V));
                harmAt(w, x, y, 0.05 * smoothstep(22.0, 40.0, V), "ciclone extratropical", true);
            });
            break;
        }
        case WeatherEventType::FrenteFria: {
            const int band = static_cast<int>(std::lround(e.y));
            for (int y = std::max(0, band - 1); y <= std::min(w.side() - 1, band + 1); ++y)
                for (int x = 0; x < w.side(); ++x) {
                    Cell& c = w.cell(x, y);
                    forcedAscent(c, 1.0e-3);
                    c.T -= e.intensity / 3.0;   // advecção fria pós-frontal (≈ 2I/3 K por linha)
                    c.v -= 3.0;   // giro do vento para sul
                }
            break;
        }
        case WeatherEventType::Terremoto: {
            if (e.ageHours > 0) break;
            const double M = e.intensity;
            const int ex = std::clamp(static_cast<int>(std::lround(e.x)), 0, w.side() - 1), ey = std::clamp(static_cast<int>(std::lround(e.y)), 0, w.side() - 1);
            const bool offshore = w.cell(ex, ey).terrain == Terrain::Ocean;   // índice saturado: réplicas podem cair fora da grade
            forCells(w, e.x, e.y, w.side() * 2.0, [&](Cell& c, int x, int y, double d) {
                const double I = mercalliIntensity(M, d * dx / 1000.0, 10.0);
                damageStructure(w, c, 0, I, 0, 0);
                // risco maior dentro de casas rígidas de taipa (colapso), menor em ocas
                double risk = 0.0;
                for (const auto& z : w.citizens) if (z.alive && z.x == x && z.y == y) { risk = 1.0; break; }
                if (risk > 0) harmAt(w, x, y, 0.1 * smoothstep(6.0, 10.0, I), "terremoto", false, 0.25 * smoothstep(6.5, 9.5, I));
                if (I > 6.0 && c.slopeDeg > 15.0 && slopeFactorOfSafety(c.slopeDeg, (c.soilMoisture - 0.1) / 0.35) < 1.4 && w.rng.chance(0.3))
                    spawn(w, WeatherEventType::Deslizamento, x, y, 0.9);
                hitFauna(c, {Taxon::Anelideo, Taxon::Isoptero}, 0.02 * smoothstep(6.0, 10.0, I));
            });
            if (offshore && M >= 7.0) spawn(w, WeatherEventType::Tsunami, e.x, e.y, tsunamiHeight(M, 50.0));
            // réplicas: lei de Omori + lei de Båth (M_max réplica = M − 1.2)
            if (M >= 5.0) for (int k = 1; k <= 3; ++k) if (w.rng.chance(1.0 / (0.05 + k))) {
                const double ax = e.x + w.rng.uniform(-1, 1);
                const double ay = e.y + w.rng.uniform(-1, 1);
                const double am = std::max(3.0, M - 1.2 - 0.5 * k * w.rng.uniform());
                WeatherEvent& a = spawn(w, WeatherEventType::Terremoto, ax, ay, am);
                a.ageHours = -k;   // atrasos: aplica nas horas seguintes
            }
            break;
        }
        case WeatherEventType::Tsunami: {
            if (e.ageHours > 0) break;
            const int n = w.side();
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x) {
                    Cell& c = w.cell(x, y);
                    if (isWater(c.terrain)) continue;
                    int dist = 99;
                    for (int r = 1; r <= 3 && dist == 99; ++r)
                        for (int dy = -r; dy <= r; ++dy) for (int dd = -r; dd <= r; ++dd)
                            if (w.inBounds(x + dd, y + dy) && w.cell(x + dd, y + dy).terrain == Terrain::Ocean) dist = std::min(dist, r);
                    if (dist == 99) continue;
                    const double runup = std::max(0.0, e.intensity * girassol::dm::exp(-(dist - 1)) - c.elevation * 0.1);
                    if (runup <= 0) continue;
                    c.surfaceWaterMm += runup * 1000.0;
                    hitVegetation(c, 0.4 * smoothstep(0.5, 4.0, runup));
                    c.soilPh = std::min(8.5, c.soilPh + 0.3);   // intrusão salina
                    damageStructure(w, c, 0, 0, runup * 1000.0, 0);
                    harmAt(w, x, y, 0.8 * smoothstep(0.3, 3.0, runup), "tsunami", false);
                }
            break;
        }
        case WeatherEventType::ChuvaAcida: {
            const double pH = e.intensity;
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double d) {
                // carga ácida coerente com o pH alvo: [H+] ≈ 2[SO4^2-] + [NO3-]  ⇒  [SO4] ≈ 10^{-pH}/2
                c.sulfate = std::min(1e-3, std::max(c.sulfate, 0.5 * girassol::dm::pow(10.0, -pH)));
                forcedAscent(c, 1.0e-3 * (1.0 - d / (e.radiusCells + 1)));
                c.rainPh = std::min(c.rainPh, chem::rainPh(w.climate.co2ppm, c.sulfate, c.nitrate, c.T));
                const auto& tbl = taxonTable();
                for (int i = 0; i < kTaxa; ++i) if (pH < tbl[static_cast<std::size_t>(i)].phMin)
                    c.fauna[static_cast<std::size_t>(i)] *= 1.0 - clampSafe(0.02 * (tbl[static_cast<std::size_t>(i)].phMin - pH), 0.0, 0.2);
                hitVegetation(c, 0.002 * std::max(0.0, 5.0 - pH));
                c.herbs *= 1.0 - 0.01 * std::max(0.0, 5.0 - pH);
                harmAt(w, x, y, 0.003 * std::max(0.0, 5.0 - pH), "chuva ácida", true);
            });
            break;
        }
        case WeatherEventType::Nevasca:
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double) {
                // a nevasca é consequência do frio (não o impõe): apenas sensação térmica e acúmulo pelo vento
                damageStructure(w, c, e.intensity, 0, 0, 0);
                harmAt(w, x, y, 0.03, "hipotermia (nevasca)", true);
                hitFauna(c, {Taxon::Reptil, Taxon::Anfibio, Taxon::Lepidoptero}, 0.03);
            });
            break;
        case WeatherEventType::Geada:
            forCells(w, e.x, e.y, w.side() * 2.0, [&](Cell& c, int, int, double) {
                if (c.T < kT0 + 1.0 && !isWater(c.terrain)) {
                    c.herbs *= 0.85; c.fruit *= 0.7;
                    hitFauna(c, {Taxon::Lepidoptero, Taxon::Ortoptero, Taxon::Diptero, Taxon::Hemiptero}, 0.08);
                }
            });
            break;
        case WeatherEventType::Neblina:
        case WeatherEventType::TempestadeGeomagnetica:
        case WeatherEventType::ArcoIris:
            // Efeitos perceptivos (visibilidade/curiosidade) aplicados em citizens.cpp
            break;
        case WeatherEventType::Seca:
            for (auto& c : w.cells_) if (!isWater(c.terrain) && c.dryDays > 10) {
                hitVegetation(c, 0.0005 * hrs);
                hitFauna(c, {Taxon::Anfibio, Taxon::Molusco, Taxon::Anelideo}, 0.002);
                if (c.terrain == Terrain::River) c.surfaceWaterMm *= 0.98;
            }
            if (e.ageHours > 24 && w.climate.meanRh > 0.75) e.durationHours = e.ageHours;
            break;
        case WeatherEventType::OndaDeCalor:
            for (auto& c : w.cells_) if (c.heatDays > 0 && c.T < c.tMean30d + 8.0) c.T += 0.05 * hrs;   // anomalia limitada (bloqueio)
            break;
        case WeatherEventType::OndaDeFrio:
            for (auto& c : w.cells_) if (c.coldDays > 0 && c.T > c.tMean30d - 8.0) c.T -= 0.05 * hrs;  // anomalia limitada
            break;
        case WeatherEventType::Enchente:
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double) {
                if (isWater(c.terrain)) return;
                const double depth = c.surfaceWaterMm;
                c.waterPathogen = clampSafe(c.waterPathogen + 0.02 * smoothstep(100.0, 600.0, depth), 0.0, 1.0); // cólera/leptospirose
                c.litter *= 0.98;
                damageStructure(w, c, 0, 0, depth, 0);
                harmAt(w, x, y, 0.15 * smoothstep(300.0, 1500.0, depth), "afogamento (enchente)", true);
                hitFauna(c, {Taxon::Anelideo, Taxon::Isoptero, Taxon::Aracnideo}, 0.01);
            });
            break;
        case WeatherEventType::Deslizamento: {
            const int x = std::clamp(static_cast<int>(e.x), 0, w.side() - 1), y = std::clamp(static_cast<int>(e.y), 0, w.side() - 1);
            Cell& c = w.cell(x, y);
            if (e.ageHours == 0) {
                hitVegetation(c, 0.6);
                damageStructure(w, c, 0, 12.0, 0, 0);
                harmAt(w, x, y, 0.9, "deslizamento de terra", false);
                c.elevation -= 3.0f; c.slopeDeg *= 0.7f; c.soilMoisture = 0.2;
            }
            break;
        }
        case WeatherEventType::Incendio: {
            double total = 0.0;
            forCells(w, e.x, e.y, e.radiusCells + 2, [&](Cell& c, int x, int y, double) {
                if (c.fire <= 0) return;
                if (c.precipMmH > 2.0 || isWater(c.terrain)) { c.fire *= 0.3; if (c.fire < 0.02) c.fire = 0; return; }
                const double fuel = c.biomass + c.litter;
                if (fuel < 0.3) { c.fire = 0; return; }
                const double burnB = c.biomass * 0.12 * c.fire * hrs, burnL = c.litter * 0.35 * c.fire * hrs;
                c.biomass -= burnB; c.litter -= burnL;
                c.nitrogen += 0.02 * (burnB + burnL);                              // cinzas
                c.aerosolAod += 0.03 * c.fire; c.nitrate += 1e-7 * c.fire;
                g.co2ppm += 1e-6 * (burnB + burnL) * w.cfg.cellSizeM * w.cfg.cellSizeM * 1e-9; // kg C -> ppm (escala regional)
                c.fire = clampSafe(c.fire + 0.1 * (clampSafe(1.0 - c.soilMoisture / 0.3, 0.0, 1.0) - 0.4), 0.0, 1.0);
                hitFauna(c, {Taxon::Reptil, Taxon::Anfibio, Taxon::Anelideo, Taxon::Isoptero, Taxon::Coleoptero, Taxon::Molusco}, 0.2 * c.fire);
                damageStructure(w, c, 0, 0, 0, c.fire);
                harmAt(w, x, y, 0.07 * c.fire, "queimaduras (incêndio)", true);
                // propagação (Rothermel simplificado: ROS ∝ (1 + φ_vento) · secura · combustível)
                for (int dy = -1; dy <= 1; ++dy) for (int dd = -1; dd <= 1; ++dd) {
                    if (!(dd || dy) || !w.inBounds(x + dd, y + dy)) continue;
                    Cell& o = w.cell(x + dd, y + dy);
                    if (o.fire > 0 || isWater(o.terrain)) continue;
                    const double align = (dd * c.u - dy * c.v) / (1.0 + girassol::dm::hypot(c.u, c.v));
                    const double dry = clampSafe(1.0 - o.soilMoisture / 0.3, 0.0, 1.0);
                    const double p = 0.12 * c.fire * dry * std::min(1.0, (o.biomass + o.litter) / 15.0) * (1.0 + std::max(0.0, align));
                    if (w.rng.chance(p)) o.fire = 0.25;
                }
                total += c.fire;
            });
            e.intensity = total;
            if (total < 0.02) e.durationHours = e.ageHours;
            break;
        }
        case WeatherEventType::TempestadeDeAreia:
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double) {
                c.aerosolAod = std::min(5.0, c.aerosolAod + 0.15);
                c.nitrogen *= 0.999;
                harmAt(w, x, y, 0.01, "doenca respiratoria (poeira)", true);
            });
            break;
        case WeatherEventType::ErupcaoVulcanica: {
            const double vei = e.intensity;
            const double so2 = girassol::dm::pow(10.0, vei - 3.0);                       // Tg SO2 (Pyle 2000, ordem de grandeza)
            forCells(w, e.x, e.y, 1.5, [&](Cell& c, int x, int y, double) {
                c.biomass = 0; c.litter = 0; c.herbs = 0; c.fire = 0;
                for (auto& f : c.fauna) f *= 0.2;
                damageStructure(w, c, 0, 0, 0, 1.0); damageStructure(w, c, 0, 12, 0, 1.0);
                harmAt(w, x, y, 1.0, "erupção vulcânica", false);
            });
            const int n = w.side();
            for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
                Cell& c = w.cell(x, y);
                const double d = girassol::dm::hypot(x - e.x, y - e.y) + 1.0;
                c.sulfate = std::min(1e-3, c.sulfate + 2e-6 * so2 / d);
                c.aerosolAod = std::min(5.0, c.aerosolAod + 0.05 * vei / d);
                if (d < 6) harmAt(w, x, y, 0.02 * vei / d, "cinzas vulcânicas", true);
            }
            g.co2ppm += 0.002 * so2;
            break;
        }
        case WeatherEventType::Vendaval:
            forCells(w, e.x, e.y, e.radiusCells, [&](Cell& c, int x, int y, double) {
                damageStructure(w, c, e.intensity, 0, 0, 0);
                hitVegetation(c, 0.005 * smoothstep(17.0, 32.0, e.intensity));
                harmAt(w, x, y, 0.01 * smoothstep(17.0, 32.0, e.intensity), "queda de galhos (vendaval)", true);
            });
            break;
        case WeatherEventType::Meteoro:
            if (e.ageHours == 0 && e.intensity > 4.5) {
                const int x = std::clamp(static_cast<int>(e.x), 0, w.side() - 1), y = std::clamp(static_cast<int>(e.y), 0, w.side() - 1);
                Cell& c = w.cell(x, y);
                hitVegetation(c, 0.5); c.fire = 0.5;
                damageStructure(w, c, 80, 9, 0, 0.5);
                harmAt(w, x, y, 0.7, "impacto de meteorito", false);
                w.log(LogKind::Astro, 0, "Fragmento de meteorito atingiu o solo");
            }
            break;
        case WeatherEventType::Count: break;
    }
}

void stepWeatherEvents(World& w, double dt) {
    if (w.tick() % 24 == 0) updateDailyCounters(w);
    detect(w);
    for (std::size_t i = 0; i < w.events.size(); ++i) {
        WeatherEvent& e = w.events[i];
        if (!e.active) continue;
        if (e.ageHours >= 0) {
            // aplica sobre uma cópia: eventos em cascata (terremoto → tsunami/deslizamento) chamam spawn(),
            // que pode realocar w.events e invalidar referências (use-after-free detectado pelo ASan).
            WeatherEvent local = e;
            applyWeatherEvent(w, local, dt);
            w.events[i] = local;
            WeatherEvent& ee = w.events[i];
            ee.x += ee.vx * dt / 3600.0; ee.y += ee.vy * dt / 3600.0;
            if (ee.x < -2 || ee.y < -2 || ee.x > w.side() + 1 || ee.y > w.side() + 1) ee.active = false;
        }
        WeatherEvent& ee = w.events[i];
        ee.ageHours++;
        if (ee.ageHours >= ee.durationHours) ee.active = false;
    }
    std::erase_if(w.events, [](const WeatherEvent& e) { return !e.active; });
}

} // namespace girassol
