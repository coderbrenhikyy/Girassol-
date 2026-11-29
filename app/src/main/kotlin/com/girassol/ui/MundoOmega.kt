// Projeto Girassol v3.1.0 — MundoOmega.kt (Lote 3)
// Ferramentas do GiraV10OmegaEngine dentro da ABA MUNDO: câmera observadora e Vigília Silenciosa (Visão),
// microscópio óptico/eletrônico com lâminas de água, solo, sangue e tecido (Laboratório), GiraStrata,
// Rothermel, Gompertz–Makeham, coevolução, economia termodinâmica de Leontief, marcos e justiça
// restaurativa (Ciência), laço semântico/memória/ToM/dialetos/Tsetlin/ensaios duplo-cegos e pose FABRIK
// (Cognição) e plano gráfico adaptativo + biosfera térmica MB-v1.0 + TLV/CRC32 (Gráficos).
// Regra do projeto: nenhuma destas ferramentas existe no GiraOS (Lote 4), que é só o sistema operacional virtual.
package com.girassol.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.dp
import com.girassol.core.HubState
import com.girassol.core.MundoPanel
import com.girassol.ui.theme.Glass
import com.girassol.ui.theme.Oled
import com.girassol.world.MicroscopioState
import com.girassol.world.ObservadorState
import com.girassol.world.PoseState
import com.girassol.world.TipoOrganismo
import com.girassol.world.WorldState
import com.girassol.world.WorldViewModel
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.min
import kotlin.math.sin

val SAMPLE_TYPES = listOf("Água", "Solo", "Sangue", "Tecido")
val MAGNIFICATIONS = listOf(40.0, 100.0, 400.0, 1000.0, 5000.0, 50000.0)

@Composable
internal fun MundoSubNav(selected: Int, onSelect: (Int) -> Unit) {
    LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        items(MundoPanel.nomes.size) { i -> Chip(MundoPanel.nomes[i], i == selected) { onSelect(i) } }
    }
}

// ---------------------------------------------------------------- Visão: câmera observadora + Vigília
internal fun LazyListScope.observerSection(w: WorldState, hub: HubState, vm: WorldViewModel) {
    item {
        val o = hub.observer
        Section(if (hub.vigil) "Vigília Silenciosa (somente leitura)" else "Câmera observadora") {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Chip(if (hub.vigil) "Encerrar vigília" else "Vigília Silenciosa", hub.vigil) { vm.toggleVigil() }
                if (!hub.vigil) {
                    Chip("Livre", o?.mode == "Livre") { vm.cameraFree(o?.x ?: (w.grade / 2.0), o?.y ?: (w.grade / 2.0)) }
                    w.cidadaos.firstOrNull()?.let { z -> Chip("Seguir ${z.nome}", o?.mode == "Seguir") { vm.cameraFollow(z.id) } }
                }
            }
            if (o == null) Line("aguardando a câmera...", Oled.Muted)
            else {
                Line("${o.mode} · posição (${f(o.x)}, ${f(o.y)}) · altura ${f(o.h)} · alcance ${f(o.viewDistance, 0)} células")
                if (o.focus.isNotEmpty()) Line("foco: ${o.focus} · há ${f(o.dwellS, 0)} s", Oled.Sun)
                if (hub.vigil) Line("Na vigília a câmera escolhe sozinha o que observar (saliência) e todas as manipulações ficam desativadas.", Oled.Muted)
                o.salience.take(5).forEach { s -> Line("• ${s.label} — saliência ${f(s.score, 2)}", Oled.Muted) }
                if (o.liminal.isNotEmpty()) Line("Estruturas liminares:", Oled.Sky)
                o.liminal.take(4).forEach { l -> Line("• ${l.kind}: ${l.note} (${f(l.x, 0)}, ${f(l.y, 0)}) · ${f(l.intensity, 2)}", Oled.Muted) }
            }
        }
    }
}

