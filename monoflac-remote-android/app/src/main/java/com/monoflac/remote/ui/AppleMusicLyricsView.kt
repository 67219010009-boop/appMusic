package com.monoflac.remote.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.SystemClock
import androidx.compose.animation.Crossfade
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsDraggedAsState
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.monoflac.remote.data.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

private const val INTERLUDE_MIN_GAP_SEC = 3.5

/**
 * Matches MonoFLAC Desktop's 48x48 3-pass separable 5-tap box blur ambient backdrop.
 * Computed once per cover URL on Dispatchers.IO so scrolling & 120 FPS karaoke cost zero CPU.
 */
private object AmbientBackdropCache {
    private val cache = object : LinkedHashMap<String, ImageBitmap>(8, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ImageBitmap>?): Boolean =
            size > 8
    }

    suspend fun load(client: OkHttpClient, coverUrl: String): ImageBitmap? = withContext(Dispatchers.IO) {
        synchronized(cache) { cache[coverUrl] }?.let { return@withContext it }

        val bytes = runCatching {
            val req = Request.Builder().url(coverUrl).get().build()
            client.newCall(req).execute().use { resp ->
                if (!resp.isSuccessful) return@use null
                resp.body?.bytes()
            }
        }.getOrNull() ?: return@withContext null

        val raw = BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: return@withContext null
        val small = Bitmap.createScaledBitmap(raw, 48, 48, true)
        if (raw != small) raw.recycle()

        val w = small.width
        val h = small.height
        val src = IntArray(w * h)
        val tmp = IntArray(w * h)
        small.getPixels(src, 0, w, 0, 0, w, h)

        fun blurPass(horizontal: Boolean) {
            for (y in 0 until h) {
                for (x in 0 until w) {
                    var r = 0
                    var g = 0
                    var b = 0
                    var count = 0
                    for (k in -2..2) {
                        val nx = if (horizontal) (x + k).coerceIn(0, w - 1) else x
                        val ny = if (horizontal) y else (y + k).coerceIn(0, h - 1)
                        val px = src[ny * w + nx]
                        r += (px ushr 16) and 0xFF
                        g += (px ushr 8) and 0xFF
                        b += px and 0xFF
                        count++
                    }
                    tmp[y * w + x] = (0xFF shl 24) or ((r / count) shl 16) or ((g / count) shl 8) or (b / count)
                }
            }
            System.arraycopy(tmp, 0, src, 0, w * h)
        }

        repeat(3) {
            blurPass(true)
            blurPass(false)
        }

        // Studio dark contrast floor: 0.38 cover + 0.62 #0B0D10 + gentle vertical edge dim
        val br = 0x0B.toDouble()
        val bg = 0x0D.toDouble()
        val bb = 0x10.toDouble()
        for (y in 0 until h) {
            val vy = y.toDouble() / (h - 1).coerceAtLeast(1)
            val edgeDim = 1.0 - 0.25 * (2.0 * vy - 1.0).pow(2.0)
            val coverMix = 0.42 * edgeDim
            val baseMix = 1.0 - coverMix
            for (x in 0 until w) {
                val px = src[y * w + x]
                val nr = (((px ushr 16) and 0xFF) * coverMix + br * baseMix).roundToInt().coerceIn(0, 255)
                val ng = (((px ushr 8) and 0xFF) * coverMix + bg * baseMix).roundToInt().coerceIn(0, 255)
                val nb = ((px and 0xFF) * coverMix + bb * baseMix).roundToInt().coerceIn(0, 255)
                src[y * w + x] = (0xFF shl 24) or (nr shl 16) or (ng shl 8) or nb
            }
        }

        val out = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        out.setPixels(src, 0, w, 0, 0, w, h)
        small.recycle()
        val scaled = Bitmap.createScaledBitmap(out, 256, 256, true)
        out.recycle()
        val img = scaled.asImageBitmap()
        synchronized(cache) { cache[coverUrl] = img }
        img
    }
}

