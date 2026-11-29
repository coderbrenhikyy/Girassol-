// Projeto Girassol v3.1.0 — VoicePlayer.kt
// Voz PT-BR offline. Caminho principal: síntese formântica nativa do núcleo C++ com perfil individual
// e prosódia por estado do cidadão, tocada via AudioTrack PCM16. Fallback: TextToSpeech com voz pt-BR
// instalada localmente. Cidadãos mudos nunca recebem PCM; mensagens a cidadãos surdos usam canal visual.
package com.girassol.voice

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.speech.tts.TextToSpeech
import com.girassol.core.NativeWorld
import com.girassol.world.Cidadao
import java.util.Locale
import java.util.concurrent.atomic.AtomicBoolean

class VoicePlayer(context: Context) : AutoCloseable {
    private val ready = AtomicBoolean(false)
    private var tts: TextToSpeech? = null

    init {
        tts = TextToSpeech(context.applicationContext) { status ->
            val t = tts
            if (status == TextToSpeech.SUCCESS && t != null) {
                val ptBr = Locale.Builder().setLanguage("pt").setRegion("BR").build()
                val r = t.setLanguage(ptBr)
                if (r != TextToSpeech.LANG_MISSING_DATA && r != TextToSpeech.LANG_NOT_SUPPORTED) {
                    // prefere vozes instaladas localmente (sem rede)
                    t.voices?.firstOrNull { it.locale.language == "pt" && it.locale.country == "BR" && !it.isNetworkConnectionRequired }?.let { t.voice = it }
                    ready.set(true)
                }
            }
        }
    }

    /** Fala a linha do cidadão. Retorna false se o cidadão é mudo ou não havia áudio. */
    fun speak(world: NativeWorld?, speaker: Cidadao, text: String): Boolean {
        if (speaker.mudo || text.isBlank()) return false
        val pcm = world?.voice(speaker.id, text, SAMPLE_RATE)
        if (pcm != null) {
            // Um buffer vazio é uma decisão explícita do núcleo (mudez, destinatário surdo
            // ou ausência de fala); não deve ser convertido em áudio pelo fallback do Android.
            if (pcm.isEmpty()) return false
            playPcm(pcm)
            return true
        }
        val t = tts
        if (ready.get() && t != null) {
            t.setPitch(pitchFor(speaker).toFloat())
            t.setSpeechRate(speaker.voz.ritmo.coerceIn(0.6, 1.6).toFloat())
            return t.speak(text, TextToSpeech.QUEUE_ADD, null, "girassol-${speaker.id}-${text.hashCode()}") == TextToSpeech.SUCCESS
        }
        return false
    }

    private fun playPcm(pcm: ShortArray) {
        val track = AudioTrack.Builder()
            .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build())
            .setAudioFormat(AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT).setSampleRate(SAMPLE_RATE).setChannelMask(AudioFormat.CHANNEL_OUT_MONO).build())
            .setTransferMode(AudioTrack.MODE_STATIC)
            .setBufferSizeInBytes(pcm.size * 2)
            .build()
        try {
            track.write(pcm, 0, pcm.size)
            track.setNotificationMarkerPosition(pcm.size)
            track.setPlaybackPositionUpdateListener(object : AudioTrack.OnPlaybackPositionUpdateListener {
                override fun onMarkerReached(t: AudioTrack) { t.release() }
                override fun onPeriodicNotification(t: AudioTrack) {}
            })
            track.play()
        } catch (e: IllegalStateException) {
            track.release()
        }
    }

    override fun close() {
        tts?.stop(); tts?.shutdown(); tts = null; ready.set(false)
    }

    companion object {
        const val SAMPLE_RATE = 22050
        /** pitch relativo: f0 do cidadão / f0 de referência do motor TTS (~150 Hz), limitado a [0.5, 2]. */
        fun pitchFor(c: Cidadao): Double = (c.voz.f0 / 150.0).coerceIn(0.5, 2.0)
    }
}
