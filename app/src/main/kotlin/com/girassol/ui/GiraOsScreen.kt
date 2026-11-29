package com.girassol.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import android.app.ActivityManager
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import com.girassol.core.NativeBridge
import com.girassol.ui.theme.Oled
import com.girassol.world.WorldState
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File

private enum class GiraOsPane(val label: String) {
    TERMINAL("Terminal"), FILES("Arquivos"), IDE("IDE"), BROWSER("Navegador"), CODEC("Codec"), PACKAGES("ZIP"), SYSTEM("Sistema")
}

@Composable
internal fun GiraOsScreen(world: WorldState?) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val root = remember(context) { File(context.filesDir, "giraos").absolutePath }
    var ready by remember { mutableStateOf(false) }
    var status by remember { mutableStateOf("Inicializando sandbox local…") }
    var pane by rememberSaveable { mutableIntStateOf(0) }
    var command by rememberSaveable { mutableStateOf("help") }
    var terminalOutput by remember { mutableStateOf("GiraOS — terminal virtual determinístico\n") }
    var filePath by rememberSaveable { mutableStateOf("workspace/notes.md") }
    var fileContent by rememberSaveable { mutableStateOf("# Notas locais\n\nEste arquivo pertence ao GirassolVFS.\n") }
    var fileListing by remember { mutableStateOf("") }
    var idePath by rememberSaveable { mutableStateOf("workspace/main.cpp") }
    var ideLanguage by rememberSaveable { mutableIntStateOf(2) }
    var ideSource by rememberSaveable { mutableStateOf("#include <iostream>\nint main() { return 0; }\n") }
    var ideResult by remember { mutableStateOf("Validação estrutural disponível offline.") }
    var browserUri by rememberSaveable { mutableStateOf("gira://docs/Inicio.md") }
    var browserPage by remember { mutableStateOf("As páginas locais são abertas diretamente pelo VFS.") }
    var zipResult by remember { mutableStateOf("Pacotes passam por validação de manifesto, caminho e CRC32.") }
    var systemStatus by remember { mutableStateOf("") }
    var codecSource by rememberSaveable { mutableStateOf("workspace/notes.md") }
    var codecDestination by rememberSaveable { mutableStateOf("workspace/notes.gtlv") }
    var codecFormat by rememberSaveable { mutableIntStateOf(2) }
    var codecReport by remember { mutableStateOf("") }
    var thermalInput by rememberSaveable { mutableStateOf("25.0") }
    var stateCorrupt by rememberSaveable { mutableStateOf(false) }
    var moduleFailure by rememberSaveable { mutableStateOf(false) }
    var triggerReport by remember { mutableStateOf("Sem avaliações registradas nesta sessão.") }

    fun refreshStatus() {
        systemStatus = runCatching { NativeBridge.nativeGiraOsStatus(root).orEmpty() }
            .getOrElse { "Falha ao consultar GiraOS: " + (it.message ?: "erro") }
        status = if (systemStatus.startsWith("GiraOS")) "Sandbox pronto · offline-first" else systemStatus
    }

    LaunchedEffect(root) {
        ready = runCatching { NativeBridge.loaded && NativeBridge.nativeGiraOsInit(root) }.getOrDefault(false)
        if (ready) refreshStatus()
        else status = "Biblioteca nativa indisponível: " + (NativeBridge.loadError ?: "falha ao inicializar")
    }

    val zipPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null && ready) {
            scope.launch {
                zipResult = "Importando pacote para o sandbox…"
                val result = withContext(Dispatchers.IO) {
                    runCatching {
                        val bytes = context.contentResolver.openInputStream(uri)?.use { input ->
                            val output = ByteArrayOutputStream()
                            val chunk = ByteArray(64 * 1024)
                            var total = 0
                            while (true) {
                                val count = input.read(chunk)
                                if (count < 0) break
                                total += count
                                require(total <= 256 * 1024 * 1024) { "ZIP excede 256 MiB" }
                                output.write(chunk, 0, count)
                            }
                            output.toByteArray()
                        } ?: error("Não foi possível abrir o arquivo selecionado")
                        check(NativeBridge.nativeGiraOsWriteBytes(root, "inbox/imported.zip", bytes)) {
                            "Não foi possível gravar o pacote no VFS"
                        }
                        NativeBridge.nativeGiraOsInstallZip(root, "inbox/imported.zip")
                            ?: error("Instalação não retornou identificador")
                    }
                }
                zipResult = result.fold(
                    onSuccess = { "Pacote instalado: " + it + "\nDestino: apps/" + it },
                    onFailure = { "Instalação recusada: " + (it.message ?: "erro") }
                )
                refreshStatus()
            }
        }
    }

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(bottom = 92.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Column(verticalArrangement = Arrangement.spacedBy(3.dp)) {
            Text("GiraOS", style = MaterialTheme.typography.displaySmall, color = Oled.Sun)
            Text("Sistema virtual · sandbox local · sem acesso à rede", style = MaterialTheme.typography.labelMedium, color = Oled.Muted)
            Text(status, style = MaterialTheme.typography.labelSmall, color = if (ready) Oled.Leaf else Oled.Danger)
        }
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
            GiraOsPane.entries.forEachIndexed { index, item ->
                Chip(item.label, pane == index) { pane = index }
            }
        }
        if (!ready) {
            Section("Inicialização") {
                Line("O GiraOS depende da biblioteca C++ nativa do aplicativo. A simulação do Mundo permanece separada.")
            }
        } else when (GiraOsPane.entries[pane]) {
            GiraOsPane.TERMINAL -> Section("GirassolShell") {
                Line("Comandos virtuais: help, pwd, ls, cd, cat, echo, write, mkdir, rm, stat, ps, mem, diag e snapshot.")
                OutlinedTextField(command, { command = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("Comando") })
                Button(onClick = {
                    val result = runCatching { NativeBridge.nativeGiraOsCommand(root, command).orEmpty() }
                        .getOrElse { "Exceção JNI: " + (it.message ?: "erro") }
                    terminalOutput = (terminalOutput + "\n$ " + command + "\n" + result).takeLast(12000)
                }) { Text("Executar no shell virtual") }
                Text(terminalOutput, color = Oled.Text, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
            }
            GiraOsPane.FILES -> Section("GirassolVFS") {
                OutlinedTextField(filePath, { filePath = it }, Modifier.fillMaxWidth(), label = { Text("Caminho no sandbox") })
                OutlinedTextField(fileContent, { fileContent = it }, Modifier.fillMaxWidth().heightIn(min = 120.dp), label = { Text("Conteúdo UTF-8") })
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(onClick = {
                        val result = runCatching { NativeBridge.nativeGiraOsWrite(root, filePath, fileContent) }
                        fileListing = result.fold({ if (it) "Arquivo gravado atomicamente." else "Falha ao gravar." }, { "Erro: " + (it.message ?: "erro") })
                    }) { Text("Salvar") }
                    Button(onClick = {
                        fileListing = runCatching { NativeBridge.nativeGiraOsRead(root, filePath).orEmpty() }
                            .getOrElse { "Erro: " + (it.message ?: "erro") }
                    }) { Text("Ler") }
                }
                Button(onClick = {
                    val folder = filePath.substringBeforeLast('/', "")
                    fileListing = runCatching { NativeBridge.nativeGiraOsList(root, folder).orEmpty() }
                        .getOrElse { "Erro: " + (it.message ?: "erro") }
                }) { Text("Listar pasta") }
                Text(fileListing, color = Oled.Muted, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
            }
            GiraOsPane.IDE -> Section("GiraIdeSuite · buffer modal") {
                OutlinedTextField(idePath, { idePath = it }, Modifier.fillMaxWidth(), label = { Text("Arquivo no VFS") })
                Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    listOf("Plain", "Python", "C++20", "Kotlin", "Linux", "Windows").forEachIndexed { index, name ->
                        Chip(name, ideLanguage == index) { ideLanguage = index }
                    }
                }
                OutlinedTextField(
                    ideSource, { ideSource = it }, Modifier.fillMaxWidth().heightIn(min = 180.dp),
                    label = { Text("Buffer de edição") },
                    textStyle = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace)
                )
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(onClick = {
                        val saved = runCatching { NativeBridge.nativeGiraOsWrite(root, idePath, ideSource) }.getOrDefault(false)
                        ideResult = if (saved) "Arquivo salvo no GirassolVFS." else "Não foi possível salvar."
                    }) { Text("Salvar") }
                    Button(onClick = {
                        ideResult = runCatching {
                            NativeBridge.nativeGiraOsValidate(root, "workspace/__inspection__.txt", ideLanguage, ideSource).orEmpty()
                        }.getOrElse { "Erro: " + (it.message ?: "erro") }
                    }) { Text("Diagnosticar") }
                }
                Text(ideResult, color = Oled.Muted, style = MaterialTheme.typography.bodySmall)
            }
            GiraOsPane.BROWSER -> Section("GiraOfflineBrowser") {
                Line("Somente páginas gira:// locais. HTTP, HTTPS e qualquer acesso à rede são recusados.")
                OutlinedTextField(browserUri, { browserUri = it }, Modifier.fillMaxWidth(), label = { Text("URI local") })
                Button(onClick = {
                    browserPage = runCatching { NativeBridge.nativeGiraOsOpenDoc(root, browserUri).orEmpty() }
                        .getOrElse { "Página indisponível: " + (it.message ?: "erro") }
                }) { Text("Abrir documentação") }
                if (world != null) {
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        Button(onClick = {
                            val document = buildWorldEncyclopedia(world)
                            val saved = runCatching { NativeBridge.nativeGiraOsWrite(root, "docs/Enciclopedia.md", document) }.getOrDefault(false)
                            browserUri = "gira://docs/Enciclopedia.md"
                            browserPage = if (saved) NativeBridge.nativeGiraOsOpenDoc(root, browserUri).orEmpty() else "Não foi possível publicar a enciclopédia no VFS."
                        }) { Text("Publicar enciclopédia") }
                        Button(onClick = {
                            val document = buildWorldHistory(world)
                            val saved = runCatching { NativeBridge.nativeGiraOsWrite(root, "docs/Historia.md", document) }.getOrDefault(false)
                            browserUri = "gira://docs/Historia.md"
                            browserPage = if (saved) NativeBridge.nativeGiraOsOpenDoc(root, browserUri).orEmpty() else "Não foi possível publicar o histórico no VFS."
                        }) { Text("Publicar histórico") }
                    }
                } else {
                    Line("A simulação ainda está inicializando. Os documentos do mundo ficam disponíveis quando o estado dos cidadãos estiver pronto.")
                }
                OfflineMarkdownView(browserPage)
            }
            GiraOsPane.CODEC -> Section("Codec Universal · TLV + CRC32") {
                Line("O codec encapsula e valida fluxos UTF-8, JSON, Markdown, áudio e pacotes com tipo explícito, comprimento e CRC32.")
                OutlinedTextField(codecSource, { codecSource = it }, Modifier.fillMaxWidth(), label = { Text("Arquivo de origem") })
                OutlinedTextField(codecDestination, { codecDestination = it }, Modifier.fillMaxWidth(), label = { Text("Arquivo de destino") })
                Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    listOf("Texto", "JSON", "Markdown", "Áudio", "Pacote", "TLV").forEachIndexed { index, name ->
                        Chip(name, codecFormat == index + 1) { codecFormat = index + 1 }
                    }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Button(onClick = {
                        val ok = runCatching {
                            NativeBridge.nativeGiraOsCodecEncode(root, codecSource, codecDestination, codecFormat)
                        }.getOrDefault(false)
                        codecReport = if (ok) "Envelope TLV gravado em " + codecDestination else "Falha ao serializar o arquivo."
                    }) { Text("Serializar") }
                    Button(onClick = {
                        codecReport = runCatching { NativeBridge.nativeGiraOsCodecInspect(root, codecSource).orEmpty() }
                            .getOrElse { "Arquivo inválido: " + (it.message ?: "erro") }
                    }) { Text("Inspecionar") }
                    Button(onClick = {
                        val ok = runCatching {
                            NativeBridge.nativeGiraOsCodecDecode(root, codecSource, codecDestination)
                        }.getOrDefault(false)
                        codecReport = if (ok) "Payload validado e extraído em " + codecDestination else "Falha na validação/CRC."
                    }) { Text("Decodificar") }
                }
                Text(codecReport, color = Oled.Muted, style = MaterialTheme.typography.bodySmall)
            }
            GiraOsPane.PACKAGES -> Section("GiraZipInstaller") {
                Line("Selecione um ZIP. Importação limitada a 256 MiB; o instalador valida manifesto, caminhos, método e CRC32.")
                Button(onClick = {
                    zipPicker.launch(arrayOf("application/zip", "application/x-zip-compressed", "application/octet-stream"))
                }) { Text("Selecionar pacote ZIP") }
                Text(zipResult, color = Oled.Muted, style = MaterialTheme.typography.bodySmall)
            }
            GiraOsPane.SYSTEM -> Section("GiraTriggerEngine · diagnóstico") {
                Button(onClick = { refreshStatus() }) { Text("Atualizar estado") }
                Text(systemStatus, color = Oled.Text, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
                OutlinedTextField(thermalInput, { thermalInput = it }, Modifier.fillMaxWidth(), label = { Text("Temperatura SoC em °C (telemetria)") })
                Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                    Chip(if (stateCorrupt) "Corrupção: SIM" else "Corrupção: NÃO", stateCorrupt) { stateCorrupt = !stateCorrupt }
                    Chip(if (moduleFailure) "Falha módulo: SIM" else "Falha módulo: NÃO", moduleFailure) { moduleFailure = !moduleFailure }
                }
                Button(onClick = {
                    val info = ActivityManager.MemoryInfo()
                    val manager = context.getSystemService(ActivityManager::class.java)
                    if (manager != null) manager.getMemoryInfo(info)
                    val pressure = if (info.totalMem > 0L) 1.0 - info.availMem.toDouble() / info.totalMem.toDouble() else 1.0
                    val temperature = thermalInput.toDoubleOrNull() ?: Double.NaN
                    triggerReport = runCatching {
                        NativeBridge.nativeGiraOsTrigger(root, pressure, temperature, stateCorrupt, moduleFailure).orEmpty()
                    }.getOrElse { "Falha na avaliação: " + (it.message ?: "erro") }
                }) { Text("Avaliar sinais do sistema") }
                Text(triggerReport, color = Oled.Muted, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
                Line("Pressão usa memória livre total do Android. Temperatura SoC deve vir da telemetria; valor inválido é tratado de modo conservador. A execução da restauração/safe-mode fica como ação do supervisor no Lote 5.")
            }
        }
    }
}

