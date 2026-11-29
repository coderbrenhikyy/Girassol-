// Projeto Girassol v3.1.0 — mbv1.cpp (Lote 3)
#include "girassol/detmath.hpp"
#include "girassol/mbv1.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <sstream>

namespace girassol::mb {

double hoeffdingUpper(int fp, int n, double delta) noexcept {
    if (n <= 0) return 1.0;
    delta = std::clamp(delta, 1e-300, 1.0);
    const double p = static_cast<double>(std::clamp(fp, 0, n)) / n;
    return std::min(1.0, p + std::sqrt(girassol::dm::log(1.0 / delta) / (2.0 * n)));
}

double deltaForIndex(double delta, int k) noexcept {
    k = std::max(1, k);
    return 6.0 * delta / (3.14159265358979323846 * 3.14159265358979323846 * static_cast<double>(k) * static_cast<double>(k));
}

double klDivergence(const std::vector<double>& p, const std::vector<double>& q, double eps) {
    if (p.size() != q.size() || p.empty()) return 1e9;
    double sp = 0, sq = 0;
    for (std::size_t i = 0; i < p.size(); ++i) { sp += std::max(0.0, p[i]) + eps; sq += std::max(0.0, q[i]) + eps; }
    double kl = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const double pi = (std::max(0.0, p[i]) + eps) / sp, qi = (std::max(0.0, q[i]) + eps) / sq;
        kl += pi * girassol::dm::log(pi / qi);
    }
    return std::max(0.0, kl);   // Gibbs: KL ≥ 0 (o max só remove −0 numérico)
}

std::vector<double> softmax(const std::vector<double>& z, double temperature) {
    std::vector<double> out(z.size());
    if (z.empty()) return out;
    const double t = std::max(1e-6, temperature);
    const double m = *std::max_element(z.begin(), z.end());
    double s = 0;
    for (std::size_t i = 0; i < z.size(); ++i) { out[i] = girassol::dm::exp((z[i] - m) / t); s += out[i]; }
    for (auto& v : out) v /= s;
    return out;
}

std::string PromotionDecision::json() const {
    std::ostringstream o; o.precision(6);
    auto num = [&](double v) { if (std::isfinite(v)) o << v; else o << (v > 0 ? "1e308" : "0"); };
    o << "{\"promoted\":" << (promoted ? "true" : "false") << ",\"hoeffding\":" << hoeffding << ",\"deltaK\":" << deltaK << ",\"kl\":" << kl
      << ",\"sizeLimit\":" << sizeLimit << ",\"thermalHeadroomC\":" << thermalHeadroomC;
    o << ",\"sequential\":" << (sequential ? "true" : "false") << ",\"probesUsed\":" << probesUsed << ",\"eValue\":";
    num(eValue); o << ",\"futilityE\":"; num(futilityE);
    o << ",\"stop\":\"" << stop << "\",\"reasons\":[";
    for (std::size_t i = 0; i < reasons.size(); ++i) o << (i ? "," : "") << '"' << reasons[i] << '"';
    o << "]}";
    return o.str();
}

