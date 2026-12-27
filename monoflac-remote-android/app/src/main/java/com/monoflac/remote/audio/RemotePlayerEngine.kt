package com.monoflac.remote.audio

import android.content.Context
import android.net.Uri
import android.os.SystemClock
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import androidx.media3.exoplayer.ExoPlayer
import com.monoflac.remote.data.*
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import okhttp3.Request
import org.json.JSONObject
import kotlin.math.abs
import kotlin.random.Random

data class RouteProbeStatus(
    val lanOk: Boolean? = null,
    val tailscaleOk: Boolean? = null,
    val tunnelOk: Boolean? = null
)

data class RemoteUiState(
    val config: ConnectionConfig = ConnectionConfig(),
    val activeRoute: ActiveRoute = ActiveRoute.OFFLINE,
    val activeBaseUrl: String = "",
    val outputMode: OutputMode = OutputMode.PC,
    val playerState: PlayerState = PlayerState(),
    val playlists: List<PlaylistSummary> = emptyList(),
    val selectedPlaylist: String = "Default",
    val tracks: List<TrackSummary> = emptyList(),
    val searchQuery: String = "",
    val lyrics: LyricsPayload = LyricsPayload(),
    val showRomaji: Boolean = true,
    val showThai: Boolean = true,
    val showEnglish: Boolean = false,
    val phonePlaying: Boolean = false,
    val phoneTrack: TrackSummary? = null,
    val phonePlaylist: String = "Default",
    val phoneTrackIndex: Int = -1,
    val phoneDurationSec: Double = 0.0,
    val isConnecting: Boolean = false,
    val statusMessage: String = "Tap route badge to pair with PC",
    val probeStatus: RouteProbeStatus = RouteProbeStatus(),
    val showConnectionSheet: Boolean = false,
    val showQrScanner: Boolean = false
) {
    val displayedTrack: TrackSummary
        get() = if (outputMode == OutputMode.PHONE && phoneTrack != null) phoneTrack else playerState.track

    val displayedPlaylist: String
        get() = if (outputMode == OutputMode.PHONE) phonePlaylist else playerState.playlist

    val displayedTrackIndex: Int
        get() = if (outputMode == OutputMode.PHONE) phoneTrackIndex else playerState.trackIndex

    val displayedDurationSec: Double
        get() = if (outputMode == OutputMode.PHONE && phoneDurationSec > 0.0) phoneDurationSec
        else if (outputMode == OutputMode.PHONE && phoneTrack != null) phoneTrack.duration
        else playerState.duration

    val displayedIsPlaying: Boolean
        get() = if (outputMode == OutputMode.PHONE) phonePlaying else playerState.isPlaying
}

/**
 * Process-scoped playback & PC-remote engine shared by MonoFlacPlaybackService (always-alive
 * foreground service) and MainViewModel (thin UI adapter). Keeps LAN/Tailscale/Tunnel polling
 * and ExoPlayer streaming alive across split-screen, minimize, and screen-off until the user
 * swipes the app away from Recents.
 */
class RemotePlayerEngine private constructor(context: Context) {
    private val appContext = context.applicationContext
    private val settings = SettingsStore(appContext)
    val api = MonoFlacApiClient()

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    private val _uiState = MutableStateFlow(RemoteUiState())
    val uiState: StateFlow<RemoteUiState> = _uiState.asStateFlow()

    // Decoupled high-frequency playback clock so ticking time never recomposes lists or chrome.
    private val _clock = MutableStateFlow(PlaybackClock())
    val clock: StateFlow<PlaybackClock> = _clock.asStateFlow()

    @Volatile
    var onSessionStateChanged: (() -> Unit)? = null

    private var exoPlayer: ExoPlayer? = null
    private var pollJob: Job? = null
    private var lastLoadedLyricsKey: String = ""
    private var phoneTranscodeOffsetSec: Double = 0.0
    private var phoneActiveQuality: String = "lossless"
    private var lastMirrorSyncMs: Long = 0L

