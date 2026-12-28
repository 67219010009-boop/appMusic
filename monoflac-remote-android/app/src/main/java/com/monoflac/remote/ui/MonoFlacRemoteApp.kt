package com.monoflac.remote.ui

import android.os.SystemClock
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.QueueMusic
import androidx.compose.material.icons.automirrored.rounded.VolumeOff
import androidx.compose.material.icons.automirrored.rounded.VolumeUp
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import coil.compose.AsyncImage
import com.monoflac.remote.audio.RemoteUiState
import com.monoflac.remote.data.*
import kotlinx.coroutines.flow.StateFlow
import java.util.Locale

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun MonoFlacRemoteApp(vm: MainViewModel) {
    val state by vm.uiState.collectAsState()
    var selectedTab by remember { mutableIntStateOf(0) }
    val playlistScrollStates = remember { mutableMapOf<String, LazyListState>() }
    val playlistChipState = rememberLazyListState()
    val currentPlaylistListState = playlistScrollStates.getOrPut(state.selectedPlaylist) { LazyListState() }

    if (state.showQrScanner) {
        QrScannerScreen(
            onScanned = { raw -> vm.applyPairingUri(raw) },
            onClose = { vm.setQrScannerVisible(false) }
        )
        return
    }

    Scaffold(
        containerColor = MonoColors.Background,
        topBar = {
            TopHeaderBar(
                state = state,
                onOpenConnection = { vm.setConnectionSheetVisible(true) },
                onSwitchMode = { vm.switchOutputMode(it) }
            )
        },
        bottomBar = {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(MonoColors.Surface)
            ) {
                if (selectedTab != 0 && state.displayedTrackIndex >= 0 && state.displayedTrack.title.isNotBlank()) {
                    MiniPlayerBar(
                        state = state,
                        coverUrl = vm.coverUrlFor(
                            state.displayedPlaylist,
                            state.displayedTrackIndex,
                            state.displayedTrack
                        ),
                        clockFlow = vm.clock,
                        onOpenNowPlaying = { selectedTab = 0 },
                        onPrevious = { vm.previousTrack() },
                        onTogglePlayPause = { vm.togglePlayPause() },
                        onNext = { vm.nextTrack() }
                    )
                }
                NavigationBar(containerColor = MonoColors.Surface, tonalElevation = 0.dp) {
                    NavigationBarItem(
                        selected = selectedTab == 0,
                        onClick = { selectedTab = 0 },
                        icon = { Icon(Icons.Rounded.GraphicEq, contentDescription = "Now Playing") },
                        label = { Text("Playing") }
                    )
                    NavigationBarItem(
                        selected = selectedTab == 1,
                        onClick = { selectedTab = 1 },
                        icon = { Icon(Icons.AutoMirrored.Rounded.QueueMusic, contentDescription = "Playlists") },
                        label = { Text("Playlists") }
                    )
                    NavigationBarItem(
                        selected = selectedTab == 2,
                        onClick = { selectedTab = 2 },
                        icon = { Icon(Icons.Rounded.Lyrics, contentDescription = "Lyrics") },
                        label = { Text("Lyrics") }
                    )
                }
            }
        }
    ) { padding ->
        Box(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
        ) {
            when (selectedTab) {
                0 -> NowPlayingTab(state, vm)
                1 -> PlaylistsTab(
                    state = state,
                    vm = vm,
                    listState = currentPlaylistListState,
                    chipListState = playlistChipState
                )
                2 -> AppleMusicLyricsView(
                    track = state.displayedTrack,
                    coverUrl = vm.coverUrlFor(state.displayedPlaylist, state.displayedTrackIndex, state.displayedTrack),
                    okHttp = vm.api.okHttp,
                    lyrics = state.lyrics,
                    clockFlow = vm.clock,
                    showRomaji = state.showRomaji,
                    showThai = state.showThai,
                    showEnglish = state.showEnglish,
                    onToggleSubtitle = { vm.toggleSubtitle(it) },
                    onSeek = { vm.seekTo(it) }
                )
            }
        }
    }

    if (state.showConnectionSheet) {
        ModalBottomSheet(
            onDismissRequest = { vm.setConnectionSheetVisible(false) },
            containerColor = MonoColors.Surface
        ) {
            ConnectionSheetContent(
                state = state,
                onScanQr = {
                    vm.setConnectionSheetVisible(false)
                    vm.setQrScannerVisible(true)
                },
                onSave = { vm.saveConfigAndConnect(it) },
                onProbe = { vm.probeAllRoutes() }
            )
        }
    }

    state.pendingPairingConfig?.let { pending ->
        val routes = buildList {
            if (pending.lanUrl.isNotBlank()) add("LAN: ${pending.lanUrl}")
            if (pending.tailscaleUrl.isNotBlank()) add("Tailscale: ${pending.tailscaleUrl}")
            if (pending.tunnelUrl.isNotBlank()) add("Tunnel: ${pending.tunnelUrl}")
        }.joinToString("\n")
        AlertDialog(
            onDismissRequest = { vm.dismissPendingPairing() },
            containerColor = MonoColors.Surface,
            title = { Text("Connect to MonoFLAC PC?", color = MonoColors.TextPrimary) },
            text = {
                Text(
                    "Pair this app with:\n$routes\n\nOnly continue if you trust this link.",
                    color = MonoColors.TextSecondary,
                    fontSize = 13.sp
                )
            },
            confirmButton = {
                Button(
                    onClick = { vm.confirmPendingPairing() },
                    colors = ButtonDefaults.buttonColors(
                        containerColor = MonoColors.Accent,
                        contentColor = MonoColors.OnAccent
                    )
                ) {
                    Text("Connect")
                }
            },
            dismissButton = {
                TextButton(onClick = { vm.dismissPendingPairing() }) {
                    Text("Cancel", color = MonoColors.TextSecondary)
                }
            }
        )
    }
}