/** Sobreposição do observador no mapa: retângulo visível, foco e estruturas liminares. */
internal fun DrawScope.drawObserver(o: ObservadorState?, cs: Float) {
    if (o == null) return
    if (o.visible.size == 4) {
        val x0 = o.visible[0].toFloat(); val y0 = o.visible[1].toFloat()
        val x1 = o.visible[2].toFloat(); val y1 = o.visible[3].toFloat()
        drawRect(Color(0x66F2B33D), Offset(x0 * cs, y0 * cs), Size((x1 - x0) * cs, (y1 - y0) * cs), style = Stroke(1.5f))
    }
    for (l in o.liminal.take(8)) drawCircle(Color(0.49f, 0.71f, 0.91f, (0.25 + 0.5 * l.intensity).toFloat().coerceIn(0f, 1f)), cs * 0.6f,
        Offset(((l.x + 0.5) * cs).toFloat(), ((l.y + 0.5) * cs).toFloat()), style = Stroke(1.2f))
    drawCircle(Oled.Sun, cs * 0.9f, Offset(((o.targetX + 0.5) * cs).toFloat(), ((o.targetY + 0.5) * cs).toFloat()), style = Stroke(2f))
    drawCircle(Color.White, cs * 0.25f, Offset(((o.x + 0.5) * cs).toFloat(), ((o.y + 0.5) * cs).toFloat()))
}

// ---------------------------------------------------------------- Laboratório microscópico
internal fun LazyListScope.labPanel(hub: HubState, vm: WorldViewModel) {
    val m = hub.microscope
    item {
        Section("Laboratório microscópico") {
            Line("Lâmina coletada no ponto da câmera ou do cidadão em foco. Acima de 2000× usa microscópio eletrônico.", Oled.Muted)
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(SAMPLE_TYPES.size) { i -> Chip(SAMPLE_TYPES[i], m?.type == SAMPLE_TYPES[i]) { vm.sampleMicroscope(i, m?.magnification ?: 400.0) } }
            }
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(MAGNIFICATIONS.size) { i ->
                    val mag = MAGNIFICATIONS[i]
                    Chip("${f(mag, 0)}×", m != null && kotlin.math.abs(m.magnification - mag) < 0.5) {
                        vm.sampleMicroscope(SAMPLE_TYPES.indexOf(m?.type ?: "Água").coerceAtLeast(0), mag)
                    }
                }
            }
            if (m != null) Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Chip(if (hub.microscopeRunning) "Pausar lâmina" else "Animar lâmina", !hub.microscopeRunning) { vm.toggleMicroscope() }
            }
        }
    }
    if (m == null) {
        item { Section("Lâmina vazia") { Line("Escolha Água, Solo, Sangue ou Tecido para coletar uma amostra.", Oled.Muted) } }
        return
    }
    item { Glass(Modifier.fillMaxWidth()) { MicroscopeField(m) } }
    item {
        Section("${m.medium} · ${f(m.magnification, 0)}×") {
            Line("campo ${f(m.fieldUm, 1)} µm · resolução ${f(m.resolutionUm, 3)} µm (Rayleigh 0,61 λ/NA) · ${if (m.electron) "MET" else "óptico"} · t ${f(m.timeS, 1)} s")
            if (m.citizen > 0) Line("amostra do cidadão #${m.citizen} · hemácias infectadas ${m.infectedRbc}", if (m.infectedRbc > 0) Oled.Danger else Oled.Muted)
            m.kinds.forEach { k ->
                val c = organismColor(k)
                Line("${k.label}: ${k.count}${if (k.belowResolution > 0) " (${k.belowResolution} abaixo da resolução)" else ""} · ${f(k.lengthUm, 2)}×${f(k.widthUm, 2)} µm${if (k.gram != ".") " · Gram ${k.gram}" else ""}", c)
                Line("   ${k.note}", Oled.Muted)
            }
        }
    }
}

