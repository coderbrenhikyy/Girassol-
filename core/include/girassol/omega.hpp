// Projeto Girassol v3.1.0 — omega.hpp (Lote 3)
// GiraV10OmegaEngine: dez camadas científicas/sensoriais acopladas ao World e expostas SOMENTE na aba Mundo.
//   V1 GiraStrata (solo em camadas, Green–Ampt, Darcy/Brooks–Corey, aquífero, bacias D8, erosão RUSLE)
//   V2 Fogo de Rothermel (mata e coberturas de ocas/casas)
//   V3 Demografia Gompertz–Makeham (tábua de vida, MLE com censura)
//   V4 Coevolução multiespécies (hospedeiro–patógeno, predador–presa, planta–polinizador)
//   V5 Economia termodinâmica (Leontief em energia, dual de preços, produção de entropia)
//   V6 Marcos de descoberta e justiça restaurativa
//   V7 Laboratório microscópico (água/solo/sangue/tecido com vírus, bactérias e parasitas ativos)
//   V8 Sentidos: câmera observadora, Vigília Silenciosa, estruturas liminares, áudio procedural, IK FABRIK
//   V9 Cognição (cognition.hpp) + MB-v1.0 (mbv1.hpp)
//   V10 Integridade: checkpoint TLV+CRC32, controlador da biosfera, métricas
// Princípio de integração: World::step não muda. O Omega avança DEPOIS de cada tick com RNG próprio
// (a sequência do RNG do mundo não é perturbada) e aplica retroalimentações limitadas e explícitas.
#pragma once
#include "girassol/cognition.hpp"
#include "girassol/mbv1.hpp"
#include "girassol/tlv.hpp"
#include "girassol/world.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace girassol::omega {

// ═════════════ V1 GiraStrata ═════════════
struct SoilLayer {
    double depthM = 0.3, porosity = 0.45, residual = 0.05, ksatMH = 0.02, theta = 0.25;
    double bcExponent = 11.0;      // expoente c de Brooks–Corey: K = Ks·Se^c
};
struct StrataCell {
    std::array<SoilLayer, 3> layer{};
    double pondedM = 0.0;          // lâmina sobre o solo
    double aquiferM = 0.5;         // armazenamento do aquífero (lâmina equivalente)
    double cumInfilM = 0.0;        // F de Green–Ampt (evento atual)
    double waterTableDepthM = 5.0;
    double runoffM = 0.0, baseflowM = 0.0, dischargeM3s = 0.0;
    double sedimentLoadKg = 0.0, erosionNetM = 0.0;
    int down = -1;                 // receptor D8 (-1 = exutório/sumidouro)
    double accumCells = 1.0;       // área de contribuição (células)
    int basin = -1;
};
struct StrataBalance {
    double precipM = 0, etM = 0, exportM = 0, storageBeforeM = 0, storageAfterM = 0;
    [[nodiscard]] double residual() const noexcept { return storageAfterM - storageBeforeM - (precipM - etM - exportM); }
    double sedimentDetachedKg = 0, sedimentDepositedKg = 0, sedimentExportKg = 0;
};
namespace strata_math {
/// Green–Ampt: f = Ks (1 + ψ Δθ / F)  [m/h]
[[nodiscard]] double greenAmptRate(double ksat, double psiM, double dTheta, double cumF) noexcept;
/// Brooks–Corey: K(θ) = Ks · Se^c, Se = (θ−θr)/(φ−θr)
[[nodiscard]] double brooksCoreyK(const SoilLayer& L) noexcept;
/// Energia cinética da chuva (Brown & Foster 1987) [MJ ha⁻¹ mm⁻¹]
[[nodiscard]] double rainKineticEnergy(double intensityMmH) noexcept;
/// Fator LS de Moore & Burch (1986): (A_s/22.13)^0.4 · (sin β / 0.0896)^1.3
[[nodiscard]] double lsFactor(double specificAreaM, double slopeDeg) noexcept;
/// Reservatório linear exato: fração drenada em Δt = 1 − e^{−Δt/τ}
[[nodiscard]] double linearReservoirOutflow(double storage, double tauH, double dtH) noexcept;
} // namespace strata_math

