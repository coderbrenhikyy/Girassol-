// Projeto Girassol v3.1.0 — persistence.hpp
// SQLite em modo WAL (Write-Ahead Logging), migrações versionadas e gravação diária transacional.
#pragma once
#include "girassol/world.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace girassol {

/// Erro de persistência (mensagem do SQLite + contexto).
class DbError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// Metadados mínimos para retomada offline.
struct WorldMeta {
    std::uint64_t seed = 0;
    std::int64_t tick = 0;
    int gridSide = 0;
    int refoundations = 0;
    std::string version;
};

/// Lote 3 — registro diário do GiraV10OmegaEngine (tipos simples: a persistência não depende do Omega).
struct OmegaDayRecord {
    std::int64_t day = 0;
    struct EpisodeRow { std::uint32_t citizen = 0; std::int64_t tick = 0; std::string kind; double valence = 0, importance = 0; std::string text; };
    struct FactRow { std::uint32_t citizen = 0; std::string text; };
    struct JusticeRow { std::uint32_t id = 0, offender = 0, victim = 0; std::string stage; std::int64_t opened = 0, closed = -1; double reparationKcal = 0; bool recidivism = false; };
    struct MilestoneRow { int id = 0; std::string name; std::int64_t tick = 0; };
    struct LoraRow { std::string id, parentId; int generation = 0; bool promoted = false; double hoeffding = 1, kl = 0; std::uint64_t sizeBytes = 0; std::string decisionJson; };
    std::vector<EpisodeRow> episodes;
    std::vector<FactRow> facts, dreams;
    std::vector<JusticeRow> justice;
    std::vector<MilestoneRow> milestones;
    std::vector<LoraRow> lora;
    std::string metricsJson;
};

/// Conexão RAII. Não copiável; movível. Todas as instruções usam prepared statements
/// (sem concatenação de dados do usuário → sem injeção SQL).
class Database {
public:
    static constexpr int kSchemaVersion = 5;

    Database() = default;
    /// Abre (cria se preciso), aplica PRAGMAs (WAL, synchronous=NORMAL, foreign_keys, cache) e migra.
    /// `targetVersion` < kSchemaVersion só é usado por testes de migração (simula um banco antigo).
    explicit Database(const std::string& path, std::int64_t cacheKiB = 8192, int targetVersion = kSchemaVersion);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&& o) noexcept;
    Database& operator=(Database&& o) noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return db_ != nullptr; }
    [[nodiscard]] std::string journalMode();
    [[nodiscard]] int schemaVersion();
    [[nodiscard]] std::int64_t countRows(const std::string& table);   // tabela validada contra lista branca

    /// Grava um dia completo numa única transação (atomicidade: ou tudo, ou nada).
    void saveDay(const World& w, const DailySummary& d);
    /// Lote 2 — gravação incremental (a cada poucas horas simuladas): só cidadãos e estruturas cujo
    /// hash FNV-1a dos campos persistidos mudou desde a última gravação. Retorna o número de linhas escritas.
    int saveIncremental(const World& w);
    /// Lote 2 — snapshot JSON completo do mundo (retomada rápida da UI); mantém os 8 mais recentes.
    void saveSnapshot(const World& w);
    /// Lote 3 — memória episódica do dia, fatos semânticos, sonhos, justiça restaurativa, marcos, métricas
    /// Omega e registro de LoRAs (uma transação).
    void saveOmegaDay(const OmegaDayRecord& r);
    /// Lote 3 — registra a decisão do portão MB-v1.0 (também fora do fechamento diário).
    void saveLoraDecision(const OmegaDayRecord::LoraRow& r, std::int64_t tick);
    [[nodiscard]] std::optional<std::string> latestSnapshot();
    [[nodiscard]] std::optional<WorldMeta> loadMeta();
    /// Força checkpoint do WAL (chamar ao pausar o app).
    void checkpoint();
    void exec(const char* sql);

private:
    void migrate(int targetVersion);
    void close() noexcept;
    void upsertCitizen(const World& w, const Citizen& z, std::int64_t day);
    void upsertStructure(const Structure& st, std::int64_t day);
    sqlite3* db_ = nullptr;
    std::unordered_map<std::uint32_t, std::uint64_t> citHash_;   // id → hash da última linha gravada
    std::unordered_map<std::uint32_t, std::uint64_t> strHash_;
};

} // namespace girassol
