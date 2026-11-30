// Projeto Girassol — testes das efemérides (GirassolAstronomy.hpp) contra exemplos de Meeus e datas conhecidas.
#include "girassol/GirassolAstronomy.hpp"
#include "test_util.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace girassol::astro;

namespace {
double angDiff(double a, double b) { double d = std::fmod(a - b + 540.0, 360.0) - 180.0; return std::fabs(d); }
double jdUTfromTT(double jdTT) { return jdTT - kDeltaTSeconds / 86400.0; }
double utc(int y, int mo, int d, int h, int mi) { return julianDay(y, mo, d + (h + mi / 60.0) / 24.0); }
}

TEST(astro_dia_juliano_tempo_sideral_e_sol_meeus) {
    CHECK_NEAR(julianDay(2000, 1, 1.5), 2451545.0, 1e-9);
    CHECK_NEAR(julianDay(1987, 4, 10.0), 2446895.5, 1e-9);
    CHECK_NEAR(gmstDeg(2446895.5), 197.693195, 1e-4);                  // Meeus ex. 12.a: 13h10m46,3668s
    const Eq s = sunEquatorial(jdUTfromTT(2448908.5));                // Meeus ex. 25.a (1992 out 13, 0h TD)
    std::printf("    Sol 1992-10-13: AR %.5f° (198,38083) Dec %.5f° (−7,78507), R %.6f UA\n", s.ra, s.dec, s.distKm / kAuKm);
    CHECK(angDiff(s.ra, 198.380833) < 0.01);
    CHECK_NEAR(s.dec, -7.785072, 0.01);
    CHECK_NEAR(s.distKm / kAuKm, 0.99766, 0.0005);
    CHECK_NEAR(equationOfTimeMin(jdUTfromTT(2448908.5)), 13.71, 0.1);  // Meeus ex. 28.b: +13m42,6s
    CHECK(equationOfTimeMin(utc(2026, 2, 11, 12, 0)) < -13.5);           // mínimo de fevereiro (~ −14,2 min)
    CHECK(equationOfTimeMin(utc(2026, 11, 3, 12, 0)) > 16.0);            // máximo de novembro (~ +16,4 min)
    // solstícios: declinação ±23,44°
    CHECK_NEAR(sunEquatorial(utc(2026, 6, 21, 8, 24)).dec, 23.44, 0.02);
    CHECK_NEAR(sunEquatorial(utc(2026, 12, 21, 20, 50)).dec, -23.44, 0.02);
}

TEST(astro_lua_meeus_47a_e_fases_conhecidas) {
    double l, b, d;
    moonEcliptic(jdUTfromTT(2448724.5), l, b, d);                      // Meeus ex. 47.a (1992 abr 12, 0h TD)
    std::printf("    Lua 1992-04-12: λ %.5f° (133,16266) β %.5f° (−3,22913) Δ %.1f km (368409,7)\n", l, b, d);
    CHECK(angDiff(l, 133.162655) < 0.02);
    CHECK_NEAR(b, -3.229126, 0.02);
    CHECK_NEAR(d, 368409.7, 60.0);
    const Eq m = moonEquatorial(jdUTfromTT(2448724.5));
    CHECK(angDiff(m.ra, 134.688470) < 0.03);
    CHECK_NEAR(m.dec, 13.768368, 0.03);
    // fases de janeiro de 2024 (UTC)
    const MoonPhase nova = moonPhase(utc(2024, 1, 11, 11, 57)), qc = moonPhase(utc(2024, 1, 18, 3, 53));
    const MoonPhase cheia = moonPhase(utc(2024, 1, 25, 17, 54)), qm = moonPhase(utc(2024, 2, 2, 23, 18));
    std::printf("    fração iluminada: nova %.4f · quarto crescente %.3f · cheia %.4f · quarto minguante %.3f\n",
                nova.illuminated, qc.illuminated, cheia.illuminated, qm.illuminated);
    CHECK(nova.illuminated < 0.005 && cheia.illuminated > 0.995);
    CHECK_NEAR(qc.illuminated, 0.5, 0.03);
    CHECK_NEAR(qm.illuminated, 0.5, 0.03);
    CHECK(std::strcmp(nova.name, "Lua nova") == 0 && std::strcmp(cheia.name, "Lua cheia") == 0);
    CHECK(std::strcmp(qc.name, "Quarto crescente") == 0 && std::strcmp(qm.name, "Quarto minguante") == 0);
    CHECK(qc.waxing && !qm.waxing);
    // luar: cheia ~0,3 lux (topo da atmosfera, magnitude −12,7); quarto ~1/10 (efeito de oposição)
    CHECK(cheia.illuminanceLux > 0.2 && cheia.illuminanceLux < 0.4);
    CHECK(qc.illuminanceLux > 0.015 && qc.illuminanceLux < 0.05);
    CHECK(cheia.semidiameterDeg > 0.24 && cheia.semidiameterDeg < 0.28);
}

