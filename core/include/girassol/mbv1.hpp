// Projeto Girassol v3.1.0 — mbv1.hpp (Lote 3)
// MB-v1.0 ("Mente-Biosfera"): portão de promoção de LoRA descendente + controle térmico/energético.
// Nenhuma LoRA descendente é promovida sem passar, simultaneamente:
//   (1) limite de falso positivo de Hoeffding  p̂ + sqrt(ln(1/δ_k)/(2n)) ≤ ε, com δ_k = 6δ/(π²k²) (união sobre k);
//   (2) teto de divergência KL(P_base ‖ Q_lora) ≤ κ sobre o conjunto de sondas;
//   (3) limite de tamanho por tier (fração do orçamento de LLM — sem teto fixo de 4 GB);
//   (4) teto de latência p95 por token;
//   (5) controle térmico/energético (GirassolThermalScheduler + GirassolBiosphereController).
// Teorema T20: P(promover alguma LoRA com taxa real de FP > ε) ≤ δ.
#pragma once
#include "girassol/memory_tier_manager.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace girassol::mb {

[[nodiscard]] double hoeffdingUpper(int falsePositives, int n, double delta) noexcept;
/// δ_k = 6δ/(π² k²): Σ_k δ_k = δ (série de Basel) — validade simultânea para todas as promoções.
[[nodiscard]] double deltaForIndex(double delta, int k) noexcept;
/// KL(P‖Q) em nats com suavização aditiva ε (as duas distribuições são renormalizadas).
[[nodiscard]] double klDivergence(const std::vector<double>& p, const std::vector<double>& q, double eps = 1e-6);
[[nodiscard]] std::vector<double> softmax(const std::vector<double>& logits, double temperature = 1.0);

struct LoraCandidate {
    std::string id, parentId, path;
    int generation = 1;
    int rank = 8;
    std::uint64_t sizeBytes = 0;
    int nEval = 0;                 // sondas avaliadas (independentes)
    int falsePositives = 0;        // respostas aceitas indevidamente (violação de gramática/fato/segurança)
    double klMean = 0.0;           // KL médio base‖lora nas sondas
    double p95LatencyMs = 0.0;     // por token
    double energyJPerToken = 0.0;
};

struct PromotionPolicy {
    double fpMax = 0.05;           // ε
    double delta = 0.01;           // δ global
    double klMax = 0.15;           // κ (nats)
    double sizeFractionOfLlm = 0.10;
    double latencyMaxMs = 120.0;
    double energyMaxJPerToken = 0.6;
    double minThermalHeadroomC = 3.0;
};

struct PromotionDecision {
    bool promoted = false;
    double hoeffding = 1.0, deltaK = 0.0, kl = 0.0;
    std::uint64_t sizeLimit = 0;
    double thermalHeadroomC = 0.0;
    std::vector<std::string> reasons;   // motivos de rejeição (vazio se promovida)
    // Portão sequencial (Teorema T20-S): preenchidos apenas por evaluateSequential.
    bool sequential = false;
    int probesUsed = 0;
    double eValue = 1.0;        // e-processo de aceitação  W_n (H0: p ≥ ε)
    double futilityE = 1.0;     // e-processo de futilidade K_n (H0': p ≤ ε)
    std::string stop;           // "aceita" | "futil" | "esgotada"
    [[nodiscard]] std::string json() const;
};

// ───────────── portão sequencial anytime-valid (pendência D) ─────────────
// Observações X_i ∈ {0,1} (1 = falso positivo) i.i.d. Bernoulli(p).
//  Aceitação:  W_n = (1/M) Σ_m Π_{i≤n} (1 + λ_m (ε − X_i)),  λ_m ∈ (0, 1/(1−ε)]
//    sob H0: p ≥ ε,  E[1 + λ(ε − X)] = 1 + λ(ε − p) ≤ 1  ⇒  W_n é supermartingal não negativa, W_0 = 1.
//    Ville: P(∃n: W_n ≥ 1/δ_k) ≤ δ_k.  Promover só quando W_n ≥ 1/δ_k preserva T20 (união de Basel).
//  Futilidade: K_n = (1/M) Σ_m Π (1 + μ_m (X_i − ε)),  μ_m ∈ (0, 1/ε]
//    sob H0': p ≤ ε, K_n é supermartingal ⇒ P(descartar LoRA boa) ≤ β.  Descartar nunca promove,
//    portanto não pode aumentar o erro do tipo I de T20 (parada opcional é válida em qualquer tempo).
enum class SeqStatus : std::uint8_t { Continuar = 0, Aceita, Futil, Esgotada };
[[nodiscard]] const char* seqStatusName(SeqStatus s) noexcept;

