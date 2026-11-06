package com.huhula.monoflac.ui.main

import android.graphics.BitmapFactory
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import com.huhula.monoflac.core.LyricLine
import com.huhula.monoflac.core.TrackItem
import com.huhula.monoflac.ui.theme.MonoAccentDim
import com.huhula.monoflac.ui.theme.MonoBlack
import com.huhula.monoflac.ui.theme.MonoBorder
import com.huhula.monoflac.ui.theme.MonoCard
import com.huhula.monoflac.ui.theme.MonoDark
import com.huhula.monoflac.ui.theme.MonoGrayDark
import com.huhula.monoflac.ui.theme.MonoGrayLight
import com.huhula.monoflac.ui.theme.MonoGrayMedium
import com.huhula.monoflac.ui.theme.MonoWhite
import java.io.File
import kotlin.math.roundToInt

@Composable
fun MainScreen(
    modifier: Modifier = Modifier,
    viewModel: MainScreenViewModel = viewModel()
) {
    val tracks by viewModel.tracks.collectAsStateWithLifecycle()
    val currentTrackIndex by viewModel.currentTrackIndex.collectAsStateWithLifecycle()
    val currentTrack by viewModel.currentTrack.collectAsStateWithLifecycle()
    val isPlaying by viewModel.audioEngine.isPlaying.collectAsStateWithLifecycle()
    val currentPosMs by viewModel.audioEngine.currentPositionMs.collectAsStateWithLifecycle()
    val durationMs by viewModel.audioEngine.durationMs.collectAsStateWithLifecycle()
    val playMode by viewModel.playMode.collectAsStateWithLifecycle()
    val shuffleMode by viewModel.shuffleMode.collectAsStateWithLifecycle()
    val volume by viewModel.volume.collectAsStateWithLifecycle()
    val activeTab by viewModel.activeTab.collectAsStateWithLifecycle()
    val lyricLines by viewModel.lyricLines.collectAsStateWithLifecycle()
    val activeLyricIndex by viewModel.activeLyricIndex.collectAsStateWithLifecycle()
    val connectedDacName by viewModel.audioEngine.connectedDacName.collectAsStateWithLifecycle()
    val isDirectDacActive by viewModel.audioEngine.isDirectDacActive.collectAsStateWithLifecycle()
    val isExclusiveBitPerfect by viewModel.audioEngine.isExclusiveBitPerfect.collectAsStateWithLifecycle()

    var showDacDialog by remember { mutableStateOf(false) }
    var selectedOptionTrack by remember { mutableStateOf<TrackItem?>(null) }
    var selectedAboutTrack by remember { mutableStateOf<TrackItem?>(null) }

    // SAF Document Launchers
    val audioPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenMultipleDocuments()
    ) { uris: List<Uri> ->
        if (uris.isNotEmpty()) {
            viewModel.addAudioUris(uris)
        }
    }

    val lrcPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri != null) {
            viewModel.loadLrcFromUri(uri)
        }
    }

    Surface(
        modifier = modifier.fillMaxSize(),
        color = MonoBlack
    ) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(horizontal = 12.dp, vertical = 8.dp)
        ) {
            // 1. Top Bar: Title, DAC Status, Add Music
            TopHeaderBar(
                connectedDacName = connectedDacName,
                isDirectDacActive = isDirectDacActive,
                isExclusiveBitPerfect = isExclusiveBitPerfect,
                onDacClick = {
                    viewModel.refreshDac()
                    showDacDialog = true
                },
                onAddMusicClick = {
                    audioPicker.launch(arrayOf("audio/*", "text/*", "*/*"))
                }
            )

            Spacer(modifier = Modifier.height(8.dp))

            // 2. Tabs Row: PLAYLIST vs SYNCED LYRICS
            TabRow(
                activeTab = activeTab,
                playlistCount = tracks.size,
                onSelectTab = { viewModel.setTab(it) }
            )

            Spacer(modifier = Modifier.height(8.dp))

            // 3. Middle Section: Playlist or Lyrics
            Box(
                modifier = Modifier
                    .weight(1f)
                    .fillMaxWidth()
                    .background(MonoCard)
                    .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                    .padding(4.dp)
            ) {
                if (activeTab == 0) {
                    PlaylistView(
                        tracks = tracks,
                        currentTrackIndex = currentTrackIndex,
                        onTrackClick = { index -> viewModel.selectTrack(index, autoPlay = true) },
                        onTrackLongClick = { track -> selectedOptionTrack = track },
                        onMoveUp = { index -> viewModel.moveTrack(index, index - 1) },
                        onMoveDown = { index -> viewModel.moveTrack(index, index + 1) }
                    )
                } else {
                    LyricsView(
                        lines = lyricLines,
                        activeIndex = activeLyricIndex,
                        onSeekTo = { posMs -> viewModel.seekTo(posMs) },
                        onPickLrc = {
                            lrcPicker.launch(arrayOf("*/*"))
                        }
                    )
                }
            }

            Spacer(modifier = Modifier.height(8.dp))

            // 4. Bottom Playback & Transport Controls
            BottomPlaybackControls(
                currentTrack = currentTrack,
                isPlaying = isPlaying,
                currentPosMs = currentPosMs,
                durationMs = durationMs,
                playMode = playMode,
                shuffleMode = shuffleMode,
                volume = volume,
                onTogglePlayPause = { viewModel.togglePlayPause() },
                onStop = { viewModel.stop() },
                onPrev = { viewModel.onPrevClicked() },
                onNext = { viewModel.onNextClicked() },
                onCyclePlayMode = { viewModel.cyclePlayMode() },
                onToggleShuffle = { viewModel.toggleShuffle() },
                onSeek = { viewModel.seekTo(it) },
                onVolumeChange = { viewModel.setVolume(it) }
            )
        }
    }

    // DAC Info Dialog
    if (showDacDialog) {
        DacInfoDialog(
            dacName = connectedDacName,
            isDirectActive = isDirectDacActive,
            isExclusiveActive = isExclusiveBitPerfect,
            onRequestUsbPermission = { viewModel.requestUsbPermission() },
            onToggleDirect = { viewModel.toggleDirectDac() },
            onDismiss = { showDacDialog = false }
        )
    }

    // Long-press Track Options Dialog (About button requested by user)
    if (selectedOptionTrack != null) {
        val track = selectedOptionTrack!!
        AlertDialog(
            onDismissRequest = { selectedOptionTrack = null },
            containerColor = MonoDark,
            titleContentColor = MonoWhite,
            title = {
                Text(
                    text = track.title,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold,
                    fontSize = 14.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            },
            text = {
                Column {
                    Text(
                        text = "${track.artist}  •  ${track.formatBadge}",
                        fontFamily = FontFamily.Monospace,
                        fontSize = 11.sp,
                        color = MonoGrayLight
                    )
                    Spacer(modifier = Modifier.height(16.dp))

                    // "About" button
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .border(1.dp, MonoWhite, RoundedCornerShape(2.dp))
                            .background(MonoBlack)
                            .clickable {
                                selectedAboutTrack = track
                                selectedOptionTrack = null
                            }
                            .padding(vertical = 10.dp),
                        contentAlignment = Alignment.Center
                    ) {
                        Text(
                            text = "ℹ About (Bitrate, File Size & Cover)",
                            fontFamily = FontFamily.Monospace,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.Bold,
                            color = MonoWhite
                        )
                    }

                    Spacer(modifier = Modifier.height(8.dp))

                    // "Play Now" button
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                            .background(MonoBlack)
                            .clickable {
                                val idx = tracks.indexOf(track)
                                if (idx != -1) viewModel.selectTrack(idx, autoPlay = true)
                                selectedOptionTrack = null
                            }
                            .padding(vertical = 10.dp),
                        contentAlignment = Alignment.Center
                    ) {
                        Text(
                            text = "▶ Play Now",
                            fontFamily = FontFamily.Monospace,
                            fontSize = 12.sp,
                            color = MonoWhite
                        )
                    }
                }
            },
            confirmButton = {},
            dismissButton = {
                TextButton(onClick = { selectedOptionTrack = null }) {
                    Text("Cancel", color = MonoGrayMedium, fontFamily = FontFamily.Monospace)
                }
            }
        )
    }

    // Detailed Track About Dialog (Cover art, Format, Bitrate, Size, etc.)
    if (selectedAboutTrack != null) {
        TrackAboutDialog(
            track = selectedAboutTrack!!,
            onDismiss = { selectedAboutTrack = null }
        )
    }
}

