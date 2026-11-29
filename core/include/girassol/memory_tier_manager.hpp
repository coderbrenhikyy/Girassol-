// Projeto Girassol v3.1.0 — MemoryTierManager
// Escalonamento dinâmico 2/4/8/12+ GB SEM teto artificial de 4 GB.
// Fórmulas (ver DOCS_TEOREMAS_E_CIENCIA.md §8):
//   R_os  = max(512 MiB, rho_os * T)                    (reserva para SO/ART/GPU)
//   U     = sigma * max(0, min(A, T - R_os))             (memória utilizável, sigma=0.85)
//   B_llm = s_llm(tier) * U ; B_sim = s_sim * U ; B_hist = U - B_llm - B_sim
//   KV(n_ctx) = 2 * n_layer * n_ctx * d_kv * 2 bytes (f16)
//   N_grid = min( floor(sqrt(0.5*B_sim / bytes_cell)), N_cpu ),  N_cpu = floor(32*sqrt(cores)*perf)
//   C_max  = min( floor(0.3*B_sim / bytes_citizen), C_cpu )
//   H_cap  = floor(B_hist / bytes_event)   -> cresce linearmente e sem limite com T.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace girassol {

enum class MemoryTier : int { Tier2GB = 2, Tier4GB = 4, Tier8GB = 8, Tier12GBPlus = 12 };

struct DeviceProfile {
    std::uint64_t totalRamBytes = 0;
    std::uint64_t availRamBytes = 0;
    int bigCores = 4;            // núcleos de alto desempenho (Cortex-X/A7xx)
    double perfFactor = 1.0;     // 1.0 = Snapdragon 8 Gen 1 nominal; MediaTek/Exynos calibrados
    bool lowMemoryFlag = false;  // ActivityManager.MemoryInfo.lowMemory
};

struct GgufModelSpec {
    std::string name;
    double paramsBillions = 0;
    std::uint64_t fileBytes = 0;   // tamanho do GGUF Q4_K_M
    int nLayer = 0;
    int dKv = 0;                   // n_head_kv * head_dim
};

struct TierPlan {
    MemoryTier tier = MemoryTier::Tier2GB;
    std::uint64_t usableBytes = 0;
    std::uint64_t llmBudgetBytes = 0;
    std::uint64_t simBudgetBytes = 0;
    std::uint64_t historyBudgetBytes = 0;
    bool llmEnabled = false;
    std::string llmModel;          // vazio => fallback determinístico
    int llmContext = 0;
    std::uint64_t llmKvBytes = 0;
    int gridSide = 24;
    int maxCitizens = 8;
    std::uint64_t historyCapacity = 0;   // eventos de histórico mantidos em RAM
    int sqliteCacheKiB = 2048;           // PRAGMA cache_size = -N
    int voiceSampleRate = 16000;
};

/// Nível de pressão de memória (espelha ComponentCallbacks2.onTrimMemory).
enum class TrimLevel : int { None = 0, RunningModerate = 5, RunningLow = 10, RunningCritical = 15, Background = 40, Complete = 80 };

class MemoryTierManager {
public:
    static constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;
    static constexpr std::uint64_t kGiB = 1024ULL * kMiB;
    /// Reserva do modo micro (Tier 0): 64 MiB de buffers de compute + 16 MiB de KV para n_ctx = 512.
    static constexpr std::uint64_t kMicroReserveBytes = 80ULL * kMiB;
    static constexpr std::uint64_t kBytesPerCell = 512;      // ClimateCell + VegetationCell + fauna (18 grupos)
    static constexpr std::uint64_t kBytesPerCitizen = 4096;  // Citizen + afinidades + inventário + infecções
    static constexpr std::uint64_t kBytesPerEvent = 256;     // registro de histórico em RAM

    [[nodiscard]] static MemoryTier classify(std::uint64_t totalRamBytes) noexcept;
    [[nodiscard]] static const std::vector<GgufModelSpec>& catalog();
    [[nodiscard]] static std::uint64_t kvBytes(const GgufModelSpec& m, int nCtx) noexcept;
    [[nodiscard]] static TierPlan plan(const DeviceProfile& d);
    /// Replaneja sob pressão: reduz histórico/KV progressivamente sem invalidar o mundo.
    [[nodiscard]] static TierPlan applyTrim(const TierPlan& p, TrimLevel level);
    [[nodiscard]] static const char* tierName(MemoryTier t) noexcept;
    /// Índice do tier: 0 = 2 GB, 1 = 4 GB, 2 = 8 GB, 3 = 12 GB+.
    [[nodiscard]] static int tierIndex(MemoryTier t) noexcept;
    /// Modelo GGUF local (fora do APK, em <filesDir>/models). Seleção dinâmica por tier:
    /// o maior arquivo válido com bytes + KV(contexto do plano) ≤ orçamento de LLM; o nome sugerido
    /// pelo plano tem prioridade quando cabe. Retorna −1 se nenhum couber (⇒ fallback simbólico).
    struct LocalModel { std::string path, name; std::uint64_t bytes = 0; bool valid = false; };
    [[nodiscard]] static int selectLocalModel(const TierPlan& p, const std::vector<LocalModel>& models) noexcept;
};

} // namespace girassol
