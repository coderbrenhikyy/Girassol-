// Projeto Girassol v3.1.0 — OmegaState.kt (Lote 3)
// Modelos imutáveis dos JSONs do GiraV10OmegaEngine (omega_engine.cpp, cognition.cpp, omega_senses.cpp,
// graphics.cpp, mbv1.cpp). Tudo aqui é consumido EXCLUSIVAMENTE pela aba Mundo; o GiraOS (Lote 4) não
// observa nem manipula a simulação. Parsers tolerantes: campo ausente → padrão; JSON inválido → exceção
// (o SimulationHub captura com runCatching e mantém o último estado válido).
package com.girassol.world

import org.json.JSONArray
import org.json.JSONObject

private fun JSONObject.d(k: String, def: Double = 0.0): Double = optDouble(k, def).let { if (it.isFinite()) it else def }
private fun JSONObject.i(k: String, def: Int = 0): Int = optInt(k, def)
private fun JSONObject.l(k: String, def: Long = 0L): Long = optLong(k, def)
private fun JSONObject.s(k: String, def: String = ""): String = optString(k, def)
private fun JSONObject.b(k: String, def: Boolean = false): Boolean = optBoolean(k, def)
private fun JSONObject.o(k: String): JSONObject = optJSONObject(k) ?: JSONObject()
private inline fun <T> JSONArray?.objs(f: (JSONObject) -> T): List<T> {
    if (this == null) return emptyList()
    val out = ArrayList<T>(length())
    for (n in 0 until length()) optJSONObject(n)?.let { out += f(it) }
    return out
}
private fun JSONArray?.strings(): List<String> =
    if (this == null) emptyList() else (0 until length()).map { optString(it, "") }

// ---------------------------------------------------------------- omegaJson
data class Strata(
    val storageM: Double, val maxDischargeM3s: Double, val basins: Int, val meanWaterTableM: Double,
    val precipM: Double, val etM: Double, val exportM: Double, val massResidualM: Double,
    val sedimentDetachedKg: Double, val sedimentDepositedKg: Double, val sedimentExportKg: Double,
)
data class Fogo(val burningCells: Int, val maxRosMMin: Double, val maxByramKwM: Double, val meanFlameM: Double,
                val burnedHaToday: Double, val roofIgnitions: Int)
data class Demografia(val lambda: Double, val alpha: Double, val beta: Double, val mrdtYears: Double,
                      val e0: Double, val e20: Double, val observations: Int, val deaths: Int) {
    /** μ(x) = λ + α·e^{βx} (Gompertz–Makeham), útil para o gráfico da curva de risco. */
    fun hazard(ageYears: Double): Double = lambda + alpha * kotlin.math.exp(beta * ageYears)
}
data class PatogenoCoevo(val name: String, val virulence: Double, val optimal: Double, val hostResistance: Double)
data class Coevolucao(val days: Int, val pathogens: List<PatogenoCoevo>, val preyVigilance: Double, val hunterSkill: Double,
                      val flowerDepth: Double, val pollinatorTongue: Double)
data class Setor(val name: String, val demand: Double, val output: Double, val embodied: Double)
data class Economia(val solved: Boolean, val rhoBound: Double, val metabolicMJDay: Double, val deliveryEfficiency: Double,
                    val entropyJPerKDay: Double, val cumulativeOutputMJ: Double, val sectors: List<Setor>)
data class Marco(val id: Int, val name: String, val tick: Long) { val alcancado get() = tick >= 0 }
data class CasoJustica(val id: Int, val offender: Int, val victim: Int, val stage: String, val reparationKcal: Double, val recidivism: Boolean)
data class Justica(val open: Int, val closed: Int, val recidivism: Int, val recent: List<CasoJustica>)
data class CognicaoResumo(val episodes: Int, val dreams: Int, val thoughts: Int, val llmThoughts: Int, val grammarRejects: Int,
                          val falseBeliefs: Int, val dialectDistance: Double, val tsetlinAccuracy: Double,
                          val trialsAccepted: Int, val trialsRejected: Int)
data class Biosfera(val fidelity: Int, val thermalC: Double, val loraEvaluations: Int, val loraPromoted: Int)

