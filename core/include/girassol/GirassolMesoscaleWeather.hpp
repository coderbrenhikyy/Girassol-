// Projeto Girassol — GirassolMesoscaleWeather.hpp
// Climatologia de mesoescala sobre o mundo continental (128 × 128 células de 12,5 km cobrindo 1.600 × 1.600 km):
//   • ciclo sinótico de frentes frias secas que descem da cordilheira (NO) contra ar tropical úmido do sul;
//   • parcela de superfície integrada (adiabática seca até o NCL, pseudoadiabática acima) → CAPE e CIN;
//   • hodógrafa 0–1–6 km → cisalhamento 0–6 km e helicidade relativa à tempestade (SRH 0–1 km, movimento de Bunkers);
//   • tornados (EF1–EF5) nas planícies/vales do corredor: CAPE > 2.400 J/kg e SRH > 250 m²/s²;
//   • trombas d'água nas baías rasas e lagos: ar frio sobre água quente (ΔT água-ar > 12 °C) + gradiente 0–3 km
//     instável + convergência; tornádicas quando também há CAPE/SRH; ao tocar a terra viram tornados (landfall);
//   • furacões/tufões (Cat. 1–5) na bacia sul (SST ≥ 28,5 °C, cisalhamento fraco, Coriolis), perfil de vento de
//     Holland (1980), intensidade potencial pela SST, decaimento em terra de Kaplan–DeMaria (1995), maré de tempestade
//     e ondas.
// Vórtices: Burgers–Rott (v_θ = Γ/(2πr)·(1 − e^{−r²/r_c²}), v_r = −a r, w = 2 a z), base para o funil, a sucção radial e
// a órbita 3D de detritos e folhas no renderizador.
#pragma once
#include "girassol/GirassolJapanWorldScale.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace girassol::meso {

constexpr int kGrid = 128;
constexpr double kCellM = japan::kDomainM / kGrid;   // 12,5 km
constexpr double kG = 9.80665;

/// Vórtice de Burgers–Rott.
struct BurgersRott {
    double circulation = 0;   // Γ [m²/s]
    double coreRadius = 100;  // r_c [m]
    double inflow = 0.01;     // a [1/s]: v_r = −a r, w = 2 a z
    [[nodiscard]] double tangential(double r) const noexcept;
    [[nodiscard]] double radial(double r) const noexcept { return -inflow * r; }
    [[nodiscard]] double vertical(double z) const noexcept { return 2.0 * inflow * z; }
    [[nodiscard]] double vmax() const noexcept;                 // = 0,6382·Γ/(2π r_c)
    [[nodiscard]] double radiusOfMax() const noexcept { return 1.1209064 * coreRadius; }
    /// Γ que produz a velocidade máxima pedida com o raio de núcleo dado.
    [[nodiscard]] static BurgersRott fromVmax(double vmax, double coreRadius, double inflow);
    /// Vento 3D (x leste, y norte, z cima) no ponto relativo ao eixo (rotação ciclônica no hemisfério norte).
    void velocity(double dx, double dy, double z, double& u, double& v, double& w) const noexcept;
};

/// Altura do colar de spray marinho: energia cinética tangencial converte-se em altura (h = v²/2g, eficiência ~1).
[[nodiscard]] double sprayCollarHeight(double vmaxMs) noexcept;
/// Escala EF pela rajada (m/s). 0 = abaixo de EF0.
[[nodiscard]] int efScale(double vMs) noexcept;
/// Saffir–Simpson pelo vento sustentado (m/s). 0 = tempestade tropical.
[[nodiscard]] int saffirSimpson(double vMs) noexcept;
/// Perfil de Holland (1980): vento a r [m] com Rmax, Vmax, latitude [graus].
[[nodiscard]] double hollandWind(double r, double rmax, double vmax, double latDeg, double B = 1.6) noexcept;
/// Pressão de saturação do vapor [hPa] (Bolton 1980) e razão de mistura [kg/kg].
[[nodiscard]] double satVaporHpa(double tC) noexcept;
[[nodiscard]] double mixingRatio(double tdC, double pHpa) noexcept;

/// Sondagem simplificada → teoria da parcela.
struct Sounding {
    double t2C = 30, td2C = 24, z0 = 0;   // superfície
    double t500C = -12;                    // 500 hPa (~5,6 km)
    double lapseLow = 8.0;                 // K/km na camada 0–1,5 km
};
struct ParcelResult { double cape = 0, cin = 0, lclM = 0, lfcM = -1, elM = -1, liK = 0; };
[[nodiscard]] ParcelResult liftParcel(const Sounding& s) noexcept;
/// SRH 0–1 km [m²/s²] por integração na hodógrafa (camadas de 250 m) com movimento de Bunkers (desvio de 7,5 m/s à direita).
[[nodiscard]] double stormRelativeHelicity(double u0, double v0, double u1, double v1, double u6, double v6) noexcept;

enum class EventType : std::uint8_t { Tornado = 0, Waterspout = 1, Hurricane = 2 };
[[nodiscard]] const char* eventName(EventType t) noexcept;

struct SevereEvent {
    std::uint32_t id = 0;
    EventType type = EventType::Tornado;
    bool tornadic = false;                 // tromba tornádica (ou tornado que nasceu de tromba)
    bool fromLandfall = false;             // tornado que começou como tromba d'água
    double x = 0, y = 0;                   // posição do eixo [m]
    double heading = 0, speed = 12;        // deslocamento [rad, m/s]
    double ageH = 0, lifeH = 1;            // idade / duração prevista [h]
    double vmax = 0;                       // vento máximo [m/s]
    BurgersRott vortex;                    // tornado / tromba
    double sprayHeight = 0;                // tromba: altura do colar de spray [m]
    int rating = 0;                        // EF (tornado/tromba) ou categoria (furacão)
    // furacão
    double rmax = 0, outerRadius = 0, eyeRadius = 0, centralPressureHpa = 1010;
    double surgeM = 0, waveHeightM = 0;    // maré de tempestade / onda significativa no litoral atingido
    bool landfall = false;
    std::vector<japan::D3> track;          // trilha (cicatriz no solo para tornados)
    double maxCape = 0, maxSrh = 0, deltaTWaterAir = 0;   // ambiente no nascimento
};

