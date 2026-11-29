// Projeto Girassol v3.1.0 — tlv.cpp (Lote 3)
// TLV + CRC32 determinístico. A (de)serialização de cada struct usa UM visitante simétrico
// (mesma lista de campos para gravar e ler), o que garante por construção que load∘save = id
// sobre os campos persistidos (Lema L9 do DOCS_LOTE3).
#include "girassol/tlv.hpp"

#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <optional>
#include <fstream>

namespace girassol::tlv {

namespace {
constexpr std::array<std::uint32_t, 256> makeTable() noexcept {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        t[i] = c;
    }
    return t;
}
constexpr auto kTable = makeTable();
} // namespace

std::uint32_t crc32(const std::uint8_t* data, std::size_t n, std::uint32_t prev) noexcept {
    std::uint32_t c = prev ^ 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) c = kTable[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void Writer::f64(double v) { u64(std::bit_cast<std::uint64_t>(v)); }
void Writer::f32(float v) { u32(std::bit_cast<std::uint32_t>(v)); }
void Writer::str(const std::string& s) {
    u32(static_cast<std::uint32_t>(s.size()));
    b_.insert(b_.end(), s.begin(), s.end());
}

std::uint8_t Reader::u8() noexcept { if (!need(1)) return 0; return p_[pos_++]; }
std::uint16_t Reader::u16() noexcept {
    if (!need(2)) return 0;
    const auto v = static_cast<std::uint16_t>(p_[pos_] | (p_[pos_ + 1] << 8)); pos_ += 2; return v;
}
std::uint32_t Reader::u32() noexcept {
    if (!need(4)) return 0;
    std::uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(p_[pos_ + static_cast<std::size_t>(i)]) << (8 * i);
    pos_ += 4; return v;
}
std::uint64_t Reader::u64() noexcept {
    if (!need(8)) return 0;
    std::uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p_[pos_ + static_cast<std::size_t>(i)]) << (8 * i);
    pos_ += 8; return v;
}
double Reader::f64() noexcept { return std::bit_cast<double>(u64()); }
float Reader::f32() noexcept { return std::bit_cast<float>(u32()); }
std::string Reader::str(std::size_t maxLen) {
    const std::uint32_t n = u32();
    if (!ok_ || n > maxLen || !need(n)) { ok_ = false; return {}; }
    std::string s(reinterpret_cast<const char*>(p_ + pos_), n); pos_ += n; return s;
}

namespace {
void appendRecord(Bytes& out, std::uint16_t tag, const Bytes& payload) {
    Writer h; h.u16(tag); h.u32(static_cast<std::uint32_t>(payload.size()));
    const Bytes& hb = h.bytes();
    std::uint32_t c = crc32(hb.data(), hb.size());
    c = crc32(payload.data(), payload.size(), c);
    out.insert(out.end(), hb.begin(), hb.end());
    out.insert(out.end(), payload.begin(), payload.end());
    Writer t; t.u32(c); out.insert(out.end(), t.bytes().begin(), t.bytes().end());
}
} // namespace

Bytes encodeFile(const std::vector<Record>& records) {
    Bytes out = {'G', 'I', 'R', 'A'};
    Writer v; v.u16(kVersion); out.insert(out.end(), v.bytes().begin(), v.bytes().end());
    for (const auto& r : records) appendRecord(out, r.tag, r.payload);
    Writer g; g.u32(crc32(out.data(), out.size()));
    appendRecord(out, kTagEnd, g.bytes());
    return out;
}