PromotionDecision LoraGate::evaluate(const LoraCandidate& c, const TierPlan& plan, double headroom) {
    PromotionDecision d;
    ++k_;
    d.deltaK = deltaForIndex(pol_.delta, k_);
    d.hoeffding = hoeffdingUpper(c.falsePositives, c.nEval, d.deltaK);
    d.kl = c.klMean;
    // Limite de tamanho proporcional ao orçamento de LLM do tier (12 GB+ cresce sem teto fixo de 4 GB).
    d.sizeLimit = static_cast<std::uint64_t>(static_cast<double>(plan.llmBudgetBytes) * pol_.sizeFractionOfLlm);
    d.thermalHeadroomC = headroom;
    if (!plan.llmEnabled) d.reasons.emplace_back("tier sem LLM");
    if (c.nEval < 30) d.reasons.emplace_back("amostra insuficiente (n<30)");
    if (!(d.hoeffding <= pol_.fpMax)) d.reasons.emplace_back("limite de Hoeffding acima de epsilon");
    if (!(c.klMean <= pol_.klMax) || !std::isfinite(c.klMean)) d.reasons.emplace_back("KL acima do teto");
    if (c.sizeBytes == 0 || c.sizeBytes > d.sizeLimit) d.reasons.emplace_back("tamanho fora do limite do tier");
    if (!(c.p95LatencyMs <= pol_.latencyMaxMs)) d.reasons.emplace_back("latencia p95 acima do teto");
    if (!(c.energyJPerToken <= pol_.energyMaxJPerToken)) d.reasons.emplace_back("energia por token acima do teto");
    if (!(headroom >= pol_.minThermalHeadroomC)) d.reasons.emplace_back("folga termica insuficiente");
    d.promoted = d.reasons.empty();
    if (d.promoted) promoted_.push_back(c);
    return d;
}

// ───────────── portão sequencial (e-processos, mistura de supermartingais) ─────────────
const char* seqStatusName(SeqStatus s) noexcept {
    switch (s) {
        case SeqStatus::Continuar: return "continuar";
        case SeqStatus::Aceita: return "aceita";
        case SeqStatus::Futil: return "futil";
        case SeqStatus::Esgotada: return "esgotada";
    }
    return "?";
}

SequentialProbeTest::SequentialProbeTest(double epsilon, double deltaK, SequentialPolicy pol)
    : eps_(std::clamp(epsilon, 1e-4, 0.5)), deltaK_(std::clamp(deltaK, 1e-300, 0.5)), pol_(pol) {
    pol_.beta = std::clamp(pol_.beta, 1e-12, 0.5);
    pol_.minProbes = std::max(1, pol_.minProbes);
    pol_.maxProbes = std::max(pol_.minProbes, pol_.maxProbes);
    // Grades fixas (não dependem dos dados ⇒ cada componente é supermartingal; a média também é).
    // λ_m ∈ (0, 1/(1−ε)) estritamente, para que o fator 1 + λ(ε − 1) seja > 0 (log finito).
    const double lamMax = 0.98 / (1.0 - eps_), muMax = 0.98 / eps_;
    for (int m = 0; m < kGrid; ++m) {
        const double frac = static_cast<double>(m + 1) / kGrid;
        lam_[static_cast<std::size_t>(m)] = lamMax * frac;
        mu_[static_cast<std::size_t>(m)] = muMax * frac * frac;   // mais massa em apostas pequenas (p perto de ε)
    }
}

double SequentialProbeTest::logMeanExp(const std::array<double, kGrid>& v) noexcept {
    const double mx = *std::max_element(v.begin(), v.end());
    double s = 0;
    for (double x : v) s += girassol::dm::exp(x - mx);
    return mx + girassol::dm::log(s / kGrid);
}
double SequentialProbeTest::eValue() const noexcept { return girassol::dm::exp(logMeanExp(logW_)); }
double SequentialProbeTest::futilityE() const noexcept { return girassol::dm::exp(logMeanExp(logK_)); }

SeqStatus SequentialProbeTest::observe(bool falsePositive) noexcept {
    if (st_ != SeqStatus::Continuar) return st_;
    const double x = falsePositive ? 1.0 : 0.0;
    ++n_; fp_ += falsePositive ? 1 : 0;
    for (std::size_t m = 0; m < static_cast<std::size_t>(kGrid); ++m) {
        logW_[m] += girassol::dm::log1p(lam_[m] * (eps_ - x));
        logK_[m] += girassol::dm::log1p(mu_[m] * (x - eps_));
    }
    if (n_ < pol_.minProbes) return st_;
    if (logMeanExp(logW_) >= girassol::dm::log(1.0 / deltaK_)) st_ = SeqStatus::Aceita;
    else if (logMeanExp(logK_) >= girassol::dm::log(1.0 / pol_.beta)) st_ = SeqStatus::Futil;
    else if (n_ >= pol_.maxProbes) st_ = SeqStatus::Esgotada;
    return st_;
}

