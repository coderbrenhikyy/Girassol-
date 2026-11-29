// Projeto Girassol v3.1.0 — MemoryTierTest.kt (espelho Kotlin das fórmulas do MemoryTierManager)
package com.girassol.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class MemoryTierTest {
    private val gib = 1L shl 30
    private fun p(g: Long, low: Boolean = false) = DeviceProfile(g * gib, g * gib * 6 / 10, 4, 1.0, low)

    @Test fun classificacaoDosTiers() {
        assertEquals(MemoryTier.T2GB, MemoryTier.classify(2 * gib))
        assertEquals(MemoryTier.T4GB, MemoryTier.classify(4 * gib))
        assertEquals(MemoryTier.T8GB, MemoryTier.classify(8 * gib))
        assertEquals(MemoryTier.T12GB_PLUS, MemoryTier.classify(12 * gib))
        assertEquals(MemoryTier.T12GB_PLUS, MemoryTier.classify(64 * gib))
    }

    @Test fun monotonoESemTetoDe4Gb() {
        var prevU = 0L; var prevH = 0L
        for (g in longArrayOf(2, 3, 4, 6, 8, 12, 16, 24, 32, 64)) {
            val u = MemoryPlanner.usableBytes(p(g)); val h = MemoryPlanner.historyCapacity(p(g))
            assertTrue("U cresce ($g GB)", u > prevU); assertTrue("histórico cresce ($g GB)", h >= prevH)
            prevU = u; prevH = h
        }
        assertTrue("sem teto artificial: 32 GB usa > 4 GiB", MemoryPlanner.usableBytes(p(32)) > 4 * gib)
    }

    @Test fun formulaExplicita() {
        // T = 8 GiB, A = 4.8 GiB, reserva = 2 GiB ⇒ U = 0.85 · min(4.8, 6) GiB = 4.08 GiB
        val u = MemoryPlanner.usableBytes(p(8))
        assertEquals(0.85 * 8 * gib * 6 / 10, u.toDouble(), 1.0)
        assertTrue(MemoryPlanner.usableBytes(p(8, low = true)) < u)
    }
}
