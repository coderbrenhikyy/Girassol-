// Projeto Girassol — GirassolApplication.kt: instala a rede de segurança antes de qualquer componente.
package com.girassol

import android.app.Application
import com.girassol.core.CrashGuard

class GirassolApplication : Application() {
    override fun onCreate() {
        super.onCreate()
        CrashGuard.install(this)
    }
}