struct CellState {
    double t2 = 25, td2 = 20, t500 = -10;  // °C
    double u10 = 0, v10 = 0, u1 = 0, v1 = 0, u6 = 0, v6 = 0;
    double cape = 0, cin = 0, srh = 0, shear06 = 0, lapse03 = 6.5, convergence = 0;
    double cloud = 0, rain = 0;            // fração, mm/h
    double sst = 20;                       // °C (água) ou NaN-like (−99) em terra
};

struct MonthStats { int tornadoes = 0, waterspouts = 0, hurricanes = 0, landfallConversions = 0; [[nodiscard]] int total() const noexcept { return tornadoes + waterspouts + hurricanes; } };

class MesoscaleWeather {
public:
    MesoscaleWeather(const japan::JapanWorld& world, std::uint64_t seed);

    void step(double dtHours);   // avança o tempo (passos internos de no máximo 1 h)
    [[nodiscard]] double hours() const noexcept { return hours_; }
    [[nodiscard]] const std::vector<SevereEvent>& active() const noexcept { return active_; }
    [[nodiscard]] const std::vector<SevereEvent>& history() const noexcept { return history_; }
    [[nodiscard]] const MonthStats& stats() const noexcept { return stats_; }
    [[nodiscard]] const CellState& cell(int i, int j) const noexcept { return cells_[static_cast<std::size_t>(j) * kGrid + i]; }
    /// Interpolação bilinear dos campos na posição [m] (câmera e entidades).
    [[nodiscard]] CellState sampleAt(double x, double y) const noexcept;
    /// Vento total na posição (fundo + vórtices ativos) [m/s].
    void windAt(double x, double y, double z, double& u, double& v, double& w) const noexcept;
    /// Elevação extra do mar por maré de tempestade na posição [m].
    [[nodiscard]] double surgeAt(double x, double y) const noexcept;
    /// Cobertura de nuvens e chuva incluindo bandas espirais / olho dos furacões.
    [[nodiscard]] double cloudAt(double x, double y) const noexcept;
    [[nodiscard]] double rainAt(double x, double y) const noexcept;
    [[nodiscard]] std::string json(int maxHistory = 12) const;
    /// Teste/demonstração: injeta um evento (mantém toda a física de evolução).
    std::uint32_t inject(SevereEvent e);

private:
    void updateFields();
    void spawnEvents();
    void advanceEvents(double dt);
    double rnd() noexcept;
    [[nodiscard]] bool isLand(double x, double y) const noexcept;
    [[nodiscard]] bool isShallowWater(double x, double y) const noexcept;
    [[nodiscard]] double latitude(double y) const noexcept { return 20.0 + 14.4 * (y / japan::kDomainM); }

    const japan::JapanWorld& world_;
    std::uint64_t rng_;
    double hours_ = 0, frontXi_ = -400e3, frontSpeed_ = 9.0, nextFrontH_ = 0;
    double lastTornadoH_ = -1e9, lastSpoutH_ = -1e9, lastHurricaneH_ = -1e9;
    std::uint32_t nextId_ = 1;
    std::vector<CellState> cells_;
    std::vector<float> elev_, landFrac_, shallow_, sst_;
    std::vector<SevereEvent> active_, history_;
    MonthStats stats_;
};

// ───────────────────────── Relâmpagos ─────────────────────────
// Processo de Poisson por tempestade ativa, com taxa de Price & Rind (1992): continental F = 3,44·10⁻⁵ H^4,9 e
// marinha F = 6,4·10⁻⁴ H^1,73 flashes/min (H = topo da nuvem em km). Cada flash tem 1–4 descargas de retorno
// separadas por 40–80 ms com decaimento ≈ 35 ms; posição no flanco do mesociclone (supercélula) ou na parede do olho e
// nas bandas (furacão). Sem estado: o resultado é função pura de (eventos, tempo, câmera, semente), igual em todo quadro.
struct LightningFlash {
    double intensity = 0;          // brilho relativo visto da câmera (1 ≈ descarga de retorno a ~5 km)
    double x = 0, y = 0;           // posição do canal [m]
    bool cloudToGround = false;
    int stroke = 0;                // índice da descarga de retorno (0 = primeira)
    std::uint32_t eventId = 0;
    double ratePerMin = 0;         // taxa somada das tempestades visíveis
};
/// Topo típico da nuvem [km] para o tipo de evento (supercélula ~15 km, cumulus congestus da tromba ~7 km, CB do furacão ~15 km).
[[nodiscard]] double stormCloudTopKm(const SevereEvent& e) noexcept;
/// Taxa de flashes [1/min] da tempestade (furacões: fórmula marinha × número de células convectivas da parede/bandas).
[[nodiscard]] double stormLightningRate(const SevereEvent& e) noexcept;
/// Flash mais brilhante visível em `timeSec` (segundos de tempo de tela). Tempestades a mais de 120 km são ignoradas.
[[nodiscard]] LightningFlash lightningAt(const std::vector<SevereEvent>& active, double timeSec, double camX, double camY, std::uint64_t seed = 0) noexcept;

} // namespace girassol::meso
