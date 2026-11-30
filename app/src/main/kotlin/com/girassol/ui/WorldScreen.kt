// Projeto Girassol v3.1.0 — WorldScreen.kt
// Interface Compose: OLED escuro puro, superfícies Liquid Glass, barra inferior flutuante em pílula,
// cantos arredondados, presets tipográficos e pós-processamento de película (FilmLook).
// Abas: Mundo (sub-painéis Visão · Laboratório · Ciência · Cognição · Gráficos — Lote 3: TODA observação,
// ciência e manipulação da simulação mora aqui, nunca no GiraOS) · Cidadãos (ficha completa) ·
// Natureza (fauna, mata, caça em etapas) · Saúde (SEIR, resistência, sintomas, remédios) ·
// Diálogos (voz PT-BR × LIBRAS, percepção acessível, vínculos afetivos).
package com.girassol.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.girassol.core.HubState
import com.girassol.core.MundoPanel
import com.girassol.ui.theme.FilmLook
import com.girassol.ui.theme.FilmParams
import com.girassol.ui.theme.Glass
import com.girassol.ui.theme.GirassolTheme
import com.girassol.ui.theme.Oled
import com.girassol.ui.theme.PillShape
import com.girassol.ui.theme.TypePreset
import com.girassol.world.Cidadao
import com.girassol.world.CidadaoDetalhe
import com.girassol.world.MapLayers
import com.girassol.world.ObservadorState
import com.girassol.world.WorldState
import com.girassol.world.WorldViewModel
import java.util.Locale
import kotlin.math.ln
import kotlin.math.roundToInt

val EVENT_NAMES = listOf(
    "Tempestade com raios", "Granizo", "Tornado", "Tromba d'água marinha", "Cabeça d'água", "Furacão",
    "Ciclone extratropical", "Frente fria", "Terremoto", "Tsunami", "Chuva ácida", "Nevasca", "Geada", "Neblina",
    "Seca", "Onda de calor", "Onda de frio", "Enchente", "Deslizamento", "Incêndio florestal", "Tempestade de areia",
    "Erupção vulcânica", "Microexplosão", "Vendaval", "Tempestade geomagnética", "Arco-íris", "Meteoro",
)
val REMEDY_NAMES = listOf("Chá de ervas", "Cataplasma", "Casca antimalárica", "Vermífugo", "Soro caseiro", "Curativo")
val PATHOGEN_NAMES = listOf("Gripe", "Cólera", "Malária", "Dengue", "Leptospirose", "Tétano", "Raiva", "Verminose", "Esquistossomose")
val TABS = listOf("Mundo", "Cidadãos", "Natureza", "Saúde", "Diálogos", "GiraOS")

internal fun f(v: Double, d: Int = 1) = String.format(Locale.ROOT, "%.${d}f", v)

