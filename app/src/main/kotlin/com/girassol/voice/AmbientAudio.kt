// Projeto Girassol — AmbientAudio.kt: toca a paisagem sonora procedural do núcleo (nativeAudioRender: vento, chuva,
// trovão, fauna) em AudioTrack de fluxo. Desligado por padrão; o laço roda em IO e nunca segura o mutex do mundo
// por mais que a renderização de 1 s de áudio.
package com.girassol.voice

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import com.girassol.core.CrashGuard
import com.girassol.core.SimulationHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

class AmbientAudio : AutoCloseable {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private var job: Job? = null

    @Synchronized fun setOn(on: Boolean) {
        if (!on) { job?.cancel(); job = null; return }
        if (job?.isActive == true) return
        job = scope.launch {
            var track: AudioTrack? = null
            try {
                val min = AudioTrack.getMinBufferSize(RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT).coerceAtLeast(RATE)
                track = AudioTrack.Builder()
                    .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                    .setAudioFormat(AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT).setSampleRate(RATE).setChannelMask(AudioFormat.CHANNEL_OUT_MONO).build())
                    .setTransferMode(AudioTrack.MODE_STREAM).setBufferSizeInBytes(min * 2).build()
                track.play()
                while (isActive) {
                    val pcm = SimulationHub.renderAudio(RATE, RATE) ?: break
                    if (pcm.isEmpty()) { kotlinx.coroutines.delay(250); continue }
                    track.write(pcm, 0, pcm.size)   // bloqueia até o buffer ter espaço: dita o ritmo
                }
            } catch (t: Throwable) {
                if (t !is kotlinx.coroutines.CancellationException) CrashGuard.report("Áudio ambiente", t)
            } finally {
                runCatching { track?.stop() }; runCatching { track?.release() }
            }
        }
    }

    override fun close() { setOn(false); scope.coroutineContext[Job]?.cancel() }

    companion object { const val RATE = 22050 }
}
