// Projeto Girassol — Fase A.2: acurácia da libm determinística (detmath) contra referência em long double,
// e hash dourado das saídas (deve ser idêntico em ARM64 e x86-64: é o teste que prova a regra 1 para a matemática).
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "girassol/detmath.hpp"
#include "test_util.hpp"

namespace {
namespace dm = girassol::dm;
constexpr double kEps = 2.220446049250313e-16;

struct Acc { double maxUlp = 0; double worstX = 0; };
template <class F, class R>
Acc sweep(F f, R ref, double lo, double hi, int n) {
    Acc a;
    for (int i = 0; i <= n; ++i) {
        const double x = lo + (hi - lo) * i / n;
        const long double r = ref(static_cast<long double>(x));
        if (!std::isfinite(static_cast<double>(r)) || r == 0.0L) continue;
        const double e = std::fabs(static_cast<double>((static_cast<long double>(f(x)) - r) / r)) / kEps;
        if (e > a.maxUlp) { a.maxUlp = e; a.worstX = x; }
    }
    return a;
}
void rep(const char* nome, const Acc& a, double tol) {
    std::printf("  [VAL] detmath::%-8s erro máx. = %.2f ulp (tol %.1f) em x=%.6g\n", nome, a.maxUlp, tol, a.worstX);
}
std::uint64_t fnv(std::uint64_t h, double v) {
    std::uint64_t b; std::memcpy(&b, &v, 8);
    for (int i = 0; i < 8; ++i) { h ^= (b >> (8 * i)) & 0xffu; h *= 1099511628211ull; }
    return h;
}
} // namespace

// Onde long double == double (ARMv7, MSVC), a "referência" é a libm em dupla precisão, que também erra ~1 ulp:
// a diferença medida soma os dois erros. Nesses alvos a tolerância ganha 1 ulp (a do arredondamento da referência).
constexpr double kRefSlack = (LDBL_MANT_DIG > 53) ? 0.0 : 1.0;