class GiraStrata {
public:
    void init(const World& w);
    /// Um passo horário. Teorema T16: θ ∈ [θr, φ] em todas as camadas e balanço hídrico exato (resíduo ≈ 0).
    void step(World& w, double dtH);
    void recomputeDrainage(const World& w);
    [[nodiscard]] const std::vector<StrataCell>& cells() const noexcept { return c_; }
    std::vector<StrataCell>& cells() noexcept { return c_; }
    [[nodiscard]] const StrataBalance& lastBalance() const noexcept { return bal_; }
    [[nodiscard]] double totalStorageM() const noexcept;
    [[nodiscard]] int basins() const noexcept { return nBasins_; }
    [[nodiscard]] double maxDischarge() const noexcept;
    [[nodiscard]] double meanWaterTableDepth() const noexcept;
    void write(tlv::Writer& o) const;
    bool read(tlv::Reader& r);
private:
    std::vector<StrataCell> c_;
    std::vector<int> order_;       // células por elevação decrescente
    StrataBalance bal_;
    int n_ = 0, nBasins_ = 0;
    double cellM_ = 4000.0;
};

// ═════════════ V2 Rothermel ═════════════
struct FuelModel {
    const char* name = "";
    double w0 = 0.034;     // carga seca [lb/ft²]
    double sigma = 3500;   // razão superfície/volume [1/ft]
    double depth = 1.0;    // [ft]
    double mx = 0.12;      // umidade de extinção (fração)
    double heat = 8000;    // [BTU/lb]
};
struct FireBehavior {
    double rosFtMin = 0, rosMMin = 0;      // taxa de propagação
    double reactionKwM2 = 0;               // intensidade de reação I_R
    double byramKwM = 0;                   // intensidade da linha de fogo (Byram)
    double flameM = 0;                     // comprimento de chama L = 0.0775 I^0.46
    double phiW = 0, phiS = 0;
    double residenceMin = 0;               // t_r = 384/σ (Anderson 1969)
    double lengthToWidth = 1;              // elipse (Anderson 1983)
};
namespace fire_math {
[[nodiscard]] const FuelModel& anderson(int model) noexcept;   // 1,3,8,10 e 14 (= cobertura de palha)
[[nodiscard]] FireBehavior rothermel(const FuelModel& f, double moistureFrac, double midflameWindMs, double slopeTan) noexcept;
/// Umidade de equilíbrio do combustível morto fino (Simard 1968) [fração]
[[nodiscard]] double equilibriumMoisture(double tempK, double rh) noexcept;
[[nodiscard]] FuelModel fuelForCell(const Cell& c) noexcept;
} // namespace fire_math
struct FireStats { int burningCells = 0; double maxRosMMin = 0, maxByramKwM = 0, meanFlameM = 0, burnedHaToday = 0; int roofIgnitions = 0, structuresDamaged = 0; };

// ═════════════ V3 Gompertz–Makeham ═════════════
struct GmParams { double lambda = 0.01, alpha = 3e-4, beta = 0.075; };   // μ(x) = λ + α e^{βx} [1/ano]
namespace demo_math {
[[nodiscard]] double hazard(const GmParams& p, double x) noexcept;
[[nodiscard]] double cumHazard(const GmParams& p, double x) noexcept;   // H(x) = λx + (α/β)(e^{βx} − 1)
[[nodiscard]] double survival(const GmParams& p, double x) noexcept;
/// P(morte em [x, x+h] | vivo em x) = 1 − exp(−[H(x+h) − H(x)])
[[nodiscard]] double intervalDeathProb(const GmParams& p, double x, double h) noexcept;
[[nodiscard]] double lifeExpectancy(const GmParams& p, double fromAge = 0.0) noexcept;
/// Amostra idade de morte por inversão (bissecção em H) — usado nos testes de recuperação de parâmetros.
[[nodiscard]] double sampleLifetime(const GmParams& p, double u) noexcept;
struct Obs { double entry = 0, exit = 0; bool died = false; };
/// Log-verossimilhança com truncamento à esquerda e censura à direita.
[[nodiscard]] double logLik(const GmParams& p, const std::vector<Obs>& obs) noexcept;
/// MLE por Nelder–Mead em (ln λ, ln α, ln β).
[[nodiscard]] GmParams fitMle(const std::vector<Obs>& obs, GmParams start);
} // namespace demo_math

