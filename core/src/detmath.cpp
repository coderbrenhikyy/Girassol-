// Projeto Girassol — detmath.cpp (Fase A.2). Ver detmath.hpp. NÃO usar -ffast-math nem contração FMA neste arquivo.
#include "girassol/detmath.hpp"

#include <cmath>
#include <limits>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

namespace girassol::dm {
namespace {
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kLn2Hi = 6.93147180369123816490e-01;   // 32 bits finais zerados: k*kLn2Hi é exato (|k| < 2^20)
constexpr double kLn2Lo = 1.90821492927058770002e-10;
constexpr double kInvLn2 = 1.44269504088896338700e+00;
constexpr double kInvLn10 = 4.34294481903251816668e-01;
constexpr double kSqrtHalf = 0.70710678118654752440;
// π/2 em 3 partes de 33 bits (fdlibm)
constexpr double kP1 = 1.57079632673412561417e+00;
constexpr double kP2 = 6.07710050630396597660e-11;
constexpr double kP3 = 2.02226624871116645580e-21;
constexpr double kTwoOverPi = 6.36619772367581382433e-01;
constexpr double kTwoPi = 6.28318530717958647693e+00;

// núcleos fdlibm em |r| <= pi/4
double sinKernel(double x) noexcept {
    constexpr double S1 = -1.66666666666666324348e-01, S2 = 8.33333333332248946124e-03, S3 = -1.98412698298579493134e-04,
                     S4 = 2.75573137070700676789e-06, S5 = -2.50507602534068634195e-08, S6 = 1.58969099521155010221e-10;
    const double z = x * x;
    const double p = S2 + z * (S3 + z * (S4 + z * (S5 + z * S6)));
    return x + x * z * (S1 + z * p);
}
double cosKernel(double x) noexcept {
    constexpr double C1 = 4.16666666666666019037e-02, C2 = -1.38888888888741095749e-03, C3 = 2.48015872894767294178e-05,
                     C4 = -2.75573143513906633035e-07, C5 = 2.08757232129817482790e-09, C6 = -1.13596475577881948265e-11;
    const double z = x * x;
    const double p = C1 + z * (C2 + z * (C3 + z * (C4 + z * (C5 + z * C6))));
    const double hz = 0.5 * z;
    const double w = 1.0 - hz;
    return w + (((1.0 - w) - hz) + z * z * p);
}
// x = r + q (pi/2); retorna r e q mod 4
double reduce(double x, int& q) noexcept {
    if (std::fabs(x) > 1.0e6) x = std::fmod(x, kTwoPi);   // fmod é exata; perda de precisão absoluta ~|x|·1e-16 (documentada)
    const double k = std::nearbyint(x * kTwoOverPi);
    q = static_cast<int>(static_cast<long long>(k) & 3LL);
    return ((x - k * kP1) - k * kP2) - k * kP3;
}
} // namespace

double exp(double x) noexcept {
    if (x != x) return x;
    if (x > 709.782712893384) return kInf;
    if (x < -745.1332191019412) return 0.0;
    const double k = std::nearbyint(x * kInvLn2);
    const double r = (x - k * kLn2Hi) - k * kLn2Lo;
    double p = 1.0;   // Horner: 1 + r(1 + r/2(1 + r/3(...)))  (grau 13)
    for (int n = 13; n >= 1; --n) p = 1.0 + (r / static_cast<double>(n)) * p;
    return std::ldexp(p, static_cast<int>(k));
}

double expm1(double x) noexcept {
    if (x != x) return x;
    if (std::fabs(x) < 0.5) {
        double p = 1.0;
        for (int n = 18; n >= 2; --n) p = 1.0 + (x / static_cast<double>(n)) * p;
        return x * p;
    }
    return exp(x) - 1.0;
}

double log(double x) noexcept {
    if (x != x) return x;
    if (x < 0.0) return kNaN;
    if (x == 0.0) return -kInf;
    if (x == kInf) return x;
    int e = 0;
    double m = std::frexp(x, &e);   // m em [0.5, 1)
    if (m < kSqrtHalf) { m *= 2.0; --e; }
    const double f = m - 1.0;
    const double s = f / (2.0 + f);
    const double z = s * s;
    double p = 1.0 / 23.0;
    for (int n = 21; n >= 3; n -= 2) p = 1.0 / static_cast<double>(n) + z * p;   // 1/3 + z(1/5 + ...)
    const double series = 2.0 * s + 2.0 * s * z * p;                            // 2 atanh(s)
    const double de = static_cast<double>(e);
    return de * kLn2Hi + (de * kLn2Lo + series);
}

double log1p(double x) noexcept {
    if (x != x) return x;
    if (x < -1.0) return kNaN;
    if (x == -1.0) return -kInf;
    const double u = 1.0 + x;
    if (u == 1.0) return x;
    if (u == kInf) return u;
    return log(u) * x / (u - 1.0);
}

double log2(double x) noexcept {
    if (x != x) return x;
    if (x < 0.0) return kNaN;
    if (x == 0.0) return -kInf;
    if (x == kInf) return x;
    int e = 0;
    double m = std::frexp(x, &e);
    if (m < kSqrtHalf) { m *= 2.0; --e; }
    return static_cast<double>(e) + log(m) * kInvLn2;
}

double log10(double x) noexcept { return log(x) * kInvLn10; }

double pow(double x, double y) noexcept {
    if (y == 0.0 || x == 1.0) return 1.0;
    if (x != x || y != y) return kNaN;
    const bool yInt = y == std::floor(y);
    if (yInt && std::fabs(y) <= 32.0) {
        unsigned n = static_cast<unsigned>(std::fabs(y));
        double r = 1.0, b = x;
        while (n) { if (n & 1u) r *= b; b *= b; n >>= 1; }
        return y < 0.0 ? 1.0 / r : r;
    }
    if (x == 0.0) return y > 0.0 ? 0.0 : kInf;
    if (x < 0.0) {
        if (!yInt) return kNaN;
        const bool odd = std::fmod(std::fabs(y), 2.0) == 1.0;
        const double v = exp(y * log(-x));
        return odd ? -v : v;
    }
    return exp(y * log(x));
}

double sin(double x) noexcept {
    if (x != x || x == kInf || x == -kInf) return kNaN;
    int q = 0;
    const double r = reduce(x, q);
    switch (q) { case 0: return sinKernel(r); case 1: return cosKernel(r); case 2: return -sinKernel(r); default: return -cosKernel(r); }
}
double cos(double x) noexcept {
    if (x != x || x == kInf || x == -kInf) return kNaN;
    int q = 0;
    const double r = reduce(x, q);
    switch (q) { case 0: return cosKernel(r); case 1: return -sinKernel(r); case 2: return -cosKernel(r); default: return sinKernel(r); }
}
double tan(double x) noexcept {
    if (x != x || x == kInf || x == -kInf) return kNaN;
    int q = 0;
    const double r = reduce(x, q);
    return (q & 1) == 0 ? sinKernel(r) / cosKernel(r) : -cosKernel(r) / sinKernel(r);
}

double atan(double x) noexcept {
    if (x != x) return x;
    constexpr double kPi2 = 1.57079632679489661923, kPi6 = 0.52359877559829887308, kSqrt3 = 1.73205080756887729353;
    const double ax = std::fabs(x);
    double a, add = 0.0;
    bool inv = false;
    if (ax > 1.0) { a = 1.0 / ax; inv = true; } else a = ax;
    if (a > 0.2679491924311227) { a = (a * kSqrt3 - 1.0) / (kSqrt3 + a); add = kPi6; }
    const double z = a * a;
    double p = 1.0 / 29.0;
    for (int n = 27; n >= 1; n -= 2) p = (((n / 2) % 2 == 0) ? 1.0 : -1.0) / static_cast<double>(n) + z * p;   // série alternada
    double r = a * p + add;
    if (inv) r = kPi2 - r;
    return x < 0.0 ? -r : r;
}

double tanh(double x) noexcept {
    if (x != x) return x;
    const double ax = std::fabs(x);
    if (ax > 22.0) return x < 0.0 ? -1.0 : 1.0;
    const double em = expm1(2.0 * ax);
    const double t = em / (em + 2.0);
    return x < 0.0 ? -t : t;
}

double cbrt(double x) noexcept {
    if (x == 0.0 || x != x || x == kInf || x == -kInf) return x;
    const double a = std::fabs(x);
    int e = 0;
    double m = std::frexp(a, &e);
    int q = e / 3, r = e % 3;
    if (r < 0) { r += 3; --q; }
    m = std::ldexp(m, r);                 // m em [0.5, 8)
    double y = 1.5;
    for (int i = 0; i < 8; ++i) y = (2.0 * y + m / (y * y)) / 3.0;
    const double res = std::ldexp(y, q);
    return x < 0.0 ? -res : res;
}

double hypot(double x, double y) noexcept {
    double a = std::fabs(x), b = std::fabs(y);
    if (a == kInf || b == kInf) return kInf;
    if (a != a || b != b) return kNaN;
    if (a < b) { const double t = a; a = b; b = t; }
    if (a == 0.0) return 0.0;
    const double r = b / a;
    return a * std::sqrt(1.0 + r * r);
}

double fmod(double x, double y) noexcept { return std::fmod(x, y); }

} // namespace girassol::dm