@Composable
fun TopHeaderBar(
    connectedDacName: String?,
    isDirectDacActive: Boolean,
    isExclusiveBitPerfect: Boolean,
    onDacClick: () -> Unit,
    onAddMusicClick: () -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .height(44.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        // App Title
        Text(
            text = "MonoFLAC",
            fontSize = 18.sp,
            fontWeight = FontWeight.Bold,
            fontFamily = FontFamily.Monospace,
            color = MonoWhite
        )

        Row(verticalAlignment = Alignment.CenterVertically) {
            // DAC Button
            val dacLabel = when {
                connectedDacName != null && isExclusiveBitPerfect -> "DAC: $connectedDacName [EXCLUSIVE]"
                connectedDacName != null && isDirectDacActive -> "DAC: $connectedDacName [DIRECT]"
                connectedDacName != null -> "DAC: $connectedDacName"
                else -> "OUTPUT: System"
            }

            Box(
                modifier = Modifier
                    .border(1.dp, if (connectedDacName != null) MonoWhite else MonoBorder, RoundedCornerShape(2.dp))
                    .background(if (isExclusiveBitPerfect || isDirectDacActive) MonoAccentDim else MonoCard)
                    .clickable { onDacClick() }
                    .padding(horizontal = 8.dp, vertical = 6.dp)
            ) {
                Text(
                    text = dacLabel,
                    fontSize = 11.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.SemiBold,
                    color = if (connectedDacName != null) MonoWhite else MonoGrayMedium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }

            Spacer(modifier = Modifier.width(6.dp))

            // Add Music Button
            Box(
                modifier = Modifier
                    .border(1.dp, MonoWhite, RoundedCornerShape(2.dp))
                    .background(MonoCard)
                    .clickable { onAddMusicClick() }
                    .padding(horizontal = 8.dp, vertical = 6.dp)
            ) {
                Text(
                    text = "+ Add Files",
                    fontSize = 11.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold,
                    color = MonoWhite
                )
            }
        }
    }
}

@Composable
fun TabRow(
    activeTab: Int,
    playlistCount: Int,
    onSelectTab: (Int) -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .height(36.dp)
    ) {
        // Tab 0: Playlist
        Box(
            modifier = Modifier
                .weight(1f)
                .fillMaxSize()
                .background(if (activeTab == 0) MonoWhite else MonoCard)
                .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                .clickable { onSelectTab(0) },
            contentAlignment = Alignment.Center
        ) {
            Text(
                text = "PLAYLIST ($playlistCount)",
                fontSize = 12.sp,
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold,
                color = if (activeTab == 0) MonoBlack else MonoGrayMedium
            )
        }

        Spacer(modifier = Modifier.width(4.dp))

        // Tab 1: Lyrics
        Box(
            modifier = Modifier
                .weight(1f)
                .fillMaxSize()
                .background(if (activeTab == 1) MonoWhite else MonoCard)
                .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                .clickable { onSelectTab(1) },
            contentAlignment = Alignment.Center
        ) {
            Text(
                text = "SYNCED LYRICS (.lrc)",
                fontSize = 12.sp,
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold,
                color = if (activeTab == 1) MonoBlack else MonoGrayMedium
            )
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun PlaylistView(
    tracks: List<TrackItem>,
    currentTrackIndex: Int,
    onTrackClick: (Int) -> Unit,
    onTrackLongClick: (TrackItem) -> Unit,
    onMoveUp: (Int) -> Unit,
    onMoveDown: (Int) -> Unit
) {
    if (tracks.isEmpty()) {
        Box(
            modifier = Modifier.fillMaxSize(),
            contentAlignment = Alignment.Center
        ) {
            Text(
                text = "No audio files loaded.\nTap '+ Add Files' to load FLAC/Lossless tracks.",
                color = MonoGrayMedium,
                fontFamily = FontFamily.Monospace,
                fontSize = 13.sp,
                lineHeight = 18.sp,
                textAlign = TextAlign.Center
            )
        }
        return
    }

    LazyColumn(modifier = Modifier.fillMaxSize()) {
        itemsIndexed(tracks) { index, track ->
            val isCurrent = index == currentTrackIndex
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(if (isCurrent) MonoDark else Color.Transparent)
                    .border(
                        1.dp,
                        if (isCurrent) MonoWhite else MonoBorder,
                        RoundedCornerShape(2.dp)
                    )
                    .combinedClickable(
                        onClick = { onTrackClick(index) },
                        onLongClick = { onTrackLongClick(track) }
                    )
                    .padding(horizontal = 8.dp, vertical = 6.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                // Index / Playing indicator
                Text(
                    text = if (isCurrent) "▶" else String.format("%02d", index + 1),
                    fontSize = 12.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold,
                    color = if (isCurrent) MonoWhite else MonoGrayMedium,
                    modifier = Modifier.width(26.dp)
                )

                // Title, Artist, Hi-Res info & Bitrate/Size
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = track.title,
                        fontSize = 13.sp,
                        fontWeight = if (isCurrent) FontWeight.Bold else FontWeight.Normal,
                        color = MonoWhite,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        text = "${track.artist}  •  ${track.formatBadge}",
                        fontSize = 10.sp,
                        fontFamily = FontFamily.Monospace,
                        color = MonoGrayMedium,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    val qualityStats = buildString {
                        if (track.bitrateKbps.isNotEmpty()) append(track.bitrateKbps)
                        if (track.fileSizeMb.isNotEmpty()) {
                            if (isNotEmpty()) append("  •  ")
                            append(track.fileSizeMb)
                        }
                    }
                    if (qualityStats.isNotEmpty()) {
                        Text(
                            text = qualityStats,
                            fontSize = 9.sp,
                            fontFamily = FontFamily.Monospace,
                            color = MonoGrayDark
                        )
                    }
                }

                // Duration
                Text(
                    text = track.formattedDuration,
                    fontSize = 11.sp,
                    fontFamily = FontFamily.Monospace,
                    color = MonoGrayLight,
                    modifier = Modifier.padding(horizontal = 6.dp)
                )

                // Queue reordering buttons: Move Up and Move Down
                Row {
                    Box(
                        modifier = Modifier
                            .size(24.dp)
                            .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                            .clickable(enabled = index > 0) { onMoveUp(index) },
                        contentAlignment = Alignment.Center
                    ) {
                        Text(
                            text = "▲",
                            fontSize = 10.sp,
                            color = if (index > 0) MonoWhite else MonoGrayDark
                        )
                    }
                    Spacer(modifier = Modifier.width(4.dp))
                    Box(
                        modifier = Modifier
                            .size(24.dp)
                            .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                            .clickable(enabled = index < tracks.size - 1) { onMoveDown(index) },
                        contentAlignment = Alignment.Center
                    ) {
                        Text(
                            text = "▼",
                            fontSize = 10.sp,
                            color = if (index < tracks.size - 1) MonoWhite else MonoGrayDark
                        )
                    }
                }
            }
            Spacer(modifier = Modifier.height(4.dp))
        }
    }
}

@Composable
fun LyricsView(
    lines: List<LyricLine>,
    activeIndex: Int,
    onSeekTo: (Long) -> Unit,
    onPickLrc: () -> Unit
) {
    if (lines.isEmpty()) {
        Column(
            modifier = Modifier.fillMaxSize(),
            verticalArrangement = Arrangement.Center,
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Text(
                text = "No synced lyrics (.lrc) available.",
                color = MonoGrayMedium,
                fontFamily = FontFamily.Monospace,
                fontSize = 13.sp
            )
            Spacer(modifier = Modifier.height(12.dp))
            Box(
                modifier = Modifier
                    .border(1.dp, MonoWhite, RoundedCornerShape(2.dp))
                    .background(MonoCard)
                    .clickable { onPickLrc() }
                    .padding(horizontal = 14.dp, vertical = 8.dp)
            ) {
                Text(
                    text = "Load .lrc File",
                    fontSize = 12.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold,
                    color = MonoWhite
                )
            }
        }
        return
    }

    Column(modifier = Modifier.fillMaxSize()) {
        // Top action bar inside lyrics tab
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 8.dp, vertical = 4.dp),
            horizontalArrangement = Arrangement.End
        ) {
            Box(
                modifier = Modifier
                    .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                    .background(MonoDark)
                    .clickable { onPickLrc() }
                    .padding(horizontal = 8.dp, vertical = 4.dp)
            ) {
                Text(
                    text = "Change .lrc",
                    fontSize = 10.sp,
                    fontFamily = FontFamily.Monospace,
                    color = MonoGrayLight
                )
            }
        }

        val listState = rememberLazyListState()

        // Keep active lyric in center without animated scrolling
        LaunchedEffect(activeIndex) {
            if (activeIndex in lines.indices) {
                val target = (activeIndex - 2).coerceAtLeast(0)
                listState.scrollToItem(target)
            }
        }

        LazyColumn(
            state = listState,
            modifier = Modifier
                .fillMaxSize()
                .padding(horizontal = 8.dp)
        ) {
            itemsIndexed(lines) { index, line ->
                val isActive = index == activeIndex
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clickable { onSeekTo(line.timestampMs) }
                        .padding(vertical = 6.dp)
                ) {
                    Text(
                        text = if (isActive) "▶ ${line.text}" else line.text,
                        fontSize = if (isActive) 16.sp else 13.sp,
                        fontWeight = if (isActive) FontWeight.Bold else FontWeight.Normal,
                        fontFamily = FontFamily.Monospace,
                        color = if (isActive) MonoWhite else MonoGrayDark
                    )
                }
            }
        }
    }
}

