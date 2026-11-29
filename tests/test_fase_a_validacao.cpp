// Projeto Girassol — Fase A: suíte de validação quantitativa (modelo vs. solução analítica / tabelas de referência).
// Cada teste imprime o erro medido ("[VAL] ...") para alimentar o relatório de erro esperado de cada modelo.
#include <array>
#include <cstdio>
#include <vector>

#include "girassol/scales.hpp"
#include "test_util.hpp"

using namespace girassol;

namespace {
void val(const char* modelo, const char* metrica, double medido, double tol) {
    std::printf("  [VAL] %-34s %-28s = %.4g (tol %.4g)\n", modelo, metrica, medido, tol);
}
// Referência independente: dT/dt = (F - eps*sigma*T^4)/C integrado com RK4 em passo fino.
double radiativeRk4(double T, double F, double eps, double C, double tEnd, int n) {
    const double h = tEnd / n;
    auto f = [&](double t) { return (F - eps * phys::kSigmaSB * t * t * t * t) / C; };
    for (int i = 0; i < n; ++i) {
        const double k1 = f(T), k2 = f(T + 0.5 * h * k1), k3 = f(T + 0.5 * h * k2), k4 = f(T + h * k3);
        T += h * (k1 + 2 * k2 + 2 * k3 + k4) / 6.0;
    }
    return T;
}
} // namespace

TEST(faseA_pressao_saturacao_vs_tabela_WMO) {
    using namespace climate_math;
    // O modelo usa água líquida em T >= 0 °C e gelo abaixo (correto: e_i < e_w). Referências: Goff–Gratch/WMO [°C, Pa].
    const double agua[][2] = {{0, 611.2}, {10, 1228.0}, {20, 2339.0}, {30, 4246.0}, {40, 7384.0}};
    const double gelo[][2] = {{-30, 38.0}, {-20, 103.2}, {-10, 259.9}};
    double maxA = 0, maxG = 0;
    for (auto& r : agua) maxA = std::max(maxA, std::fabs(saturationVaporPressure(r[0] + 273.15) / r[1] - 1.0));
    for (auto& r : gelo) maxG = std::max(maxG, std::fabs(saturationVaporPressure(r[0] + 273.15) / r[1] - 1.0));
    val("Magnus (e_s, água 0..40C)", "erro relativo máx.", maxA, 0.005);
    val("Magnus (e_s, gelo -30..-10C)", "erro relativo máx.", maxG, 0.01);
    CHECK(maxA < 0.005);
    CHECK(maxG < 0.01);
}

TEST(faseA_clausius_clapeyron_consistencia) {
    using namespace climate_math;
    // d ln e_s / dT = L/(Rv T^2): L = L_v (água, T >= 275 K) ou L_s = L_v + L_f (gelo, T <= 270 K).
    const double Ls = 2.834e6;
    double maxA = 0, maxG = 0;
    for (double T = 250; T <= 310; T += 5) {
        if (T > 271 && T < 275) continue;
        const double h = 0.01;
        const double num = (std::log(saturationVaporPressure(T + h)) - std::log(saturationVaporPressure(T - h))) / (2 * h);
        const double L = T < 273 ? Ls : phys::kLv;
        const double e = std::fabs(num / (L / (phys::kRv * T * T)) - 1.0);
        (T < 273 ? maxG : maxA) = std::max(T < 273 ? maxG : maxA, e);
    }
    val("Clausius–Clapeyron (água)", "erro relativo máx. 275-310K", maxA, 0.035);
    val("Clausius–Clapeyron (gelo)", "erro relativo máx. 250-270K", maxG, 0.01);
    CHECK(maxA < 0.035);   // L constante: a variação real de L com T (~-2,4 J/kg/K) explica o resíduo
    CHECK(maxG < 0.01);
}

TEST(faseA_priestley_taylor_vs_formula_independente) {
    using namespace climate_math;
    // PT = 1,26 Δ/(Δ+γ) Rn/L, com Δ de Tetens e γ = cp p /(eps L). Implementação independente aqui.
    double maxRel = 0;
    for (double Tc = 0; Tc <= 40; Tc += 5) {
        const double es = 610.78 * std::exp(17.27 * Tc / (Tc + 237.3));
        const double delta = 4098.0 * es / ((Tc + 237.3) * (Tc + 237.3));
        const double gamma = 1004.0 * 101325.0 / (0.622 * 2.501e6);
        const double ref = 1.26 * delta / (delta + gamma) * 400.0 / 2.501e6;
        maxRel = std::max(maxRel, std::fabs(priestleyTaylorEt(400.0, Tc + 273.15, 101325.0) / ref - 1.0));
    }
    val("Priestley–Taylor", "erro relativo máx. 0-40C", maxRel, 0.03);
    CHECK(maxRel < 0.03);
}

TEST(faseA_radiacao_semi_implicita_ordem_de_convergencia) {
    using namespace climate_math;
    const double T0 = 300, F = 240, eps = 0.6, C = 2.0e6, tEnd = 6.0e4;
    const double ref = radiativeRk4(T0, F, eps, C, tEnd, 200000);
    std::array<double, 3> err{};
    int n = 20;
    for (auto& e : err) {
        double T = T0;
        for (int i = 0; i < n; ++i) T = semiImplicitRadiativeT(T, F, eps, C, tEnd / n);
        e = std::fabs(T - ref);
        n *= 2;
    }
    const double ordem = std::log2(err[1] / err[2]);
    val("Radiação semi-implícita", "ordem observada", ordem, 0.2);
    val("Radiação semi-implícita", "erro (dt=tEnd/80) [K]", err[2], 0.5);
    CHECK_NEAR(ordem, 1.0, 0.25);   // esquema de 1ª ordem: ordem esperada 1
    CHECK(err[0] > err[1] && err[1] > err[2]);
}

