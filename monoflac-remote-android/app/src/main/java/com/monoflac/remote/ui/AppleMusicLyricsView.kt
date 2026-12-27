package com.monoflac.remote.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import android.graphics.Typeface
import android.os.SystemClock
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import androidx.compose.animation.Crossfade
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.*
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.input.pointer.util.VelocityTracker
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.monoflac.remote.data.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

private const val INTERLUDE_MIN_GAP_SEC = 3.5

/**
 * Exponential spring step matching MonoFLAC Desktop's AppleLyricsCanvas.
 * Snaps cleanly once remaining distance is sub-pixel (< 0.35 px).
 */
internal fun springStep(current: Float, target: Float, rate: Double, dtSec: Double): Float {
    val diff = target - current
    if (abs(diff) <= 0.35f) return target
    val alpha = (1.0 - exp(-rate * dtSec)).toFloat()
    return current + diff * alpha
}

/**
 * Syllable progress matching Desktop drawFeatheredSpan() with minimum duration floor of 0.06s.
 */
internal fun syllableProgress(displayTime: Double, startSec: Double, endSec: Double): Float {
    val dur = max(0.06, endSec - startSec)
    return ((displayTime - startSec) / dur).toFloat().coerceIn(0f, 1f)
}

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

        // Studio dark contrast floor: 0.42 cover + 0.58 #0B0D10 + gentle vertical edge dim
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

private data class VisualSpan(
    val row: Int,
    val x: Float,
    val width: Float,
    val text: String,
    val startSec: Double,
    val endSec: Double
)

private data class VisualRow(
    var yOffset: Float,
    var width: Float,
    val height: Float,
    var text: String
)

private data class LaidOutBlock(
    val lineIndex: Int,
    val rightAligned: Boolean,
    val hasWordTiming: Boolean,
    val hasRomajiWordTiming: Boolean,
    val startSec: Double,
    val endSec: Double,
    val yTop: Float,
    val height: Float,
    val primaryRows: List<VisualRow>,
    val primarySpans: List<VisualSpan>,
    val romajiRows: List<VisualRow>,
    val romajiSpans: List<VisualSpan>,
    val thRows: List<VisualRow>,
    val enRows: List<VisualRow>,
    val primaryTop: Float,
    val romajiTop: Float,
    val thTop: Float,
    val enTop: Float
)

private data class InterludeSlot(
    val startSec: Double,
    val endSec: Double,
    val yCenter: Float,
    val rightAligned: Boolean
)

private data class LyricsLayout(
    val blocks: List<LaidOutBlock>,
    val interludes: List<InterludeSlot>,
    val contentHeight: Float,
    val synced: Boolean
) {
    fun findCurrentLineIndex(t: Double): Int {
        if (!synced || blocks.isEmpty()) return -1
        var active = -1
        for (i in blocks.indices) {
            if (blocks[i].startSec <= t + 0.04) {
                active = i
            } else {
                break
            }
        }
        return active
    }

    fun findActiveInterlude(t: Double): InterludeSlot? {
        if (!synced) return null
        for (slot in interludes) {
            if (t >= slot.startSec && t < slot.endSec) return slot
        }
        return null
    }

    fun hitTestLine(y: Float): Int {
        if (!synced || blocks.isEmpty()) return -1
        for (blk in blocks) {
            if (y >= blk.yTop - 16f && y <= blk.yTop + blk.height + 16f) {
                return blk.lineIndex
            }
        }
        return -1
    }
}

private class LyricsPaints(density: Float, scaledDensity: Float) {
    val primary = TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
        textSize = 22f * scaledDensity
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
    }
    val romaji = TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
        textSize = 13f * scaledDensity
        typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
    }
    val th = TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
        textSize = 14f * scaledDensity
        typeface = Typeface.DEFAULT
    }
    val en = TextPaint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
        textSize = 12.5f * scaledDensity
        typeface = Typeface.DEFAULT
    }
    val dot = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }
    val primaryAscent: Float = -primary.fontMetrics.ascent
    val romajiAscent: Float = -romaji.fontMetrics.ascent
    val thAscent: Float = -th.fontMetrics.ascent
    val enAscent: Float = -en.fontMetrics.ascent
    val densityPx: Float = density
}