// ═════════════ V4 Coevolução ═════════════
struct CoevoState {
    std::array<double, kPathogens> hostResistance{};   // traço médio do hospedeiro r_p ∈ [0,1]
    std::array<double, kPathogens> virulence{};        // virulência α_p > 0
    double preyVigilance = 0.2, hunterSkill = 0.1;     // corrida armamentista predador–presa
    double flowerDepth = 0.5, pollinatorTongue = 0.5;  // casamento de traços mutualista
    int days = 0;
};
namespace coevo_math {
/// Virulência ótima do trade-off β ∝ √α:  α* = γ + μ (Anderson & May 1982).
[[nodiscard]] double optimalVirulence(double gamma, double mu) noexcept;
/// Gradiente de seleção de ln R0 com β = b√α: ∂/∂α ln R0 = 1/(2α) − 1/(γ+μ+α).
[[nodiscard]] double virulenceGradient(double alpha, double gamma, double mu) noexcept;
} // namespace coevo_math

// ═════════════ V5 Economia termodinâmica ═════════════
inline constexpr int kSectors = 9;
[[nodiscard]] const char* sectorName(int s) noexcept;
namespace econ_math {
using Mat = std::array<std::array<double, kSectors>, kSectors>;
using Vec = std::array<double, kSectors>;
[[nodiscard]] const Mat& technicalCoefficients() noexcept;
/// Resolve (I − A) x = d por eliminação gaussiana com pivotamento parcial. false se singular.
bool solveLeontief(const Mat& A, const Vec& d, Vec& x) noexcept;
/// Série de Neumann Σ_{k<K} A^k d (converge se ρ(A) < 1 — Hawkins–Simon).
[[nodiscard]] Vec neumann(const Mat& A, const Vec& d, int terms) noexcept;
[[nodiscard]] double spectralRadiusBound(const Mat& A) noexcept;   // máx. soma de coluna (cota de ρ)
/// Dual: p = (I − A)^{-T} v (preço energético incorporado).
bool solveDual(const Mat& A, const Vec& v, Vec& p) noexcept;
} // namespace econ_math
struct EconomyState {
    econ_math::Vec finalDemand{}, grossOutput{}, embodiedIntensity{};
    double exergyEfficiency = 0, entropyJPerKDay = 0, metabolicMJDay = 0;
    double cumulativeOutputMJ = 0;
    bool solved = false;
};

// ═════════════ V6 Marcos e justiça restaurativa ═════════════
struct Milestone { int id = 0; std::string name; std::int64_t tick = -1; };
enum class JusticeStage : std::uint8_t { Escuta = 0, Reconhecimento, Reparacao, Reintegracao, Encerrado };
struct JusticeCase {
    std::uint32_t id = 0, offender = 0, victim = 0;
    std::int64_t opened = 0, closed = -1;
    double harm = 0, reparationKcal = 0;
    JusticeStage stage = JusticeStage::Escuta;
    bool recidivism = false;
};