struct SequentialPolicy {
    double beta = 0.05;          // taxa máxima de descarte de LoRAs boas (p ≤ ε)
    int minProbes = 30;          // nenhuma decisão antes de 30 sondas (compatível com o portão fixo)
    int maxProbes = 1200;        // orçamento máximo (≈ amostra fixa de Hoeffding com δ_k pequeno)
};

class SequentialProbeTest {
public:
    static constexpr int kGrid = 8;
    SequentialProbeTest(double epsilon, double deltaK, SequentialPolicy pol);
    SeqStatus observe(bool falsePositive) noexcept;
    [[nodiscard]] SeqStatus status() const noexcept { return st_; }
    [[nodiscard]] int n() const noexcept { return n_; }
    [[nodiscard]] int falsePositives() const noexcept { return fp_; }
    [[nodiscard]] double eValue() const noexcept;       // W_n
    [[nodiscard]] double futilityE() const noexcept;    // K_n
    [[nodiscard]] double deltaK() const noexcept { return deltaK_; }
    [[nodiscard]] double epsilon() const noexcept { return eps_; }
private:
    static double logMeanExp(const std::array<double, kGrid>& v) noexcept;
    double eps_, deltaK_; SequentialPolicy pol_;
    std::array<double, kGrid> lam_{}, mu_{}, logW_{}, logK_{};
    int n_ = 0, fp_ = 0;
    SeqStatus st_ = SeqStatus::Continuar;
};

/// Registro de linhagem: índice k cresce a cada AVALIAÇÃO (promovida ou não), garantindo T20.
class LoraGate {
public:
    explicit LoraGate(PromotionPolicy p = {}) : pol_(p) {}
    PromotionDecision evaluate(const LoraCandidate& c, const TierPlan& plan, double thermalHeadroomC);
    /// Inicia um teste sequencial: consome o índice k (δ_k) já no início, como no portão fixo.
    SequentialProbeTest beginSequential(SequentialPolicy sp = {});
    /// Conclui: promovida só se o teste aceitou E todos os demais critérios (KL, tamanho, latência, energia, térmico).
    PromotionDecision finishSequential(const SequentialProbeTest& t, const LoraCandidate& c, const TierPlan& plan, double thermalHeadroomC);
    /// Conveniência: executa as sondas na ordem dada (1 = falso positivo) com parada antecipada.
    PromotionDecision evaluateSequential(const LoraCandidate& c, const std::vector<std::uint8_t>& probes, const TierPlan& plan,
                                         double thermalHeadroomC, SequentialPolicy sp = {});
    [[nodiscard]] int evaluations() const noexcept { return k_; }
    [[nodiscard]] const std::vector<LoraCandidate>& promoted() const noexcept { return promoted_; }
    [[nodiscard]] const PromotionPolicy& policy() const noexcept { return pol_; }
    void setEvaluations(int k) noexcept { k_ = k < 0 ? 0 : k; }
private:
    PromotionPolicy pol_;
    int k_ = 0;
    std::vector<LoraCandidate> promoted_;
};

/// Fabricante do SoC: perfis térmicos (τ, R, T_max) usados pelo modelo RC e pela leitura do Thermal HAL.
enum class SocVendor : std::uint8_t { Generico = 0, Snapdragon, Exynos, MediaTek };
[[nodiscard]] const char* socVendorName(SocVendor v) noexcept;
/// Deduz o fabricante a partir de Build.SOC_MANUFACTURER / SOC_MODEL / HARDWARE (sem diferenciar caixa).
[[nodiscard]] SocVendor socVendorFrom(const std::string& manufacturer, const std::string& model) noexcept;
struct VendorThermalProfile { double tauS, rThermal, tMaxC; };
[[nodiscard]] VendorThermalProfile vendorProfile(SocVendor v) noexcept;