@Composable
fun GirassolApp(vm: WorldViewModel) {
    val hub by vm.hub.collectAsStateWithLifecycle()
    val voiceOn by vm.voiceOn.collectAsStateWithLifecycle()
    val ambientOn by vm.ambientOn.collectAsStateWithLifecycle()
    val detail by vm.detail.collectAsStateWithLifecycle()
    var tab by rememberSaveable { mutableIntStateOf(0) }
    var presetIdx by rememberSaveable { mutableIntStateOf(0) }
    var filmOn by rememberSaveable { mutableStateOf(false) }   // opt-in: o shader de película cobre a tela inteira e pesa na GPU
    var grain by rememberSaveable { mutableStateOf(0.55f) }
    var halation by rememberSaveable { mutableStateOf(0.45f) }
    val preset = TypePreset.entries[presetIdx.coerceIn(0, TypePreset.entries.size - 1)]

    GirassolTheme(preset) {
        Box(Modifier.fillMaxSize().background(Oled.Black)) {
            FilmLook(FilmParams(enabled = filmOn, grain = grain, halation = halation), Modifier.fillMaxSize()) {
                Box(Modifier.fillMaxSize().padding(horizontal = 12.dp).statusBarsPadding()) {
                    val w = hub.world
                    when {
                        tab == 5 -> GiraOsScreen(w)
                        hub.error != null -> StatusCard(
                            "Algo impediu o mundo de rodar", hub.error ?: "", Oled.Danger, "Reiniciar o mundo", vm::restart,
                        )
                        w == null -> StatusCard(
                            "Gerando o mundo", "Mata nativa em terreno vazio: solo, clima, fauna e patógenos sendo semeados. Isto leva alguns segundos na primeira vez.",
                            Oled.Sun, null, null, loading = true,
                        )
                        else -> Column(Modifier.fillMaxSize()) {
                        // O viewport 3D fica FORA da lista rolável: dentro dela cada rolagem destruiria/recriaria a superfície do Filament.
                        if (tab == 0 && hub.mundoPanel == MundoPanel.VISAO && hub.gfx3dEnabled) {
                            Box(Modifier.fillMaxWidth().height(300.dp).padding(top = 8.dp).clip(androidx.compose.foundation.shape.RoundedCornerShape(18.dp))) {
                                World3DViewport(Modifier.fillMaxSize())
                                val msg = when {
                                    hub.graphics3dError != null -> hub.graphics3dError
                                    !hub.graphics3dReady -> "Inicializando o mundo 3D…"
                                    else -> null
                                }
                                if (msg != null) Text(msg ?: "", style = MaterialTheme.typography.labelSmall, color = if (hub.graphics3dError != null) Oled.Danger else Oled.Muted,
                                    modifier = Modifier.align(Alignment.Center).padding(16.dp))
                            }
                        }
                        LazyColumn(
                            Modifier.weight(1f),
                            verticalArrangement = Arrangement.spacedBy(10.dp),
                            contentPadding = PaddingValues(top = 8.dp, bottom = 100.dp),
                        ) {
                            hub.crashReport?.let { r -> item { CrashBanner(r, vm::dismissCrashReport) } }
                            item { Header(w, hub) }
                            when (tab) {
                                0 -> worldTab(w, hub, voiceOn, ambientOn, vm, preset, { presetIdx = it }, filmOn, { filmOn = it }, grain, { grain = it }, halation, { halation = it })
                                1 -> citizensTab(w, vm)
                                2 -> natureTab(w)
                                3 -> healthTab(w)
                                else -> dialogsTab(w)
                            }
                        }
                        }
                    }
                }
            }
            PillBar(tab, { tab = it }, Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 14.dp))
        }
        detail?.let { CitizenDialog(it, vm::closeCitizen) }
    }
}

@Composable
private fun StatusCard(title: String, body: String, accent: Color, action: String?, onAction: (() -> Unit)?, loading: Boolean = false) {
    Box(Modifier.fillMaxSize().padding(24.dp), contentAlignment = Alignment.Center) {
        Glass(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(12.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Text(title, style = MaterialTheme.typography.headlineSmall, color = accent)
                if (loading) androidx.compose.material3.CircularProgressIndicator(color = accent)
                Text(body, style = MaterialTheme.typography.bodyMedium, color = Oled.Text)
                if (action != null && onAction != null) Chip(action, true, onAction)
            }
        }
    }
}

@Composable
private fun CrashBanner(report: String, onDismiss: () -> Unit) {
    Section("O app encontrou um erro na última execução") {
        Line("O erro foi contido e registrado. Se persistir, envie este trecho ao desenvolvedor:", Oled.Muted)
        Line(report.lines().take(6).joinToString("\n"), Oled.Danger)
        Chip("Dispensar", false, onDismiss)
    }
}

@Composable
private fun PillBar(selected: Int, onSelect: (Int) -> Unit, modifier: Modifier) {
    // Barra opaca (o conteúdo que rola por baixo não pode vazar sobre os rótulos) e limitada à largura da tela.
    Box(modifier.fillMaxWidth().padding(horizontal = 12.dp).height(56.dp).clip(PillShape).background(Color(0xF2101012))) {
        Glass(Modifier.fillMaxSize(), shape = PillShape, strength = 1.0f) {
            Row(
                Modifier.fillMaxSize().horizontalScroll(rememberScrollState()).padding(horizontal = 4.dp),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceEvenly,
            ) {
                TABS.forEachIndexed { i, t ->
                    val on = i == selected
                    Box(
                        Modifier.clip(PillShape).background(if (on) Color(0x33F2B33D) else Color.Transparent)
                            .clickable { onSelect(i) }.padding(horizontal = 7.dp, vertical = 12.dp),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text(t, style = MaterialTheme.typography.labelSmall, maxLines = 1, softWrap = false, color = if (on) Oled.Sun else Oled.Text, fontWeight = if (on) FontWeight.Bold else FontWeight.Normal)
                    }
                }
            }
        }
    }
}

