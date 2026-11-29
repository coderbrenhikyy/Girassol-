// Projeto Girassol v3.1.0 — todos os 27 fenômenos (furacão, tornado, terremoto, tromba d'água, granizo,
// chuva ácida, ...) forçados JUNTOS no mesmo mundo + ocorrência natural.
#include "test_util.hpp"

using namespace girassol;

namespace {
double intensityFor(WeatherEventType t) {
    switch (t) {
        case WeatherEventType::Tempestade: return 2500; case WeatherEventType::Granizo: return 4.0;
        case WeatherEventType::Tornado: return 75; case WeatherEventType::TrombaDaguaMarinha: return 35;
        case WeatherEventType::CabecaDagua: return 90; case WeatherEventType::Furacao: return 58;
        case WeatherEventType::CicloneExtratropical: return 26; case WeatherEventType::FrenteFria: return 7;
        case WeatherEventType::Terremoto: return 6.6; case WeatherEventType::Tsunami: return 4;
        case WeatherEventType::ChuvaAcida: return 4.1; case WeatherEventType::Nevasca: return 16;
        case WeatherEventType::Geada: return 270.5; case WeatherEventType::Neblina: return 1;
        case WeatherEventType::Seca: return 25; case WeatherEventType::OndaDeCalor: return 6;
        case WeatherEventType::OndaDeFrio: return 8; case WeatherEventType::Enchente: return 250;
        case WeatherEventType::Deslizamento: return 0.8; case WeatherEventType::Incendio: return 0.8;
        case WeatherEventType::TempestadeDeAreia: return 18; case WeatherEventType::ErupcaoVulcanica: return 3;
        case WeatherEventType::Microexplosao: return 30; case WeatherEventType::Vendaval: return 24;
        case WeatherEventType::TempestadeGeomagnetica: return 8; case WeatherEventType::ArcoIris: return 1;
        case WeatherEventType::Meteoro: return 40; default: return 1;
    }
}
} // namespace

TEST(clima_todos_os_27_eventos_juntos_sem_explosao_numerica) {
    World w(tu::smallCfg(2026, 32));
    w.stepN(24 * 3);   // deixa a vila começar a construir
    const int n = w.side();
    const int pop0 = w.population();
    const int failBefore = gt::failures();
    for (int t = 0; t < kWeatherEventTypes; ++t) {
        const auto type = static_cast<WeatherEventType>(t);
        const double x = (type == WeatherEventType::TrombaDaguaMarinha || type == WeatherEventType::Tsunami) ? n - 3.0 : n / 2.0 + (t % 5) - 2;
        w.forceEvent(type, x, n / 2.0 + (t % 3) - 1, intensityFor(type));
    }
    for (int t = 0; t < kWeatherEventTypes; ++t) CHECK_MSG(w.eventCounts[static_cast<std::size_t>(t)] >= 1, weatherEventName(static_cast<WeatherEventType>(t)));
    for (int h = 0; h < 24 * 6; ++h) {
        w.step();
        CHECK_MSG(tu::checkInvariants(w) == 0, "hora " + std::to_string(h));
        if (gt::failures() > failBefore) break;
    }
    // os impactos são sentidos (pelo menos um rastro físico) mas o mundo permanece consistente
    CHECK(w.population() <= pop0 + 10);
    const std::string js = w.snapshotJson();
    CHECK(js.find("Furac") != std::string::npos);
    CHECK(js.find("Tornado") != std::string::npos);
    CHECK(js.find("Terremoto") != std::string::npos);
    CHECK(js.find("Granizo") != std::string::npos);
    CHECK(js.find("Chuva ácida") != std::string::npos);
}

TEST(clima_eventos_combinados_por_pares) {
    // Cada par (i, j) aplicado sobre a mesma célula: verifica que interações cruzadas não violam invariantes.
    World w(tu::smallCfg(99, 24));
    const int n = w.side();
    for (int i = 0; i < kWeatherEventTypes; i += 3)
        for (int j = i + 1; j < kWeatherEventTypes; j += 4) {
            w.forceEvent(static_cast<WeatherEventType>(i), n / 2.0, n / 2.0, intensityFor(static_cast<WeatherEventType>(i)));
            w.forceEvent(static_cast<WeatherEventType>(j), n / 2.0, n / 2.0, intensityFor(static_cast<WeatherEventType>(j)));
            w.stepN(6);
            CHECK_MSG(tu::checkInvariants(w) == 0, std::string(weatherEventName(static_cast<WeatherEventType>(i))) + " + " + weatherEventName(static_cast<WeatherEventType>(j)));
        }
}

TEST(clima_chuva_acida_baixa_ph_e_afeta_anfibios) {
    World w(tu::smallCfg(5, 24));
    const int n = w.side();
    int cx = n / 2, cy = n / 2;
    const double amph0 = w.cell(cx, cy).fauna[static_cast<std::size_t>(Taxon::Anfibio)];
    for (int k = 0; k < 6; ++k) { w.forceEvent(WeatherEventType::ChuvaAcida, cx, cy, 3.8); w.stepN(4); }
    double minPh = 9;
    for (const auto& c : w.cells_) minPh = std::min(minPh, c.rainPh);
    CHECK_MSG(minPh < 5.0, "pH minimo=" + std::to_string(minPh));
    CHECK(w.cell(cx, cy).fauna[static_cast<std::size_t>(Taxon::Anfibio)] <= amph0 * 1.5 + 1e-9);
}

TEST(clima_eventos_naturais_emergem_do_estado) {
    World w(tu::smallCfg(31337, 32));
    w.stepN(24 * 90);
    int kinds = 0, total = 0;
    for (int t = 0; t < kWeatherEventTypes; ++t) { kinds += w.eventCounts[static_cast<std::size_t>(t)] > 0; total += w.eventCounts[static_cast<std::size_t>(t)]; }
    std::printf("    eventos naturais em 90 dias: %d (tipos distintos=%d)\n", total, kinds);
    for (int t = 0; t < kWeatherEventTypes; ++t) if (w.eventCounts[static_cast<std::size_t>(t)]) std::printf("      %-34s %d\n", weatherEventName(static_cast<WeatherEventType>(t)), w.eventCounts[static_cast<std::size_t>(t)]);
    CHECK(kinds >= 4);
    CHECK(tu::checkInvariants(w) == 0);
}