@Composable
fun AppleMusicLyricsView(
    track: TrackSummary,
    coverUrl: String?,
    okHttp: OkHttpClient,
    lyrics: LyricsPayload,
    clockFlow: StateFlow<PlaybackClock>,
    showRomaji: Boolean,
    showThai: Boolean,
    showEnglish: Boolean,
    onToggleSubtitle: (String) -> Unit,
    onSeek: (Double) -> Unit
) {
    val clock by clockFlow.collectAsState()
    val livePosState = remember { mutableDoubleStateOf(clock.currentPosSec(SystemClock.elapsedRealtime())) }

    // Native 60-120 FPS frame clock scoped strictly to active karaoke / interlude readers
    LaunchedEffect(clock) {
        livePosState.doubleValue = clock.currentPosSec(SystemClock.elapsedRealtime())
        if (clock.isPlaying) {
            while (true) {
                withFrameNanos {
                    livePosState.doubleValue = clock.currentPosSec(SystemClock.elapsedRealtime())
                }
            }
        }
    }

    var backdrop by remember { mutableStateOf<ImageBitmap?>(null) }
    LaunchedEffect(coverUrl) {
        backdrop = if (coverUrl != null) AmbientBackdropCache.load(okHttp, coverUrl) else null
    }

    val listState = rememberLazyListState()
    var viewportHeightPx by remember { mutableIntStateOf(0) }
    val isDragged by listState.interactionSource.collectIsDraggedAsState()
    var userBrowsing by remember { mutableStateOf(false) }

    LaunchedEffect(isDragged) {
        if (isDragged) {
            userBrowsing = true
        } else if (userBrowsing) {
            delay(4000L)
            userBrowsing = false
        }
    }

    val activeIdx by remember(lyrics) {
        derivedStateOf { lyrics.findActiveLineIndex(livePosState.doubleValue) }
    }
    val showIntroDots by remember(lyrics) {
        derivedStateOf {
            val first = lyrics.lines.firstOrNull() ?: return@derivedStateOf false
            first.timeSec >= INTERLUDE_MIN_GAP_SEC &&
                livePosState.doubleValue >= 0.0 &&
                livePosState.doubleValue < (first.timeSec - 0.15)
        }
    }
    val posProvider = remember(livePosState) { { livePosState.doubleValue } }

    LaunchedEffect(activeIdx, showIntroDots, userBrowsing, viewportHeightPx) {
        if (!userBrowsing && activeIdx >= 0 && activeIdx < lyrics.lines.size && viewportHeightPx > 0) {
            val targetIndex = activeIdx + (if (showIntroDots) 1 else 0)
            listState.animateScrollToItem(
                index = targetIndex,
                scrollOffset = -(viewportHeightPx * 0.28f).toInt()
            )
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(MonoColors.Background)
    ) {
        // Cached ambient blurred album-art backdrop
        Crossfade(targetState = backdrop, animationSpec = tween(550), label = "backdrop") { bmp ->
            if (bmp != null) {
                Image(
                    bitmap = bmp,
                    contentDescription = null,
                    contentScale = ContentScale.Crop,
                    modifier = Modifier.fillMaxSize()
                )
            }
        }

        // Subtle dark tint for crisp contrast
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(Color.Black.copy(alpha = 0.22f))
        )

        if (lyrics.lines.isEmpty()) {
            Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Text(
                    "No lyrics for this track",
                    color = MonoColors.TextSecondary,
                    fontSize = 15.sp
                )
            }
        } else {
            LazyColumn(
                state = listState,
                modifier = Modifier
                    .fillMaxSize()
                    .onSizeChanged { viewportHeightPx = it.height },
                contentPadding = PaddingValues(top = 112.dp, bottom = 220.dp, start = 20.dp, end = 20.dp),
                verticalArrangement = Arrangement.spacedBy(18.dp)
            ) {
                if (showIntroDots) {
                    item(key = "interlude_intro", contentType = "interlude") {
                        val firstTime = lyrics.lines.first().timeSec.coerceAtLeast(1.0)
                        InterludeDots(
                            startSec = 0.0,
                            endSec = firstTime,
                            posProvider = posProvider
                        )
                    }
                }

                itemsIndexed(
                    items = lyrics.lines,
                    key = { idx, _ -> idx },
                    contentType = { _, _ -> "lyric_line" }
                ) { idx, line ->
                    val isActive = idx == activeIdx
                    val isPast = activeIdx >= 0 && idx < activeIdx
                    val nextLine = lyrics.lines.getOrNull(idx + 1)
                    val gapAfter = if (nextLine != null && line.endSec > line.timeSec) {
                        nextLine.timeSec - line.endSec
                    } else 0.0

                    Column(modifier = Modifier.fillMaxWidth()) {
                        LyricLineBlock(
                            line = line,
                            isActive = isActive,
                            isPast = isPast,
                            posProvider = posProvider,
                            showRomaji = showRomaji,
                            showThai = showThai,
                            showEnglish = showEnglish,
                            onClick = { if (line.timeSec >= 0.0) onSeek(line.timeSec) }
                        )

                        if (nextLine != null && gapAfter >= INTERLUDE_MIN_GAP_SEC) {
                            GapInterludeSlot(
                                gapStartSec = line.endSec,
                                gapEndSec = nextLine.timeSec,
                                posProvider = posProvider
                            )
                        }
                    }
                }
            }
        }

        // Top soft edge fade
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(92.dp)
                .align(Alignment.TopCenter)
                .background(
                    Brush.verticalGradient(
                        listOf(
                            MonoColors.Background.copy(alpha = 0.88f),
                            MonoColors.Background.copy(alpha = 0.45f),
                            Color.Transparent
                        )
                    )
                )
        )

        // Bottom soft edge fade
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(96.dp)
                .align(Alignment.BottomCenter)
                .background(
                    Brush.verticalGradient(
                        listOf(
                            Color.Transparent,
                            MonoColors.Background.copy(alpha = 0.55f),
                            MonoColors.Background.copy(alpha = 0.92f)
                        )
                    )
                )
        )

        // Floating top bar: track title + RO / TH / EN chips
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .align(Alignment.TopCenter)
                .padding(horizontal = 16.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    track.title.ifBlank { "Lyrics" },
                    color = Color.White,
                    fontWeight = FontWeight.SemiBold,
                    fontSize = 14.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                if (track.artist.isNotBlank()) {
                    Text(
                        track.artist,
                        color = Color.White.copy(alpha = 0.65f),
                        fontSize = 11.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                FilterChip(selected = showRomaji, onClick = { onToggleSubtitle("ro") }, label = { Text("RO", fontSize = 11.sp) })
                FilterChip(selected = showThai, onClick = { onToggleSubtitle("th") }, label = { Text("TH", fontSize = 11.sp) })
                FilterChip(selected = showEnglish, onClick = { onToggleSubtitle("en") }, label = { Text("EN", fontSize = 11.sp) })
            }
        }
    }
}

