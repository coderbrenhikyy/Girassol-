// Projeto Girassol v3.1.0 — perception.cpp (Lote 2)
// Percepção acessível de perigos: audição (trovão, vento, rugido), visão (dia/noite, neblina, clarões de raio,
// fogo e erupção), tato/vibração (terremoto) e propagação social por voz, LIBRAS e toque. Cidadãos surdos
// recebem alertas por visão/tato/LIBRAS; cidadãos mudos alertam por sinais e toque (sem canal vocal).
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"

namespace girassol {

const char* channelName(Channel c) noexcept {
    static const char* k[] = {"nenhum", "audição", "visão", "tato/vibração", "voz de alerta", "LIBRAS/sinais"};
    const auto i = static_cast<int>(c); return (i >= 0 && i < static_cast<int>(Channel::Count)) ? k[i] : "?";
}

bool isDangerous(WeatherEventType t) noexcept {
    switch (t) {
        case WeatherEventType::Tempestade: case WeatherEventType::Granizo: case WeatherEventType::Tornado: case WeatherEventType::Furacao:
        case WeatherEventType::CicloneExtratropical: case WeatherEventType::Nevasca: case WeatherEventType::Vendaval: case WeatherEventType::TempestadeDeAreia:
        case WeatherEventType::ErupcaoVulcanica: case WeatherEventType::Incendio: case WeatherEventType::Enchente: case WeatherEventType::Tsunami:
        case WeatherEventType::CabecaDagua: case WeatherEventType::ChuvaAcida: case WeatherEventType::Microexplosao: case WeatherEventType::Terremoto:
        case WeatherEventType::Deslizamento: case WeatherEventType::TrombaDaguaMarinha:
            return true;
        default: return false;
    }
}

namespace {
bool loud(WeatherEventType t) noexcept {
    switch (t) {
        case WeatherEventType::Tempestade: case WeatherEventType::Granizo: case WeatherEventType::Tornado: case WeatherEventType::Furacao:
        case WeatherEventType::CicloneExtratropical: case WeatherEventType::Vendaval: case WeatherEventType::ErupcaoVulcanica: case WeatherEventType::Tsunami:
        case WeatherEventType::CabecaDagua: case WeatherEventType::Microexplosao: case WeatherEventType::Deslizamento: case WeatherEventType::Enchente:
        case WeatherEventType::TrombaDaguaMarinha:
            return true;
        default: return false;
    }
}
bool daylightAt(const World& w) { const double h = w.hourOfDay(); return h >= 6 && h < 18; }
} // namespace

Channel perceiveEvent(const World& w, const Citizen& z, const WeatherEvent& e) noexcept {
    if (!z.alive || !e.active) return Channel::Nenhum;
    const double d = girassol::dm::hypot(e.x - z.x, e.y - z.y);
    if (d <= e.radiusCells) return z.deaf ? Channel::Visual : Channel::Audio;   // dentro do evento: sempre percebe
    if (e.type == WeatherEventType::Terremoto && d <= e.radiusCells + 6.0) return Channel::Tatil;
    if (!z.deaf && loud(e.type) && d <= e.radiusCells + 4.0) return Channel::Audio;
    double extra = daylightAt(w) ? 3.0 : 1.0;
    if (e.type == WeatherEventType::Tempestade || e.type == WeatherEventType::Incendio) extra = std::max(extra, 4.0);   // raios e brilho do fogo
    if (e.type == WeatherEventType::ErupcaoVulcanica) extra = 6.0;
    if (w.cell(z.x, z.y).weather == CellWeather::Neblina) extra *= 0.5;
    if (d <= e.radiusCells + extra) return Channel::Visual;
    return Channel::Nenhum;
}

bool helpReaches(const Citizen& caller, const Citizen& listener, int dist, bool daylight) noexcept {
    const int signRange = daylight ? 2 : 1;
    if (caller.mute) return dist <= signRange || dist <= 1;           // sinais/gestos visíveis ou toque
    if (!listener.deaf) return dist <= 3;                             // chamado vocal
    return dist <= signRange;                                         // surdo vê o gesto de socorro
}

void propagateAlerts(World& w) {
    const bool day = daylightAt(w);
    for (auto& z : w.citizens) { z.alertEventId = -1; z.alertChannel = Channel::Nenhum; }
    // 1) percepção direta
    for (const auto& e : w.events) {
        if (!e.active || !isDangerous(e.type)) continue;
        for (auto& z : w.citizens) {
            if (!z.alive || z.alertEventId >= 0) continue;
            const Channel ch = perceiveEvent(w, z, e);
            if (ch != Channel::Nenhum) { z.alertEventId = static_cast<std::int64_t>(e.id); z.alertChannel = ch; }
        }
    }
    // 2) propagação social (duas ondas): voz → ouvintes; LIBRAS/toque → surdos e a partir de mudos
    for (int wave = 0; wave < 2; ++wave) {
        std::vector<std::pair<std::size_t, std::int64_t>> updates;
        for (std::size_t i = 0; i < w.citizens.size(); ++i) {
            const auto& s = w.citizens[i];
            if (!s.alive || s.alertEventId < 0 || s.ageYears < 4) continue;
            for (std::size_t j = 0; j < w.citizens.size(); ++j) {
                const auto& r = w.citizens[j];
                if (i == j || !r.alive || r.alertEventId >= 0) continue;
                const int d = std::max(std::abs(r.x - s.x), std::abs(r.y - s.y));
                Channel ch = Channel::Nenhum;
                const bool libras = (s.knowledge & TechLibras) && (r.knowledge & TechLibras);
                if (!s.mute && !r.deaf && d <= 3) ch = Channel::Social;
                else if (libras && d <= (day ? 2 : 1)) ch = Channel::Libras;
                else if (d <= 1) ch = libras ? Channel::Libras : Channel::Tatil;   // toque no ombro / gesto próximo
                if (ch != Channel::Nenhum) updates.push_back({j, s.alertEventId * 8 + static_cast<std::int64_t>(ch)});
            }
        }
        if (updates.empty()) break;
        for (const auto& [j, code] : updates) {
            auto& r = w.citizens[j];
            if (r.alertEventId >= 0) continue;
            r.alertEventId = code / 8; r.alertChannel = static_cast<Channel>(code % 8);
        }
    }
    // 3) estatística diária
    auto& st = w.perceptionToday;
    for (const auto& z : w.citizens) {
        if (!z.alive) continue;
        switch (z.alertChannel) {
            case Channel::Audio: st.audio++; break; case Channel::Visual: st.visual++; break; case Channel::Tatil: st.tactile++; break;
            case Channel::Social: st.social++; break; case Channel::Libras: st.libras++; break; default: break;
        }
        if (z.alertEventId < 0)
            for (const auto& e : w.events)
                if (e.active && isDangerous(e.type) && girassol::dm::hypot(e.x - z.x, e.y - z.y) <= e.radiusCells + 1.0) { st.missed++; break; }
    }
}

} // namespace girassol
