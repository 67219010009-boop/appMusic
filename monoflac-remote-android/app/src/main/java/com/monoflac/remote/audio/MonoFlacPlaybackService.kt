package com.monoflac.remote.audio

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.Bundle
import android.os.Looper
import androidx.annotation.OptIn
import androidx.core.app.NotificationCompat
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.util.UnstableApi
import androidx.media3.datasource.okhttp.OkHttpDataSource
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.exoplayer.source.DefaultMediaSourceFactory
import androidx.media3.session.CommandButton
import androidx.media3.session.DefaultMediaNotificationProvider
import androidx.media3.session.MediaSession
import androidx.media3.session.MediaSessionService
import androidx.media3.session.SessionCommand
import androidx.media3.session.SessionResult
import com.google.common.collect.ImmutableList
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import com.monoflac.remote.MainActivity
import com.monoflac.remote.R
import okhttp3.OkHttpClient
import java.util.concurrent.TimeUnit

@OptIn(UnstableApi::class)
class MonoFlacPlaybackService : MediaSessionService() {
    private lateinit var engine: RemotePlayerEngine
    private var exoPlayer: ExoPlayer? = null
    private var hybridPlayer: HybridMediaPlayer? = null
    private var mediaSession: MediaSession? = null
    private var isForegroundStarted: Boolean = false

    private val cmdCycleRepeat = SessionCommand(ACTION_CYCLE_REPEAT, Bundle.EMPTY)
    private val cmdToggleShuffle = SessionCommand(ACTION_TOGGLE_SHUFFLE, Bundle.EMPTY)

    override fun onCreate() {
        super.onCreate()
        isRunning = true
        ensureNotificationChannel()

        engine = RemotePlayerEngine.getInstance(this)
        val okHttp = OkHttpClient.Builder()
            .connectTimeout(10, TimeUnit.SECONDS)
            .readTimeout(30, TimeUnit.SECONDS)
            .build()
        val dsFactory = OkHttpDataSource.Factory(okHttp)
        val exo = ExoPlayer.Builder(this)
            .setMediaSourceFactory(DefaultMediaSourceFactory(dsFactory))
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(C.USAGE_MEDIA)
                    .setContentType(C.AUDIO_CONTENT_TYPE_MUSIC)
                    .build(),
                true
            )
            .setHandleAudioBecomingNoisy(true)
            .build()
        exoPlayer = exo
        engine.attachExoPlayer(exo)

        val hybrid = HybridMediaPlayer(Looper.getMainLooper(), engine)
        hybridPlayer = hybrid