@Composable
private fun Header(w: WorldState, hub: HubState) {
    Column {
        Text("Girassol", style = MaterialTheme.typography.displaySmall, color = Oled.Sun)
        Text("v${w.versao} · dia ${w.dia} · ${w.hora}h · pop ${w.populacao} · ${w.clima.tempo}", style = MaterialTheme.typography.labelMedium, color = Oled.Muted)
        if (w.populacao == 0) Text("Mundo natural · nenhum cidadão (a sociedade só surge se você fundá-la)", style = MaterialTheme.typography.labelSmall, color = Oled.Leaf)
        Text("${if (hub.running) "rodando" else "pausado"} · ×${f(hub.timeScale, 0)} · ${hub.lastTicks} h no último quadro", style = MaterialTheme.typography.labelSmall, color = Oled.Muted)
    }
}

@Composable
internal fun Section(title: String, content: @Composable () -> Unit) {
    Glass(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium, color = Oled.Sun)
            content()
        }
    }
}

@Composable
internal fun Line(text: String, color: Color = Oled.Text) = Text(text, style = MaterialTheme.typography.bodySmall, color = color)

@Composable
internal fun Chip(label: String, on: Boolean = false, onClick: () -> Unit) {
    Glass(Modifier.clip(PillShape).clickable(onClick = onClick), shape = PillShape, tint = if (on) Oled.Sun else Color.White, strength = if (on) 1.3f else 0.8f) {
        Text(label, style = MaterialTheme.typography.labelMedium, color = if (on) Oled.Sun else Oled.Text, modifier = Modifier.padding(horizontal = 14.dp, vertical = 11.dp))
    }
}

@Composable
internal fun Bar(label: String, v: Double, color: Color = Oled.Sun) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(label, style = MaterialTheme.typography.labelSmall, color = Oled.Muted, modifier = Modifier.width(86.dp))
        LinearProgressIndicator(progress = { v.toFloat().coerceIn(0f, 1f) }, color = color, trackColor = Color(0x22FFFFFF), modifier = Modifier.weight(1f).height(5.dp).clip(PillShape))
    }
}

// ---------------------------------------------------------------- Mundo
private fun LazyListScope.aestheticsSection(
    hub: HubState, preset: TypePreset, setPreset: (Int) -> Unit, filmOn: Boolean, setFilm: (Boolean) -> Unit,
    grain: Float, setGrain: (Float) -> Unit, halation: Float, setHalation: (Float) -> Unit,
) {
    item {
        Section("Estética") {
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(TypePreset.entries.size) { i -> Chip(TypePreset.entries[i].label, TypePreset.entries[i] == preset) { setPreset(i) } }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) { Chip(if (filmOn) "Película ligada" else "Película desligada", filmOn) { setFilm(!filmOn) } }
            Line("Granulação ${f(grain.toDouble(), 2)}", Oled.Muted); Slider(grain, setGrain, valueRange = 0f..1f)
            Line("Halation ${f(halation.toDouble(), 2)}", Oled.Muted); Slider(halation, setHalation, valueRange = 0f..1f)
            if (hub.plan.isNotEmpty()) Line(hub.plan.take(240), Oled.Muted)
            if (hub.llmStatus.isNotEmpty()) Line("Modelo local: ${hub.llmStatus.take(240)}", Oled.Muted)
        }
    }
}