private fun organismColor(k: TipoOrganismo?): Color = when {
    k == null -> Oled.Muted
    k.shape == "hemacia" -> Color(0xFFD94A4A)
    k.shape == "plaqueta" -> Color(0xFFE6A1C0)
    k.shape == "leucocito" -> Color(0xFFB9A6FF)
    k.pathogen >= 0 -> Oled.Danger
    k.gram == "+" -> Color(0xFF9B7BFF)
    k.gram == "-" -> Color(0xFFFF7FA8)
    k.shape == "diatomacea" -> Color(0xFFC7D98A)
    else -> Oled.Leaf
}

@Composable
private fun MicroscopeField(m: MicroscopioState) {
    Canvas(Modifier.fillMaxWidth().aspectRatio(1f)) {
        val r = min(size.width, size.height) / 2f
        val center = Offset(size.width / 2f, size.height / 2f)
        // campo circular claro (óptico) ou escuro (MET/campo escuro)
        drawCircle(if (m.electron) Color(0xFF15161A) else Color(0xFF2A2620), r, center)
        val pxPerUm = (2f * r / m.fieldUm.toFloat().coerceAtLeast(1e-3f))
        val minPx = 1.5f
        val res = m.resolutionUm.toFloat()
        for (o in m.org) {
            val k = m.kindById[o.kind]
            val p = Offset(center.x + o.x * pxPerUm, center.y + o.y * pxPerUm)
            if ((p - center).getDistance() > r) continue
            val c = organismColor(k)
            val len = ((k?.lengthUm ?: 1.0).toFloat() * pxPerUm).coerceAtLeast(minPx)
            val wid = ((k?.widthUm ?: 1.0).toFloat() * pxPerUm).coerceAtLeast(minPx)
            if (k != null && k.lengthUm.toFloat() < res) {   // abaixo do limite de difração: borrão
                drawCircle(c.copy(alpha = 0.35f), minPx * 1.5f, p); continue
            }
            val dx = cos(o.angle) * len / 2f; val dy = sin(o.angle) * len / 2f
            when (k?.shape) {
                "hemacia" -> { drawCircle(c, len / 2f, p); drawCircle(Color(0xFFF08A7A), len / 5f, p)
                    if (o.infected) drawCircle(Color(0xFF6A3FD0), len / 6f, Offset(p.x + len / 6f, p.y), style = Stroke(1.5f)) }
                "leucocito" -> { drawCircle(c.copy(alpha = 0.6f), len / 2f, p); drawCircle(Color(0xFF5B3FB0), len / 6f, Offset(p.x - len / 8f, p.y)); drawCircle(Color(0xFF5B3FB0), len / 6f, Offset(p.x + len / 8f, p.y + len / 10f)) }
                "anel" -> drawCircle(c, len / 2f, p, style = Stroke((len / 5f).coerceAtLeast(1f)))
                "ovo" -> { drawOval(c.copy(alpha = 0.8f), Offset(p.x - len / 2f, p.y - wid / 2f), Size(len, wid)); drawOval(Color(0x88000000), Offset(p.x - len / 2f, p.y - wid / 2f), Size(len, wid), style = Stroke(2f)) }
                "ameba", "plaqueta", "coco" -> drawCircle(c, len / 2f, p)
                "espiroqueta", "tripanossomo", "cercaria", "hifa" -> drawWavy(p, o.angle, len, wid, c)
                "virion", "virion_bala" -> { drawCircle(c, len / 2f, p); if (m.electron) drawCircle(c.copy(alpha = 0.4f), len / 1.4f, p, style = Stroke(1f)) }
                else -> drawLine(c, Offset(p.x - dx, p.y - dy), Offset(p.x + dx, p.y + dy), strokeWidth = wid, cap = StrokeCap.Round)
            }
        }
        // vinheta e retículo da ocular
        drawCircle(Color(0xFF000000), r, center, style = Stroke(r * 0.06f))
        drawLine(Color(0x33FFFFFF), Offset(center.x - r * 0.1f, center.y), Offset(center.x + r * 0.1f, center.y), 1f)
        drawLine(Color(0x33FFFFFF), Offset(center.x, center.y - r * 0.1f), Offset(center.x, center.y + r * 0.1f), 1f)
        // barra de escala: 10% do campo
        val barUm = niceScale(m.fieldUm * 0.2)
        val barPx = (barUm * pxPerUm).toFloat()
        drawLine(Color.White, Offset(center.x + r * 0.45f, center.y + r * 0.8f), Offset(center.x + r * 0.45f + barPx, center.y + r * 0.8f), 3f)
    }
}

