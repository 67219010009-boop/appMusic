package com.monoflac.remote.data

import androidx.compose.runtime.Immutable
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

enum class RoutePreference(val label: String) {
    AUTO("Auto"),
    LAN("LAN"),
    TAILSCALE("Tailscale"),
    TUNNEL("Tunnel")
}

enum class ActiveRoute(val label: String) {
    OFFLINE("Offline"),
    LAN("LAN"),
    TAILSCALE("Tailscale"),
    TUNNEL("Tunnel")
}

enum class OutputMode(val label: String) {
    PC("PC"),
    PHONE("Phone")
}

enum class StreamQuality(val apiValue: String, val label: String) {
    AUTO("auto", "Auto"),
    LOSSLESS("lossless", "Lossless"),
    HIGH("high", "High 192k"),
    MOBILE("mobile", "Mobile 128k");

    fun resolveForRoute(route: ActiveRoute): String = when (this) {
        AUTO -> when (route) {
            ActiveRoute.LAN -> "lossless"
            ActiveRoute.TAILSCALE -> "high"
            ActiveRoute.TUNNEL -> "mobile"
            ActiveRoute.OFFLINE -> "lossless"
        }
        LOSSLESS -> "lossless"
        HIGH -> "high"
        MOBILE -> "mobile"
    }
}

@Immutable
data class ConnectionConfig(
    val lanUrl: String = "",
    val tailscaleUrl: String = "",
    val tunnelUrl: String = "",
    val token: String = "",
    val routePreference: RoutePreference = RoutePreference.AUTO,
    val streamQuality: StreamQuality = StreamQuality.AUTO
) {
    val hasAnyUrl: Boolean
        get() = lanUrl.isNotBlank() || tailscaleUrl.isNotBlank() || tunnelUrl.isNotBlank()
}

@Immutable
data class TrackSummary(
    val index: Int = -1,
    val title: String = "",
    val artist: String = "",
    val album: String = "",
    val year: String = "",
    val codec: String = "",
    val sampleRate: Int = 0,
    val bitDepth: Int = 0,
    val channels: Int = 2,
    val duration: Double = 0.0,
    val spec: String = "",
    val isAtmos: Boolean = false
) {
    val cacheTag: String
        get() = "${title}_${artist}_${duration.toInt()}".hashCode().toUInt().toString(16)

    val displaySpec: String
        get() {
            val base = spec.trim()
            if (!isAtmos) return base
            if (base.contains("ATMOS", ignoreCase = true)) return base
            return if (base.isEmpty()) "DOLBY ATMOS" else "$base • ATMOS"
        }
}

@Immutable
data class PlayerState(
    val state: String = "stopped",
    val playlist: String = "Default",
    val trackIndex: Int = -1,
    val position: Double = 0.0,
    val duration: Double = 0.0,
    val volume: Double = 1.0,
    val playMode: Int = 1,
    val shuffle: Boolean = false,
    val eqEnabled: Boolean = false,
    val eqPreset: String = "Flat",
    val spatialEnabled: Boolean = false,
    val pcMuted: Boolean = false,
    val outputLabel: String = "Auto",
    val playlistRevision: Long = 0L,
    val track: TrackSummary = TrackSummary()
) {
    val isPlaying: Boolean get() = state == "playing"
    val isPaused: Boolean get() = state == "paused"

    fun sameDiscreteStateAs(other: PlayerState): Boolean =
        state == other.state &&
            playlist == other.playlist &&
            trackIndex == other.trackIndex &&
            duration == other.duration &&
            volume == other.volume &&
            playMode == other.playMode &&
            shuffle == other.shuffle &&
            eqEnabled == other.eqEnabled &&
            eqPreset == other.eqPreset &&
            spatialEnabled == other.spatialEnabled &&
            pcMuted == other.pcMuted &&
            outputLabel == other.outputLabel &&
            playlistRevision == other.playlistRevision &&
            track.title == other.track.title &&
            track.artist == other.track.artist &&
            track.album == other.track.album &&
            track.spec == other.track.spec &&
            track.isAtmos == other.track.isAtmos
}

@Immutable
data class PlaybackClock(
    val anchorPosSec: Double = 0.0,
    val anchorRealtimeMs: Long = 0L,
    val durationSec: Double = 0.0,
    val isPlaying: Boolean = false
) {
    fun currentPosSec(nowRealtimeMs: Long): Double {
        val raw = if (isPlaying && anchorRealtimeMs > 0L) {
            anchorPosSec + max(0L, nowRealtimeMs - anchorRealtimeMs) / 1000.0
        } else {
            anchorPosSec
        }
        return if (durationSec > 0.0) raw.coerceIn(0.0, durationSec) else max(0.0, raw)
    }
}

@Immutable
data class PlaylistSummary(
    val name: String,
    val count: Int
)

@Immutable
data class LyricWord(
    val text: String,
    val startSec: Double,
    val endSec: Double
)

@Immutable
data class LyricLine(
    val timeSec: Double,
    val endSec: Double,
    val voice: String = "",
    val text: String = "",
    val romaji: String = "",
    val th: String = "",
    val en: String = "",
    val words: List<LyricWord> = emptyList(),
    val romajiWords: List<LyricWord> = emptyList()
)

@Immutable
data class LyricsPayload(
    val hasWordTiming: Boolean = false,
    val lines: List<LyricLine> = emptyList()
) {
    fun findActiveLineIndex(timeSec: Double): Int {
        if (lines.isEmpty() || lines.first().timeSec < 0.0) return -1
        var active = -1
        for (i in lines.indices) {
            if (lines[i].timeSec <= timeSec + 0.05) {
                active = i
            } else {
                break
            }
        }
        return active
    }

    companion object {
        fun computeWordProgress(word: LyricWord, timeSec: Double): Float {
            if (timeSec < word.startSec) return 0f
            val dur = max(0.01, word.endSec - word.startSec)
            if (timeSec >= word.endSec) return 1f
            return min(1f, max(0f, ((timeSec - word.startSec) / dur).toFloat()))
        }
    }
}

fun formatDuration(seconds: Double): String {
    if (seconds.isNaN() || seconds <= 0.0) return "00:00"
    val total = seconds.toLong()
    val mins = total / 60
    val secs = total % 60
    return "%02d:%02d".format(Locale.US, mins, secs)
}
