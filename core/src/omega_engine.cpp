// Projeto Girassol v3.1.0 — omega_engine.cpp (Lote 3)
// GiraV10OmegaEngine: orquestração V1–V10, marcos de descoberta, justiça restaurativa, JSON da aba
// Mundo e registros TLV do estado Omega (complementares ao SQLite WAL).
#include "girassol/detmath.hpp"
#include "girassol/omega.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace girassol::omega {

namespace {
std::string esc(const std::string& s) {
    std::string o; o.reserve(s.size() + 8);
    for (const char ch : s) {
        if (ch == '"' || ch == '\\') { o += '\\'; o += ch; }
        else if (static_cast<unsigned char>(ch) < 0x20) o += ' ';
        else o += ch;
    }
    return o;
}
double r4(double v) { return std::isfinite(v) ? std::round(v * 10000.0) / 10000.0 : 0.0; }
Citizen* findC(World& w, std::uint32_t id) {
    for (auto& z : w.citizens) if (z.id == id) return &z;
    return nullptr;
}
Affinity* aff(Citizen& a, std::uint32_t other) {
    for (auto& f : a.affinities) if (f.other == other) return &f;
    return nullptr;
}
std::uint64_t pairKey(std::uint32_t a, std::uint32_t b) {
    const auto lo = std::min(a, b), hi = std::max(a, b);
    return (static_cast<std::uint64_t>(lo) << 32) | hi;
}
const char* stageName(JusticeStage s) {
    static const char* k[] = {"Escuta", "Reconhecimento", "Reparação", "Reintegração", "Encerrado"};
    return k[static_cast<int>(s)];
}
struct MsDef { int id; const char* name; };
const MsDef kMilestones[] = {
    {1, "Domínio do fogo"}, {2, "Ferramentas de pedra"}, {3, "Primeira oca habitada"}, {4, "Primeira casa de taipa"},
    {5, "Primeira caça bem-sucedida"}, {6, "Primeiro tratamento com remédio"}, {7, "Primeiro nascimento"},
    {8, "LIBRAS emergente"}, {9, "Cerâmica"}, {10, "Primeiro ensaio duplo-cego decidido"},
    {11, "Primeiro dialeto divergente"}, {12, "Primeira reconciliação restaurativa"}, {13, "População dobrou"},
    {14, "Primeiro sonho consolidado"}, {15, "Meliponicultura"}, {16, "Curtume"},
};
constexpr std::uint16_t kOmegaVersion = 1;
} // namespace

GiraV10OmegaEngine::GiraV10OmegaEngine(const World& w)
    : rng_(w.cfg.seed ^ 0x0E6A10F00DULL), cog_(w.cfg.seed) {
    strata_.init(w);
    const auto& P = pathogenTable();
    for (int p = 0; p < kPathogens; ++p) coevo_.virulence[static_cast<std::size_t>(p)] = 0.5 / std::max(1.0, P[static_cast<std::size_t>(p)].infectDays);
    for (const auto& m : kMilestones) milestones_.push_back({m.id, m.name, -1});
    cam_.x.x = cam_.targetX = w.side() / 2.0; cam_.y.x = cam_.targetY = w.side() / 2.0; cam_.h.x = cam_.targetH;
}

void GiraV10OmegaEngine::step(World& w) {
    strata_.step(w, 1.0);
    if (++hoursSinceDrainage_ >= 24) { strata_.recomputeDrainage(w); hoursSinceDrainage_ = 0; }
    stepFire(w);
    stepDemography(w);
    cog_.step(w, std::max(1, cognitionEveryTicks));
}

void GiraV10OmegaEngine::markMilestone(int id, std::int64_t tick) {
    for (auto& m : milestones_) if (m.id == id && m.tick < 0) { m.tick = tick; dayOut_.milestonesReached.push_back(m); }
}