TEST(faseA2_detmath_acuracia_vs_long_double) {
    Acc a;
    a = sweep(dm::exp, [](long double x) { return expl(x); }, -700, 700, 200000);          rep("exp", a, 2.0);   CHECK(a.maxUlp < 2.0 + kRefSlack);
    a = sweep(dm::exp, [](long double x) { return expl(x); }, -1, 1, 100000);              rep("exp[-1,1]", a, 2.0); CHECK(a.maxUlp < 2.0 + kRefSlack);
    a = sweep(dm::log, [](long double x) { return logl(x); }, 1e-300, 1e300, 20000);       rep("log", a, 3.0);   CHECK(a.maxUlp < 3.0 + kRefSlack);
    a = sweep(dm::log, [](long double x) { return logl(x); }, 0.5, 2.0, 100000);           rep("log[.5,2]", a, 3.0); CHECK(a.maxUlp < 3.0 + kRefSlack);
    a = sweep(dm::sin, [](long double x) { return sinl(x); }, -1000, 1000, 400000);        rep("sin", a, 3.0);   CHECK(a.maxUlp < 3.0 + kRefSlack);
    a = sweep(dm::cos, [](long double x) { return cosl(x); }, -1000, 1000, 400000);        rep("cos", a, 3.0);   CHECK(a.maxUlp < 3.0 + kRefSlack);
    a = sweep(dm::tan, [](long double x) { return tanl(x); }, -1.5, 1.5, 100000);          rep("tan", a, 4.0);   CHECK(a.maxUlp < 4.0 + kRefSlack);
    a = sweep(dm::atan, [](long double x) { return atanl(x); }, -50, 50, 100000);          rep("atan", a, 3.0);  CHECK(a.maxUlp < 3.0 + kRefSlack);
    a = sweep(dm::tanh, [](long double x) { return tanhl(x); }, -10, 10, 100000);          rep("tanh", a, 4.0);  CHECK(a.maxUlp < 4.0 + kRefSlack);
    a = sweep(dm::cbrt, [](long double x) { return cbrtl(x); }, -1e6, 1e6, 100000);        rep("cbrt", a, 2.0);  CHECK(a.maxUlp < 2.0 + kRefSlack);
    a = sweep(dm::expm1, [](long double x) { return expm1l(x); }, -5, 5, 100000);          rep("expm1", a, 3.0); CHECK(a.maxUlp < 3.0 + kRefSlack);
    a = sweep(dm::log1p, [](long double x) { return log1pl(x); }, -0.99, 100, 100000);     rep("log1p", a, 4.0); CHECK(a.maxUlp < 4.0 + kRefSlack);
    a = sweep(dm::log2, [](long double x) { return log2l(x); }, 1e-10, 1e10, 100000);      rep("log2", a, 4.0);  CHECK(a.maxUlp < 4.0 + kRefSlack);
    a = sweep(dm::log10, [](long double x) { return log10l(x); }, 1e-10, 1e10, 100000);    rep("log10", a, 4.0); CHECK(a.maxUlp < 4.0 + kRefSlack);
    // pow: x em [0.01,100], y em [-3.7, 3.7] não inteiro
    double worst = 0;
    for (int i = 1; i <= 400; ++i)
        for (int j = -37; j <= 37; ++j) {
            const double x = 0.01 * i * i / 4.0, y = j / 10.0 + 0.05;
            const long double r = powl(static_cast<long double>(x), static_cast<long double>(y));
            worst = std::max(worst, std::fabs(static_cast<double>((dm::pow(x, y) - r) / r)) / kEps);
        }
    std::printf("  [VAL] detmath::pow      erro máx. = %.2f ulp (tol 16)\n", worst);
    CHECK(worst < 16.0 + kRefSlack);
    // hypot e casos especiais
    CHECK_NEAR(dm::hypot(3e200, 4e200) / 5e200, 1.0, 1e-15);
    CHECK(dm::log2(1024.0) == 10.0 && dm::log2(0.125) == -3.0);
    CHECK(dm::pow(2.0, 10.0) == 1024.0 && dm::pow(-2.0, 3.0) == -8.0 && std::isnan(dm::pow(-2.0, 0.5)));
    CHECK(dm::exp(0.0) == 1.0 && std::isinf(dm::exp(800.0)) && dm::exp(-800.0) == 0.0 && std::isinf(dm::log(0.0)));
    CHECK(std::isnan(dm::log(-1.0)) && std::isnan(dm::sin(INFINITY)));
}

TEST(faseA2_detmath_hash_dourado_igual_em_ARM64_e_x86_64) {
    // Varredura fixa de todas as funções; o hash FNV-1a dos bits precisa ser o mesmo em qualquer arquitetura.
    std::uint64_t h = 1469598103934665603ull;
    for (int i = -3000; i <= 3000; ++i) {
        const double x = i * 0.0731, p = 0.001 + i * i * 1.3e-4;
        h = fnv(h, dm::exp(x * 0.1)); h = fnv(h, dm::sin(x)); h = fnv(h, dm::cos(x)); h = fnv(h, dm::tan(x * 0.3));
        h = fnv(h, dm::log(p)); h = fnv(h, dm::log2(p)); h = fnv(h, dm::log10(p)); h = fnv(h, dm::log1p(p * 0.01));
        h = fnv(h, dm::pow(p, 0.37)); h = fnv(h, dm::pow(p, -2.5)); h = fnv(h, dm::atan(x)); h = fnv(h, dm::tanh(x * 0.2));
        h = fnv(h, dm::cbrt(x)); h = fnv(h, dm::expm1(x * 0.01)); h = fnv(h, dm::hypot(x, p));
    }
    std::printf("  [VAL] detmath hash = 0x%016llx\n", static_cast<unsigned long long>(h));
    constexpr std::uint64_t kGolden = 0xb604df85069f3dcdull;   // idêntico em -O0/-O3/-march=haswell (FMA) com -ffp-contract=off; sem a flag vira 0x6adce770b4971fb6
    CHECK_MSG(h == kGolden, "hash divergiu do dourado");
}
