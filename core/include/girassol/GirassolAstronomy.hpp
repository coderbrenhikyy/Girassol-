// Projeto Girassol — GirassolAstronomy.hpp
// Efemérides para o céu e os ritmos da vida (sem dependências externas):
//   • Sol: Meeus cap. 25 (precisão ~0,01°), equação do tempo (cap. 28), refração de Saemundsson;
//   • Lua: Meeus cap. 47 (termos principais, ~0,02°), paralaxe topocêntrica, fase, ângulo do limbo iluminado,
//     magnitude (Allen) e iluminância no topo da atmosfera;
//   • planetas Mercúrio–Saturno: elementos keplerianos aproximados do JPL (Standish, 1800–2050) + magnitudes;
//   • ~150 estrelas brilhantes (J2000, V, B−V) com precessão rigorosa (Meeus cap. 21) até a data;
//   • Via Láctea (coordenadas galácticas), Nuvens de Magalhães, Saco de Carvão;
//   • maré de equilíbrio Lua + Sol com números de Love (1 + k₂ − h₂ ≈ 0,69) e amplificação costeira;
//   • cor e iluminância do sol direto: massa de ar de Kasten–Young, extinção de Rayleigh + aerossóis.
// Convenções: ângulos em graus; azimute a partir do norte verdadeiro, crescendo para leste; JD em UT (o ΔT é
// somado internamente onde a teoria usa tempo dinâmico).
#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace girassol::astro {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;
constexpr double kAuKm = 149597870.7;
constexpr double kDeltaTSeconds = 69.2;   // TT − UT em 2025–2027

[[nodiscard]] double julianDay(int year, int month, double day) noexcept;          // calendário gregoriano, UT
[[nodiscard]] double gmstDeg(double jdUT) noexcept;                                // tempo sideral médio de Greenwich
[[nodiscard]] double meanObliquityDeg(double jdTT) noexcept;

struct Eq { double ra = 0, dec = 0, distKm = 0; };   // ascensão reta, declinação [°], distância geocêntrica [km]
struct Hz { double az = 0, alt = 0; };              // azimute (N→L) e altitude [°]

[[nodiscard]] Eq sunEquatorial(double jdUT) noexcept;
[[nodiscard]] double equationOfTimeMin(double jdUT) noexcept;                      // tempo solar aparente − médio [min]
[[nodiscard]] Eq moonEquatorial(double jdUT) noexcept;
/// Coordenadas eclípticas geocêntricas da Lua (λ, β [°], Δ [km]) — para testes contra Meeus.
void moonEcliptic(double jdUT, double& lambdaDeg, double& betaDeg, double& distKm) noexcept;

[[nodiscard]] double refractionDeg(double altTrueDeg) noexcept;
/// Equatorial → horizontal para o observador. `parallaxKm` > 0 aplica paralaxe topocêntrica (Lua).
[[nodiscard]] Hz horizontal(const Eq& e, double jdUT, double latDeg, double lonDeg, bool refraction = true) noexcept;
/// Inverso aproximado (sem refração): direção local → equatorial de data.
[[nodiscard]] Eq equatorialFromHorizontal(const Hz& h, double jdUT, double latDeg, double lonDeg) noexcept;

struct MoonPhase {
    double elongationDeg = 0, phaseAngleDeg = 0;   // ψ (Sol–Terra–Lua) e i (Sol–Lua–Terra)
    double illuminated = 0;                        // fração iluminada do disco
    double ageDays = 0;                            // desde a lua nova (0 … 29,53)
    double brightLimbDeg = 0;                      // ângulo de posição do limbo iluminado (N→L no céu)
    double magnitude = 0;                          // V aparente
    double illuminanceLux = 0;                     // no topo da atmosfera
    double semidiameterDeg = 0;
    const char* name = "";
    bool waxing = true;
};
[[nodiscard]] MoonPhase moonPhase(double jdUT) noexcept;

struct Planet { const char* name = ""; Eq eq; double magnitude = 0; float r = 1, g = 1, b = 1; };
[[nodiscard]] std::array<Planet, 5> planets(double jdUT) noexcept;                 // Mercúrio, Vênus, Marte, Júpiter, Saturno

struct Star { const char* name; const char* constellation; double raDeg, decDeg; float vmag, bv; };
[[nodiscard]] const std::vector<Star>& brightStars();
/// Estrelas tênues de fundo (V 3,5–6,3) com densidade crescente perto do plano galáctico (sorteio determinístico).
[[nodiscard]] const std::vector<Star>& faintStars();
/// J2000 → equinócio de data (precessão rigorosa, Meeus 21.2–21.4).
[[nodiscard]] Eq precessFromJ2000(double raDeg, double decDeg, double jdTT) noexcept;
/// Cor (RGB linear, máx = 1) pela temperatura de corpo negro estimada de B−V (Ballesteros 2012).
void bvToRgb(double bv, float& r, float& g, float& b) noexcept;
[[nodiscard]] double bvToKelvin(double bv) noexcept;

/// Coordenadas galácticas (l, b) de uma direção equatorial J2000.
void galactic(double raDeg, double decDeg, double& lDeg, double& bDeg) noexcept;
/// Disco e bojo da Via Láctea com nuvens estelares e faixas de poeira, em coordenadas galácticas (0 … ~1,6).
[[nodiscard]] double milkyWayDisk(double lDeg, double bDeg) noexcept;
/// Brilho relativo da Via Láctea, Nuvens de Magalhães e nebulosas escuras (0 … ~1) numa direção equatorial J2000.
[[nodiscard]] double milkyWay(double raDeg, double decDeg) noexcept;

/// Maré de equilíbrio [m] no local (Lua + Sol, números de Love). Oceano aberto: amplitude ~0,2–0,25 m.
[[nodiscard]] double equilibriumTideM(double jdUT, double latDeg, double lonDeg) noexcept;
/// Maré costeira [m]: equilíbrio amplificado pela plataforma (×3) com atraso de 2,5 h (intervalo lunitidal).
[[nodiscard]] double coastalTideM(double jdUT, double latDeg, double lonDeg) noexcept;

/// Sol direto: massa de ar (Kasten–Young 1989), transmitância RGB (Rayleigh λ^−4,05 + aerossóis Ångström) e
/// iluminância normal direta [lux] em céu limpo.
struct SunLight { double airmass = 0; float r = 1, g = 1, b = 1; double dniLux = 0; };
[[nodiscard]] SunLight sunLight(double altDeg, double aerosolOpticalDepth550 = 0.12) noexcept;

/// Tudo o que o céu precisa num instante.
struct SkyNow {
    double jdUT = 0, latDeg = 0, lonDeg = 0, lstDeg = 0;
    Hz sun, moon;
    Eq sunEq, moonEq;
    MoonPhase phase;
    double moonLuxGround = 0;      // luar no chão (céu limpo) [lux]
    double limitingMag = 6.5;      // magnitude limite (crepúsculo e luar)
    double tideM = 0;              // maré costeira
};
[[nodiscard]] SkyNow skyNow(double jdUT, double latDeg, double lonDeg) noexcept;

/// Direção local (az, alt) → vetor no espaço do renderizador (x = leste, y = cima). `mirrorNS` = true quando o eixo
/// −Z do mundo aponta para o SUL verdadeiro (continente espelhado no hemisfério sul); false: −Z = norte.
struct V3 { double x = 0, y = 0, z = 0; };
[[nodiscard]] V3 dirFromHz(double azDeg, double altDeg, bool mirrorNS) noexcept;
[[nodiscard]] Hz hzFromDir(V3 d, bool mirrorNS) noexcept;

} // namespace girassol::astro