private fun LazyListScope.worldTab(
    w: WorldState, hub: HubState, voiceOn: Boolean, ambientOn: Boolean, vm: WorldViewModel,
    preset: TypePreset, setPreset: (Int) -> Unit, filmOn: Boolean, setFilm: (Boolean) -> Unit,
    grain: Float, setGrain: (Float) -> Unit, halation: Float, setHalation: (Float) -> Unit,
) {
    item { MundoSubNav(hub.mundoPanel, vm::setMundoPanel) }
    when (hub.mundoPanel) {
        MundoPanel.LABORATORIO -> { labPanel(hub, vm); return }
        MundoPanel.CIENCIA -> { sciencePanel(hub); return }
        MundoPanel.COGNICAO -> { cognitionPanel(w, hub, vm); return }
        MundoPanel.GRAFICOS -> {
            graphicsPanel(hub, vm)
            aestheticsSection(hub, preset, setPreset, filmOn, setFilm, grain, setGrain, halation, setHalation)
            return
        }
        else -> Unit
    }
    continentalSection(hub, vm)
    item {
        Section("Mapa 2D do mundo") {
            val l = hub.layers
            if (l == null) Line("Carregando o terreno…", Oled.Muted)
            else WorldMap(w, l, hub.observer) { x, y -> if (!hub.vigil) vm.cameraFree(x, y) }
            Line("Toque no mapa para mover a câmera observadora · círculo dourado = foco · ponto branco = câmera", Oled.Muted)
            Line("Biosfera sem população inicial · ${w.estruturas.ocas + w.estruturas.casas} estruturas humanas", Oled.Muted)
        }
    }
    item {
        Section("Vista 3D (Google Filament)") {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Chip(if (hub.gfx3dEnabled) "3D ligado" else "Ligar 3D", hub.gfx3dEnabled) { vm.setGraphics3d(!hub.gfx3dEnabled) }
            }
            if (hub.gfx3dBlocked) Line("O 3D foi desligado automaticamente porque o driver gráfico deste aparelho derrubou o app. Toque em \"Ligar 3D\" para tentar de novo.", Oled.Danger)
            if (hub.gfx3dEnabled) {
                Line(if (hub.graphics3dReady) "Arraste no 3D para orbitar · pinça para aproximar/afastar · ciclo dia/noite, céu, chuva e névoa seguem o clima do mundo." else "O 3D aparece no topo da tela.", Oled.Muted)
            } else if (!hub.gfx3dBlocked) Line("3D desligado: o mapa 2D mostra o mesmo mundo.", Oled.Muted)
        }
    }
    observerSection(w, hub, vm)
    item {
        Section("Tempo da simulação") {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Chip(if (hub.running) "Pausar" else "Continuar", !hub.running) { vm.togglePause() }
                Chip(if (voiceOn) "Voz ligada" else "Voz desligada", voiceOn) { vm.toggleVoice() }
                Chip(if (ambientOn) "Som ambiente ligado" else "Som ambiente", ambientOn) { vm.toggleAmbient() }
            }
            // escala logarítmica 1..3600 s simulados por s real
            val pos = (ln(hub.timeScale) / ln(3600.0)).toFloat()
            Line("×${f(hub.timeScale, 0)} (1 h simulada a cada ${f(3600.0 / hub.timeScale, 1)} s reais)", Oled.Muted)
            Slider(value = pos, onValueChange = { vm.setTimeScale(Math.pow(3600.0, it.toDouble())) })
        }
    }
    item {
        val c = w.clima
        Section("Clima") {
            Line("T ${f(c.tLocalC)} °C (média ${f(c.tMediaC)} °C) · UR ${f(100 * c.umidadeLocal, 0)}% · orvalho ${f(c.pontoOrvalhoC)} °C")
            Line("p ${f(c.pressaoHpa)} hPa · chuva ${f(c.precipLocalMmH, 2)} mm/h · pH ${f(c.phChuva, 2)} · vento ${f(c.ventoLocal)} m/s")
            Line("ENSO ${f(c.enso, 2)} · CO₂ ${f(c.co2ppm)} ppm · S₀ ${f(c.s0)} W/m²", Oled.Muted)
            w.eventos.forEach { e -> Line("• ${e.tipo} (${e.escala}) em (${f(e.x)}, ${f(e.y)}) há ${e.idadeH} h", Oled.Ember) }
        }
    }
    item {
        Section("Obras: ocas e casas") {
            Line("ocas ${w.estruturas.ocas} · casas ${w.estruturas.casas} · em obra ${w.estruturas.emConstrucao} · destruídas ${w.estruturas.destruidas}")
            w.estruturasLista.take(12).forEach { s ->
                Line("${s.tipo} #${s.id} · ${s.etapa} ${f(100 * s.progresso, 0)}% · integridade ${f(100 * s.integridade, 0)}% · ${f(s.tInternaC)} °C · R ${f(s.r, 2)} · ${s.ocupantes} moradores")
            }
        }
    }
    if (!hub.vigil) item {
        Section("Forçar evento perto da vila") {
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(EVENT_NAMES.size) { i -> Chip(EVENT_NAMES[i]) { vm.forceEvent(i) } }
            }
        }
    }
    item { Section("Histórico") { w.log.takeLast(12).reversed().forEach { Line(it, Oled.Muted) } } }
}

