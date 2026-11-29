// Projeto Girassol — CrashGuard.kt
// Rede de segurança: registra qualquer exceção não tratada em <filesDir>/crash.log (a UI mostra o relatório no
// próximo início) e mantém sentinelas de recursos arriscados (3D). Um crash NATIVO (SIGSEGV de driver gráfico) não
// passa por aqui; por isso o 3D só é tentado depois de gravar a sentinela e é desligado sozinho se ela sobreviver.
package com.girassol.core

import android.content.Context
import android.util.Log
import java.io.File

object CrashGuard {
    private const val TAG = "Girassol"
    private var installed = false
    @Volatile private var dir: File? = null

    fun install(ctx: Context) {
        dir = ctx.applicationContext.filesDir
        if (installed) return
        installed = true
        val previous = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { t, e ->
            report("Exceção não tratada na thread ${t.name}", e)
            previous?.uncaughtException(t, e)
        }
    }

    /** Grava o erro (sem derrubar nada) e o envia ao logcat. */
    fun report(what: String, e: Throwable) {
        Log.e(TAG, what, e)
        runCatching {
            val f = File(dir ?: return, "crash.log")
            val text = buildString {
                append(java.util.Date()).append(" — ").append(what).append('\n')
                append(Log.getStackTraceString(e).take(6000)).append('\n')
            }
            f.writeText(text + (if (f.isFile) f.readText().take(8000) else ""))
        }
    }

    fun lastReport(ctx: Context): String? =
        runCatching { File(ctx.filesDir, "crash.log").takeIf { it.isFile }?.readText()?.take(1500) }.getOrNull()

    fun clearReport(ctx: Context) { runCatching { File(ctx.filesDir, "crash.log").delete() } }

    // ---- sentinela do 3D: existe enquanto o Filament está sendo criado/usado
    private fun marker(ctx: Context) = File(ctx.filesDir, "gfx3d.running")
    private fun disabled(ctx: Context) = File(ctx.filesDir, "gfx3d.disabled")

    /** true se o último uso do 3D terminou em morte do processo (crash nativo): o 3D fica desligado. */
    fun gfx3dBlocked(ctx: Context): Boolean {
        if (marker(ctx).exists()) { runCatching { marker(ctx).delete(); disabled(ctx).writeText("crash") } }
        return disabled(ctx).exists()
    }
    fun gfx3dMarkStart(ctx: Context) { runCatching { marker(ctx).writeText("1") } }
    fun gfx3dMarkStop(ctx: Context) { runCatching { marker(ctx).delete() } }
    fun gfx3dReenable(ctx: Context) { runCatching { disabled(ctx).delete(); marker(ctx).delete() } }
}