@Composable
private fun TopHeaderBar(
    state: RemoteUiState,
    onOpenConnection: () -> Unit,
    onSwitchMode: (OutputMode) -> Unit
) {
    val routeColor = when (state.activeRoute) {
        ActiveRoute.LAN -> MonoColors.Success
        ActiveRoute.TAILSCALE -> MonoColors.Accent
        ActiveRoute.TUNNEL -> MonoColors.Warning
        ActiveRoute.OFFLINE -> MonoColors.Danger
    }

    Row(
        modifier = Modifier
            .fillMaxWidth()
            .background(MonoColors.Surface)
            .statusBarsPadding()
            .padding(horizontal = 14.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(
                "MonoFLAC",
                color = MonoColors.TextPrimary,
                fontWeight = FontWeight.SemiBold,
                fontSize = 17.sp
            )
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier
                    .clip(RoundedCornerShape(8.dp))
                    .clickable(onClick = onOpenConnection)
                    .padding(vertical = 2.dp)
            ) {
                Box(
                    modifier = Modifier
                        .size(8.dp)
                        .clip(CircleShape)
                        .background(routeColor)
                )
                Spacer(Modifier.width(6.dp))
                Text(
                    state.activeRoute.label,
                    color = routeColor,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.Medium
                )
                Icon(
                    Icons.Rounded.KeyboardArrowDown,
                    contentDescription = "Connection",
                    tint = MonoColors.TextMuted,
                    modifier = Modifier.size(16.dp)
                )
            }
        }

        // PC | Phone segmented output switcher
        Row(
            modifier = Modifier
                .clip(RoundedCornerShape(10.dp))
                .background(MonoColors.Background)
                .border(1.dp, MonoColors.Border, RoundedCornerShape(10.dp))
                .padding(2.dp)
        ) {
            for (mode in OutputMode.entries) {
                val active = state.outputMode == mode
                Box(
                    modifier = Modifier
                        .clip(RoundedCornerShape(8.dp))
                        .background(if (active) MonoColors.Accent else Color.Transparent)
                        .clickable { onSwitchMode(mode) }
                        .padding(horizontal = 12.dp, vertical = 6.dp)
                ) {
                    Text(
                        mode.label,
                        color = if (active) MonoColors.OnAccent else MonoColors.TextSecondary,
                        fontSize = 12.sp,
                        fontWeight = FontWeight.SemiBold
                    )
                }
            }
        }
    }
}

