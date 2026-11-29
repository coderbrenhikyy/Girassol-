// Projeto Girassol v3.1.0 — cidadãos: fome/sede/curiosidade, casas/ocas, armas/remédios, caça, namoro,
// nascimentos, conversas, rollover com população zerada.
#include "test_util.hpp"

using namespace girassol;

namespace {
struct Tally { int hunts = 0, huntOk = 0, convos = 0, libras = 0, namoro = 0, births = 0, deaths = 0, builds = 0, crafts = 0, discover = 0, days = 0; };
void attach(World& w, Tally& t) {
    w.onDayEnd = [&t](World& ww, const DailySummary& d) {
        ++t.days;
        t.hunts += static_cast<int>(ww.huntsToday.size());
        for (const auto& h : ww.huntsToday) t.huntOk += h.success;
        t.convos += static_cast<int>(ww.conversationsToday.size());
        for (const auto& c : ww.conversationsToday) t.libras += c.libras;
        for (const auto& l : ww.logToday) {
            t.namoro += l.kind == LogKind::Namoro; t.builds += l.kind == LogKind::Construcao;
            t.crafts += l.kind == LogKind::Fabricacao; t.discover += l.kind == LogKind::Descoberta;
        }
        t.births += d.births; t.deaths += d.deaths;
    };
}
} // namespace

TEST(cid_sociedade_emerge_em_um_ano) {
    auto cfg = tu::smallCfg(424242, 32);
    cfg.foundingCitizens = 14;
    World w(cfg);
    Tally t; attach(w, t);
    bool anyMute = false, anyDeaf = false;
    for (const auto& z : w.citizens) { anyMute |= z.mute; anyDeaf |= z.deaf; }
    w.stepN(24 * 365);
    int ocas = 0, casas = 0;
    for (const auto& s : w.structures) if (!s.destroyed && s.progress >= 1.0) (s.type == StructureType::Oca ? ocas : casas)++;
    int weapons = 0, remedies = 0, partners = 0; std::uint32_t know = 0;
    for (const auto& z : w.citizens) if (z.alive) {
        weapons += z.weapon != WeaponType::Nenhuma; for (int r : z.remedies) remedies += r; partners += z.partnerId >= 0; know |= z.knowledge;
    }
    std::printf("    dias=%d pop=%d refund=%d ocas=%d casas=%d armas=%d remedios=%d cacas=%d(ok %d) conversas=%d (libras %d) namoros=%d nasc=%d mortes=%d descobertas=%d\n",
                t.days, w.population(), w.refoundations, ocas, casas, weapons, remedies, t.hunts, t.huntOk, t.convos, t.libras, t.namoro, t.births, t.deaths, t.discover);
    CHECK(t.days == 365);
    CHECK(tu::checkInvariants(w) == 0);
    CHECK_MSG(ocas + casas > 0 || w.refoundations > 0, "nenhuma moradia construida");
    CHECK(t.builds > 0);
    CHECK(t.crafts > 0);
    CHECK(t.hunts > 0);
    CHECK(t.huntOk > 0);
    CHECK(t.convos > 0);
    CHECK(t.namoro > 0);
    CHECK(t.discover > 0);
    CHECK(std::popcount(know) >= 2 || w.refoundations > 0);
    if (anyMute || anyDeaf) CHECK(t.libras > 0);
    (void)weapons; (void)remedies; (void)partners;
}

TEST(cid_necessidades_respondem_a_fome_e_sede) {
    World w(tu::smallCfg(77, 24));
    for (auto& z : w.citizens) { z.gutKcal = 0; z.reserveKcal = 20000; z.waterDeficitL = 4.0; }
    w.stepN(24);
    int recovered = 0, alive = 0;
    for (const auto& z : w.citizens) if (z.alive) { ++alive; recovered += z.waterDeficitL < 4.0; }
    CHECK(alive > 0);
    CHECK_MSG(recovered * 2 >= alive, "a maioria deveria beber agua");
}

TEST(cid_rollover_populacao_zerada_volta_a_mata_nativa) {
    World w(tu::smallCfg(5150, 24));
    w.stepN(24 * 20);
    for (auto& z : w.citizens) if (z.alive) killCitizen(w, z, "teste de rollover");
    CHECK(w.population() == 0);
    bool refounded = false;
    w.onDayEnd = [&](World&, const DailySummary& d) { refounded |= d.refounded; };
    w.stepN(24);
    CHECK(refounded);
    CHECK(w.refoundations == 1);
    CHECK(w.structures.empty());
    for (const auto& c : w.cells_) CHECK(c.structureId == -1);
    CHECK(w.population() >= 2);
    for (const auto& z : w.citizens) { CHECK(z.homeId < 0); CHECK(z.weapon == WeaponType::Nenhuma); }
}

TEST(cid_determinismo_mesma_semente_mesmo_hash) {
    World a(tu::smallCfg(8080, 24)), b(tu::smallCfg(8080, 24)), c(tu::smallCfg(8081, 24));
    a.stepN(24 * 15); b.stepN(24 * 15); c.stepN(24 * 15);
    CHECK(a.stateHash() == b.stateHash());
    CHECK(a.stateHash() != c.stateHash());
    CHECK(a.snapshotJson() == b.snapshotJson());
}
