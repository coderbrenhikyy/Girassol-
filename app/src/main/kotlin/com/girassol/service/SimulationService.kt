// Projeto Girassol v3.1.0 — SimulationService.kt
// Serviço em primeiro plano (tipo specialUse) que mantém a simulação contínua quando a UI sai da tela.
// Sem rede, sem wakelock agressivo: o relógio por catchUp recupera o tempo real após suspensões do sistema.
package com.girassol.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import com.girassol.core.SimulationHub
import com.girassol.ui.MainActivity

class SimulationService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        com.girassol.core.CrashGuard.install(this)
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        if (Build.VERSION.SDK_INT >= 26) {
            nm.createNotificationChannel(NotificationChannel(CHANNEL, "Simulação Girassol", NotificationManager.IMPORTANCE_LOW))
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            SimulationHub.shutdown()
            stopSelf()
            return START_NOT_STICKY
        }
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(this, 1, Intent(this, SimulationService::class.java).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE)
        val n: Notification = Notification.Builder(this, CHANNEL)
            .setSmallIcon(android.R.drawable.ic_menu_compass)
            .setContentTitle("Girassol: o mundo continua")
            .setContentText("Simulação offline em andamento")
            .setContentIntent(open)
            .addAction(Notification.Action.Builder(null, "Encerrar", stop).build())
            .setOngoing(true)
            .build()
        try {
            if (Build.VERSION.SDK_INT >= 34) startForeground(NOTIF_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
            else startForeground(NOTIF_ID, n)
        } catch (t: Throwable) {
            // Android 12+ proíbe iniciar serviço em primeiro plano em segundo plano (restart do START_STICKY, por ex.):
            // o app continua funcionando pela UI; o serviço apenas não é promovido.
            com.girassol.core.CrashGuard.report("startForeground recusado", t)
            stopSelf()
            return START_NOT_STICKY
        }
        SimulationHub.ensureStarted(this)
        return START_NOT_STICKY
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        SimulationHub.trim(level)
    }

    override fun onDestroy() {
        SimulationHub.flush()
        super.onDestroy()
    }

    companion object {
        const val CHANNEL = "girassol_sim"
        const val NOTIF_ID = 31
        const val ACTION_STOP = "com.girassol.STOP"
        fun start(ctx: Context) {
            val i = Intent(ctx, SimulationService::class.java)
            if (Build.VERSION.SDK_INT >= 26) ctx.startForegroundService(i) else ctx.startService(i)
        }
    }
}
