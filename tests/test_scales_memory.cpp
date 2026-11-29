// Projeto Girassol v3.1.0 — multiescala (átomo -> estrelas) e escalonamento de memória sem teto de 4 GB.
#include "girassol/memory_tier_manager.hpp"
#include "girassol/scales.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(escalas_atomo_quimica_termo_astro) {
    CHECK_NEAR(atomic::bohrEnergyEv(1, 1), -13.6057, 0.01);
    CHECK_NEAR(atomic::transitionWavelength(1, 2, 3) * 1e9, 656.3, 1.5);           // H-alfa
    CHECK(atomic::photonEnergy(500e-9) > atomic::photonEnergy(700e-9));
    CHECK_NEAR(chem::rainPh(280.0, 0, 0, 298.15), 5.65, 0.12);                     // chuva natural ~5.6
    CHECK(chem::rainPh(280.0, 5e-5, 2e-5, 298.15) < 4.6);                          // chuva ácida
    CHECK(chem::rainPh(560.0, 0, 0, 298.15) < chem::rainPh(280.0, 0, 0, 298.15));
    CHECK_NEAR(chem::q10Factor(2.0, 303.15, 293.15), 2.0, 1e-12);
    CHECK(chem::arrhenius(1e10, 5e4, 310) > chem::arrhenius(1e10, 5e4, 290));
    CHECK(thermo::entropyProduction(240, 255, 5772) >= 0);
    CHECK_NEAR(thermo::equilibriumTemperature(1361, 0.3, 1.0), 254.6, 1.0);
    CHECK_NEAR(astro::luminosity(6.957e8, 5772) / phys::kLsun, 1.0, 0.02);
    CHECK(astro::youngSunLuminosity(0.0) < astro::youngSunLuminosity(4.57));
    CHECK_NEAR(astro::youngSunLuminosity(0.0) / astro::youngSunLuminosity(4.57), 0.70, 0.03);   // Gough (1981)
    CHECK(astro::jeansMass(10, 1e-17, 2.33) > astro::jeansMass(10, 1e-15, 2.33));
    CHECK(astro::freeFallTime(1e-17) > astro::freeFallTime(1e-15));
    ScaleEngine se(1);
    for (int d = 0; d < 365; ++d) {
        se.step(86400.0, d);
        CHECK(se.state().distanceAU > 0.98 && se.state().distanceAU < 1.02);
        CHECK(se.toaInsolation(-22.9, d, 12.0) >= 0.0);
        CHECK(se.toaInsolation(-22.9, d, 0.0) == 0.0);
    }
}

TEST(memoria_tiers_monotonos_sem_teto_4gb) {
    const std::uint64_t GiB = 1ULL << 30;
    std::uint64_t prevHist = 0, prevUsable = 0; int prevGrid = 0, prevCit = 0;
    for (std::uint64_t g : {2ULL, 3ULL, 4ULL, 6ULL, 8ULL, 12ULL, 16ULL, 24ULL, 32ULL}) {
        DeviceProfile d; d.totalRamBytes = g * GiB; d.availRamBytes = g * GiB * 6 / 10; d.bigCores = 8; d.perfFactor = 1.2;
        const auto p = MemoryTierManager::plan(d);
        std::printf("    %2llu GB: tier=%s U=%.2f GiB llm=%s ctx=%d grid=%d cit=%d hist=%llu cache=%d KiB\n", static_cast<unsigned long long>(g),
                    MemoryTierManager::tierName(p.tier), static_cast<double>(p.usableBytes) / GiB, p.llmModel.empty() ? "(fallback)" : p.llmModel.c_str(),
                    p.llmContext, p.gridSide, p.maxCitizens, static_cast<unsigned long long>(p.historyCapacity), p.sqliteCacheKiB);
        CHECK(p.usableBytes >= prevUsable);
        CHECK(p.historyCapacity >= prevHist);
        CHECK(p.gridSide >= prevGrid);
        CHECK(p.maxCitizens >= prevCit);
        CHECK(p.llmBudgetBytes + p.simBudgetBytes + p.historyBudgetBytes <= p.usableBytes);
        if (p.llmEnabled) {
            const auto& cat = MemoryTierManager::catalog();
            for (const auto& m : cat) if (m.name == p.llmModel) CHECK(m.fileBytes + p.llmKvBytes <= p.llmBudgetBytes);
        }
        prevHist = p.historyCapacity; prevUsable = p.usableBytes; prevGrid = p.gridSide; prevCit = p.maxCitizens;
    }
    DeviceProfile big; big.totalRamBytes = 24 * GiB; big.availRamBytes = 16 * GiB; big.bigCores = 8;
    const auto p24 = MemoryTierManager::plan(big);
    CHECK_MSG(p24.usableBytes > 4 * GiB, "sem teto artificial de 4 GB");
    CHECK(MemoryTierManager::classify(2 * GiB) == MemoryTier::Tier2GB);
    CHECK(MemoryTierManager::classify(4 * GiB) == MemoryTier::Tier4GB);
    CHECK(MemoryTierManager::classify(8 * GiB) == MemoryTier::Tier8GB);
    CHECK(MemoryTierManager::classify(12 * GiB) == MemoryTier::Tier12GBPlus);
    const auto t = MemoryTierManager::applyTrim(p24, TrimLevel::RunningCritical);
    CHECK(t.historyCapacity <= p24.historyCapacity);
    CHECK(t.llmBudgetBytes <= p24.llmBudgetBytes);
    DeviceProfile low = big; low.lowMemoryFlag = true;
    CHECK(MemoryTierManager::plan(low).usableBytes < p24.usableBytes);
    DeviceProfile zero{};
    const auto pz = MemoryTierManager::plan(zero);
    CHECK(pz.gridSide >= 16 && pz.maxCitizens >= 2);
}
