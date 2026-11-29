// Projeto Girassol v3.1.0 — teste integrado de acoplamento total: tudo ligado ao mesmo tempo
// (clima dinâmico + todos os eventos + fauna + patógenos + cidadãos + LLM roteirizado + SQLite WAL).
#include "girassol/llm_bridge.hpp"
#include "girassol/persistence.hpp"
#include "test_util.hpp"

#include <filesystem>
#include <unistd.h>

using namespace girassol;

TEST(integracao_acoplamento_total_com_tudo_junto) {
    const auto path = (std::filesystem::temp_directory_path() / ("girassol_int_" + std::to_string(::getpid()) + ".db")).string();
    {
        Database db(path);
        auto cfg = tu::smallCfg(31415, 32);
        World w(cfg);
        w.setLlm(std::make_shared<ScriptedBackend>("O ceu escureceu, melhor voltar para a oca."));
        w.onDayEnd = [&db](World& ww, const DailySummary& d) { db.saveDay(ww, d); };
        const int n = w.side();
        int infectedEver = 0;
        const int failBefore = gt::failures();
        for (int day = 0; day < 120; ++day) {
            if (day % 10 == 3) for (int t = 0; t < kWeatherEventTypes; t += 2) w.forceEvent(static_cast<WeatherEventType>(t), (day * 7 + t) % n, (day * 3 + t * 5) % n, t == 8 ? 6.0 + 0.3 * (day % 4) : 1.0 * (1 + t % 3));
            // caso-índice de síndrome gripal (introdução externa, como um viajante): testa transmissão direta
            if (day == 5) for (auto& z : w.citizens) if (z.alive) { z.inf[0].st = InfState::I; z.inf[0].timerH = 0; z.inf[0].virulence = 1.0f; break; }
            for (int h = 0; h < 24; ++h) {
                w.step();
                for (const auto& z : w.citizens) for (const auto& f : z.inf) infectedEver += f.st == InfState::I;
            }
            CHECK_MSG(tu::checkInvariants(w) == 0, "dia " + std::to_string(day));
            if (gt::failures() > failBefore) break;
        }
        std::printf("    integrado: pop=%d refund=%d estruturas=%zu eventos-tipos=%d infeccoes(acum h)=%d\n", w.population(), w.refoundations,
                    w.structures.size(), static_cast<int>(std::count_if(w.eventCounts.begin(), w.eventCounts.end(), [](int c) { return c > 0; })), infectedEver);
        CHECK(db.countRows("daily_summaries") == 120);
        CHECK(infectedEver > 0);
        const auto js = w.snapshotJson(64, 64);
        CHECK(js.find("\"cidadaos\"") != std::string::npos && js.find("\"fauna\"") != std::string::npos && js.find("\"doencas\"") != std::string::npos);
        // JSON bem-formado (balanceamento de chaves/colchetes fora de strings)
        int depth = 0; bool inStr = false, esc = false, okJson = true;
        for (char ch : js) {
            if (inStr) { if (esc) esc = false; else if (ch == '\\') esc = true; else if (ch == '"') inStr = false; continue; }
            if (ch == '"') inStr = true; else if (ch == '{' || ch == '[') ++depth; else if (ch == '}' || ch == ']') { if (--depth < 0) okJson = false; }
        }
        CHECK(okJson && depth == 0 && !inStr);
    }
    std::error_code ec;
    std::filesystem::remove(path, ec); std::filesystem::remove(path + "-wal", ec); std::filesystem::remove(path + "-shm", ec);
}
