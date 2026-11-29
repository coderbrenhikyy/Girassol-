// Projeto Girassol v3.1.0 — MemoryTier.kt
// Espelho Kotlin das fórmulas de MemoryTierManager (C++). O plano nativo é a fonte de verdade;
// este espelho serve para a UI e para testes JVM sem a .so.
//   U = σ · min(A, T − max(512 MiB, T/4)),  σ = 0.85 (0.60 com lowMemory)
//   tier(T): <3 GiB → 2GB, <6 GiB → 4GB, <10 GiB → 8GB, senão 12GB+  (sem teto artificial)
//   histórico = (1 − s_llm − 0.25) · U / 256 B  (cresce linearmente com U)
package com.girassol.core

data class DeviceProfile(
    val totalRamBytes: Long,
    val availRamBytes: Long,
    val bigCores: Int,
    val perfFactor: Double,
    val lowMemory: Boolean,
)

enum class MemoryTier(val label: String, val llmShare: Double) {
    T2GB("2GB", 0.50), T4GB("4GB", 0.55), T8GB("8GB", 0.60), T12GB_PLUS("12GB+", 0.62);

    companion object {
        private const val GIB = 1L shl 30
        fun classify(totalBytes: Long): MemoryTier = when {
            totalBytes < 3 * GIB -> T2GB
            totalBytes < 6 * GIB -> T4GB
            totalBytes < 10 * GIB -> T8GB
            else -> T12GB_PLUS
        }
    }
}

object MemoryPlanner {
    private const val MIB = 1L shl 20
    const val BYTES_PER_EVENT = 256L

    fun usableBytes(p: DeviceProfile): Long {
        val total = p.totalRamBytes.coerceAtLeast(0)
        val avail = p.availRamBytes.coerceIn(0, total)
        val reserve = maxOf(512 * MIB, total / 4)
        val headroom = (total - reserve).coerceAtLeast(0)
        val sigma = if (p.lowMemory) 0.60 else 0.85
        return (sigma * minOf(avail, headroom)).toLong()
    }

    fun historyCapacity(p: DeviceProfile): Long {
        val u = usableBytes(p)
        val tier = MemoryTier.classify(p.totalRamBytes)
        val llm = (tier.llmShare * u).toLong()
        val sim = (0.25 * u).toLong()
        return (u - llm - sim) / BYTES_PER_EVENT
    }
}