// ═════════════ V7 Microscópio ═════════════
enum class SampleType : std::uint8_t { Agua = 0, Solo, Sangue, Tecido };
struct Organism {
    std::uint8_t kind = 0;         // índice em microbeTable()
    double x = 0, y = 0;           // µm (origem no centro do campo)
    double angle = 0;
    double speed = 0;              // µm/s
    double tumbleRate = 0;         // 1/s
    double diffusion = 0;          // µm²/s (Stokes–Einstein)
    bool infected = false;         // hemácia parasitada
    bool resolvable = true;        // acima do limite de resolução
};
struct MicrobeSpec {
    const char* label; const char* shape; double lengthUm, widthUm, speedUmS, tumbleHz; char gram; int pathogen; const char* note;
};
[[nodiscard]] const std::vector<MicrobeSpec>& microbeTable();
namespace micro_math {
/// Stokes–Einstein D = k_B T / (6 π η r) [µm²/s]
[[nodiscard]] double stokesEinstein(double tempK, double viscosityPaS, double radiusUm) noexcept;
/// Resolução de Abbe/Rayleigh d = 0.61 λ / NA [µm]
[[nodiscard]] double resolutionUm(double wavelengthUm, double na) noexcept;
[[nodiscard]] double fieldDiameterUm(double magnification) noexcept;   // FN 20 mm / objetiva
[[nodiscard]] int poisson(Rng& rng, double lambda);
} // namespace micro_math
struct MicroscopeSample {
    SampleType type = SampleType::Agua;
    int x = 0, y = 0; std::uint32_t citizen = 0;
    double magnification = 400, fieldUm = 500, resolution = 0.5, viscosity = 0.89e-3, tempK = 298;
    bool electron = false;
    double timeS = 0;
    std::vector<Organism> org;
    std::vector<int> belowResolution;   // contagem por tipo não resolvido opticamente
    std::string medium;
};

// ═════════════ V8 Sentidos ═════════════
struct SpringAxis { double x = 0, v = 0; };
namespace sense_math {
/// Mola criticamente amortecida — solução exata; nunca ultrapassa o alvo se (x0−alvo)·v0 ≥ 0 (Lema L10).
void criticalSpring(SpringAxis& a, double target, double omega, double dt) noexcept;
} // namespace sense_math
enum class CameraMode : std::uint8_t { Livre = 0, Seguir, Vigilia };
struct ObserverCamera {
    CameraMode mode = CameraMode::Livre;
    SpringAxis x, y, h;            // posição (células) e altura (células)
    double targetX = 0, targetY = 0, targetH = 18;
    std::uint32_t follow = 0;
    std::string focus;             // rótulo do foco atual
    double dwellS = 0, focusSalience = 0;
    int viewDistance = 16;
};
struct Liminal { std::string kind, note; int x = 0, y = 0; double intensity = 0; };
struct Salient { std::string label; double x = 0, y = 0, score = 0; };

struct Vec3 { double x = 0, y = 0, z = 0; };
namespace ik {
/// FABRIK (Aristidou & Lasenby 2011). Raiz fixa em joints[0]. Retorna nº de iterações; preserva comprimentos (T24).
int fabrik(std::vector<Vec3>& joints, const Vec3& target, double tol, int maxIter);
[[nodiscard]] double dist(const Vec3& a, const Vec3& b) noexcept;
} // namespace ik

struct AmbientState {
    double rainMmH = 0, windMs = 0, fire = 0, birds = 0, insects = 0, daylight = 1, river = 0;
    double thunderDistanceKm = -1;  // < 0: sem trovão
    double thunderPan = 0;          // −1 (esq) .. 1 (dir)
    double thunderAgeS = 0;
};
namespace audio {
/// Paisagem sonora estéreo PCM16 (intercalada L,R). Determinística dado (state, seed).
[[nodiscard]] std::vector<std::int16_t> render(const AmbientState& s, int frames, int sampleRate, std::uint64_t seed);
/// Atraso do trovão: d / 343 m/s.
[[nodiscard]] inline double thunderDelayS(double distanceKm) noexcept { return distanceKm * 1000.0 / 343.0; }
} // namespace audio

// ═════════════ Motor Omega ═════════════
struct OmegaDayOut {
    std::vector<std::pair<std::uint32_t, std::string>> facts, dreams;
    std::vector<JusticeCase> justiceChanged;
    std::vector<Milestone> milestonesReached;
    std::string metricsJson;
};

class GiraV10OmegaEngine {
public:
    explicit GiraV10OmegaEngine(const World& w);
    /// Avança todas as camadas após um tick do World.
    void step(World& w);
    /// Gancho de fim de dia (antes de o World limpar os buffers diários).
    void onDayEnd(World& w, const DailySummary& d);
    [[nodiscard]] std::string json(const World& w) const;
    [[nodiscard]] std::string cognitionJson(const World& w, std::uint32_t id) const { return cog_.json(w, id); }

