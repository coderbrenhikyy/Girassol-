// Projeto Girassol v3.1.0 — WorldViewModel.kt
// Ponte fina entre a UI e o SimulationHub (dono do mundo nativo). A fala PT-BR é disparada aqui, porque o
// VoicePlayer depende do ciclo de vida da tela; mudos nunca falam e conversas em LIBRAS só aparecem em texto.
package com.girassol.world

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.girassol.core.HubState
import com.girassol.core.NativeWorld
import com.girassol.core.SimulationHub
import com.girassol.voice.AmbientAudio
import com.girassol.voice.VoicePlayer
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch

class WorldViewModel(app: Application) : AndroidViewModel(app) {
    val hub: StateFlow<HubState> = SimulationHub.state
    private val _voiceOn = MutableStateFlow(true)
    val voiceOn: StateFlow<Boolean> = _voiceOn.asStateFlow()
    private val _detail = MutableStateFlow<CidadaoDetalhe?>(null)
    val detail: StateFlow<CidadaoDetalhe?> = _detail.asStateFlow()

    private val voice = VoicePlayer(app)
    private val ambient = AmbientAudio()
    private val _ambientOn = MutableStateFlow(false)
    val ambientOn: StateFlow<Boolean> = _ambientOn.asStateFlow()
    @Volatile private var lastSpokenTick = -1L

    init {
        SimulationHub.ensureStarted(app)
        SimulationHub.onNewLine = { w, st -> if (_voiceOn.value) speakLatest(w, st) }
    }

    private fun speakLatest(w: NativeWorld, st: WorldState) {
        if (st.tick == lastSpokenTick) return
        val line = st.conversas.lastOrNull() ?: return
        if (line.libras) return
        val speaker = st.cidadaoPorId[line.falante] ?: return
        lastSpokenTick = st.tick
        voice.speak(w, speaker, line.texto)
    }

    fun togglePause() = SimulationHub.setRunning(!hub.value.running)
    fun toggleAmbient() { _ambientOn.value = !_ambientOn.value; ambient.setOn(_ambientOn.value) }
    fun loadTlv() = SimulationHub.loadTlv()
    fun continentalGoto(region: Int) = SimulationHub.continentalGoto(region)
    fun toggleVoice() { _voiceOn.value = !_voiceOn.value }
    fun setTimeScale(v: Double) = SimulationHub.setTimeScale(v)
    fun forceEvent(type: Int) = SimulationHub.forceEvent(type, defaultIntensity(type))
    fun openCitizen(id: Int) { viewModelScope.launch { _detail.value = SimulationHub.detail(id) } }
    fun closeCitizen() { _detail.value = null }
    fun onTrimMemory(level: Int) = SimulationHub.trim(level)
    fun onBackground() { SimulationHub.flush(); if (_ambientOn.value) { _ambientOn.value = false; ambient.setOn(false) } }
    // Lote 3 — aba Mundo (observação, ciência e manipulação; nunca GiraOS)
    fun setMundoPanel(p: Int) = SimulationHub.setMundoPanel(p)
    fun toggleVigil() = SimulationHub.setSilentVigil(!hub.value.vigil)
    fun cameraFree(x: Double, y: Double) = SimulationHub.setCamera(0, x, y, 0)
    fun cameraFollow(id: Int) = SimulationHub.setCamera(1, 0.0, 0.0, id)
    fun setCognitionCitizen(id: Int) = SimulationHub.setCognitionCitizen(id)
    fun sampleMicroscope(type: Int, magnification: Double) = SimulationHub.sampleMicroscope(type, magnification)
    fun toggleMicroscope() = SimulationHub.toggleMicroscopeRunning()
    fun saveTlv() = SimulationHub.saveTlv()
    fun setGraphics3d(on: Boolean) = SimulationHub.setGraphics3d(on)
    fun dismissCrashReport() = SimulationHub.clearCrashReport()
    fun restart() = SimulationHub.restart(getApplication())

    override fun onCleared() {
        SimulationHub.onNewLine = null
        voice.close()
        ambient.close()
    }

    companion object {
        /** Intensidades padrão em unidades físicas (ver clampIntensity em weather.cpp). */
        fun defaultIntensity(type: Int): Double = when (type) {
            0 -> 2500.0; 1 -> 4.0; 2 -> 70.0; 3 -> 35.0; 4 -> 90.0; 5 -> 58.0; 6 -> 26.0; 7 -> 7.0
            8 -> 6.5; 9 -> 4.0; 10 -> 4.0; 11 -> 16.0; 12 -> 270.5; 13 -> 1.0; 14 -> 25.0; 15 -> 6.0
            16 -> 8.0; 17 -> 250.0; 18 -> 0.8; 19 -> 0.8; 20 -> 18.0; 21 -> 3.0; 22 -> 30.0; 23 -> 22.0
            24 -> 7.0; 25 -> 1.0; 26 -> 2.0; else -> 1.0
        }
    }
}
