package com.huhula.monoflac.core

object PlaylistSerializer {

    fun toJson(tracks: List<TrackItem>): String {
        val sb = StringBuilder()
        sb.append("[\n")
        tracks.forEachIndexed { i, t ->
            sb.append("  {")
            sb.append("\"uri\":").append(escape(t.uri)).append(",")
            sb.append("\"title\":").append(escape(t.title)).append(",")
            sb.append("\"artist\":").append(escape(t.artist)).append(",")
            sb.append("\"album\":").append(escape(t.album)).append(",")
            sb.append("\"durationMs\":").append(t.durationMs).append(",")
            sb.append("\"sampleRate\":").append(t.sampleRate).append(",")
            sb.append("\"bitDepth\":").append(t.bitDepth).append(",")
            sb.append("\"bitrate\":").append(t.bitrate).append(",")
            sb.append("\"fileSize\":").append(t.fileSize).append(",")
            sb.append("\"lrcContent\":").append(if (t.lrcContent != null) escape(t.lrcContent) else "null").append(",")
            sb.append("\"artworkPath\":").append(if (t.artworkPath != null) escape(t.artworkPath) else "null")
            sb.append("}")
            if (i < tracks.size - 1) sb.append(",")
            sb.append("\n")
        }
        sb.append("]")
        return sb.toString()
    }

    private fun escape(s: String): String {
        val sb = StringBuilder("\"")
        for (c in s) {
            when (c) {
                '\"' -> sb.append("\\\"")
                '\\' -> sb.append("\\\\")
                '\b' -> sb.append("\\b")
                '\u000C' -> sb.append("\\f")
                '\n' -> sb.append("\\n")
                '\r' -> sb.append("\\r")
                '\t' -> sb.append("\\t")
                else -> {
                    if (c.code in 0..31) {
                        sb.append(String.format("\\u%04x", c.code))
                    } else {
                        sb.append(c)
                    }
                }
            }
        }
        sb.append("\"")
        return sb.toString()
    }

    fun fromJson(json: String): List<TrackItem> {
        val list = mutableListOf<TrackItem>()
        if (json.isBlank()) return list

        var inString = false
        var isEscaped = false
        var braceLevel = 0
        var objStart = -1

        for (i in json.indices) {
            val c = json[i]
            if (isEscaped) {
                isEscaped = false
                continue
            }
            if (c == '\\' && inString) {
                isEscaped = true
                continue
            }
            if (c == '\"') {
                inString = !inString
                continue
            }
            if (!inString) {
                if (c == '{') {
                    if (braceLevel == 0) objStart = i
                    braceLevel++
                } else if (c == '}') {
                    braceLevel--
                    if (braceLevel == 0 && objStart != -1) {
                        val objStr = json.substring(objStart, i + 1)
                        parseObject(objStr)?.let { list.add(it) }
                        objStart = -1
                    }
                }
            }
        }

        return list
    }

    private fun parseObject(objStr: String): TrackItem? {
        val fields = mutableMapOf<String, String>()
        var inString = false
        var isEscaped = false
        var currentKey: String? = null
        val keyBuilder = StringBuilder()
        val valBuilder = StringBuilder()
        var colonMet = false

        var i = 0
        while (i < objStr.length) {
            val c = objStr[i]
            if (isEscaped) {
                if (colonMet) {
                    valBuilder.append(c)
                } else {
                    keyBuilder.append(c)
                }
                isEscaped = false
                i++
                continue
            }
            if (c == '\\' && inString) {
                if (colonMet) valBuilder.append(c) else keyBuilder.append(c)
                isEscaped = true
                i++
                continue
            }
            if (c == '\"') {
                inString = !inString
                if (!inString && !colonMet) {
                    currentKey = keyBuilder.toString().trim()
                    keyBuilder.clear()
                }
                i++
                continue
            }
            if (inString) {
                if (colonMet) valBuilder.append(c) else keyBuilder.append(c)
                i++
                continue
            }

            // Outside string
            if (c == ':') {
                colonMet = true
                valBuilder.clear()
            } else if (c == ',' || c == '}') {
                if (currentKey != null) {
                    val raw = valBuilder.toString().trim()
                    fields[currentKey] = raw
                    currentKey = null
                    colonMet = false
                    valBuilder.clear()
                }
            } else if (!c.isWhitespace()) {
                if (colonMet) {
                    valBuilder.append(c)
                }
            }
            i++
        }

        val uri = fields["uri"]?.let { unescape(it) } ?: return null
        val title = fields["title"]?.let { unescape(it) } ?: "Unknown Title"
        val artist = fields["artist"]?.let { unescape(it) } ?: "Unknown Artist"
        val album = fields["album"]?.let { unescape(it) } ?: "Unknown Album"
        val durationMs = fields["durationMs"]?.toLongOrNull() ?: 0L
        val sampleRate = fields["sampleRate"]?.toIntOrNull() ?: 44100
        val bitDepth = fields["bitDepth"]?.toIntOrNull() ?: 16
        val bitrate = fields["bitrate"]?.toIntOrNull() ?: 0
        val fileSize = fields["fileSize"]?.toLongOrNull() ?: 0L
        val lrc = fields["lrcContent"]?.let {
            if (it == "null" || it.isEmpty()) null else unescape(it)
        }
        val artwork = fields["artworkPath"]?.let {
            if (it == "null" || it.isEmpty()) null else unescape(it)
        }

        return TrackItem(
            uri = uri,
            title = title,
            artist = artist,
            album = album,
            durationMs = durationMs,
            sampleRate = sampleRate,
            bitDepth = bitDepth,
            bitrate = bitrate,
            fileSize = fileSize,
            lrcContent = lrc,
            artworkPath = artwork
        )
    }

    private fun unescape(s: String): String {
        var str = s.trim()
        if (str.startsWith("\"") && str.endsWith("\"") && str.length >= 2) {
            str = str.substring(1, str.length - 1)
        }
        val sb = StringBuilder()
        var i = 0
        while (i < str.length) {
            val c = str[i]
            if (c == '\\' && i + 1 < str.length) {
                when (val next = str[i + 1]) {
                    '\"' -> { sb.append('\"'); i += 2 }
                    '\\' -> { sb.append('\\'); i += 2 }
                    'n' -> { sb.append('\n'); i += 2 }
                    'r' -> { sb.append('\r'); i += 2 }
                    't' -> { sb.append('\t'); i += 2 }
                    'b' -> { sb.append('\b'); i += 2 }
                    'f' -> { sb.append('\u000C'); i += 2 }
                    'u' -> {
                        if (i + 5 < str.length) {
                            val hex = str.substring(i + 2, i + 6)
                            sb.append(hex.toInt(16).toChar())
                            i += 6
                        } else {
                            sb.append(c)
                            i++
                        }
                    }
                    else -> { sb.append(next); i += 2 }
                }
            } else {
                sb.append(c)
            }
            i++
        }
        return sb.toString()
    }
}