private val TERRAIN_COLORS = arrayOf(
    Color(0xFF0B2540), Color(0xFF1B4F7A), Color(0xFF2C6EA0), Color(0xFF2F4A36),
    Color(0xFF55633A), Color(0xFF4D5236), Color(0xFF4A4540), Color(0xFF3B1A1A),
)

@Composable
internal fun WorldMap(w: WorldState, l: MapLayers, obs: ObservadorState?, onTap: (Double, Double) -> Unit) {
    val n0 = l.side.coerceAtLeast(1)
    val tap by rememberUpdatedState(onTap)
    Canvas(Modifier.fillMaxWidth().aspectRatio(1f).pointerInput(n0) {
        detectTapGestures { p -> val cs = size.width.toFloat() / n0; tap((p.x / cs).toDouble(), (p.y / cs).toDouble()) }
    }) {
        val n = l.side
        val cs = size.width / n
        for (y in 0 until n) for (x in 0 until n) {
            val t = l.terrain(x, y).coerceIn(0, 7)
            var col = TERRAIN_COLORS[t]
            if (t >= 3) {
                val g = (l.biomass(x, y) / 30f).coerceIn(0f, 1f)
                col = Color(col.red * (1 - 0.5f * g), col.green * (1 - 0.15f * g) + 0.08f * g, col.blue * (1 - 0.5f * g))
            }
            drawRect(col, Offset(x * cs, y * cs), Size(cs + 0.5f, cs + 0.5f))
            val p = l.precipMmH(x, y)
            if (p > 0.2f) drawRect(Color(0.4f, 0.6f, 1f, (p / 10f).coerceIn(0.08f, 0.5f)), Offset(x * cs, y * cs), Size(cs, cs))
            if (l.fire(x, y) > 0f) drawRect(Color(1f, 0.45f, 0.1f, 0.95f), Offset(x * cs, y * cs), Size(cs, cs))
            when (l.structure(x, y)) {
                1 -> drawCircle(Color(0xFFF2B33D), cs * 0.33f, Offset((x + 0.5f) * cs, (y + 0.5f) * cs))
                2 -> drawRoundRect(Color(0xFFE2603A), Offset((x + 0.2f) * cs, (y + 0.2f) * cs), Size(cs * 0.6f, cs * 0.6f), CornerRadius(cs * 0.12f))
            }
        }
        for (e in w.eventos) drawCircle(Color(1f, 1f, 1f, 0.65f), ((e.raio + 0.5) * cs).toFloat(), Offset(((e.x + 0.5) * cs).toFloat(), ((e.y + 0.5) * cs).toFloat()), style = Stroke(2f))
        for (z in w.cidadaos) {
            val c = if (z.sexo == "F") Color(0xFFFF8CC6) else Color(0xFF8FDBFF)
            drawCircle(c, cs * 0.22f, Offset((z.x + 0.5f) * cs, (z.y + 0.5f) * cs))
            if (z.alerta != "nenhum") drawCircle(Color(0xFFFF6B5E), cs * 0.4f, Offset((z.x + 0.5f) * cs, (z.y + 0.5f) * cs), style = Stroke(1.5f))
        }
        drawObserver(obs, cs)
    }
}