TEST(astro_planetas_e_estrelas_do_ceu_brasileiro) {
    const auto p = planets(jdUTfromTT(2448976.5));                      // Meeus ex. 33.a: Vênus 1992 dez 20, 0h TD
    std::printf("    Vênus 1992-12-20: AR %.3f° (316,173) Dec %.3f° (−18,888) V %.2f\n", p[1].eq.ra, p[1].eq.dec, p[1].magnitude);
    CHECK(angDiff(p[1].eq.ra, 316.1727) < 0.5);
    CHECK_NEAR(p[1].eq.dec, -18.888, 0.5);
    CHECK(p[1].magnitude < -3.8 && p[1].magnitude > -4.7);
    CHECK(brightStars().size() >= 140u);
    CHECK(faintStars().size() >= 3000u);
    // do Rio (−22,9°): Cruzeiro do Sul culmina alto; Polaris nunca nasce; Sigma Octantis (bandeira) sempre visível
    auto culmination = [](const char* name, double lat, double& mx, double& mn) {
        const Star* st = nullptr;
        for (const auto& s : brightStars()) if (std::strcmp(s.name, name) == 0) st = &s;
        mx = -90; mn = 90;
        if (!st) return false;
        const double jd0 = julianDay(2026, 6, 1.0);
        const Eq e = precessFromJ2000(st->raDeg, st->decDeg, jd0);
        for (int k = 0; k < 24 * 12; ++k) {
            const Hz h = horizontal(e, jd0 + k / 288.0, lat, -43.2, false);
            mx = std::max(mx, h.alt); mn = std::min(mn, h.alt);
        }
        return true;
    };
    double mx, mn;
    CHECK(culmination("Acrux", -30.0, mx, mn));
    std::printf("    Acrux em −30°: culmina a %.2f° (≈ 90 − |−30 − δ|)\n", mx);
    CHECK_NEAR(mx, 90.0 - std::fabs(-30.0 + 63.24), 0.4);
    CHECK(culmination("Polaris", -22.9, mx, mn)); CHECK(mx < 0.0);
    CHECK(culmination("Sigma Octantis (polar do sul)", -22.9, mx, mn)); CHECK(mn > 20.0 && mx < 26.0);
    // horizontal ↔ equatorial
    const double jd = utc(2026, 7, 15, 2, 0);
    const Eq e{266.4, -28.94, 0};
    const Hz h = horizontal(e, jd, -22.9, -43.2, false);
    const Eq back = equatorialFromHorizontal(h, jd, -22.9, -43.2);
    CHECK(angDiff(back.ra, e.ra) < 1e-6 && std::fabs(back.dec - e.dec) < 1e-6);
    // cores: Antares (B−V 1,83) avermelhada; Rigel (−0,03) branco-azulada
    float r, g, b; bvToRgb(1.83, r, g, b); CHECK(r > 0.99f && b < 0.55f);
    bvToRgb(-0.03, r, g, b); CHECK(b > 0.99f && r > 0.45f && r < 0.8f);   // ~10.500 K: branco-azulada (RGB linear)
}

