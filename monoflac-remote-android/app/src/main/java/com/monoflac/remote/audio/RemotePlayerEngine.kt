package com.monoflac.remote.audio

import android.content.Context
import android.net.Uri
import android.os.SystemClock
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.PlaybackException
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
    val showQrScanner: Boolean = false,
    val pendingPairingConfig: ConnectionConfig? = null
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
 * Resolves pairing input safely: `monoflac://pair` deep links/QRs must carry their own token
 * and never inherit the existing token or routes (prevents token-theft phishing links).
 */
internal fun resolvePairingConfig(raw: String, existing: ConnectionConfig): ConnectionConfig? {
    val parsed = PairingUriParser.parse(raw) ?: return null
    val isPairLink = raw.trim().startsWith("monoflac://pair", ignoreCase = true)
    if (isPairLink) {
        if (parsed.token.isBlank()) return null
        return parsed.copy(streamQuality = existing.streamQuality)
    }
    return ConnectionConfig(
        lanUrl = parsed.lanUrl.ifBlank { existing.lanUrl },
        tailscaleUrl = parsed.tailscaleUrl.ifBlank { existing.tailscaleUrl },
        tunnelUrl = parsed.tunnelUrl.ifBlank { existing.tunnelUrl },
        token = parsed.token.ifBlank { existing.token },
        routePreference = parsed.routePreference,
        streamQuality = existing.streamQuality
    )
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
    private var volumeJob: Job? = null
    private var spatialRequestSeq: Long = 0L
    private var lastLoadedLyricsKey: String = ""
    private var lastLyricsFailMs: Long = 0L
    private var phoneTranscodeOffsetSec: Double = 0.0
    private var phoneActiveQuality: String = "lossless"
    private var phoneQueuePlaylist: String = ""
    private var phoneQueueTracks: List<TrackSummary> = emptyList()
    private val phoneShuffleVisited = mutableSetOf<Int>()
    private var lastKnownPlaylistRevision: Long = 0L
    private var lastMirrorSyncMs: Long = 0L
    private var consecutiveStreamErrors: Int = 0
    private var lastStreamErrorMs: Long = 0L

    private val artworkCache = object : LinkedHashMap<String, ByteArray>(8, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ByteArray>?): Boolean =
            size > 8
    }
    private val inFlightArtwork = mutableSetOf<String>()

    private fun effectivePhoneDurationSec(ctrl: ExoPlayer, st: RemoteUiState): Double {
        if (phoneActiveQuality != "lossless") {
            return st.phoneTrack?.duration?.takeIf { it > 0.0 } ?: st.phoneDurationSec
        }
        return if (ctrl.duration > 0L) ctrl.duration / 1000.0
        else st.phoneTrack?.duration?.takeIf { it > 0.0 } ?: st.phoneDurationSec
    }

    private fun currentPhoneQueue(st: RemoteUiState): List<TrackSummary> {
        if (phoneQueueTracks.isNotEmpty() && phoneQueuePlaylist == st.phonePlaylist) {
            return phoneQueueTracks
        }
        return if (st.selectedPlaylist == st.phonePlaylist) st.tracks else emptyList()
    }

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
                    val dur = effectivePhoneDurationSec(ctrl, st)
                    updateClock(pos, dur, isPlaying, force = true)
                    sendPhoneMirrorSync(true, st.phonePlaylist, st.phoneTrackIndex, pos, isPlaying)
                }
                notifySessionChanged()
            }
        }

        override fun onPlaybackStateChanged(playbackState: Int) {
            if (playbackState == Player.STATE_READY && _uiState.value.outputMode == OutputMode.PHONE) {
                consecutiveStreamErrors = 0
                val ctrl = exoPlayer ?: return
                val st = _uiState.value
                val dur = effectivePhoneDurationSec(ctrl, st)
                if (dur > 0.0 && abs(dur - st.phoneDurationSec) > 0.25) {
                    _uiState.update { it.copy(phoneDurationSec = dur) }
                    updateClock(currentPhonePositionSec(ctrl), dur, ctrl.isPlaying, force = true)
                    notifySessionChanged()
                }
            } else if (playbackState == Player.STATE_ENDED && _uiState.value.outputMode == OutputMode.PHONE) {
                handlePhoneTrackEnded()
            }
        }

        override fun onPlayerError(error: PlaybackException) {
            val st = _uiState.value
            if (st.outputMode != OutputMode.PHONE) return
            val now = SystemClock.elapsedRealtime()
            if (now - lastStreamErrorMs > 10_000L) {
                consecutiveStreamErrors = 0
            }
            lastStreamErrorMs = now
            val resumePos = currentPosSec()
            val wasPlaying = st.phonePlaying
            val track = st.phoneTrack
            val pl = st.phonePlaylist
            val idx = st.phoneTrackIndex

            if (consecutiveStreamErrors >= 2 || track == null || idx < 0) {
                _uiState.update {
                    it.copy(
                        phonePlaying = false,
                        activeRoute = ActiveRoute.OFFLINE,
                        statusMessage = "Stream error: ${error.errorCodeName}"
                    )
                }
                updateClock(resumePos, st.phoneDurationSec, false, force = true)
                notifySessionChanged()
                return
            }

            consecutiveStreamErrors++
            scope.launch {
                val resolved = RouteResolver.resolve(_uiState.value.config) { api.ping(it) }
                if (resolved != null) {
                    val cur = _uiState.value
                    _uiState.update {
                        it.copy(
                            activeRoute = resolved.route,
                            activeBaseUrl = resolved.baseUrl,
                            statusMessage = "Reconnected via ${resolved.route.label}"
                        )
                    }
                    if (cur.outputMode == OutputMode.PHONE && cur.phoneTrackIndex == idx && cur.phonePlaylist == pl) {
                        startPhoneStream(pl, idx, track, resumePos, autoPlay = wasPlaying, isRetry = true)
                    }
                } else {
                    _uiState.update {
                        it.copy(
                            phonePlaying = false,
                            activeRoute = ActiveRoute.OFFLINE,
                            statusMessage = "Connection lost — stream paused"
                        )
                    }
                    updateClock(resumePos, st.phoneDurationSec, false, force = true)
                    notifySessionChanged()
                }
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

    fun getCachedArtworkBytes(playlist: String, index: Int, track: TrackSummary? = null): ByteArray? {
        val url = coverUrlFor(playlist, index, track) ?: return null
        return synchronized(artworkCache) { artworkCache[url] }
    }

    private fun ensureArtworkCached(playlist: String, index: Int, track: TrackSummary? = null) {
        val url = coverUrlFor(playlist, index, track) ?: return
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

    private fun checkPlaylistRevision(rev: Long) {
        if (rev > 0L && rev != lastKnownPlaylistRevision) {
            lastKnownPlaylistRevision = rev
            refreshPlaylists()
        }
    }

    private suspend fun sendPhoneMirrorSyncBlocking(
        active: Boolean,
        playlist: String,
        index: Int,
        posSec: Double,
        playing: Boolean
    ): Boolean {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return false
        lastMirrorSyncMs = SystemClock.elapsedRealtime()
        val body = JSONObject()
            .put("active", active)
            .put("playlist", playlist)
            .put("index", index)
            .put("position", posSec.coerceAtLeast(0.0))
            .put("playing", playing)
        val ps = api.postControl(st.activeBaseUrl, st.config.token, "sync_phone", body) ?: return false
        checkPlaylistRevision(ps.playlistRevision)
        return true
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
        val mode = st.playerState.playMode
        if (mode == 2 && st.phoneTrack != null) {
            startPhoneStream(st.phonePlaylist, st.phoneTrackIndex, st.phoneTrack, 0.0, autoPlay = true)
            return
        }
        val list = currentPhoneQueue(st)
        if (list.isEmpty()) return
        val pl = st.phonePlaylist
        when {
            st.playerState.shuffle && list.size > 1 -> {
                if (st.phoneTrackIndex >= 0) phoneShuffleVisited.add(st.phoneTrackIndex)
                val unvisited = list.filter { it.index !in phoneShuffleVisited }
                val candidate = if (unvisited.isNotEmpty()) {
                    unvisited[Random.nextInt(unvisited.size)]
                } else if (mode == 1) {
                    phoneShuffleVisited.clear()
                    val pool = list.filter { it.index != st.phoneTrackIndex }.ifEmpty { list }
                    pool[Random.nextInt(pool.size)]
                } else {
                    exoPlayer?.pause()
                    updateClock(0.0, st.phoneDurationSec, false, force = true)
                    return
                }
                startPhoneStream(pl, candidate.index, candidate, 0.0, autoPlay = true)
            }
            else -> {
                val curPos = list.indexOfFirst { it.index == st.phoneTrackIndex }
                val nextPos = curPos + 1
                if (nextPos >= list.size) {
                    if (mode == 1) {
                        val first = list[0]
                        startPhoneStream(pl, first.index, first, 0.0, autoPlay = true)
                    } else {
                        exoPlayer?.pause()
                        updateClock(0.0, st.phoneDurationSec, false, force = true)
                    }
                } else {
                    val next = list[nextPos]
                    startPhoneStream(pl, next.index, next, 0.0, autoPlay = true)
                }
            }
        }
    }

    fun applyPairingUri(raw: String): Boolean {
        val merged = resolvePairingConfig(raw, _uiState.value.config) ?: return false
        saveConfigAndConnect(merged)
        _uiState.update { it.copy(showQrScanner = false, showConnectionSheet = false, pendingPairingConfig = null) }
        return true
    }

    fun requestPairingFromIntent(raw: String) {
        val cfg = resolvePairingConfig(raw, _uiState.value.config) ?: return
        _uiState.update { it.copy(pendingPairingConfig = cfg) }
    }

    fun confirmPendingPairing(): Boolean {
        val cfg = _uiState.value.pendingPairingConfig ?: return false
        _uiState.update { it.copy(pendingPairingConfig = null, showQrScanner = false, showConnectionSheet = false) }
        saveConfigAndConnect(cfg)
        return true
    }

    fun dismissPendingPairing() {
        _uiState.update { it.copy(pendingPairingConfig = null) }
    }

    fun saveConfigAndConnect(config: ConnectionConfig) {
        settings.saveConfig(config)
        _uiState.update { it.copy(config = config, showConnectionSheet = false) }
        connectAndRefresh()
    }

    fun updateStreamQuality(quality: StreamQuality) {
        val st = _uiState.value
        val updated = st.config.copy(streamQuality = quality)
        settings.saveConfig(updated)
        _uiState.update { it.copy(config = updated) }
        val newEff = quality.resolveForRoute(st.activeRoute)
        val track = st.phoneTrack
        if (st.outputMode == OutputMode.PHONE && track != null && st.phoneTrackIndex >= 0 && newEff != phoneActiveQuality) {
            startPhoneStream(st.phonePlaylist, st.phoneTrackIndex, track, currentPosSec(), autoPlay = st.phonePlaying)
        }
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
                    val mc = exoPlayer
                    if (mc != null) {
                        val pos = currentPhonePositionSec(mc)
                        val dur = effectivePhoneDurationSec(mc, st)
                        if (abs(st.phoneDurationSec - dur) > 0.25 || st.phonePlaying != mc.isPlaying) {
                            _uiState.update { it.copy(phonePlaying = mc.isPlaying, phoneDurationSec = dur) }
                            notifySessionChanged()
                        }
                        updateClock(pos, dur, mc.isPlaying)

                        val now = SystemClock.elapsedRealtime()
                        if (st.phoneTrackIndex >= 0 && now - lastMirrorSyncMs >= 500L) {
                            val ok = sendPhoneMirrorSyncBlocking(true, st.phonePlaylist, st.phoneTrackIndex, pos, mc.isPlaying)
                            if (ok) {
                                failCount = 0
                            } else {
                                failCount++
                            }
                        } else if (st.phoneTrackIndex < 0) {
                            val ok = api.ping(st.activeBaseUrl)
                            if (ok) failCount = 0 else failCount++
                        }
                    }
                    if (failCount >= 3) {
                        val prevBase = st.activeBaseUrl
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
                            if (reResolved.baseUrl != prevBase && st.phoneTrack != null && st.phoneTrackIndex >= 0) {
                                startPhoneStream(
                                    st.phonePlaylist,
                                    st.phoneTrackIndex,
                                    st.phoneTrack,
                                    currentPosSec(),
                                    autoPlay = st.phonePlaying,
                                    isRetry = true
                                )
                            }
                        } else {
                            _uiState.update {
                                it.copy(activeRoute = ActiveRoute.OFFLINE, statusMessage = "Connection lost")
                            }
                            notifySessionChanged()
                        }
                    }
                } else {
                    val remote = api.getState(st.activeBaseUrl, st.config.token)
                    if (remote != null) {
                        failCount = 0
                        checkPlaylistRevision(remote.playlistRevision)
                        val changed = !st.playerState.sameDiscreteStateAs(remote)
                        if (changed) {
                            _uiState.update { it.copy(playerState = remote) }
                            notifySessionChanged()
                        }
                        updateClock(remote.position, remote.duration, remote.isPlaying, force = changed)
                        if (remote.trackIndex >= 0) {
                            ensureArtworkCached(remote.playlist, remote.trackIndex, remote.track)
                            ensureLyricsLoaded(remote.playlist, remote.trackIndex, remote.track)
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

    fun refreshPlaylists() {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        scope.launch {
            loadPlaylistsAndTracks(st.activeBaseUrl, st.config.token)
            if (phoneQueuePlaylist.isNotBlank() && phoneQueuePlaylist != _uiState.value.selectedPlaylist) {
                api.getTracks(st.activeBaseUrl, st.config.token, phoneQueuePlaylist)?.let { qTracks ->
                    phoneQueueTracks = qTracks
                }
            }
        }
    }

    private suspend fun loadPlaylistsAndTracks(baseUrl: String, token: String) {
        val plRes = api.getPlaylists(baseUrl, token) ?: return
        val (active, list) = plRes
        val chosen = _uiState.value.selectedPlaylist.takeIf { name -> list.any { it.name == name } } ?: active
        val tracks = api.getTracks(baseUrl, token, chosen).orEmpty()
        if (chosen == phoneQueuePlaylist) {
            phoneQueueTracks = tracks
        }
        _uiState.update { it.copy(playlists = list, selectedPlaylist = chosen, tracks = tracks) }
    }

    fun selectPlaylist(name: String) {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        _uiState.update { it.copy(selectedPlaylist = name) }
        scope.launch {
            val tracks = api.getTracks(st.activeBaseUrl, st.config.token, name).orEmpty()
            if (name == phoneQueuePlaylist) {
                phoneQueueTracks = tracks
            }
            if (_uiState.value.selectedPlaylist == name) {
                _uiState.update { it.copy(tracks = tracks) }
            }
        }
    }

    private fun ensureLyricsLoaded(playlist: String, index: Int, track: TrackSummary? = null) {
        val tag = track?.cacheTag ?: ""
        val key = "$playlist::$index::$tag"
        if (key == lastLoadedLyricsKey) return
        val now = SystemClock.elapsedRealtime()
        if (lastLoadedLyricsKey.isEmpty() && now - lastLyricsFailMs < 3_000L && _uiState.value.lyrics.lines.isEmpty()) {
            // Brief cooldown after a failed fetch
            val stCur = _uiState.value
            if (stCur.displayedPlaylist == playlist && stCur.displayedTrackIndex == index) return
        }
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank() || index < 0) return
        lastLoadedLyricsKey = key
        _uiState.update { it.copy(lyrics = LyricsPayload()) }
        scope.launch {
            val payload = api.getLyrics(st.activeBaseUrl, st.config.token, playlist, index)
            if (lastLoadedLyricsKey == key) {
                if (payload != null) {
                    lastLyricsFailMs = 0L
                    _uiState.update { it.copy(lyrics = payload) }
                } else {
                    lastLoadedLyricsKey = ""
                    lastLyricsFailMs = SystemClock.elapsedRealtime()
                }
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
            val wasPlaying = st.playerState.isPlaying
            _uiState.update { it.copy(outputMode = OutputMode.PHONE) }
            notifySessionChanged()
            scope.launch {
                if (st.activeBaseUrl.isNotBlank() && wasPlaying) {
                    api.postControl(st.activeBaseUrl, st.config.token, "pause")
                }
                if (st.activeBaseUrl.isNotBlank() && pl.isNotBlank()) {
                    val qTracks = if (pl == st.selectedPlaylist && st.tracks.isNotEmpty()) {
                        st.tracks
                    } else {
                        api.getTracks(st.activeBaseUrl, st.config.token, pl).orEmpty()
                    }
                    phoneQueuePlaylist = pl
                    phoneQueueTracks = qTracks
                }
                if (idx >= 0) {
                    startPhoneStream(pl, idx, st.playerState.track, pos, autoPlay = wasPlaying)
                }
            }
        } else {
            val pos = currentPosSec()
            val pl = st.phonePlaylist
            val idx = st.phoneTrackIndex
            val wasPlaying = st.phonePlaying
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
                        val body = JSONObject()
                            .put("playlist", pl)
                            .put("index", idx)
                            .put("position", pos)
                            .put("auto_play", wasPlaying)
                        var ps = api.postControl(st.activeBaseUrl, st.config.token, "play", body)
                        if (ps != null && ps.isPlaying && !wasPlaying) {
                            ps = api.postControl(st.activeBaseUrl, st.config.token, "pause") ?: ps
                        }
                        ps?.let { stateResp ->
                            _uiState.update { it.copy(playerState = stateResp) }
                            updateClock(stateResp.position, stateResp.duration, stateResp.isPlaying, force = true)
                            notifySessionChanged()
                        }
                    }
                }
            }
        }
    }

    private fun startPhoneStream(
        playlist: String,
        index: Int,
        track: TrackSummary,
        startSec: Double,
        autoPlay: Boolean = true,
        isRetry: Boolean = false
    ) {
        val st = _uiState.value
        val ctrl = exoPlayer ?: return
        if (st.activeBaseUrl.isBlank() || index < 0) return

        if (!isRetry) {
            consecutiveStreamErrors = 0
        }

        val effQuality = st.config.streamQuality.resolveForRoute(st.activeRoute)
        phoneActiveQuality = effQuality
        phoneTranscodeOffsetSec = if (effQuality == "lossless") 0.0 else startSec
        if (playlist != st.phonePlaylist) {
            phoneShuffleVisited.clear()
        }
        if (index >= 0) {
            phoneShuffleVisited.add(index)
        }

        val streamUrl = api.buildStreamUrl(st.activeBaseUrl, st.config.token, playlist, index, effQuality, startSec)
        val coverUrl = api.buildCoverUrl(st.activeBaseUrl, st.config.token, playlist, index, track.cacheTag)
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
        ctrl.playWhenReady = autoPlay
        ctrl.prepare()
        if (effQuality == "lossless" && startSec > 0.2) {
            ctrl.seekTo((startSec * 1000.0).toLong())
        }
        if (autoPlay) ctrl.play() else ctrl.pause()

        _uiState.update {
            it.copy(
                phoneTrack = track,
                phonePlaylist = playlist,
                phoneTrackIndex = index,
                phoneDurationSec = track.duration,
                phonePlaying = autoPlay
            )
        }
        updateClock(startSec, track.duration, autoPlay, force = true)
        ensureArtworkCached(playlist, index, track)
        sendPhoneMirrorSync(true, playlist, index, startSec, autoPlay)
        ensureLyricsLoaded(playlist, index, track)
        notifySessionChanged()
    }

    fun playTrack(track: TrackSummary, playlist: String = _uiState.value.selectedPlaylist) {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            if (playlist != st.phonePlaylist) {
                phoneShuffleVisited.clear()
            }
            if (playlist == st.selectedPlaylist && st.tracks.isNotEmpty()) {
                phoneQueuePlaylist = playlist
                phoneQueueTracks = st.tracks
            }
            startPhoneStream(playlist, track.index, track, 0.0, autoPlay = true)
        } else {
            scope.launch {
                val body = JSONObject().put("playlist", playlist).put("index", track.index).put("position", 0.0)
                api.postControl(st.activeBaseUrl, st.config.token, "play", body)?.let { ps ->
                    _uiState.update { it.copy(playerState = ps) }
                    updateClock(ps.position, ps.duration, ps.isPlaying, force = true)
                    ensureArtworkCached(ps.playlist, ps.trackIndex, ps.track)
                    ensureLyricsLoaded(ps.playlist, ps.trackIndex, ps.track)
                    notifySessionChanged()
                }
            }
        }
    }

    fun togglePlayPause() {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            val ctrl = exoPlayer ?: return
            if (ctrl.isPlaying) {
                ctrl.pause()
            } else if (ctrl.playbackState == Player.STATE_ENDED) {
                if (phoneActiveQuality == "lossless") {
                    ctrl.seekTo(0L)
                    ctrl.play()
                } else {
                    st.phoneTrack?.let { startPhoneStream(st.phonePlaylist, st.phoneTrackIndex, it, 0.0, autoPlay = true) }
                }
            } else {
                ctrl.play()
            }
        } else {
            sendPcControl("toggle")
        }
    }

    fun nextTrack() {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            val list = currentPhoneQueue(st)
            if (list.isEmpty()) return
            val curPos = list.indexOfFirst { it.index == st.phoneTrackIndex }
            val next = if (st.playerState.shuffle && list.size > 1) {
                var r = Random.nextInt(list.size - 1)
                if (curPos >= 0 && r >= curPos) r++
                list[r]
            } else {
                list[(curPos + 1).coerceAtLeast(0) % list.size]
            }
            startPhoneStream(st.phonePlaylist, next.index, next, 0.0, autoPlay = true)
        } else {
            sendPcControl("next")
        }
    }

    fun previousTrack() {
        val st = _uiState.value
        if (st.outputMode == OutputMode.PHONE) {
            val list = currentPhoneQueue(st)
            if (list.isEmpty()) return
            if (currentPosSec() > 5.0) {
                seekTo(0.0)
                return
            }
            val curPos = list.indexOfFirst { it.index == st.phoneTrackIndex }
            val prevPos = if (curPos <= 0) list.lastIndex else curPos - 1
            val prev = list[prevPos]
            startPhoneStream(st.phonePlaylist, prev.index, prev, 0.0, autoPlay = true)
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
                st.phoneTrack?.let {
                    startPhoneStream(st.phonePlaylist, st.phoneTrackIndex, it, clamped, autoPlay = st.phonePlaying)
                }
            }
        } else {
            updateClock(clamped, dur, st.playerState.isPlaying, force = true)
            sendPcControl("seek", JSONObject().put("position", clamped))
        }
    }

    fun setPcVolume(volume: Double) {
        val v = volume.coerceIn(0.0, 1.0)
        _uiState.update { it.copy(playerState = it.playerState.copy(volume = v)) }
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        volumeJob?.cancel()
        volumeJob = scope.launch {
            api.postControl(st.activeBaseUrl, st.config.token, "volume", JSONObject().put("volume", v))?.let { ps ->
                _uiState.update { it.copy(playerState = ps) }
                notifySessionChanged()
            }
        }
    }

    fun adjustPcVolumeBy(delta: Double) {
        setPcVolume(_uiState.value.playerState.volume + delta)
    }

    fun togglePcMute() {
        sendPcControl("mute", JSONObject().put("muted", !_uiState.value.playerState.pcMuted))
    }

    fun setPcSpatial(enabled: Boolean) {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        val prev = st.playerState.spatialEnabled
        val reqSeq = ++spatialRequestSeq
        _uiState.update { it.copy(playerState = it.playerState.copy(spatialEnabled = enabled)) }
        scope.launch {
            val ps = api.setSpatial(st.activeBaseUrl, st.config.token, enabled)
            if (reqSeq != spatialRequestSeq) return@launch
            if (ps != null) {
                applyPcState(ps)
            } else {
                _uiState.update { cur ->
                    if (cur.playerState.spatialEnabled == enabled) {
                        cur.copy(playerState = cur.playerState.copy(spatialEnabled = prev))
                    } else cur
                }
            }
        }
    }

    fun togglePcSpatial() {
        setPcSpatial(!_uiState.value.playerState.spatialEnabled)
    }

    fun setPlayMode(mode: Int) {
        val clamped = mode.coerceIn(0, 2)
        val ps = _uiState.value.playerState
        _uiState.update { it.copy(playerState = it.playerState.copy(playMode = clamped)) }
        notifySessionChanged()
        sendPcControl("mode", JSONObject().put("play_mode", clamped).put("shuffle", ps.shuffle))
    }

    fun cyclePlayMode() {
        val nextMode = (_uiState.value.playerState.playMode + 1) % 3
        setPlayMode(nextMode)
    }

    fun toggleShuffle() {
        val ps = _uiState.value.playerState
        val nextShuffle = !ps.shuffle
        _uiState.update { it.copy(playerState = it.playerState.copy(shuffle = nextShuffle)) }
        notifySessionChanged()
        sendPcControl("mode", JSONObject().put("play_mode", ps.playMode).put("shuffle", nextShuffle))
    }

    fun coverUrlFor(playlist: String, index: Int, track: TrackSummary? = null): String? {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank() || index < 0) return null
        return api.buildCoverUrl(st.activeBaseUrl, st.config.token, playlist, index, track?.cacheTag ?: "")
    }

    private fun applyPcState(ps: PlayerState) {
        checkPlaylistRevision(ps.playlistRevision)
        _uiState.update { it.copy(playerState = ps) }
        updateClock(ps.position, ps.duration, ps.isPlaying, force = true)
        ensureArtworkCached(ps.playlist, ps.trackIndex, ps.track)
        ensureLyricsLoaded(ps.playlist, ps.trackIndex, ps.track)
        notifySessionChanged()
    }

    private fun sendPcControl(action: String, payload: JSONObject = JSONObject()) {
        val st = _uiState.value
        if (st.activeBaseUrl.isBlank()) return
        scope.launch {
            api.postControl(st.activeBaseUrl, st.config.token, action, payload)?.let { ps ->
                applyPcState(ps)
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
