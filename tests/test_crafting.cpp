// Projeto Girassol v3.1.0 — Lote 2: armas e remédios por receitas, matriz de eficácia e resistência.
#include "girassol/lifesystems.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(fabricacao_tabelas_consistentes) {
    CHECK(static_cast<int>(weaponTable().size()) == kWeaponTypes);
    for (int i = 0; i < kWeaponTypes; ++i) {
        const auto& s = weaponTable()[static_cast<std::size_t>(i)];
        CHECK(static_cast<int>(s.type) == i);
        CHECK(s.hunt >= 0 && s.hunt <= 1 && s.wear >= 0 && s.wear < 0.2 && s.stealth >= 0 && s.stealth <= 1);
        CHECK(std::string(weaponName(static_cast<WeaponType>(i))) != "?");
    }
    for (int r = 0; r < kRemedyTypes; ++r) CHECK(std::string(remedyName(static_cast<RemedyType>(r))) != "?");
    CHECK(std::string(remedyName(static_cast<RemedyType>(99))) == "?");
    int armas = 0, remedios = 0, ferramentas = 0;
    std::array<bool, kRemedyTypes> cobre{};
    for (const auto& r : recipeTable()) {
        CHECK(r.hours > 0 && r.wood >= 0 && r.fiber >= 0 && r.stone >= 0 && r.herbs >= 0 && r.bone >= 0);
        if (r.kind == RecipeKind::Arma) { ++armas; CHECK(r.output > 0 && r.output < kWeaponTypes); }
        if (r.kind == RecipeKind::Remedio) { ++remedios; CHECK(r.output >= 0 && r.output < kRemedyTypes); cobre[static_cast<std::size_t>(r.output)] = true; }
        if (r.kind == RecipeKind::Ferramenta) ++ferramentas;
    }
    CHECK(armas >= 5 && remedios == kRemedyTypes && ferramentas >= 1);
    for (bool b : cobre) CHECK(b);   // todo remédio tem receita
}

TEST(fabricacao_melhor_remedio_coincide_com_tabela_de_patogenos) {
    for (int p = 0; p < kPathogens; ++p) {
        const int best = bestRemedyFor(p);
        CHECK_MSG(best == pathogenTable()[static_cast<std::size_t>(p)].remedy, pathogenTable()[static_cast<std::size_t>(p)].nome);
        for (int r = 0; r < kRemedyTypes; ++r) {
            const double e = remedyEfficacy(static_cast<RemedyType>(r), p);
            CHECK(e >= 0.0 && e <= 1.0);
            CHECK(e <= remedyEfficacy(static_cast<RemedyType>(best), p) + 1e-12);
        }
    }
    CHECK(remedyEfficacy(RemedyType::Cataplasma, -1) > remedyEfficacy(RemedyType::SoroCaseiro, -1));   // ferida
    CHECK(!resistanceApplies(0) && resistanceApplies(5));   // vírus não; leptospira sim
}

TEST(fabricacao_replicador_exato_e_limitado) {
    using craft_math::resistanceStep;
    // Teorema T12: logística exata ⇒ composição de passos == passo único; limites [1e-4, 0.95]
    double r = 0.01;
    for (int d = 0; d < 10; ++d) r = resistanceStep(r, 1.0, 0.25, 0.02, 1.0);
    CHECK_NEAR(r, resistanceStep(0.01, 1.0, 0.25, 0.02, 10.0), 1e-12);
    CHECK(r > 0.01);
    double q = 0.3;
    for (int d = 0; d < 400; ++d) { const double n = resistanceStep(q, 0.0, 0.25, 0.02, 1.0); CHECK(n <= q + 1e-15); q = n; }
    CHECK(q < 0.01);   // sem pressão de tratamento o custo de aptidão faz a resistência regredir
    for (double u : {0.0, 0.3, 1.0}) for (double r0 : {0.0, 0.5, 1.0}) {
        const double v = resistanceStep(r0, u, 0.25, 0.02, 30.0);
        CHECK(v >= 1e-4 && v <= 0.95);
    }
}

TEST(fabricacao_receitas_consomem_insumos_e_registram) {
    World w(tu::smallCfg(41, 16));
    Citizen& z = w.citizens.front();
    z.knowledge |= TechArco | TechCordoaria | TechSoro | TechOsso | TechLanca;
    z.wood = 10; z.fiber = 10; z.waterL = 3; z.boneKg = 2; z.skillCraft = 0.5;
    const Recipe* arco = nullptr; const Recipe* soro = nullptr; const Recipe* faca = nullptr;
    for (const auto& r : recipeTable()) {
        if (std::string(r.nome) == "arco e flecha") arco = &r;
        if (std::string(r.nome) == "soro caseiro") soro = &r;
        if (std::string(r.nome) == "faca de osso") faca = &r;
    }
    CHECK(arco && soro && faca);
    if (!arco || !soro || !faca) return;
    const double w0 = z.wood, f0 = z.fiber;
    CHECK(craft(w, z, *arco));
    CHECK(z.weapon == WeaponType::ArcoFlecha && z.weaponQuality > 0.3 && z.weaponDurability > 0.5);
    CHECK_NEAR(z.wood, w0 - arco->wood, 1e-12); CHECK_NEAR(z.fiber, f0 - arco->fiber, 1e-12);
    CHECK(craft(w, z, *soro));
    CHECK(z.remedies[static_cast<std::size_t>(RemedyType::SoroCaseiro)] == 1);
    CHECK(craft(w, z, *faca));
    CHECK(z.boneKnife > 0.5);
    CHECK(w.craftedToday.size() == 3);
    Citizen pobre = z; pobre.wood = 0; pobre.fiber = 0;
    CHECK(!canCraft(pobre, *arco, w.cell(pobre.x, pobre.y)));
    Citizen leigo = z; leigo.knowledge = 0;
    CHECK(!canCraft(leigo, *arco, w.cell(leigo.x, leigo.y)));
    // desgaste por uso: presas maiores e chuva desgastam mais
    CHECK(craft_math::wearPerUse(0.04, 60, false) > craft_math::wearPerUse(0.04, 5, false));
    CHECK(craft_math::wearPerUse(0.04, 5, true) > craft_math::wearPerUse(0.04, 5, false));
    CHECK(craft_math::weaponEffectiveness(0.9, 1.0, 0.0) < craft_math::weaponEffectiveness(0.9, 1.0, 1.0));
}

TEST(fabricacao_resistencia_sobe_com_tratamento_diario) {
    World w(tu::smallCfg(43, 16));
    const int p = 5;   // leptospirose (bactéria)
    w.citizens.front().inf[p].st = InfState::I;
    for (int d = 0; d < 60; ++d) { w.treatmentsToday[p] = 3; stepResistanceDaily(w); }
    CHECK(w.resistance[p] > 0.1);
    CHECK(w.resistance[0] == 0.0);   // vírus: sem resistência a remédios herbais
    const double alto = w.resistance[p];
    for (int d = 0; d < 120; ++d) { w.treatmentsToday[p] = 0; stepResistanceDaily(w); }
    CHECK(w.resistance[p] < alto);
}