// ---------------------------------------------------------------- Mundo continental
private fun LazyListScope.continentalSection(hub: HubState, vm: WorldViewModel) {
    item {
        val c = hub.continental
        Section("Mundo continental · 1.600 × 1.600 km") {
            Line("Ilha do tamanho do Japão (${if (c != null) String.format(Locale.ROOT, "%,.0f", c.areaKm2).replace(',', '.') else "378.000"} km²) em oceano contínuo. Viaje pelas regiões:", Oled.Muted)
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(com.girassol.world.RegiaoContinental.nomes.size) { i -> Chip(com.girassol.world.RegiaoContinental.nomes[i]) { vm.continentalGoto(i) } }
            }
            if (c == null) Line("Gerando a geografia continental…", Oled.Muted)
            else {
                Line("${c.bioma} · (${f(c.xKm, 1)}, ${f(c.yKm, 1)}) km · altitude ${f(c.altM, 0)} m · solo ${f(c.soloM, 0)} m")
                Line("${f(c.t2, 1)} °C · CAPE ${f(c.cape, 0)} J/kg · SRH ${f(c.srh, 0)} m²/s² · chuva ${f(c.chuva, 1)} mm/h · nuvens ${f(100 * c.nuvens, 0)}%", Oled.Muted)
                if (c.raiosPorMin > 0.05) Line("⚡ Relâmpagos: ${f(c.raiosPorMin, 1)} por minuto nas tempestades ao alcance da vista", Oled.Muted)
                Line("Perfil ${c.perfil}${if (hub.gpuRenderer.isNotEmpty()) " · ${hub.gpuRenderer.take(40)}" else ""} · ${c.nos} nós (${c.triangulos / 1000} mil triângulos) · ${c.arvores} árvores · ${c.folhas / 1000} mil folhas · ${c.grama / 1000} mil lâminas de grama · ${c.rochas} rochas", Oled.Muted)
            }
        }
    }
    item {
        val c = hub.continental
        Section("Eventos severos (mesoescala)") {
            if (c == null) Line("aguardando a meteorologia…", Oled.Muted)
            else {
                Line("Dia ${c.dia} · tornados ${c.tornados} · trombas d'água ${c.trombas} · furacões ${c.furacoes} · landfalls ${c.landfalls}", Oled.Sun)
                if (c.ativos.isEmpty()) Line("Nenhum evento severo ativo agora.", Oled.Muted)
                c.ativos.forEach { e ->
                    val extra = when {
                        e.tipo.startsWith("Furac") -> " · raio ${f(e.raioKm, 0)} km · olho ${f(e.olhoKm, 0)} km · ${f(e.pressaoHpa, 0)} hPa" + (if (e.mareM > 0) " · maré +${f(e.mareM, 1)} m · ondas ${f(e.ondasM, 1)} m" else "")
                        e.tipo.startsWith("Tromba") -> " · colar de spray ${f(e.sprayM, 0)} m" + (if (e.tornadica) " · tornádica" else "")
                        else -> " · CAPE ${f(e.cape, 0)} · SRH ${f(e.srh, 0)}" + (if (e.landfall) " · veio do mar" else "")
                    }
                    Line("• ${e.tipo} ${e.escala} · ${f(e.kmh, 0)} km/h$extra", Oled.Ember)
                }
                if (c.ativos.isNotEmpty()) Chip("Ir até o evento") { vm.continentalGoto(6) }
                c.historico.takeLast(5).reversed().forEach { e -> Line("◦ ${e.tipo} ${e.escala} · ${f(e.kmh, 0)} km/h", Oled.Muted) }
            }
        }
    }
}

// ---------------------------------------------------------------- Cidadãos
private fun LazyListScope.citizensTab(w: WorldState, vm: WorldViewModel) {
    if (w.cidadaos.isEmpty()) {
        item {
            Section("Mundo sem habitantes") {
                Line("Nenhum cidadão foi criado no início. Terreno, clima, mata e fauna evoluem sem uma sociedade humana.", Oled.Muted)
            }
        }
    } else items(w.cidadaos, key = Cidadao::id) { z ->
        Glass(Modifier.fillMaxWidth().clip(com.girassol.ui.theme.GlassShape).clickable { vm.openCitizen(z.id) }) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Text("${z.nome} · ${z.sexo}, ${f(z.idade, 0)} anos", style = MaterialTheme.typography.titleMedium)
                Line("${z.acao} · caça: ${z.caca} · casa: ${z.estagioCasa}", Oled.Muted)
                val tags = buildList {
                    if (z.mudo) add("MUDO · gestos/sinais/escrita"); if (z.surdo) add("SURDO · leitura visual/tátil · sem áudio")
                    if (z.gravida) add("grávida"); if (z.parceiro >= 0) add("${z.statusAfetivo} com #${z.parceiro}")
                    if (z.alerta != "nenhum") add("alerta: ${z.alerta}")
                }
                if (tags.isNotEmpty()) Line(tags.joinToString(" · "), Oled.Sky)
                Line("arma: ${z.arma} (q ${f(z.qualidadeArma, 2)}, dur ${f(z.durabilidadeArma, 2)}) · remédios ${z.remedios} · voz ${f(z.voz.f0, 0)} Hz", Oled.Muted)
                if (z.doencas.isNotEmpty() || z.sintomas.gravidade > 0.05) Line("${z.sintomas.resumo} · ${z.doencas.joinToString()}", Oled.Danger)
                Bar("fome", z.fome, Oled.Ember); Bar("sede", z.sede, Oled.Sky); Bar("humor", z.humor, Oled.Sun)
                Bar("saúde", z.saude, Oled.Leaf); Bar("imunidade", z.imunidade, Oled.Leaf); Bar("curiosidade", z.curiosidade)
                if (z.ferida > 0.01) Bar("ferida", z.ferida, Oled.Danger)
            }
        }
    }
}

