// Projeto Girassol v3.1.0 — FilmLook.kt
// Pós-processamento inspirado em película Kodak 70 mm e no Dehancer: bloom (difusão de altas luzes),
// halation (halo avermelhado da luz refletida pela base do filme), sombras densas (curva de "toe") e
// granulação dependente da luminância (mais visível nos meios-tons/sombras, como em negativo real).
// API 33+: shader AGSL (RuntimeShader) aplicado como RenderEffect; abaixo: Canvas (grão + vinheta).
package com.girassol.ui.theme

import android.graphics.RenderEffect
import android.graphics.RuntimeShader
import android.os.Build
import androidx.annotation.RequiresApi
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asComposeRenderEffect
import androidx.compose.ui.graphics.graphicsLayer
import kotlin.random.Random

data class FilmParams(val enabled: Boolean = true, val grain: Float = 0.55f, val halation: Float = 0.45f, val bloom: Float = 0.35f, val shadows: Float = 0.5f)

const val FILM_AGSL = """
uniform shader content;
uniform float2 size;
uniform float time;
uniform float grain;
uniform float halation;
uniform float bloom;
uniform float shadows;

float hash(float2 p) { return fract(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
half luma(half3 c) { return dot(c, half3(0.2126, 0.7152, 0.0722)); }
half3 highs(half3 c) { return c * smoothstep(0.55, 1.0, luma(c)); }

half4 main(float2 xy) {
    half4 base = content.eval(xy);
    half3 glow = half3(0.0);
    for (int i = 0; i < 4; i++) {
        float a = float(i) * 1.5707964 + 0.7853982;
        float2 o = float2(cos(a), sin(a));
        glow += highs(content.eval(xy + o * 5.0).rgb);
        glow += highs(content.eval(xy + o * 13.0).rgb) * 0.5;
    }
    glow /= 6.0;
    half3 col = base.rgb + glow * bloom + glow * half3(1.0, 0.32, 0.12) * halation;
    // sombras densas: curva de toe suave, preserva preto absoluto (OLED)
    half3 toe = col * col * (3.0 - 2.0 * col);
    col = mix(col, toe, shadows * (1.0 - luma(col)));
    // granulação: ruído animado, máximo nos meios-tons
    half l = luma(col);
    float n = hash(floor(xy) + fract(time) * 917.0) - 0.5;
    col += half3(n) * grain * 0.09 * (4.0 * l * (1.0 - l) + 0.15);
    // vinheta óptica
    float2 uv = xy / size - 0.5;
    col *= half(1.0 - 0.35 * dot(uv, uv));
    return half4(clamp(col, 0.0, 1.0), base.a);
}
"""

@Composable
fun FilmLook(params: FilmParams, modifier: Modifier = Modifier, content: @Composable BoxScope.() -> Unit) {
    var time by remember { mutableFloatStateOf(0f) }
    LaunchedEffect(params.enabled) {
        // Grão a ~12 quadros/s (como película de 12 fps): reduz a carga de GPU e a temperatura em relação a 60 quadros/s.
        if (params.enabled) while (true) { withFrameNanos { time = (it % 1_000_000_000_000L) / 1e9f }; kotlinx.coroutines.delay(80) }
    }
    if (!params.enabled) { Box(modifier, content = content); return }
    if (Build.VERSION.SDK_INT >= 33) {
        val shader = remember { RuntimeShader(FILM_AGSL) }
        Box(modifier.graphicsLayer { renderEffect = filmEffect(shader, size.width, size.height, time, params) }, content = content)
    } else {
        Box(modifier.drawWithContent {
            drawContent()
            drawRect(Brush.radialGradient(listOf(Color.Transparent, Color(0x66000000)), center = center, radius = size.maxDimension * 0.75f))
            val rnd = Random((time * 24).toInt())
            val count = (size.width * size.height / 3000f * params.grain).toInt().coerceIn(0, 1200)
            repeat(count) {
                val v = rnd.nextFloat()
                drawRect(Color(v, v, v, 0.05f), Offset(rnd.nextFloat() * size.width, rnd.nextFloat() * size.height), Size(1.5f, 1.5f))
            }
        }, content = content)
    }
}

@RequiresApi(33)
private fun filmEffect(shader: RuntimeShader, w: Float, h: Float, t: Float, p: FilmParams): androidx.compose.ui.graphics.RenderEffect? {
    if (w <= 0f || h <= 0f) return null
    shader.setFloatUniform("size", w, h)
    shader.setFloatUniform("time", t)
    shader.setFloatUniform("grain", p.grain)
    shader.setFloatUniform("halation", p.halation)
    shader.setFloatUniform("bloom", p.bloom)
    shader.setFloatUniform("shadows", p.shadows)
    return RenderEffect.createRuntimeShaderEffect(shader, "content").asComposeRenderEffect()
}
