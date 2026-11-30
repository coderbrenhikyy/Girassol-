// Projeto Girassol v3.1.0 — SimulationHub.kt
// Dono único (por processo) do mundo nativo. O relógio é contínuo: cada quadro mede o tempo real decorrido
// (SystemClock.elapsedRealtime) e chama Engine::catchUp, que converte segundos reais em ticks horários pela
// escala de tempo (padrão 60 s simulados por s real; [1, 3600]). O SimulationService mantém o processo vivo
// em segundo plano; a UI apenas observa o StateFlow. Persistência incremental SQLite WAL a cada 6 ticks
// (no núcleo) e flush (incremental + snapshot + checkpoint) ao pausar, ao ir para segundo plano e ao fechar.
// Lote 3: o laço também alimenta o GiraV10OmegaEngine da aba Mundo — câmera observadora a cada quadro,
// painel Ômega/Cognição/Laboratório conforme o sub-painel visível, amostra térmica a cada 8 quadros
// (GirassolBiosphereController: maxTicksPerFrame limita o catchUp quando o aparelho esquenta) e plano gráfico
// adaptativo (RAM 2/4/8/12+ GB sem teto de 4 GB, SoC Snapdragon/Exynos/MediaTek/Tensor, status térmico).
// Nada disto é exposto ao GiraOS (Lote 4).
package com.girassol.core

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.display.DisplayManager
import android.os.BatteryManager
import android.os.Build
import android.os.PowerManager
import android.os.SystemClock
import android.view.Surface
import androidx.annotation.RequiresApi
import android.view.Display
import com.girassol.world.CidadaoDetalhe
import com.girassol.world.CognicaoState
import com.girassol.world.ContinentalState
import com.girassol.world.GraficosState
import com.girassol.world.MicroscopioState
import com.girassol.world.ObservadorState
import com.girassol.world.OmegaState
import com.girassol.world.PoseState
import com.girassol.world.TermicoState
import com.girassol.world.WorldState
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.withContext
import java.util.concurrent.Executors
import com.girassol.world.MapLayers
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.io.File

data class HubState(
    val world: WorldState? = null,
    val running: Boolean = true,
    val timeScale: Double = 60.0,
    val plan: String = "",
    val error: String? = null,
    val lastTicks: Int = 0,
    // Lote 3 — aba Mundo
    val mundoPanel: Int = MundoPanel.VISAO,
    val vigil: Boolean = false,
    val omega: OmegaState? = null,
    val cognition: CognicaoState? = null,
    val cognitionCitizen: Int = 0,
    val observer: ObservadorState? = null,
    val pose: PoseState? = null,
    val microscope: MicroscopioState? = null,
    val microscopeRunning: Boolean = true,
    val graphics: GraficosState? = null,
    val thermal: TermicoState? = null,
    val reading: ThermalReading? = null,
    val tlvBytes: Int = 0,
    /** Diagnóstico do carregamento do modelo local (JSON do nativo: tier, candidatos, modo llm/simbolico). */
    val llmStatus: String = "",
    val graphics3dReady: Boolean = false,
    val graphics3dError: String? = null,
    /** Camadas do terreno para o mapa 2D (sempre disponível, não depende de GPU/driver). */
    val layers: MapLayers? = null,
    /** O 3D (Filament) é opcional: começa desligado; se um crash nativo ocorrer com ele ligado, fica bloqueado. */
    val gfx3dEnabled: Boolean = false,
    val gfx3dBlocked: Boolean = false,
    /** Relatório do último crash (Kotlin) para exibição ao usuário. */
    val crashReport: String? = null,
    val starting: Boolean = true,
    /** Mundo continental (tamanho do Japão): câmera, bioma, clima, eventos severos, estatísticas do render. */
    val continental: ContinentalState? = null,
    val gpuRenderer: String = "",
    /** Resultado da última gravação/restauração do checkpoint TLV, para a UI. */
    val tlvMessage: String? = null,
)

/** Sub-painéis da aba Mundo (ferramentas de observação/ciência/manipulação; nunca no GiraOS). */
object MundoPanel {
    const val VISAO = 0
    const val LABORATORIO = 1
    const val CIENCIA = 2
    const val COGNICAO = 3
    const val GRAFICOS = 4
    val nomes = listOf("Visão", "Laboratório", "Ciência", "Cognição", "Gráficos")
}

