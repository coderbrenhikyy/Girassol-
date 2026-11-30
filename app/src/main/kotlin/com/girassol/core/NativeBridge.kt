// Projeto Girassol v3.1.0 — NativeBridge.kt
// Fachada Kotlin da ponte JNI (core/jni/jni_bridge.cpp). Somente handles opacos (Long) cruzam a fronteira.
package com.girassol.core

import android.view.Surface

object NativeBridge {
    @Volatile var loaded: Boolean = false
        private set
    @Volatile var loadError: String? = null
        private set

    init {
        try {
            System.loadLibrary("girassol")
            loaded = true
        } catch (t: Throwable) {
            loadError = t.message ?: t.javaClass.simpleName
        }
    }

    @JvmStatic external fun nativeCreate(seed: Long, totalRamBytes: Long, availRamBytes: Long, bigCores: Int, perfFactor: Double, lowMemory: Boolean): Long
    @JvmStatic external fun nativeDestroy(handle: Long)
    @JvmStatic external fun nativeStep(handle: Long, ticks: Int): Int
    @JvmStatic external fun nativeSnapshotJson(handle: Long, maxCitizens: Int, maxLogLines: Int): String?
    @JvmStatic external fun nativeMapLayers(handle: Long): FloatArray?
    @JvmStatic external fun nativeSide(handle: Long): Int
    @JvmStatic external fun nativeStateHash(handle: Long): Long
    @JvmStatic external fun nativeOpenDb(handle: Long, path: String): Boolean
    @JvmStatic external fun nativeSetLlmModel(handle: Long, ggufPath: String, nCtx: Int, nThreads: Int): Boolean
    @JvmStatic external fun nativeSynthesizeVoice(handle: Long, citizenId: Int, text: String, sampleRate: Int): ShortArray?
    @JvmStatic external fun nativeForceEvent(handle: Long, type: Int, x: Double, y: Double, intensity: Double): Boolean
    @JvmStatic external fun nativeTrim(handle: Long, level: Int)
    // Lote 2
    @JvmStatic external fun nativeCatchUp(handle: Long, elapsedRealSeconds: Double, maxTicks: Int): Int
    @JvmStatic external fun nativeSetTimeScale(handle: Long, simSecondsPerRealSecond: Double)
    @JvmStatic external fun nativeFlush(handle: Long)
    @JvmStatic external fun nativeCitizenDetail(handle: Long, citizenId: Int): String?
    @JvmStatic external fun nativePlanTier(totalRamBytes: Long, availRamBytes: Long, bigCores: Int, perfFactor: Double, lowMemory: Boolean): String?
    // Lote 3 — GiraV10OmegaEngine (exclusivo da aba Mundo; o GiraOS do Lote 4 não chama nada daqui)
    @JvmStatic external fun nativeOmegaJson(handle: Long): String?
    @JvmStatic external fun nativeCognitionJson(handle: Long, citizenId: Int): String?
    @JvmStatic external fun nativeMicroscope(handle: Long, sampleType: Int, x: Int, y: Int, citizenId: Int, magnification: Double): String?
    @JvmStatic external fun nativeMicroscopeStep(handle: Long, dtSeconds: Double): String?
    @JvmStatic external fun nativeSetSilentVigil(handle: Long, on: Boolean)
    @JvmStatic external fun nativeSilentVigil(handle: Long): Boolean
    @JvmStatic external fun nativeSetCamera(handle: Long, mode: Int, x: Double, y: Double, followCitizenId: Int)
    @JvmStatic external fun nativeObserverJson(handle: Long, dtSeconds: Double): String?
    @JvmStatic external fun nativeAudioRender(handle: Long, frames: Int, sampleRate: Int): ShortArray?
    @JvmStatic external fun nativePoseJson(handle: Long, citizenId: Int): String?
    @JvmStatic external fun nativeGraphicsPlan(handle: Long, thermalStatus: Int, batterySaver: Boolean, hardware: String, socModel: String, refreshHz: Int): String?
    @JvmStatic external fun nativeThermalSample(handle: Long, socC: Double, batteryC: Double, ambientC: Double, powerW: Double, batteryPct: Double, charging: Boolean, batterySaver: Boolean, thermalStatus: Int, dtSeconds: Double): String?
    @JvmStatic external fun nativeMbv1Evaluate(handle: Long, id: String, parentId: String, generation: Int, rank: Int, sizeBytes: Long, nEval: Int, falsePositives: Int, klMean: Double, p95LatencyMs: Double, energyJPerToken: Double, thermalHeadroomC: Double): String?
    // Fechamento do Lote 3 (pendências A, B, D)
    @JvmStatic external fun nativeThermalSampleHal(handle: Long, socC: Double, batteryC: Double, ambientC: Double, powerW: Double, batteryPct: Double, charging: Boolean, batterySaver: Boolean, thermalStatus: Int, dtSeconds: Double, thermalHeadroom: Double, forecastSeconds: Double, socManufacturer: String?, socModel: String?): String?
    @JvmStatic external fun nativeMbv1EvaluateSequential(handle: Long, id: String, parentId: String?, generation: Int, rank: Int, sizeBytes: Long, probes: ByteArray, klMean: Double, p95LatencyMs: Double, energyJPerToken: Double, thermalHeadroomC: Double): String?
    @JvmStatic external fun nativeAutoloadModel(handle: Long, modelsDir: String, nThreads: Int): String?
    @JvmStatic external fun nativeBuildInfo(): String?
    @JvmStatic external fun nativeTlvSave(handle: Long, path: String): Boolean
    @JvmStatic external fun nativeTlvLoad(handle: Long, path: String): Boolean
    @JvmStatic external fun nativeTlvSize(handle: Long): Int
    @JvmStatic external fun nativeGraphicsAttach(handle: Long, surface: Surface, width: Int, height: Int, materialDir: String): Boolean
    @JvmStatic external fun nativeGraphicsResize(handle: Long, width: Int, height: Int)
    @JvmStatic external fun nativeGraphicsDetach(handle: Long)
    @JvmStatic external fun nativeGraphicsRender(handle: Long): Boolean
    @JvmStatic external fun nativeGraphicsOrbit(handle: Long, yawDelta: Float, pitchDelta: Float, zoomDelta: Float)
    @JvmStatic external fun nativeGiraOsInit(root: String): Boolean
    @JvmStatic external fun nativeGiraOsCommand(root: String, command: String): String?
    @JvmStatic external fun nativeGiraOsRead(root: String, path: String): String?
    @JvmStatic external fun nativeGiraOsWrite(root: String, path: String, content: String): Boolean
    @JvmStatic external fun nativeGiraOsWriteBytes(root: String, path: String, content: ByteArray): Boolean
    @JvmStatic external fun nativeGiraOsList(root: String, path: String): String?
    @JvmStatic external fun nativeGiraOsOpenDoc(root: String, uri: String): String?
    @JvmStatic external fun nativeGiraOsInstallZip(root: String, archive: String): String?
    @JvmStatic external fun nativeGiraOsValidate(root: String, path: String, language: Int, source: String): String?
    @JvmStatic external fun nativeGiraOsStatus(root: String): String?
    @JvmStatic external fun nativeGiraOsCodecEncode(root: String, source: String, destination: String, format: Int): Boolean
    @JvmStatic external fun nativeGiraOsCodecDecode(root: String, source: String, destination: String): Boolean
    @JvmStatic external fun nativeGiraOsCodecInspect(root: String, path: String): String?
    // Mundo continental (tamanho do Japão)
    @JvmStatic external fun nativeContinentalGoto(handle: Long, region: Int): Boolean
    @JvmStatic external fun nativeContinentalJson(handle: Long): String?
    @JvmStatic external fun nativeSetGpuRenderer(handle: Long, renderer: String?)
    @JvmStatic external fun nativeSetContinental(handle: Long, on: Boolean)
    @JvmStatic external fun nativeGiraOsTrigger(root: String, memoryPressure: Double, thermalCelsius: Double, stateCorrupt: Boolean, moduleFailure: Boolean): String?
}

