// Projeto Girassol v3.1.0 — Lote 2: caça em etapas (detecção → rastreamento → abordagem → abate →
// processamento → transporte) e retroalimentação ecológica.
#include "girassol/lifesystems.hpp"
#include "test_util.hpp"

#include <set>

using namespace girassol;

TEST(caca_funcoes_puras) {
    using namespace hunt_math;
    // Koopman: crescente em densidade, visibilidade e habilidade; decrescente em distância; em [0,1)
    CHECK(detectionProbability(0, 1, 1, 0) == 0.0);
    CHECK(detectionProbability(1, 1, 0.5, 0) > detectionProbability(0.5, 1, 0.5, 0));
    CHECK(detectionProbability(1, 1, 0.5, 0) > detectionProbability(1, 0.4, 0.5, 0));
    CHECK(detectionProbability(1, 1, 0.9, 0) > detectionProbability(1, 1, 0.1, 0));
    CHECK(detectionProbability(1, 1, 0.5, 0) > detectionProbability(1, 1, 0.5, 2));
    CHECK(detectionProbability(1e6, 1, 1, 0) <= 1.0);
    // rastro: chuva apaga mais rápido; semigrupo exato
    CHECK(trailDecay(1, 10, 1) < trailDecay(1, 0, 1));
    CHECK_NEAR(trailDecay(trailDecay(0.8, 2, 3), 2, 3), trailDecay(0.8, 2, 6), 1e-12);
    // vento do caçador para a presa denuncia (fator > 1); contra o vento esconde (< 1)
    CHECK(scentFactor(5, 0, 1, 0) > 1.0 && scentFactor(5, 0, -1, 0) < 1.0 && scentFactor(0.1, 0, 1, 0) == 1.0);
    CHECK(killProbability(0.9, 0.8, 1, 5) > killProbability(0.0, 0.8, 1, 5));
    CHECK(killProbability(0.9, 0.8, 1, 5) > killProbability(0.9, 0.8, 1, 200));
    // balanço de massa exato da carcaça (Teorema T13)
    for (double m : {0.3, 4.0, 35.0, 180.0}) for (bool k : {false, true}) {
        const auto y = carcassYield(m, k);
        CHECK_NEAR(y.meatKg + y.hideKg + y.boneKg + y.offalKg, m, 1e-12);
        CHECK(y.meatKg > 0 && y.hideKg > 0 && y.boneKg > 0 && y.offalKg >= 0);
    }
    CHECK(carcassYield(30, true).meatKg > carcassYield(30, false).meatKg);
    CHECK(processingHours(30, true) < processingHours(30, false));
    CHECK(carryCapacityKg(30, 1) > carryCapacityKg(8, 1) && carryCapacityKg(30, 1) > carryCapacityKg(30, 0.2) && carryCapacityKg(75, 1) < carryCapacityKg(30, 1));
}

TEST(caca_maquina_de_estados_completa) {
    World w(tu::smallCfg(51, 20));
    Citizen& z = w.citizens.front();
    z.weapon = WeaponType::ArcoFlecha; z.weaponQuality = 0.9; z.weaponDurability = 1.0; z.skillHunt = 0.9;
    z.boneKnife = 1.0; z.mood = 0.9; z.health = 1.0; z.ageYears = 30;
    z.homeId = -1;
    std::set<int> fases;
    int completas = 0;
    const double hide0 = z.hideKg, bone0 = z.boneKg, food0 = z.foodKcal + z.gutKcal;
    for (int h = 0; h < 2000 && completas < 3; ++h) {
        // presa abundante em volta e dia claro (horário fixo não é necessário: visibilidade noturna só reduz a chance)
        for (int dy = -3; dy <= 3; ++dy) for (int dx = -3; dx <= 3; ++dx)
            if (w.inBounds(z.x + dx, z.y + dy)) w.cell(z.x + dx, z.y + dy).fauna[static_cast<std::size_t>(Taxon::MamiferoHerbivoro)] = 2.0;
        const HuntPhase antes = z.hunt.phase;
        stepHunt(w, z);
        CHECK(z.alive || h > 0);
        if (!z.alive) break;
        z.health = 1.0;   // isola a máquina de estados de ferimentos aleatórios
        fases.insert(static_cast<int>(z.hunt.phase));
        if (antes == HuntPhase::Transporte && z.hunt.phase == HuntPhase::Nenhuma) ++completas;
        if (z.weapon == WeaponType::Nenhuma) { z.weapon = WeaponType::ArcoFlecha; z.weaponQuality = 0.9; z.weaponDurability = 1.0; }
        CHECK(w.inBounds(z.x, z.y));
    }
    CHECK(completas >= 1);
    for (int p = static_cast<int>(HuntPhase::Deteccao); p <= static_cast<int>(HuntPhase::Transporte); ++p) CHECK_MSG(fases.count(p) == 1, huntPhaseName(static_cast<HuntPhase>(p)));
    CHECK(z.hideKg > hide0 && z.boneKg > bone0);
    CHECK(z.foodKcal + z.gutKcal > food0);
    CHECK(!w.huntStagesToday.empty() && !w.huntsToday.empty());
    bool carcacaNoSolo = false;
    for (const auto& c : w.cells_) carcacaNoSolo |= c.carrionKg > 0;
    CHECK(carcacaNoSolo);   // vísceras/restos alimentam necrófagos (retroalimentação)
}

TEST(caca_carcaca_alimenta_necrofagos_e_decai) {
    World w(tu::smallCfg(53, 16));
    for (auto& c : w.cells_) c.carrionKg = 0;
    Cell& c = w.cell(8, 8);
    c.carrionKg = 40;
    const double lit0 = c.litter;
    w.stepN(24 * 5);
    CHECK(w.cell(8, 8).carrionKg < 40);
    CHECK(w.cell(8, 8).carrionKg >= 0);
    CHECK(w.cell(8, 8).litter > lit0 - 1.0);
    CHECK(tu::checkInvariants(w) == 0);
}