SequentialProbeTest LoraGate::beginSequential(SequentialPolicy sp) {
    ++k_;
    return SequentialProbeTest(pol_.fpMax, deltaForIndex(pol_.delta, k_), sp);
}

PromotionDecision LoraGate::finishSequential(const SequentialProbeTest& t, const LoraCandidate& c, const TierPlan& plan, double headroom) {
    PromotionDecision d;
    d.sequential = true;
    d.deltaK = t.deltaK();
    d.probesUsed = t.n();
    d.eValue = t.eValue(); d.futilityE = t.futilityE();
    d.stop = seqStatusName(t.status());
    d.hoeffding = hoeffdingUpper(t.falsePositives(), t.n(), d.deltaK);   // informativo
    d.kl = c.klMean;
    d.sizeLimit = static_cast<std::uint64_t>(static_cast<double>(plan.llmBudgetBytes) * pol_.sizeFractionOfLlm);
    d.thermalHeadroomC = headroom;
    if (!plan.llmEnabled) d.reasons.emplace_back("tier sem LLM");
    switch (t.status()) {
        case SeqStatus::Aceita: break;
        case SeqStatus::Futil: d.reasons.emplace_back("futilidade sequencial (e-valor de K_n >= 1/beta)"); break;
        case SeqStatus::Esgotada: d.reasons.emplace_back("orcamento de sondas esgotado sem evidencia"); break;
        case SeqStatus::Continuar: d.reasons.emplace_back("teste sequencial inconclusivo"); break;
    }
    if (!(c.klMean <= pol_.klMax) || !std::isfinite(c.klMean)) d.reasons.emplace_back("KL acima do teto");
    if (c.sizeBytes == 0 || c.sizeBytes > d.sizeLimit) d.reasons.emplace_back("tamanho fora do limite do tier");
    if (!(c.p95LatencyMs <= pol_.latencyMaxMs)) d.reasons.emplace_back("latencia p95 acima do teto");
    if (!(c.energyJPerToken <= pol_.energyMaxJPerToken)) d.reasons.emplace_back("energia por token acima do teto");
    if (!(headroom >= pol_.minThermalHeadroomC)) d.reasons.emplace_back("folga termica insuficiente");
    d.promoted = d.reasons.empty();
    if (d.promoted) {
        LoraCandidate pc = c; pc.nEval = t.n(); pc.falsePositives = t.falsePositives();
        promoted_.push_back(std::move(pc));
    }
    return d;
}

PromotionDecision LoraGate::evaluateSequential(const LoraCandidate& c, const std::vector<std::uint8_t>& probes, const TierPlan& plan,
                                               double headroom, SequentialPolicy sp) {
    auto t = beginSequential(sp);
    for (auto x : probes) if (t.observe(x != 0) != SeqStatus::Continuar) break;
    return finishSequential(t, c, plan, headroom);
}

// ───────────── fabricantes de SoC ─────────────
const char* socVendorName(SocVendor v) noexcept {
    switch (v) {
        case SocVendor::Snapdragon: return "Snapdragon";
        case SocVendor::Exynos: return "Exynos";
        case SocVendor::MediaTek: return "MediaTek";
        case SocVendor::Generico: break;
    }
    return "Generico";
}

SocVendor socVendorFrom(const std::string& manufacturer, const std::string& model) noexcept {
    std::string s = manufacturer + " " + model;
    for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    auto has = [&](const char* k) { return s.find(k) != std::string::npos; };
    if (has("qcom") || has("qti") || has("qualcomm") || has("snapdragon") || has(" sm") || has("sdm")) return SocVendor::Snapdragon;
    if (has("exynos") || has("samsung s5e") || has("s5e") || has("slsi")) return SocVendor::Exynos;
    if (has("mediatek") || has("dimensity") || has("helio") || has(" mt")) return SocVendor::MediaTek;
    return SocVendor::Generico;
}