/** Leitura térmica/energética do aparelho, entregue ao GirassolBiosphereController (mbv1.cpp). */
data class ThermalReading(
    val socC: Double, val batteryC: Double, val ambientC: Double, val powerW: Double,
    val batteryPct: Double, val charging: Boolean, val batterySaver: Boolean, val thermalStatus: Int,
    /** PowerManager.getThermalHeadroom(10) (API 30+). NaN = indisponível ⇒ o nativo usa o modelo RC da bateria. */
    val thermalHeadroom: Double = Double.NaN,
    val forecastSeconds: Double = ThermalHeadroomSampler.FORECAST_SECONDS.toDouble(),
    val socManufacturer: String = "",
    val socModel: String = "",
)

/**
 * Amostrador do Thermal HAL. O Android devolve NaN se getThermalHeadroom for chamado com intervalo < 1 s;
 * por isso o valor é reaproveitado entre consultas. Lógica pura (sem APIs Android) para testes na JVM.
 */
class ThermalHeadroomSampler(private val minIntervalMs: Long = MIN_INTERVAL_MS) {
    private var lastQueryMs = Long.MIN_VALUE
    private var last = Double.NaN

    /** Retorna o headroom válido mais recente; consulta [query] só quando passou o intervalo mínimo. */
    fun sample(nowMs: Long, query: () -> Float?): Double {
        if (lastQueryMs == Long.MIN_VALUE || nowMs - lastQueryMs >= minIntervalMs) {
            lastQueryMs = nowMs
            last = normalize(runCatching { query() }.getOrNull())
        }
        return last
    }