@Composable
private fun NowPlayingTab(state: RemoteUiState, vm: MainViewModel) {
    val track = state.displayedTrack
    val coverUrl = vm.coverUrlFor(state.displayedPlaylist, state.displayedTrackIndex, track)

    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(horizontal = 24.dp, vertical = 14.dp),
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        // Cover Art
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .weight(1f)
                .padding(vertical = 8.dp),
            contentAlignment = Alignment.Center
        ) {
            Box(
                modifier = Modifier
                    .aspectRatio(1f)
                    .fillMaxHeight(0.92f)
                    .clip(RoundedCornerShape(18.dp))
                    .background(MonoColors.Surface)
                    .border(1.dp, MonoColors.Border, RoundedCornerShape(18.dp)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    Icons.Rounded.Album,
                    contentDescription = null,
                    tint = MonoColors.TextMuted,
                    modifier = Modifier.size(72.dp)
                )
                if (coverUrl != null) {
                    AsyncImage(
                        model = coverUrl,
                        contentDescription = "Album Art",
                        contentScale = ContentScale.Crop,
                        modifier = Modifier.fillMaxSize()
                    )
                }
            }
        }

        // Title / Artist / Spec
        Text(
            track.title.ifBlank { "No Track Selected" },
            color = MonoColors.TextPrimary,
            fontSize = 20.sp,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            textAlign = TextAlign.Center
        )
        Spacer(Modifier.height(4.dp))
        Text(
            track.artist.ifBlank { state.statusMessage },
            color = MonoColors.TextSecondary,
            fontSize = 14.sp,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
        val specText = track.displaySpec
        if (specText.isNotBlank()) {
            Spacer(Modifier.height(6.dp))
            Text(
                specText,
                color = MonoColors.Accent,
                fontSize = 11.sp,
                modifier = Modifier
                    .clip(RoundedCornerShape(6.dp))
                    .background(MonoColors.AccentSoft)
                    .padding(horizontal = 8.dp, vertical = 3.dp)
            )
        }

        if (state.outputMode == OutputMode.PHONE) {
            Spacer(Modifier.height(10.dp))
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                items(StreamQuality.entries) { q ->
                    val sel = state.config.streamQuality == q
                    FilterChip(
                        selected = sel,
                        onClick = { vm.updateStreamQuality(q) },
                        label = { Text(q.label, fontSize = 11.sp) }
                    )
                }
            }
        } else {
            val spatialEnabled = state.playerState.spatialEnabled
            val canToggleSpatial = state.activeBaseUrl.isNotBlank()
            Spacer(Modifier.height(10.dp))
            FilterChip(
                selected = spatialEnabled,
                onClick = { vm.togglePcSpatial() },
                enabled = canToggleSpatial,
                leadingIcon = {
                    Icon(
                        Icons.Rounded.SpatialAudio,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp)
                    )
                },
                label = { Text("Spatial 3D", fontSize = 11.sp) },
                colors = FilterChipDefaults.filterChipColors(
                    selectedContainerColor = MonoColors.AccentSoft,
                    selectedLabelColor = MonoColors.Accent,
                    selectedLeadingIconColor = MonoColors.Accent
                ),
                border = FilterChipDefaults.filterChipBorder(
                    enabled = canToggleSpatial,
                    selected = spatialEnabled,
                    borderColor = MonoColors.Border,
                    selectedBorderColor = MonoColors.Accent
                )
            )
        }

        Spacer(Modifier.height(10.dp))
        SeekBarSection(
            clockFlow = vm.clock,
            fallbackDuration = state.displayedDurationSec,
            onSeek = { vm.seekTo(it) }
        )

        Spacer(Modifier.height(8.dp))
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceEvenly
        ) {
            IconButton(onClick = { vm.toggleShuffle() }) {
                Icon(
                    Icons.Rounded.Shuffle,
                    contentDescription = "Shuffle",
                    tint = if (state.playerState.shuffle) MonoColors.Accent else MonoColors.TextMuted
                )
            }
            IconButton(onClick = { vm.previousTrack() }) {
                Icon(Icons.Rounded.SkipPrevious, contentDescription = "Previous", tint = MonoColors.TextPrimary, modifier = Modifier.size(34.dp))
            }
            FilledIconButton(
                onClick = { vm.togglePlayPause() },
                modifier = Modifier.size(62.dp),
                colors = IconButtonDefaults.filledIconButtonColors(containerColor = MonoColors.Accent)
            ) {
                Icon(
                    if (state.displayedIsPlaying) Icons.Rounded.Pause else Icons.Rounded.PlayArrow,
                    contentDescription = "Play/Pause",
                    tint = MonoColors.OnAccent,
                    modifier = Modifier.size(34.dp)
                )
            }
            IconButton(onClick = { vm.nextTrack() }) {
                Icon(Icons.Rounded.SkipNext, contentDescription = "Next", tint = MonoColors.TextPrimary, modifier = Modifier.size(34.dp))
            }
            IconButton(onClick = { vm.cyclePlayMode() }) {
                val mode = state.playerState.playMode
                Icon(
                    if (mode == 2) Icons.Rounded.RepeatOne else Icons.Rounded.Repeat,
                    contentDescription = "Repeat",
                    tint = if (mode == 0) MonoColors.TextMuted else MonoColors.Accent
                )
            }
        }

        if (state.outputMode == OutputMode.PC) {
            var draggingVol by remember { mutableStateOf<Float?>(null) }
            var lastVolSendMs by remember { mutableLongStateOf(0L) }
            val displayedVol = draggingVol ?: state.playerState.volume.toFloat().coerceIn(0f, 1f)
            Spacer(Modifier.height(6.dp))
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                IconButton(onClick = { vm.togglePcMute() }) {
                    Icon(
                        if (state.playerState.pcMuted || displayedVol <= 0.01f)
                            Icons.AutoMirrored.Rounded.VolumeOff else Icons.AutoMirrored.Rounded.VolumeUp,
                        contentDescription = "Mute",
                        tint = MonoColors.TextSecondary
                    )
                }
                Slider(
                    value = displayedVol,
                    onValueChange = { v ->
                        draggingVol = v
                        val now = SystemClock.elapsedRealtime()
                        if (now - lastVolSendMs >= 100L) {
                            lastVolSendMs = now
                            vm.setPcVolume(v.toDouble())
                        }
                    },
                    onValueChangeFinished = {
                        draggingVol?.let { v ->
                            lastVolSendMs = SystemClock.elapsedRealtime()
                            vm.setPcVolume(v.toDouble())
                        }
                        draggingVol = null
                    },
                    modifier = Modifier.weight(1f),
                    colors = SliderDefaults.colors(
                        thumbColor = MonoColors.TextPrimary,
                        activeTrackColor = MonoColors.TextSecondary,
                        inactiveTrackColor = MonoColors.Border
                    )
                )
                Text(
                    "${(displayedVol * 100).toInt()}%",
                    color = MonoColors.TextMuted,
                    fontSize = 12.sp,
                    modifier = Modifier.width(38.dp),
                    textAlign = TextAlign.End
                )
            }
        } else {
            Spacer(Modifier.height(8.dp))
            Text(
                "Streaming to Phone (${state.config.streamQuality.resolveForRoute(state.activeRoute).uppercase()}) • Synced to PC",
                color = MonoColors.TextMuted,
                fontSize = 12.sp
            )
        }
    }
}