VendorThermalProfile vendorProfile(SocVendor v) noexcept {
    switch (v) {
        case SocVendor::Snapdragon: return {40.0, 8.5, 45.0};
        case SocVendor::Exynos: return {50.0, 10.0, 43.0};
        case SocVendor::MediaTek: return {45.0, 9.0, 44.0};
        case SocVendor::Generico: break;
    }
    return {45.0, 9.0, 44.0};
}

// ───────────── térmico ─────────────
void ThermalScheduler::setVendor(SocVendor v) noexcept {
    if (v == vendor_) return;
    vendor_ = v;
    const auto p = vendorProfile(v);
    tauS = p.tauS; rThermal = p.rThermal; tMaxC = p.tMaxC;
}

bool ThermalScheduler::observeHal(double h, double forecastS) noexcept {
    if (!std::isfinite(h) || h < 0.0 || h > 10.0) { halValid_ = false; hal_ = std::numeric_limits<double>::quiet_NaN(); return false; }
    hal_ = h; halForecastS_ = std::clamp(std::isfinite(forecastS) ? forecastS : 10.0, 0.0, 60.0); halValid_ = true;
    return true;
}

double ThermalScheduler::halHeadroomC(double ambientC) const noexcept {
    if (!halValid_) return std::numeric_limits<double>::infinity();
    const double amb = std::isfinite(ambientC) ? ambientC : 25.0;
    return (1.0 - hal_) * std::max(1.0, tMaxC - amb);
}

int ThermalScheduler::fidelityByHal(double h) noexcept {
    if (!std::isfinite(h)) return 4;
    return h < 0.5 ? 4 : h < 0.7 ? 3 : h < 0.85 ? 2 : h < 1.0 ? 1 : 0;
}
double ThermalScheduler::predict(double t, double ta, double p, double h) const noexcept {
    const double e = girassol::dm::exp(-std::max(0.0, h) / tauS);
    const double tInf = ta + rThermal * std::max(0.0, p);
    return tInf + (t - tInf) * e;
}

double ThermalScheduler::allowedPower(double t, double ta, double h) const noexcept {
    const double e = girassol::dm::exp(-std::max(1e-6, h) / tauS);
    const double num = tMaxC - ta - (t - ta) * e;
    return std::max(0.0, num / (rThermal * (1.0 - e)));
}

void ThermalScheduler::observe(double socC, double ambientC, double powerW, double dtS) {
    if (!std::isfinite(socC) || !std::isfinite(ambientC) || !std::isfinite(powerW) || dtS <= 0) return;
    if (hasLast_ && powerW > 0.2) {
        const double pred = predict(lastT_, ambientC, powerW, dtS);
        const double sens = powerW * (1.0 - girassol::dm::exp(-dtS / tauS));   // ∂T/∂R
        if (sens > 1e-6) rThermal = std::clamp(rThermal + 0.05 * (socC - pred) / sens, 2.0, 30.0);
    }
    lastT_ = socC; hasLast_ = true;
}

std::string BiosphereDecision::json() const {
    std::ostringstream o; o.precision(4);
    o << "{\"fidelity\":" << fidelity << ",\"maxTicksPerFrame\":" << maxTicksPerFrame << ",\"cognitionEveryTicks\":" << cognitionEveryTicks
      << ",\"llmAllowed\":" << (llmAllowed ? "true" : "false") << ",\"llmTokensPerSecond\":" << llmTokensPerSecond
      << ",\"microscopeMaxOrganisms\":" << microscopeMaxOrganisms << ",\"audioSampleRate\":" << audioSampleRate
      << ",\"allowedPowerW\":" << allowedPowerW << ",\"headroomC\":" << headroomC
      << ",\"thermalSource\":\"" << (halUsed ? "hal" : "rc") << "\",\"halHeadroom\":";
    if (std::isfinite(halHeadroom)) o << halHeadroom; else o << "null";
    o << ",\"vendor\":\"" << socVendorName(vendor) << "\"}";
    return o.str();
}

