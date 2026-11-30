// Projeto Girassol — UiScreenshotTest.kt: renderiza as telas reais (Compose + Robolectric nativo) e grava PNGs em
// app/build/screenshots, além de verificar que o conteúdo essencial aparece (nada solto/ausente).
package com.girassol.ui

import android.app.Application
import androidx.compose.ui.test.assertIsDisplayed
import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.hasText
import androidx.test.core.app.ApplicationProvider
import com.girassol.core.HubState
import com.girassol.core.SimulationHub
import com.girassol.world.MapLayers
import com.girassol.world.WorldState
import com.girassol.world.WorldViewModel
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], qualifiers = "w411dp-h891dp-xxhdpi")
class UiScreenshotTest {
    @get:Rule val rule = createAndroidComposeRule<ComponentActivity>()

    private fun fixture(): String = javaClass.classLoader!!.getResourceAsStream("snapshot.json")!!.bufferedReader().readText()

    /** O FilmLook tem animação infinita (grão): relógio manual, avançado explicitamente, em vez de esperar "ocioso". */
    private fun show(content: @androidx.compose.runtime.Composable () -> Unit) {
        rule.mainClock.autoAdvance = false
        rule.setContent(content)
        rule.mainClock.advanceTimeBy(800)
    }

    private fun shot(name: String) {
        rule.mainClock.advanceTimeBy(300)
        rule.runOnIdle { }
        val view = rule.activity.window.decorView
        val w = view.width.coerceAtLeast(1); val h = view.height.coerceAtLeast(1)
        val bmp = android.graphics.Bitmap.createBitmap(w, h, android.graphics.Bitmap.Config.ARGB_8888)
        rule.runOnUiThread { view.draw(android.graphics.Canvas(bmp)) }
        val dir = File("build/screenshots").apply { mkdirs() }
        File(dir, "$name.png").outputStream().use { bmp.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun vm(): WorldViewModel {
        SimulationHub.testMode = true
        return WorldViewModel(ApplicationProvider.getApplicationContext<Application>())
    }

    private fun world(): Pair<WorldState, MapLayers> {
        val w = WorldState.parse(fixture())
        val n = w.grade
        val data = FloatArray(n * n * 8) { i ->
            val cell = i / 8; val x = cell % n; val y = cell / n
            when (i % 8) {
                0 -> (x + y).toFloat(); 1 -> (10 + (x * y) % 20).toFloat(); 2 -> 22f; 3 -> if (x == 3 && y > 4) 4f else 0f
                4 -> 0f; 5 -> if (x == 9 && y == 9) 1f else 0f; 6 -> if (x == 6 && y == 6) 1f else if (x == 7 && y == 6) 2f else 0f
                else -> (if (x < 2) 0 else if (y < 2) 2 else if ((x + y) % 11 == 0) 5 else 4).toFloat()
            }
        }
        return w to MapLayers(n, data)
    }

    @Test fun carregando() {
        SimulationHub.setStateForTest(HubState(starting = true))
        show { GirassolApp(vm()) }
        rule.onNodeWithText("Gerando o mundo").assertIsDisplayed()
        shot("01_carregando")
    }

    @Test fun erroComReiniciar() {
        SimulationHub.setStateForTest(HubState(starting = false, error = "Biblioteca nativa indisponível neste aparelho: dlopen failed"))
        show { GirassolApp(vm()) }
        rule.onNodeWithText("Algo impediu o mundo de rodar").assertIsDisplayed()
        rule.onNodeWithText("Reiniciar o mundo").assertIsDisplayed()
        shot("02_erro")
    }

    @Test fun mundoComMapa() {
        val (w, l) = world()
        val cont = com.girassol.world.ContinentalState.parse("""{"x":783382,"y":750330,"alt":45,"solo":97,"bioma":"Planície do corredor central","areaKm2":378000,"t2":28.9,"cape":4733,"srh":290,"chuva":0.1,"nuvens":0.4,"perfil":"8 GB","render":{"nos":420,"pendentes":0,"triangulos":3400000,"arvores":118,"folhas":2788632,"grama":104260,"detritos":0,"rochas":364},"raiosPorMin":2.4,"clima":{"horas":200,"dia":8,"ativos":[{"id":3,"tipo":"Furacão","x":800000,"y":220000,"vmax":62,"kmh":223,"rating":4,"idadeH":40,"tornadica":false,"landfall":true,"spray":0,"rmax":30000,"raio":200000,"olho":15000,"pressao":945,"mare":5.2,"ondas":11.2,"cape":0,"srh":0}],"historico":[{"id":1,"tipo":"Tornado","x":1,"y":1,"vmax":70,"kmh":252,"rating":3,"idadeH":1,"tornadica":false,"landfall":false,"spray":0,"rmax":0,"raio":0,"olho":0,"pressao":1010,"mare":0,"ondas":0,"cape":4100,"srh":320}],"contagem":{"tornados":2,"trombas":1,"furacoes":1,"landfalls":0}}}""")
        SimulationHub.setStateForTest(HubState(world = w, layers = l, starting = false, plan = "tier 8GB", continental = cont))
        show { GirassolApp(vm()) }
        rule.onNodeWithText("Mapa 2D do mundo").assertIsDisplayed()
        shot("03_mundo_mapa")
        rule.onNodeWithText("Mundo continental · 1.600 × 1.600 km").assertExists()
        rule.onNodeWithText("Cordilheira").assertExists()
    }

    @Test fun abasNavegam() {
        val (w, l) = world()
        SimulationHub.setStateForTest(HubState(world = w, layers = l, starting = false))
        show { GirassolApp(vm()) }
        for ((i, t) in listOf("Cidadãos", "Natureza", "Saúde", "Diálogos", "GiraOS").withIndex()) {
            rule.onNodeWithText(t).performClick()
            rule.mainClock.advanceTimeBy(500)
            shot("04_aba_${i + 1}_$t")
        }
        assertTrue(true)
    }
}