void GiraV10OmegaEngine::stepMilestones(World& w) {
    std::uint32_t know = 0;
    for (const auto& z : w.citizens) if (z.alive) know |= z.knowledge;
    const auto t = w.tick();
    const std::size_t before = dayOut_.milestonesReached.size();
    if (know & TechFogo) markMilestone(1, t);
    if (know & TechPedra) markMilestone(2, t);
    for (const auto& s : w.structures) if (!s.destroyed && s.stage == BuildStage::Ocupada) markMilestone(s.type == StructureType::Oca ? 3 : 4, t);
    for (const auto& h : w.huntsToday) if (h.success) ++huntsOk_;
    if (huntsOk_ > 0) markMilestone(5, t);
    int tr = 0; for (int x : w.treatmentsToday) tr += x;
    if (tr > 0) markMilestone(6, t);
    if (birthsSeen_ > 0) markMilestone(7, t);
    if (know & TechLibras) markMilestone(8, t);
    if (know & TechCeramica) markMilestone(9, t);
    for (const auto& tri : cog_.epistemic().trials()) if (tri.verdict != cog::Verdict::Indeciso) { markMilestone(10, t); break; }
    if (cog_.stats().dialectDistance > 0.25) markMilestone(11, t);
    if (w.population() >= 2 * std::max(1, w.cfg.foundingCitizens)) markMilestone(13, t);
    if (cog_.stats().dreams > 0) markMilestone(14, t);
    if (know & TechMeliponicultura) markMilestone(15, t);
    if (know & TechCurtume) markMilestone(16, t);
    for (std::size_t i = before; i < dayOut_.milestonesReached.size(); ++i)
        w.log(LogKind::Descoberta, 0, "Marco de descoberta: " + dayOut_.milestonesReached[i].name);
}

void GiraV10OmegaEngine::stepJusticeDaily(World& w) {
    const auto now = w.tick();
    // 1) avança casos abertos (uma etapa por dia; qualquer parte morta encerra o caso)
    for (auto& cs : cases_) {
        if (cs.stage == JusticeStage::Encerrado) continue;
        Citizen* off = findC(w, cs.offender);
        Citizen* vic = findC(w, cs.victim);
        if (!off || !vic || !off->alive || !vic->alive) { cs.stage = JusticeStage::Encerrado; cs.closed = now; dayOut_.justiceChanged.push_back(cs); continue; }
        switch (cs.stage) {
            case JusticeStage::Escuta: cs.stage = JusticeStage::Reconhecimento; break;
            case JusticeStage::Reconhecimento: cs.stage = JusticeStage::Reparacao; break;
            case JusticeStage::Reparacao: {
                const double give = std::min(500.0, 0.3 * std::max(0.0, off->foodKcal));
                off->foodKcal -= give; vic->foodKcal += give; cs.reparationKcal += give;
                cs.stage = JusticeStage::Reintegracao; break;
            }
            case JusticeStage::Reintegracao: {
                if (feedbackEnabled) for (auto [a, b] : {std::pair{off, vic}, std::pair{vic, off}}) {
                    if (Affinity* f = aff(*a, b->id)) {
                        f->conflict *= 0.4; f->trust = clampSafe(f->trust + 0.1, 0.0, 1.0);
                    }
                }
                cs.stage = JusticeStage::Encerrado; cs.closed = now;
                lastClosedPair_[pairKey(cs.offender, cs.victim)] = now;
                if (cs.reparationKcal > 0 && !cs.recidivism) markMilestone(12, now);
                w.log(LogKind::Conversa, cs.victim, "Círculo restaurativo concluído: " + off->name + " e " + vic->name + " reconciliados");
                break;
            }
            default: break;
        }
        dayOut_.justiceChanged.push_back(cs);
    }
    // 2) abre novos casos quando o conflito percebido ultrapassa 0,6
    std::unordered_map<std::uint64_t, bool> open;
    for (const auto& cs : cases_) if (cs.stage != JusticeStage::Encerrado) open[pairKey(cs.offender, cs.victim)] = true;
    for (auto& v : w.citizens) {
        if (!v.alive) continue;
        for (const auto& f : v.affinities) {
            if (f.conflict < 0.6) continue;
            const auto key = pairKey(v.id, f.other);
            if (open.count(key)) continue;
            Citizen* off = findC(w, f.other);
            if (!off || !off->alive) continue;
            JusticeCase cs;
            cs.id = nextCase_++; cs.victim = v.id; cs.offender = off->id; cs.opened = now; cs.harm = f.conflict;
            auto it = lastClosedPair_.find(key);
            cs.recidivism = it != lastClosedPair_.end() && now - it->second <= 30 * 24;
            cases_.push_back(cs); open[key] = true;
            dayOut_.justiceChanged.push_back(cs);
            w.log(LogKind::Conversa, v.id, "Caso restaurativo aberto entre " + v.name + " e " + off->name);
        }
    }
    if (cases_.size() > 256) {
        std::vector<JusticeCase> keep;
        const std::size_t drop = cases_.size() - 256;
        std::size_t dropped = 0;
        for (auto& c : cases_) { if (c.stage == JusticeStage::Encerrado && dropped < drop) { ++dropped; continue; } keep.push_back(c); }
        cases_ = std::move(keep);
    }
}

