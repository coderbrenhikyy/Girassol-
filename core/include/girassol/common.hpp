// Projeto Girassol v3.1.0 — common.hpp
// Constantes físicas, RNG determinístico (SplitMix64 + xoshiro256**), utilitários numéricos seguros.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "girassol/detmath.hpp"   // Fase A.2: exp/log/pow/sin/cos... determinísticos (use girassol::dm::, nunca std:: para transcendentais)

namespace girassol {

inline constexpr const char* kVersion = "3.1.0";

namespace phys {
inline constexpr double kSigmaSB   = 5.670374419e-8;   // Stefan–Boltzmann [W m^-2 K^-4]
inline constexpr double kSolarS0   = 1361.0;           // constante solar atual [W m^-2]
inline constexpr double kCp        = 1004.0;           // calor específico ar seco [J kg^-1 K^-1]
inline constexpr double kLv        = 2.501e6;          // calor latente de vaporização [J kg^-1]
inline constexpr double kLf        = 3.34e5;           // calor latente de fusão [J kg^-1]
inline constexpr double kRd        = 287.05;           // const. gás ar seco [J kg^-1 K^-1]
inline constexpr double kRv        = 461.5;            // const. gás vapor [J kg^-1 K^-1]
inline constexpr double kEps       = kRd / kRv;        // ~0.622
inline constexpr double kG         = 9.80665;          // gravidade [m s^-2]
inline constexpr double kOmega     = 7.2921159e-5;     // rotação da Terra [rad s^-1]
inline constexpr double kP0        = 101325.0;         // pressão padrão [Pa]
inline constexpr double kT0        = 273.15;           // 0 °C [K]
inline constexpr double kRhoW      = 1000.0;           // densidade da água [kg m^-3]
inline constexpr double kPi        = 3.14159265358979323846;
inline constexpr double kH         = 6.62607015e-34;   // Planck [J s]
inline constexpr double kC         = 2.99792458e8;     // luz [m s^-1]
inline constexpr double kKB        = 1.380649e-23;     // Boltzmann [J K^-1]
inline constexpr double kEv        = 1.602176634e-19;  // eV [J]
inline constexpr double kNA        = 6.02214076e23;    // Avogadro
inline constexpr double kRgas      = 8.314462618;      // [J mol^-1 K^-1]
inline constexpr double kGgrav     = 6.67430e-11;      // [m^3 kg^-1 s^-2]
inline constexpr double kMsun      = 1.98847e30;       // [kg]
inline constexpr double kRsun      = 6.957e8;          // [m]
inline constexpr double kLsun      = 3.828e26;         // [W]
inline constexpr double kAU        = 1.495978707e11;   // [m]
inline constexpr double kMp        = 1.67262192e-27;   // massa do próton [kg]
} // namespace phys

/// Limita x a [lo, hi] e converte NaN em lo (defesa contra propagação de NaN).
[[nodiscard]] inline double clampSafe(double x, double lo, double hi) noexcept {
    if (!(x == x)) return lo;               // NaN
    return std::min(hi, std::max(lo, x));
}
[[nodiscard]] inline float clampSafeF(float x, float lo, float hi) noexcept {
    if (!(x == x)) return lo;
    return std::min(hi, std::max(lo, x));
}
[[nodiscard]] inline double sq(double x) noexcept { return x * x; }
[[nodiscard]] inline double smoothstep(double e0, double e1, double x) noexcept {
    const double t = clampSafe((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// Gerador determinístico: xoshiro256** semeado por SplitMix64. Idêntico em ARM64 e x86-64.
class Rng {
public:
    explicit Rng(std::uint64_t seed = 0x6A09E667F3BCC909ULL) noexcept { reseed(seed); }
    void reseed(std::uint64_t seed) noexcept {
        std::uint64_t z = seed;
        for (auto& w : s_) w = splitmix(z);
    }
    [[nodiscard]] std::uint64_t next() noexcept {
        const std::uint64_t result = rotl(s_[1] * 5, 7) * 9;
        const std::uint64_t t = s_[1] << 17;
        s_[2] ^= s_[0]; s_[3] ^= s_[1]; s_[1] ^= s_[2]; s_[0] ^= s_[3];
        s_[2] ^= t; s_[3] = rotl(s_[3], 45);
        return result;
    }
    /// Uniforme em [0,1) com 53 bits.
    [[nodiscard]] double uniform() noexcept { return static_cast<double>(next() >> 11) * 0x1.0p-53; }
    [[nodiscard]] double uniform(double a, double b) noexcept { return a + (b - a) * uniform(); }
    /// Inteiro em [0, n) sem viés relevante (n>0).
    [[nodiscard]] std::uint32_t below(std::uint32_t n) noexcept {
        if (n == 0) return 0;
        return static_cast<std::uint32_t>(((next() >> 32) * static_cast<std::uint64_t>(n)) >> 32);  // Lemire (sem __int128)
    }
    [[nodiscard]] bool chance(double p) noexcept { return uniform() < p; }
    /// Normal padrão via Box–Muller (determinístico).
    [[nodiscard]] double normal() noexcept {
        double u1 = uniform(); if (u1 < 1e-300) u1 = 1e-300;
        const double u2 = uniform();
        return std::sqrt(-2.0 * girassol::dm::log(u1)) * girassol::dm::cos(2.0 * phys::kPi * u2);
    }
    [[nodiscard]] std::array<std::uint64_t, 4> state() const noexcept { return s_; }
    /// Lote 3: restauração exata do estado (checkpoint TLV+CRC32).
    void setState(const std::array<std::uint64_t, 4>& s) noexcept { s_ = s; if ((s_[0] | s_[1] | s_[2] | s_[3]) == 0) s_[0] = 1; }
private:
    static std::uint64_t rotl(std::uint64_t x, int k) noexcept { return (x << k) | (x >> (64 - k)); }
    static std::uint64_t splitmix(std::uint64_t& z) noexcept {
        z += 0x9E3779B97F4A7C15ULL;
        std::uint64_t r = z;
        r = (r ^ (r >> 30)) * 0xBF58476D1CE4E5B9ULL;
        r = (r ^ (r >> 27)) * 0x94D049BB133111EBULL;
        return r ^ (r >> 31);
    }
    std::array<std::uint64_t, 4> s_{};
};

/// Hash FNV-1a 64 usado para checagem de determinismo.
class Fnv1a {
public:
    void add(const void* data, std::size_t n) noexcept {
        const auto* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < n; ++i) { h_ ^= p[i]; h_ *= 0x100000001B3ULL; }
    }
    void addDouble(double d) noexcept {
        // quantiza para tornar o hash robusto a -0.0 vs 0.0
        const auto q = static_cast<std::int64_t>(std::llround(d * 1e6));
        add(&q, sizeof q);
    }
    [[nodiscard]] std::uint64_t value() const noexcept { return h_; }
private:
    std::uint64_t h_ = 0xCBF29CE484222325ULL;
};

} // namespace girassol
