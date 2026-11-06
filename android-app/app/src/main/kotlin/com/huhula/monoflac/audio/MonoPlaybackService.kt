package com.huhula.monoflac.audio

import android.content.Intent
import androidx.annotation.OptIn
import androidx.media3.common.util.UnstableApi
import androidx.media3.session.MediaSession
import androidx.media3.session.MediaSessionService

@OptIn(UnstableApi::class)
class MonoPlaybackService : MediaSessionService() {

    override fun onCreate() {
        super.onCreate()
        AudioEngine.sharedMediaSession?.let { session ->
            if (!sessions.contains(session)) {
                addSession(session)
            }
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        AudioEngine.sharedMediaSession?.let { session ->
            if (!sessions.contains(session)) {
                addSession(session)
            }
        }
        return super.onStartCommand(intent, flags, startId)
    }

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? {
        return AudioEngine.sharedMediaSession
    }

    override fun onTaskRemoved(rootIntent: Intent?) {
        val player = AudioEngine.sharedPlayer
        if (player == null || !player.playWhenReady || player.mediaItemCount == 0) {
            stopSelf()
        }
    }

    override fun onDestroy() {
        super.onDestroy()
    }
}