void GiraV10OmegaEngine::onDayEnd(World& w, const DailySummary& d) {
    birthsSeen_ += d.births;
    stepCoevolutionDaily(w);
    stepEconomyDaily(w, d);
    stepJusticeDaily(w);
    // Ajuste Gompertz–Makeham por MLE quando há óbitos suficientes (senão mantém o prior).
    int deaths = 0; for (const auto& o : lifeObs_) deaths += o.died ? 1 : 0;
    if (lifeObs_.size() >= 20 && deaths >= 3) {
        const auto fit = demo_math::fitMle(lifeObs_, gm_);
        if (std::isfinite(fit.lambda) && std::isfinite(fit.alpha) && std::isfinite(fit.beta)) gm_ = fit;
    }
    stepMilestones(w);
    for (auto& f : cog_.factsToday) dayOut_.facts.push_back(std::move(f));
    for (auto& f : cog_.dreamsToday) dayOut_.dreams.push_back(std::move(f));
    cog_.factsToday.clear(); cog_.dreamsToday.clear();
    dayOut_.metricsJson = json(w);
    fire_.burnedHaToday = 0; fire_.roofIgnitions = 0; fire_.structuresDamaged = 0;
}

std::string GiraV10OmegaEngine::json(const World& w) const {
    std::ostringstream j;
    const auto& b = strata_.lastBalance();
    j << "{\"engine\":\"GiraV10OmegaEngine\",\"tick\":" << w.tick()
      << ",\"strata\":{\"storageM\":" << r4(strata_.totalStorageM()) << ",\"maxDischargeM3s\":" << r4(strata_.maxDischarge())
      << ",\"basins\":" << strata_.basins() << ",\"meanWaterTableM\":" << r4(strata_.meanWaterTableDepth())
      << ",\"precipM\":" << r4(b.precipM) << ",\"etM\":" << r4(b.etM) << ",\"exportM\":" << r4(b.exportM)
      << ",\"massResidualM\":" << b.residual() << ",\"sedimentDetachedKg\":" << r4(b.sedimentDetachedKg)
      << ",\"sedimentDepositedKg\":" << r4(b.sedimentDepositedKg) << ",\"sedimentExportKg\":" << r4(b.sedimentExportKg) << '}';
    j << ",\"fire\":{\"burningCells\":" << fire_.burningCells << ",\"maxRosMMin\":" << r4(fire_.maxRosMMin)
      << ",\"maxByramKwM\":" << r4(fire_.maxByramKwM) << ",\"meanFlameM\":" << r4(fire_.meanFlameM)
      << ",\"burnedHaToday\":" << r4(fire_.burnedHaToday) << ",\"roofIgnitions\":" << fire_.roofIgnitions << '}';
    int deaths = 0; for (const auto& o : lifeObs_) deaths += o.died ? 1 : 0;
    j << ",\"demography\":{\"lambda\":" << gm_.lambda << ",\"alpha\":" << gm_.alpha << ",\"beta\":" << r4(gm_.beta)
      << ",\"mrdtYears\":" << r4(girassol::dm::log(2.0) / gm_.beta) << ",\"e0\":" << r4(demo_math::lifeExpectancy(gm_, 0.0))
      << ",\"e20\":" << r4(demo_math::lifeExpectancy(gm_, 20.0)) << ",\"observations\":" << lifeObs_.size() << ",\"deaths\":" << deaths << '}';
    const auto& P = pathogenTable();
    const double mu = 1.0 / (std::max(10.0, demo_math::lifeExpectancy(gm_, 0.0)) * 365.0);
    j << ",\"coevolution\":{\"days\":" << coevo_.days << ",\"pathogens\":[";
    for (int p = 0; p < kPathogens; ++p) {
        const auto up = static_cast<std::size_t>(p);
        j << (p ? "," : "") << "{\"name\":\"" << esc(P[up].nome) << "\",\"virulence\":" << r4(coevo_.virulence[up])
          << ",\"optimal\":" << r4(coevo_math::optimalVirulence(1.0 / std::max(0.5, P[up].infectDays), mu))
          << ",\"hostResistance\":" << r4(coevo_.hostResistance[up]) << '}';
    }
    j << "],\"preyVigilance\":" << r4(coevo_.preyVigilance) << ",\"hunterSkill\":" << r4(coevo_.hunterSkill)
      << ",\"flowerDepth\":" << r4(coevo_.flowerDepth) << ",\"pollinatorTongue\":" << r4(coevo_.pollinatorTongue) << '}';
    j << ",\"economy\":{\"solved\":" << (econ_.solved ? "true" : "false") << ",\"rhoBound\":" << r4(econ_math::spectralRadiusBound(econ_math::technicalCoefficients()))
      << ",\"metabolicMJDay\":" << r4(econ_.metabolicMJDay) << ",\"deliveryEfficiency\":" << r4(econ_.exergyEfficiency)
      << ",\"entropyJPerKDay\":" << r4(econ_.entropyJPerKDay) << ",\"cumulativeOutputMJ\":" << r4(econ_.cumulativeOutputMJ) << ",\"sectors\":[";
    for (int s = 0; s < kSectors; ++s) {
        const auto us = static_cast<std::size_t>(s);
        j << (s ? "," : "") << "{\"name\":\"" << sectorName(s) << "\",\"demand\":" << r4(econ_.finalDemand[us])
          << ",\"output\":" << r4(econ_.grossOutput[us]) << ",\"embodied\":" << r4(econ_.embodiedIntensity[us]) << '}';
    }
    j << "]},\"milestones\":[";
    bool first = true;
    for (const auto& m : milestones_) {
        j << (first ? "" : ",") << "{\"id\":" << m.id << ",\"name\":\"" << esc(m.name) << "\",\"tick\":" << m.tick << '}';
        first = false;
    }
    int open = 0, closed = 0, recid = 0;
    for (const auto& c : cases_) { (c.stage == JusticeStage::Encerrado ? closed : open)++; recid += c.recidivism ? 1 : 0; }
    j << "],\"justice\":{\"open\":" << open << ",\"closed\":" << closed << ",\"recidivism\":" << recid << ",\"recent\":[";
    first = true;
    const std::size_t from = cases_.size() > 6 ? cases_.size() - 6 : 0;
    for (std::size_t i = from; i < cases_.size(); ++i) {
        const auto& c = cases_[i];
        j << (first ? "" : ",") << "{\"id\":" << c.id << ",\"offender\":" << c.offender << ",\"victim\":" << c.victim
          << ",\"stage\":\"" << stageName(c.stage) << "\",\"reparationKcal\":" << r4(c.reparationKcal) << ",\"recidivism\":" << (c.recidivism ? "true" : "false") << '}';
        first = false;
    }
    const auto& cs = cog_.stats();
    j << "]},\"cognition\":{\"episodes\":" << cs.episodesStored << ",\"dreams\":" << cs.dreams << ",\"thoughts\":" << cs.thoughts
      << ",\"llmThoughts\":" << cs.llmThoughts << ",\"grammarRejects\":" << cs.grammarRejects << ",\"falseBeliefs\":" << cs.falseBeliefs
      << ",\"dialectDistance\":" << r4(cs.dialectDistance) << ",\"tsetlinAccuracy\":" << r4(cs.tsetlinAccuracy)
      << ",\"trialsAccepted\":" << cs.trialsAccepted << ",\"trialsRejected\":" << cs.trialsRejected << '}'
      << ",\"biosphere\":{\"fidelity\":" << bio_.fidelity() << ",\"thermalC\":" << r4(bio_.thermal().lastTempC())
      << ",\"loraEvaluations\":" << gate_.evaluations() << ",\"loraPromoted\":" << gate_.promoted().size() << '}'
      << ",\"silentVigil\":" << (silentVigil() ? "true" : "false") << '}';
    return j.str();
}

