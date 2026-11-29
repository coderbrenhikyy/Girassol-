// Projeto Girassol v3.1.0 — GirassolTheme.kt
// Tema OLED escuro puro (#000000 real: pixels apagados em AMOLED), paleta âmbar-girassol e biblioteca
// tipográfica ampla 100% offline (famílias do sistema + escalas e pesos próprios; nada é baixado).
package com.girassol.ui.theme

import android.content.Context
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp

object Oled {
    val Black = Color(0xFF000000)
    val Ink = Color(0xFF0A0A0B)
    val Text = Color(0xFFECE7DE)
    val Muted = Color(0xFF9A948A)
    val Sun = Color(0xFFF2B33D)
    val Ember = Color(0xFFE2603A)
    val Leaf = Color(0xFF7FB77E)
    val Sky = Color(0xFF7DB6E8)
    val Danger = Color(0xFFFF6B5E)
}

/**
 * Famílias tipográficas embarcadas (100% offline):
 *  • Outfit (SIL OFL) — corpo e interface;  • JetBrains Mono (SIL OFL) — dados e números;
 *  • Melodrama (ITF Free Font License) — títulos; só entra se app/fontshare/font existir no build (a licença
 *    permite embutir no app, mas não redistribuir pelo repositório). Sem ela, os títulos usam serifa do sistema.
 * A fonte "New York" da Apple NÃO é usada: a licença dela proíbe embutir em software e uso fora de plataformas Apple.
 */
object GirassolFonts {
    @Volatile private var ready = false
    var outfit: FontFamily = FontFamily.SansSerif; private set
    var mono: FontFamily = FontFamily.Monospace; private set
    var display: FontFamily = FontFamily.Serif; private set
    var hasMelodrama = false; private set

    fun init(ctx: Context) {
        if (ready) return
        val res = ctx.resources
        val pkg = ctx.packageName
        fun id(name: String) = res.getIdentifier(name, "font", pkg)
        fun family(vararg spec: Pair<String, FontWeight>): FontFamily? {
            val fonts = spec.mapNotNull { (n, w) -> id(n).takeIf { it != 0 }?.let { Font(it, w) } }
            return if (fonts.isEmpty()) null else FontFamily(fonts)
        }
        outfit = family("outfit_light" to FontWeight.Light, "outfit_regular" to FontWeight.Normal, "outfit_medium" to FontWeight.Medium,
            "outfit_semibold" to FontWeight.SemiBold, "outfit_bold" to FontWeight.Bold) ?: FontFamily.SansSerif
        mono = family("jetbrains_mono_regular" to FontWeight.Normal, "jetbrains_mono_medium" to FontWeight.Medium,
            "jetbrains_mono_bold" to FontWeight.Bold) ?: FontFamily.Monospace
        val melo = family("melodrama_light" to FontWeight.Light, "melodrama_regular" to FontWeight.Normal, "melodrama_medium" to FontWeight.Medium,
            "melodrama_semibold" to FontWeight.SemiBold, "melodrama_bold" to FontWeight.Bold)
        hasMelodrama = melo != null
        display = melo ?: FontFamily.Serif
        ready = true
    }
}

/** Presets tipográficos: cada um define título, corpo e dados (mono) com espaçamentos próprios. */
enum class TypePreset(val label: String, private val t: () -> FontFamily, private val b: () -> FontFamily, private val d: () -> FontFamily, val tracking: Double) {
    Girassol("Girassol", { GirassolFonts.display }, { GirassolFonts.outfit }, { GirassolFonts.mono }, 0.0),
    Cinema("Cinema 70mm", { GirassolFonts.display }, { GirassolFonts.outfit }, { GirassolFonts.mono }, 0.02),
    Editorial("Editorial", { FontFamily.Serif }, { FontFamily.Serif }, { GirassolFonts.mono }, 0.0),
    Grotesca("Grotesca", { GirassolFonts.outfit }, { GirassolFonts.outfit }, { GirassolFonts.mono }, -0.01),
    Terminal("Terminal", { GirassolFonts.mono }, { GirassolFonts.mono }, { GirassolFonts.mono }, 0.0);

    val title: FontFamily get() = t()
    val body: FontFamily get() = b()
    val data: FontFamily get() = d()
}

val LocalTypePreset = staticCompositionLocalOf { TypePreset.Girassol }

fun typographyFor(p: TypePreset): Typography {
    val t = p.tracking.em
    return Typography(
        displaySmall = TextStyle(fontFamily = p.title, fontWeight = FontWeight.Normal, fontSize = 34.sp, letterSpacing = t),
        headlineSmall = TextStyle(fontFamily = p.title, fontWeight = FontWeight.Normal, fontSize = 22.sp, letterSpacing = t),
        titleMedium = TextStyle(fontFamily = p.title, fontWeight = FontWeight.SemiBold, fontSize = 16.sp, letterSpacing = t),
        titleSmall = TextStyle(fontFamily = p.body, fontWeight = FontWeight.Medium, fontSize = 14.sp),
        bodyMedium = TextStyle(fontFamily = p.body, fontWeight = FontWeight.Normal, fontSize = 14.sp, lineHeight = 20.sp),
        bodySmall = TextStyle(fontFamily = p.body, fontWeight = FontWeight.Normal, fontSize = 12.sp, lineHeight = 16.sp),
        labelMedium = TextStyle(fontFamily = p.data, fontWeight = FontWeight.Medium, fontSize = 12.sp, letterSpacing = 0.04.em),
        labelSmall = TextStyle(fontFamily = p.data, fontWeight = FontWeight.Normal, fontSize = 11.sp, letterSpacing = 0.04.em),
    )
}

@Composable
fun GirassolTheme(preset: TypePreset, content: @Composable () -> Unit) {
    val ctx = androidx.compose.ui.platform.LocalContext.current
    androidx.compose.runtime.remember(ctx) { GirassolFonts.init(ctx.applicationContext ?: ctx); 0 }
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = Oled.Sun, onPrimary = Oled.Black, secondary = Oled.Leaf, tertiary = Oled.Sky,
            background = Oled.Black, onBackground = Oled.Text, surface = Oled.Black, onSurface = Oled.Text,
            surfaceVariant = Oled.Ink, onSurfaceVariant = Oled.Muted, error = Oled.Danger, outline = Color(0x33FFFFFF),
        ),
        typography = typographyFor(preset),
        content = { androidx.compose.runtime.CompositionLocalProvider(androidx.compose.material3.LocalContentColor provides Oled.Text, content = content) },
    )
}
