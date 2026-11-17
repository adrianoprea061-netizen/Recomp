package dev.armrecomp.launcher.setup

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Binder
import android.os.Build
import android.os.IBinder
import java.io.File
import java.util.concurrent.Executors

class SetupForegroundService : Service() {
    inner class LocalBinder : Binder() {
        fun service(): SetupForegroundService = this@SetupForegroundService
    }

    private val binder = LocalBinder()
    private val executor = Executors.newSingleThreadExecutor()
    @Volatile private var cancelled = false
    @Volatile var running = false
        private set

    var onProgressListener: ((SetupManager.StepProgress) -> Unit)? = null
    var onFinishedListener: ((Result<File>) -> Unit)? = null

    override fun onBind(intent: Intent?): IBinder = binder

    override fun onCreate() {
        super.onCreate()
        ensureChannel()
    }

    fun startPreparation(
        exefsTree: Uri,
        singleRomfs: Uri?,
        splitRomfs: List<Uri>,
        generateCpp: Boolean
    ) {
        if (running) return
        cancelled = false
        running = true
        startForeground(NOTIF_ID, buildNotification("Preparing the game…", 0))
        executor.execute {
            val manager = SetupManager(applicationContext)
            val result = manager.runSetup(
                exefsTree = exefsTree,
                singleRomfs = singleRomfs,
                splitRomfs = splitRomfs,
                generateCpp = generateCpp,
                isCancelled = { cancelled }
            ) { progress ->
                updateNotification("${progress.step.title}: ${progress.detail}", progress.overallPercent)
                onProgressListener?.invoke(progress)
            }
            running = false
            stopForeground(STOP_FOREGROUND_REMOVE)
            onFinishedListener?.invoke(result)
            stopSelf()
        }
    }

    fun requestCancel() {
        cancelled = true
    }

    private fun ensureChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
            val ch = NotificationChannel(CHANNEL_ID, "Game Setup", NotificationManager.IMPORTANCE_LOW)
            nm.createNotificationChannel(ch)
        }
    }

    private fun buildNotification(text: String, percent: Int): Notification {
        val builder = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            Notification.Builder(this, CHANNEL_ID)
        } else {
            @Suppress("DEPRECATION")
            Notification.Builder(this)
        }
        return builder
            .setContentTitle("ARM Recomp Launcher")
            .setContentText(text)
            .setSmallIcon(android.R.drawable.stat_sys_download)
            .setOnlyAlertOnce(true)
            .setProgress(100, percent.coerceIn(0, 100), false)
            .build()
    }

    private fun updateNotification(text: String, percent: Int) {
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        nm.notify(NOTIF_ID, buildNotification(text, percent))
    }

    override fun onDestroy() {
        cancelled = true
        executor.shutdownNow()
        super.onDestroy()
    }

    companion object {
        private const val CHANNEL_ID = "armrecomp_setup_channel"
        private const val NOTIF_ID = 4102
    }
}