BiosphereDecision BiosphereController::update(const BiosphereInputs& in, const TierPlan& plan) {
    const double soc = std::isfinite(in.socTempC) ? in.socTempC : 40.0;
    const double amb = std::isfinite(in.ambientC) ? in.ambientC : 25.0;
    th_.setVendor(in.vendor);
    th_.observe(soc, amb, in.powerW, std::max(0.05, in.dtS));
    // Fallback (API < 30 ou HAL indisponível): modelo RC alimentado pela temperatura da bateria (+4 °C de offset).
    const double rcHead = th_.headroomC(std::max(soc, std::isfinite(in.batteryTempC) ? in.batteryTempC + 4.0 : soc));
    const bool hal = th_.observeHal(in.thermalHeadroom, in.forecastS);
    // Com HAL: a folga é o mínimo das duas estimativas (o HAL vê sensores de pele/SoC que o app não lê).
    const double head = hal ? std::min(rcHead, th_.halHeadroomC(amb)) : rcHead;
    static constexpr std::array<int, 7> kByStatus = {4, 4, 3, 2, 1, 0, 0};
    const int byStatus = kByStatus[static_cast<std::size_t>(std::clamp(in.thermalStatus, 0, 6))];
    const int byHeadC = head >= 8 ? 4 : head >= 5 ? 3 : head >= 3 ? 2 : head >= 1 ? 1 : 0;
    const int byHead = hal ? std::min(byHeadC, ThermalScheduler::fidelityByHal(in.thermalHeadroom)) : byHeadC;
    const int byBattery = in.charging ? 4 : in.batteryPct >= 50 ? 4 : in.batteryPct >= 30 ? 3 : in.batteryPct >= 15 ? 2 : in.batteryPct >= 5 ? 1 : 0;
    int target = std::min({byStatus, byHead, byBattery});
    if (in.batterySaver) target = std::min(target, 2);
    if (target < level_) { level_ = target; holdUp_ = 0; }               // degrada imediatamente (segurança)
    else if (target > level_) { if (++holdUp_ >= 5) { ++level_; holdUp_ = 0; } }   // sobe devagar (histerese)
    else holdUp_ = 0;

    BiosphereDecision d;
    d.fidelity = level_;
    static constexpr std::array<int, 5> kTicks = {2, 6, 12, 24, 48};
    static constexpr std::array<int, 5> kCog = {24, 6, 3, 2, 1};
    static constexpr std::array<int, 5> kOrg = {40, 80, 160, 280, 400};
    static constexpr std::array<int, 5> kSr = {16000, 16000, 22050, 32000, 32000};
    const auto L = static_cast<std::size_t>(level_);
    d.maxTicksPerFrame = kTicks[L];
    d.cognitionEveryTicks = kCog[L];
    d.llmAllowed = plan.llmEnabled && level_ >= 3;
    d.llmTokensPerSecond = d.llmAllowed ? (level_ == 4 ? 16 : 8) : 0;
    d.microscopeMaxOrganisms = kOrg[L];
    d.audioSampleRate = std::min(kSr[L], plan.voiceSampleRate > 0 ? std::max(16000, plan.voiceSampleRate) : 32000);
    d.allowedPowerW = th_.allowedPower(soc, amb, 30.0);
    if (hal) d.allowedPowerW *= std::clamp(1.0 - in.thermalHeadroom, 0.0, 1.0);
    d.headroomC = head;
    d.halUsed = hal;
    d.halHeadroom = hal ? in.thermalHeadroom : std::numeric_limits<double>::quiet_NaN();
    d.vendor = in.vendor;
    return d;
}

} // namespace girassol::mb
