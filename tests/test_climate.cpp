// Projeto Girassol v3.1.0 — testes de clima (termodinâmica, conservação, estabilidade).
#include "test_util.hpp"

using namespace girassol;
using namespace girassol::climate_math;

TEST(clima_pressao_de_saturacao_e_ponto_de_orvalho) {
    CHECK_NEAR(saturationVaporPressure(293.15), 2339.0, 25.0);          // 20 °C (tabelas WMO)
    CHECK_NEAR(saturationVaporPressure(273.15), 611.2, 3.0);
    for (double T = 250; T <= 315; T += 5) {
        const double q = 0.6 * saturationSpecificHumidity(T, 101325.0);
        const double td = dewPoint(q, 101325.0);
        CHECK(td <= T + 1e-6);                                           // Td <= T sempre
        CHECK_NEAR(relativeHumidity(q, T, 101325.0), 0.6, 0.02);
        CHECK_NEAR(dewPoint(saturationSpecificHumidity(T, 101325.0), 101325.0), T, 0.2);   // saturação: Td = T
    }
}

TEST(clima_conservacao_agua_coluna_exata) {
    // Lema: q' + qc' + P/M = q + qc (conservação exata de água total no passo de coluna).
    const double M = 1200.0;
    for (double T = 270; T <= 310; T += 4)
        for (double f = 0.3; f <= 1.6; f += 0.1) {
            const double q0 = f * saturationSpecificHumidity(T, 1.0e5), qc0 = 2e-4 * f;
            const auto r = columnMoistureStep(T, 1.0e5, q0, qc0, M, 3600.0);
            CHECK(r.q >= 0 && r.qc >= 0 && r.precipKgM2 >= 0);
            CHECK_NEAR(r.q + r.qc + r.precipKgM2 / M, q0 + qc0, 1e-12);
        }
}

TEST(clima_radiacao_semi_implicita_incondicionalmente_estavel) {
    // T^{n+1} = (C T + dt(F + 3 eps sigma T^4)) / (C + 4 eps sigma T^3 dt) -> estável para qualquer dt > 0.
    double T = 330.0;
    for (int i = 0; i < 2000; ++i) {
        T = semiImplicitRadiativeT(T, 240.0, 0.6, 1.0e5, 1.0e7);      // dt absurdo
        CHECK_FINITE(T);
        CHECK(T > 100 && T < 400);
    }
    const double Teq = std::pow(240.0 / (0.6 * phys::kSigmaSB), 0.25);
    CHECK_NEAR(T, Teq, 0.5);
}

TEST(clima_mundo_30_dias_limitado_e_finito) {
    World w(tu::smallCfg(7, 24));
    double maxP = 0;
    for (int h = 0; h < 24 * 30; ++h) {
        w.step();
        for (const auto& c : w.cells_) maxP = std::max(maxP, c.precipMmH);
        if (h % 48 == 0) CHECK_MSG(tu::checkInvariants(w) == 0, "dia " + std::to_string(h / 24));
    }
    CHECK(tu::checkInvariants(w) == 0);
    CHECK(w.climate.meanT > 280 && w.climate.meanT < 315);
    CHECK(w.climate.meanRh > 0.2 && w.climate.meanRh <= 1.0);
    CHECK_MSG(maxP > 0.1, "deve chover em 30 dias de verao no RJ");
    CHECK(maxP < 400.0);
}

TEST(clima_formulas_auxiliares) {
    CHECK(moistLapseRate(300, 1e5) < phys::kG / phys::kCp);               // Γm < Γd
    CHECK(moistLapseRate(300, 1e5) > 0.003);
    CHECK(priestleyTaylorEt(0.0, 300, 1e5) == 0.0);
    CHECK(priestleyTaylorEt(500, 300, 1e5) > priestleyTaylorEt(500, 285, 1e5));
    CHECK(capeEstimate(303, 0.020, 1e5, 7e-3) > capeEstimate(295, 0.010, 1e5, 6e-3));
    CHECK(hailDiameterCm(3000) > hailDiameterCm(800));
    CHECK(potentialIntensity(302.0, 300.0, 0.015, 1e5) > potentialIntensity(298.0, 300.0, 0.015, 1e5));
    CHECK_NEAR(rankineWind(50, 20, 20), 50, 1e-9);
    CHECK(hollandWind(50, 30, 30, 1.5) > hollandWind(50, 30, 150, 1.5));
    CHECK(std::string(enhancedFujita(95)) == "EF5" || std::string(enhancedFujita(95)).rfind("EF", 0) == 0);
    CHECK(std::string(saffirSimpson(75)).find('5') != std::string::npos);
    CHECK(slopeFactorOfSafety(40, 1.0) < slopeFactorOfSafety(10, 0.1));
    CHECK(bagnoldThreshold(2e-4, 0.3) > bagnoldThreshold(2e-4, 0.0));
    CHECK(lightningFlashRate(15) > lightningFlashRate(8));
    CHECK(mercalliIntensity(7.0, 10, 10) > mercalliIntensity(5.0, 10, 10));
    CHECK(tsunamiHeight(8.5, 100) > tsunamiHeight(7.0, 100));
    for (double u = 0.01; u < 1.0; u += 0.1) { const double m = gutenbergRichterSample(u, 3.0, 8.5, 1.0); CHECK(m >= 3.0 && m <= 8.5); }
}