TEST(faseA_temperatura_equilibrio_radiativo_Terra) {
    const double Te = thermo::equilibriumTemperature(1361.0, 0.30, 1.0);
    val("T de equilíbrio (Terra)", "T [K] (ref. 254,6)", Te, 0.5);
    CHECK_NEAR(Te, 254.6, 0.5);
    CHECK_NEAR(thermo::entropyProduction(240.0, 255.0, 5772.0) * 255.0, 240.0 * (1.0 - 255.0 / 5772.0), 1e-9);
}

TEST(faseA_bohr_hidrogenio_e_helio_ionizado) {
    const double lyA = atomic::transitionWavelength(1, 1, 2) * 1e9;   // Lyman-alfa
    const double hA = atomic::transitionWavelength(1, 2, 3) * 1e9;    // Balmer-alfa
    const double heII = atomic::transitionWavelength(2, 1, 2) * 1e9;  // He+ 2->1 = Lyman-alfa / 4
    val("Bohr (H Lyman-α)", "erro rel. vs 121,567 nm", std::fabs(lyA / 121.567 - 1), 1e-3);
    val("Bohr (H Balmer-α)", "erro rel. vs 656,28 nm", std::fabs(hA / 656.28 - 1), 1e-3);
    CHECK_NEAR(lyA, 121.567, 0.15);
    CHECK_NEAR(hA, 656.28, 0.7);
    CHECK_NEAR(heII, 30.378, 0.05);
}

TEST(faseA_arrhenius_e_q10) {
    const double Ea = 50000.0, A = 1e10, T1 = 290, T2 = 300;
    const double ratio = chem::arrhenius(A, Ea, T2) / chem::arrhenius(A, Ea, T1);
    const double ref = std::exp(Ea / 8.314462618 * (1.0 / T1 - 1.0 / T2));
    val("Arrhenius", "erro relativo da razão", std::fabs(ratio / ref - 1), 1e-5);
    CHECK_NEAR(ratio / ref, 1.0, 1e-5);
    CHECK_NEAR(chem::q10Factor(2.0, 303.15, 293.15), 2.0, 1e-12);
}

TEST(faseA_luminosidade_solar_e_Jeans) {
    CHECK_NEAR(astro::youngSunLuminosity(0.0) / phys::kLsun, 1.0 / 1.4, 1e-3);   // Gough: 0,714 L0 na ZAMS
    CHECK_NEAR(astro::youngSunLuminosity(4.57) / phys::kLsun, 1.0, 1e-3);
    const double rho = 1.0e-18;   // kg m^-3 (nuvem molecular densa)
    const double tff = astro::freeFallTime(rho);
    const double ref = std::sqrt(3.0 * 3.14159265358979 / (32.0 * 6.6743e-11 * rho));
    val("Queda livre", "erro relativo", std::fabs(tff / ref - 1), 1e-3);
    CHECK_NEAR(tff / ref, 1.0, 1e-3);
    CHECK(astro::jeansMass(10.0, 1.0e-18, 2.33) > 0.0);
}

TEST(faseA_vento_de_Holland_e_Gutenberg_Richter) {
    using namespace climate_math;
    CHECK_NEAR(hollandWind(60.0, 30000.0, 30000.0, 1.5), 60.0, 1e-9);   // máximo em r = rmax
    for (double r = 5000; r < 300000; r += 5000) CHECK(hollandWind(60.0, 30000.0, r, 1.5) <= 60.0 + 1e-9);
    // Recupera o valor b por máxima verossimilhança (truncamento desprezível: mMax = 9)
    const int n = 200000;
    double soma = 0;
    for (int i = 0; i < n; ++i) soma += gutenbergRichterSample((i + 0.5) / n, 4.0, 9.0, 1.0);
    const double b = std::log10(std::exp(1.0)) / (soma / n - 4.0);
    val("Gutenberg–Richter", "b recuperado (b=1)", b, 0.02);
    CHECK_NEAR(b, 1.0, 0.02);
}

TEST(faseA_holling_assintota_e_passo_exponencial) {
    using namespace ecology_math;
    CHECK_NEAR(hollingII(1e9, 0.5, 2.0), 1.0 / 2.0, 1e-6);    // saturação: 1/h
    CHECK_NEAR(hollingII(1e-6, 0.5, 2.0), 0.5e-6, 1e-12);     // linear: a N
    CHECK_NEAR(exponentialStep(3.0, 0.2, 5.0, 10.0), 3.0 * std::exp(1.0), 1e-12);   // solução exata de dx/dt = r x
}

TEST(faseA_estabilidade_e_reprodutibilidade_30_dias) {
    // Mesma semente => mesmo estado (bit a bit) e invariantes físicas preservadas ao longo de 30 dias simulados.
    World a(tu::smallCfg(2026)), b(tu::smallCfg(2026));
    a.stepN(24 * 30);
    b.stepN(24 * 30);
    CHECK(tu::checkInvariants(a) == 0);
    bool igual = a.cells_.size() == b.cells_.size();
    for (std::size_t i = 0; igual && i < a.cells_.size(); ++i)
        igual = a.cells_[i].T == b.cells_[i].T && a.cells_[i].q == b.cells_[i].q && a.cells_[i].soilMoisture == b.cells_[i].soilMoisture;
    CHECK_MSG(igual, "mesmo binário/mesma arquitetura divergiu");
    double Tm = 0;
    for (const auto& c : a.cells_) Tm += c.T;
    Tm /= static_cast<double>(a.cells_.size());
    val("Mundo 24x24, 30 dias", "T média global [K]", Tm, 0);
    CHECK(Tm > 230 && Tm < 320);
}
