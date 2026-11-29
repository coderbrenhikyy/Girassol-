// Projeto Girassol v3.1.0 — World3DViewport.kt
// Superfície Android real para o Google Filament. Este componente não desenha mapa Canvas 2D.
package com.girassol.ui

import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.viewinterop.AndroidView
import com.girassol.core.SimulationHub
import kotlin.math.hypot

@Composable
internal fun World3DViewport(modifier: Modifier = Modifier) {
    AndroidView(
        modifier = modifier,
        factory = { context ->
            SurfaceView(context).apply {
                holder.addCallback(object : SurfaceHolder.Callback {
                    override fun surfaceCreated(holder: SurfaceHolder) = Unit

                    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
                        if (holder.surface.isValid && width > 0 && height > 0) {
                            SimulationHub.attachGraphicsSurface(holder.surface, width, height)
                        }
                    }

                    override fun surfaceDestroyed(holder: SurfaceHolder) {
                        SimulationHub.detachGraphicsSurface()
                    }
                })

                var lastX = 0f
                var lastY = 0f
                var lastSpan = 0f
                setOnTouchListener { _, event ->
                    when (event.actionMasked) {
                        MotionEvent.ACTION_DOWN -> {
                            lastX = event.x
                            lastY = event.y
                            lastSpan = 0f
                            true
                        }
                        MotionEvent.ACTION_POINTER_DOWN -> {
                            if (event.pointerCount >= 2) {
                                lastSpan = hypot((event.getX(0) - event.getX(1)).toDouble(), (event.getY(0) - event.getY(1)).toDouble()).toFloat()
                            }
                            true
                        }
                        MotionEvent.ACTION_MOVE -> {
                            if (event.pointerCount >= 2) {
                                val span = hypot((event.getX(0) - event.getX(1)).toDouble(), (event.getY(0) - event.getY(1)).toDouble()).toFloat()
                                if (lastSpan > 0f) SimulationHub.orbitGraphicsCamera(0f, 0f, (span - lastSpan) * 0.012f)
                                lastSpan = span
                            } else {
                                val dx = event.x - lastX
                                val dy = event.y - lastY
                                SimulationHub.orbitGraphicsCamera(dx * 0.008f, -dy * 0.008f)
                                lastX = event.x
                                lastY = event.y
                            }
                            true
                        }
                        MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL, MotionEvent.ACTION_POINTER_UP -> {
                            lastSpan = 0f
                            true
                        }
                        else -> true
                    }
                }
            }
        },
    )
}