std::optional<std::vector<Record>> decodeFile(const Bytes& f, std::string* err) {
    auto fail = [&](const char* m) -> std::optional<std::vector<Record>> { if (err) *err = m; return std::nullopt; };
    if (f.size() < 6 + 14 || std::memcmp(f.data(), "GIRA", 4) != 0) return fail("magic invalido ou arquivo curto");
    Reader hr(f.data() + 4, 2);
    if (hr.u16() != kVersion) return fail("versao desconhecida");
    std::vector<Record> out;
    std::size_t pos = 6;
    while (true) {
        if (f.size() - pos < 10) return fail("registro truncado");
        Reader r(f.data() + pos, f.size() - pos);
        const std::uint16_t tag = r.u16();
        const std::uint32_t len = r.u32();
        if (static_cast<std::uint64_t>(len) + 10u > f.size() - pos) return fail("comprimento fora dos limites");
        const std::uint8_t* payload = f.data() + pos + 6;
        Reader cr(payload + len, 4);
        const std::uint32_t stored = cr.u32();
        const std::uint32_t calc = crc32(payload, len, crc32(f.data() + pos, 6));
        if (stored != calc) return fail("CRC32 do registro nao confere");
        if (tag == kTagEnd) {
            if (len != 4) return fail("registro final malformado");
            Reader gr(payload, 4);
            if (gr.u32() != crc32(f.data(), pos)) return fail("CRC32 global nao confere");
            if (pos + 10 + len != f.size()) return fail("bytes extras apos o registro final");
            return out;
        }
        out.push_back(Record{tag, Bytes(payload, payload + len)});
        pos += 10 + len;
    }
}