@Composable
fun BottomPlaybackControls(
    currentTrack: TrackItem?,
    isPlaying: Boolean,
    currentPosMs: Long,
    durationMs: Long,
    playMode: Int,
    shuffleMode: Boolean,
    volume: Float,
    onTogglePlayPause: () -> Unit,
    onStop: () -> Unit,
    onPrev: () -> Unit,
    onNext: () -> Unit,
    onCyclePlayMode: () -> Unit,
    onToggleShuffle: () -> Unit,
    onSeek: (Long) -> Unit,
    onVolumeChange: (Float) -> Unit
) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(MonoCard)
            .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
            .padding(8.dp)
    ) {
        // Track Header: Title, Artist, Lossless Specs
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = currentTrack?.let { "${it.title} — ${it.artist}" } ?: "MonoFLAC Ready",
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Bold,
                    color = MonoWhite,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                val badge = currentTrack?.let {
                    val stats = buildString {
                        append(it.formatBadge)
                        if (it.bitrateKbps.isNotEmpty()) append("  •  ${it.bitrateKbps}")
                        if (it.fileSizeMb.isNotEmpty()) append("  •  ${it.fileSizeMb}")
                    }
                    stats
                } ?: "Lossless FLAC Audio Player"
                Text(
                    text = badge,
                    fontSize = 10.sp,
                    fontFamily = FontFamily.Monospace,
                    color = MonoGrayMedium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
        }

        Spacer(modifier = Modifier.height(4.dp))

        // Progress Bar & Time Stamps
        val totalSec = ((if (durationMs > 0) durationMs else currentTrack?.durationMs ?: 0L) / 1000).coerceAtLeast(0)
        val curSec = (currentPosMs / 1000).coerceAtLeast(0)
        val curStr = String.format("%02d:%02d", curSec / 60, curSec % 60)
        val totStr = String.format("%02d:%02d", totalSec / 60, totalSec % 60)

        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                text = curStr,
                fontSize = 11.sp,
                fontFamily = FontFamily.Monospace,
                color = MonoGrayLight
            )

            val sliderMax = if (durationMs > 0) durationMs.toFloat() else (currentTrack?.durationMs?.toFloat() ?: 100f)
            Slider(
                value = currentPosMs.toFloat().coerceIn(0f, sliderMax),
                onValueChange = { onSeek(it.toLong()) },
                valueRange = 0f..sliderMax.coerceAtLeast(1f),
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 8.dp),
                colors = SliderDefaults.colors(
                    thumbColor = MonoWhite,
                    activeTrackColor = MonoWhite,
                    inactiveTrackColor = MonoGrayDark
                )
            )

            Text(
                text = totStr,
                fontSize = 11.sp,
                fontFamily = FontFamily.Monospace,
                color = MonoGrayLight
            )
        }

        // Transport Controls Row
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                // Prev button |<
                ControlButton(label = "|<", onClick = onPrev)
                Spacer(modifier = Modifier.width(4.dp))

                // Play / Pause ▶ / ||
                ControlButton(
                    label = if (isPlaying) "||" else "▶",
                    onClick = onTogglePlayPause,
                    highlight = isPlaying
                )
                Spacer(modifier = Modifier.width(4.dp))

                // Stop ■
                ControlButton(label = "■", onClick = onStop)
                Spacer(modifier = Modifier.width(4.dp))

                // Next >|
                ControlButton(label = ">|", onClick = onNext)
            }

            Row(verticalAlignment = Alignment.CenterVertically) {
                // Loop Mode Button (3 states: 0 = OFF, 1 = ALL, 2 = 1)
                val loopLabel = when (playMode) {
                    1 -> "↻ ALL"
                    2 -> "↻ 1"
                    else -> "↻ OFF"
                }
                val isLoopActive = playMode != 0
                val isRepeatOne = playMode == 2

                Box(
                    modifier = Modifier
                        .border(
                            1.dp,
                            if (isLoopActive) MonoWhite else MonoBorder,
                            RoundedCornerShape(2.dp)
                        )
                        .background(
                            when {
                                isRepeatOne -> MonoWhite
                                isLoopActive -> MonoDark
                                else -> Color.Transparent
                            }
                        )
                        .clickable { onCyclePlayMode() }
                        .padding(horizontal = 8.dp, vertical = 6.dp)
                ) {
                    Text(
                        text = loopLabel,
                        fontSize = 10.sp,
                        fontFamily = FontFamily.Monospace,
                        fontWeight = FontWeight.Bold,
                        color = when {
                            isRepeatOne -> MonoBlack
                            isLoopActive -> MonoWhite
                            else -> MonoGrayMedium
                        }
                    )
                }

                Spacer(modifier = Modifier.width(6.dp))

                // Shuffle Button (states: OFF, ON)
                Box(
                    modifier = Modifier
                        .border(
                            1.dp,
                            if (shuffleMode) MonoWhite else MonoBorder,
                            RoundedCornerShape(2.dp)
                        )
                        .background(if (shuffleMode) MonoWhite else Color.Transparent)
                        .clickable { onToggleShuffle() }
                        .padding(horizontal = 8.dp, vertical = 6.dp)
                ) {
                    Text(
                        text = if (shuffleMode) "⇄ ON" else "⇄ OFF",
                        fontSize = 10.sp,
                        fontFamily = FontFamily.Monospace,
                        fontWeight = FontWeight.Bold,
                        color = if (shuffleMode) MonoBlack else MonoGrayMedium
                    )
                }
            }
        }

        Spacer(modifier = Modifier.height(4.dp))

        // Volume row with dedicated tactile [-] and [+] step buttons
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                text = "VOL",
                fontSize = 10.sp,
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold,
                color = MonoGrayMedium
            )

            Spacer(modifier = Modifier.width(6.dp))

            // Dedicated [-] step button (decrease 5%)
            Box(
                modifier = Modifier
                    .size(28.dp)
                    .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                    .background(MonoDark)
                    .clickable { onVolumeChange((volume - 0.05f).coerceIn(0f, 1f)) },
                contentAlignment = Alignment.Center
            ) {
                Text(
                    text = "-",
                    fontSize = 16.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold,
                    color = MonoWhite
                )
            }

            Slider(
                value = volume,
                onValueChange = onVolumeChange,
                valueRange = 0f..1f,
                modifier = Modifier
                    .weight(1f)
                    .padding(horizontal = 6.dp),
                colors = SliderDefaults.colors(
                    thumbColor = MonoWhite,
                    activeTrackColor = MonoWhite,
                    inactiveTrackColor = MonoGrayDark
                )
            )

            // Dedicated [+] step button (increase 5%)
            Box(
                modifier = Modifier
                    .size(28.dp)
                    .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                    .background(MonoDark)
                    .clickable { onVolumeChange((volume + 0.05f).coerceIn(0f, 1f)) },
                contentAlignment = Alignment.Center
            ) {
                Text(
                    text = "+",
                    fontSize = 15.sp,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold,
                    color = MonoWhite
                )
            }

            Spacer(modifier = Modifier.width(6.dp))

            Text(
                text = "${(volume * 100).roundToInt()}%",
                fontSize = 10.sp,
                fontFamily = FontFamily.Monospace,
                color = MonoGrayLight,
                modifier = Modifier.width(36.dp)
            )
        }
    }
}

