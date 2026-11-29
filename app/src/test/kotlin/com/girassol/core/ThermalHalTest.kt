// Projeto Girassol v3.1.0 — fechamento do Lote 3 (pendência B): amostrador do Thermal HAL e parsing do JSON térmico.
package com.girassol.core

import com.girassol.world.TermicoState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ThermalHalTest {
    @Test fun normalizacaoDescartaValoresInvalidos() {
        assertTrue(ThermalHeadroomSampler.normalize(null).isNaN())
        assertTrue(ThermalHeadroomSampler.normalize(Float.NaN).isNaN())
        assertTrue(ThermalHeadroomSampler.normalize(Float.POSITIVE_INFINITY).isNaN())
        assertTrue(ThermalHeadroomSampler.normalize(-0.1f).isNaN())
        assertTrue(ThermalHeadroomSampler.normalize(11f).isNaN())
        assertEquals(0.75, ThermalHeadroomSampler.normalize(0.75f), 1e-6)
        assertEquals(1.2, ThermalHeadroomSampler.normalize(1.2f), 1e-6)   // além de SEVERE continua válido
    }

    @Test fun respeitaIntervaloMinimoDeUmSegundo() {
        val s = ThermalHeadroomSampler()
        var calls = 0
        val q = { calls++; 0.4f }
        assertEquals(0.4, s.sample(10_000L, q), 1e-6)
        assertEquals(0.4, s.sample(10_500L, q), 1e-6)   // reaproveita (o HAL devolveria NaN)
        assertEquals(1, calls)
        assertEquals(0.4, s.sample(11_000L, q), 1e-6)
        assertEquals(2, calls)
    }

    @Test fun excecaoOuNaNViramIndisponivel() {
        val s = ThermalHeadroomSampler(minIntervalMs = 0)
        assertTrue(s.sample(0L) { throw IllegalStateException("HAL ausente") }.isNaN())
        assertTrue(s.sample(1L) { Float.NaN }.isNaN())
        assertEquals(0.9, s.sample(2L) { 0.9f }, 1e-6)
    }

    @Test fun jsonTermicoComFonteHalOuRc() {
        val hal = TermicoState.parse("""{"fidelity":1,"maxTicksPerFrame":6,"cognitionEveryTicks":6,"llmAllowed":false,"llmTokensPerSecond":0,
            "microscopeMaxOrganisms":80,"audioSampleRate":16000,"allowedPowerW":0.4,"headroomC":1.6,"thermalSource":"hal","halHeadroom":0.92,"vendor":"Snapdragon"}""")
        assertEquals("hal", hal.thermalSource); assertEquals(0.92, hal.halHeadroom, 1e-9); assertEquals("Snapdragon", hal.vendor)
        val rc = TermicoState.parse("""{"fidelity":4,"headroomC":9,"thermalSource":"rc","halHeadroom":null}""")
        assertEquals("rc", rc.thermalSource); assertTrue(rc.halHeadroom.isNaN()); assertEquals("Generico", rc.vendor)
        val antigo = TermicoState.parse("""{"fidelity":3,"headroomC":5}""")   // JSON do Lote 3 inicial
        assertEquals("rc", antigo.thermalSource)
    }
}