// ───────────── visitantes simétricos ─────────────
namespace {
struct Out {
    Writer w;
    void operator()(double& v) { w.f64(v); }
    void operator()(float& v) { w.f32(v); }
    void operator()(int& v) { w.u32(static_cast<std::uint32_t>(v)); }
    void operator()(std::uint32_t& v) { w.u32(v); }
    void operator()(std::int64_t& v) { w.i64(v); }
    void operator()(std::uint64_t& v) { w.u64(v); }
    void operator()(bool& v) { w.u8(v ? 1 : 0); }
    void operator()(std::uint8_t& v) { w.u8(v); }
    void operator()(std::string& s) { w.str(s); }
    template <class E> requires std::is_enum_v<E> void operator()(E& e) { w.u8(static_cast<std::uint8_t>(e)); }
    bool good() const { return true; }
    static constexpr bool reading = false;
    std::size_t remaining() const { return ~std::size_t{0}; }
};
struct In {
    Reader r;
    void operator()(double& v) { v = r.f64(); }
    void operator()(float& v) { v = r.f32(); }
    void operator()(int& v) { v = static_cast<int>(r.u32()); }
    void operator()(std::uint32_t& v) { v = r.u32(); }
    void operator()(std::int64_t& v) { v = r.i64(); }
    void operator()(std::uint64_t& v) { v = r.u64(); }
    void operator()(bool& v) { v = r.u8() != 0; }
    void operator()(std::uint8_t& v) { v = r.u8(); }
    void operator()(std::string& s) { s = r.str(); }
    template <class E> requires std::is_enum_v<E> void operator()(E& e) { e = static_cast<E>(r.u8()); }
    bool good() const { return r.ok(); }
    static constexpr bool reading = true;
    std::size_t remaining() const { return r.remaining(); }
};

template <class IO> void visitCell(IO& io, Cell& c) {
    io(c.terrain); io(c.elevation); io(c.slopeDeg); io(c.faultStress); io(c.magmaPressure);
    io(c.T); io(c.q); io(c.qc); io(c.p); io(c.u); io(c.v); io(c.precipMmH); io(c.snowMm); io(c.sulfate); io(c.nitrate);
    io(c.aerosolAod); io(c.rainPh); io(c.cloudFrac); io(c.weather);
    io(c.soilMoisture); io(c.surfaceWaterMm); io(c.soilPh); io(c.nitrogen); io(c.soilEggs);
    io(c.biomass); io(c.litter); io(c.herbs); io(c.fire); io(c.fruit);
    for (auto& f : c.fauna) io(f);
    io(c.waterPathogen); for (auto& v : c.vectorInfected) io(v);
    io(c.tMean30d); io(c.soilMean30d); io(c.heatDays); io(c.coldDays); io(c.dryDays); io(c.structureId); io(c.carrionKg);
}
template <class IO> void visitDaily(IO& io, LogEntry& e) { io(e.tick); io(e.kind); io(e.actor); io(e.text); }
template <class IO> void visitDaily(IO& io, ConversationLine& c) { io(c.tick); io(c.speaker); io(c.listener); io(c.text); io(c.libras); io(c.topic); io(c.fromLlm); }
template <class IO> void visitDaily(IO& io, HuntRecord& h) { io(h.tick); io(h.hunter); io(h.prey); io(h.success); io(h.kcal); io(h.weapon); }
template <class IO> void visitDaily(IO& io, HuntStageRecord& h) { io(h.tick); io(h.hunter); io(h.phase); io(h.prey); io(h.x); io(h.y); io(h.detail); }
template <class IO> void visitDaily(IO& io, CraftRecord& c) { io(c.tick); io(c.citizen); io(c.recipe); io(c.weapon); io(c.quality); }
template <class IO> void visitPerception(IO& io, PerceptionStats& p) { io(p.audio); io(p.visual); io(p.tactile); io(p.social); io(p.libras); io(p.missed); }
template <class IO> void visitStellar(IO& io, StellarState& s) {
    io(s.ageGyr); io(s.luminosity); io(s.distanceAU); io(s.eccentricity); io(s.obliquityDeg); io(s.perihelionDeg);
    io(s.solarCyclePhase); io(s.flareActivity); io(s.entropyProduced);
}
/// Buffers "do dia" de uma única passagem simétrica (o mesmo código grava e lê).
struct DailyState {
    StellarState stellar; double s0 = 0; std::array<std::uint64_t, 4> srng{};
    std::array<int, kPathogens> treatments{};
    PerceptionStats percToday, percLast;
    std::vector<ConversationLine> conv; std::vector<HuntRecord> hunts; std::vector<LogEntry> logs;
    std::vector<HuntStageRecord> stages; std::vector<CraftRecord> crafts;
};
template <class IO, class V> bool visitVec(IO& io, V& v, std::size_t minBytes) {
    std::uint32_t n = static_cast<std::uint32_t>(v.size());
    io(n);
    if (!io.good() || n > (1u << 22) || (IO::reading && n > io.remaining() / minBytes)) return false;
    if constexpr (IO::reading) v.assign(n, {});
    for (auto& x : v) visitDaily(io, x);
    return io.good();
}
template <class IO> bool visitDailyState(IO& io, DailyState& d) {
    visitStellar(io, d.stellar); io(d.s0); for (auto& x : d.srng) io(x);
    for (auto& t : d.treatments) io(t);
    visitPerception(io, d.percToday); visitPerception(io, d.percLast);
    return visitVec(io, d.conv, 26) && visitVec(io, d.hunts, 23) && visitVec(io, d.logs, 17) && visitVec(io, d.stages, 26) && visitVec(io, d.crafts, 26);
}

template <class IO> void visitAffinity(IO& io, Affinity& a) {
    io(a.other); io(a.value); io(a.trust); io(a.attraction); io(a.conflict); io(a.status); io(a.hoursTogether);
}
template <class IO> void visitCitizen(IO& io, Citizen& z) {
    io(z.id); io(z.name); io(z.female); io(z.ageYears); io(z.x); io(z.y); io(z.alive);
    io(z.gutKcal); io(z.reserveKcal); io(z.waterDeficitL); io(z.fatigue); io(z.curiosity); io(z.health); io(z.immunity); io(z.bodyTempStress);
    io(z.intelligence); io(z.sociability); io(z.skillHunt); io(z.skillBuild); io(z.skillCraft); io(z.skillHeal);
    io(z.mute); io(z.deaf);
    io(z.voice.f0Hz); io(z.voice.formantScale); io(z.voice.rate); io(z.voice.breathiness); io(z.voice.jitter);
    io(z.knowledge);
    io(z.foodKcal); io(z.waterL); io(z.wood); io(z.fiber); io(z.stone); io(z.herbsKg);
    io(z.weapon); io(z.weaponDurability); io(z.weaponQuality); io(z.hideKg); io(z.boneKg); io(z.boneKnife);
    for (auto& r : z.remedies) io(r);
    io(z.partnerId); io(z.motherId); io(z.pregnancyH); io(z.homeId);
    for (auto& f : z.inf) { io(f.st); io(f.timerH); io(f.virulence); io(f.load); io(f.effector); io(f.drug); io(f.drugEff); }
    io(z.lastAction); io(z.causeOfDeath); io(z.kills); io(z.conversations);
    io(z.mood); io(z.grief); io(z.wound); io(z.woundLoad); io(z.dressing); io(z.sickness); io(z.mobility); io(z.moveCredit); io(z.canMove);
    io(z.orientation);
    io(z.hunt.phase); io(z.hunt.target); io(z.hunt.tx); io(z.hunt.ty); io(z.hunt.trail); io(z.hunt.hours); io(z.hunt.carcassKg);
    io(z.hunt.meatKg); io(z.hunt.hideKg); io(z.hunt.boneKg); io(z.hunt.workH);
    io(z.alertEventId); io(z.alertChannel); io(z.helpTarget);
}
template <class IO> void visitStructure(IO& io, Structure& s) {
    io(s.id); io(s.type); io(s.x); io(s.y); io(s.progress); io(s.integrity); io(s.ownerId); io(s.capacity); io(s.destroyed);
    io(s.stage); io(s.stageProgress); io(s.stagePaid); io(s.stockWood); io(s.stockFiber); io(s.stockStone); io(s.insulationR);
    io(s.hideKg); io(s.indoorT); io(s.ageDays); io(s.wetness); io(s.occupants);
}
template <class IO> void visitEvent(IO& io, WeatherEvent& e) {
    io(e.id); io(e.type); io(e.x); io(e.y); io(e.radiusCells); io(e.intensity); io(e.vx); io(e.vy); io(e.ageHours); io(e.durationHours);
    io(e.scale); io(e.active);
}
template <class IO> void visitClimate(IO& io, ClimateGlobals& c) {
    io(c.synopticU); io(c.synopticV); io(c.lapseRate); io(c.shear06); io(c.enso); io(c.sstAnomaly); io(c.co2ppm); io(c.frontTimerH);
    io(c.meanT); io(c.meanRh); io(c.meanWind); io(c.totalPrecip); io(c.absorbedSw);
}
} // namespace