private fun niceScale(v: Double): Double {
    if (!(v > 0)) return 1.0
    val p = Math.pow(10.0, kotlin.math.floor(kotlin.math.log10(v)))
    val m = v / p
    return p * when { m >= 5 -> 5.0; m >= 2 -> 2.0; else -> 1.0 }
}

private fun DrawScope.drawWavy(p: Offset, angle: Float, len: Float, wid: Float, c: Color) {
    val ux = cos(angle); val uy = sin(angle)
    val nx = -uy; val ny = ux
    val steps = 14
    var prev = Offset(p.x - ux * len / 2f, p.y - uy * len / 2f)
    for (i in 1..steps) {
        val t = i / steps.toFloat() - 0.5f
        val a = sin(t * 4f * Math.PI.toFloat()) * (wid * 1.5f + len * 0.06f)
        val q = Offset(p.x + ux * t * len + nx * a, p.y + uy * t * len + ny * a)
        drawLine(c, prev, q, strokeWidth = wid.coerceAtLeast(1f), cap = StrokeCap.Round)
        prev = q
    }
}

// ---------------------------------------------------------------- Ciência (V1–V10 Omega)
internal fun LazyListScope.sciencePanel(hub: HubState) {
    val o = hub.omega
    if (o == null) { item { Section("Ciência") { Line("calculando o GiraV10OmegaEngine...", Oled.Muted) } }; return }
    item {
        val s = o.strata
        Section("GiraStrata: solo, aquífero e bacias") {
            Line("armazenamento ${f(s.storageM, 1)} m·célula · lençol freático médio ${f(s.meanWaterTableM, 2)} m · ${s.basins} bacias")
            Line("chuva ${f(s.precipM, 3)} m · ET ${f(s.etM, 3)} m · exportação ${f(s.exportM, 3)} m · vazão máx ${f(s.maxDischargeM3s, 1)} m³/s")
            Line("resíduo de massa ${String.format(java.util.Locale.ROOT, "%.2e", s.massResidualM)} m (T16: conservação exata)", if (kotlin.math.abs(s.massResidualM) < 1e-6) Oled.Leaf else Oled.Danger)
            Line("sedimento: destacado ${f(s.sedimentDetachedKg, 2)} kg · depositado ${f(s.sedimentDepositedKg, 2)} kg · exportado ${f(s.sedimentExportKg, 2)} kg", Oled.Muted)
        }
    }
    item {
        val fi = o.fire
        Section("Fogo (Rothermel 1972)") {
            Line("células queimando ${fi.burningCells} · ROS máx ${f(fi.maxRosMMin, 2)} m/min · Byram ${f(fi.maxByramKwM, 0)} kW/m · chama ${f(fi.meanFlameM, 2)} m",
                if (fi.burningCells > 0) Oled.Ember else Oled.Text)
            Line("queimado hoje ${f(fi.burnedHaToday, 2)} ha · telhados de ocas/casas atingidos ${fi.roofIgnitions}", Oled.Muted)
        }
    }
    item {
        val d = o.demography
        Section("Demografia (Gompertz–Makeham)") {
            Line("μ(x) = λ + α·e^{βx} · λ ${f(d.lambda, 4)} · α ${String.format(java.util.Locale.ROOT, "%.2e", d.alpha)} · β ${f(d.beta, 4)}")
            Line("MRDT ${f(d.mrdtYears, 1)} anos · e₀ ${f(d.e0, 1)} · e₂₀ ${f(d.e20, 1)} · ${d.observations} observações · ${d.deaths} mortes", Oled.Muted)
            HazardCurve(d.lambda, d.alpha, d.beta)
        }
    }
    item {
        val c = o.coevolution
        Section("Coevolução multiespécie (${c.days} dias)") {
            c.pathogens.forEach { p ->
                Bar(p.name.substringBefore(" ("), p.virulence, Oled.Danger)
                Line("   virulência ${f(p.virulence, 3)} → ótimo ${f(p.optimal, 3)} · resistência ${f(p.hostResistance, 3)}", Oled.Muted)
            }
            Line("presa: vigilância ${f(c.preyVigilance, 3)} × caçador: habilidade ${f(c.hunterSkill, 3)}")
            Line("flor: profundidade ${f(c.flowerDepth, 3)} × polinizador: língua ${f(c.pollinatorTongue, 3)}", Oled.Muted)
        }
    }
    item {
        val e = o.economy
        Section("Economia termodinâmica (Leontief)") {
            Line("${if (e.solved) "resolvida" else "sem solução"} · ρ(A) ≤ ${f(e.rhoBound, 3)} · metabolismo ${f(e.metabolicMJDay, 1)} MJ/dia · eficiência ${f(100 * e.deliveryEfficiency, 1)}%")
            Line("entropia ${f(e.entropyJPerKDay, 0)} J/K/dia · produção acumulada ${f(e.cumulativeOutputMJ, 1)} MJ", Oled.Muted)
            val maxOut = e.sectors.maxOfOrNull { it.output }?.coerceAtLeast(1e-9) ?: 1.0
            e.sectors.forEach { s ->
                Bar(s.name, s.output / maxOut, Oled.Sun)
                Line("   demanda ${f(s.demand, 2)} · produção ${f(s.output, 2)} · energia incorporada ${f(s.embodied, 3)} MJ/u", Oled.Muted)
            }
        }
    }
    item {
        Section("Marcos de descoberta") {
            o.milestones.forEach { m -> Line("${if (m.alcancado) "✓" else "·"} ${m.name}${if (m.alcancado) " — tick ${m.tick}" else ""}", if (m.alcancado) Oled.Leaf else Oled.Muted) }
        }
    }
    item {
        val j = o.justice
        Section("Justiça restaurativa") {
            Line("casos abertos ${j.open} · encerrados ${j.closed} · reincidência ${j.recidivism}")
            j.recent.forEach { c -> Line("#${c.id}: #${c.offender} → #${c.victim} · ${c.stage} · reparação ${f(c.reparationKcal, 0)} kcal${if (c.recidivism) " · reincidente" else ""}", Oled.Muted) }
        }
    }
}