TEST(astro_via_lactea_magalhaes_e_saco_de_carvao) {
    const double centro = milkyWay(266.40, -28.94), polo = milkyWay(192.86, 27.13);
    const double lmc = milkyWay(80.9, -69.76), aoLadoLmc = milkyWay(80.9, -55.0);
    const double saco = milkyWay(192.8, -62.8), vizinho = milkyWay(205.0, -61.0);
    std::printf("    Via Láctea: centro %.2f · polo galáctico %.3f · GNM %.2f (vizinhança %.2f) · Saco de Carvão %.2f (vizinho %.2f)\n",
                centro, polo, lmc, aoLadoLmc, saco, vizinho);
    CHECK(centro > 6.0 * polo);
    CHECK(lmc > 2.0 * aoLadoLmc);
    CHECK(saco < vizinho);
}

TEST(astro_mares_semidiurnas_sizigia_e_quadratura) {
    // 30 dias na costa (−23°, −43°): duas preamares por dia lunar (24,84 h); sizígia > quadratura
    const double jd0 = utc(2024, 1, 1, 0, 0);
    int highs = 0; double prev2 = 0, prev1 = 0;
    double springRange = 0, neapRange = 1e9;
    for (int k = 0; k < 30 * 24 * 6; ++k) {
        const double jd = jd0 + k / 144.0;
        const double hgt = coastalTideM(jd, -23.0, -43.0);
        if (k >= 2 && prev1 > prev2 && prev1 >= hgt) ++highs;
        prev2 = prev1; prev1 = hgt;
    }
    auto rangeAround = [](double jdc) {
        double lo = 1e9, hi = -1e9;
        for (int k = -72; k <= 72; ++k) { const double hgt = coastalTideM(jdc + k / 144.0, -23.0, -43.0); lo = std::min(lo, hgt); hi = std::max(hi, hgt); }
        return hi - lo;
    };
    springRange = rangeAround(utc(2024, 1, 11, 12, 0) + 1.5);             // ~1,5 dia após a lua nova (idade da maré)
    neapRange = rangeAround(utc(2024, 1, 18, 4, 0) + 1.5);                // após o quarto crescente
    std::printf("    maré: %d preamares em 30 dias · amplitude de sizígia %.2f m · quadratura %.2f m\n", highs, springRange, neapRange);
    CHECK(highs >= 55 && highs <= 60);
    CHECK(springRange > 1.5 * neapRange);
    CHECK(springRange > 0.6 && springRange < 2.5);
}

TEST(astro_luz_solar_massa_de_ar_e_avermelhamento) {
    const SunLight z = sunLight(90.0), low = sunLight(2.0), hor = sunLight(0.0);
    std::printf("    Sol a pino: %.0f lux, b/r %.2f · a 2°: %.0f lux, b/r %.2f · massa de ar no horizonte %.1f\n",
                z.dniLux, z.b / z.r, low.dniLux, low.b / low.r, hor.airmass);
    CHECK(z.dniLux > 95000 && z.dniLux < 120000);
    CHECK(z.b / z.r > 0.7f);
    CHECK(low.b / low.r < 0.3f && low.dniLux < 20000);
    CHECK_NEAR(hor.airmass, 38.0, 2.0);
    // espelho norte–sul do continente: norte verdadeiro em +Z; sem espelho em −Z
    const V3 nm = dirFromHz(0, 0, true), nn = dirFromHz(0, 0, false), le = dirFromHz(90, 0, true);
    CHECK(nm.z > 0.99 && nn.z < -0.99 && le.x > 0.99);
    const Hz rt = hzFromDir(dirFromHz(137.0, 23.0, true), true);
    CHECK(angDiff(rt.az, 137.0) < 1e-9 && std::fabs(rt.alt - 23.0) < 1e-9);
}