std::vector<Record> worldRecords(const World& cw) {
    World& w = const_cast<World&>(cw);   // os visitantes de saída só leem
    std::vector<Record> recs;
    {
        Out o; o.w.u64(w.cfg.seed); o.w.u32(static_cast<std::uint32_t>(w.side())); o.w.i64(w.tick_);
        for (auto s : w.rng.state()) o.w.u64(s);
        o(w.nextCitizenId); o(w.nextStructureId); o(w.nextEventId); o(w.refoundations);
        o(w.birthsToday); o(w.deathsToday); o(w.eventsToday);
        for (auto& c : w.eventCounts) o(c);
        recs.push_back({TagMeta, o.w.take()});
    }
    { Out o; o.w.u32(static_cast<std::uint32_t>(w.cells_.size())); for (auto& c : w.cells_) visitCell(o, c); recs.push_back({TagCells, o.w.take()}); }
    {
        Out o; o.w.u32(static_cast<std::uint32_t>(w.citizens.size()));
        for (auto& z : w.citizens) {
            visitCitizen(o, z);
            o.w.u32(static_cast<std::uint32_t>(z.affinities.size())); for (auto& a : z.affinities) visitAffinity(o, a);
            o.w.u32(static_cast<std::uint32_t>(z.visited.size())); for (auto& b : z.visited) o(b);
        }
        recs.push_back({TagCitizens, o.w.take()});
    }
    {
        Out o; o.w.u32(static_cast<std::uint32_t>(w.structures.size())); for (auto& s : w.structures) visitStructure(o, s);
        o.w.u32(static_cast<std::uint32_t>(w.events.size())); for (auto& e : w.events) visitEvent(o, e);
        recs.push_back({TagStructures, o.w.take()});
    }
    { Out o; for (auto& r : w.resistance) o(r); for (auto& z : w.zoonoticPrevalence) o(z); recs.push_back({TagResistance, o.w.take()}); }
    {
        Out o; visitClimate(o, w.climate);
        o.w.u32(static_cast<std::uint32_t>(w.climate.ensoHistory.size())); for (double d : w.climate.ensoHistory) o.w.f64(d);
        recs.push_back({TagClimate, o.w.take()});
    }
    {
        DailyState d;
        d.stellar = w.scales.state(); d.s0 = w.scales.solarConstant(); d.srng = w.scales.rngState();
        d.treatments = w.treatmentsToday; d.percToday = w.perceptionToday; d.percLast = w.perceptionLastDay;
        d.conv = w.conversationsToday; d.hunts = w.huntsToday; d.logs = w.logToday; d.stages = w.huntStagesToday; d.crafts = w.craftedToday;
        Out o; (void)visitDailyState(o, d);
        recs.push_back({TagDaily, o.w.take()});
    }
    return recs;
}