@Composable
private fun HazardCurve(lambda: Double, alpha: Double, beta: Double) {
    Canvas(Modifier.fillMaxWidth().height(90.dp)) {
        val maxAge = 100.0
        val maxMu = (lambda + alpha * exp(beta * maxAge)).coerceAtLeast(1e-6)
        val steps = 50
        var prev: Offset? = null
        for (i in 0..steps) {
            val x = maxAge * i / steps
            val mu = lambda + alpha * exp(beta * x)
            // escala logarítmica em μ para mostrar a reta de Gompertz
            val ly = (kotlin.math.ln(mu.coerceAtLeast(1e-6)) - kotlin.math.ln(1e-6)) / (kotlin.math.ln(maxMu) - kotlin.math.ln(1e-6))
            val q = Offset((size.width * i / steps), (size.height * (1.0 - ly)).toFloat().coerceIn(0f, size.height))
            prev?.let { drawLine(Oled.Ember, it, q, 2f) }
            prev = q
        }
        drawLine(Color(0x33FFFFFF), Offset(0f, size.height - 1f), Offset(size.width, size.height - 1f), 1f)
    }
}

// ---------------------------------------------------------------- Cognição
internal fun LazyListScope.cognitionPanel(w: WorldState, hub: HubState, vm: WorldViewModel) {
    item {
        Section("Cidadão em foco") {
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(w.cidadaos.take(30)) { z ->
                    val sel = hub.cognitionCitizen == z.id || (hub.cognitionCitizen == 0 && z.id == w.cidadaos.firstOrNull()?.id)
                    Chip(z.nome, sel) { vm.setCognitionCitizen(z.id) }
                }
            }
        }
    }
    val o = hub.omega
    if (o != null) item {
        val c = o.cognition
        Section("Laço semântico (grs_semantic_loop)") {
            Line("pensamentos ${c.thoughts} (LLM ${c.llmThoughts}, rejeitados pela gramática GBNF ${c.grammarRejects}) · episódios ${c.episodes} · sonhos ${c.dreams}")
            Line("crenças falsas (ToM 2ª ordem) ${c.falseBeliefs} · distância dialetal ${f(c.dialectDistance, 3)} · Tsetlin ${f(100 * c.tsetlinAccuracy, 1)}%", Oled.Muted)
            Line("ensaios duplo-cegos: aceitos ${c.trialsAccepted} · rejeitados ${c.trialsRejected}", Oled.Muted)
        }
    }
    val cg = hub.cognition
    if (cg == null) { item { Section("Mente") { Line("lendo memória episódica...", Oled.Muted) } }; return }
    item {
        Section("Pensamentos recentes") {
            if (cg.recentThoughts.isEmpty()) Line("nenhum pensamento registrado ainda", Oled.Muted)
            cg.recentThoughts.takeLast(8).reversed().forEach { t ->
                Line("${t.name} (${t.intention}${if (t.llm) ", LLM" else ""}, grupo ${t.group}): “${t.text}”")
            }
        }
    }
    item {
        Section("Memória episódica (importância × retenção)") {
            cg.memory.take(10).forEach { m ->
                Bar(m.kind, m.importance * m.retention, Oled.Sky)
                Line("   tick ${m.tick} · ${m.text}", Oled.Muted)
            }
            Line("esquecidos na consolidação ${cg.forgotten} · sonhos ${cg.dreams} · crenças ToM ${cg.tomBeliefs}", Oled.Muted)
        }
    }
    item {
        Section("Dialetos emergentes (base PT-BR)") {
            cg.dialects.forEach { d -> Line("grupo ${d.group}: água → ${d.agua} · noite → ${d.noite} · mestre → ${d.mestre} · olhar → ${d.olhar}") }
        }
    }
    item {
        Section("Regras Tsetlin (previsão do tempo pelos cidadãos)") {
            cg.tsetlinRules.take(4).forEach { Line("• $it", Oled.Muted) }
        }
    }
    if (cg.trials.isNotEmpty()) item {
        Section("Ensaios de remédio duplo-cegos") {
            cg.trials.forEach { t ->
                Line("${t.pathogen} × remédio ${REMEDY_NAMES.getOrElse(t.remedy) { "#${t.remedy}" }}: ${t.verdict} · tratados ${t.nT} / controle ${t.nC} · IC [${f(t.lb, 3)}, ${f(t.ub, 3)}] · lacrados ${t.sealed}",
                    when (t.verdict) { "aceita" -> Oled.Leaf; "rejeitada" -> Oled.Danger; else -> Oled.Muted })
            }
        }
    }
    hub.pose?.let { p -> item { Section("Pose FABRIK: ${p.action}") { PoseView(p) } } }
}

