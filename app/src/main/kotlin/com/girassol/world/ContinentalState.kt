// Projeto Girassol — ContinentalState.kt: estado do mundo continental (tamanho do Japão) vindo de Engine::continentalJson.
package com.girassol.world

import org.json.JSONArray
import org.json.JSONObject

data class EventoSevero(
    val id: Int, val tipo: String, val kmh: Double, val rating: Int, val idadeH: Double, val tornadica: Boolean,
    val landfall: Boolean, val sprayM: Double, val raioKm: Double, val olhoKm: Double, val pressaoHpa: Double,
    val mareM: Double, val ondasM: Double, val cape: Double, val srh: Double,
) {
    /** Escala do evento para a interface: EF para tornados e trombas, categoria para furacões. */
    val escala: String get() = if (tipo.startsWith("Furac")) (if (rating >= 1) "Cat. $rating" else "tempestade tropical") else (if (rating >= 0) "EF$rating" else "fraca")
}

data class ContinentalState(
    val xKm: Double, val yKm: Double, val altM: Double, val soloM: Double, val bioma: String, val areaKm2: Double,
    val t2: Double, val cape: Double, val srh: Double, val chuva: Double, val nuvens: Double, val perfil: String,
    val nos: Int, val pendentes: Int, val triangulos: Long, val arvores: Int, val folhas: Long, val grama: Long, val detritos: Int,
    val rochas: Int, val raiosPorMin: Double,
    val dia: Int, val ativos: List<EventoSevero>, val historico: List<EventoSevero>,
    val tornados: Int, val trombas: Int, val furacoes: Int, val landfalls: Int,
) {
    companion object {
        private fun ev(o: JSONObject) = EventoSevero(
            o.optInt("id"), o.optString("tipo"), o.optDouble("kmh", 0.0), o.optInt("rating"), o.optDouble("idadeH", 0.0),
            o.optBoolean("tornadica"), o.optBoolean("landfall"), o.optDouble("spray", 0.0), o.optDouble("raio", 0.0) / 1000.0,
            o.optDouble("olho", 0.0) / 1000.0, o.optDouble("pressao", 1010.0), o.optDouble("mare", 0.0), o.optDouble("ondas", 0.0),
            o.optDouble("cape", 0.0), o.optDouble("srh", 0.0),
        )
        private fun list(a: JSONArray?): List<EventoSevero> = if (a == null) emptyList() else (0 until a.length()).mapNotNull { a.optJSONObject(it)?.let(::ev) }

        fun parse(json: String): ContinentalState {
            val o = JSONObject(json)
            val r = o.optJSONObject("render") ?: JSONObject()
            val c = o.optJSONObject("clima") ?: JSONObject()
            val n = c.optJSONObject("contagem") ?: JSONObject()
            return ContinentalState(
                o.optDouble("x", 0.0) / 1000.0, o.optDouble("y", 0.0) / 1000.0, o.optDouble("alt", 0.0), o.optDouble("solo", 0.0),
                o.optString("bioma"), o.optDouble("areaKm2", 0.0), o.optDouble("t2", 0.0), o.optDouble("cape", 0.0), o.optDouble("srh", 0.0),
                o.optDouble("chuva", 0.0), o.optDouble("nuvens", 0.0), o.optString("perfil"),
                r.optInt("nos"), r.optInt("pendentes"), r.optLong("triangulos"), r.optInt("arvores"), r.optLong("folhas"), r.optLong("grama"), r.optInt("detritos"),
                r.optInt("rochas"), o.optDouble("raiosPorMin", 0.0),
                c.optInt("dia"), list(c.optJSONArray("ativos")), list(c.optJSONArray("historico")),
                n.optInt("tornados"), n.optInt("trombas"), n.optInt("furacoes"), n.optInt("landfalls"),
            )
        }
    }
}

/** Regiões de navegação (mesma numeração de Engine::continentalGoto). */
object RegiaoContinental {
    val nomes = listOf("Cordilheira", "Planície central", "Baía rasa", "Mar tropical", "Vulcão", "Lago cristalino", "Evento ativo")
}
