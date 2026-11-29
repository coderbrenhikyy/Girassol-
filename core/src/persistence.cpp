// Projeto Girassol v3.1.0 — persistence.cpp
#include "girassol/persistence.hpp"
#include "girassol/lifesystems.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <utility>

namespace girassol {

namespace {

/// Prepared statement RAII.
class Stmt {
public:
    Stmt(sqlite3* db, const char* sql) : db_(db) {
        if (sqlite3_prepare_v2(db, sql, -1, &s_, nullptr) != SQLITE_OK) throw DbError(std::string("prepare: ") + sqlite3_errmsg(db) + " | " + sql);
    }
    ~Stmt() { if (s_) sqlite3_finalize(s_); }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
    Stmt& i(int k, std::int64_t v) { sqlite3_bind_int64(s_, k, v); return *this; }
    Stmt& d(int k, double v) { sqlite3_bind_double(s_, k, std::isfinite(v) ? v : 0.0); return *this; }
    Stmt& t(int k, const std::string& v) { sqlite3_bind_text(s_, k, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT); return *this; }
    Stmt& b(int k, const void* p, std::size_t n) { sqlite3_bind_blob(s_, k, p, static_cast<int>(n), SQLITE_TRANSIENT); return *this; }
    void run() {
        const int rc = sqlite3_step(s_);
        if (rc != SQLITE_DONE && rc != SQLITE_ROW) throw DbError(std::string("step: ") + sqlite3_errmsg(db_));
        sqlite3_reset(s_); sqlite3_clear_bindings(s_);
    }
    bool row() {
        const int rc = sqlite3_step(s_);
        if (rc == SQLITE_ROW) return true;
        if (rc != SQLITE_DONE) throw DbError(std::string("step: ") + sqlite3_errmsg(db_));
        return false;
    }
    [[nodiscard]] std::int64_t colI(int c) const { return sqlite3_column_int64(s_, c); }
    [[nodiscard]] std::string colT(int c) const {
        const auto* p = sqlite3_column_text(s_, c);
        return p ? std::string(reinterpret_cast<const char*>(p)) : std::string();
    }
private:
    sqlite3* db_;
    sqlite3_stmt* s_ = nullptr;
};

/// Transação RAII: ROLLBACK automático se uma exceção escapar.
class Tx {
public:
    explicit Tx(Database& db) : db_(db) { db_.exec("BEGIN IMMEDIATE;"); }
    ~Tx() { if (!done_) { try { db_.exec("ROLLBACK;"); } catch (...) {} } }
    void commit() { db_.exec("COMMIT;"); done_ = true; }
    Tx(const Tx&) = delete;
    Tx& operator=(const Tx&) = delete;
private:
    Database& db_;
    bool done_ = false;
};

constexpr std::array<const char*, 5> kMigrations = {
    // v1 — mundo, clima, mata, fauna, eventos, histórico
    R"SQL(
CREATE TABLE IF NOT EXISTS world_meta(k TEXT PRIMARY KEY, v TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS climate_cells(day INTEGER NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL,
  t_k REAL, q REAL, p_pa REAL, u REAL, v REAL, precip_mmh REAL, rain_ph REAL, cloud REAL, soil REAL, surface_mm REAL,
  PRIMARY KEY(day,x,y)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS vegetation(day INTEGER NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL,
  terrain INTEGER, biomass REAL, litter REAL, herbs REAL, fruit REAL, fire REAL, nitrogen REAL, PRIMARY KEY(day,x,y)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS fauna(day INTEGER NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL, densities BLOB NOT NULL,
  PRIMARY KEY(day,x,y)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS weather_events(day INTEGER NOT NULL, event_id INTEGER NOT NULL, type TEXT, scale TEXT,
  x REAL, y REAL, radius REAL, intensity REAL, age_h INTEGER, PRIMARY KEY(day,event_id));
CREATE TABLE IF NOT EXISTS history(id INTEGER PRIMARY KEY AUTOINCREMENT, tick INTEGER, kind INTEGER, actor INTEGER, text TEXT);
CREATE INDEX IF NOT EXISTS ix_history_tick ON history(tick);
CREATE TABLE IF NOT EXISTS daily_summaries(day INTEGER PRIMARY KEY, mean_t REAL, mean_rh REAL, precip_mm REAL, wind REAL,
  biomass REAL, population INTEGER, births INTEGER, deaths INTEGER, events INTEGER, structures INTEGER, refounded INTEGER,
  fauna BLOB, infected BLOB);
)SQL",
    // v2 — cidadãos, estruturas (casas/ocas), itens (armas/remédios), caça, namoro, conversas, patógenos
    R"SQL(
CREATE TABLE IF NOT EXISTS citizens(id INTEGER PRIMARY KEY, name TEXT, female INTEGER, age REAL, x INTEGER, y INTEGER, alive INTEGER,
  hunger REAL, thirst REAL, curiosity REAL, health REAL, immunity REAL, mute INTEGER, deaf INTEGER,
  f0 REAL, formant REAL, rate REAL, knowledge INTEGER, partner INTEGER, home INTEGER, cause_of_death TEXT, last_day INTEGER);
CREATE TABLE IF NOT EXISTS structures(id INTEGER PRIMARY KEY, type TEXT, x INTEGER, y INTEGER, progress REAL, integrity REAL,
  owner INTEGER, capacity INTEGER, destroyed INTEGER, last_day INTEGER);
CREATE TABLE IF NOT EXISTS items(citizen_id INTEGER NOT NULL, kind TEXT NOT NULL, name TEXT NOT NULL, qty REAL, durability REAL,
  day INTEGER NOT NULL, PRIMARY KEY(citizen_id,kind,name,day));
CREATE TABLE IF NOT EXISTS hunts(id INTEGER PRIMARY KEY AUTOINCREMENT, tick INTEGER, hunter INTEGER, prey TEXT, success INTEGER, kcal REAL, weapon TEXT);
CREATE TABLE IF NOT EXISTS relationships(a INTEGER NOT NULL, b INTEGER NOT NULL, affinity REAL, partners INTEGER, day INTEGER NOT NULL,
  PRIMARY KEY(a,b,day));
CREATE TABLE IF NOT EXISTS conversations(id INTEGER PRIMARY KEY AUTOINCREMENT, tick INTEGER, speaker INTEGER, listener INTEGER,
  text TEXT, libras INTEGER, topic TEXT, from_llm INTEGER);
CREATE TABLE IF NOT EXISTS infections(citizen_id INTEGER NOT NULL, pathogen TEXT NOT NULL, state TEXT, timer_h REAL, day INTEGER NOT NULL,
  PRIMARY KEY(citizen_id,pathogen,day));
)SQL",
    // v3 — escalas astrofísicas e log de rollover
    R"SQL(
CREATE TABLE IF NOT EXISTS astro_scales(day INTEGER PRIMARY KEY, age_gyr REAL, luminosity REAL, dist_au REAL, s0 REAL,
  flare REAL, entropy REAL, co2ppm REAL, enso REAL);
CREATE TABLE IF NOT EXISTS rollover_log(id INTEGER PRIMARY KEY AUTOINCREMENT, day INTEGER, tick INTEGER, reason TEXT, refoundations INTEGER);
)SQL",
    // v4 (Lote 2) — colunas novas por ALTER (bancos v3 existentes migram sem perda), resistência, caça por etapas,
    // percepção acessível, itens fabricados e snapshots
    R"SQL(
ALTER TABLE citizens ADD COLUMN mood REAL;
ALTER TABLE citizens ADD COLUMN grief REAL;
ALTER TABLE citizens ADD COLUMN wound REAL;
ALTER TABLE citizens ADD COLUMN wound_load REAL;
ALTER TABLE citizens ADD COLUMN sickness REAL;
ALTER TABLE citizens ADD COLUMN orientation INTEGER;
ALTER TABLE citizens ADD COLUMN hide_kg REAL;
ALTER TABLE citizens ADD COLUMN bone_kg REAL;
ALTER TABLE citizens ADD COLUMN weapon_quality REAL;
ALTER TABLE citizens ADD COLUMN hunt_phase TEXT;
ALTER TABLE citizens ADD COLUMN breathiness REAL;
ALTER TABLE structures ADD COLUMN stage TEXT;
ALTER TABLE structures ADD COLUMN stage_progress REAL;
ALTER TABLE structures ADD COLUMN insulation_r REAL;
ALTER TABLE structures ADD COLUMN hide_kg REAL;
ALTER TABLE structures ADD COLUMN indoor_t REAL;
ALTER TABLE structures ADD COLUMN age_days REAL;
ALTER TABLE relationships ADD COLUMN trust REAL;
ALTER TABLE relationships ADD COLUMN attraction REAL;
ALTER TABLE relationships ADD COLUMN conflict REAL;
ALTER TABLE relationships ADD COLUMN status TEXT;
ALTER TABLE infections ADD COLUMN load REAL;
ALTER TABLE infections ADD COLUMN effector REAL;
ALTER TABLE infections ADD COLUMN drug REAL;
CREATE TABLE IF NOT EXISTS pathogen_resistance(day INTEGER NOT NULL, pathogen TEXT NOT NULL, resistance REAL, treatments INTEGER,
  PRIMARY KEY(day,pathogen)) WITHOUT ROWID;
CREATE TABLE IF NOT EXISTS hunt_stages(id INTEGER PRIMARY KEY AUTOINCREMENT, tick INTEGER, hunter INTEGER, phase TEXT, prey TEXT,
  x INTEGER, y INTEGER, detail TEXT);
CREATE INDEX IF NOT EXISTS ix_hunt_stages_tick ON hunt_stages(tick);
CREATE TABLE IF NOT EXISTS perception_daily(day INTEGER PRIMARY KEY, audio INTEGER, visual INTEGER, tactile INTEGER, social INTEGER,
  libras INTEGER, missed INTEGER);
CREATE TABLE IF NOT EXISTS crafted_items(id INTEGER PRIMARY KEY AUTOINCREMENT, tick INTEGER, citizen INTEGER, recipe TEXT, weapon INTEGER,
  quality REAL);
CREATE TABLE IF NOT EXISTS snapshots(id INTEGER PRIMARY KEY AUTOINCREMENT, tick INTEGER NOT NULL, json TEXT NOT NULL);
)SQL",
    // v5 (Lote 3) — cognição (memória episódica, fatos semânticos, sonhos), justiça restaurativa, marcos de
    // descoberta, métricas do GiraV10OmegaEngine e registro de linhagem de LoRAs (MB-v1.0)
    R"SQL(
CREATE TABLE IF NOT EXISTS episodes(id INTEGER PRIMARY KEY AUTOINCREMENT, citizen INTEGER NOT NULL, tick INTEGER NOT NULL, kind TEXT,
  valence REAL, importance REAL, text TEXT);
CREATE INDEX IF NOT EXISTS ix_episodes_citizen ON episodes(citizen, tick);
CREATE TABLE IF NOT EXISTS semantic_facts(id INTEGER PRIMARY KEY AUTOINCREMENT, day INTEGER NOT NULL, citizen INTEGER NOT NULL, text TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS dreams(id INTEGER PRIMARY KEY AUTOINCREMENT, day INTEGER NOT NULL, citizen INTEGER NOT NULL, text TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS justice_cases(id INTEGER PRIMARY KEY, offender INTEGER, victim INTEGER, stage TEXT, opened INTEGER, closed INTEGER,
  reparation_kcal REAL, recidivism INTEGER, updated_day INTEGER);
CREATE TABLE IF NOT EXISTS milestones(id INTEGER PRIMARY KEY, name TEXT NOT NULL, tick INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS omega_metrics(day INTEGER PRIMARY KEY, json TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS lora_registry(id TEXT NOT NULL, tick INTEGER NOT NULL, parent TEXT, generation INTEGER, promoted INTEGER,
  hoeffding REAL, kl REAL, size_bytes INTEGER, decision TEXT, PRIMARY KEY(id, tick));
)SQL",
};

constexpr std::array<const char*, 30> kTables = {"world_meta", "climate_cells", "vegetation", "fauna", "weather_events", "history",
    "daily_summaries", "citizens", "structures", "items", "hunts", "relationships", "conversations", "infections", "astro_scales",
    "rollover_log", "schema_migrations", "sqlite_master", "pathogen_resistance", "hunt_stages", "perception_daily", "crafted_items",
    "snapshots", "episodes", "semantic_facts", "dreams", "justice_cases", "milestones", "omega_metrics", "lora_registry"};

/// Nomes estáveis (ASCII) dos remédios no banco — um por RemedyType (static_assert garante a correspondência).
constexpr std::array<const char*, kRemedyTypes> kRemNames = {"cha_de_ervas", "casca_amarga", "soro_caseiro", "cataplasma", "vermifugo", "mel_propolis"};
static_assert(kRemNames.size() == static_cast<std::size_t>(kRemedyTypes));

std::uint64_t citizenHash(const Citizen& z) {
    Fnv1a h;
    h.add(&z.id, sizeof z.id); h.add(&z.x, sizeof z.x); h.add(&z.y, sizeof z.y);
    const int flags = (z.alive ? 1 : 0) | (z.mute ? 2 : 0) | (z.deaf ? 4 : 0);
    h.add(&flags, sizeof flags);
    for (double v : {z.ageYears, z.gutKcal, z.reserveKcal, z.waterDeficitL, z.curiosity, z.health, z.immunity, z.mood, z.grief, z.wound,
                     z.woundLoad, z.sickness, z.hideKg, z.boneKg, z.weaponQuality})
        h.addDouble(v);
    h.add(&z.knowledge, sizeof z.knowledge); h.add(&z.partnerId, sizeof z.partnerId); h.add(&z.homeId, sizeof z.homeId);
    const int hp = static_cast<int>(z.hunt.phase);
    h.add(&hp, sizeof hp);
    h.add(z.causeOfDeath.data(), z.causeOfDeath.size());
    return h.value();
}
std::uint64_t structureHash(const Structure& s) {
    Fnv1a h;
    h.add(&s.id, sizeof s.id);
    const int st = static_cast<int>(s.stage) | (s.destroyed ? 256 : 0);
    h.add(&st, sizeof st);
    for (double v : {s.progress, s.integrity, s.stageProgress, s.hideKg, s.indoorT}) h.addDouble(v);
    return h.value();
}

const char* infName(InfState s) {
    switch (s) { case InfState::S: return "S"; case InfState::E: return "E"; case InfState::I: return "I"; default: return "R"; }
}
} // namespace

Database::Database(const std::string& path, std::int64_t cacheKiB, int targetVersion) {
    if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        const std::string msg = db_ ? sqlite3_errmsg(db_) : "sem memória";
        close();
        throw DbError("open: " + msg);
    }
    sqlite3_busy_timeout(db_, 3000);
    exec("PRAGMA journal_mode=WAL;");
    exec("PRAGMA synchronous=NORMAL;");
    exec("PRAGMA foreign_keys=ON;");
    exec("PRAGMA temp_store=MEMORY;");
    const std::string cache = "PRAGMA cache_size=-" + std::to_string(std::max<std::int64_t>(1024, cacheKiB)) + ";";
    exec(cache.c_str());
    migrate(std::clamp(targetVersion, 1, kSchemaVersion));
}

Database::~Database() { close(); }
Database::Database(Database&& o) noexcept
    : db_(std::exchange(o.db_, nullptr)), citHash_(std::move(o.citHash_)), strHash_(std::move(o.strHash_)) {}
Database& Database::operator=(Database&& o) noexcept {
    if (this != &o) { close(); db_ = std::exchange(o.db_, nullptr); citHash_ = std::move(o.citHash_); strHash_ = std::move(o.strHash_); }
    return *this;
}

void Database::close() noexcept {
    if (db_) { sqlite3_close_v2(db_); db_ = nullptr; }
}

void Database::exec(const char* sql) {
    if (!db_) throw DbError("banco fechado");
    char* err = nullptr;
    if (sqlite3_exec(db_, sql, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string m = err ? err : "erro";
        sqlite3_free(err);
        throw DbError("exec: " + m);
    }
}

std::string Database::journalMode() {
    Stmt s(db_, "PRAGMA journal_mode;");
    return s.row() ? s.colT(0) : std::string();
}

int Database::schemaVersion() {
    Stmt s(db_, "SELECT COALESCE(MAX(version),0) FROM schema_migrations;");
    return s.row() ? static_cast<int>(s.colI(0)) : 0;
}

std::int64_t Database::countRows(const std::string& table) {
    bool ok = false;
    for (const char* t : kTables) ok = ok || table == t;
    if (!ok) throw DbError("tabela fora da lista branca: " + table);
    Stmt s(db_, ("SELECT COUNT(*) FROM " + table + ";").c_str());
    return s.row() ? s.colI(0) : 0;
}

void Database::migrate(int targetVersion) {
    exec("CREATE TABLE IF NOT EXISTS schema_migrations(version INTEGER PRIMARY KEY, applied_at TEXT DEFAULT CURRENT_TIMESTAMP);");
    const int cur = schemaVersion();
    for (int v = cur + 1; v <= targetVersion; ++v) {
        Tx tx(*this);
        exec(kMigrations[static_cast<std::size_t>(v - 1)]);
        Stmt s(db_, "INSERT INTO schema_migrations(version) VALUES(?);");
        s.i(1, v).run();
        tx.commit();
    }
}

void Database::saveOmegaDay(const OmegaDayRecord& r) {
    Tx tx(*this);
    {
        Stmt s(db_, "INSERT INTO episodes(citizen,tick,kind,valence,importance,text) VALUES(?,?,?,?,?,?);");
        for (const auto& e : r.episodes) s.i(1, e.citizen).i(2, e.tick).t(3, e.kind).d(4, e.valence).d(5, e.importance).t(6, e.text).run();
    }
    {
        Stmt s(db_, "INSERT INTO semantic_facts(day,citizen,text) VALUES(?,?,?);");
        for (const auto& f : r.facts) s.i(1, r.day).i(2, f.citizen).t(3, f.text).run();
    }
    {
        Stmt s(db_, "INSERT INTO dreams(day,citizen,text) VALUES(?,?,?);");
        for (const auto& f : r.dreams) s.i(1, r.day).i(2, f.citizen).t(3, f.text).run();
    }
    {
        Stmt s(db_, "INSERT INTO justice_cases(id,offender,victim,stage,opened,closed,reparation_kcal,recidivism,updated_day) VALUES(?,?,?,?,?,?,?,?,?) "
                    "ON CONFLICT(id) DO UPDATE SET stage=excluded.stage, closed=excluded.closed, reparation_kcal=excluded.reparation_kcal, "
                    "recidivism=excluded.recidivism, updated_day=excluded.updated_day;");
        for (const auto& j : r.justice)
            s.i(1, j.id).i(2, j.offender).i(3, j.victim).t(4, j.stage).i(5, j.opened).i(6, j.closed).d(7, j.reparationKcal).i(8, j.recidivism ? 1 : 0).i(9, r.day).run();
    }
    {
        Stmt s(db_, "INSERT INTO milestones(id,name,tick) VALUES(?,?,?) ON CONFLICT(id) DO NOTHING;");
        for (const auto& m : r.milestones) s.i(1, m.id).t(2, m.name).i(3, m.tick).run();
    }
    if (!r.metricsJson.empty()) {
        Stmt s(db_, "INSERT INTO omega_metrics(day,json) VALUES(?,?) ON CONFLICT(day) DO UPDATE SET json=excluded.json;");
        s.i(1, r.day).t(2, r.metricsJson).run();
    }
    {
        Stmt s(db_, "INSERT OR REPLACE INTO lora_registry(id,tick,parent,generation,promoted,hoeffding,kl,size_bytes,decision) VALUES(?,?,?,?,?,?,?,?,?);");
        for (const auto& l : r.lora)
            s.t(1, l.id).i(2, r.day * 24).t(3, l.parentId).i(4, l.generation).i(5, l.promoted ? 1 : 0).d(6, l.hoeffding).d(7, l.kl)
             .i(8, static_cast<std::int64_t>(l.sizeBytes)).t(9, l.decisionJson).run();
    }
    tx.commit();
}

void Database::saveLoraDecision(const OmegaDayRecord::LoraRow& l, std::int64_t tick) {
    Stmt s(db_, "INSERT OR REPLACE INTO lora_registry(id,tick,parent,generation,promoted,hoeffding,kl,size_bytes,decision) VALUES(?,?,?,?,?,?,?,?,?);");
    s.t(1, l.id).i(2, tick).t(3, l.parentId).i(4, l.generation).i(5, l.promoted ? 1 : 0).d(6, l.hoeffding).d(7, l.kl)
     .i(8, static_cast<std::int64_t>(l.sizeBytes)).t(9, l.decisionJson).run();
}

void Database::checkpoint() {
    if (db_) sqlite3_wal_checkpoint_v2(db_, nullptr, SQLITE_CHECKPOINT_PASSIVE, nullptr, nullptr);
}

void Database::saveDay(const World& w, const DailySummary& d) {
    Tx tx(*this);
    const std::int64_t day = d.day;
    {
        Stmt s(db_, "INSERT INTO world_meta(k,v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v;");
        s.t(1, "seed").t(2, std::to_string(w.cfg.seed)).run();
        s.t(1, "tick").t(2, std::to_string(w.tick())).run();
        s.t(1, "grid").t(2, std::to_string(w.side())).run();
        s.t(1, "refoundations").t(2, std::to_string(w.refoundations)).run();
        s.t(1, "version").t(2, kVersion).run();
    }
    {
        Stmt cl(db_, "INSERT OR REPLACE INTO climate_cells(day,x,y,t_k,q,p_pa,u,v,precip_mmh,rain_ph,cloud,soil,surface_mm) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?);");
        Stmt vg(db_, "INSERT OR REPLACE INTO vegetation(day,x,y,terrain,biomass,litter,herbs,fruit,fire,nitrogen) VALUES(?,?,?,?,?,?,?,?,?,?);");
        Stmt fa(db_, "INSERT OR REPLACE INTO fauna(day,x,y,densities) VALUES(?,?,?,?);");
        const int n = w.side();
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const Cell& c = w.cell(x, y);
                cl.i(1, day).i(2, x).i(3, y).d(4, c.T).d(5, c.q).d(6, c.p).d(7, c.u).d(8, c.v).d(9, c.precipMmH).d(10, c.rainPh)
                  .d(11, c.cloudFrac).d(12, c.soilMoisture).d(13, c.surfaceWaterMm).run();
                vg.i(1, day).i(2, x).i(3, y).i(4, static_cast<int>(c.terrain)).d(5, c.biomass).d(6, c.litter).d(7, c.herbs)
                  .d(8, c.fruit).d(9, c.fire).d(10, c.nitrogen).run();
                std::array<float, kTaxa> f{};
                for (int k = 0; k < kTaxa; ++k) f[static_cast<std::size_t>(k)] = static_cast<float>(c.fauna[static_cast<std::size_t>(k)]);
                fa.i(1, day).i(2, x).i(3, y).b(4, f.data(), sizeof f).run();
            }
    }
    {
        Stmt s(db_, "INSERT OR REPLACE INTO weather_events(day,event_id,type,scale,x,y,radius,intensity,age_h) VALUES(?,?,?,?,?,?,?,?,?);");
        for (const auto& e : w.events)
            s.i(1, day).i(2, e.id).t(3, weatherEventName(e.type)).t(4, e.scale).d(5, e.x).d(6, e.y).d(7, e.radiusCells).d(8, e.intensity).i(9, e.ageHours).run();
    }
    {
        Stmt s(db_, "INSERT INTO history(tick,kind,actor,text) VALUES(?,?,?,?);");
        for (const auto& l : w.logToday) s.i(1, l.tick).i(2, static_cast<int>(l.kind)).i(3, l.actor).t(4, l.text).run();
    }
    {
        Stmt s(db_, "INSERT OR REPLACE INTO daily_summaries(day,mean_t,mean_rh,precip_mm,wind,biomass,population,births,deaths,events,structures,refounded,fauna,infected) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?);");
        s.i(1, day).d(2, d.meanT).d(3, d.meanRh).d(4, d.totalPrecipMm).d(5, d.meanWind).d(6, d.meanBiomass).i(7, d.population)
         .i(8, d.births).i(9, d.deaths).i(10, d.events).i(11, d.structures).i(12, d.refounded ? 1 : 0)
         .b(13, d.fauna.data(), sizeof d.fauna).b(14, d.infected.data(), sizeof d.infected).run();
    }
    {
        Stmt it(db_, "INSERT OR REPLACE INTO items(citizen_id,kind,name,qty,durability,day) VALUES(?,?,?,?,?,?);");
        Stmt rl(db_, "INSERT OR REPLACE INTO relationships(a,b,affinity,partners,day,trust,attraction,conflict,status) VALUES(?,?,?,?,?,?,?,?,?);");
        Stmt in(db_, "INSERT OR REPLACE INTO infections(citizen_id,pathogen,state,timer_h,day,load,effector,drug) VALUES(?,?,?,?,?,?,?,?);");
        for (const auto& z : w.citizens) {
            upsertCitizen(w, z, day);
            if (z.weapon != WeaponType::Nenhuma) it.i(1, z.id).t(2, "arma").t(3, weaponName(z.weapon)).d(4, 1).d(5, z.weaponDurability).i(6, day).run();
            if (z.boneKnife > 0) it.i(1, z.id).t(2, "ferramenta").t(3, "faca de osso").d(4, 1).d(5, z.boneKnife).i(6, day).run();
            for (int r = 0; r < kRemedyTypes; ++r)
                if (z.remedies[static_cast<std::size_t>(r)] > 0)
                    it.i(1, z.id).t(2, "remedio").t(3, kRemNames[static_cast<std::size_t>(r)]).d(4, z.remedies[static_cast<std::size_t>(r)]).d(5, 1).i(6, day).run();
            for (const auto& a : z.affinities)
                rl.i(1, z.id).i(2, a.other).d(3, a.value).i(4, z.partnerId == static_cast<std::int64_t>(a.other)).i(5, day)
                  .d(6, a.trust).d(7, a.attraction).d(8, a.conflict).t(9, romanceStatusName(a.status)).run();
            for (int p = 0; p < kPathogens; ++p) {
                const auto& f = z.inf[static_cast<std::size_t>(p)];
                if (f.st != InfState::S)
                    in.i(1, z.id).t(2, pathogenTable()[static_cast<std::size_t>(p)].nome).t(3, infName(f.st)).d(4, f.timerH).i(5, day)
                      .d(6, f.load).d(7, f.effector).d(8, f.drug).run();
            }
        }
    }
    {
        for (const auto& st : w.structures) upsertStructure(st, day);
        if (d.refounded) { exec("UPDATE structures SET destroyed=1;"); strHash_.clear(); }   // terreno volta a ser vazio
    }
    {
        Stmt s(db_, "INSERT OR REPLACE INTO pathogen_resistance(day,pathogen,resistance,treatments) VALUES(?,?,?,?);");
        for (int p = 0; p < kPathogens; ++p)
            s.i(1, day).t(2, pathogenTable()[static_cast<std::size_t>(p)].nome).d(3, w.resistance[static_cast<std::size_t>(p)])
             .i(4, w.treatmentsToday[static_cast<std::size_t>(p)]).run();
    }
    {
        Stmt s(db_, "INSERT INTO hunt_stages(tick,hunter,phase,prey,x,y,detail) VALUES(?,?,?,?,?,?,?);");
        for (const auto& h : w.huntStagesToday)
            s.i(1, h.tick).i(2, h.hunter).t(3, huntPhaseName(h.phase)).t(4, taxonTable()[static_cast<std::size_t>(h.prey)].nome).i(5, h.x).i(6, h.y)
             .t(7, h.detail).run();
    }
    {
        const auto& pc = w.perceptionToday;
        Stmt s(db_, "INSERT OR REPLACE INTO perception_daily(day,audio,visual,tactile,social,libras,missed) VALUES(?,?,?,?,?,?,?);");
        s.i(1, day).i(2, pc.audio).i(3, pc.visual).i(4, pc.tactile).i(5, pc.social).i(6, pc.libras).i(7, pc.missed).run();
    }
    {
        Stmt s(db_, "INSERT INTO crafted_items(tick,citizen,recipe,weapon,quality) VALUES(?,?,?,?,?);");
        for (const auto& c : w.craftedToday) s.i(1, c.tick).i(2, c.citizen).t(3, c.recipe).i(4, c.weapon).d(5, c.quality).run();
    }
    {
        Stmt s(db_, "INSERT INTO hunts(tick,hunter,prey,success,kcal,weapon) VALUES(?,?,?,?,?,?);");
        for (const auto& h : w.huntsToday)
            s.i(1, h.tick).i(2, h.hunter).t(3, taxonTable()[static_cast<std::size_t>(h.prey)].nome).i(4, h.success).d(5, h.kcal).t(6, weaponName(h.weapon)).run();
    }
    {
        Stmt s(db_, "INSERT INTO conversations(tick,speaker,listener,text,libras,topic,from_llm) VALUES(?,?,?,?,?,?,?);");
        for (const auto& c : w.conversationsToday)
            s.i(1, c.tick).i(2, c.speaker).i(3, c.listener).t(4, c.text).i(5, c.libras).t(6, c.topic).i(7, c.fromLlm).run();
    }
    {
        const auto& a = w.scales.state();
        Stmt s(db_, "INSERT OR REPLACE INTO astro_scales(day,age_gyr,luminosity,dist_au,s0,flare,entropy,co2ppm,enso) VALUES(?,?,?,?,?,?,?,?,?);");
        s.i(1, day).d(2, a.ageGyr).d(3, a.luminosity).d(4, a.distanceAU).d(5, w.scales.solarConstant()).d(6, a.flareActivity)
         .d(7, a.entropyProduced).d(8, w.climate.co2ppm).d(9, w.climate.enso).run();
    }
    if (d.refounded) {
        Stmt s(db_, "INSERT INTO rollover_log(day,tick,reason,refoundations) VALUES(?,?,?,?);");
        s.i(1, day).i(2, w.tick()).t(3, "populacao_zerada").i(4, w.refoundations).run();
    }
    tx.commit();
}

void Database::upsertCitizen(const World& w, const Citizen& z, std::int64_t day) {
    (void)w;
    static constexpr const char* kSql =
        "INSERT OR REPLACE INTO citizens(id,name,female,age,x,y,alive,hunger,thirst,curiosity,health,immunity,mute,deaf,f0,formant,rate,"
        "knowledge,partner,home,cause_of_death,last_day,mood,grief,wound,wound_load,sickness,orientation,hide_kg,bone_kg,weapon_quality,"
        "hunt_phase,breathiness) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    Stmt cz(db_, kSql);
    const double hunger = clampSafe(1.0 - 0.6 * z.gutKcal / 2500.0 - 0.4 * z.reserveKcal / 90000.0, 0.0, 1.0);
    cz.i(1, z.id).t(2, z.name).i(3, z.female).d(4, z.ageYears).i(5, z.x).i(6, z.y).i(7, z.alive).d(8, hunger)
      .d(9, std::min(1.0, z.waterDeficitL / 3.0)).d(10, z.curiosity).d(11, z.health).d(12, z.immunity).i(13, z.mute).i(14, z.deaf)
      .d(15, z.voice.f0Hz).d(16, z.voice.formantScale).d(17, z.voice.rate).i(18, z.knowledge).i(19, z.partnerId).i(20, z.homeId)
      .t(21, z.causeOfDeath).i(22, day).d(23, z.mood).d(24, z.grief).d(25, z.wound).d(26, z.woundLoad).d(27, z.sickness)
      .i(28, z.orientation).d(29, z.hideKg).d(30, z.boneKg).d(31, z.weaponQuality).t(32, huntPhaseName(z.hunt.phase)).d(33, z.voice.breathiness).run();
    citHash_[z.id] = citizenHash(z);
}

void Database::upsertStructure(const Structure& st, std::int64_t day) {
    Stmt s(db_, "INSERT OR REPLACE INTO structures(id,type,x,y,progress,integrity,owner,capacity,destroyed,last_day,stage,stage_progress,"
                "insulation_r,hide_kg,indoor_t,age_days) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);");
    s.i(1, st.id).t(2, st.type == StructureType::Oca ? "oca" : "casa").i(3, st.x).i(4, st.y).d(5, st.progress).d(6, st.integrity)
     .i(7, st.ownerId).i(8, st.capacity).i(9, st.destroyed).i(10, day).t(11, buildStageName(st.stage)).d(12, st.stageProgress)
     .d(13, build_math::envelopeR(st.type, st.stage, st.hideKg, st.integrity)).d(14, st.hideKg).d(15, st.indoorT).d(16, st.ageDays).run();
    strHash_[st.id] = structureHash(st);
}

int Database::saveIncremental(const World& w) {
    const std::int64_t day = w.tick() / 24;
    int changed = 0;
    // Pré-filtro sem transação: se nada mudou não há escrita alguma (nem BEGIN), poupando bateria/flash.
    bool any = false;
    for (const auto& z : w.citizens) { auto it = citHash_.find(z.id); if (it == citHash_.end() || it->second != citizenHash(z)) { any = true; break; } }
    if (!any) for (const auto& st : w.structures) { auto it = strHash_.find(st.id); if (it == strHash_.end() || it->second != structureHash(st)) { any = true; break; } }
    if (!any) return 0;
    Tx tx(*this);
    for (const auto& z : w.citizens) {
        const auto h = citizenHash(z);
        auto it = citHash_.find(z.id);
        if (it != citHash_.end() && it->second == h) continue;
        upsertCitizen(w, z, day); ++changed;
    }
    for (const auto& st : w.structures) {
        const auto h = structureHash(st);
        auto it = strHash_.find(st.id);
        if (it != strHash_.end() && it->second == h) continue;
        upsertStructure(st, day); ++changed;
    }
    {
        Stmt s(db_, "INSERT INTO world_meta(k,v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v;");
        s.t(1, "tick").t(2, std::to_string(w.tick())).run();
    }
    tx.commit();
    return changed;
}

void Database::saveSnapshot(const World& w) {
    Tx tx(*this);
    Stmt s(db_, "INSERT INTO snapshots(tick,json) VALUES(?,?);");
    s.i(1, w.tick()).t(2, w.snapshotJson(64, 40)).run();
    exec("DELETE FROM snapshots WHERE id NOT IN (SELECT id FROM snapshots ORDER BY id DESC LIMIT 8);");
    tx.commit();
}

std::optional<std::string> Database::latestSnapshot() {
    Stmt s(db_, "SELECT json FROM snapshots ORDER BY id DESC LIMIT 1;");
    if (!s.row()) return std::nullopt;
    return s.colT(0);
}

std::optional<WorldMeta> Database::loadMeta() {
    Stmt s(db_, "SELECT k,v FROM world_meta;");
    WorldMeta m; bool any = false;
    while (s.row()) {
        any = true;
        const auto k = s.colT(0), v = s.colT(1);
        try {
            if (k == "seed") m.seed = std::stoull(v);
            else if (k == "tick") m.tick = std::stoll(v);
            else if (k == "grid") m.gridSide = std::stoi(v);
            else if (k == "refoundations") m.refoundations = std::stoi(v);
            else if (k == "version") m.version = v;
        } catch (const std::exception&) { /* valor corrompido: ignora a chave */ }
    }
    if (!any) return std::nullopt;
    return m;
}

} // namespace girassol