@Composable
private fun CitizenDialog(d: CidadaoDetalhe, onClose: () -> Unit) {
    AlertDialog(
        onDismissRequest = onClose,
        containerColor = Oled.Ink,
        confirmButton = { TextButton(onClick = onClose) { Text("Fechar", color = Oled.Sun) } },
        title = { Text(d.nome, style = MaterialTheme.typography.headlineSmall) },
        text = {
            LazyColumn(verticalArrangement = Arrangement.spacedBy(4.dp), modifier = Modifier.height(420.dp)) {
                d.casa?.let { item { Line("casa: $it") } }
                item { Text("Homeostase", color = Oled.Sun, style = MaterialTheme.typography.titleSmall) }
                items(d.homeostase.entries.toList()) { (k, v) -> Line("$k: ${f(v, 2)}") }
                item { Text("Habilidades", color = Oled.Sun, style = MaterialTheme.typography.titleSmall) }
                items(d.habilidades.entries.toList()) { (k, v) -> Bar(k, v) }
                item { Text("Vínculos", color = Oled.Sun, style = MaterialTheme.typography.titleSmall) }
                items(d.vinculos) { v -> Line("${v.nome}: ${v.status} · afinidade ${f(v.afinidade, 2)} · confiança ${f(v.confianca, 2)} · atração ${f(v.atracao, 2)}") }
                if (d.infeccoes.isNotEmpty()) item { Text("Infecções", color = Oled.Danger, style = MaterialTheme.typography.titleSmall) }
                items(d.infeccoes) { i -> Line("${i.patogeno} (${i.estado}) · carga ${f(i.carga, 2)} · efetores ${f(i.efetores, 2)} · fármaco ${f(i.farmaco, 2)}") }
                item { Text("Remédios", color = Oled.Sun, style = MaterialTheme.typography.titleSmall) }
                items(d.remedios.entries.toList()) { (k, v) -> Line("$k: $v") }
                item { Text("Conhecimentos", color = Oled.Sun, style = MaterialTheme.typography.titleSmall) }
                item { Line(d.conhecimentos.joinToString(), Oled.Muted) }
                item { Text("Falas recentes", color = Oled.Sun, style = MaterialTheme.typography.titleSmall) }
                items(d.falas) { Line("“$it”", Oled.Muted) }
            }
        },
    )
}

// ---------------------------------------------------------------- Natureza
private fun LazyListScope.natureTab(w: WorldState) {
    item {
        Section("Mata nativa") {
            Line("biomassa ${f(w.mata.biomassaMedia, 2)} kg/m² · serrapilheira ${f(w.mata.serrapilheira, 2)} · ervas ${f(w.mata.ervas, 2)} · frutos ${f(w.mata.frutos, 2)}")
            Line("focos de incêndio: ${w.mata.focosIncendio}", if (w.mata.focosIncendio > 0) Oled.Ember else Oled.Muted)
        }
    }
    item {
        Section("Caça (detecção → rastreamento → abordagem → abate → processamento → transporte)") {
            Line("hoje: ${w.caca.sucessos}/${w.caca.tentativas} abates · ${f(w.caca.kcal, 0)} kcal · ${w.caca.etapasHoje} etapas")
            w.cidadaos.filter { it.caca != "nenhuma" }.forEach { Line("${it.nome}: ${it.caca}", Oled.Muted) }
            if (w.itensHoje.isNotEmpty()) Line("fabricados hoje: " + w.itensHoje.joinToString { it.item }, Oled.Muted)
        }
    }
    item {
        Section("Fauna e insetos (densidade média por célula)") {
            w.fauna.forEach { a ->
                Line("${a.grupo}: ${f(a.densidade, 3)}${if (a.zoonose > 0.001) " · zoonose ${f(100 * a.zoonose, 1)}%" else ""}")
            }
        }
    }
    item {
        Section("Eventos acumulados") {
            w.contagemEventos.entries.filter { it.value > 0 }.sortedByDescending { it.value }.forEach { (k, v) -> Line("$k: $v", Oled.Muted) }
        }
    }
}