    companion object {
        const val MIN_INTERVAL_MS = 1_000L
        const val FORECAST_SECONDS = 10
        /** NaN, infinito ou negativo ⇒ NaN (indisponível). Valores acima de 10 também são descartados. */
        fun normalize(raw: Float?): Double {
            val v = raw?.toDouble() ?: return Double.NaN
            return if (v.isFinite() && v >= 0.0 && v <= 10.0) v else Double.NaN
        }
    }
}

/** Dono RAII-like de um handle nativo: fecha exatamente uma vez. */
class NativeWorld(seed: Long, profile: DeviceProfile) : AutoCloseable {
    private var handle: Long = NativeBridge.nativeCreate(seed, profile.totalRamBytes, profile.availRamBytes, profile.bigCores, profile.perfFactor, profile.lowMemory)
    val isOpen get() = handle != 0L

    private inline fun <T> withHandle(fallback: T, f: (Long) -> T): T = if (handle == 0L) fallback else f(handle)

    fun step(ticks: Int): Int = withHandle(-1) { NativeBridge.nativeStep(it, ticks) }
    fun snapshot(maxCitizens: Int = 40, maxLines: Int = 40): String? = withHandle(null) { NativeBridge.nativeSnapshotJson(it, maxCitizens, maxLines) }
    fun layers(): FloatArray? = withHandle(null) { NativeBridge.nativeMapLayers(it) }
    fun side(): Int = withHandle(0) { NativeBridge.nativeSide(it) }
    fun openDb(path: String): Boolean = withHandle(false) { NativeBridge.nativeOpenDb(it, path) }
    fun setModel(path: String, nCtx: Int, nThreads: Int): Boolean = withHandle(false) { NativeBridge.nativeSetLlmModel(it, path, nCtx, nThreads) }
    fun voice(citizenId: Int, text: String, sampleRate: Int): ShortArray? = withHandle(null) { NativeBridge.nativeSynthesizeVoice(it, citizenId, text, sampleRate) }
    fun forceEvent(type: Int, x: Double, y: Double, intensity: Double): Boolean = withHandle(false) { NativeBridge.nativeForceEvent(it, type, x, y, intensity) }
    fun trim(level: Int) = withHandle(Unit) { NativeBridge.nativeTrim(it, level) }
    fun catchUp(elapsedRealSeconds: Double, maxTicks: Int): Int = withHandle(0) { NativeBridge.nativeCatchUp(it, elapsedRealSeconds, maxTicks) }
    fun setTimeScale(scale: Double) = withHandle(Unit) { NativeBridge.nativeSetTimeScale(it, scale) }
    fun flush() = withHandle(Unit) { NativeBridge.nativeFlush(it) }
    fun citizenDetail(id: Int): String? = withHandle(null) { NativeBridge.nativeCitizenDetail(it, id) }
    // Lote 3
    fun omega(): String? = withHandle(null) { NativeBridge.nativeOmegaJson(it) }
    fun cognition(citizenId: Int): String? = withHandle(null) { NativeBridge.nativeCognitionJson(it, citizenId) }
    fun microscope(type: Int, x: Int, y: Int, citizenId: Int, magnification: Double): String? =
        withHandle(null) { NativeBridge.nativeMicroscope(it, type.coerceIn(0, 3), x, y, citizenId, magnification) }
    fun microscopeStep(dt: Double): String? = withHandle(null) { NativeBridge.nativeMicroscopeStep(it, dt) }
    fun setSilentVigil(on: Boolean) = withHandle(Unit) { NativeBridge.nativeSetSilentVigil(it, on) }
    fun silentVigil(): Boolean = withHandle(false) { NativeBridge.nativeSilentVigil(it) }
    fun setCamera(mode: Int, x: Double, y: Double, follow: Int) = withHandle(Unit) { NativeBridge.nativeSetCamera(it, mode, x, y, follow) }
    fun observer(dt: Double): String? = withHandle(null) { NativeBridge.nativeObserverJson(it, dt) }
    fun audio(frames: Int, sampleRate: Int): ShortArray? = withHandle(null) { NativeBridge.nativeAudioRender(it, frames, sampleRate) }
    fun pose(citizenId: Int): String? = withHandle(null) { NativeBridge.nativePoseJson(it, citizenId) }
    fun graphicsPlan(thermalStatus: Int, saver: Boolean, hardware: String, soc: String, hz: Int): String? =
        withHandle(null) { NativeBridge.nativeGraphicsPlan(it, thermalStatus, saver, hardware, soc, hz) }
    fun attachGraphics(surface: Surface, width: Int, height: Int, materialDir: String): Boolean =
        withHandle(false) { NativeBridge.nativeGraphicsAttach(it, surface, width, height, materialDir) }
    fun resizeGraphics(width: Int, height: Int) = withHandle(Unit) { NativeBridge.nativeGraphicsResize(it, width, height) }
    fun detachGraphics() = withHandle(Unit) { NativeBridge.nativeGraphicsDetach(it) }
    fun renderGraphics(): Boolean = withHandle(false) { NativeBridge.nativeGraphicsRender(it) }
    fun orbitGraphics(yaw: Float, pitch: Float, zoom: Float) =
        withHandle(Unit) { NativeBridge.nativeGraphicsOrbit(it, yaw, pitch, zoom) }
    fun thermal(r: ThermalReading, dt: Double): String? = withHandle(null) {
        NativeBridge.nativeThermalSampleHal(it, r.socC, r.batteryC, r.ambientC, r.powerW, r.batteryPct, r.charging, r.batterySaver, r.thermalStatus, dt,
            r.thermalHeadroom, r.forecastSeconds, r.socManufacturer, r.socModel)
    }
    /** Carrega o maior .gguf de [modelsDir] que cabe no tier (0 = 2 GB … 3 = 12 GB+); modelo nunca vem no APK. */
    fun autoloadModel(modelsDir: String, nThreads: Int): String? = withHandle(null) { NativeBridge.nativeAutoloadModel(it, modelsDir, nThreads) }
    fun evaluateLoraSequential(id: String, parentId: String?, generation: Int, rank: Int, sizeBytes: Long, probes: ByteArray,
                               klMean: Double, p95Ms: Double, energyJ: Double, headroomC: Double): String? =
        withHandle(null) { NativeBridge.nativeMbv1EvaluateSequential(it, id, parentId, generation, rank, sizeBytes, probes, klMean, p95Ms, energyJ, headroomC) }
    fun tlvSave(path: String): Boolean = withHandle(false) { NativeBridge.nativeTlvSave(it, path) }
    fun tlvLoad(path: String): Boolean = withHandle(false) { NativeBridge.nativeTlvLoad(it, path) }
    fun tlvSize(): Int = withHandle(0) { NativeBridge.nativeTlvSize(it) }
    fun continentalGoto(region: Int): Boolean = withHandle(false) { NativeBridge.nativeContinentalGoto(it, region) }
    fun continentalJson(): String? = withHandle(null) { NativeBridge.nativeContinentalJson(it) }
    fun setGpuRenderer(r: String) = withHandle(Unit) { NativeBridge.nativeSetGpuRenderer(it, r) }

    @Synchronized override fun close() {
        val h = handle
        handle = 0L
        if (h != 0L) NativeBridge.nativeDestroy(h)
    }
}
