// Projeto Girassol v3.1.0 — WorldState.kt
// Modelo imutável do snapshot JSON produzido por World::snapshotJson (C++). Parser tolerante:
// campos ausentes recebem padrão, nunca lança para JSON parcial — apenas para JSON inválido.
// Lote 2: bem-estar, ferida, sintomas, caça em etapas, obra por etapas, vínculo afetivo, alerta acessível,
// materiais/arma, lista de estruturas, resistência antimicrobiana, percepção, relações e itens do dia.
package com.girassol.world

import org.json.JSONArray
import org.json.JSONObject

data class Clima(
    val tMediaC: Double, val umidadeRel: Double, val ventoMedio: Double,
    val tLocalC: Double, val umidadeLocal: Double, val pontoOrvalhoC: Double, val pressaoHpa: Double,
    val precipLocalMmH: Double, val ventoLocal: Double, val phChuva: Double, val tempo: String,
    val enso: Double, val co2ppm: Double, val s0: Double,
)

data class Evento(val id: Long, val tipo: String, val escala: String, val x: Double, val y: Double, val raio: Double, val idadeH: Int)
data class Fauna(val grupo: String, val exemplos: String, val densidade: Double, val zoonose: Double)
data class Voz(val f0: Double, val formantes: Double, val ritmo: Double, val soprosidade: Double = 0.1)
data class Sintomas(val gravidade: Double = 0.0, val febre: Double = 0.0, val diarreia: Double = 0.0, val tosse: Double = 0.0,
                    val mobilidade: Double = 1.0, val resumo: String = "sem sintomas")
data class Cidadao(
    val id: Int, val nome: String, val sexo: String, val idade: Double, val x: Int, val y: Int, val acao: String,
    val fome: Double, val sede: Double, val curiosidade: Double, val saude: Double, val imunidade: Double,
    val mudo: Boolean, val surdo: Boolean, val arma: String, val remedios: Int, val parceiro: Long, val casa: Int,
    val gravida: Boolean, val conhecimentos: Long, val doencas: List<String>, val voz: Voz,
    // Lote 2
    val humor: Double = 0.6, val luto: Double = 0.0, val ferida: Double = 0.0, val infeccaoFerida: Double = 0.0,
    val sintomas: Sintomas = Sintomas(), val caca: String = "nenhuma", val estagioCasa: String = "sem casa",
    val statusAfetivo: String = "conhecido", val orientacao: Int = 0, val alerta: String = "nenhum",
    val couro: Double = 0.0, val osso: Double = 0.0, val facaOsso: Boolean = false,
    val qualidadeArma: Double = 0.0, val durabilidadeArma: Double = 0.0,
    val madeira: Double = 0.0, val fibra: Double = 0.0, val pedra: Double = 0.0, val ervasKg: Double = 0.0,
    val estoqueRemedios: List<Int> = emptyList(),
)
data class Doenca(val nome: String, val s: Int, val e: Int, val i: Int, val r: Int)
data class Conversa(val falante: Int, val ouvinte: Int, val texto: String, val libras: Boolean, val tema: String, val llm: Boolean)
data class Estruturas(val ocas: Int, val casas: Int, val emConstrucao: Int, val destruidas: Int)
data class Estrutura(val id: Int, val tipo: String, val x: Int, val y: Int, val etapa: String, val progresso: Double,
                     val integridade: Double, val tInternaC: Double, val r: Double, val idadeDias: Double, val ocupantes: Int)
data class Mata(val biomassaMedia: Double, val serrapilheira: Double, val ervas: Double, val frutos: Double, val focosIncendio: Int)
data class Caca(val tentativas: Int, val sucessos: Int, val kcal: Double, val etapasHoje: Int = 0)
data class Percepcao(val audicao: Int = 0, val visao: Int = 0, val tato: Int = 0, val voz: Int = 0, val libras: Int = 0, val perdidos: Int = 0) {
    val total get() = audicao + visao + tato + voz + libras
}
data class ItemFabricado(val cidadao: Int, val item: String, val arma: Boolean, val qualidade: Double)