bool applyWorldRecords(World& w, const std::vector<Record>& recs, std::string* err) {
    auto fail = [&](const char* m) { if (err) *err = m; return false; };
    auto find = [&](std::uint16_t tag) -> const Record* { for (const auto& r : recs) if (r.tag == tag) return &r; return nullptr; };
    const Record* meta = find(TagMeta); const Record* cells = find(TagCells); const Record* cit = find(TagCitizens);
    const Record* st = find(TagStructures); const Record* res = find(TagResistance); const Record* cli = find(TagClimate);
    if (!meta || !cells || !cit || !st || !res || !cli) return fail("registro obrigatorio ausente");

    // 1) Decodifica tudo em temporários; só aplica se TODOS os registros forem válidos (atomicidade).
    In m{Reader(meta->payload.data(), meta->payload.size())};
    const std::uint64_t seed = m.r.u64(); const std::uint32_t side = m.r.u32(); const std::int64_t tick = m.r.i64();
    std::array<std::uint64_t, 4> rs{}; for (auto& s : rs) s = m.r.u64();
    std::uint32_t nc = 0, ns = 0, ne = 0; int refo = 0, bt = 0, dt = 0, et = 0;
    m(nc); m(ns); m(ne); m(refo); m(bt); m(dt); m(et);
    auto evc = w.eventCounts; for (auto& c : evc) m(c);
    if (!m.good() || !m.r.atEnd()) return fail("meta truncada");
    if (seed != w.cfg.seed || static_cast<int>(side) != w.side()) return fail("seed/geometria diferente da configuracao atual");

    In c{Reader(cells->payload.data(), cells->payload.size())};
    if (c.r.u32() != w.cells_.size()) return fail("numero de celulas diferente");
    std::vector<Cell> newCells = w.cells_;
    for (auto& x : newCells) visitCell(c, x);
    if (!c.good() || !c.r.atEnd()) return fail("celulas truncadas");

    In z{Reader(cit->payload.data(), cit->payload.size())};
    const std::uint32_t nz = z.r.u32();
    if (nz > 100000) return fail("contagem de cidadaos implausivel");
    std::vector<Citizen> newCit;
    newCit.reserve(nz);
    for (std::uint32_t i = 0; i < nz && z.good(); ++i) {
        Citizen q; visitCitizen(z, q);
        const std::uint32_t na = z.r.u32(); if (na > 100000) return fail("afinidades implausiveis");
        q.affinities.resize(na); for (auto& a : q.affinities) visitAffinity(z, a);
        const std::uint32_t nv = z.r.u32(); if (nv > 1u << 20) return fail("bitset implausivel");
        q.visited.resize(nv); for (auto& b : q.visited) z(b);
        newCit.push_back(std::move(q));
    }
    if (!z.good() || !z.r.atEnd()) return fail("cidadaos truncados");

    In s{Reader(st->payload.data(), st->payload.size())};
    const std::uint32_t nst = s.r.u32(); if (nst > 100000) return fail("estruturas implausiveis");
    std::vector<Structure> newSt(nst); for (auto& x : newSt) visitStructure(s, x);
    const std::uint32_t nev = s.r.u32(); if (nev > 100000) return fail("eventos implausiveis");
    std::vector<WeatherEvent> newEv(nev); for (auto& e : newEv) visitEvent(s, e);
    if (!s.good() || !s.r.atEnd()) return fail("estruturas/eventos truncados");

    In r{Reader(res->payload.data(), res->payload.size())};
    auto newRes = w.resistance; for (auto& x : newRes) r(x);
    auto newZoo = w.zoonoticPrevalence; for (auto& x : newZoo) r(x);
    if (!r.good() || !r.r.atEnd()) return fail("resistencia truncada");

    In k{Reader(cli->payload.data(), cli->payload.size())};
    ClimateGlobals cg = w.climate; visitClimate(k, cg);
    const std::uint32_t nh = k.r.u32(); if (nh > 100000) return fail("historico ENSO implausivel");
    cg.ensoHistory.clear(); for (std::uint32_t i = 0; i < nh; ++i) cg.ensoHistory.push_back(k.r.f64());
    if (!k.good() || !k.r.atEnd()) return fail("clima truncado");

    // Registro diário (opcional: checkpoints anteriores ao fechamento do Lote 3 não o têm).
    std::optional<DailyState> daily;
    if (const Record* dr = find(TagDaily)) {
        In di{Reader(dr->payload.data(), dr->payload.size())};
        DailyState d;
        if (!visitDailyState(di, d) || !di.good() || !di.r.atEnd()) return fail("registro diario truncado");
        if (!std::isfinite(d.s0) || d.s0 <= 0) return fail("constante solar invalida");
        daily = std::move(d);
    }

    // 2) Aplica (commit).
    w.tick_ = tick; w.rng.setState(rs);
    w.nextCitizenId = nc; w.nextStructureId = ns; w.nextEventId = ne; w.refoundations = refo;
    w.birthsToday = bt; w.deathsToday = dt; w.eventsToday = et; w.eventCounts = evc;
    w.cells_ = std::move(newCells); w.citizens = std::move(newCit); w.structures = std::move(newSt); w.events = std::move(newEv);
    w.resistance = newRes; w.zoonoticPrevalence = newZoo; w.climate = std::move(cg);
    if (daily) {
        w.scales.restore(daily->stellar, daily->s0, daily->srng);
        w.treatmentsToday = daily->treatments; w.perceptionToday = daily->percToday; w.perceptionLastDay = daily->percLast;
        w.conversationsToday = std::move(daily->conv); w.huntsToday = std::move(daily->hunts); w.logToday = std::move(daily->logs);
        w.huntStagesToday = std::move(daily->stages); w.craftedToday = std::move(daily->crafts);
    }
    return true;
}

bool writeFileAtomic(const std::string& path, const Bytes& data, std::string* err) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) { if (err) *err = "nao foi possivel abrir " + tmp; return false; }
        f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        f.flush();
        if (!f) { if (err) *err = "falha de escrita"; return false; }
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) { if (err) *err = "falha no rename atomico"; return false; }
    return true;
}

std::optional<Bytes> readFile(const std::string& path, std::string* err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "arquivo inexistente"; return std::nullopt; }
    f.seekg(0, std::ios::end); const auto n = f.tellg(); f.seekg(0);
    if (n < 0 || n > (std::streamoff{1} << 31)) { if (err) *err = "tamanho invalido"; return std::nullopt; }
    Bytes b(static_cast<std::size_t>(n));
    f.read(reinterpret_cast<char*>(b.data()), n);
    if (!f) { if (err) *err = "falha de leitura"; return std::nullopt; }
    return b;
}

} // namespace girassol::tlv