private fun layoutPlainRows(
    text: String,
    paint: TextPaint,
    maxWidth: Float
): Pair<List<VisualRow>, Float> {
    if (text.isEmpty()) return emptyList<VisualRow>() to 0f
    val safeW = max(40, maxWidth.toInt())
    val sl = StaticLayout.Builder.obtain(text, 0, text.length, paint, safeW)
        .setAlignment(Layout.Alignment.ALIGN_NORMAL)
        .setIncludePad(false)
        .build()

    val fm = paint.fontMetrics
    val lineH = fm.descent - fm.ascent
    val rows = ArrayList<VisualRow>(sl.lineCount)
    var y = 0f
    for (i in 0 until sl.lineCount) {
        var seg = text.substring(sl.getLineStart(i), sl.getLineEnd(i))
        while (seg.isNotEmpty() && (seg.last() == ' ' || seg.last() == '\n' || seg.last() == '\r')) {
            seg = seg.dropLast(1)
        }
        val w = paint.measureText(seg)
        rows.add(VisualRow(yOffset = y, width = w, height = lineH, text = seg))
        y += lineH * 1.14f
    }
    val totalH = if (rows.isNotEmpty()) rows.last().yOffset + lineH else 0f
    return rows to totalH
}

private fun layoutWordSpans(
    words: List<LyricWord>,
    paint: TextPaint,
    maxWidth: Float
): Triple<List<VisualRow>, List<VisualSpan>, Float> {
    if (words.isEmpty()) return Triple(emptyList(), emptyList(), 0f)
    val fm = paint.fontMetrics
    val lineH = fm.descent - fm.ascent
    val rowStep = lineH * 1.18f
    val safeW = max(40f, maxWidth)

    val rows = mutableListOf(VisualRow(0f, 0f, lineH, ""))
    val spans = mutableListOf<VisualSpan>()
    var curRow = 0
    var curX = 0f

    fun startNewRow() {
        if (rows.isNotEmpty()) rows.last().width = curX
        curRow++
        curX = 0f
        rows.add(VisualRow(curRow * rowStep, 0f, lineH, ""))
    }

    for (w in words) {
        val wtext = w.text
        if (wtext.isEmpty()) continue
        val spanW = paint.measureText(wtext)
        val dur = max(0.01, w.endSec - w.startSec)

        if (curX > 0f && curX + spanW <= safeW) {
            spans.add(VisualSpan(curRow, curX, spanW, wtext, w.startSec, w.endSec))
            rows.last().text += wtext
            curX += spanW
            rows.last().width = curX
            continue
        }

        if (spanW <= safeW) {
            if (curX > 0f) startNewRow()
            var trimmed = wtext
            if (curX == 0f) {
                trimmed = trimmed.trimStart(' ')
            }
            val tw = paint.measureText(trimmed)
            spans.add(VisualSpan(curRow, curX, tw, trimmed, w.startSec, w.endSec))
            rows.last().text += trimmed
            curX += tw
            rows.last().width = curX
            continue
        }

        // Split oversized CJK / syllable span character-by-character keeping surrogate pairs intact
        val totalChars = wtext.length
        var chunkStart = 0
        while (chunkStart < totalChars) {
            if (curX == 0f && wtext[chunkStart] == ' ') {
                chunkStart++
                continue
            }
            var chunkEnd = chunkStart
            var chunkW = 0f
            while (chunkEnd < totalChars) {
                val ch = wtext[chunkEnd]
                val step = if (ch.isHighSurrogate() && chunkEnd + 1 < totalChars && wtext[chunkEnd + 1].isLowSurrogate()) 2 else 1
                val cw = paint.measureText(wtext, chunkStart, chunkEnd + step)
                if (curX + cw > safeW && (chunkEnd > chunkStart || curX > 0f)) break
                chunkW = cw
                chunkEnd += step
            }
            if (chunkEnd == chunkStart) {
                startNewRow()
                continue
            }
            val seg = wtext.substring(chunkStart, chunkEnd)
            val t0 = w.startSec + dur * (chunkStart.toDouble() / totalChars)
            val t1 = w.startSec + dur * (chunkEnd.toDouble() / totalChars)
            spans.add(VisualSpan(curRow, curX, chunkW, seg, t0, t1))
            rows.last().text += seg
            curX += chunkW
            rows.last().width = curX
            chunkStart = chunkEnd
            if (chunkStart < totalChars) startNewRow()
        }
    }

    while (rows.isNotEmpty() && rows.last().text.isEmpty()) {
        rows.removeAt(rows.lastIndex)
    }
    val totalH = if (rows.isNotEmpty()) rows.last().yOffset + lineH else 0f
    return Triple(rows, spans, totalH)
}

