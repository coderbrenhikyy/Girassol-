// Projeto Girassol v3.1.0 — SQLite WAL: migrações, gravação diária transacional e round-trip.
#include "girassol/engine.hpp"
#include "girassol/persistence.hpp"
#include "test_util.hpp"

#include <cstdio>
#include <filesystem>
#include <unistd.h>

using namespace girassol;

TEST(sqlite_wal_migracoes_e_gravacao_diaria) {
    const auto dir = std::filesystem::temp_directory_path() / ("girassol_test_" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "mundo.db").string();
    {
        Database db(path, 4096);
        CHECK(db.journalMode() == "wal");
        CHECK(db.schemaVersion() == Database::kSchemaVersion);
        World w(tu::smallCfg(9, 16));
        w.onDayEnd = [&db](World& ww, const DailySummary& d) { db.saveDay(ww, d); };
        w.stepN(24 * 10);
        CHECK(db.countRows("daily_summaries") == 10);
        CHECK(db.countRows("climate_cells") == 10LL * 16 * 16);
        CHECK(db.countRows("vegetation") == 10LL * 16 * 16);
        CHECK(db.countRows("fauna") == 10LL * 16 * 16);
        CHECK(db.countRows("citizens") >= 2);
        CHECK(db.countRows("astro_scales") == 10);
        CHECK(db.countRows("history") > 0);
        CHECK(db.countRows("conversations") > 0);
        CHECK(db.countRows("relationships") > 0);
        bool threw = false;
        try { (void)db.countRows("citizens; DROP TABLE citizens"); } catch (const DbError&) { threw = true; }
        CHECK(threw);
        // rollover com população zerada fica registrado
        for (auto& z : w.citizens) if (z.alive) killCitizen(w, z, "teste");
        w.stepN(24);
        CHECK(db.countRows("rollover_log") == 1);
        db.checkpoint();
    }
    {
        Database db(path);   // reabertura: migração idempotente
        CHECK(db.schemaVersion() == Database::kSchemaVersion);
        const auto m = db.loadMeta();
        CHECK(m.has_value());
        if (m) { CHECK(m->seed == 9); CHECK(m->tick == 24 * 11); CHECK(m->gridSide == 16); CHECK(m->version == "3.1.0"); CHECK(m->refoundations == 1); }
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(engine_fachada_thread_safe_e_voz) {
    DeviceProfile d; d.totalRamBytes = 4ULL << 30; d.availRamBytes = 2ULL << 30; d.bigCores = 4;
    Engine e(77, d);
    CHECK(e.side() >= 16);
    CHECK(e.step(48) >= 0);
    CHECK(e.forceEvent(static_cast<int>(WeatherEventType::Furacao), 5, 5, 50));
    CHECK(!e.forceEvent(999, 0, 0, 1));
    CHECK(e.step(24) >= 0);
    const auto js = e.snapshotJson(8, 8);
    CHECK(js.front() == '{' && js.back() == '}');
    CHECK(e.mapLayers().size() == static_cast<std::size_t>(e.side() * e.side() * 8));
    const auto pcm = e.synthesize(1, "Bom dia, vamos pescar?", 16000);
    CHECK(pcm.empty() || pcm.size() > 1000);
    CHECK(e.synthesize(999999, "x", 16000).empty());
    e.trim(TrimLevel::RunningCritical);
    std::string err;
    CHECK(!e.setLlmModel("/caminho/inexistente.gguf", 512, 2, &err));   // sem modelo -> fallback
    CHECK(e.step(24) >= 0);
    CHECK(Engine::planJson(e.plan()).find("\"tier\"") != std::string::npos);
}

TEST(sqlite_v4_incremental_e_migracao_de_v3) {
    const auto dir = std::filesystem::temp_directory_path() / ("girassol_v4_" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "antigo.db").string();
    {
        Database v3(path, 2048, 3);   // banco criado por uma versão anterior (Lote 1)
        CHECK(v3.schemaVersion() == 3);
        bool threw = false;
        try { (void)v3.countRows("hunt_stages"); } catch (const DbError&) { threw = true; }
        CHECK(threw);   // tabela ainda não existe no v3
    }
    {
        Database db(path);   // migra v3 → v4 → v5 por ALTER TABLE, sem perder dados
        CHECK(db.schemaVersion() == Database::kSchemaVersion);
        World w(tu::smallCfg(19, 16));
        w.onDayEnd = [&db](World& ww, const DailySummary& d) { db.saveDay(ww, d); };
        const int n0 = db.saveIncremental(w);
        CHECK(n0 >= static_cast<int>(w.citizens.size()));
        CHECK(db.saveIncremental(w) == 0);           // nada mudou ⇒ nenhuma escrita
        w.stepN(6);
        CHECK(db.saveIncremental(w) > 0);
        CHECK(db.saveIncremental(w) == 0);
        w.stepN(24 * 3);
        CHECK(db.countRows("pathogen_resistance") == 3LL * kPathogens);
        CHECK(db.countRows("perception_daily") == 3);
        CHECK(db.countRows("hunt_stages") >= 0);
        CHECK(db.countRows("crafted_items") >= 0);
        db.saveSnapshot(w);
        for (int i = 0; i < 10; ++i) db.saveSnapshot(w);
        CHECK(db.countRows("snapshots") == 8);
        const auto s = db.latestSnapshot();
        CHECK(s.has_value() && s->find("\"cidadaos\"") != std::string::npos);
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