@Composable
private fun SeekBarSection(
    clockFlow: StateFlow<PlaybackClock>,
    fallbackDuration: Double,
    onSeek: (Double) -> Unit
) {
    val clock by clockFlow.collectAsState()
    var livePosSec by remember { mutableDoubleStateOf(clock.currentPosSec(SystemClock.elapsedRealtime())) }
    LaunchedEffect(clock) {
        livePosSec = clock.currentPosSec(SystemClock.elapsedRealtime())
        if (clock.isPlaying) {
            while (true) {
                withFrameNanos {
                    livePosSec = clock.currentPosSec(SystemClock.elapsedRealtime())
                }
            }
        }
    }

    val dur = (if (clock.durationSec > 0.0) clock.durationSec else fallbackDuration).coerceAtLeast(0.0)
    var draggingPos by remember { mutableStateOf<Float?>(null) }
    val posFrac = if (dur > 0.0) (livePosSec / dur).toFloat().coerceIn(0f, 1f) else 0f

    Column(modifier = Modifier.fillMaxWidth()) {
        Slider(
            value = draggingPos ?: posFrac,
            onValueChange = { draggingPos = it },
            onValueChangeFinished = {
                draggingPos?.let { onSeek(it * dur) }
                draggingPos = null
            },
            colors = SliderDefaults.colors(
                thumbColor = MonoColors.Accent,
                activeTrackColor = MonoColors.Accent,
                inactiveTrackColor = MonoColors.Border
            )
        )
        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            Text(
                formatDuration((draggingPos?.toDouble() ?: posFrac.toDouble()) * dur),
                color = MonoColors.TextMuted,
                fontSize = 12.sp
            )
            Text(formatDuration(dur), color = MonoColors.TextMuted, fontSize = 12.sp)
        }
    }
}