data class WorldState(
    val versao: String, val tick: Long, val dia: Long, val hora: Int, val diaDoAno: Double, val grade: Int,
    val clima: Clima, val eventos: List<Evento>, val contagemEventos: Map<String, Int>, val mata: Mata,
    val fauna: List<Fauna>, val estruturas: Estruturas, val populacao: Int, val nascimentosHoje: Int,
    val mortesHoje: Int, val refundacoes: Int, val cidadaos: List<Cidadao>, val doencas: List<Doenca>,
    val conversas: List<Conversa>, val caca: Caca, val log: List<String>,
    // Lote 2
    val estruturasLista: List<Estrutura> = emptyList(),
    val resistencia: List<Double> = emptyList(),
    val percepcao: Percepcao = Percepcao(),
    val relacoes: Map<String, Int> = emptyMap(),
    val itensHoje: List<ItemFabricado> = emptyList(),
) {
    val cidadaoPorId: Map<Int, Cidadao> by lazy { cidadaos.associateBy { it.id } }

    companion object {
        fun parse(json: String): WorldState {
            val o = JSONObject(json)
            val c = o.optJSONObject("clima") ?: JSONObject()
            val m = o.optJSONObject("mata") ?: JSONObject()
            val es = o.optJSONObject("estruturas") ?: JSONObject()
            val cc = o.optJSONObject("caca") ?: JSONObject()
            val counts = o.optJSONObject("contagemEventos") ?: JSONObject()
            val pc = o.optJSONObject("percepcao") ?: JSONObject()
            val rel = o.optJSONObject("relacoes") ?: JSONObject()
            return WorldState(
                versao = o.optString("versao", "?"), tick = o.optLong("tick"), dia = o.optLong("dia"), hora = o.optInt("hora"),
                diaDoAno = o.optDouble("diaDoAno", 0.0), grade = o.optInt("grade"),
                clima = Clima(
                    c.optDouble("tMediaC", 0.0), c.optDouble("umidadeRel", 0.0), c.optDouble("ventoMedio", 0.0),
                    c.optDouble("tLocalC", 0.0), c.optDouble("umidadeLocal", 0.0), c.optDouble("pontoOrvalhoC", 0.0),
                    c.optDouble("pressaoHpa", 1013.0), c.optDouble("precipLocalMmH", 0.0), c.optDouble("ventoLocal", 0.0),
                    c.optDouble("phChuva", 5.6), c.optString("tempo", ""), c.optDouble("enso", 0.0),
                    c.optDouble("co2ppm", 0.0), c.optDouble("S0", 0.0),
                ),
                eventos = o.optJSONArray("eventos").objects { e ->
                    Evento(e.optLong("id"), e.optString("tipo"), e.optString("escala"), e.optDouble("x", 0.0), e.optDouble("y", 0.0), e.optDouble("raio", 0.0), e.optInt("idadeH"))
                },
                contagemEventos = counts.keys().asSequence().associateWith { counts.optInt(it) },
                mata = Mata(m.optDouble("biomassaMedia", 0.0), m.optDouble("serrapilheira", 0.0), m.optDouble("ervas", 0.0), m.optDouble("frutos", 0.0), m.optInt("focosIncendio")),
                fauna = o.optJSONArray("fauna").objects { f -> Fauna(f.optString("grupo"), f.optString("exemplos"), f.optDouble("densidade", 0.0), f.optDouble("zoonose", 0.0)) },
                estruturas = Estruturas(es.optInt("ocas"), es.optInt("casas"), es.optInt("emConstrucao"), es.optInt("destruidas")),
                populacao = o.optInt("populacao"), nascimentosHoje = o.optInt("nascimentosHoje"), mortesHoje = o.optInt("mortesHoje"),
                refundacoes = o.optInt("refundacoes"),
                cidadaos = o.optJSONArray("cidadaos").objects(::parseCidadao),
                doencas = o.optJSONArray("doencas").objects { d -> Doenca(d.optString("nome"), d.optInt("S"), d.optInt("E"), d.optInt("I"), d.optInt("R")) },
                conversas = o.optJSONArray("conversas").objects { l ->
                    Conversa(l.optInt("falante"), l.optInt("ouvinte"), l.optString("texto"), l.optBoolean("libras"), l.optString("tema"), l.optBoolean("llm"))
                },
                caca = Caca(cc.optInt("tentativas"), cc.optInt("sucessos"), cc.optDouble("kcal", 0.0), cc.optInt("etapasHoje")),
                log = o.optJSONArray("log").strings(),
                estruturasLista = o.optJSONArray("estruturasLista").objects { s ->
                    Estrutura(s.optInt("id"), s.optString("tipo"), s.optInt("x"), s.optInt("y"), s.optString("etapa"), s.optDouble("progresso", 0.0),
                        s.optDouble("integridade", 1.0), s.optDouble("tInternaC", 0.0), s.optDouble("R", 0.0), s.optDouble("idadeDias", 0.0), s.optInt("ocupantes"))
                },
                resistencia = o.optJSONArray("resistencia").doubles(),
                percepcao = Percepcao(pc.optInt("audicao"), pc.optInt("visao"), pc.optInt("tato"), pc.optInt("voz"), pc.optInt("libras"), pc.optInt("perdidos")),
                relacoes = rel.keys().asSequence().associateWith { rel.optInt(it) },
                itensHoje = o.optJSONArray("itensHoje").objects { i -> ItemFabricado(i.optInt("cidadao"), i.optString("item"), i.optBoolean("arma"), i.optDouble("qualidade", 0.0)) },
            )
        }

        private fun parseCidadao(z: JSONObject): Cidadao {
            val v = z.optJSONObject("voz") ?: JSONObject()
            val s = z.optJSONObject("sintomas") ?: JSONObject()
            return Cidadao(
                z.optInt("id"), z.optString("nome"), z.optString("sexo"), z.optDouble("idade", 0.0), z.optInt("x"), z.optInt("y"),
                z.optString("acao"), z.optDouble("fome", 0.0), z.optDouble("sede", 0.0), z.optDouble("curiosidade", 0.0),
                z.optDouble("saude", 1.0), z.optDouble("imunidade", 0.5), z.optBoolean("mudo"), z.optBoolean("surdo"),
                z.optString("arma"), z.optInt("remedios"), z.optLong("parceiro", -1), z.optInt("casa", -1), z.optBoolean("gravida"),
                z.optLong("conhecimentos"), z.optJSONArray("doencas").strings(),
                Voz(v.optDouble("f0", 120.0), v.optDouble("formantes", 1.0), v.optDouble("ritmo", 1.0), v.optDouble("soprosidade", 0.1)),
                humor = z.optDouble("humor", 0.6), luto = z.optDouble("luto", 0.0), ferida = z.optDouble("ferida", 0.0),
                infeccaoFerida = z.optDouble("infeccaoFerida", 0.0),
                sintomas = Sintomas(s.optDouble("gravidade", 0.0), s.optDouble("febre", 0.0), s.optDouble("diarreia", 0.0), s.optDouble("tosse", 0.0),
                    s.optDouble("mobilidade", 1.0), s.optString("resumo", "sem sintomas")),
                caca = z.optString("caca", "nenhuma"), estagioCasa = z.optString("estagioCasa", "sem casa"),
                statusAfetivo = z.optString("statusAfetivo", "conhecido"), orientacao = z.optInt("orientacao"), alerta = z.optString("alerta", "nenhum"),
                couro = z.optDouble("couro", 0.0), osso = z.optDouble("osso", 0.0), facaOsso = z.optBoolean("facaOsso"),
                qualidadeArma = z.optDouble("qualidadeArma", 0.0), durabilidadeArma = z.optDouble("durabilidadeArma", 0.0),
                madeira = z.optDouble("madeira", 0.0), fibra = z.optDouble("fibra", 0.0), pedra = z.optDouble("pedra", 0.0),
                ervasKg = z.optDouble("ervasKg", 0.0), estoqueRemedios = z.optJSONArray("estoqueRemedios").ints(),
            )
        }

        private inline fun <T> JSONArray?.objects(f: (JSONObject) -> T): List<T> {
            if (this == null) return emptyList()
            val out = ArrayList<T>(length())
            for (i in 0 until length()) optJSONObject(i)?.let { out += f(it) }
            return out
        }

        private fun JSONArray?.strings(): List<String> {
            if (this == null) return emptyList()
            return (0 until length()).map { optString(it) }
        }

        private fun JSONArray?.doubles(): List<Double> {
            if (this == null) return emptyList()
            return (0 until length()).map { optDouble(it, 0.0) }
        }

        private fun JSONArray?.ints(): List<Int> {
            if (this == null) return emptyList()
            return (0 until length()).map { optInt(it) }
        }
    }
}

