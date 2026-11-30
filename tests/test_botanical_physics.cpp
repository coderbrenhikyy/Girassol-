// Projeto Girassol — testes da botânica (Murray, folhas, Euler–Bernoulli) e da física local de 2 km.
#include "girassol/GirassolBotanicalSystem.hpp"
#include "girassol/GirassolLocalPhysics.hpp"
#include "test_util.hpp"

#include <cmath>
#include <cstdio>

using namespace girassol;

TEST(botanica_lei_de_murray_em_todas_as_bifurcacoes_e_folhas_individuais) {
    for (auto sp : {bot::Species::AlpinePine, bot::Species::Cedar, bot::Species::Broadleaf}) {
        bot::TreeParams p; p.species = sp; p.height = sp == bot::Species::Broadleaf ? 15.0f : 22.0f; p.seed = 3;
        const bot::TreeModel t = bot::generateTree(p);
        double worst = 0;
        for (const auto& f : t.forks) {
            double sum = 0; for (float r : f.childRadii) sum += static_cast<double>(r) * r * r;
            worst = std::max(worst, std::fabs(sum / (static_cast<double>(f.parentRadius) * f.parentRadius * f.parentRadius) - 1.0));
        }
        std::printf("    %-16s altura %.1f m, copa %.1f m, %u galhos, %zu bifurcações (erro Murray máx %.2e), %u folhas\n",
                    bot::speciesName(sp), static_cast<double>(t.height), static_cast<double>(t.crownRadius), t.branchCount, t.forks.size(), worst, t.leafCount());
        CHECK(worst < 1e-4);
        CHECK(t.forks.size() > 20);
        CHECK(t.leafCount() > 300 && t.leafCount() < 12000);   // orçamento móvel por árvore
        CHECK(t.leafIndices.size() == static_cast<std::size_t>(t.leafCount()) * 6);
        CHECK(t.crownRadius > 1.0f);
        // nada de esferas: as folhas ficam espalhadas por um volume (a variância radial não é concentrada numa casca)
        double r2 = 0, r1 = 0; for (const auto& v : t.leaves) { const double r = std::hypot(v.pos.x, v.pos.z); r1 += r; r2 += r * r; }
        const double n = static_cast<double>(t.leaves.size()), mean = r1 / n, sd = std::sqrt(std::max(0.0, r2 / n - mean * mean));
        CHECK(sd > 0.15 * mean);
        // todos os índices válidos e normais unitárias
        bool ok = true;
        for (auto i : t.barkIndices) ok = ok && i < t.bark.size();
        for (auto i : t.leafIndices) ok = ok && i < t.leaves.size();
        for (const auto& v : t.leaves) ok = ok && std::fabs(std::sqrt(v.normal.x * v.normal.x + v.normal.y * v.normal.y + v.normal.z * v.normal.z) - 1.0f) < 1e-3f;
        CHECK(ok);
    }
    const bot::GrassPatch g = bot::generateGrassPatch(600, 2.0f, 9);
    CHECK(g.blades == 600 && g.vertices.size() == 600u * 8u && g.indices.size() == 600u * 18u);
}

TEST(botanica_euler_bernoulli_flexao_e_ruptura) {
    // fórmula fechada: F = 1 kN, L = 5 m, r = 0,15 m, E = 10 GPa
    const double I = 3.14159265358979 * std::pow(0.15, 4) / 4.0;
    CHECK_NEAR(bot::cantileverTipDeflection(1000.0, 5.0, 0.15, 10e9), 1000.0 * 125.0 / (3.0 * 10e9 * I), 1e-12);
    const auto breeze = bot::windOnTrunk(8.0, 15.0, 0.2, 40.0), ef4 = bot::windOnTrunk(80.0, 15.0, 0.2, 40.0);   // tronco de 40 cm
    CHECK_NEAR(ef4.force / breeze.force, 100.0, 1e-9);           // arrasto ∝ v²
    CHECK(!breeze.snaps);
    CHECK(ef4.snaps);                                             // tornado forte quebra o tronco
    std::printf("    brisa 8 m/s: flecha %.3f m · EF4 80 m/s: σ = %.0f MPa (ruptura 70 MPa)\n", breeze.deflection, ef4.stressPa / 1e6);
}

