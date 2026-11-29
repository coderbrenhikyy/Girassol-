// Projeto Girassol v3.1.0 — fauna (todos os grupos), mata nativa, positividade e limitação.
#include "test_util.hpp"

using namespace girassol;
using namespace girassol::ecology_math;

TEST(eco_integrador_exponencial_positivo) {
    // Lema: x_{n+1} = x_n exp(clamp(r dt)) > 0 para x_n > 0, qualquer r.
    for (double r : {-1e6, -10.0, -1e-3, 0.0, 1e-3, 10.0, 1e6}) {
        const double x = exponentialStep(1.0, r, 3600.0, 0.5);
        CHECK(x > 0 && std::isfinite(x));
        CHECK(x <= std::exp(0.5) + 1e-12 && x >= std::exp(-0.5) - 1e-12);
    }
    CHECK_NEAR(hollingII(0.0, 1.0, 0.1), 0.0, 1e-15);
    CHECK(hollingII(1e9, 1.0, 0.1) <= 1.0 / 0.1 + 1e-9);           // saturação 1/h
    CHECK_NEAR(thermalPerformance(300, 300, 5), 1.0, 1e-12);
    CHECK(degreeDayEip(303) < degreeDayEip(293));                   // mais quente -> incubação extrínseca menor
    CHECK(rossMacdonaldR0(10, 0.3, 0.5, 0.5, 0.1, 10, 0.1) > rossMacdonaldR0(1, 0.3, 0.5, 0.5, 0.1, 10, 0.1));
}

TEST(eco_todos_os_grupos_presentes_e_cadeia_trofica) {
    const auto& tbl = taxonTable();
    CHECK(static_cast<int>(tbl.size()) == kTaxa);
    CHECK(kTaxa >= 21);
    CHECK(!trophicLinks().empty());
    for (const auto& l : trophicLinks()) { CHECK(l.efficiency > 0 && l.efficiency < 1); CHECK(l.attack > 0); }
    World w(tu::smallCfg(11, 24));
    std::array<double, kTaxa> tot{};
    for (const auto& c : w.cells_) for (int i = 0; i < kTaxa; ++i) tot[static_cast<std::size_t>(i)] += c.fauna[static_cast<std::size_t>(i)];
    for (int i = 0; i < kTaxa; ++i) CHECK_MSG(tot[static_cast<std::size_t>(i)] > 0, tbl[static_cast<std::size_t>(i)].nome);
}

TEST(eco_fauna_positiva_e_limitada_180_dias) {
    World w(tu::smallCfg(12, 24));
    w.stepN(24 * 180);
    CHECK(tu::checkInvariants(w) == 0);
    std::array<double, kTaxa> tot{};
    for (const auto& c : w.cells_) for (int i = 0; i < kTaxa; ++i) tot[static_cast<std::size_t>(i)] += c.fauna[static_cast<std::size_t>(i)];
    int extinct = 0;
    for (int i = 0; i < kTaxa; ++i) extinct += tot[static_cast<std::size_t>(i)] <= 1e-9;
    CHECK_MSG(extinct <= 2, "grupos extintos=" + std::to_string(extinct));
}

TEST(eco_inicio_terreno_vazio_somente_mata_nativa) {
    World w(tu::smallCfg(13, 24));
    CHECK(w.structures.empty());
    for (const auto& c : w.cells_) CHECK(c.structureId == -1);
    double bm = 0; int land = 0;
    for (const auto& c : w.cells_) if (!isWater(c.terrain)) { bm += c.biomass; ++land; }
    CHECK(land > 0);
    CHECK_MSG(bm / land > 8.0, "biomassa media de mata=" + std::to_string(bm / land));
    for (const auto& z : w.citizens) { CHECK(z.weapon == WeaponType::Nenhuma); CHECK(z.homeId < 0); CHECK(z.knowledge == 0); }
}
