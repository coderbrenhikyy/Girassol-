// Projeto Girassol v3.1.0 — scales.hpp
// Replicação multiescala: átomo -> molécula -> termodinâmica -> planeta -> estrela.
// Cada escala exporta grandezas consumidas pelas camadas superiores (acoplamento ascendente)
// e recebe de volta fluxos agregados (acoplamento descendente: entropia, CO2, aerossóis).
#pragma once
#include <array>
#include <cstdint>
#include "girassol/common.hpp"

namespace girassol {

namespace atomic {
/// Energia do nível n no modelo de Bohr para número atômico Z [eV]: E_n = -13.6057 Z^2 / n^2.
[[nodiscard]] double bohrEnergyEv(int Z, int n) noexcept;
/// Comprimento de onda da transição n2->n1 [m]: lambda = hc / |E_n2 - E_n1|.
[[nodiscard]] double transitionWavelength(int Z, int n1, int n2) noexcept;
/// Energia de um fóton [J]: E = h c / lambda.
[[nodiscard]] double photonEnergy(double lambdaMeters) noexcept;
/// Fótons PAR (400–700 nm) por joule, aproximando com lambda médio = 550 nm. [mol fótons J^-1]
[[nodiscard]] double parMolPhotonsPerJoule() noexcept;
} // namespace atomic

namespace chem {
/// Arrhenius: k = A exp(-Ea / (R T)).
[[nodiscard]] double arrhenius(double A, double EaJmol, double T) noexcept;
/// Q10: fator multiplicativo de taxa biológica: Q10^((T - Tref)/10).
[[nodiscard]] double q10Factor(double q10, double T, double Tref) noexcept;
/// pH da chuva em equilíbrio com CO2 (ppm) e sulfato/nitrato dissolvido [mol L^-1].
/// [H+] = sqrt(K_H K_a1 pCO2) + 2[SO4^2-] + [NO3-]  (eletroneutralidade, ácidos fortes totalmente dissociados)
[[nodiscard]] double rainPh(double co2ppm, double sulfateMolL, double nitrateMolL, double T) noexcept;
} // namespace chem

namespace thermo {
/// Produção de entropia radiativa planetária [W m^-2 K^-1]:
/// sigma = Q_abs / T_planeta - Q_abs / T_sol >= 0 (2ª lei) para T_planeta < T_sol.
[[nodiscard]] double entropyProduction(double qAbs, double tPlanet, double tSun) noexcept;
/// Temperatura de equilíbrio radiativo: T_e = [S (1-a) / (4 eps sigma)]^(1/4).
[[nodiscard]] double equilibriumTemperature(double S, double albedo, double emissivity) noexcept;
} // namespace thermo

namespace astro {
/// Luminosidade de corpo negro esférico: L = 4 pi R^2 sigma T^4.
[[nodiscard]] double luminosity(double radiusM, double teffK) noexcept;
/// Brilho do Sol jovem (Gough 1981): L(t) = L0 / (1 + 0.4 (1 - t/t0)), t em Ganos, t0 = 4.57.
[[nodiscard]] double youngSunLuminosity(double ageGyr) noexcept;
/// Massa de Jeans [kg]: M_J = (5 k T / (G mu m_H))^(3/2) (3 / (4 pi rho))^(1/2).
[[nodiscard]] double jeansMass(double T, double rho, double mu) noexcept;
/// Tempo de queda livre [s]: t_ff = sqrt(3 pi / (32 G rho)).
[[nodiscard]] double freeFallTime(double rho) noexcept;
} // namespace astro

/// Estado estelar/planetário integrado ao mundo (acoplado ao clima).
struct StellarState {
    double ageGyr = 4.57;          // idade da estrela
    double luminosity = phys::kLsun;
    double distanceAU = 1.0;
    double eccentricity = 0.0167;
    double obliquityDeg = 23.44;
    double perihelionDeg = 102.9;
    double solarCyclePhase = 0.0;  // ciclo de ~11 anos
    double flareActivity = 0.0;    // 0..1 (tempestades geomagnéticas / auroras)
    double entropyProduced = 0.0;  // acumulado [J m^-2 K^-1]
};

class ScaleEngine {
public:
    explicit ScaleEngine(std::uint64_t seed);
    /// Avança dt segundos. Retorna S0 efetivo [W m^-2] para o planeta.
    double step(double dtSeconds, double dayOfYear);
    /// Insolação no topo da atmosfera [W m^-2] dada latitude/hora (declinação + excentricidade).
    [[nodiscard]] double toaInsolation(double latDeg, double dayOfYear, double hourOfDay) const noexcept;
    /// Recebe de volta o fluxo absorvido médio e a temperatura média (acoplamento descendente).
    void accumulateEntropy(double qAbs, double tPlanet, double dt) noexcept;
    [[nodiscard]] const StellarState& state() const noexcept { return s_; }
    [[nodiscard]] double solarConstant() const noexcept { return s0_; }
    void setState(const StellarState& s) noexcept { s_ = s; }
    // Checkpoint TLV (Lema L9): estado completo, incluindo S0 efetivo e o RNG estelar.
    [[nodiscard]] std::array<std::uint64_t, 4> rngState() const noexcept { return rng_.state(); }
    void restore(const StellarState& s, double s0, const std::array<std::uint64_t, 4>& rs) noexcept { s_ = s; s0_ = s0; rng_.setState(rs); }
private:
    StellarState s_;
    double s0_ = phys::kSolarS0;
    Rng rng_;
};

} // namespace girassol
