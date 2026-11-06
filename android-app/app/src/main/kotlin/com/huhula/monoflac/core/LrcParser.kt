package com.huhula.monoflac.core

object LrcParser {

    private val TIME_TAG_REGEX = Regex("\\[(\\d{1,2}):(\\d{2})(?:[.:](\\d{2,3}))?\\]")
    private val KARAOKE_TAG_REGEX = Regex("<\\d{2}:\\d{2}(?:\\.\\d{2,3})?>")
    private val VOCAL_TRACK_REGEX = Regex("^v\\d+:")

    fun parse(rawLrc: String): List<LyricLine> {
        val result = mutableListOf<LyricLine>()
        val lines = rawLrc.lines()

        for (rawLine in lines) {
            val line = rawLine.trim()
            if (line.isEmpty()) continue

            // Find all [mm:ss] or [mm:ss.xx] matches at start
            val matcher = TIME_TAG_REGEX.toPattern().matcher(line)
            val timestamps = mutableListOf<Long>()
            var lastMatchEnd = 0

            while (matcher.find()) {
                val min = matcher.group(1)?.toLongOrNull() ?: 0L
                val sec = matcher.group(2)?.toLongOrNull() ?: 0L
                val msStr = matcher.group(3)
                val ms = if (msStr != null) {
                    when (msStr.length) {
                        2 -> msStr.toLongOrNull()?.times(10) ?: 0L
                        3 -> msStr.toLongOrNull() ?: 0L
                        1 -> msStr.toLongOrNull()?.times(100) ?: 0L
                        else -> msStr.take(3).toLongOrNull() ?: 0L
                    }
                } else 0L

                val totalMs = (min * 60 + sec) * 1000 + ms
                timestamps.add(totalMs)
                lastMatchEnd = matcher.end()
            }

            if (timestamps.isEmpty()) continue

            var text = line.substring(lastMatchEnd).trim()
            // Clean vocal track identifier like v1: or v2:
            text = text.replace(VOCAL_TRACK_REGEX, "").trim()
            // Clean inline karaoke word sync tags like <00:54.318>
            text = text.replace(KARAOKE_TAG_REGEX, "").trim()

            if (text.isNotEmpty()) {
                for (ts in timestamps) {
                    result.add(LyricLine(ts, text))
                }
            }
        }

        result.sortBy { it.timestampMs }
        return result
    }

    fun findActiveIndex(lines: List<LyricLine>, currentPosMs: Long): Int {
        if (lines.isEmpty()) return -1
        if (currentPosMs < lines[0].timestampMs) return -1

        var low = 0
        var high = lines.size - 1
        var ans = -1

        while (low <= high) {
            val mid = (low + high) ushr 1
            if (lines[mid].timestampMs <= currentPosMs) {
                ans = mid
                low = mid + 1
            } else {
                high = mid - 1
            }
        }

        return ans
    }
}