private data class OfflineMarkdownBlock(val kind: Int, val level: Int = 0, val text: String)

private fun parseOfflineMarkdown(source: String): List<OfflineMarkdownBlock> {
    val blocks = mutableListOf<OfflineMarkdownBlock>()
    val paragraph = mutableListOf<String>()
    val code = mutableListOf<String>()
    var inCode = false
    fun flushParagraph() {
        if (paragraph.isNotEmpty()) {
            blocks += OfflineMarkdownBlock(0, text = paragraph.joinToString("\n"))
            paragraph.clear()
        }
    }
    source.lineSequence().forEach { line ->
        if (line.trimStart().startsWith(96.toChar().toString().repeat(3))) {
            if (inCode) {
                blocks += OfflineMarkdownBlock(4, text = code.joinToString("\n"))
                code.clear()
                inCode = false
            } else {
                flushParagraph()
                inCode = true
            }
        } else if (inCode) {
            code += line
        } else if (line.isBlank()) {
            flushParagraph()
        } else if (line.trim() == "---" || line.trim() == "***") {
            flushParagraph()
            blocks += OfflineMarkdownBlock(5, text = "")
        } else {
            val heading = Regex("^(#{1,6})\\s+(.+)$").matchEntire(line)
            val bullet = Regex("^\\s*(?:[-*+]\\s+|\\d+[.)]\\s+)(.*)$").matchEntire(line)
            val quote = Regex("^\\s*>\\s?(.*)$").matchEntire(line)
            when {
                heading != null -> {
                    flushParagraph()
                    blocks += OfflineMarkdownBlock(1, heading.groupValues[1].length, heading.groupValues[2])
                }
                bullet != null -> {
                    flushParagraph()
                    blocks += OfflineMarkdownBlock(2, text = bullet.groupValues[1])
                }
                quote != null -> {
                    flushParagraph()
                    blocks += OfflineMarkdownBlock(3, text = quote.groupValues[1])
                }
                else -> paragraph += line
            }
        }
    }
    flushParagraph()
    if (inCode) blocks += OfflineMarkdownBlock(4, text = code.joinToString("\n"))
    return blocks
}