// ---------------------------------------------------------------- Saúde
private fun LazyListScope.healthTab(w: WorldState) {
    item {
        Section("Patógenos (S / E / I / R)") {
            w.doencas.forEachIndexed { i, d ->
                val res = w.resistencia.getOrNull(i) ?: 0.0
                Line("${d.nome}: ${d.s} / ${d.e} / ${d.i} / ${d.r}${if (res > 0.001) " · resistência ${f(100 * res, 1)}%" else ""}", if (d.i > 0) Oled.Danger else Oled.Text)
            }
        }
    }
    item {
        Section("Sintomas e feridas") {
            val sick = w.cidadaos.filter { it.sintomas.gravidade > 0.05 || it.ferida > 0.01 }
            if (sick.isEmpty()) Line("ninguém doente ou ferido agora", Oled.Muted)
            sick.forEach { z ->
                Line("${z.nome}: ${z.sintomas.resumo} · febre ${f(z.sintomas.febre, 1)} · mobilidade ${f(100 * z.sintomas.mobilidade, 0)}%${if (z.ferida > 0.01) " · ferida ${f(100 * z.ferida, 0)}% (infecção ${f(100 * z.infeccaoFerida, 0)}%)" else ""}")
            }
        }
    }
    item {
        Section("Estoque de remédios da vila") {
            val tot = IntArray(REMEDY_NAMES.size)
            w.cidadaos.forEach { z -> z.estoqueRemedios.forEachIndexed { i, v -> if (i < tot.size) tot[i] += v } }
            REMEDY_NAMES.forEachIndexed { i, n -> Line("$n: ${tot[i]}") }
            Line("ervas coletadas: ${f(w.cidadaos.sumOf { it.ervasKg }, 2)} kg", Oled.Muted)
        }
    }
}

// ---------------------------------------------------------------- Diálogos
private fun LazyListScope.dialogsTab(w: WorldState) {
    item {
        val p = w.percepcao
        Section("Percepção acessível (hoje)") {
            Line("audição ${p.audicao} · visão ${p.visao} · tato ${p.tato} · voz ${p.voz} · LIBRAS ${p.libras} · perdidos ${p.perdidos}")
            val tot = p.total.coerceAtLeast(1)
            Bar("LIBRAS", p.libras.toDouble() / tot, Oled.Sky); Bar("tato", p.tato.toDouble() / tot, Oled.Leaf)
        }
    }
    item {
        Section("Vínculos") { w.relacoes.entries.sortedByDescending { it.value }.forEach { (k, v) -> Line("$k: $v") } }
    }
    item { Text("Conversas", style = MaterialTheme.typography.titleMedium, color = Oled.Sun) }
    if (w.conversas.isEmpty()) item { Line("Ninguém conversou ainda. As falas aparecem aqui (com voz PT-BR ou em LIBRAS) quando houver cidadãos próximos.", Oled.Muted) }
    items(w.conversas.reversed()) { l ->
        val speaker = w.cidadaoPorId[l.falante]
        val listener = w.cidadaoPorId[l.ouvinte]
        val sp = speaker?.nome ?: "#${l.falante}"
        val li = listener?.nome ?: "#${l.ouvinte}"
        val channel = when {
            speaker?.mudo == true -> "GESTOS · SINAIS · ESCRITA · SEM ÁUDIO"
            listener?.surdo == true -> "VISUAL · PROXIMIDADE · CONTATO · SEM ÁUDIO"
            l.libras -> "LIBRAS · VISUAL"
            else -> "VOZ PT-BR · LEGENDA"
        }
        val visualOnly = speaker?.mudo == true || listener?.surdo == true || l.libras
        Glass(Modifier.fillMaxWidth(), tint = if (visualOnly) Oled.Sky else Color.White) {
            Column(Modifier.padding(12.dp)) {
                Text("$sp → $li · $channel${if (l.llm) " · LLM" else ""} · ${l.tema}", style = MaterialTheme.typography.labelSmall, color = if (visualOnly) Oled.Sky else Oled.Muted)
                Spacer(Modifier.height(2.dp))
                Text(l.texto, style = MaterialTheme.typography.bodyMedium, maxLines = 4, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

@Suppress("unused")
private fun pct(v: Double) = (v * 100).roundToInt()