@Composable
private fun LyricLineBlock(
    line: LyricLine,
    isActive: Boolean,
    isPast: Boolean,
    posProvider: () -> Double,
    showRomaji: Boolean,
    showThai: Boolean,
    showEnglish: Boolean,
    onClick: () -> Unit
) {
    val alignEnd = line.voice.equals("v2", ignoreCase = true) || line.voice.equals("f", ignoreCase = true)
    val textAlign = if (alignEnd) TextAlign.End else TextAlign.Start

    val scale by animateFloatAsState(
        targetValue = if (isActive) 1.035f else 1.0f,
        animationSpec = tween(220),
        label = "line_scale"
    )
    val alpha by animateFloatAsState(
        targetValue = when {
            isActive -> 1.0f
            isPast -> 0.36f
            else -> 0.52f
        },
        animationSpec = tween(220),
        label = "line_alpha"
    )
    val shiftY by animateFloatAsState(
        targetValue = if (isActive) -4f else 0f,
        animationSpec = tween(220),
        label = "line_shift"
    )

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .graphicsLayer {
                scaleX = scale
                scaleY = scale
                translationY = shiftY
                this.alpha = alpha
                transformOrigin = androidx.compose.ui.graphics.TransformOrigin(if (alignEnd) 1f else 0f, 0.5f)
            }
            .clip(RoundedCornerShape(10.dp))
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null,
                onClick = onClick
            )
            .padding(vertical = 2.dp),
        horizontalAlignment = if (alignEnd) Alignment.End else Alignment.Start
    ) {
        if (isActive && line.words.isNotEmpty()) {
            KaraokeMainText(words = line.words, posProvider = posProvider, textAlign = textAlign)
        } else {
            Text(
                line.text,
                color = Color.White,
                fontSize = 22.sp,
                lineHeight = 29.sp,
                fontWeight = if (isActive) FontWeight.Bold else FontWeight.SemiBold,
                textAlign = textAlign
            )
        }

        if (showRomaji && line.romaji.isNotBlank()) {
            Spacer(Modifier.height(3.dp))
            if (isActive && line.romajiWords.isNotEmpty()) {
                KaraokeRomajiText(words = line.romajiWords, posProvider = posProvider, textAlign = textAlign)
            } else {
                Text(
                    line.romaji,
                    color = Color.White.copy(alpha = if (isActive) 0.78f else 0.58f),
                    fontSize = 13.sp,
                    lineHeight = 18.sp,
                    textAlign = textAlign
                )
            }
        }

        if (showThai && line.th.isNotBlank()) {
            Spacer(Modifier.height(2.dp))
            Text(
                line.th,
                color = if (isActive) MonoColors.Accent else Color.White.copy(alpha = 0.62f),
                fontSize = 14.sp,
                lineHeight = 20.sp,
                textAlign = textAlign
            )
        }

        if (showEnglish && line.en.isNotBlank()) {
            Spacer(Modifier.height(2.dp))
            Text(
                line.en,
                color = Color.White.copy(alpha = if (isActive) 0.70f else 0.50f),
                fontSize = 12.sp,
                lineHeight = 17.sp,
                textAlign = textAlign
            )
        }
    }
}