@Composable
private fun OfflineMarkdownView(source: String) {
    val blocks = remember(source) { parseOfflineMarkdown(source) }
    Column(verticalArrangement = Arrangement.spacedBy(7.dp)) {
        blocks.forEach { block ->
            when (block.kind) {
                1 -> {
                    val style = when (block.level) {
                        1 -> MaterialTheme.typography.headlineSmall
                        2 -> MaterialTheme.typography.titleLarge
                        3 -> MaterialTheme.typography.titleMedium
                        else -> MaterialTheme.typography.titleSmall
                    }
                    Text(block.text, color = Oled.Sun, style = style)
                }
                2 -> Text("• ${block.text}", color = Oled.Text, style = MaterialTheme.typography.bodyMedium)
                3 -> Text("│ ${block.text}", color = Oled.Muted, style = MaterialTheme.typography.bodyMedium)
                4 -> Text(block.text, color = Oled.Leaf, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
                5 -> Text("────────────────────────", color = Oled.Muted, style = MaterialTheme.typography.labelSmall)
                else -> Text(block.text, color = Oled.Text, style = MaterialTheme.typography.bodyMedium)
            }
        }
    }
}


private fun safeDocumentText(value: String): String = value.replace('\n', ' ').replace('\r', ' ').take(1000)

private fun buildWorldEncyclopedia(world: WorldState): String = buildString {
    appendLine("# Enciclopédia viva do Mundo Girassol")
    appendLine()
    appendLine("Atualização: dia ${world.dia}, hora ${world.hora}, tick ${world.tick}.")
    appendLine("População: ${world.populacao}; cidadãos indexados: ${world.cidadaos.size}.")
    appendLine()
    appendLine("## Ecologia e assentamento")
    appendLine("- Grade: ${world.grade} × ${world.grade}.")
    appendLine("- Biomassa média: ${world.mata.biomassaMedia}; serrapilheira: ${world.mata.serrapilheira}.")
    appendLine("- Ervas: ${world.mata.ervas}; frutos: ${world.mata.frutos}; focos de incêndio: ${world.mata.focosIncendio}.")
    appendLine("- Fauna observada: ${world.fauna.size}; casas: ${world.estruturas.casas}; ocas: ${world.estruturas.ocas}.")
    appendLine()
    appendLine("## Cidadãos")
    world.cidadaos.sortedBy { it.nome }.take(500).forEach { citizen ->
        appendLine("### ${safeDocumentText(citizen.nome)}")
        appendLine("- Identificador: ${citizen.id}; sexo registrado: ${safeDocumentText(citizen.sexo)}; idade: ${citizen.idade} anos.")
        appendLine("- Localização: (${citizen.x}, ${citizen.y}); atividade: ${safeDocumentText(citizen.acao)}; moradia: ${safeDocumentText(citizen.estagioCasa)}.")
        appendLine("- Saúde: ${citizen.saude}; humor: ${citizen.humor}; curiosidade: ${citizen.curiosidade}; fome: ${citizen.fome}; sede: ${citizen.sede}.")
        appendLine("- Comunicação: " + when {
            citizen.mudo -> "mudez — gestos, sinais e escrita; sem emissão vocal"
            citizen.surdo -> "surdez — percepção visual/proximidade/contato; sem depender de áudio"
            else -> "fala PT-BR com legenda disponível"
        })
        appendLine("- Vínculo: ${safeDocumentText(citizen.statusAfetivo)}; parceiro: ${citizen.parceiro}; conhecimentos registrados: ${citizen.conhecimentos}.")
        if (citizen.doencas.isNotEmpty()) appendLine("- Condições registradas: ${citizen.doencas.joinToString(", ") { safeDocumentText(it) }}.")
        appendLine()
    }
    appendLine("## Conversas recentes")
    world.conversas.takeLast(100).forEach { conversation ->
        val speaker = world.cidadaoPorId[conversation.falante]?.nome ?: "Cidadão ${conversation.falante}"
        val listener = world.cidadaoPorId[conversation.ouvinte]?.nome ?: "Cidadão ${conversation.ouvinte}"
        val channel = if (conversation.libras) "LIBRAS/visual" else "voz PT-BR/legenda"
        appendLine("- ${safeDocumentText(speaker)} → ${safeDocumentText(listener)} [${channel}; ${safeDocumentText(conversation.tema)}]: ${safeDocumentText(conversation.texto)}")
    }
}

private fun buildWorldHistory(world: WorldState): String = buildString {
    appendLine("# Registros históricos do Mundo Girassol")
    appendLine()
    appendLine("Recorte atual: dia ${world.dia}, hora ${world.hora}, tick ${world.tick}.")
    appendLine("População: ${world.populacao}; nascimentos hoje: ${world.nascimentosHoje}; mortes hoje: ${world.mortesHoje}; refundações: ${world.refundacoes}.")
    appendLine()
    appendLine("## Eventos observados")
    world.eventos.takeLast(80).forEach { event ->
        appendLine("- ${safeDocumentText(event.tipo)} (${safeDocumentText(event.escala)}), posição aproximada (${event.x}, ${event.y}), idade ${event.idadeH} h.")
    }
    appendLine()
    appendLine("## Diário da simulação")
    world.log.takeLast(240).forEach { line -> appendLine("- ${safeDocumentText(line)}") }
    appendLine()
    appendLine("## Atividade comunitária")
    world.conversas.takeLast(100).forEach { conversation ->
        val speaker = world.cidadaoPorId[conversation.falante]?.nome ?: "Cidadão ${conversation.falante}"
        val listener = world.cidadaoPorId[conversation.ouvinte]?.nome ?: "Cidadão ${conversation.ouvinte}"
        appendLine("- ${safeDocumentText(speaker)} com ${safeDocumentText(listener)}: ${safeDocumentText(conversation.texto)}")
    }
}