@Composable
private fun MiniPlayerBar(
    state: RemoteUiState,
    coverUrl: String?,
    clockFlow: StateFlow<PlaybackClock>,
    onOpenNowPlaying: () -> Unit,
    onPrevious: () -> Unit,
    onTogglePlayPause: () -> Unit,
    onNext: () -> Unit
) {
    val track = state.displayedTrack
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 10.dp, vertical = 6.dp)
            .clip(RoundedCornerShape(12.dp))
            .background(MonoColors.Background)
            .border(1.dp, MonoColors.Border, RoundedCornerShape(12.dp))
            .clickable(onClick = onOpenNowPlaying)
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 8.dp, end = 6.dp, top = 7.dp, bottom = 7.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(44.dp)
                    .clip(RoundedCornerShape(8.dp))
                    .background(MonoColors.Surface)
                    .border(1.dp, MonoColors.Border, RoundedCornerShape(8.dp)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    Icons.Rounded.Album,
                    contentDescription = null,
                    tint = MonoColors.TextMuted,
                    modifier = Modifier.size(22.dp)
                )
                if (coverUrl != null) {
                    AsyncImage(
                        model = coverUrl,
                        contentDescription = "Album Art",
                        contentScale = ContentScale.Crop,
                        modifier = Modifier.fillMaxSize()
                    )
                }
            }
            Spacer(Modifier.width(10.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    track.title,
                    color = MonoColors.TextPrimary,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    track.artist.ifBlank { state.statusMessage },
                    color = MonoColors.TextSecondary,
                    fontSize = 12.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            IconButton(
                onClick = onPrevious,
                modifier = Modifier.size(38.dp)
            ) {
                Icon(
                    Icons.Rounded.SkipPrevious,
                    contentDescription = "Previous",
                    tint = MonoColors.TextPrimary,
                    modifier = Modifier.size(24.dp)
                )
            }
            IconButton(
                onClick = onTogglePlayPause,
                modifier = Modifier.size(38.dp)
            ) {
                Icon(
                    if (state.displayedIsPlaying) Icons.Rounded.Pause else Icons.Rounded.PlayArrow,
                    contentDescription = "Play/Pause",
                    tint = MonoColors.Accent,
                    modifier = Modifier.size(26.dp)
                )
            }
            IconButton(
                onClick = onNext,
                modifier = Modifier.size(38.dp)
            ) {
                Icon(
                    Icons.Rounded.SkipNext,
                    contentDescription = "Next",
                    tint = MonoColors.TextPrimary,
                    modifier = Modifier.size(24.dp)
                )
            }
        }
        MiniPlayerProgressBar(
            clockFlow = clockFlow,
            fallbackDuration = state.displayedDurationSec
        )
    }
}