@Composable
fun ControlButton(
    label: String,
    onClick: () -> Unit,
    highlight: Boolean = false
) {
    Box(
        modifier = Modifier
            .size(36.dp)
            .border(1.dp, if (highlight) MonoWhite else MonoBorder, RoundedCornerShape(2.dp))
            .background(if (highlight) MonoWhite else MonoDark)
            .clickable { onClick() },
        contentAlignment = Alignment.Center
    ) {
        Text(
            text = label,
            fontSize = 13.sp,
            fontFamily = FontFamily.Monospace,
            fontWeight = FontWeight.Bold,
            color = if (highlight) MonoBlack else MonoWhite
        )
    }
}

@Composable
fun DacInfoDialog(
    dacName: String?,
    isDirectActive: Boolean,
    isExclusiveActive: Boolean,
    onRequestUsbPermission: () -> Unit,
    onToggleDirect: () -> Unit,
    onDismiss: () -> Unit
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = MonoDark,
        titleContentColor = MonoWhite,
        textContentColor = MonoGrayLight,
        title = {
            Text(
                text = "DAC & Bit-Perfect Mode",
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold
            )
        },
        text = {
            Column {
                Text(
                    text = if (dacName != null) "Detected Hardware DAC:\n$dacName" else "No USB DAC detected.\nUsing Android System Audio.",
                    fontFamily = FontFamily.Monospace,
                    fontSize = 13.sp,
                    color = MonoWhite
                )
                Spacer(modifier = Modifier.height(10.dp))
                if (dacName != null) {
                    val statusText = when {
                        isExclusiveActive -> "EXCLUSIVE BIT-PERFECT (HiBy Mode)\n• Bypassing Android AudioFlinger\n• Other apps blocked from DAC\n• Raw Lossless PCM stream"
                        isDirectActive -> "DIRECT (AudioTrack)\n• Tap 'Request USB Exclusive' to isolate DAC"
                        else -> "SYSTEM ROUTED (Shared mixer)"
                    }
                    Text(
                        text = "Hardware Mode:\n$statusText",
                        fontFamily = FontFamily.Monospace,
                        fontSize = 11.sp,
                        color = if (isExclusiveActive) MonoWhite else MonoGrayLight,
                        lineHeight = 16.sp
                    )

                    if (!isExclusiveActive) {
                        Spacer(modifier = Modifier.height(10.dp))
                        Box(
                            modifier = Modifier
                                .border(1.dp, MonoWhite, RoundedCornerShape(2.dp))
                                .background(MonoAccentDim)
                                .clickable { onRequestUsbPermission() }
                                .padding(horizontal = 8.dp, vertical = 6.dp)
                        ) {
                            Text(
                                text = "Request USB Exclusive Permission",
                                fontSize = 11.sp,
                                fontFamily = FontFamily.Monospace,
                                fontWeight = FontWeight.Bold,
                                color = MonoWhite
                            )
                        }
                    }
                }
            }
        },
        confirmButton = {
            if (dacName != null) {
                TextButton(onClick = onToggleDirect) {
                    Text(
                        text = if (isDirectActive || isExclusiveActive) "Switch to System" else "Enable Direct DAC",
                        color = MonoWhite,
                        fontFamily = FontFamily.Monospace,
                        fontWeight = FontWeight.Bold
                    )
                }
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text("Close", color = MonoGrayMedium, fontFamily = FontFamily.Monospace)
            }
        }
    )
}

