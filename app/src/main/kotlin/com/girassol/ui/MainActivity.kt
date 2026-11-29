// Projeto Girassol v3.1.0 — MainActivity.kt
package com.girassol.ui

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import com.girassol.service.SimulationService
import com.girassol.world.WorldViewModel

class MainActivity : ComponentActivity() {
    private val vm: WorldViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge(statusBarStyle = SystemBarStyle.dark(0xFF000000.toInt()), navigationBarStyle = SystemBarStyle.dark(0xFF000000.toInt()))
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), 7)
        }
        runCatching { SimulationService.start(this) }.onFailure { com.girassol.core.CrashGuard.report("Início do serviço", it) }
        setContent { GirassolApp(vm) }
    }

    override fun onStop() {
        super.onStop()
        vm.onBackground()
    }

    /** Repassa a pressão de memória do sistema ao núcleo nativo (MemoryTierManager::applyTrim). */
    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        vm.onTrimMemory(level)
    }
}