// ═════════════ V10 registros TLV ═════════════
std::vector<tlv::Record> GiraV10OmegaEngine::records() const {
    std::vector<tlv::Record> out;
    auto rec = [&](std::uint16_t off, auto&& fn) {
        tlv::Writer o; o.u16(kOmegaVersion); fn(o);
        out.push_back({static_cast<std::uint16_t>(tlv::TagOmegaFirst + off), o.take()});
    };
    rec(0, [&](tlv::Writer& o) {
        for (auto s : rng_.state()) o.u64(s);
        o.u32(nextCase_); o.f64(thunderClockS_); o.u32(static_cast<std::uint32_t>(hoursSinceDrainage_));
        o.u32(static_cast<std::uint32_t>(birthsSeen_)); o.u32(static_cast<std::uint32_t>(huntsOk_)); o.u64(audioCounter_);
    });
    rec(1, [&](tlv::Writer& o) { strata_.write(o); });
    rec(2, [&](tlv::Writer& o) {
        o.f64(gm_.lambda); o.f64(gm_.alpha); o.f64(gm_.beta);
        std::vector<std::pair<std::uint32_t, std::size_t>> pairs(lifeIndex_.begin(), lifeIndex_.end());  // det-ok: std::sort logo abaixo
        std::sort(pairs.begin(), pairs.end());
        o.u32(static_cast<std::uint32_t>(lifeObs_.size()));
        for (const auto& ob : lifeObs_) { o.f64(ob.entry); o.f64(ob.exit); o.u8(ob.died ? 1 : 0); }
        o.u32(static_cast<std::uint32_t>(pairs.size()));
        for (const auto& [id, k] : pairs) { o.u32(id); o.u32(static_cast<std::uint32_t>(k)); }
    });
    rec(3, [&](tlv::Writer& o) {
        for (double v : coevo_.hostResistance) o.f64(v);
        for (double v : coevo_.virulence) o.f64(v);
        o.f64(coevo_.preyVigilance); o.f64(coevo_.hunterSkill); o.f64(coevo_.flowerDepth); o.f64(coevo_.pollinatorTongue);
        o.u32(static_cast<std::uint32_t>(coevo_.days));
    });
    rec(4, [&](tlv::Writer& o) { o.f64(econ_.cumulativeOutputMJ); });
    rec(5, [&](tlv::Writer& o) {
        o.u32(static_cast<std::uint32_t>(milestones_.size()));
        for (const auto& m : milestones_) { o.u32(static_cast<std::uint32_t>(m.id)); o.i64(m.tick); }
    });
    rec(6, [&](tlv::Writer& o) {
        o.u32(static_cast<std::uint32_t>(cases_.size()));
        for (const auto& c : cases_) {
            o.u32(c.id); o.u32(c.offender); o.u32(c.victim); o.i64(c.opened); o.i64(c.closed);
            o.f64(c.harm); o.f64(c.reparationKcal); o.u8(static_cast<std::uint8_t>(c.stage)); o.u8(c.recidivism ? 1 : 0);
        }
        std::vector<std::pair<std::uint64_t, std::int64_t>> lc(lastClosedPair_.begin(), lastClosedPair_.end());  // det-ok: std::sort logo abaixo
        std::sort(lc.begin(), lc.end());
        o.u32(static_cast<std::uint32_t>(lc.size()));
        for (const auto& [k, t] : lc) { o.u64(k); o.i64(t); }
    });
    rec(7, [&](tlv::Writer& o) {
        o.u8(static_cast<std::uint8_t>(cam_.mode)); o.f64(cam_.x.x); o.f64(cam_.y.x); o.f64(cam_.h.x);
        o.f64(cam_.targetX); o.f64(cam_.targetY); o.u32(cam_.follow);
    });
    // Lema L9 completo: a cognição (0x200–0x205) acompanha o checkpoint Omega.
    for (auto& r : cog_.records()) out.push_back(std::move(r));
    return out;
}

