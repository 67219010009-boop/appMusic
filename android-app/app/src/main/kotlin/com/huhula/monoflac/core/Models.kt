package com.huhula.monoflac.core

data class TrackItem(
    val uri: String,
    val title: String,
    val artist: String = "Unknown Artist",
    val album: String = "Unknown Album",
    val durationMs: Long = 0L,
    val sampleRate: Int = 44100,
    val bitDepth: Int = 16,
    val bitrate: Int = 0,
    val fileSize: Long = 0L,
    val lrcContent: String? = null,
    val artworkPath: String? = null
) {
    val formattedDuration: String
        get() {
            val totalSeconds = (durationMs / 1000).coerceAtLeast(0)
            val minutes = totalSeconds / 60
            val seconds = totalSeconds % 60
            return String.format("%02d:%02d", minutes, seconds)
        }

    val formatBadge: String
        get() {
            val srKhz = sampleRate / 1000.0
            val isHiRes = sampleRate > 44100 || bitDepth > 16
            val prefix = if (isHiRes) "[HI-RES] " else ""
            val srStr = if (srKhz % 1.0 == 0.0) String.format("%.0f", srKhz) else String.format("%.1f", srKhz)
            return "$prefix$bitDepth-bit / $srStr kHz FLAC"
        }

    val bitrateKbps: String
        get() {
            if (bitrate > 0) {
                return "${bitrate / 1000} kbit/s"
            }
            if (fileSize > 0 && durationMs > 0) {
                val bps = (fileSize * 8 * 1000) / durationMs
                return "${bps / 1000} kbit/s"
            }
            return ""
        }

    val fileSizeMb: String
        get() {
            if (fileSize <= 0) return ""
            val mb = fileSize.toDouble() / (1024 * 1024)
            return String.format("%.1f MB", mb)
        }
}

data class LyricLine(
    val timestampMs: Long,
    val text: String
)

enum class PrevAction {
    RESTART,
    PREVIOUS
}