    private val artworkCache = object : LinkedHashMap<String, ByteArray>(8, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ByteArray>?): Boolean =
            size > 8
    }
    private val inFlightArtwork = mutableSetOf<String>()

    private val exoListener = object : Player.Listener {
        override fun onIsPlayingChanged(isPlaying: Boolean) {
            val st = _uiState.value
            if (st.phonePlaying != isPlaying) {
                _uiState.update { it.copy(phonePlaying = isPlaying) }
            }
            if (st.outputMode == OutputMode.PHONE) {
                val ctrl = exoPlayer
                if (ctrl != null) {
                    val pos = currentPhonePositionSec(ctrl)
                    val dur = if (ctrl.duration > 0L) ctrl.duration / 1000.0 else st.phoneDurationSec
                    updateClock(pos, dur, isPlaying, force = true)
                    sendPhoneMirrorSync(true, st.phonePlaylist, st.phoneTrackIndex, pos, isPlaying)
                }
                notifySessionChanged()
            }
        }

        override fun onPlaybackStateChanged(playbackState: Int) {
            if (playbackState == Player.STATE_READY && _uiState.value.outputMode == OutputMode.PHONE) {
                val ctrl = exoPlayer ?: return
                val dur = if (ctrl.duration > 0L) ctrl.duration / 1000.0 else _uiState.value.phoneDurationSec
                if (dur > 0.0 && abs(dur - _uiState.value.phoneDurationSec) > 0.25) {
                    _uiState.update { it.copy(phoneDurationSec = dur) }
                    updateClock(currentPhonePositionSec(ctrl), dur, ctrl.isPlaying, force = true)
                    notifySessionChanged()
                }
            } else if (playbackState == Player.STATE_ENDED && _uiState.value.outputMode == OutputMode.PHONE) {
                handlePhoneTrackEnded()
            }
        }
    }

    init {
        val cfg = settings.loadConfig()
        val (ro, th, en) = settings.loadLyricsPrefs()
        _uiState.update {
            it.copy(
                config = cfg,
                showRomaji = ro,
                showThai = th,
                showEnglish = en,
                showConnectionSheet = !cfg.hasAnyUrl
            )
        }
        if (cfg.hasAnyUrl) {
            connectAndRefresh()
        }
    }

    fun attachExoPlayer(player: ExoPlayer) {
        exoPlayer?.removeListener(exoListener)
        exoPlayer = player
        player.addListener(exoListener)
        notifySessionChanged()
    }

    fun detachExoPlayer(player: ExoPlayer) {
        if (exoPlayer === player) {
            player.removeListener(exoListener)
            exoPlayer = null
        }
    }

    fun currentPosSec(): Double = _clock.value.currentPosSec(SystemClock.elapsedRealtime())

    fun getCachedArtworkBytes(playlist: String, index: Int): ByteArray? {
        val url = coverUrlFor(playlist, index) ?: return null
        return synchronized(artworkCache) { artworkCache[url] }
    }

    private fun ensureArtworkCached(playlist: String, index: Int) {
        val url = coverUrlFor(playlist, index) ?: return
        synchronized(artworkCache) {
            if (artworkCache.containsKey(url) || !inFlightArtwork.add(url)) return
        }
        scope.launch {
            val bytes = withContext(Dispatchers.IO) {
                runCatching {
                    val req = Request.Builder().url(url).get().build()
                    api.okHttp.newCall(req).execute().use { resp ->
                        if (!resp.isSuccessful) return@use null
                        resp.body?.bytes()
                    }
                }.getOrNull()
            }
            synchronized(artworkCache) {
                inFlightArtwork.remove(url)
                if (bytes != null && bytes.isNotEmpty()) {
                    artworkCache[url] = bytes
                }
            }
            if (bytes != null && bytes.isNotEmpty()) {
                val st = _uiState.value
                if (st.displayedPlaylist == playlist && st.displayedTrackIndex == index) {
                    notifySessionChanged()
                }
            }
        }
    }

    private fun notifySessionChanged() {
        onSessionStateChanged?.invoke()
    }

    private fun updateClock(posSec: Double, durationSec: Double, isPlaying: Boolean, force: Boolean = false) {
        val now = SystemClock.elapsedRealtime()
        val cur = _clock.value
        val predicted = cur.currentPosSec(now)
        val changed = force ||
            cur.isPlaying != isPlaying ||
            abs(cur.durationSec - durationSec) >= 0.05 ||
            abs(predicted - posSec) >= 0.25
        if (!changed) return

        val stateChangedForNotif = force ||
            cur.isPlaying != isPlaying ||
            abs(cur.durationSec - durationSec) >= 0.5 ||
            abs(predicted - posSec) >= 1.2

        _clock.value = PlaybackClock(
            anchorPosSec = posSec.coerceAtLeast(0.0),
            anchorRealtimeMs = now,
            durationSec = durationSec.coerceAtLeast(0.0),
            isPlaying = isPlaying
        )
        if (stateChangedForNotif) {
            notifySessionChanged()
        }
    }

    private fun currentPhonePositionSec(ctrl: ExoPlayer): Double {
        val rawPos = ctrl.currentPosition.coerceAtLeast(0L) / 1000.0
        return if (phoneActiveQuality == "lossless") rawPos else phoneTranscodeOffsetSec + rawPos
    }

    private fun sendPhoneMirrorSync(active: Boolean, playlist: String, index: Int, posSec: Double, playing: Boolean) {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        lastMirrorSyncMs = SystemClock.elapsedRealtime()
        scope.launch {
            val body = JSONObject()
                .put("active", active)
                .put("playlist", playlist)
                .put("index", index)
                .put("position", posSec.coerceAtLeast(0.0))
                .put("playing", playing)
            api.postControl(st.activeBaseUrl, st.config.token, "sync_phone", body)
        }
    }

    private fun handlePhoneTrackEnded() {
        val st = _uiState.value
        val list = st.tracks
        if (list.isEmpty()) return
        val mode = st.playerState.playMode
        when {
            mode == 2 && st.phoneTrack != null -> {
                startPhoneStream(st.phonePlaylist, st.phoneTrackIndex, st.phoneTrack, 0.0)
            }
            st.playerState.shuffle && list.size > 1 -> {
                val curPos = list.indexOfFirst { it.index == st.phoneTrackIndex }
                var nextPos = Random.nextInt(list.size - 1)
                if (curPos >= 0 && nextPos >= curPos) nextPos++
                val next = list[nextPos]
                startPhoneStream(st.selectedPlaylist, next.index, next, 0.0)
            }
            else -> {
                val curPos = list.indexOfFirst { it.index == st.phoneTrackIndex }
                val nextPos = curPos + 1
                if (nextPos >= list.size) {
                    if (mode == 1) {
                        val first = list[0]
                        startPhoneStream(st.selectedPlaylist, first.index, first, 0.0)
                    } else {
                        exoPlayer?.pause()
                        updateClock(0.0, st.phoneDurationSec, false, force = true)
                    }
                } else {
                    val next = list[nextPos]
                    startPhoneStream(st.selectedPlaylist, next.index, next, 0.0)
                }
            }
        }
    }

    fun applyPairingUri(raw: String): Boolean {
        val parsed = PairingUriParser.parse(raw) ?: return false
        val merged = ConnectionConfig(
            lanUrl = parsed.lanUrl.ifBlank { _uiState.value.config.lanUrl },
            tailscaleUrl = parsed.tailscaleUrl.ifBlank { _uiState.value.config.tailscaleUrl },
            tunnelUrl = parsed.tunnelUrl.ifBlank { _uiState.value.config.tunnelUrl },
            token = parsed.token.ifBlank { _uiState.value.config.token },
            routePreference = parsed.routePreference,
            streamQuality = _uiState.value.config.streamQuality
        )
        saveConfigAndConnect(merged)
        _uiState.update { it.copy(showQrScanner = false, showConnectionSheet = false) }
        return true
    }

    fun saveConfigAndConnect(config: ConnectionConfig) {
        settings.saveConfig(config)
        _uiState.update { it.copy(config = config, showConnectionSheet = false) }
        connectAndRefresh()
    }

    fun updateStreamQuality(quality: StreamQuality) {
        val updated = _uiState.value.config.copy(streamQuality = quality)
        settings.saveConfig(updated)
        _uiState.update { it.copy(config = updated) }
    }

    fun setConnectionSheetVisible(visible: Boolean) {
        _uiState.update { it.copy(showConnectionSheet = visible) }
        if (visible) probeAllRoutes()
    }

    fun setQrScannerVisible(visible: Boolean) {
        _uiState.update { it.copy(showQrScanner = visible) }
    }

    fun updateSearchQuery(q: String) {
        _uiState.update { it.copy(searchQuery = q) }
    }

    fun toggleSubtitle(kind: String) {
        _uiState.update {
            val next = when (kind) {
                "ro" -> it.copy(showRomaji = !it.showRomaji)
                "th" -> it.copy(showThai = !it.showThai)
                "en" -> it.copy(showEnglish = !it.showEnglish)
                else -> it
            }
            settings.saveLyricsPrefs(next.showRomaji, next.showThai, next.showEnglish)
            next
        }
    }

    fun probeAllRoutes() {
        val cfg = _uiState.value.config
        scope.launch {
            _uiState.update { it.copy(probeStatus = RouteProbeStatus()) }
            val lanOk = if (cfg.lanUrl.isNotBlank()) api.ping(cfg.lanUrl) else null
            val tsOk = if (cfg.tailscaleUrl.isNotBlank()) api.ping(cfg.tailscaleUrl) else null
            val tunOk = if (cfg.tunnelUrl.isNotBlank()) api.ping(cfg.tunnelUrl) else null
            _uiState.update { it.copy(probeStatus = RouteProbeStatus(lanOk, tsOk, tunOk)) }
        }
    }

    fun ensureConnected() {
        if (pollJob?.isActive != true && _uiState.value.config.hasAnyUrl) {
            connectAndRefresh()
        }
    }

    fun connectAndRefresh() {
        pollJob?.cancel()
        val cfg = _uiState.value.config
        if (!cfg.hasAnyUrl) {
            _uiState.update {
                it.copy(activeRoute = ActiveRoute.OFFLINE, activeBaseUrl = "", statusMessage = "No PC URL configured")
            }
            notifySessionChanged()
            return
        }

        pollJob = scope.launch {
            _uiState.update { it.copy(isConnecting = true, statusMessage = "Connecting...") }
            val resolved = RouteResolver.resolve(cfg) { api.ping(it) }
            if (resolved == null) {
                _uiState.update {
                    it.copy(
                        isConnecting = false,
                        activeRoute = ActiveRoute.OFFLINE,
                        activeBaseUrl = "",
                        statusMessage = "Unreachable — check PC, Tailscale, or Tunnel"
                    )
                }
                notifySessionChanged()
                return@launch
            }
            _uiState.update {
                it.copy(
                    isConnecting = false,
                    activeRoute = resolved.route,
                    activeBaseUrl = resolved.baseUrl,
                    statusMessage = "Connected via ${resolved.route.label}"
                )
            }
            notifySessionChanged()
            loadPlaylistsAndTracks(resolved.baseUrl, cfg.token)

            var failCount = 0
            while (isActive) {
                val st = _uiState.value

                if (st.outputMode == OutputMode.PHONE) {
                    exoPlayer?.let { mc ->
                        val pos = currentPhonePositionSec(mc)
                        val dur = if (mc.duration > 0L) mc.duration / 1000.0 else st.phoneTrack?.duration ?: 0.0
                        if (abs(st.phoneDurationSec - dur) > 0.25 || st.phonePlaying != mc.isPlaying) {
                            _uiState.update { it.copy(phonePlaying = mc.isPlaying, phoneDurationSec = dur) }
                            notifySessionChanged()
                        }
                        updateClock(pos, dur, mc.isPlaying)

                        val now = SystemClock.elapsedRealtime()
                        if (st.phoneTrackIndex >= 0 && now - lastMirrorSyncMs >= 500L) {
                            sendPhoneMirrorSync(true, st.phonePlaylist, st.phoneTrackIndex, pos, mc.isPlaying)
                        }
                    }
                } else {
                    val remote = api.getState(st.activeBaseUrl, st.config.token)
                    if (remote != null) {
                        failCount = 0
                        val changed = !st.playerState.sameDiscreteStateAs(remote)
                        if (changed) {
                            _uiState.update { it.copy(playerState = remote) }
                            notifySessionChanged()
                        }
                        updateClock(remote.position, remote.duration, remote.isPlaying, force = changed)
                        if (remote.trackIndex >= 0) {
                            ensureArtworkCached(remote.playlist, remote.trackIndex)
                            ensureLyricsLoaded(remote.playlist, remote.trackIndex)
                        }
                    } else {
                        failCount++
                        if (failCount >= 3) {
                            val reResolved = RouteResolver.resolve(_uiState.value.config) { api.ping(it) }
                            if (reResolved != null) {
                                failCount = 0
                                _uiState.update {
                                    it.copy(
                                        activeRoute = reResolved.route,
                                        activeBaseUrl = reResolved.baseUrl,
                                        statusMessage = "Switched to ${reResolved.route.label}"
                                    )
                                }
                            } else {
                                _uiState.update {
                                    it.copy(activeRoute = ActiveRoute.OFFLINE, statusMessage = "Connection lost")
                                }
                                notifySessionChanged()
                            }
                        }
                    }
                }
                delay(500L)
            }
        }
    }

    private suspend fun loadPlaylistsAndTracks(baseUrl: String, token: String) {
        val plRes = api.getPlaylists(baseUrl, token) ?: return
        val (active, list) = plRes
        val chosen = _uiState.value.selectedPlaylist.takeIf { name -> list.any { it.name == name } } ?: active
        val tracks = api.getTracks(baseUrl, token, chosen).orEmpty()
        _uiState.update { it.copy(playlists = list, selectedPlaylist = chosen, tracks = tracks) }
    }

    fun selectPlaylist(name: String) {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        _uiState.update { it.copy(selectedPlaylist = name) }
        scope.launch {
            val tracks = api.getTracks(st.activeBaseUrl, st.config.token, name).orEmpty()
            _uiState.update { it.copy(tracks = tracks) }
        }
    }

    private fun ensureLyricsLoaded(playlist: String, index: Int) {
        val key = "$playlist::$index"
        if (key == lastLoadedLyricsKey) return
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank() || index < 0) return
        lastLoadedLyricsKey = key
        scope.launch {
            val payload = api.getLyrics(st.activeBaseUrl, st.config.token, playlist, index)
            if (payload != null && lastLoadedLyricsKey == key) {
                _uiState.update { it.copy(lyrics = payload) }
            }
        }
    }

    fun switchOutputMode(target: OutputMode) {
        val st = _uiState.value
        if (target == st.outputMode) return

        if (target == OutputMode.PHONE) {
            val idx = st.playerState.trackIndex
            val pl = st.playerState.playlist
            val pos = currentPosSec()
            _uiState.update { it.copy(outputMode = OutputMode.PHONE) }
            notifySessionChanged()
            scope.launch {
                if (st.activeBaseUrl.isNotBlank() && st.playerState.isPlaying) {
                    api.postControl(st.activeBaseUrl, st.config.token, "pause")
                }
                if (idx >= 0) {
                    startPhoneStream(pl, idx, st.playerState.track, pos)
                }
            }
        } else {
            val pos = currentPosSec()
            val pl = st.phonePlaylist
            val idx = st.phoneTrackIndex
            exoPlayer?.pause()
            _uiState.update { it.copy(outputMode = OutputMode.PC, phonePlaying = false) }
            notifySessionChanged()
            scope.launch {
                if (st.activeBaseUrl.isNotBlank()) {
                    api.postControl(
                        st.activeBaseUrl,
                        st.config.token,
                        "sync_phone",
                        JSONObject().put("active", false)
                    )
                    if (idx >= 0) {
                        val body = JSONObject().put("playlist", pl).put("index", idx).put("position", pos)
                        api.postControl(st.activeBaseUrl, st.config.token, "play", body)?.let { ps ->
                            _uiState.update { it.copy(playerState = ps) }
                            updateClock(ps.position, ps.duration, ps.isPlaying, force = true)
                            notifySessionChanged()
                        }
                    }
                }
            }
        }
    }

    private fun startPhoneStream(playlist: String, index: Int, track: TrackSummary, startSec: Double) {
        val st = _uiState.value
        val ctrl = exoPlayer ?: return
        if (st.activeBaseUrl.isBlank() || index < 0) return

        val effQuality = st.config.streamQuality.resolveForRoute(st.activeRoute)
        phoneActiveQuality = effQuality
        phoneTranscodeOffsetSec = if (effQuality == "lossless") 0.0 else startSec

        val streamUrl = api.buildStreamUrl(st.activeBaseUrl, st.config.token, playlist, index, effQuality, startSec)
        val coverUrl = api.buildCoverUrl(st.activeBaseUrl, st.config.token, playlist, index)
        val item = MediaItem.Builder()
            .setUri(streamUrl)
            .setMediaMetadata(
                MediaMetadata.Builder()
                    .setTitle(track.title.ifBlank { "Track ${index + 1}" })
                    .setArtist(track.artist)
                    .setAlbumTitle(track.album)
                    .setArtworkUri(Uri.parse(coverUrl))
                    .build()
            )
            .build()

        ctrl.setMediaItem(item)
        ctrl.prepare()
        if (effQuality == "lossless" && startSec > 0.2) {
            ctrl.seekTo((startSec * 1000.0).toLong())
        }
        ctrl.play()

        _uiState.update {
            it.copy(
                phoneTrack = track,
                phonePlaylist = playlist,
                phoneTrackIndex = index,
                phoneDurationSec = track.duration,
                phonePlaying = true
            )
        }
        updateClock(startSec, track.duration, true, force = true)
        ensureArtworkCached(playlist, index)
        sendPhoneMirrorSync(true, playlist, index, startSec, true)
        ensureLyricsLoaded(playlist, index)
        notifySessionChanged()
    }

    fun playTrack(track: TrackSummary, playlist: String = _uiState.value.selectedPlaylist) {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            startPhoneStream(playlist, track.index, track, 0.0)
        } else {
            scope.launch {
                val body = JSONObject().put("playlist", playlist).put("index", track.index).put("position", 0.0)
                api.postControl(st.activeBaseUrl, st.config.token, "play", body)?.let { ps ->
                    _uiState.update { it.copy(playerState = ps) }
                    updateClock(ps.position, ps.duration, ps.isPlaying, force = true)
                    ensureArtworkCached(ps.playlist, ps.trackIndex)
                    ensureLyricsLoaded(ps.playlist, ps.trackIndex)
                    notifySessionChanged()
                }
            }
        }
    }

    fun togglePlayPause() {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            val ctrl = exoPlayer ?: return
            if (ctrl.isPlaying) ctrl.pause() else ctrl.play()
        } else {
            sendPcControl("toggle")
        }
    }

    fun nextTrack() {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            val list = st.tracks
            if (list.isEmpty()) return
            val curPos = list.indexOfFirst { it.index == st.phoneTrackIndex }
            val next = if (st.playerState.shuffle && list.size > 1) {
                var r = Random.nextInt(list.size - 1)
                if (curPos >= 0 && r >= curPos) r++
                list[r]
            } else {
                list[(curPos + 1).coerceAtLeast(0) % list.size]
            }
            startPhoneStream(st.selectedPlaylist, next.index, next, 0.0)
        } else {
            sendPcControl("next")
        }
    }

    fun previousTrack() {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            val list = st.tracks
            if (list.isEmpty()) return
            if (currentPosSec() > 5.0) {
                seekTo(0.0)
                return
            }
            val curPos = list.indexOfFirst { it.index == st.phoneTrackIndex }
            val prevPos = if (curPos <= 0) list.lastIndex else curPos - 1
            val prev = list[prevPos]
            startPhoneStream(st.selectedPlaylist, prev.index, prev, 0.0)
        } else {
            sendPcControl("prev")
        }
    }

    fun seekTo(positionSec: Double) {
        val st = _uiState.value
        val dur = st.displayedDurationSec
        val clamped = if (dur > 0.0) positionSec.coerceIn(0.0, dur) else positionSec.coerceAtLeast(0.0)
        if (st.outputMode == OutputMode.PHONE) {
            if (phoneActiveQuality == "lossless") {
                exoPlayer?.seekTo((clamped * 1000.0).toLong())
                updateClock(clamped, dur, st.phonePlaying, force = true)
                sendPhoneMirrorSync(true, st.phonePlaylist, st.phoneTrackIndex, clamped, st.phonePlaying)
            } else {
                st.phoneTrack?.let { startPhoneStream(st.phonePlaylist, st.phoneTrackIndex, it, clamped) }
            }
        } else {
            updateClock(clamped, dur, st.playerState.isPlaying, force = true)
            sendPcControl("seek", JSONObject().put("position", clamped))
        }
    }

    fun setPcVolume(volume: Double) {
        val v = volume.coerceIn(0.0, 1.0)
        _uiState.update { it.copy(playerState = it.playerState.copy(volume = v)) }
        sendPcControl("volume", JSONObject().put("volume", v))
    }

    fun adjustPcVolumeBy(delta: Double) {
        setPcVolume(_uiState.value.playerState.volume + delta)
    }

    fun togglePcMute() {
        sendPcControl("mute", JSONObject().put("muted", !_uiState.value.playerState.pcMuted))
    }

    fun cyclePlayMode() {
        val ps = _uiState.value.playerState
        val nextMode = (ps.playMode + 1) % 3
        _uiState.update { it.copy(playerState = it.playerState.copy(playMode = nextMode)) }
        notifySessionChanged()
        sendPcControl("mode", JSONObject().put("play_mode", nextMode).put("shuffle", ps.shuffle))
    }

    fun toggleShuffle() {
        val ps = _uiState.value.playerState
        val nextShuffle = !ps.shuffle
        _uiState.update { it.copy(playerState = it.playerState.copy(shuffle = nextShuffle)) }
        notifySessionChanged()
        sendPcControl("mode", JSONObject().put("play_mode", ps.playMode).put("shuffle", nextShuffle))
    }

    fun coverUrlFor(playlist: String, index: Int): String? {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank() || index < 0) return null
        return api.buildCoverUrl(st.activeBaseUrl, st.config.token, playlist, index)
    }

    private fun sendPcControl(action: String, payload: JSONObject = JSONObject()) {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        scope.launch {
            api.postControl(st.activeBaseUrl, st.config.token, action, payload)?.let { ps ->
                _uiState.update { it.copy(playerState = ps) }
                updateClock(ps.position, ps.duration, ps.isPlaying, force = true)
                ensureArtworkCached(ps.playlist, ps.trackIndex)
                ensureLyricsLoaded(ps.playlist, ps.trackIndex)
                notifySessionChanged()
            }
        }
    }

    /** Called ONLY when the user swipes MonoFLAC Remote out of Recents. */
    fun shutdownForTaskRemoved() {
        val st = _uiState.value
        pollJob?.cancel()
        pollJob = null
        exoPlayer?.stop()
        if (st.outputMode == OutputMode.PHONE && st.activeBaseUrl.isNotBlank()) {
            val base = st.activeBaseUrl
            val tok = st.config.token
            scope.launch(Dispatchers.IO) {
                runCatching {
                    api.postControl(base, tok, "sync_phone", JSONObject().put("active", false))
                }
            }
        }
        _uiState.update { it.copy(phonePlaying = false) }
        updateClock(0.0, 0.0, false, force = true)
    }

    companion object {
        @Volatile
        private var INSTANCE: RemotePlayerEngine? = null

        fun getInstance(context: Context): RemotePlayerEngine =
            INSTANCE ?: synchronized(this) {
                INSTANCE ?: RemotePlayerEngine(context).also { INSTANCE = it }
            }
    }
}