/// GirassolThermalScheduler: modelo RC de 1ª ordem  τ dT/dt = T_a + R·P − T  (solução exata por passo).
/// allowedPower(h) é a maior potência constante que mantém T(t+h) ≤ T_max (Teorema T21).
class ThermalScheduler {
public:
    double tauS = 45.0;            // constante de tempo [s]
    double rThermal = 9.0;         // resistência térmica [K/W]
    double tMaxC = 44.0;           // limite de pele/carcaça confortável
    void observe(double socC, double ambientC, double powerW, double dtS);
    [[nodiscard]] double predict(double tNowC, double ambientC, double powerW, double h) const noexcept;
    [[nodiscard]] double allowedPower(double tNowC, double ambientC, double h) const noexcept;
    [[nodiscard]] double headroomC(double tNowC) const noexcept { return tMaxC - tNowC; }
    [[nodiscard]] double lastTempC() const noexcept { return lastT_; }
    /// Aplica o perfil do fabricante uma única vez por troca (preserva o R adaptado entre amostras).
    void setVendor(SocVendor v) noexcept;
    [[nodiscard]] SocVendor vendor() const noexcept { return vendor_; }
    /// Thermal HAL: h = PowerManager.getThermalHeadroom(forecast) (0 = frio, 1 = limiar SEVERE).
    /// Retorna false se h for NaN/inválido (API < 30, chamada < 1 s após a anterior ou HAL ausente).
    bool observeHal(double h, double forecastS) noexcept;
    [[nodiscard]] bool halValid() const noexcept { return halValid_; }
    [[nodiscard]] double halHeadroom() const noexcept { return hal_; }
    /// Folga em °C deduzida do HAL: (1 − h)·(T_max − T_amb), negativa além do limiar.
    [[nodiscard]] double halHeadroomC(double ambientC) const noexcept;
    /// Nível de fidelidade pelo HAL: h<0.5→4, <0.7→3, <0.85→2, <1→1, ≥1→0.
    [[nodiscard]] static int fidelityByHal(double h) noexcept;
private:
    double lastT_ = 30.0;
    bool hasLast_ = false;
    SocVendor vendor_ = SocVendor::Generico;
    double hal_ = std::numeric_limits<double>::quiet_NaN(), halForecastS_ = 10.0;
    bool halValid_ = false;
};

/// GirassolBiosphereController: transforma orçamento térmico/energético em níveis de fidelidade da simulação.
struct BiosphereInputs {
    double socTempC = 32.0, batteryTempC = 30.0, ambientC = 25.0, powerW = 2.0;
    double batteryPct = 80.0; bool charging = false; bool batterySaver = false;
    int thermalStatus = 0;         // PowerManager.THERMAL_STATUS_*
    double dtS = 1.0;
    /// PowerManager.getThermalHeadroom(10) normalizado (API 30+); NaN ⇒ indisponível ⇒ fallback RC/bateria.
    double thermalHeadroom = std::numeric_limits<double>::quiet_NaN();
    double forecastS = 10.0;
    SocVendor vendor = SocVendor::Generico;
};
struct BiosphereDecision {
    int fidelity = 4;              // 0 (sobrevivência) .. 4 (máxima)
    int maxTicksPerFrame = 48;
    int cognitionEveryTicks = 1;
    bool llmAllowed = true;
    int llmTokensPerSecond = 16;
    int microscopeMaxOrganisms = 400;
    int audioSampleRate = 32000;
    double allowedPowerW = 5.0;
    double headroomC = 10.0;
    bool halUsed = false;          // true: folga veio do Thermal HAL; false: modelo RC + bateria
    double halHeadroom = std::numeric_limits<double>::quiet_NaN();
    SocVendor vendor = SocVendor::Generico;
    [[nodiscard]] std::string json() const;
};
class BiosphereController {
public:
    BiosphereDecision update(const BiosphereInputs& in, const TierPlan& plan);
    [[nodiscard]] const ThermalScheduler& thermal() const noexcept { return th_; }
    ThermalScheduler& thermal() noexcept { return th_; }
    [[nodiscard]] int fidelity() const noexcept { return level_; }
private:
    ThermalScheduler th_;
    int level_ = 4;
    int holdUp_ = 0;               // histerese: subir de nível exige N amostras consecutivas folgadas
};

} // namespace girassol::mb