    // V7
    std::string sample(const World& w, SampleType t, int x, int y, std::uint32_t citizenId, double magnification, int maxOrganisms);
    std::string microscopeStep(double dtS);
    [[nodiscard]] const MicroscopeSample& microscope() const noexcept { return micro_; }
    // V8
    void setSilentVigil(bool on);
    [[nodiscard]] bool silentVigil() const noexcept { return cam_.mode == CameraMode::Vigilia; }
    void setCamera(int mode, double x, double y, std::uint32_t follow);
    std::string observerJson(const World& w, double dtS, int viewDistance);
    [[nodiscard]] std::vector<std::int16_t> renderAudio(const World& w, int frames, int sampleRate);
    [[nodiscard]] std::string poseJson(const World& w, std::uint32_t id) const;
    [[nodiscard]] std::vector<Liminal> liminal(const World& w) const;
    [[nodiscard]] std::vector<Salient> salience(const World& w) const;
    [[nodiscard]] AmbientState ambientAt(const World& w, double x, double y) const;
    // V10 serialização
    [[nodiscard]] std::vector<tlv::Record> records() const;
    bool applyRecords(const std::vector<tlv::Record>& recs);
    /// Depois de restaurar mundo + Omega: realinha cursores da cognição às listas do dia do mundo.
    void rebaseAfterRestore(const World& w) { cog_.rebaseCursors(w); }

    // acesso às camadas (testes/UI)
    GiraStrata& strata() noexcept { return strata_; }
    [[nodiscard]] const GiraStrata& strata() const noexcept { return strata_; }
    [[nodiscard]] const FireStats& fire() const noexcept { return fire_; }
    [[nodiscard]] const GmParams& gompertz() const noexcept { return gm_; }
    [[nodiscard]] const CoevoState& coevo() const noexcept { return coevo_; }
    [[nodiscard]] const EconomyState& economy() const noexcept { return econ_; }
    [[nodiscard]] const std::vector<Milestone>& milestones() const noexcept { return milestones_; }
    [[nodiscard]] const std::vector<JusticeCase>& justice() const noexcept { return cases_; }
    cog::CognitionSystem& cognition() noexcept { return cog_; }
    [[nodiscard]] const cog::CognitionSystem& cognition() const noexcept { return cog_; }
    mb::LoraGate& loraGate() noexcept { return gate_; }
    mb::BiosphereController& biosphere() noexcept { return bio_; }
    [[nodiscard]] const std::vector<demo_math::Obs>& lifeObservations() const noexcept;
    OmegaDayOut takeDayOut() { OmegaDayOut o = std::move(dayOut_); dayOut_ = {}; return o; }
    void markMilestone(int id, std::int64_t tick);

    int cognitionEveryTicks = 1;
    bool feedbackEnabled = true;   // retroalimentações explícitas (fogo→estruturas, justiça→afinidades, erosão→relevo)

private:
    void stepFire(World& w);
    void stepDemography(World& w);
    void stepCoevolutionDaily(World& w);
    void stepEconomyDaily(World& w, const DailySummary& d);
    void stepMilestones(World& w);
    void stepJusticeDaily(World& w);

    Rng rng_;
    GiraStrata strata_;
    FireStats fire_;
    GmParams gm_;
    std::vector<demo_math::Obs> lifeObs_;
    std::unordered_map<std::uint32_t, std::size_t> lifeIndex_;
    CoevoState coevo_;
    EconomyState econ_;
    std::vector<Milestone> milestones_;
    std::vector<JusticeCase> cases_;
    std::uint32_t nextCase_ = 1;
    std::unordered_map<std::uint64_t, std::int64_t> lastClosedPair_;
    MicroscopeSample micro_;
    ObserverCamera cam_;
    cog::CognitionSystem cog_;
    mb::LoraGate gate_;
    mb::BiosphereController bio_;
    OmegaDayOut dayOut_;
    std::uint64_t audioCounter_ = 0;
    double thunderClockS_ = 0;
    int hoursSinceDrainage_ = 0;
    int birthsSeen_ = 0, huntsOk_ = 0, librasSeen_ = 0;
};

} // namespace girassol::omega
