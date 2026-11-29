// Projeto Girassol v3.1.0 — Lote 2: casas/ocas por etapas, modelo térmico RC e degradação.
#include "girassol/lifesystems.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(construcao_rc_exato_e_estavel) {
    using namespace build_math;
    // Teorema T9: o passo exato do RC é uma contração para o equilíbrio, para qualquer dt > 0.
    const double ua = envelopeAreaM2(StructureType::Oca) / 1.25, c = thermalMassJK(StructureType::Oca);
    const double teq = indoorEquilibrium(300.0, 600.0, ua);
    CHECK_NEAR(teq, 300.0 + 600.0 / ua, 1e-12);
    for (double dt : {1.0, 3600.0, 86400.0, 1e7}) {
        const double t1 = indoorStep(280.0, 300.0, 600.0, ua, c, dt);
        CHECK(std::fabs(t1 - teq) <= std::fabs(280.0 - teq) + 1e-12);
        CHECK(t1 >= 280.0 - 1e-12 && t1 <= teq + 1e-12);   // sem sobressinal (monotônico)
    }
    // composição: dois passos de dt/2 == um passo de dt (exatidão do semigrupo)
    const double a = indoorStep(indoorStep(280.0, 300.0, 600.0, ua, c, 1800.0), 300.0, 600.0, ua, c, 1800.0);
    CHECK_NEAR(a, indoorStep(280.0, 300.0, 600.0, ua, c, 3600.0), 1e-9);
    // taipa (C maior) amortece mais que palha
    const double uaC = envelopeAreaM2(StructureType::Casa) / 0.65;
    const double dOca = indoorStep(290.0, 305.0, 0.0, ua, c, 3600.0) - 290.0;
    const double dCasa = indoorStep(290.0, 305.0, 0.0, uaC, thermalMassJK(StructureType::Casa), 3600.0) - 290.0;
    CHECK(dCasa < dOca);
}

TEST(construcao_R_por_etapa_e_couro) {
    using namespace build_math;
    for (auto t : {StructureType::Oca, StructureType::Casa}) {
        CHECK(envelopeR(t, BuildStage::Coleta, 0, 1) == 0.0);
        CHECK(envelopeR(t, BuildStage::Estrutura, 0, 1) == 0.0);    // sem cobertura não há envoltória
        const double rc = envelopeR(t, BuildStage::Cobertura, 0, 1);
        const double ro = envelopeR(t, BuildStage::Ocupada, 0, 1);
        const double rh = envelopeR(t, BuildStage::Ocupada, 10, 1);
        CHECK(rc > 0 && ro > rc && rh > ro);
        CHECK(envelopeR(t, BuildStage::Cobertura, 10, 1) == rc);    // couro só conta com a casa ocupada/forrada
        CHECK(envelopeR(t, BuildStage::Ocupada, 0, 0.5) < ro);       // integridade reduz R
        CHECK(envelopeR(t, BuildStage::Ruina, 5, 1) == 0.0);
    }
}

TEST(construcao_degradacao_monotonica) {
    using namespace build_math;
    const double k0 = degradationRate(StructureType::Oca, 0, 2, 0, 5.6, 0);
    const double kr = degradationRate(StructureType::Oca, 10, 2, 0, 5.6, 0.8);
    const double ka = degradationRate(StructureType::Oca, 10, 2, 0, 3.8, 0.8);
    const double kw = degradationRate(StructureType::Oca, 0, 30, 0, 5.6, 0);
    const double kt = degradationRate(StructureType::Oca, 0, 2, 0.8, 5.6, 0);
    CHECK(k0 > 0 && kr > k0 && ka > kr && kw > k0 && kt > k0);
    CHECK(degradationRate(StructureType::Casa, 0, 2, 0, 5.6, 0) < k0);   // taipa dura mais que palha
    double I = 1.0;
    for (int h = 0; h < 1000; ++h) { const double n = decayStep(I, kr, 1.0); CHECK(n <= I && n >= 0.0); I = n; }
    CHECK_NEAR(decayStep(1.0, kr, 1000.0), I, 1e-9);
}