private fun buildLyricsLayout(
    lyrics: LyricsPayload,
    viewportWidthPx: Int,
    viewportHeightPx: Int,
    density: Float,
    showRomaji: Boolean,
    showThai: Boolean,
    showEnglish: Boolean,
    paints: LyricsPaints
): LyricsLayout {
    val lines = lyrics.lines
    val synced = lines.isNotEmpty() && lines.any { it.timeSec >= 0.0 }
    if (lines.isEmpty() || viewportWidthPx <= 0 || viewportHeightPx <= 0) {
        return LyricsLayout(emptyList(), emptyList(), viewportHeightPx.toFloat(), synced)
    }

    val hPad = 22f * density
    val maxW = max(80f, viewportWidthPx - hPad * 2f)
    val blockGap = 28f * density
    val interludeH = 34f * density
    val topPad = max(120f * density, viewportHeightPx * 0.30f)
    val botPad = max(140f * density, viewportHeightPx * 0.42f)

    val blocks = ArrayList<LaidOutBlock>(lines.size)
    val interludes = mutableListOf<InterludeSlot>()
    var y = topPad

    if (synced && lines.first().timeSec >= INTERLUDE_MIN_GAP_SEC) {
        interludes.add(InterludeSlot(0.0, lines.first().timeSec, y + interludeH * 0.42f, false))
        y += interludeH + 12f * density
    }

    for (i in lines.indices) {
        val l = lines[i]
        val rightAligned = l.voice.equals("v2", ignoreCase = true) || l.voice.equals("f", ignoreCase = true)
        val hasWords = l.words.isNotEmpty()
        val hasRoWords = l.romajiWords.isNotEmpty()
        val yTop = y
        var localY = 0f

        val primaryTop = y + localY
        val pRows: List<VisualRow>
        val pSpans: List<VisualSpan>
        val pH: Float
        if (hasWords) {
            val res = layoutWordSpans(l.words, paints.primary, maxW)
            pRows = res.first
            pSpans = res.second
            pH = res.third
        } else {
            val txt = l.text.ifEmpty { "—" }
            val res = layoutPlainRows(txt, paints.primary, maxW)
            pRows = res.first
            pSpans = emptyList()
            pH = res.second
        }
        localY += pH

        var romajiTop = 0f
        var rRows: List<VisualRow> = emptyList()
        var rSpans: List<VisualSpan> = emptyList()
        if (showRomaji && l.romaji.isNotBlank()) {
            localY += 4f * density
            romajiTop = y + localY
            val rH: Float
            if (hasRoWords) {
                val res = layoutWordSpans(l.romajiWords, paints.romaji, maxW)
                rRows = res.first
                rSpans = res.second
                rH = res.third
            } else {
                val res = layoutPlainRows(l.romaji, paints.romaji, maxW)
                rRows = res.first
                rH = res.second
            }
            localY += rH
        }

        var thTop = 0f
        var tRows: List<VisualRow> = emptyList()
        if (showThai && l.th.isNotBlank()) {
            localY += 5f * density
            thTop = y + localY
            val res = layoutPlainRows(l.th, paints.th, maxW)
            tRows = res.first
            localY += res.second
        }

        var enTop = 0f
        var eRows: List<VisualRow> = emptyList()
        if (showEnglish && l.en.isNotBlank()) {
            localY += (if (showThai && l.th.isNotBlank()) 3f else 5f) * density
            enTop = y + localY
            val res = layoutPlainRows(l.en, paints.en, maxW)
            eRows = res.first
            localY += res.second
        }

        val height = max(24f * density, localY)
        blocks.add(
            LaidOutBlock(
                lineIndex = i,
                rightAligned = rightAligned,
                hasWordTiming = hasWords,
                hasRomajiWordTiming = hasRoWords,
                startSec = l.timeSec,
                endSec = l.endSec,
                yTop = yTop,
                height = height,
                primaryRows = pRows,
                primarySpans = pSpans,
                romajiRows = rRows,
                romajiSpans = rSpans,
                thRows = tRows,
                enRows = eRows,
                primaryTop = primaryTop,
                romajiTop = romajiTop,
                thTop = thTop,
                enTop = enTop
            )
        )
        y += height

        if (synced && i + 1 < lines.size) {
            val gapStart = l.endSec
            val gapEnd = lines[i + 1].timeSec
            if (gapStart > l.timeSec && gapEnd - gapStart >= INTERLUDE_MIN_GAP_SEC) {
                y += 12f * density
                interludes.add(InterludeSlot(gapStart, gapEnd, y + interludeH * 0.42f, false))
                y += interludeH + 12f * density
            } else {
                y += blockGap
            }
        } else {
            y += blockGap
        }
    }

    return LyricsLayout(
        blocks = blocks,
        interludes = interludes,
        contentHeight = y + botPad,
        synced = synced
    )
}

