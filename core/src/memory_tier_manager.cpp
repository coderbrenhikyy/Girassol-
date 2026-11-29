// Projeto Girassol v3.1.0 — memory_tier_manager.cpp
#include "girassol/memory_tier_manager.hpp"
#include <algorithm>
#include <cmath>

namespace girassol {

MemoryTier MemoryTierManager::classify(std::uint64_t t) noexcept {
    // Fronteiras no ponto médio geométrico entre tiers nominais (dispositivos reportam < nominal).
    if (t < 3 * kGiB) return MemoryTier::Tier2GB;
    if (t < 6 * kGiB) return MemoryTier::Tier4GB;
    if (t < 10 * kGiB) return MemoryTier::Tier8GB;
    return MemoryTier::Tier12GBPlus;
}

const char* MemoryTierManager::tierName(MemoryTier t) noexcept {
    switch (t) {
        case MemoryTier::Tier2GB: return "2GB";
        case MemoryTier::Tier4GB: return "4GB";
        case MemoryTier::Tier8GB: return "8GB";
        case MemoryTier::Tier12GBPlus: return "12GB+";
    }
    return "?";
}

int MemoryTierManager::tierIndex(MemoryTier t) noexcept {
    switch (t) {
        case MemoryTier::Tier2GB: return 0;
        case MemoryTier::Tier4GB: return 1;
        case MemoryTier::Tier8GB: return 2;
        case MemoryTier::Tier12GBPlus: return 3;
    }
    return 0;
}

int MemoryTierManager::selectLocalModel(const TierPlan& p, const std::vector<LocalModel>& models) noexcept {
    if (!p.llmEnabled || p.llmBudgetBytes == 0) return -1;
    int best = -1, preferred = -1;
    for (std::size_t i = 0; i < models.size(); ++i) {
        const auto& m = models[i];
        if (!m.valid || m.bytes == 0) continue;
        if (m.bytes > p.llmBudgetBytes || p.llmKvBytes > p.llmBudgetBytes - m.bytes) continue;   // sem overflow
        if (!p.llmModel.empty() && m.name == p.llmModel) preferred = static_cast<int>(i);
        if (best < 0 || m.bytes > models[static_cast<std::size_t>(best)].bytes ||
            (m.bytes == models[static_cast<std::size_t>(best)].bytes && m.name < models[static_cast<std::size_t>(best)].name))
            best = static_cast<int>(i);
    }
    return preferred >= 0 ? preferred : best;
}

const std::vector<GgufModelSpec>& MemoryTierManager::catalog() {
    // Modelos abertos com bom PT-BR; tamanhos aproximados de Q4_K_M. Ordenado por tamanho.
    static const std::vector<GgufModelSpec> kCatalog = {
        {"qwen2.5-0.5b-instruct-q4_k_m.gguf", 0.5, 398 * kMiB, 24, 128},
        {"qwen2.5-1.5b-instruct-q4_k_m.gguf", 1.5, 986 * kMiB, 28, 256},
        {"qwen2.5-3b-instruct-q4_k_m.gguf",   3.1, 1930 * kMiB, 36, 256},
        {"qwen2.5-7b-instruct-q4_k_m.gguf",   7.6, 4680 * kMiB, 28, 512},
        {"qwen2.5-14b-instruct-q4_k_m.gguf", 14.8, 8990 * kMiB, 48, 1024},
    };
    return kCatalog;
}

std::uint64_t MemoryTierManager::kvBytes(const GgufModelSpec& m, int nCtx) noexcept {
    // K e V, f16 (2 bytes), por camada e por posição.
    return 2ULL * static_cast<std::uint64_t>(m.nLayer) * static_cast<std::uint64_t>(std::max(0, nCtx)) *
           static_cast<std::uint64_t>(m.dKv) * 2ULL;
}

TierPlan MemoryTierManager::plan(const DeviceProfile& d) {
    TierPlan p;
    const std::uint64_t total = d.totalRamBytes;
    const std::uint64_t avail = std::min(d.availRamBytes, total);
    p.tier = classify(total);

    const std::uint64_t reserveOs = std::max<std::uint64_t>(512 * kMiB, total / 4);
    const std::uint64_t headroom = total > reserveOs ? total - reserveOs : 0;
    const double sigma = d.lowMemoryFlag ? 0.60 : 0.85;
    p.usableBytes = static_cast<std::uint64_t>(sigma * static_cast<double>(std::min(avail, headroom)));

    double sLlm = 0.0;
    switch (p.tier) {
        case MemoryTier::Tier2GB: sLlm = 0.50; break;
        case MemoryTier::Tier4GB: sLlm = 0.55; break;
        case MemoryTier::Tier8GB: sLlm = 0.60; break;
        case MemoryTier::Tier12GBPlus: sLlm = 0.62; break;
    }
    const double sSim = 0.25;
    p.llmBudgetBytes = static_cast<std::uint64_t>(sLlm * static_cast<double>(p.usableBytes));
    p.simBudgetBytes = static_cast<std::uint64_t>(sSim * static_cast<double>(p.usableBytes));
    p.historyBudgetBytes = p.usableBytes - p.llmBudgetBytes - p.simBudgetBytes;

    // Seleção do maior modelo que caiba com n_ctx >= 512 (busca gulosa monotônica).
    p.llmEnabled = false;
    for (auto it = catalog().rbegin(); it != catalog().rend(); ++it) {
        const auto& m = *it;
        if (m.fileBytes + kvBytes(m, 512) + 64 * kMiB > p.llmBudgetBytes) continue;
        const std::uint64_t rest = p.llmBudgetBytes - m.fileBytes - 64 * kMiB; // 64 MiB p/ buffers de compute
        const std::uint64_t perTok = kvBytes(m, 1);
        std::uint64_t ctx = perTok ? rest / perTok : 0;
        ctx = std::min<std::uint64_t>(ctx, 32768);
        int pow2 = 512;
        while (static_cast<std::uint64_t>(pow2) * 2 <= ctx) pow2 *= 2;
        p.llmEnabled = true;
        p.llmModel = m.name;
        p.llmContext = pow2;
        p.llmKvBytes = kvBytes(m, pow2);
        break;
    }
    // Modo micro (tipicamente Tier 0 = 2 GB): nenhum modelo do catálogo cabe, mas um .gguf pequeno
    // presente no disco (≤ orçamento − reserva) ainda deve ser usado; o fallback simbólico fica só para
    // "nenhum .gguf utilizável". Reserva conservadora: 64 MiB de compute + 16 MiB de KV (n_ctx = 512).
    if (!p.llmEnabled && p.llmBudgetBytes > kMicroReserveBytes + 8 * kMiB) {
        p.llmEnabled = true;
        p.llmModel.clear();
        p.llmContext = 512;
        p.llmKvBytes = kMicroReserveBytes;
    }

    const double perf = std::max(0.25, d.perfFactor);
    const int cores = std::max(1, d.bigCores);
    const int nCpu = static_cast<int>(std::floor(32.0 * std::sqrt(static_cast<double>(cores)) * perf));
    const int nRam = static_cast<int>(std::floor(std::sqrt(0.5 * static_cast<double>(p.simBudgetBytes) / kBytesPerCell)));
    p.gridSide = std::clamp(std::min(nRam, nCpu), 16, 512);

    const int cCpu = static_cast<int>(64.0 * cores * perf);
    const auto cRam = static_cast<std::int64_t>(0.3 * static_cast<double>(p.simBudgetBytes) / kBytesPerCitizen);
    p.maxCitizens = static_cast<int>(std::clamp<std::int64_t>(std::min<std::int64_t>(cRam, cCpu), 4, 100000));

    p.historyCapacity = p.historyBudgetBytes / kBytesPerEvent;  // sem teto: linear em T
    p.sqliteCacheKiB = static_cast<int>(std::clamp<std::uint64_t>(p.historyBudgetBytes / 64 / 1024, 2048, 262144));
    p.voiceSampleRate = (p.tier == MemoryTier::Tier2GB) ? 16000 : 22050;
    return p;
}

TierPlan MemoryTierManager::applyTrim(const TierPlan& in, TrimLevel level) {
    TierPlan p = in;
    const int lv = static_cast<int>(level);
    if (lv >= static_cast<int>(TrimLevel::RunningModerate)) {
        p.historyCapacity /= 2;
        p.sqliteCacheKiB = std::max(1024, p.sqliteCacheKiB / 2);
    }
    if (lv >= static_cast<int>(TrimLevel::RunningLow) && p.llmEnabled) {
        p.llmContext = std::max(512, p.llmContext / 2);
        for (const auto& m : catalog()) if (m.name == p.llmModel) p.llmKvBytes = kvBytes(m, p.llmContext);
    }
    if (lv >= static_cast<int>(TrimLevel::RunningCritical)) {
        p.llmEnabled = false;          // descarrega modelo; voz/diálogo passam ao fallback determinístico
        p.llmKvBytes = 0;
        p.historyCapacity /= 2;
    }
    return p;
}

} // namespace girassol