TEST(construcao_etapas_completas_oca_e_casa) {
    for (int tipo = 0; tipo < 2; ++tipo) {
        World w(tu::smallCfg(31 + static_cast<std::uint64_t>(tipo), 16));
        Citizen& z = w.citizens.front();
        z.knowledge |= (tipo == 0 ? TechOca : TechTaipa);
        z.wood = 200; z.fiber = 200; z.stone = 200; z.skillBuild = 0.5; z.mood = 0.8;
        const int before = static_cast<int>(w.structures.size());
        Structure* s = startStructure(w, z);
        CHECK(s != nullptr);
        if (!s) continue;
        CHECK(static_cast<int>(w.structures.size()) == before + 1);
        CHECK(s->type == (tipo == 0 ? StructureType::Oca : StructureType::Casa));
        CHECK(s->stage == BuildStage::Coleta && z.homeId == static_cast<std::int32_t>(s->id));
        const std::uint32_t sid = s->id;
        std::vector<BuildStage> visto{s->stage};
        double lastProg = s->progress;
        for (int h = 0; h < 400; ++h) {
            Structure* st = structureById(w, static_cast<std::int32_t>(sid));
            if (!st || st->stage == BuildStage::Ocupada) break;
            z.x = st->x; z.y = st->y;
            CHECK(workOnStructure(w, z, *st));
            CHECK(st->progress + 1e-12 >= lastProg);
            lastProg = st->progress;
            if (st->stage != visto.back()) visto.push_back(st->stage);
        }
        const Structure* fin = structureById(w, static_cast<std::int32_t>(sid));
        CHECK(fin && fin->stage == BuildStage::Ocupada && fin->progress == 1.0);
        CHECK(visto.size() == 6);   // coleta, fundação, estrutura, cobertura, isolamento, ocupada (em ordem)
        for (std::size_t i = 0; i < visto.size(); ++i) CHECK(static_cast<int>(visto[i]) == static_cast<int>(i));
        CHECK(z.wood < 200 && z.skillBuild > 0.5);
    }
}

TEST(construcao_sem_material_nao_avanca_e_manutencao) {
    World w(tu::smallCfg(33, 16));
    Citizen& z = w.citizens.front();
    z.knowledge |= TechOca; z.wood = 10; z.fiber = 5;
    Structure* s = startStructure(w, z);
    CHECK(s != nullptr);
    if (!s) return;
    z.wood = z.fiber = z.stone = 0;
    CHECK(!workOnStructure(w, z, *s));                // etapa de coleta precisa de 10 madeira + 5 fibra no canteiro
    double mw = 0, mf = 0, ms = 0; missingMaterials(*s, z, mw, mf, ms);
    CHECK(mw == 10 && mf == 5 && ms == 0);
    z.wood = 4; CHECK(!workOnStructure(w, z, *s));    // depósito parcial vai ao canteiro
    CHECK(s->stockWood == 4 && z.wood == 0);
    missingMaterials(*s, z, mw, mf, ms); CHECK(mw == 6);
    // manutenção de estrutura ocupada recupera integridade
    s->stage = BuildStage::Ocupada; s->progress = 1.0; s->integrity = 0.6;
    z.wood = 5; z.fiber = 5;
    CHECK(workOnStructure(w, z, *s));
    CHECK(s->integrity > 0.6);
}

TEST(construcao_abrigo_aquece_a_noite_e_vira_ruina) {
    World w(tu::smallCfg(35, 16));
    Citizen& z = w.citizens.front();
    z.knowledge |= TechOca | TechFogo; z.wood = 10; z.fiber = 5;
    Structure* s = startStructure(w, z);
    CHECK(s != nullptr);
    if (!s) return;
    s->stage = BuildStage::Ocupada; s->progress = 1.0; s->hideKg = 5;
    const std::uint32_t sid = s->id;
    for (auto& o : w.citizens) { o.homeId = static_cast<std::int32_t>(sid); }
    for (int h = 0; h < 48; ++h) {
        for (auto& o : w.citizens) { o.x = s->x; o.y = s->y; }
        stepStructures(w, 3600.0);
    }
    const Structure* st = structureById(w, static_cast<std::int32_t>(sid));
    CHECK(st && st->occupants >= 2);
    if (st) {
        CHECK(st->indoorT > w.cell(st->x, st->y).T);            // ganhos metabólicos (+ fogueira) aquecem o interior
        bool sh = false;
        const double tp = perceivedTemperature(w, w.citizens.front(), &sh);
        CHECK(sh && tp == st->indoorT);
    }
    Structure* m = structureById(w, static_cast<std::int32_t>(sid));
    if (m) m->integrity = 0.105;
    for (int h = 0; h < 24 * 400 && m && !m->destroyed; ++h) stepStructures(w, 3600.0);
    CHECK(m && m->destroyed && m->stage == BuildStage::Ruina);
    if (m) CHECK(w.cell(m->x, m->y).structureId == -1);
}