data class OmegaState(
    val engine: String, val tick: Long, val strata: Strata, val fire: Fogo, val demography: Demografia,
    val coevolution: Coevolucao, val economy: Economia, val milestones: List<Marco>, val justice: Justica,
    val cognition: CognicaoResumo, val biosphere: Biosfera, val silentVigil: Boolean,
) {
    companion object {
        fun parse(json: String): OmegaState {
            val r = JSONObject(json)
            val st = r.o("strata"); val fi = r.o("fire"); val de = r.o("demography"); val co = r.o("coevolution")
            val ec = r.o("economy"); val ju = r.o("justice"); val cg = r.o("cognition"); val bi = r.o("biosphere")
            return OmegaState(
                engine = r.s("engine", "GiraV10OmegaEngine"), tick = r.l("tick"),
                strata = Strata(st.d("storageM"), st.d("maxDischargeM3s"), st.i("basins"), st.d("meanWaterTableM"),
                    st.d("precipM"), st.d("etM"), st.d("exportM"), st.d("massResidualM"),
                    st.d("sedimentDetachedKg"), st.d("sedimentDepositedKg"), st.d("sedimentExportKg")),
                fire = Fogo(fi.i("burningCells"), fi.d("maxRosMMin"), fi.d("maxByramKwM"), fi.d("meanFlameM"),
                    fi.d("burnedHaToday"), fi.i("roofIgnitions")),
                demography = Demografia(de.d("lambda"), de.d("alpha"), de.d("beta"), de.d("mrdtYears"), de.d("e0"),
                    de.d("e20"), de.i("observations"), de.i("deaths")),
                coevolution = Coevolucao(co.i("days"),
                    co.optJSONArray("pathogens").objs { PatogenoCoevo(it.s("name"), it.d("virulence"), it.d("optimal"), it.d("hostResistance")) },
                    co.d("preyVigilance"), co.d("hunterSkill"), co.d("flowerDepth"), co.d("pollinatorTongue")),
                economy = Economia(ec.b("solved"), ec.d("rhoBound"), ec.d("metabolicMJDay"), ec.d("deliveryEfficiency"),
                    ec.d("entropyJPerKDay"), ec.d("cumulativeOutputMJ"),
                    ec.optJSONArray("sectors").objs { Setor(it.s("name"), it.d("demand"), it.d("output"), it.d("embodied")) }),
                milestones = r.optJSONArray("milestones").objs { Marco(it.i("id"), it.s("name"), it.l("tick", -1L)) },
                justice = Justica(ju.i("open"), ju.i("closed"), ju.i("recidivism"), ju.optJSONArray("recent").objs {
                    CasoJustica(it.i("id"), it.i("offender"), it.i("victim"), it.s("stage"), it.d("reparationKcal"), it.b("recidivism"))
                }),
                cognition = CognicaoResumo(cg.i("episodes"), cg.i("dreams"), cg.i("thoughts"), cg.i("llmThoughts"), cg.i("grammarRejects"),
                    cg.i("falseBeliefs"), cg.d("dialectDistance"), cg.d("tsetlinAccuracy"), cg.i("trialsAccepted"), cg.i("trialsRejected")),
                biosphere = Biosfera(bi.i("fidelity", 4), bi.d("thermalC", 30.0), bi.i("loraEvaluations"), bi.i("loraPromoted")),
                silentVigil = r.b("silentVigil"),
            )
        }
    }
}

// ---------------------------------------------------------------- cognitionJson
data class Pensamento(val tick: Long, val citizen: Int, val name: String, val intention: String, val text: String,
                      val llm: Boolean, val group: Int, val memories: Int)
data class Memoria(val tick: Long, val kind: String, val importance: Double, val retention: Double, val text: String)
data class Dialeto(val group: Int, val agua: String, val noite: String, val mestre: String, val olhar: String)
data class Ensaio(val pathogen: String, val remedy: Int, val nT: Int, val nC: Int, val sealed: Int,
                  val lb: Double, val ub: Double, val verdict: String, val naive: Double)