@Composable
private fun KaraokeMainText(
    words: List<LyricWord>,
    posProvider: () -> Double,
    textAlign: TextAlign
) {
    val livePosSec = posProvider()
    val rich = buildAnnotatedString {
        for (w in words) {
            val p = LyricsPayload.computeWordProgress(w, livePosSec)
            val col = when {
                p >= 1f -> Color.White
                p > 0f -> lerp(MonoColors.Accent, Color.White, 0.35f + 0.65f * p)
                else -> Color.White.copy(alpha = 0.42f)
            }
            withStyle(SpanStyle(color = col, fontWeight = FontWeight.Bold)) {
                append(w.text)
            }
        }
    }
    Text(
        rich,
        fontSize = 23.sp,
        lineHeight = 30.sp,
        textAlign = textAlign
    )
}

@Composable
private fun KaraokeRomajiText(
    words: List<LyricWord>,
    posProvider: () -> Double,
    textAlign: TextAlign
) {
    val livePosSec = posProvider()
    val rRich = buildAnnotatedString {
        for (w in words) {
            val p = LyricsPayload.computeWordProgress(w, livePosSec)
            val col = when {
                p >= 1f -> Color.White.copy(alpha = 0.92f)
                p > 0f -> lerp(MonoColors.Accent, Color.White, 0.45f * p)
                else -> Color.White.copy(alpha = 0.42f)
            }
            withStyle(SpanStyle(color = col, fontWeight = FontWeight.Medium)) {
                append(w.text)
            }
        }
    }
    Text(rRich, fontSize = 13.sp, lineHeight = 18.sp, textAlign = textAlign)
}

@Composable
private fun GapInterludeSlot(
    gapStartSec: Double,
    gapEndSec: Double,
    posProvider: () -> Double
) {
    val visible by remember(gapStartSec, gapEndSec, posProvider) {
        derivedStateOf {
            val t = posProvider()
            t >= gapStartSec && t < gapEndSec - 0.15
        }
    }
    if (visible) {
        Spacer(Modifier.height(14.dp))
        InterludeDots(startSec = gapStartSec, endSec = gapEndSec, posProvider = posProvider)
    }
}

@Composable
private fun InterludeDots(startSec: Double, endSec: Double, posProvider: () -> Double) {
    val span = (endSec - startSec).coerceAtLeast(0.5)
    Row(
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier.padding(vertical = 4.dp)
    ) {
        for (i in 0..2) {
            Box(
                modifier = Modifier
                    .size(10.dp)
                    .graphicsLayer {
                        val t = posProvider()
                        val clamped = ((t - startSec) / span).toFloat().coerceIn(0f, 1f)
                        val threshold = (i + 1) / 3f
                        val baseAlpha = if (clamped >= threshold) 0.95f else 0.35f + 0.55f * ((clamped - (i / 3f)) * 3f).coerceIn(0f, 1f)
                        val pulse = 0.88f + 0.16f * sin(t * 3.0 + i * 0.9).toFloat()
                        scaleX = pulse
                        scaleY = pulse
                        alpha = baseAlpha
                    }
                    .clip(CircleShape)
                    .background(Color.White)
            )
        }
    }
}