@Composable
fun TrackAboutDialog(
    track: TrackItem,
    onDismiss: () -> Unit
) {
    val bitmap = remember(track.artworkPath) {
        track.artworkPath?.let { path ->
            try {
                val f = File(path)
                if (f.exists()) BitmapFactory.decodeFile(f.absolutePath) else null
            } catch (_: Exception) {
                null
            }
        }
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = MonoDark,
        titleContentColor = MonoWhite,
        textContentColor = MonoGrayLight,
        title = {
            Text(
                text = "Track Information",
                fontFamily = FontFamily.Monospace,
                fontWeight = FontWeight.Bold,
                fontSize = 16.sp
            )
        },
        text = {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .verticalScroll(rememberScrollState()),
                horizontalAlignment = Alignment.CenterHorizontally
            ) {
                // 1. Cover Art (Embedded Album Art or Fallback Box)
                if (bitmap != null) {
                    Image(
                        bitmap = bitmap.asImageBitmap(),
                        contentDescription = "Cover Art",
                        modifier = Modifier
                            .size(160.dp)
                            .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                            .background(MonoBlack),
                        contentScale = ContentScale.Crop
                    )
                } else {
                    Box(
                        modifier = Modifier
                            .size(140.dp)
                            .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                            .background(MonoBlack),
                        contentAlignment = Alignment.Center
                    ) {
                        Text(
                            text = "[ NO COVER ART ]",
                            fontFamily = FontFamily.Monospace,
                            fontSize = 11.sp,
                            color = MonoGrayMedium
                        )
                    }
                }

                Spacer(modifier = Modifier.height(12.dp))

                // 2. Track Title & Artist
                Text(
                    text = track.title,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold,
                    fontSize = 14.sp,
                    color = MonoWhite,
                    textAlign = TextAlign.Center,
                    modifier = Modifier.fillMaxWidth()
                )
                Text(
                    text = "${track.artist} — ${track.album}",
                    fontFamily = FontFamily.Monospace,
                    fontSize = 11.sp,
                    color = MonoGrayLight,
                    textAlign = TextAlign.Center,
                    modifier = Modifier.fillMaxWidth()
                )

                Spacer(modifier = Modifier.height(12.dp))

                // 3. Technical Metadata Spec Table
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .background(MonoBlack)
                        .border(1.dp, MonoBorder, RoundedCornerShape(2.dp))
                        .padding(8.dp)
                ) {
                    MetaRow(label = "Format:", value = track.formatBadge)
                    MetaRow(label = "Bitrate:", value = if (track.bitrateKbps.isNotEmpty()) track.bitrateKbps else "Lossless Variable")
                    MetaRow(label = "File Size:", value = if (track.fileSize > 0) "${track.fileSizeMb} (${track.fileSize} bytes)" else "Unknown")
                    MetaRow(label = "Sample Rate:", value = "${track.sampleRate} Hz")
                    MetaRow(label = "Bit Depth:", value = "${track.bitDepth}-bit")
                    MetaRow(label = "Duration:", value = "${track.formattedDuration} (${track.durationMs / 1000}s)")
                    MetaRow(label = "Embedded Lyrics:", value = if (track.lrcContent != null) "Yes (Available)" else "None")
                }

                Spacer(modifier = Modifier.height(8.dp))

                // File URI
                Text(
                    text = "Source: ${track.uri}",
                    fontFamily = FontFamily.Monospace,
                    fontSize = 9.sp,
                    color = MonoGrayDark,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis
                )
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text(
                    text = "Close",
                    color = MonoWhite,
                    fontFamily = FontFamily.Monospace,
                    fontWeight = FontWeight.Bold
                )
            }
        }
    )
}

@Composable
fun MetaRow(label: String, value: String) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 2.dp),
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Text(
            text = label,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            color = MonoGrayMedium
        )
        Text(
            text = value,
            fontFamily = FontFamily.Monospace,
            fontSize = 11.sp,
            fontWeight = FontWeight.Bold,
            color = MonoWhite
        )
    }
}
