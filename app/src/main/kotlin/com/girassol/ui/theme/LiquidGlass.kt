// Projeto Girassol v3.1.0 — LiquidGlass.kt
// Superfície "Liquid Glass": vidro translúcido sobre OLED com camada de difusão desfocada (RenderEffect,
// API 31+; abaixo disso, gradiente equivalente), reflexo especular no topo e borda com brilho direcional.
package com.girassol.ui.theme

import android.os.Build
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.BlurEffect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.TileMode
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

val GlassShape = RoundedCornerShape(22.dp)
val PillShape = RoundedCornerShape(50)

@Composable
fun Glass(
    modifier: Modifier = Modifier,
    shape: Shape = GlassShape,
    tint: Color = Color.White,
    strength: Float = 1f,
    blur: Dp = 18.dp,
    content: @Composable BoxScope.() -> Unit,
) {
    val a = strength.coerceIn(0f, 1.5f)
    Box(
        modifier
            .clip(shape)
            .border(1.dp, Brush.linearGradient(listOf(tint.copy(alpha = 0.42f * a), tint.copy(alpha = 0.06f * a), tint.copy(alpha = 0.18f * a))), shape),
    ) {
        // camada de difusão: em API 31+ é um campo desfocado de verdade; abaixo, só o gradiente
        Box(
            Modifier
                .matchParentSize()
                .graphicsLayer {
                    if (Build.VERSION.SDK_INT >= 31) renderEffect = BlurEffect(blur.toPx(), blur.toPx(), TileMode.Decal)
                }
                .background(Brush.radialGradient(listOf(tint.copy(alpha = 0.16f * a), Color.Transparent))),
        )
        Box(Modifier.matchParentSize().background(Brush.verticalGradient(listOf(tint.copy(alpha = 0.10f * a), tint.copy(alpha = 0.03f * a), Color(0x14000000)))))
        // reflexo especular (faixa superior)
        Box(Modifier.matchParentSize().background(Brush.verticalGradient(0f to tint.copy(alpha = 0.09f * a), 0.18f to Color.Transparent)))
        content()
    }
}