bool GiraV10OmegaEngine::applyRecords(const std::vector<tlv::Record>& recs) {
    // Decodifica tudo em temporários; só aplica se todos os registros Omega forem válidos (atômico).
    auto rngS = rng_.state(); auto nc = nextCase_; auto th = thunderClockS_; auto hd = hoursSinceDrainage_;
    auto bs = birthsSeen_; auto ho = huntsOk_; auto ac = audioCounter_;
    GiraStrata st = strata_; GmParams gm = gm_; auto lo = lifeObs_; auto li = lifeIndex_;
    CoevoState co = coevo_; double cum = econ_.cumulativeOutputMJ; auto ms = milestones_; auto cs = cases_; auto lc = lastClosedPair_;
    ObserverCamera cam = cam_;
    int seen = 0;
    for (const auto& r : recs) {
        if (r.tag < tlv::TagOmegaFirst || r.tag >= tlv::TagOmegaFirst + 0x100) continue;
        tlv::Reader in(r.payload.data(), r.payload.size());
        if (in.u16() != kOmegaVersion) return false;
        const int off = r.tag - tlv::TagOmegaFirst;
        switch (off) {
            case 0: {
                for (auto& s : rngS) s = in.u64();
                nc = in.u32(); th = in.f64(); hd = static_cast<int>(in.u32()); bs = static_cast<int>(in.u32()); ho = static_cast<int>(in.u32()); ac = in.u64();
                break;
            }
            case 1: if (!st.read(in)) return false; break;
            case 2: {
                gm.lambda = in.f64(); gm.alpha = in.f64(); gm.beta = in.f64();
                const auto n = in.u32();
                if (!in.ok() || n > in.remaining() / 17) return false;
                lo.assign(n, {});
                for (auto& ob : lo) { ob.entry = in.f64(); ob.exit = in.f64(); ob.died = in.u8() != 0; }
                const auto m = in.u32();
                if (!in.ok() || m > in.remaining() / 8) return false;
                li.clear();
                for (std::uint32_t i = 0; i < m; ++i) { const auto id = in.u32(); const auto k = in.u32(); if (k >= n) return false; li[id] = k; }
                break;
            }
            case 3: {
                for (auto& v : co.hostResistance) v = in.f64();
                for (auto& v : co.virulence) v = in.f64();
                co.preyVigilance = in.f64(); co.hunterSkill = in.f64(); co.flowerDepth = in.f64(); co.pollinatorTongue = in.f64();
                co.days = static_cast<int>(in.u32());
                break;
            }
            case 4: cum = in.f64(); break;
            case 5: {
                const auto n = in.u32();
                if (!in.ok() || n > 64) return false;
                for (std::uint32_t i = 0; i < n; ++i) {
                    const int id = static_cast<int>(in.u32()); const auto t = in.i64();
                    for (auto& m : ms) if (m.id == id) m.tick = t;
                }
                break;
            }
            case 6: {
                const auto n = in.u32();
                if (!in.ok() || n > in.remaining() / 46) return false;
                cs.assign(n, {});
                for (auto& c : cs) {
                    c.id = in.u32(); c.offender = in.u32(); c.victim = in.u32(); c.opened = in.i64(); c.closed = in.i64();
                    c.harm = in.f64(); c.reparationKcal = in.f64();
                    const auto sg = in.u8(); if (sg > static_cast<std::uint8_t>(JusticeStage::Encerrado)) return false;
                    c.stage = static_cast<JusticeStage>(sg); c.recidivism = in.u8() != 0;
                }
                const auto m = in.u32();
                if (!in.ok() || m > in.remaining() / 16) return false;
                lc.clear();
                for (std::uint32_t i = 0; i < m; ++i) { const auto k = in.u64(); lc[k] = in.i64(); }
                break;
            }
            case 7: {
                const auto md = in.u8(); if (md > 2) return false;
                cam.mode = static_cast<CameraMode>(md); cam.x.x = in.f64(); cam.y.x = in.f64(); cam.h.x = in.f64();
                cam.targetX = in.f64(); cam.targetY = in.f64(); cam.follow = in.u32();
                cam.x.v = cam.y.v = cam.h.v = 0;
                break;
            }
            default: break;
        }
        if (!in.ok() || !in.atEnd()) return false;
        ++seen;
    }
    if (seen == 0) return false;
    // Cognição: se presente, precisa ser íntegra (decodificada antes de qualquer mutação); checkpoints
    // antigos (Lote 3 inicial, sem 0x200–0x205) mantêm a cognição atual.
    bool hasCog = false;
    for (const auto& r : recs) if (r.tag >= cog::CognitionSystem::kTagFirst && r.tag <= cog::CognitionSystem::kTagLast) { hasCog = true; break; }
    if (hasCog) {
        cog::CognitionSystem probe(0);
        if (!probe.applyRecords(recs)) return false;
        cog_ = std::move(probe);
    }
    rng_.setState(rngS); nextCase_ = nc; thunderClockS_ = th; hoursSinceDrainage_ = hd; birthsSeen_ = bs; huntsOk_ = ho; audioCounter_ = ac;
    strata_ = std::move(st); gm_ = gm; lifeObs_ = std::move(lo); lifeIndex_ = std::move(li); coevo_ = co;
    econ_.cumulativeOutputMJ = cum; milestones_ = std::move(ms); cases_ = std::move(cs); lastClosedPair_ = std::move(lc); cam_ = cam;
    return true;
}

} // namespace girassol::omega