@Composable
private fun MiniPlayerProgressBar(
    clockFlow: StateFlow<PlaybackClock>,
    fallbackDuration: Double
) {
    val clock by clockFlow.collectAsState()
    var livePosSec by remember { mutableDoubleStateOf(clock.currentPosSec(SystemClock.elapsedRealtime())) }
    LaunchedEffect(clock) {
        livePosSec = clock.currentPosSec(SystemClock.elapsedRealtime())
        if (clock.isPlaying) {
            while (true) {
                withFrameNanos {
                    livePosSec = clock.currentPosSec(SystemClock.elapsedRealtime())
                }
            }
        }
    }
    val dur = (if (clock.durationSec > 0.0) clock.durationSec else fallbackDuration).coerceAtLeast(0.0)
    val frac = if (dur > 0.0) (livePosSec / dur).toFloat().coerceIn(0f, 1f) else 0f

    Box(
        modifier = Modifier
            .fillMaxWidth()
            .height(2.5.dp)
            .background(MonoColors.Border.copy(alpha = 0.5f))
    ) {
        Box(
            modifier = Modifier
                .fillMaxHeight()
                .fillMaxWidth(frac)
                .background(MonoColors.Accent)
        )
    }
}

@Composable
private fun PlaylistsTab(
    state: RemoteUiState,
    vm: MainViewModel,
    listState: LazyListState,
    chipListState: LazyListState
) {
    LaunchedEffect(state.activeBaseUrl) {
        if (state.activeBaseUrl.isNotBlank()) vm.refreshPlaylists()
    }

    val filtered = remember(state.tracks, state.searchQuery) {
        val q = state.searchQuery.trim().lowercase()
        if (q.isEmpty()) state.tracks
        else state.tracks.filter {
            it.title.lowercase().contains(q) ||
                it.artist.lowercase().contains(q) ||
                it.album.lowercase().contains(q)
        }
    }

    Column(modifier = Modifier.fillMaxSize().padding(horizontal = 14.dp, vertical = 10.dp)) {
        LazyRow(state = chipListState, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            items(state.playlists, key = { it.name }) { pl ->
                FilterChip(
                    selected = pl.name == state.selectedPlaylist,
                    onClick = { vm.selectPlaylist(pl.name) },
                    label = { Text("${pl.name} (${pl.count})") }
                )
            }
        }
        Spacer(Modifier.height(8.dp))
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxWidth()
        ) {
            OutlinedTextField(
                value = state.searchQuery,
                onValueChange = { vm.updateSearchQuery(it) },
                placeholder = { Text("Search tracks...") },
                leadingIcon = { Icon(Icons.Rounded.Search, contentDescription = null) },
                singleLine = true,
                modifier = Modifier.weight(1f)
            )
            Spacer(Modifier.width(6.dp))
            IconButton(onClick = { vm.refreshPlaylists() }) {
                Icon(Icons.Rounded.Refresh, contentDescription = "Refresh playlists", tint = MonoColors.TextSecondary)
            }
        }
        Spacer(Modifier.height(8.dp))

        LazyColumn(state = listState, modifier = Modifier.fillMaxSize()) {
            items(
                items = filtered,
                key = { "${state.selectedPlaylist}-${it.index}" },
                contentType = { "track_row" }
            ) { track ->
                val isCurrent = state.displayedPlaylist == state.selectedPlaylist &&
                    state.displayedTrackIndex == track.index
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(10.dp))
                        .background(if (isCurrent) MonoColors.AccentSoft else Color.Transparent)
                        .clickable {
                            vm.playTrack(track, state.selectedPlaylist)
                        }
                        .padding(horizontal = 10.dp, vertical = 10.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text(
                        "%02d".format(Locale.US, track.index + 1),
                        color = if (isCurrent) MonoColors.Accent else MonoColors.TextMuted,
                        fontSize = 12.sp,
                        modifier = Modifier.width(28.dp)
                    )
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            track.title,
                            color = if (isCurrent) MonoColors.Accent else MonoColors.TextPrimary,
                            fontWeight = if (isCurrent) FontWeight.SemiBold else FontWeight.Normal,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                        Text(
                            track.artist,
                            color = MonoColors.TextSecondary,
                            fontSize = 12.sp,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                    Text(formatDuration(track.duration), color = MonoColors.TextMuted, fontSize = 12.sp)
                }
            }
        }
    }
}