object SimulationHub {
    private val handler = CoroutineExceptionHandler { _, e -> CrashGuard.report("Corrotina do SimulationHub", e) }
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default + handler)
    // Filament exige uso na mesma thread de criação (contexto EGL/driver): toda chamada gráfica passa por esta thread.
    private val gfxDispatcher = Executors.newSingleThreadExecutor { r -> Thread(r, "girassol-gfx") }.asCoroutineDispatcher()
    private val gfxScope = CoroutineScope(SupervisorJob() + gfxDispatcher + handler)
    @Volatile private var surfaceAlive = false
    private var consecutiveFailures = 0
    private val lock = Mutex()
    private var world: NativeWorld? = null
    private var loop: Job? = null
    private var lastMs = 0L
    private var frameNo = 0L
    private var appCtx: Context? = null
    private var graphicsLoop: Job? = null
    private var renderMaterialDir: String? = null
    private val _state = MutableStateFlow(HubState())
    val state: StateFlow<HubState> = _state.asStateFlow()

    /** Callback opcional de fala (VoicePlayer vive na UI/serviço). */
    @Volatile var onNewLine: ((NativeWorld, WorldState) -> Unit)? = null

    const val FRAME_MS = 250L
    const val MAX_TICKS_PER_FRAME = 48

    /** Somente testes de interface (Robolectric): injeta um estado sem iniciar o núcleo nativo. */
    @Volatile internal var testMode = false
    internal fun setStateForTest(s: HubState) { _state.value = s }

    @Synchronized fun ensureStarted(ctx: Context) {
        if (testMode) return
        if (loop != null) return
        val app = ctx.applicationContext
        appCtx = app
        CrashGuard.install(app)
        val blocked = CrashGuard.gfx3dBlocked(app)
        val wanted = app.getSharedPreferences("girassol", Context.MODE_PRIVATE).getBoolean("gfx3d", true)   // 3D ligado por padrão; a sentinela do CrashGuard o desliga se o driver derrubar o app
        _state.value = _state.value.copy(
            crashReport = CrashGuard.lastReport(app), gfx3dBlocked = blocked, gfx3dEnabled = wanted && !blocked,
        )
        if (!NativeBridge.loaded) {
            _state.value = _state.value.copy(starting = false, error = "Biblioteca nativa indisponível neste aparelho: ${NativeBridge.loadError}")
            return
        }
        selectGraphicsBackend(app)
        renderMaterialDir = prepareFilamentMaterials(app)
        loop = scope.launch {
            try {
                lock.withLock {
                    val profile = deviceProfile(app)
                    val plan = NativeBridge.nativePlanTier(profile.totalRamBytes, profile.availRamBytes, profile.bigCores, profile.perfFactor, profile.lowMemory) ?: ""
                    val w = NativeWorld(System.currentTimeMillis() / 86_400_000L, profile)
                    if (!w.isOpen) throw IllegalStateException("O núcleo nativo não conseguiu criar o mundo (memória insuficiente?)")
                    val dir = app.filesDir
                    runCatching { w.openDb(File(dir, "girassol.db").absolutePath) }
                    // Modelo GGUF estritamente externo ao APK: <filesDir>/models/*.gguf, escolhido no nativo pelo tier
                    // de RAM (2/4/8/12 GB+). Sem nenhum .gguf utilizável, o fallback simbólico determinístico assume.
                    val models = File(dir, "models").apply { mkdirs() }
                    val llm = runCatching { w.autoloadModel(models.absolutePath, profile.bigCores.coerceIn(1, 4)) }.getOrNull()
                    _state.value = _state.value.copy(llmStatus = llm ?: "")
                    w.setTimeScale(_state.value.timeScale)
                    val gpu = runCatching { queryGlRenderer() }.getOrDefault("")
                    if (gpu.isNotEmpty()) w.setGpuRenderer(gpu)
                    _state.value = _state.value.copy(gpuRenderer = gpu)
                    world = w
                    _state.value = _state.value.copy(plan = plan, starting = false)
                }
            } catch (t: Throwable) {
                CrashGuard.report("Falha ao iniciar o mundo", t)
                loop = null
                _state.value = _state.value.copy(starting = false, error = "Não foi possível iniciar o mundo: ${t.message ?: t.javaClass.simpleName}")
                return@launch
            }
            lastMs = SystemClock.elapsedRealtime()
            while (isActive) {
                try {
                    frame()
                    consecutiveFailures = 0
                } catch (c: kotlinx.coroutines.CancellationException) {
                    throw c
                } catch (t: Throwable) {
                    // Um quadro defeituoso nunca derruba o app: registra, espera e tenta de novo; só mostra erro se persistir.
                    CrashGuard.report("Quadro da simulação", t)
                    if (++consecutiveFailures >= 20) {
                        _state.value = _state.value.copy(error = "A simulação falhou repetidamente: ${t.message ?: t.javaClass.simpleName}")
                        consecutiveFailures = 0
                    }
                }
                delay(FRAME_MS)
            }
        }
    }

    /** Escolhe o backend gráfico do Filament: OpenGL ES por padrão; Vulkan só em aparelhos recentes com Vulkan 1.1. */
    private fun selectGraphicsBackend(ctx: Context) {
        val pm = ctx.packageManager
        val vulkan11 = Build.VERSION.SDK_INT >= 30 && pm.hasSystemFeature(android.content.pm.PackageManager.FEATURE_VULKAN_HARDWARE_VERSION, 0x401000)
        val prefs = ctx.getSharedPreferences("girassol", Context.MODE_PRIVATE)
        val allowVulkan = prefs.getBoolean("gfx_vulkan", false) && vulkan11
        runCatching { android.system.Os.setenv("GIRASSOL_GFX_BACKEND", if (allowVulkan) "vulkan" else "gles", true) }
    }

    fun clearCrashReport() {
        appCtx?.let { CrashGuard.clearReport(it) }
        _state.value = _state.value.copy(crashReport = null)
    }

    /** Liga/desliga o viewport 3D. Ligar explicitamente reabilita o 3D mesmo após um crash nativo anterior. */
    fun setGraphics3d(on: Boolean) {
        val ctx = appCtx ?: return
        ctx.getSharedPreferences("girassol", Context.MODE_PRIVATE).edit().putBoolean("gfx3d", on).apply()
        if (on) CrashGuard.gfx3dReenable(ctx)
        _state.value = _state.value.copy(gfx3dEnabled = on, gfx3dBlocked = false, graphics3dError = null, graphics3dReady = if (on) _state.value.graphics3dReady else false)
    }

    private suspend fun frame() = lock.withLock {
        val w = world ?: return@withLock
        val now = SystemClock.elapsedRealtime()
        val dt = ((now - lastMs).coerceAtLeast(0L)) / 1000.0
        lastMs = now
        val n = frameNo++
        var s = _state.value

        // 1) Térmico/energia a cada 8 quadros (~2 s): o controlador da biosfera decide a fidelidade.
        if (n % 8L == 0L) {
            val r = appCtx?.let { runCatching { readThermal(it) }.getOrNull() }
            if (r != null) {
                val th = w.thermal(r, (dt * 8.0).coerceIn(0.25, 10.0))?.let { runCatching { TermicoState.parse(it) }.getOrNull() }
                s = s.copy(reading = r, thermal = th ?: s.thermal)
            }
        }
        // 2) Plano gráfico adaptativo: a cada 32 quadros, ou a cada 8 com o painel Gráficos aberto.
        if (n % 32L == 0L || (s.mundoPanel == MundoPanel.GRAFICOS && n % 8L == 0L)) {
            val r = s.reading
            val g = w.graphicsPlan(r?.thermalStatus ?: 0, r?.batterySaver ?: false, hardwareName(), socModel(), refreshHz())
                ?.let { runCatching { GraficosState.parse(it) }.getOrNull() }
            s = s.copy(graphics = g ?: s.graphics, tlvBytes = if (s.mundoPanel == MundoPanel.GRAFICOS) w.tlvSize() else s.tlvBytes)
        }

        // 3) Tempo contínuo, limitado pela fidelidade térmica (T21: potência permitida ⇒ ticks por quadro).
        val cap = minOf(MAX_TICKS_PER_FRAME, s.thermal?.maxTicksPerFrame ?: MAX_TICKS_PER_FRAME).coerceAtLeast(1)
        val ticks = if (s.running) w.catchUp(dt, cap) else 0
        val js = w.snapshot(60, 30)
        val parsed = js?.let { runCatching { WorldState.parse(it) }.getOrNull() }

        // 3b) Camadas do terreno para o mapa 2D (a cada 2 quadros).
        val layers = if (n % 2L == 0L) w.layers()?.let { arr -> runCatching { MapLayers(w.side(), arr) }.getOrNull() } else null

        // 4) Câmera observadora (mola criticamente amortecida, L10) a cada quadro.
        val obs = w.observer(dt.coerceIn(0.0, 2.0))?.let { runCatching { ObservadorState.parse(it) }.getOrNull() }

        // 5) Painéis sob demanda.
        val panel = s.mundoPanel
        val omega = if ((panel == MundoPanel.CIENCIA || panel == MundoPanel.COGNICAO) && n % 4L == 0L || s.omega == null && n % 16L == 0L)
            w.omega()?.let { runCatching { OmegaState.parse(it) }.getOrNull() } else null
        var cognition: CognicaoState? = null
        var pose: PoseState? = null
        if (panel == MundoPanel.COGNICAO && n % 4L == 0L) {
            val id = s.cognitionCitizen.takeIf { it > 0 } ?: (parsed?.cidadaos?.firstOrNull()?.id ?: 0)
            cognition = w.cognition(id)?.let { runCatching { CognicaoState.parse(it) }.getOrNull() }
            pose = w.pose(id)?.let { runCatching { PoseState.parse(it) }.getOrNull() }
        }
        val micro = if (panel == MundoPanel.LABORATORIO && s.microscope != null && s.microscopeRunning)
            w.microscopeStep(dt.coerceIn(0.0, 1.0))?.let { runCatching { MicroscopioState.parse(it) }.getOrNull() } else null

        // 6) mundo continental (painel Visão): estado a cada 4 quadros (~1 s)
        val cont = if (panel == MundoPanel.VISAO && n % 4L == 0L) w.continentalJson()?.let { runCatching { ContinentalState.parse(it) }.getOrNull() } else null

        val cur = _state.value   // mudanças de UI feitas durante o quadro (painel, vigília) prevalecem
        _state.value = cur.copy(
            world = parsed ?: cur.world, lastTicks = ticks, layers = layers ?: cur.layers,
            reading = s.reading, thermal = s.thermal, graphics = s.graphics, tlvBytes = s.tlvBytes,
            observer = obs ?: cur.observer, omega = omega ?: cur.omega, cognition = cognition ?: cur.cognition,
            pose = pose ?: cur.pose, microscope = micro ?: cur.microscope,
            vigil = obs?.readOnly ?: cur.vigil,
            continental = cont ?: cur.continental,
        )
        if (parsed != null && ticks > 0) onNewLine?.invoke(w, parsed)
    }

    // ------------------------------------------------------------ Lote 4: viewport 3D
    private fun prepareFilamentMaterials(ctx: Context): String {
        val output = File(ctx.filesDir, "filament-materials").apply { mkdirs() }
        runCatching {
            ctx.assets.list("materials").orEmpty()
                .filter { it.endsWith(".filamat", ignoreCase = true) }
                .forEach { name ->
                    val target = File(output, name)
                    if (!target.isFile || target.length() == 0L) {
                        ctx.assets.open("materials/$name").use { input ->
                            target.outputStream().use { out -> input.copyTo(out) }
                        }
                    }
                }
        }
        return output.absolutePath
    }

    fun attachGraphicsSurface(surface: Surface, width: Int, height: Int) {
        val ctx = appCtx ?: return
        if (!_state.value.gfx3dEnabled) return
        surfaceAlive = true
        gfxScope.launch {
            lock.withLock {
                val native = world ?: return@withLock
                if (!surfaceAlive || !surface.isValid) return@withLock
                val dir = renderMaterialDir ?: prepareFilamentMaterials(ctx)
                CrashGuard.gfx3dMarkStart(ctx)           // se o driver derrubar o processo, o 3D se desliga no próximo início
                val ok = runCatching { native.attachGraphics(surface, width, height, dir) }.getOrDefault(false)
                if (!ok) CrashGuard.gfx3dMarkStop(ctx)
                _state.value = _state.value.copy(
                    graphics3dReady = ok,
                    graphics3dError = if (ok) null else "O 3D não está disponível neste aparelho; o mapa 2D continua funcionando."
                )
                if (ok) startGraphicsLoopLocked()
            }
        }
    }

    private fun startGraphicsLoopLocked() {
        if (graphicsLoop?.isActive == true) return
        graphicsLoop = gfxScope.launch {
            while (isActive && surfaceAlive) {
                try { lock.withLock { if (surfaceAlive) world?.renderGraphics() } } catch (c: kotlinx.coroutines.CancellationException) { throw c } catch (t: Throwable) { CrashGuard.report("Render 3D", t); break }
                delay(16L)
            }
        }
    }

    fun resizeGraphicsSurface(width: Int, height: Int) {
        gfxScope.launch { lock.withLock { if (surfaceAlive) world?.resizeGraphics(width, height) } }
    }

    /** Assíncrono de propósito: nunca bloqueia a thread principal (antes um runBlocking aqui causava ANR ao rolar a lista). */
    fun detachGraphicsSurface() {
        surfaceAlive = false          // o laço de render para antes do próximo quadro
        val ctx = appCtx
        gfxScope.launch {
            lock.withLock {
                graphicsLoop?.cancel()
                graphicsLoop = null
                runCatching { world?.detachGraphics() }
                _state.value = _state.value.copy(graphics3dReady = false)
            }
            ctx?.let { CrashGuard.gfx3dMarkStop(it) }
        }
    }

    fun orbitGraphicsCamera(yaw: Float, pitch: Float, zoom: Float = 0f) {
        if (!surfaceAlive) return
        gfxScope.launch { lock.withLock { if (surfaceAlive) world?.orbitGraphics(yaw, pitch, zoom) } }
    }

    // ------------------------------------------------------------ Lote 3: aba Mundo
    fun setMundoPanel(p: Int) {
        _state.value = _state.value.copy(mundoPanel = p.coerceIn(0, MundoPanel.nomes.size - 1))
    }

    fun setSilentVigil(on: Boolean) {
        _state.value = _state.value.copy(vigil = on)
        scope.launch { lock.withLock { world?.setSilentVigil(on) } }
    }

    /** mode: 0 Livre (x,y), 1 Seguir (cidadão), 2 Vigília (autônoma). */
    fun setCamera(mode: Int, x: Double, y: Double, follow: Int) {
        scope.launch { lock.withLock { world?.setCamera(mode.coerceIn(0, 2), x, y, follow) } }
    }

    fun setCognitionCitizen(id: Int) {
        _state.value = _state.value.copy(cognitionCitizen = id.coerceAtLeast(0))
    }

    /** Coleta uma lâmina: type 0 Água, 1 Solo, 2 Sangue, 3 Tecido; magnificação 40×–100 000× (MET acima de 2000×). */
    fun sampleMicroscope(type: Int, magnification: Double) {
        scope.launch {
            lock.withLock {
                val w = world ?: return@withLock
                val st = _state.value
                val side = w.side().coerceAtLeast(1)
                val z = st.world?.cidadaos?.let { list -> list.firstOrNull { it.id == st.cognitionCitizen } ?: list.firstOrNull() }
                val x = st.observer?.x?.toInt()?.coerceIn(0, side - 1) ?: (side / 2)
                val y = st.observer?.y?.toInt()?.coerceIn(0, side - 1) ?: (side / 2)
                val js = runCatching { w.microscope(type, z?.x ?: x, z?.y ?: y, z?.id ?: 0, magnification) }.getOrNull()
                val m = js?.let { runCatching { MicroscopioState.parse(it) }.getOrNull() }
                _state.value = _state.value.copy(microscope = m, microscopeRunning = true)
            }
        }
    }

    fun toggleMicroscopeRunning() { _state.value = _state.value.copy(microscopeRunning = !_state.value.microscopeRunning) }

    fun saveTlv() {
        scope.launch {
            lock.withLock {
                val w = world ?: return@withLock
                val dir = appCtx?.filesDir ?: return@withLock
                val ok = runCatching { w.tlvSave(File(dir, "girassol.tlv").absolutePath) }.getOrDefault(false)
                _state.value = _state.value.copy(tlvBytes = w.tlvSize(), tlvMessage = if (ok) "Checkpoint gravado em girassol.tlv." else "Falha ao gravar o checkpoint.")
            }
        }
    }

    /** Leva a câmera do mundo continental a uma região (0 cordilheira … 6 evento ativo). */
    fun continentalGoto(region: Int) {
        scope.launch { lock.withLock { world?.continentalGoto(region) } }
    }

    /** GL_RENDERER via um contexto EGL invisível (1×1 pbuffer): ajusta o perfil 4/8/12 GB à GPU real. */
    private fun queryGlRenderer(): String {
        val dpy = android.opengl.EGL14.eglGetDisplay(android.opengl.EGL14.EGL_DEFAULT_DISPLAY)
        if (dpy == android.opengl.EGL14.EGL_NO_DISPLAY) return ""
        val ver = IntArray(2)
        if (!android.opengl.EGL14.eglInitialize(dpy, ver, 0, ver, 1)) return ""
        try {
            val attrs = intArrayOf(android.opengl.EGL14.EGL_RENDERABLE_TYPE, 0x40 /* EGL_OPENGL_ES3_BIT */, android.opengl.EGL14.EGL_SURFACE_TYPE, android.opengl.EGL14.EGL_PBUFFER_BIT, android.opengl.EGL14.EGL_NONE)
            val cfgs = arrayOfNulls<android.opengl.EGLConfig>(1); val num = IntArray(1)
            if (!android.opengl.EGL14.eglChooseConfig(dpy, attrs, 0, cfgs, 0, 1, num, 0) || num[0] == 0) return ""
            val ctx = android.opengl.EGL14.eglCreateContext(dpy, cfgs[0], android.opengl.EGL14.EGL_NO_CONTEXT, intArrayOf(android.opengl.EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, android.opengl.EGL14.EGL_NONE), 0)
            val surf = android.opengl.EGL14.eglCreatePbufferSurface(dpy, cfgs[0], intArrayOf(android.opengl.EGL14.EGL_WIDTH, 1, android.opengl.EGL14.EGL_HEIGHT, 1, android.opengl.EGL14.EGL_NONE), 0)
            try {
                if (!android.opengl.EGL14.eglMakeCurrent(dpy, surf, surf, ctx)) return ""
                return android.opengl.GLES20.glGetString(android.opengl.GLES20.GL_RENDERER) ?: ""
            } finally {
                android.opengl.EGL14.eglMakeCurrent(dpy, android.opengl.EGL14.EGL_NO_SURFACE, android.opengl.EGL14.EGL_NO_SURFACE, android.opengl.EGL14.EGL_NO_CONTEXT)
                android.opengl.EGL14.eglDestroySurface(dpy, surf)
                android.opengl.EGL14.eglDestroyContext(dpy, ctx)
            }
        } finally { android.opengl.EGL14.eglTerminate(dpy) }
    }

    /** Restaura o checkpoint binário (girassol.tlv). Carga inválida não altera o mundo (garantia do núcleo). */
    fun loadTlv() {
        scope.launch {
            lock.withLock {
                val w = world ?: return@withLock
                val f = File(appCtx?.filesDir ?: return@withLock, "girassol.tlv")
                val ok = f.isFile && runCatching { w.tlvLoad(f.absolutePath) }.getOrDefault(false)
                _state.value = _state.value.copy(tlvMessage = if (ok) "Checkpoint restaurado (${f.length()} bytes)." else if (!f.isFile) "Nenhum checkpoint gravado ainda." else "Checkpoint inválido: o mundo atual foi mantido.")
            }
        }
    }

    /** Renderiza áudio procedural do mundo (até 2 s por chamada). */
    suspend fun renderAudio(frames: Int, rate: Int): ShortArray? = lock.withLock { world?.audio(frames, rate) }

    private fun readThermal(ctx: Context): ThermalReading {
        val bat: Intent? = ctx.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        val tempC = (bat?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 300) ?: 300) / 10.0
        val level = bat?.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) ?: -1
        val scale = bat?.getIntExtra(BatteryManager.EXTRA_SCALE, 100) ?: 100
        val pct = if (level >= 0 && scale > 0) 100.0 * level / scale else 50.0
        val plugged = (bat?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) ?: 0) != 0
        val mv = bat?.getIntExtra(BatteryManager.EXTRA_VOLTAGE, 3850) ?: 3850
        val bm = ctx.getSystemService(Context.BATTERY_SERVICE) as? BatteryManager
        val ua = bm?.getLongProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW) ?: Long.MIN_VALUE
        val powerW = if (ua == Long.MIN_VALUE || ua == 0L) 2.0
                     else (kotlin.math.abs(ua.toDouble()) * mv / 1e9).let { if (it > 50.0) it / 1000.0 else it }.coerceIn(0.1, 20.0)
        val pm = ctx.getSystemService(Context.POWER_SERVICE) as? PowerManager
        val saver = pm?.isPowerSaveMode ?: false
        val status = if (Build.VERSION.SDK_INT >= 29) pm?.currentThermalStatus ?: 0 else 0
        // Thermal HAL (API 30+): headroom previsto em 10 s, normalizado (1.0 = limiar SEVERE). Abaixo da API 30
        // ou com retorno NaN, o nativo usa o modelo RC alimentado pela temperatura da bateria.
        val headroom = if (Build.VERSION.SDK_INT >= 30 && pm != null)
            halSampler.sample(SystemClock.elapsedRealtime()) { halHeadroom(pm) }
        else Double.NaN
        // Sem sensor público de SoC: estimativa conservadora a partir da bateria e do status térmico do sistema.
        val socC = tempC + 4.0 + 6.0 * status
        return ThermalReading(socC, tempC, 25.0, powerW, pct, plugged, saver, status,
            thermalHeadroom = headroom, socManufacturer = socManufacturer(), socModel = socModel() + " " + hardwareName())
    }

    private val halSampler = ThermalHeadroomSampler()
    @RequiresApi(30)
    private fun halHeadroom(pm: PowerManager): Float = pm.getThermalHeadroom(ThermalHeadroomSampler.FORECAST_SECONDS)
    private fun hardwareName(): String = Build.HARDWARE ?: ""
    private fun socManufacturer(): String = if (Build.VERSION.SDK_INT >= 31) (Build.SOC_MANUFACTURER ?: "") else (Build.MANUFACTURER ?: "")
    private fun socModel(): String = if (Build.VERSION.SDK_INT >= 31) (Build.SOC_MODEL ?: "") else (Build.BOARD ?: "")
    private fun refreshHz(): Int {
        val dm = appCtx?.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager
        val hz = dm?.getDisplay(Display.DEFAULT_DISPLAY)?.refreshRate ?: 60f
        return hz.toInt().coerceIn(30, 165)
    }

    fun setRunning(run: Boolean) {
        _state.value = _state.value.copy(running = run)
        if (!run) flush()
    }

    fun setTimeScale(scale: Double) {
        val v = if (scale.isFinite()) scale.coerceIn(1.0, 3600.0) else 60.0
        _state.value = _state.value.copy(timeScale = v)
        scope.launch { lock.withLock { world?.setTimeScale(v) } }
    }

    fun forceEvent(type: Int, intensity: Double) {
        scope.launch {
            lock.withLock {
                val w = world ?: return@withLock
                val side = w.side().toDouble()
                val z = _state.value.world?.cidadaos?.firstOrNull()
                w.forceEvent(type, z?.x?.toDouble() ?: (side / 2), z?.y?.toDouble() ?: (side / 2), intensity)
            }
        }
    }

    suspend fun detail(id: Int): CidadaoDetalhe? = lock.withLock {
        world?.citizenDetail(id)?.let { runCatching { CidadaoDetalhe.parse(it) }.getOrNull() }
    }

    fun flush() { scope.launch { lock.withLock { world?.flush() } } }
    fun trim(level: Int) { scope.launch { lock.withLock { world?.trim(level) } } }

    /** Encerramento ordenado: para o laço, grava tudo e libera o handle exatamente uma vez. */
    fun shutdown(reason: String? = "Simulação encerrada.") {
        scope.launch { shutdownNow(reason) }
    }

    private suspend fun shutdownNow(reason: String?) {
        val j = loop
        loop = null
        j?.cancelAndJoin()
        lock.withLock {
            surfaceAlive = false
            graphicsLoop?.cancel()
            graphicsLoop = null
            runCatching { world?.detachGraphics() }
            appCtx?.let { CrashGuard.gfx3dMarkStop(it) }
            runCatching { world?.flush() }
            world?.close()
            world = null
        }
        _state.value = _state.value.copy(world = null, layers = null, graphics3dReady = false, starting = false, error = reason)
    }

    /** Reinicia o mundo (botão "Reiniciar" depois de um erro ou do "Encerrar" da notificação). */
    fun restart(ctx: Context) {
        scope.launch {
            shutdownNow(null)
            _state.value = _state.value.copy(error = null, starting = true)
            ensureStarted(ctx)
        }
    }

    fun deviceProfile(ctx: Context): DeviceProfile {
        val am = ctx.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
        val mi = ActivityManager.MemoryInfo().also { am.getMemoryInfo(it) }
        val cores = Runtime.getRuntime().availableProcessors()
        val big = (cores / 2).coerceAtLeast(1)
        val perf = if (am.isLowRamDevice) 0.6 else 1.0
        return DeviceProfile(mi.totalMem, mi.availMem, big, perf, mi.lowMemory || am.isLowRamDevice)
    }
}