        val contentIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java).apply {
                flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
            },
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )

        val session = MediaSession.Builder(this, hybrid)
            .setSessionActivity(contentIntent)
            .setCallback(object : MediaSession.Callback {
                override fun onConnect(
                    session: MediaSession,
                    controller: MediaSession.ControllerInfo
                ): MediaSession.ConnectionResult {
                    val sessionCommands = MediaSession.ConnectionResult.DEFAULT_SESSION_COMMANDS
                        .buildUpon()
                        .add(cmdCycleRepeat)
                        .add(cmdToggleShuffle)
                        .build()
                    return MediaSession.ConnectionResult.AcceptedResultBuilder(session)
                        .setAvailableSessionCommands(sessionCommands)
                        .build()
                }

                override fun onCustomCommand(
                    session: MediaSession,
                    controller: MediaSession.ControllerInfo,
                    customCommand: SessionCommand,
                    args: Bundle
                ): ListenableFuture<SessionResult> {
                    when (customCommand.customAction) {
                        ACTION_CYCLE_REPEAT -> engine.cyclePlayMode()
                        ACTION_TOGGLE_SHUFFLE -> engine.toggleShuffle()
                    }
                    updateCustomLayout()
                    return Futures.immediateFuture(SessionResult(SessionResult.RESULT_SUCCESS))
                }
            })
            .build()
        mediaSession = session

        val provider = DefaultMediaNotificationProvider.Builder(this)
            .setChannelId(CHANNEL_ID)
            .setNotificationId(NOTIFICATION_ID)
            .build()
        provider.setSmallIcon(R.drawable.ic_notif_music)
        setMediaNotificationProvider(provider)

        engine.onSessionStateChanged = {
            hybrid.refreshState()
            updateCustomLayout()
        }
        updateCustomLayout()
        engine.ensureConnected()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent == null) {
            stopSelf()
            return START_NOT_STICKY
        }
        // Only promote on first start so subsequent intents do not clobber MediaStyle notification
        if (!isForegroundStarted) {
            val notif = buildBootstrapNotification()
            try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    startForeground(NOTIFICATION_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK)
                } else {
                    startForeground(NOTIFICATION_ID, notif)
                }
                isForegroundStarted = true
            } catch (_: Exception) {
                stopSelf()
                return START_NOT_STICKY
            }
        }
        engine.ensureConnected()
        super.onStartCommand(intent, flags, startId)
        return START_NOT_STICKY
    }

    private fun updateCustomLayout() {
        val session = mediaSession ?: return
        val ps = engine.uiState.value.playerState
        val repeatIcon = when (ps.playMode) {
            0 -> R.drawable.ic_notif_repeat_off
            2 -> R.drawable.ic_notif_repeat_one
            else -> R.drawable.ic_notif_repeat_all
        }
        val repeatName = when (ps.playMode) {
            0 -> "Repeat: Off"
            2 -> "Repeat: One"
            else -> "Repeat: All"
        }
        val shuffleIcon = if (ps.shuffle) R.drawable.ic_notif_shuffle_on else R.drawable.ic_notif_shuffle_off
        val shuffleName = if (ps.shuffle) "Shuffle: On" else "Shuffle: Off"

        val repeatBtn = CommandButton.Builder()
            .setDisplayName(repeatName)
            .setIconResId(repeatIcon)
            .setSessionCommand(cmdCycleRepeat)
            .build()
        val shuffleBtn = CommandButton.Builder()
            .setDisplayName(shuffleName)
            .setIconResId(shuffleIcon)
            .setSessionCommand(cmdToggleShuffle)
            .build()
        session.setCustomLayout(ImmutableList.of(repeatBtn, shuffleBtn))
    }

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? = mediaSession

    // Keep service alive while paused / minimized / split-screen — override default Media3 dismissal
    override fun onUpdateNotification(session: MediaSession, startInForegroundRequired: Boolean) {
        runCatching {
            super.onUpdateNotification(session, true)
        }
    }

    override fun onTaskRemoved(rootIntent: Intent?) {
        // User swiped the app away from Recents -> stop cleanly & remove notification
        engine.shutdownForTaskRemoved()
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf()
        super.onTaskRemoved(rootIntent)
    }

    override fun onDestroy() {
        isForegroundStarted = false
        isRunning = false
        engine.onSessionStateChanged = null
        exoPlayer?.let {
            engine.detachExoPlayer(it)
            it.release()
            exoPlayer = null
        }
        mediaSession?.release()
        mediaSession = null
        hybridPlayer = null
        super.onDestroy()
    }

    private fun ensureNotificationChannel() {
        val mgr = getSystemService(NotificationManager::class.java) ?: return
        val existing = mgr.getNotificationChannel(CHANNEL_ID)
        if (existing == null) {
            val ch = NotificationChannel(
                CHANNEL_ID,
                "MonoFLAC Playback",
                NotificationManager.IMPORTANCE_LOW
            ).apply {
                description = "Persistent remote control and streaming playback notification"
                setShowBadge(false)
            }
            mgr.createNotificationChannel(ch)
        }
    }

    private fun buildBootstrapNotification(): Notification {
        val st = engine.uiState.value
        val track = st.displayedTrack
        val openApp = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_notif_music)
            .setContentTitle(track.title.ifBlank { "MonoFLAC Remote" })
            .setContentText(track.artist.ifBlank { st.statusMessage })
            .setContentIntent(openApp)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .build()
    }

    companion object {
        const val CHANNEL_ID = "monoflac_playback"
        const val NOTIFICATION_ID = 1001
        const val ACTION_CYCLE_REPEAT = "com.monoflac.remote.CYCLE_REPEAT"
        const val ACTION_TOGGLE_SHUFFLE = "com.monoflac.remote.TOGGLE_SHUFFLE"

        @Volatile
        var isRunning: Boolean = false
    }
}
