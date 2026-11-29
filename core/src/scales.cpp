// Projeto Girassol v3.1.0 — scales.cpp
#include "girassol/detmath.hpp"
#include "girassol/scales.hpp"

namespace girassol {
using namespace phys;

namespace atomic {
double bohrEnergyEv(int Z, int n) noexcept {
    if (n <= 0) return 0.0;
    return -13.605693 * static_cast<double>(Z * Z) / static_cast<double>(n * n);
}
double transitionWavelength(int Z, int n1, int n2) noexcept {
    const double dE = std::fabs(bohrEnergyEv(Z, n2) - bohrEnergyEv(Z, n1)) * kEv;
    if (dE <= 0.0) return 0.0;
    return kH * kC / dE;
}
double photonEnergy(double lambda) noexcept { return lambda > 0 ? kH * kC / lambda : 0.0; }
double parMolPhotonsPerJoule() noexcept { return 1.0 / (photonEnergy(550e-9) * kNA); } // ~4.6e-6 mol/J
} // namespace atomic

namespace chem {
double arrhenius(double A, double Ea, double T) noexcept {
    if (T <= 1.0) return 0.0;
    return A * girassol::dm::exp(-Ea / (kRgas * T));
}
double q10Factor(double q10, double T, double Tref) noexcept {
    return girassol::dm::pow(q10, clampSafe((T - Tref) / 10.0, -6.0, 6.0));
}
double rainPh(double co2ppm, double so4, double no3, double T) noexcept {
    // Constante de Henry do CO2 e Ka1 com dependência de van 't Hoff.
    const double invT = 1.0 / T - 1.0 / 298.15;
    const double kH = 3.4e-2 * girassol::dm::exp(2400.0 * invT);       // mol L^-1 atm^-1
    const double ka1 = 4.45e-7 * girassol::dm::exp(-1000.0 * invT);    // mol L^-1
    const double pco2 = std::max(0.0, co2ppm) * 1e-6;          // atm
    const double h = std::sqrt(kH * ka1 * pco2) + 2.0 * std::max(0.0, so4) + std::max(0.0, no3);
    return clampSafe(-girassol::dm::log10(std::max(h, 1e-14)), 0.0, 14.0);
}
} // namespace chem

namespace thermo {
double entropyProduction(double qAbs, double tPlanet, double tSun) noexcept {
    if (tPlanet <= 0 || tSun <= 0) return 0.0;
    return std::max(0.0, qAbs) * (1.0 / tPlanet - 1.0 / tSun);
}
double equilibriumTemperature(double S, double a, double eps) noexcept {
    return girassol::dm::pow(std::max(0.0, S) * (1.0 - a) / (4.0 * std::max(1e-6, eps) * kSigmaSB), 0.25);
}
} // namespace thermo

namespace astro {
double luminosity(double R, double T) noexcept { return 4.0 * kPi * R * R * kSigmaSB * girassol::dm::pow(T, 4); }
double youngSunLuminosity(double age) noexcept {
    const double t0 = 4.57;
    return kLsun / (1.0 + 0.4 * (1.0 - clampSafe(age, 0.0, 12.0) / t0));
}
double jeansMass(double T, double rho, double mu) noexcept {
    const double a = 5.0 * kKB * T / (kGgrav * mu * kMp);
    return girassol::dm::pow(a, 1.5) * std::sqrt(3.0 / (4.0 * kPi * rho));
}
double freeFallTime(double rho) noexcept { return std::sqrt(3.0 * kPi / (32.0 * kGgrav * rho)); }
} // namespace astro

ScaleEngine::ScaleEngine(std::uint64_t seed) : rng_(seed ^ 0xA5A5A5A5ULL) {
    s_.luminosity = astro::youngSunLuminosity(s_.ageGyr);
}

double ScaleEngine::step(double dt, double dayOfYear) {
    constexpr double kYear = 365.25 * 86400.0;
    s_.ageGyr += dt / (kYear * 1e9);
    // Ciclo solar de 11 anos: amplitude ±0.05% em S0 (Kopp & Lean 2011).
    s_.solarCyclePhase = std::fmod(s_.solarCyclePhase + dt / (11.0 * kYear), 1.0);
    const double cycle = 1.0 + 0.0005 * girassol::dm::sin(2.0 * kPi * s_.solarCyclePhase);
    // Atividade de flares: processo de Ornstein–Uhlenbeck positivo, maior no máximo do ciclo.
    const double target = 0.5 + 0.5 * girassol::dm::sin(2.0 * kPi * s_.solarCyclePhase);
    const double theta = dt / (3.0 * 86400.0);
    s_.flareActivity = clampSafe(s_.flareActivity + theta * (0.15 * target - s_.flareActivity)
                                 + 0.02 * std::sqrt(std::min(1.0, theta)) * rng_.normal(), 0.0, 1.0);
    s_.luminosity = astro::youngSunLuminosity(s_.ageGyr);
    // Distância Terra–Sol por anomalia aproximada: r = a (1 - e cos M).
    const double M = 2.0 * kPi * (dayOfYear - 3.0) / 365.25;
    s_.distanceAU = 1.0 - s_.eccentricity * girassol::dm::cos(M);
    s0_ = s_.luminosity / (4.0 * kPi * sq(s_.distanceAU * kAU)) * cycle;
    return s0_;
}

double ScaleEngine::toaInsolation(double latDeg, double doy, double hour) const noexcept {
    const double lat = latDeg * kPi / 180.0;
    const double decl = (s_.obliquityDeg * kPi / 180.0) * girassol::dm::sin(2.0 * kPi * (doy - 80.0) / 365.25);
    const double h = (hour - 12.0) * kPi / 12.0;                 // ângulo horário
    const double cosZ = girassol::dm::sin(lat) * girassol::dm::sin(decl) + girassol::dm::cos(lat) * girassol::dm::cos(decl) * girassol::dm::cos(h);
    return s0_ * std::max(0.0, cosZ);
}

void ScaleEngine::accumulateEntropy(double qAbs, double tPlanet, double dt) noexcept {
    s_.entropyProduced += thermo::entropyProduction(qAbs, tPlanet, 5772.0) * dt;
}

} // namespace girassol