data class CognicaoState(
    val episodes: Int, val dreams: Int, val forgotten: Int, val thoughts: Int, val llmThoughts: Int,
    val grammarRejects: Int, val falseBeliefs: Int, val tomBeliefs: Int, val dialectDistance: Double,
    val tsetlinAccuracy: Double, val tsetlinRules: List<String>, val dialects: List<Dialeto>,
    val trials: List<Ensaio>, val recentThoughts: List<Pensamento>, val memory: List<Memoria>,
) {
    companion object {
        fun parse(json: String): CognicaoState {
            val r = JSONObject(json)
            return CognicaoState(
                r.i("episodes"), r.i("dreams"), r.i("forgotten"), r.i("thoughts"), r.i("llmThoughts"),
                r.i("grammarRejects"), r.i("falseBeliefs"), r.i("tomBeliefs"), r.d("dialectDistance"),
                r.d("tsetlinAccuracy"), r.optJSONArray("tsetlinRules").strings(),
                r.optJSONArray("dialects").objs { Dialeto(it.i("group"), it.s("agua"), it.s("noite"), it.s("mestre"), it.s("olhar")) },
                r.optJSONArray("trials").objs { Ensaio(it.s("pathogen"), it.i("remedy"), it.i("nT"), it.i("nC"), it.i("sealed"),
                    it.d("lb"), it.d("ub"), it.s("verdict", "indeciso"), it.d("naive")) },
                r.optJSONArray("recentThoughts").objs { Pensamento(it.l("tick"), it.i("citizen"), it.s("name"), it.s("intention"),
                    it.s("text"), it.b("llm"), it.i("group"), it.i("memories")) },
                r.optJSONArray("memory").objs { Memoria(it.l("tick"), it.s("kind"), it.d("importance"), it.d("retention"), it.s("text")) },
            )
        }
    }
}

// ---------------------------------------------------------------- microscope / microscopeStep
data class TipoOrganismo(val id: Int, val label: String, val shape: String, val lengthUm: Double, val widthUm: Double,
                         val gram: String, val pathogen: Int, val count: Int, val belowResolution: Int, val note: String)
/** Organismo no campo: posição em µm relativa ao centro do campo, ângulo em rad. */
data class Organismo(val kind: Int, val x: Float, val y: Float, val angle: Float, val infected: Boolean)

data class MicroscopioState(
    val type: String, val medium: String, val x: Int, val y: Int, val citizen: Int, val magnification: Double,
    val fieldUm: Double, val resolutionUm: Double, val electron: Boolean, val timeS: Double, val infectedRbc: Int,
    val kinds: List<TipoOrganismo>, val org: List<Organismo>,
) {
    val kindById: Map<Int, TipoOrganismo> by lazy { kinds.associateBy { it.id } }

    companion object {
        fun parse(json: String): MicroscopioState {
            val r = JSONObject(json)
            val arr = r.optJSONArray("org")
            val orgs = ArrayList<Organismo>(arr?.length() ?: 0)
            if (arr != null) for (n in 0 until arr.length()) {
                val a = arr.optJSONArray(n) ?: continue
                if (a.length() < 4) continue
                val ox = a.optDouble(1, 0.0); val oy = a.optDouble(2, 0.0); val ang = a.optDouble(3, 0.0)
                if (!ox.isFinite() || !oy.isFinite() || !ang.isFinite()) continue
                orgs += Organismo(a.optInt(0, 0), ox.toFloat(), oy.toFloat(), ang.toFloat(), a.optInt(4, 0) != 0)
            }
            return MicroscopioState(
                r.s("type"), r.s("medium"), r.i("x"), r.i("y"), r.i("citizen"), r.d("magnification", 400.0),
                r.d("fieldUm", 500.0), r.d("resolutionUm", 0.5), r.b("electron"), r.d("timeS"), r.i("infectedRbc"),
                r.optJSONArray("kinds").objs { TipoOrganismo(it.i("id"), it.s("label"), it.s("shape"), it.d("lengthUm"), it.d("widthUm"),
                    it.s("gram", "."), it.i("pathogen", -1), it.i("count"), it.i("belowResolution"), it.s("note")) },
                orgs,
            )
        }
    }
}

