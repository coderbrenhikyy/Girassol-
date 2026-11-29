// Projeto Girassol v3.1.0 — OmegaStateTest.kt (JVM, Lote 3)
// Fixtures geradas pelo núcleo C++ real (Engine 8 GB, semente 3, 144 ticks): omega.json, cognition.json,
// microscope.json, observer.json, observer_vigil.json, pose.json, graphics.json, thermal.json.
// org.json (real na JVM) lança em chave duplicada, então este teste também guarda o contrato JSON do núcleo.
package com.girassol.world

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class OmegaStateTest {
    private fun res(name: String): String =
        requireNotNull(javaClass.classLoader?.getResourceAsStream(name)) { "$name ausente" }
            .bufferedReader(Charsets.UTF_8).use { it.readText() }

    @Test fun omegaCompleto() {
        val o = OmegaState.parse(res("omega.json"))
        assertEquals("GiraV10OmegaEngine", o.engine)
        assertTrue(o.tick > 0)
        assertTrue("balanço de massa (T16)", kotlin.math.abs(o.strata.massResidualM) < 1e-6)
        assertTrue(o.strata.basins > 0 && o.strata.meanWaterTableM >= 0.0)
        assertTrue(o.fire.maxRosMMin >= 0.0 && o.fire.burningCells >= 0)
        assertTrue(o.demography.alpha > 0.0 && o.demography.beta > 0.0)
        assertTrue(o.demography.hazard(80.0) > o.demography.hazard(20.0))
        assertEquals(9, o.coevolution.pathogens.size)
        o.coevolution.pathogens.forEach { assertTrue(it.virulence in 0.0..1.0 && it.name.isNotEmpty()) }
        assertTrue(o.economy.solved && o.economy.rhoBound < 1.0)
        assertEquals(9, o.economy.sectors.size)
        o.economy.sectors.forEach { assertTrue("Leontief x ≥ d", it.output + 1e-9 >= it.demand) }
        assertTrue(o.milestones.size >= 10)
        assertTrue(o.milestones.any { it.alcancado } && o.milestones.any { !it.alcancado })
        assertTrue(o.cognition.episodes > 0 && o.cognition.tsetlinAccuracy in 0.0..1.0)
        assertTrue(o.biosphere.fidelity in 0..4)
        assertFalse(o.silentVigil)
    }

    @Test fun cognicaoSemChaveDuplicada() {
        val c = CognicaoState.parse(res("cognition.json"))
        assertTrue(c.episodes > 0 && c.thoughts > 0)
        assertTrue(c.recentThoughts.isNotEmpty())
        c.recentThoughts.forEach { assertTrue(it.text.isNotEmpty() && it.name.isNotEmpty()) }
        assertTrue(c.memory.isNotEmpty())
        c.memory.forEach { assertTrue(it.importance in 0.0..1.0 && it.retention in 0.0..1.0) }
        assertTrue(c.dialects.isNotEmpty() && c.dialects.all { it.agua.isNotEmpty() })
        assertTrue(c.tsetlinRules.isNotEmpty())
    }

    @Test fun microscopioSangue() {
        val m = MicroscopioState.parse(res("microscope.json"))
        assertEquals("Sangue", m.type)
        assertTrue(m.magnification > 0 && m.fieldUm > 0 && m.resolutionUm > 0)
        assertTrue(m.org.isNotEmpty())
        val half = m.fieldUm / 2 + 1e-6
        m.org.forEach {
            assertTrue("organismo no campo", kotlin.math.abs(it.x) <= half && kotlin.math.abs(it.y) <= half)
            assertTrue("tipo conhecido", m.kindById.containsKey(it.kind))
        }
        assertEquals(m.kinds.sumOf { it.count }, m.org.size)
        assertTrue(m.kinds.any { it.label == "Hemácia" })
    }

    @Test fun observadorLivreEVigilia() {
        val a = ObservadorState.parse(res("observer.json"))
        assertFalse(a.readOnly)
        assertEquals(4, a.visible.size)
        assertTrue(a.visible[0] <= a.visible[2] && a.visible[1] <= a.visible[3])
        val v = ObservadorState.parse(res("observer_vigil.json"))
        assertTrue("Vigília é somente leitura", v.readOnly)
        assertEquals("Vigília Silenciosa", v.mode)
        assertTrue(v.salience.isNotEmpty())
        assertTrue(v.salience.zipWithNext().all { (p, q) -> p.score >= q.score })
    }

    @Test fun poseFabrikPreservaComprimentos() {
        val p = PoseState.parse(res("pose.json"))
        assertEquals(5, p.chains.size)
        p.chains.values.forEach { assertTrue(it.size >= 3) }
    }

    @Test fun graficosETermico() {
        val g = GraficosState.parse(res("graphics.json"))
        assertEquals("8GB", g.tier)
        assertTrue(g.renderScale in 0.3..1.0 && g.targetFps in 20..144)
        assertTrue(g.particles > 0 && g.shadowMap >= 256)
        val t = TermicoState.parse(res("thermal.json"))
        assertTrue(t.maxTicksPerFrame >= 1 && t.fidelity in 0..4)
        assertTrue(t.allowedPowerW > 0.0)
    }

    @Test fun parcialNuncaLanca() {
        val o = OmegaState.parse("{}")
        assertEquals(0, o.economy.sectors.size)
        val m = MicroscopioState.parse("{\"org\":[[1,\"x\"],[2,1,1,0.5,1],[3,1e999,0,0]]}")
        assertEquals(1, m.org.size)
        assertTrue(m.org[0].infected)
        assertEquals(1, TermicoState.parse("{\"maxTicksPerFrame\":0}").maxTicksPerFrame)
    }
}