private fun withAlpha(argb: Int, mul: Float): Int {
    val baseA = (argb ushr 24) and 0xFF
    val newA = (baseA * mul).roundToInt().coerceIn(0, 255)
    return (newA shl 24) or (argb and 0x00FFFFFF)
}

private fun drawFeatheredSpan(
    canvas: android.graphics.Canvas,
    paint: TextPaint,
    span: VisualSpan,
    baseX: Float,
    baselineY: Float,
    displayTime: Double,
    unsungArgb: Int,
    sungArgb: Int,
    glowArgb: Int,
    blockOpacity: Float,
    enableFloat: Boolean,
    density: Float
) {
    val p = syllableProgress(displayTime, span.startSec, span.endSec)
    val dy = if (enableFloat) {
        when {
            p > 0f && p < 1f -> (-2.2f * density * sin(p * PI)).toFloat()
            p >= 1f -> -0.8f * density
            else -> 0f
        }
    } else 0f

    val drawX = baseX + span.x
    val drawY = baselineY + dy

    if (p <= 0f) {
        paint.shader = null
        paint.color = withAlpha(unsungArgb, blockOpacity)
        canvas.drawText(span.text, drawX, drawY, paint)
        return
    }

    if (p >= 1f) {
        paint.shader = null
        val glowA = (glowArgb ushr 24) and 0xFF
        if (glowA > 0 && blockOpacity > 0.35f) {
            paint.color = withAlpha(glowArgb, blockOpacity)
            canvas.drawText(span.text, drawX, drawY + 0.6f * density, paint)
            canvas.drawText(span.text, drawX, drawY - 0.5f * density, paint)
        }
        paint.color = withAlpha(sungArgb, blockOpacity)
        canvas.drawText(span.text, drawX, drawY, paint)
        return
    }

    // Smooth left-to-right feathered horizontal sweep (0 < p < 1)
    val fillX = drawX + span.width * p
    val glowA = (glowArgb ushr 24) and 0xFF
    if (glowA > 0 && blockOpacity > 0.35f) {
        val gCol = withAlpha(glowArgb, blockOpacity)
        val gTrans = gCol and 0x00FFFFFF
        paint.shader = LinearGradient(
            fillX - 10f * density, 0f,
            fillX + 4f * density, 0f,
            gCol, gTrans, Shader.TileMode.CLAMP
        )
        canvas.drawText(span.text, drawX, drawY + 0.6f * density, paint)
    }

    paint.shader = LinearGradient(
        fillX - 10f * density, 0f,
        fillX + 4f * density, 0f,
        withAlpha(sungArgb, blockOpacity),
        withAlpha(unsungArgb, blockOpacity),
        Shader.TileMode.CLAMP
    )
    canvas.drawText(span.text, drawX, drawY, paint)
    paint.shader = null
}

private class LyricsCanvasController {
    var scrollY: Float = 0f
    var targetScrollY: Float = 0f
    var flingVelocity: Float = 0f
    var isDragging: Boolean = false
    var manualScrollUntilMs: Long = 0L
    var activeIndex: Int = -1
    var displayTime: Double = 0.0
    var viewportHeightPx: Int = 0
    var lastLyricsRef: LyricsPayload? = null
    var opacitiesInitialized: Boolean = false
    var blockOpacities: FloatArray = FloatArray(0)

    fun maxScroll(layout: LyricsLayout): Float =
        max(0f, layout.contentHeight - viewportHeightPx)

    fun ensureOpacitiesSize(count: Int) {
        if (blockOpacities.size != count) {
            blockOpacities = FloatArray(count) { 0.40f }
            opacitiesInitialized = false
        }
    }

    fun targetOpacityFor(
        blk: LaidOutBlock,
        synced: Boolean,
        inInterludeDim: Boolean
    ): Float {
        if (!synced) return 0.92f
        if (activeIndex >= 0) {
            if (blk.lineIndex == activeIndex) {
                return if (inInterludeDim) 0.42f else 1.0f
            }
            return when (abs(blk.lineIndex - activeIndex)) {
                1 -> 0.50f
                2 -> 0.34f
                else -> 0.22f
            }
        }
        return when (blk.lineIndex) {
            0 -> 0.68f
            1 -> 0.48f
            else -> 0.30f
        }
    }