@Composable
private fun PoseView(p: PoseState) {
    Canvas(Modifier.fillMaxWidth().height(160.dp)) {
        val s = size.height / 1.9f
        val ox = size.width / 2f
        val oy = size.height - 6f
        for ((name, pts) in p.chains) {
            val c = when { name.startsWith("braco") -> Oled.Sky; name.startsWith("perna") -> Oled.Leaf; else -> Oled.Sun }
            for (i in 1 until pts.size) {
                val a = pts[i - 1]; val b = pts[i]
                drawLine(c, Offset(ox + a.first * s, oy - a.second * s), Offset(ox + b.first * s, oy - b.second * s), 4f, cap = StrokeCap.Round)
            }
            pts.forEach { q -> drawCircle(Color.White, 3f, Offset(ox + q.first * s, oy - q.second * s)) }
        }
    }
}

// ---------------------------------------------------------------- Gráficos adaptativos + MB-v1.0
internal fun LazyListScope.graphicsPanel(hub: HubState, vm: WorldViewModel) {
    item {
        val g = hub.graphics
        Section("Plano gráfico adaptativo") {
            if (g == null) Line("detectando RAM, SoC e status térmico...", Oled.Muted)
            else {
                Line("faixa ${g.tier} (${f(g.ramGb, 1)} GB, sem teto de 4 GB) · ${g.soc} · ${g.vendor}/${g.gpu} · classe ${g.perfClass}${if (g.vulkan) " · Vulkan" else ""}")
                Line("render ${f(100 * g.renderScale, 0)}% → ${g.upscaler}${if (g.frameGen) " + GiraFrameGen" else ""} · alvo ${g.targetFps} fps", Oled.Sun)
                Line("visão ${f(g.viewDistance, 0)} células · partículas ${g.particles} · vegetação ${f(100 * g.vegetation, 0)}% · sombras ${g.shadowMap}px · MSAA ${g.msaa}× · luzes ${g.maxLights} · texturas ${g.textureMB} MB")
                Line("película: bloom ${f(g.bloom, 2)} · halation ${f(g.halation, 2)} · grão ${f(g.grain, 2)} · status térmico ${g.thermalStatus} · Filament ${if (g.filament) "ativo" else "não compilado (Canvas)"}", Oled.Muted)
            }
        }
    }
    item {
        val t = hub.thermal
        val r = hub.reading
        Section("Biosfera térmica MB-v1.0") {
            if (r != null) Line("bateria ${f(r.batteryC, 1)} °C · SoC estimado ${f(r.socC, 1)} °C · ${f(r.powerW, 2)} W · carga ${f(r.batteryPct, 0)}%${if (r.charging) " (carregando)" else ""}${if (r.batterySaver) " · economia" else ""}")
            if (t == null) Line("sem amostra térmica ainda", Oled.Muted)
            else {
                Bar("fidelidade", t.fidelity / 4.0, if (t.fidelity >= 3) Oled.Leaf else Oled.Ember)
                Line("folga ${f(t.headroomC, 1)} °C · potência permitida ${f(t.allowedPowerW, 2)} W (T21) · até ${t.maxTicksPerFrame} ticks/quadro")
                Line("cognição a cada ${t.cognitionEveryTicks} tick(s) · LLM ${if (t.llmAllowed) "permitido (${f(t.llmTokensPerSecond, 0)} tok/s)" else "suspenso"} · microscópio ≤ ${t.microscopeMaxOrganisms} · áudio ${t.audioSampleRate} Hz", Oled.Muted)
            }
            hub.omega?.biosphere?.let { b -> Line("LoRAs avaliados ${b.loraEvaluations} · promovidos ${b.loraPromoted} (Hoeffding + teto KL + tamanho + latência + energia)", Oled.Muted) }
        }
    }
    item {
        Section("Estado binário determinístico (TLV + CRC32)") {
            Line("tamanho do último estado: ${if (hub.tlvBytes > 0) "${hub.tlvBytes} bytes" else "—"} · complementa o SQLite WAL", Oled.Muted)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Chip("Gravar girassol.tlv") { vm.saveTlv() }
                Chip("Restaurar checkpoint") { vm.loadTlv() }
            }
            hub.tlvMessage?.let { Line(it, Oled.Sun) }
        }
    }
}