/** Ficha completa (World::citizenDetailJson). Mantida como JSON tolerante com acessores tipados. */
data class Vinculo(val id: Int, val nome: String, val afinidade: Double, val confianca: Double, val atracao: Double, val conflito: Double, val status: String)
data class InfeccaoAtiva(val patogeno: String, val estado: String, val carga: Double, val efetores: Double, val farmaco: Double, val horas: Double)
data class CidadaoDetalhe(
    val id: Int, val nome: String, val vivo: Boolean, val conhecimentos: List<String>, val vinculos: List<Vinculo>,
    val infeccoes: List<InfeccaoAtiva>, val falas: List<String>, val habilidades: Map<String, Double>,
    val homeostase: Map<String, Double>, val remedios: Map<String, Int>, val casa: String?,
) {
    companion object {
        fun parse(json: String): CidadaoDetalhe? {
            val o = JSONObject(json)
            if (!o.has("id")) return null
            fun num(obj: JSONObject?): Map<String, Double> = obj?.let { j -> j.keys().asSequence().associateWith { j.optDouble(it, 0.0) } } ?: emptyMap()
            val inv = o.optJSONObject("inventario") ?: JSONObject()
            val rem = inv.optJSONObject("remedios") ?: JSONObject()
            val casa = o.optJSONObject("casa")?.let { "${it.optString("tipo")} #${it.optInt("id")} · ${it.optString("etapa")} · ${"%.1f".format(java.util.Locale.ROOT, it.optDouble("tInternaC", 0.0))} °C" }
            val vs = o.optJSONArray("vinculos")
            val inf = o.optJSONArray("infeccoes")
            val fal = o.optJSONArray("falas")
            val con = o.optJSONArray("conhecimentos")
            return CidadaoDetalhe(
                id = o.optInt("id"), nome = o.optString("nome"), vivo = o.optBoolean("vivo", true),
                conhecimentos = if (con == null) emptyList() else (0 until con.length()).map { con.optString(it) },
                vinculos = if (vs == null) emptyList() else (0 until vs.length()).mapNotNull { vs.optJSONObject(it) }.map {
                    Vinculo(it.optInt("id"), it.optString("nome"), it.optDouble("afinidade", 0.0), it.optDouble("confianca", 0.0),
                        it.optDouble("atracao", 0.0), it.optDouble("conflito", 0.0), it.optString("status"))
                },
                infeccoes = if (inf == null) emptyList() else (0 until inf.length()).mapNotNull { inf.optJSONObject(it) }.map {
                    InfeccaoAtiva(it.optString("patogeno"), it.optString("estado"), it.optDouble("carga", 0.0), it.optDouble("efetores", 0.0),
                        it.optDouble("farmaco", 0.0), it.optDouble("horas", 0.0))
                },
                falas = if (fal == null) emptyList() else (0 until fal.length()).mapNotNull { fal.optJSONObject(it)?.optString("texto") },
                habilidades = num(o.optJSONObject("habilidades")), homeostase = num(o.optJSONObject("homeostase")),
                remedios = rem.keys().asSequence().associateWith { rem.optInt(it) }, casa = casa,
            )
        }
    }
}

/** Camadas do mapa (8 floats por célula, mesma ordem de World::mapLayers). */
class MapLayers(val side: Int, private val data: FloatArray) {
    init { require(side > 0 && data.size == side * side * STRIDE) { "camadas inconsistentes: ${data.size} para lado $side" } }
    private fun at(x: Int, y: Int, k: Int) = data[(y * side + x) * STRIDE + k]
    fun elevation(x: Int, y: Int) = at(x, y, 0)
    fun biomass(x: Int, y: Int) = at(x, y, 1)
    fun temperatureC(x: Int, y: Int) = at(x, y, 2)
    fun precipMmH(x: Int, y: Int) = at(x, y, 3)
    fun surfaceWaterMm(x: Int, y: Int) = at(x, y, 4)
    fun fire(x: Int, y: Int) = at(x, y, 5)
    /** 0 = nada, 1 = oca, 2 = casa. */
    fun structure(x: Int, y: Int) = at(x, y, 6).toInt()
    /** Índice de Terrain (0 oceano, 1 lago, 2 rio, 3 brejo, 4 planície, 5 colina, 6 montanha, 7 vulcão). */
    fun terrain(x: Int, y: Int) = at(x, y, 7).toInt()

    companion object { const val STRIDE = 8 }
}