    fun updateTargetScroll(layout: LyricsLayout, snapImmediately: Boolean) {
        if (!layout.synced || layout.blocks.isEmpty() || viewportHeightPx <= 0) return
        val now = SystemClock.elapsedRealtime()
        if (now < manualScrollUntilMs && !snapImmediately) return

        val interlude = layout.findActiveInterlude(displayTime)
        val focusY = when {
            interlude != null && (activeIndex < 0 || displayTime > layout.blocks[activeIndex].endSec + 0.6) ->
                interlude.yCenter
            activeIndex in layout.blocks.indices -> {
                val blk = layout.blocks[activeIndex]
                blk.yTop + blk.height * 0.45f
            }
            else -> layout.blocks.first().yTop
        }

        val maxS = maxScroll(layout)
        targetScrollY = (focusY - viewportHeightPx * 0.38f).coerceIn(0f, maxS)
        if (snapImmediately) {
            scrollY = targetScrollY
            flingVelocity = 0f
        }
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
    var backdrop by remember { mutableStateOf<ImageBitmap?>(null) }
    LaunchedEffect(coverUrl) {
        backdrop = if (coverUrl != null) AmbientBackdropCache.load(okHttp, coverUrl) else null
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
            AppleLyricsCanvas(
                lyrics = lyrics,
                clock = clock,
                showRomaji = showRomaji,
                showThai = showThai,
                showEnglish = showEnglish,
                onSeek = onSeek,
                modifier = Modifier.fillMaxSize()
            )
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
private fun AppleLyricsCanvas(
    lyrics: LyricsPayload,
    clock: PlaybackClock,
    showRomaji: Boolean,
    showThai: Boolean,
    showEnglish: Boolean,
    onSeek: (Double) -> Unit,
    modifier: Modifier = Modifier
) {
    val densityObj = LocalDensity.current
    val density = densityObj.density
    val scaledDensity = density * densityObj.fontScale

    val paints = remember(density, scaledDensity) { LyricsPaints(density, scaledDensity) }
    val controller = remember { LyricsCanvasController() }
    val frameTick = remember { mutableLongStateOf(0L) }
    val wakeupSignal = remember { mutableIntStateOf(0) }
    val currentOnSeek by rememberUpdatedState(onSeek)

    var viewportW by remember { mutableIntStateOf(0) }
    var viewportH by remember { mutableIntStateOf(0) }

    val layout = remember(lyrics, viewportW, viewportH, density, scaledDensity, showRomaji, showThai, showEnglish) {
        buildLyricsLayout(lyrics, viewportW, viewportH, density, showRomaji, showThai, showEnglish, paints)
    }

    // Sync discrete clock/layout changes into the simulation controller without triggering per-frame recomposition
    LaunchedEffect(layout, clock) {
        val isNewTrack = controller.lastLyricsRef !== lyrics
        val needsFullInit = layout.blocks.isNotEmpty() &&
            (isNewTrack || !controller.opacitiesInitialized || controller.blockOpacities.size != layout.blocks.size)
        controller.viewportHeightPx = viewportH
        controller.ensureOpacitiesSize(layout.blocks.size)
        if (layout.blocks.isNotEmpty()) {
            controller.lastLyricsRef = lyrics
            controller.opacitiesInitialized = true
        }

        val nowMs = SystemClock.elapsedRealtime()
        val incomingTime = clock.currentPosSec(nowMs)
        val jump = abs(incomingTime - controller.displayTime)
        controller.displayTime = incomingTime
        val prevIdx = controller.activeIndex
        controller.activeIndex = layout.findCurrentLineIndex(incomingTime)

        val maxS = controller.maxScroll(layout)
        controller.scrollY = controller.scrollY.coerceIn(0f, maxS)
        controller.targetScrollY = controller.targetScrollY.coerceIn(0f, maxS)

        if (needsFullInit) {
            controller.manualScrollUntilMs = 0L
            controller.flingVelocity = 0f
            controller.updateTargetScroll(layout, snapImmediately = true)
            val interlude = layout.findActiveInterlude(incomingTime)
            for (blk in layout.blocks) {
                val dim = interlude != null && blk.lineIndex == controller.activeIndex && incomingTime > blk.endSec + 0.6
                controller.blockOpacities[blk.lineIndex] = controller.targetOpacityFor(blk, layout.synced, dim)
            }
        } else if (jump > 0.35 || prevIdx != controller.activeIndex) {
            if (jump > 0.35) {
                controller.manualScrollUntilMs = 0L
                controller.flingVelocity = 0f
            }
            controller.updateTargetScroll(layout, snapImmediately = jump > 1.2)
        } else {
            controller.updateTargetScroll(layout, snapImmediately = false)
        }

        frameTick.longValue++
        wakeupSignal.intValue++
    }

    // Native 60-120 FPS frame loop isolated strictly to Canvas DrawScope (0 Compose recompositions per frame)
    LaunchedEffect(layout, clock.isPlaying, wakeupSignal.intValue) {
        var lastFrameNs = 0L
        while (true) {
            var keepRunning = false
            withFrameNanos { frameNs ->
                val dt = if (lastFrameNs == 0L) {
                    0.016
                } else {
                    ((frameNs - lastFrameNs) / 1_000_000_000.0).coerceIn(0.001, 0.05)
                }
                lastFrameNs = frameNs

                val nowMs = SystemClock.elapsedRealtime()
                if (clock.isPlaying) {
                    controller.displayTime = clock.currentPosSec(nowMs)
                }

                val newIdx = layout.findCurrentLineIndex(controller.displayTime)
                val idxChanged = newIdx != controller.activeIndex
                if (idxChanged) {
                    controller.activeIndex = newIdx
                    controller.updateTargetScroll(layout, snapImmediately = false)
                } else if (clock.isPlaying && !controller.isDragging && nowMs >= controller.manualScrollUntilMs) {
                    controller.updateTargetScroll(layout, snapImmediately = false)
                }

                val maxS = controller.maxScroll(layout)
                var scrollMoving = false
                if (!controller.isDragging) {
                    if (abs(controller.flingVelocity) > 12f) {
                        val nextY = controller.scrollY + (controller.flingVelocity * dt).toFloat()
                        if (nextY <= 0f || nextY >= maxS) {
                            controller.scrollY = nextY.coerceIn(0f, maxS)
                            controller.flingVelocity = 0f
                        } else {
                            controller.scrollY = nextY
                            controller.flingVelocity *= exp(-5.0 * dt).toFloat()
                        }
                        controller.targetScrollY = controller.scrollY
                        scrollMoving = true
                    } else {
                        controller.flingVelocity = 0f
                        val nextY = springStep(
                            current = controller.scrollY,
                            target = controller.targetScrollY,
                            rate = if (nowMs < controller.manualScrollUntilMs) 18.0 else 8.5,
                            dtSec = dt
                        )
                        if (abs(nextY - controller.scrollY) > 0.05f) {
                            controller.scrollY = nextY
                            scrollMoving = true
                        }
                    }
                }

                // Smoothly interpolate per-block opacity transitions
                val interlude = layout.findActiveInterlude(controller.displayTime)
                var opacityMoving = false
                val opAlpha = (1.0 - exp(-10.0 * dt)).toFloat()
                if (controller.blockOpacities.size == layout.blocks.size) {
                    for (blk in layout.blocks) {
                        val dim = interlude != null &&
                            blk.lineIndex == controller.activeIndex &&
                            controller.displayTime > blk.endSec + 0.6
                        val targetOp = controller.targetOpacityFor(blk, layout.synced, dim)
                        val curOp = controller.blockOpacities[blk.lineIndex]
                        if (targetOp >= 0.99f && curOp < 0.99f) {
                            // Newly active line snaps immediately to full brightness (no gray delay on syllable 1)
                            controller.blockOpacities[blk.lineIndex] = 1.0f
                            opacityMoving = true
                        } else {
                            val diffOp = targetOp - curOp
                            if (abs(diffOp) > 0.005f) {
                                controller.blockOpacities[blk.lineIndex] = curOp + diffOp * opAlpha
                                opacityMoving = true
                            } else if (curOp != targetOp) {
                                controller.blockOpacities[blk.lineIndex] = targetOp
                            }
                        }
                    }
                }

                frameTick.longValue++

                val activeHasWords = controller.activeIndex in layout.blocks.indices &&
                    (layout.blocks[controller.activeIndex].hasWordTiming ||
                        (showRomaji && layout.blocks[controller.activeIndex].hasRomajiWordTiming))
                keepRunning = controller.isDragging ||
                    scrollMoving ||
                    opacityMoving ||
                    idxChanged ||
                    (clock.isPlaying && (activeHasWords || interlude != null)) ||
                    (clock.isPlaying && layout.synced)
            }
            if (!keepRunning) break
        }
    }

    val hPad = 22f * density
    Canvas(
        modifier = modifier
            .onSizeChanged {
                viewportW = it.width
                viewportH = it.height
                controller.viewportHeightPx = it.height
            }
            .pointerInput(layout) {
                val touchSlop = viewConfiguration.touchSlop
                awaitEachGesture {
                    val down = awaitFirstDown(requireUnconsumed = false)
                    val tracker = VelocityTracker()
                    tracker.addPosition(down.uptimeMillis, down.position)
                    controller.flingVelocity = 0f
                    var totalDragY = 0f
                    var dragged = false

                    while (true) {
                        val event = awaitPointerEvent()
                        val change = event.changes.firstOrNull { it.id == down.id } ?: break
                        if (!change.pressed) {
                            if (dragged) {
                                controller.isDragging = false
                                val vy = -tracker.calculateVelocity().y
                                controller.flingVelocity = vy.coerceIn(-4800f, 4800f)
                                controller.manualScrollUntilMs = SystemClock.elapsedRealtime() + 3500L
                                wakeupSignal.intValue++
                            } else if (layout.synced) {
                                val hit = layout.hitTestLine(down.position.y + controller.scrollY)
                                if (hit in lyrics.lines.indices && lyrics.lines[hit].timeSec >= 0.0) {
                                    controller.manualScrollUntilMs = 0L
                                    controller.flingVelocity = 0f
                                    currentOnSeek(lyrics.lines[hit].timeSec)
                                }
                            }
                            break
                        }

                        val deltaY = change.positionChange().y
                        totalDragY += abs(deltaY)
                        if (!dragged && totalDragY > touchSlop) {
                            dragged = true
                            controller.isDragging = true
                        }
                        if (dragged) {
                            change.consume()
                            tracker.addPosition(change.uptimeMillis, change.position)
                            val maxS = controller.maxScroll(layout)
                            controller.scrollY = (controller.scrollY - deltaY).coerceIn(0f, maxS)
                            controller.targetScrollY = controller.scrollY
                            controller.manualScrollUntilMs = SystemClock.elapsedRealtime() + 3500L
                            frameTick.longValue++
                        }
                    }
                }
            }
    ) {
        // Reading frameTick inside DrawScope guarantees 120 FPS redraws with 0 Compose recompositions
        @Suppress("UNUSED_VARIABLE")
        val tick = frameTick.longValue

        val native = drawContext.canvas.nativeCanvas
        val viewW = size.width
        val viewH = size.height
        if (layout.blocks.isEmpty() || viewW <= 0f || viewH <= 0f) return@Canvas

        val scrollY = controller.scrollY
        val displayTime = controller.displayTime
        val activeIdx = controller.activeIndex
        val contentLeft = hPad
        val contentRight = max(contentLeft + 40f, viewW - hPad)
        val activeInterlude = layout.findActiveInterlude(displayTime)

        val visTop = scrollY - 80f * density
        val visBot = scrollY + viewH + 80f * density

        native.save()
        native.translate(0f, -scrollY)

        for (blk in layout.blocks) {
            if (blk.yTop + blk.height < visTop || blk.yTop > visBot) continue

            val isActive = layout.synced && blk.lineIndex == activeIdx
            val inInterludeDim = activeInterlude != null && isActive && displayTime > blk.endSec + 0.6
            val activeHighlight = isActive && !inInterludeDim
            val op = if (blk.lineIndex in controller.blockOpacities.indices) {
                controller.blockOpacities[blk.lineIndex]
            } else {
                controller.targetOpacityFor(blk, layout.synced, inInterludeDim)
            }

            native.save()
            if (activeHighlight && !blk.hasWordTiming) {
                val anchorX = if (blk.rightAligned) contentRight else contentLeft
                val firstRowH = blk.primaryRows.firstOrNull()?.height ?: (22f * density)
                val anchorY = blk.primaryTop + firstRowH * 0.5f
                native.translate(anchorX, anchorY)
                native.scale(1.03f, 1.03f)
                native.translate(-anchorX, -anchorY)
            }

            // 1. Primary lyric line (feathered syllable sweep + glow + float when word-timed)
            if (activeHighlight && blk.hasWordTiming && blk.primarySpans.isNotEmpty()) {
                val unsung = 0x75FFFFFF
                val sung = 0xFFFFFFFF.toInt()
                val glow = 0x2AFFFFFF
                for (sp in blk.primarySpans) {
                    val row = blk.primaryRows[sp.row]
                    val baseX = if (blk.rightAligned) contentRight - row.width else contentLeft
                    val baselineY = blk.primaryTop + row.yOffset + paints.primaryAscent
                    drawFeatheredSpan(
                        native, paints.primary, sp, baseX, baselineY, displayTime,
                        unsung, sung, glow, op, enableFloat = true, density = density
                    )
                }
            } else if (activeHighlight) {
                paints.primary.shader = null
                val glowC = withAlpha(0x24FFFFFF, op)
                val mainC = withAlpha(0xFFFFFFFF.toInt(), op)
                for (row in blk.primaryRows) {
                    val x = if (blk.rightAligned) contentRight - row.width else contentLeft
                    val baselineY = blk.primaryTop + row.yOffset + paints.primaryAscent
                    paints.primary.color = glowC
                    native.drawText(row.text, x, baselineY + 0.7f * density, paints.primary)
                    native.drawText(row.text, x, baselineY - 0.5f * density, paints.primary)
                    paints.primary.color = mainC
                    native.drawText(row.text, x, baselineY, paints.primary)
                }
            } else {
                paints.primary.shader = null
                paints.primary.color = withAlpha(0xE6FFFFFF.toInt(), op)
                for (row in blk.primaryRows) {
                    val x = if (blk.rightAligned) contentRight - row.width else contentLeft
                    native.drawText(row.text, x, blk.primaryTop + row.yOffset + paints.primaryAscent, paints.primary)
                }
            }

            // 2. Romaji subtitle
            if (showRomaji && blk.romajiRows.isNotEmpty()) {
                if (activeHighlight && blk.hasRomajiWordTiming && blk.romajiSpans.isNotEmpty()) {
                    val unsung = 0x5CBAE6FD
                    val sung = 0xE0BAE6FD.toInt()
                    val glow = 0x1A7DD3FC
                    for (sp in blk.romajiSpans) {
                        val row = blk.romajiRows[sp.row]
                        val baseX = if (blk.rightAligned) contentRight - row.width else contentLeft
                        val baselineY = blk.romajiTop + row.yOffset + paints.romajiAscent
                        drawFeatheredSpan(
                            native, paints.romaji, sp, baseX, baselineY, displayTime,
                            unsung, sung, glow, op, enableFloat = false, density = density
                        )
                    }
                } else {
                    paints.romaji.shader = null
                    paints.romaji.color = if (activeHighlight) 0xD6BAE6FD.toInt() else withAlpha(0xC3BAE6FD.toInt(), op)
                    for (row in blk.romajiRows) {
                        val x = if (blk.rightAligned) contentRight - row.width else contentLeft
                        native.drawText(row.text, x, blk.romajiTop + row.yOffset + paints.romajiAscent, paints.romaji)
                    }
                }
            }

            // 3. Thai translation
            if (showThai && blk.thRows.isNotEmpty()) {
                paints.th.color = if (activeHighlight) 0xD8F1F5F9.toInt() else withAlpha(0xD7E2E8F0.toInt(), op)
                for (row in blk.thRows) {
                    val x = if (blk.rightAligned) contentRight - row.width else contentLeft
                    native.drawText(row.text, x, blk.thTop + row.yOffset + paints.thAscent, paints.th)
                }
            }

            // 4. English translation
            if (showEnglish && blk.enRows.isNotEmpty()) {
                paints.en.color = if (activeHighlight) 0xC0CBD5E1.toInt() else withAlpha(0xBECBD5E1.toInt(), op)
                for (row in blk.enRows) {
                    val x = if (blk.rightAligned) contentRight - row.width else contentLeft
                    native.drawText(row.text, x, blk.enTop + row.yOffset + paints.enAscent, paints.en)
                }
            }

            native.restore()
        }

        // 5. Breathing interlude dots (• • •)
        if (activeInterlude != null) {
            val dur = max(0.5, activeInterlude.endSec - activeInterlude.startSec)
            val elapsed = displayTime - activeInterlude.startSec
            val g = (elapsed / dur).coerceIn(0.0, 1.0)
            val remaining = activeInterlude.endSec - displayTime
            val masterAlpha = ((elapsed / 0.35).coerceIn(0.0, 1.0) * (remaining / 0.4).coerceIn(0.0, 1.0)).toFloat()
            if (masterAlpha > 0.01f) {
                val spacing = 16f * density
                val baseRadius = 4.6f * density
                val startX = if (activeInterlude.rightAligned) {
                    contentRight - 2f * spacing - baseRadius
                } else {
                    contentLeft + baseRadius
                }
                for (k in 0..2) {
                    val segFill = ((g - k / 3.0) * 3.0).coerceIn(0.0, 1.0)
                    val pulse = 0.08 * sin(displayTime * 3.6 - k * 0.7)
                    val lit = (0.28 + 0.72 * segFill + pulse).coerceIn(0.18, 1.0).toFloat()
                    val radius = baseRadius * (0.92 + 0.22 * segFill + 0.05 * sin(displayTime * 3.6 - k * 0.7)).toFloat()
                    val alphaInt = (240f * lit * masterAlpha).roundToInt().coerceIn(0, 255)
                    paints.dot.color = (alphaInt shl 24) or 0x00FFFFFF
                    native.drawCircle(startX + k * spacing, activeInterlude.yCenter, radius, paints.dot)
                }
            }
        }

        native.restore()
    }
}