@Composable
private fun ConnectionSheetContent(
    state: RemoteUiState,
    onScanQr: () -> Unit,
    onSave: (ConnectionConfig) -> Unit,
    onProbe: () -> Unit
) {
    var lan by remember(state.config.lanUrl) { mutableStateOf(state.config.lanUrl) }
    var ts by remember(state.config.tailscaleUrl) { mutableStateOf(state.config.tailscaleUrl) }
    var tunnel by remember(state.config.tunnelUrl) { mutableStateOf(state.config.tunnelUrl) }
    var token by remember(state.config.token) { mutableStateOf(state.config.token) }
    var pref by remember(state.config.routePreference) { mutableStateOf(state.config.routePreference) }

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 20.dp)
            .padding(bottom = 28.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Text("Connect to MonoFLAC PC", color = MonoColors.TextPrimary, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)

        Button(
            onClick = onScanQr,
            modifier = Modifier.fillMaxWidth(),
            colors = ButtonDefaults.buttonColors(containerColor = MonoColors.Accent, contentColor = MonoColors.OnAccent)
        ) {
            Icon(Icons.Rounded.QrCodeScanner, contentDescription = null)
            Spacer(Modifier.width(8.dp))
            Text("Scan QR Code from PC")
        }

        LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            items(RoutePreference.entries) { rp ->
                FilterChip(selected = pref == rp, onClick = { pref = rp }, label = { Text(rp.label) })
            }
        }

        OutlinedTextField(
            value = lan, onValueChange = { lan = it },
            label = { Text("LAN URL (http://192.168.x.x:8765)") },
            trailingIcon = { StatusDot(state.probeStatus.lanOk) },
            singleLine = true, modifier = Modifier.fillMaxWidth()
        )
        OutlinedTextField(
            value = ts, onValueChange = { ts = it },
            label = { Text("Tailscale URL (http://100.x.y.z:8765)") },
            trailingIcon = { StatusDot(state.probeStatus.tailscaleOk) },
            singleLine = true, modifier = Modifier.fillMaxWidth()
        )
        OutlinedTextField(
            value = tunnel, onValueChange = { tunnel = it },
            label = { Text("Cloudflare Tunnel URL (https://...)") },
            trailingIcon = { StatusDot(state.probeStatus.tunnelOk) },
            singleLine = true, modifier = Modifier.fillMaxWidth()
        )
        OutlinedTextField(
            value = token, onValueChange = { token = it },
            label = { Text("Pairing Token") },
            singleLine = true, modifier = Modifier.fillMaxWidth()
        )

        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            OutlinedButton(onClick = onProbe, modifier = Modifier.weight(1f)) {
                Text("Ping All")
            }
            Button(
                onClick = {
                    onSave(
                        ConnectionConfig(
                            lanUrl = lan,
                            tailscaleUrl = ts,
                            tunnelUrl = tunnel,
                            token = token,
                            routePreference = pref,
                            streamQuality = state.config.streamQuality
                        )
                    )
                },
                modifier = Modifier.weight(1f),
                colors = ButtonDefaults.buttonColors(containerColor = MonoColors.Accent, contentColor = MonoColors.OnAccent)
            ) {
                Text("Connect")
            }
        }
    }
}

@Composable
private fun StatusDot(ok: Boolean?) {
    val col = when (ok) {
        true -> MonoColors.Success
        false -> MonoColors.Danger
        null -> MonoColors.TextMuted
    }
    Box(
        modifier = Modifier
            .size(10.dp)
            .clip(CircleShape)
            .background(col)
    )
}