// ---------------------------------------------------------------- observerJson
data class Saliencia(val label: String, val x: Double, val y: Double, val score: Double)
data class Liminar(val kind: String, val note: String, val x: Double, val y: Double, val intensity: Double)
data class ObservadorState(
    val mode: String, val readOnly: Boolean, val x: Double, val y: Double, val h: Double,
    val targetX: Double, val targetY: Double, val focus: String, val dwellS: Double, val viewDistance: Double,
    val visible: List<Double>, val salience: List<Saliencia>, val liminal: List<Liminar>,
) {
    companion object {
        fun parse(json: String): ObservadorState {
            val r = JSONObject(json)
            val v = r.optJSONArray("visible")
            return ObservadorState(
                r.s("mode", "Livre"), r.b("readOnly"), r.d("x"), r.d("y"), r.d("h", 20.0), r.d("targetX"), r.d("targetY"),
                r.s("focus"), r.d("dwellS"), r.d("viewDistance", 20.0),
                if (v == null) emptyList() else (0 until v.length()).map { v.optDouble(it, 0.0) },
                r.optJSONArray("salience").objs { Saliencia(it.s("label"), it.d("x"), it.d("y"), it.d("score")) },
                r.optJSONArray("liminal").objs { Liminar(it.s("kind"), it.s("note"), it.d("x"), it.d("y"), it.d("intensity")) },
            )
        }
    }
}

// ---------------------------------------------------------------- poseJson (FABRIK)
data class PoseState(val citizen: Int, val action: String, val scale: Double, val chains: Map<String, List<Triple<Float, Float, Float>>>) {
    companion object {
        fun parse(json: String): PoseState {
            val r = JSONObject(json)
            val c = r.o("chains")
            val chains = LinkedHashMap<String, List<Triple<Float, Float, Float>>>()
            for (k in c.keys()) {
                val a = c.optJSONArray(k) ?: continue
                chains[k] = (0 until a.length()).mapNotNull { n ->
                    val p = a.optJSONArray(n) ?: return@mapNotNull null
                    Triple(p.optDouble(0, 0.0).toFloat(), p.optDouble(1, 0.0).toFloat(), p.optDouble(2, 0.0).toFloat())
                }
            }
            return PoseState(r.i("citizen"), r.s("action"), r.d("scale", 1.0), chains)
        }
    }
}

// ---------------------------------------------------------------- graphicsPlan / thermalSample
data class GraficosState(
    val tier: String, val ramGb: Double, val soc: String, val vendor: String, val gpu: String, val perfClass: Int,
    val vulkan: Boolean, val renderScale: Double, val upscaler: String, val frameGen: Boolean, val targetFps: Int,
    val viewDistance: Double, val particles: Int, val vegetation: Double, val shadowMap: Int, val msaa: Int,
    val maxLights: Int, val textureMB: Int, val bloom: Double, val halation: Double, val grain: Double,
    val thermalStatus: Int, val filament: Boolean,
) {
    companion object {
        fun parse(json: String): GraficosState {
            val r = JSONObject(json)
            return GraficosState(r.s("tier"), r.d("ramGb"), r.s("soc"), r.s("vendor"), r.s("gpu"), r.i("perfClass"),
                r.b("vulkan"), r.d("renderScale", 1.0), r.s("upscaler"), r.b("frameGen"), r.i("targetFps", 30),
                r.d("viewDistance", 16.0), r.i("particles"), r.d("vegetation"), r.i("shadowMap"), r.i("msaa"),
                r.i("maxLights"), r.i("textureMB"), r.d("bloom"), r.d("halation"), r.d("grain"),
                r.i("thermalStatus"), r.b("filament"))
        }
    }
}

data class TermicoState(
    val fidelity: Int, val maxTicksPerFrame: Int, val cognitionEveryTicks: Int, val llmAllowed: Boolean,
    val llmTokensPerSecond: Double, val microscopeMaxOrganisms: Int, val audioSampleRate: Int,
    val allowedPowerW: Double, val headroomC: Double,
    /** "hal" quando a folga veio de PowerManager.getThermalHeadroom; "rc" no fallback pela bateria. */
    val thermalSource: String = "rc",
    val halHeadroom: Double = Double.NaN,
    val vendor: String = "Generico",
) {
    companion object {
        fun parse(json: String): TermicoState {
            val r = JSONObject(json)
            val hal = if (r.has("halHeadroom") && !r.isNull("halHeadroom")) r.optDouble("halHeadroom", Double.NaN) else Double.NaN
            return TermicoState(r.i("fidelity", 4), r.i("maxTicksPerFrame", 48).coerceAtLeast(1), r.i("cognitionEveryTicks", 1),
                r.b("llmAllowed"), r.d("llmTokensPerSecond"), r.i("microscopeMaxOrganisms", 400), r.i("audioSampleRate", 22050),
                r.d("allowedPowerW"), r.d("headroomC"), r.optString("thermalSource", "rc"), hal, r.optString("vendor", "Generico"))
        }
    }
}
