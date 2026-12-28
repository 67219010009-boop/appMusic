package com.monoflac.remote.ui

import android.app.Application
import android.content.Intent
import androidx.core.content.ContextCompat
import androidx.lifecycle.AndroidViewModel
import com.monoflac.remote.audio.MonoFlacPlaybackService
import com.monoflac.remote.audio.RemotePlayerEngine
import com.monoflac.remote.audio.RemoteUiState
import com.monoflac.remote.data.ConnectionConfig
import com.monoflac.remote.data.OutputMode
import com.monoflac.remote.data.PlaybackClock
import com.monoflac.remote.data.StreamQuality
import com.monoflac.remote.data.TrackSummary
import kotlinx.coroutines.flow.StateFlow

class MainViewModel(application: Application) : AndroidViewModel(application) {
    private val engine = RemotePlayerEngine.getInstance(application)

    val api = engine.api
    val uiState: StateFlow<RemoteUiState> = engine.uiState
    val clock: StateFlow<PlaybackClock> = engine.clock

    init {
        startKeepAliveService()
    }

    private fun startKeepAliveService() {
        if (MonoFlacPlaybackService.isRunning) return
        val app = getApplication<Application>()
        val intent = Intent(app, MonoFlacPlaybackService::class.java)
        runCatching {
            ContextCompat.startForegroundService(app, intent)
        }
    }

    fun applyPairingUri(raw: String): Boolean {
        val ok = engine.applyPairingUri(raw)
        if (ok) startKeepAliveService()
        return ok
    }

    fun requestPairingFromIntent(raw: String) = engine.requestPairingFromIntent(raw)

    fun confirmPendingPairing(): Boolean {
        val ok = engine.confirmPendingPairing()
        if (ok) startKeepAliveService()
        return ok
    }

    fun dismissPendingPairing() = engine.dismissPendingPairing()

    fun saveConfigAndConnect(config: ConnectionConfig) {
        engine.saveConfigAndConnect(config)
        startKeepAliveService()
    }

    fun updateStreamQuality(quality: StreamQuality) = engine.updateStreamQuality(quality)
    fun setConnectionSheetVisible(visible: Boolean) = engine.setConnectionSheetVisible(visible)
    fun setQrScannerVisible(visible: Boolean) = engine.setQrScannerVisible(visible)
    fun updateSearchQuery(q: String) = engine.updateSearchQuery(q)
    fun toggleSubtitle(kind: String) = engine.toggleSubtitle(kind)
    fun probeAllRoutes() = engine.probeAllRoutes()
    fun selectPlaylist(name: String) = engine.selectPlaylist(name)
    fun refreshPlaylists() = engine.refreshPlaylists()
    fun switchOutputMode(target: OutputMode) = engine.switchOutputMode(target)
    fun playTrack(track: TrackSummary, playlist: String = uiState.value.selectedPlaylist) = engine.playTrack(track, playlist)
    fun togglePlayPause() = engine.togglePlayPause()
    fun nextTrack() = engine.nextTrack()
    fun previousTrack() = engine.previousTrack()
    fun seekTo(positionSec: Double) = engine.seekTo(positionSec)
    fun setPcVolume(volume: Double) = engine.setPcVolume(volume)
    fun adjustPcVolumeBy(delta: Double) = engine.adjustPcVolumeBy(delta)
    fun togglePcMute() = engine.togglePcMute()
    fun setPcSpatial(enabled: Boolean) = engine.setPcSpatial(enabled)
    fun togglePcSpatial() = engine.togglePcSpatial()
    fun cyclePlayMode() = engine.cyclePlayMode()
    fun toggleShuffle() = engine.toggleShuffle()
    fun coverUrlFor(playlist: String, index: Int, track: TrackSummary? = null): String? =
        engine.coverUrlFor(playlist, index, track)
}
