// Projeto Girassol v3.1.0 — Lote 2: integração de todos os subsistemas em conjunto (clima + hidrologia +
// fauna/insetos + patógenos + fome/sede/curiosidade/imunidade + casas por etapas + armas/remédios +
// caça em etapas + namoro + voz/LIBRAS) com eventos extremos forçados, invariantes e determinismo.
#include "girassol/engine.hpp"
#include "girassol/lifesystems.hpp"
#include "test_util.hpp"

#include <filesystem>
#include <unistd.h>

using namespace girassol;

namespace {
bool jsonBalanced(const std::string& s) {
    int depth = 0; bool str = false, esc = false;
    for (char c : s) {
        if (str) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') str = false; continue; }
        if (c == '"') str = true; else if (c == '{' || c == '[') ++depth; else if (c == '}' || c == ']') { if (--depth < 0) return false; }
    }
    return depth == 0 && !str;
}
} // namespace

TEST(lote2_tudo_junto_com_extremos) {
    World w(tu::smallCfg(2026, 28));
    for (auto& z : w.citizens) z.knowledge |= TechOca | TechFogo | TechErvas | TechLanca | TechPedra;
    const WeatherEventType extremos[] = {WeatherEventType::Furacao, WeatherEventType::Tornado, WeatherEventType::Terremoto,
        WeatherEventType::TrombaDaguaMarinha, WeatherEventType::Granizo, WeatherEventType::ChuvaAcida, WeatherEventType::Enchente,
        WeatherEventType::Incendio, WeatherEventType::CabecaDagua, WeatherEventType::Vendaval};
    int k = 0;
    long stagesTotal = 0, craftedTotal = 0;
    for (int d = 0; d < 150; ++d) {
        if (d % 12 == 5) {
            const auto t = extremos[static_cast<std::size_t>(k++ % 10)];
            const double cx = w.side() / 2.0 + static_cast<double>((k * 7) % 9) - 4.0;
            (void)w.forceEvent(t, cx, cx, t == WeatherEventType::Terremoto ? 6.4 : 45.0);
        }
        w.onDayEnd = [&](World& ww, const DailySummary&) { stagesTotal += static_cast<long>(ww.huntStagesToday.size()); craftedTotal += static_cast<long>(ww.craftedToday.size()); };
        w.stepN(24);
        CHECK_MSG(tu::checkInvariants(w) == 0, "dia " + std::to_string(d));
        for (const auto& z : w.citizens) if (z.alive) {
            CHECK(z.mood >= 0 && z.mood <= 1 && z.wound >= 0 && z.wound <= 1 && z.woundLoad >= 0 && z.woundLoad <= 1);
            CHECK(z.weaponDurability >= -1e-9 && z.hideKg >= 0 && z.boneKg >= 0);
            for (const auto& f : z.inf) CHECK(f.load >= 0.f && f.load <= 1.f && f.effector >= 0.f && f.effector <= 1.f && std::isfinite(f.drug));
        }
        for (const auto& s : w.structures) {
            CHECK(s.integrity >= 0 && s.integrity <= 1 && std::isfinite(s.indoorT) && s.indoorT > 200 && s.indoorT < 345);
            CHECK(s.progress >= 0 && s.progress <= 1);
            CHECK((s.stage == BuildStage::Ocupada) == (s.progress == 1.0) || s.destroyed);
        }
        for (double r : w.resistance) CHECK(r >= 0 && r <= 0.95);
        if (w.population() == 0) break;
    }
    std::printf("    lote2: pop=%d estruturas=%zu etapas-caca=%ld itens=%ld refund=%d\n", w.population(), w.structures.size(), stagesTotal, craftedTotal, w.refoundations);
    CHECK(stagesTotal > 0);
    const std::string js = w.snapshotJson(64, 40);
    CHECK(jsonBalanced(js));
    for (const char* key : {"\"humor\"", "\"sintomas\"", "\"estagioCasa\"", "\"statusAfetivo\"", "\"estruturasLista\"", "\"resistencia\"",
                            "\"percepcao\"", "\"relacoes\"", "\"itensHoje\"", "\"etapasHoje\""})
        CHECK_MSG(js.find(key) != std::string::npos, key);
    for (const auto& z : w.citizens) if (z.alive) { const auto d = w.citizenDetailJson(z.id); CHECK(jsonBalanced(d) && d.find("\"vinculos\"") != std::string::npos); break; }
    CHECK(w.citizenDetailJson(99999999) == "{}");
}

TEST(lote2_determinismo_com_todos_os_sistemas) {
    auto run = [](std::uint64_t seed) {
        World w(tu::smallCfg(seed, 20));
        (void)w.forceEvent(WeatherEventType::Tornado, 10, 10, 60);
        w.stepN(24 * 40);
        return w.stateHash();
    };
    CHECK(run(7) == run(7));
    CHECK(run(7) != run(8));
}

TEST(lote2_engine_relogio_continuo_e_flush) {
    const auto dir = std::filesystem::temp_directory_path() / ("girassol_l2_" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    {
        DeviceProfile d; d.totalRamBytes = 2ULL << 30; d.availRamBytes = 1ULL << 30; d.bigCores = 2;
        Engine e(5, d);
        // Este teste valida a persistência de cidadãos explicitamente fundados; a configuração
        // de produção do Engine é vazia por padrão desde o Lote 4.
        e.worldUnsafe().cfg.foundingCitizens = 2;
        e.worldUnsafe().foundSettlement();
        CHECK(e.worldUnsafe().population() == 2);
        e.openDatabase((dir / "m.db").string());
        CHECK(e.timeScale() == 60.0);
        CHECK(e.catchUp(30.0, 100) == 0);          // 30 s reais × 60 = 0.5 h: acumula
        CHECK(e.catchUp(30.0, 100) == 1);          // completa 1 h
        CHECK(e.catchUp(-5.0, 100) == 0);
        CHECK(e.catchUp(std::nan(""), 100) == 0);
        e.setTimeScale(3600.0);
        CHECK(e.catchUp(10.0, 100) == 10);
        CHECK(e.catchUp(1e9, 48) == 48);           // limite por chamada (não trava a UI)
        e.setTimeScale(1e9); CHECK(e.timeScale() == 3600.0);
        e.setTimeScale(0.0); CHECK(e.timeScale() == 1.0);
        e.flush();
        const auto js = e.citizenDetailJson(1);
        CHECK(js == "{}" || js.find("\"nome\"") != std::string::npos);
    }
    {
        Database db((dir / "m.db").string());
        CHECK(db.countRows("snapshots") == 1);
        CHECK(db.countRows("citizens") >= 2);
        const auto s = db.latestSnapshot();
        CHECK(s && s->front() == '{');
    }
    std::error_code ec; std::filesystem::remove_all(dir, ec);
}
