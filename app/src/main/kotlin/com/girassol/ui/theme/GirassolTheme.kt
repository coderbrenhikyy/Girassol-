// Projeto Girassol v3.1.0 — GirassolTheme.kt
// Tema OLED escuro puro (#000000 real: pixels apagados em AMOLED), paleta âmbar-girassol e biblioteca
// tipográfica ampla 100% offline (famílias do sistema + escalas e pesos próprios; nada é baixado).
package com.girassol.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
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

/** Presets tipográficos: cada um define título, corpo e dados (mono) com espaçamentos próprios. */
enum class TypePreset(val label: String, val title: FontFamily, val body: FontFamily, val data: FontFamily, val tracking: Double) {
    Cinema("Cinema 70mm", FontFamily.Serif, FontFamily.SansSerif, FontFamily.Monospace, 0.02),
    Editorial("Editorial", FontFamily.Serif, FontFamily.Serif, FontFamily.Monospace, 0.0),
    Grotesca("Grotesca", FontFamily.SansSerif, FontFamily.SansSerif, FontFamily.Monospace, -0.01),
    Terminal("Terminal", FontFamily.Monospace, FontFamily.Monospace, FontFamily.Monospace, 0.0),
    Manuscrita("Manuscrita", FontFamily.Cursive, FontFamily.SansSerif, FontFamily.Monospace, 0.01),
}

val LocalTypePreset = staticCompositionLocalOf { TypePreset.Cinema }

fun typographyFor(p: TypePreset): Typography {
    val t = p.tracking.em
    return Typography(
        displaySmall = TextStyle(fontFamily = p.title, fontWeight = FontWeight.Light, fontSize = 34.sp, letterSpacing = t),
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
