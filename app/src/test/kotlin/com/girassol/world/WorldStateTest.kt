// Projeto Girassol v3.1.0 — WorldStateTest.kt (JVM, sem dispositivo)
package com.girassol.world

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class WorldStateTest {
    private fun fixture(): String =
        requireNotNull(javaClass.classLoader?.getResourceAsStream("snapshot.json")) { "snapshot.json ausente" }
            .bufferedReader(Charsets.UTF_8).use { it.readText() }

    @Test fun parseSnapshotRealDoNucleo() {
        val s = WorldState.parse(fixture())
        assertEquals("3.1.0", s.versao)
        assertTrue(s.grade >= 16)
        assertTrue(s.clima.tMediaC in -60.0..60.0)
        assertTrue(s.clima.umidadeRel in 0.0..1.0)
        assertTrue(s.clima.pontoOrvalhoC <= s.clima.tLocalC + 1e-6)
        assertEquals(27, s.contagemEventos.size)
        assertEquals(25, s.fauna.size)   // 25 grupos taxonômicos (taxonTable, Lote 2: + insetos)
        assertEquals(9, s.doencas.size)
        assertTrue(s.cidadaos.isNotEmpty())
        s.cidadaos.forEach { z ->
            assertTrue(z.fome in -0.01..1.01 && z.sede in 0.0..1.0 && z.saude in 0.0..1.0)
            assertTrue(z.voz.f0 in 60.0..400.0)
        }
        assertTrue("acentos UTF-8 preservados", s.clima.tempo.isNotEmpty())
        // Lote 2
        assertEquals(9, s.resistencia.size)
        assertTrue(s.resistencia.all { it in 0.0..1.0 })
        assertTrue(s.relacoes.containsKey("namoro") && s.relacoes.containsKey("conhecido"))
        assertTrue(s.percepcao.perdidos >= 0)
        s.cidadaos.forEach { z ->
            assertTrue(z.humor in 0.0..1.0 && z.ferida in 0.0..1.0)
            assertTrue(z.sintomas.mobilidade in 0.0..1.0)
            assertEquals(6, z.estoqueRemedios.size)
            assertTrue(z.voz.soprosidade in 0.0..1.0)
        }
    }

    @Test fun lote2CamposEstruturasEItens() {
        val js = """{"estruturasLista":[{"id":4,"tipo":"oca","x":3,"y":5,"etapa":"cobertura","progresso":0.4,"integridade":0.9,"tInternaC":24.5,"R":0.61,"idadeDias":2.5,"ocupantes":2}],
            "caca":{"tentativas":3,"sucessos":1,"kcal":5400,"etapasHoje":17},
            "itensHoje":[{"cidadao":1,"item":"Lança","arma":true,"qualidade":0.7}],
            "cidadaos":[{"id":1,"nome":"Jaci","caca":"rastreamento","estagioCasa":"isolamento","statusAfetivo":"namoro","sintomas":{"gravidade":0.3,"febre":38.2,"resumo":"febre"},"estoqueRemedios":[1,0,0,2,0,3]}]}"""
        val s = WorldState.parse(js)
        val e = s.estruturasLista.single()
        assertEquals("cobertura", e.etapa); assertEquals(0.61, e.r, 1e-12); assertEquals(2, e.ocupantes)
        assertEquals(17, s.caca.etapasHoje)
        assertTrue(s.itensHoje.single().arma)
        val z = s.cidadaos.single()
        assertEquals("rastreamento", z.caca); assertEquals("namoro", z.statusAfetivo)
        assertEquals(38.2, z.sintomas.febre, 1e-12); assertEquals(1.0, z.sintomas.mobilidade, 0.0)
        assertEquals(listOf(1, 0, 0, 2, 0, 3), z.estoqueRemedios)
    }

    @Test fun fichaDoCidadao() {
        assertEquals(null, CidadaoDetalhe.parse("{}"))
        val d = CidadaoDetalhe.parse("""{"id":7,"nome":"Moacir","vivo":true,"conhecimentos":["fogo","oca"],
            "homeostase":{"fadiga":0.2},"habilidades":{"caca":0.6},"inventario":{"remedios":{"Curativo":2}},
            "casa":{"id":3,"tipo":"casa","etapa":"ocupação","tInternaC":22.0},
            "vinculos":[{"id":2,"nome":"Iara","afinidade":0.8,"confianca":0.7,"atracao":0.6,"conflito":0.1,"status":"namoro"}],
            "infeccoes":[{"patogeno":"Gripe","estado":"I","carga":0.4,"efetores":0.3,"farmaco":0.0,"horas":30}],
            "falas":[{"texto":"Vamos caçar?"}]}""")!!
        assertEquals("Moacir", d.nome)
        assertEquals(listOf("fogo", "oca"), d.conhecimentos)
        assertEquals("namoro", d.vinculos.single().status)
        assertEquals("Gripe", d.infeccoes.single().patogeno)
        assertEquals(2, d.remedios["Curativo"])
        assertTrue(d.casa!!.contains("ocupação"))
        assertEquals("Vamos caçar?", d.falas.single())
    }

    @Test fun parseTolerantAJsonParcial() {
        val s = WorldState.parse("""{"versao":"3.1.0","dia":2,"cidadaos":[{"id":1,"nome":"Iara","mudo":true}]}""")
        assertEquals(2L, s.dia)
        assertEquals("Iara", s.cidadaos.single().nome)
        assertTrue(s.cidadaos.single().mudo)
        assertFalse(s.cidadaos.single().surdo)
        assertTrue(s.eventos.isEmpty() && s.fauna.isEmpty())
        assertEquals(1013.0, s.clima.pressaoHpa, 1e-9)
    }

    @Test fun conversasComLibrasEVoz() {
        val js = """{"cidadaos":[{"id":3,"nome":"Caê","surdo":true,"voz":{"f0":110,"formantes":1.0,"ritmo":1.1}}],
            "conversas":[{"falante":3,"ouvinte":4,"texto":"Vamos à oca?","libras":true,"tema":"abrigo","llm":false}]}"""
        val s = WorldState.parse(js)
        val l = s.conversas.single()
        assertTrue(l.libras)
        assertEquals("Vamos à oca?", l.texto)
        assertEquals("Caê", s.cidadaoPorId[3]?.nome)
    }

    @Test fun camadasDoMapa() {
        val side = 4
        val data = FloatArray(side * side * MapLayers.STRIDE) { it.toFloat() }
        val l = MapLayers(side, data)
        assertEquals(data[(2 * side + 1) * 8 + 7].toInt(), l.terrain(1, 2))
        assertEquals(data[(3 * side + 3) * 8 + 1], l.biomass(3, 3), 0f)
        var threw = false
        try { MapLayers(side, FloatArray(5)) } catch (e: IllegalArgumentException) { threw = true }
        assertTrue(threw)
    }
}