static const japan::JapanWorld& JW() { static const japan::JapanWorld w(20260101ULL); return w; }

TEST(fisica_local_conserva_massa_e_respeita_angulo_de_repouso) {
    const japan::D3 a = JW().regionAnchor(japan::Biome::ForestHills);
    phys::LocalPhysics L(JW(), a.x, a.y, true);
    // cratera de 25 m com paredes muito acima de 34° (impacto/deslizamento) — a encosta precisa ceder
    L.applyWear(a.x, a.y, 40.0, 25.0);
    const double soil0 = L.soilVolume(), slope0 = L.maxSlopeDeg();
    CHECK(slope0 > 45.0);
    for (int k = 0; k < 60; ++k) L.step(10.0, 25.0, 0.2);         // 10 min de chuva forte
    const double soil1 = L.soilVolume();
    const double water = L.waterVolume() - (L.rainAdded() - L.evaporated());
    for (int k = 0; k < 300; ++k) L.step(30.0, 0.0, 0.5);         // estiagem: só o talude atua
    std::printf("    solo+sedimento: Δ relativo %.2e · água: resíduo %.2e m³ · declividade máx %.1f° → %.1f°\n",
                (soil1 - soil0) / std::fabs(soil0), water, slope0, L.maxSlopeDeg());
    CHECK(std::fabs(soil1 - soil0) / std::fabs(soil0) < 1e-9);
    CHECK(std::fabs(L.soilVolume() - soil0) / std::fabs(soil0) < 1e-9);
    CHECK(std::fabs(water) < 1e-6 * L.rainAdded() + 1e-3);
    CHECK(L.maxSlopeDeg() < phys::kReposeDeg + 3.0);              // relaxou até o ângulo de repouso
}

TEST(fisica_local_erosao_desgaste_uv_musgo_e_janela_deslizante) {
    const japan::D3 c = JW().regionAnchor(japan::Biome::ForestHills);
    phys::LocalPhysics L(JW(), c.x, c.y, true);
    const double v0 = L.soilVolume();
    L.applyWear(c.x, c.y, 12.0, 0.6);                              // cicatriz/sulco com bermas (células de 7,8 m)
    CHECK(L.deltaAt(c.x, c.y) < -0.2);
    CHECK(std::fabs(L.soilVolume() - v0) / std::fabs(v0) < 1e-12);
    CHECK(L.wearAt(c.x, c.y) > 0.3);
    // chuva longa: há erosão (relevo muda) e água acumula
    double changed = 0;
    for (int k = 0; k < 60; ++k) L.step(30.0, 40.0, 0.0);
    for (int j = 0; j < 50; ++j) changed = std::max(changed, std::fabs(L.deltaAt(c.x - 600 + j * 25.0, c.y + 100.0)));
    CHECK(changed > 1e-4);
    CHECK(L.waterVolume() > 0);
    // dias de sol desbotam (UV); úmido e sombreado cria musgo
    phys::LocalPhysics S(JW(), c.x, c.y, true), W(JW(), c.x, c.y, true);
    for (int k = 0; k < 30; ++k) { S.weathering(86400.0, 0.0, 1.0); W.weathering(86400.0, 3.0, 0.0); }   // 30 dias
    CHECK(S.uvAt(c.x, c.y) > 0.03 && S.uvAt(c.x, c.y) > W.uvAt(c.x, c.y));
    CHECK(W.mossAt(c.x, c.y) > 0.1 && W.mossAt(c.x, c.y) > S.mossAt(c.x, c.y));
    // janela deslizante preserva as alterações na parte sobreposta
    const double before = L.deltaAt(c.x, c.y);
    L.recenter(c.x + 500.0, c.y);
    CHECK(L.contains(c.x + 500.0, c.y));
    CHECK_NEAR(L.deltaAt(c.x, c.y), before, 0.02);
}
