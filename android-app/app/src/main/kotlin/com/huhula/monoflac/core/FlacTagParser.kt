package com.huhula.monoflac.core

import java.io.InputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

object FlacTagParser {

    fun extractLyricsFromVorbisComment(bytes: ByteArray): String? {
        try {
            val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
            if (buffer.remaining() < 4) return null
            val vendorLen = buffer.int
            if (vendorLen < 0 || vendorLen > buffer.remaining()) return null
            buffer.position(buffer.position() + vendorLen)

            if (buffer.remaining() < 4) return null
            val userCommentListLen = buffer.int
            if (userCommentListLen < 0) return null

            for (i in 0 until userCommentListLen) {
                if (buffer.remaining() < 4) break
                val length = buffer.int
                if (length < 0 || length > buffer.remaining()) break

                val commentBytes = ByteArray(length)
                buffer.get(commentBytes)
                val comment = String(commentBytes, Charsets.UTF_8)

                val eq = comment.indexOf('=')
                if (eq > 0) {
                    val rawKey = comment.substring(0, eq).uppercase()
                    val key = rawKey.replace(" ", "").replace("_", "").replace("-", "")
                    if (key == "LYRICS" || key == "UNSYNCEDLYRICS" || key == "USLT" || key == "SYNCEDLYRICS" || key == "LYRIC" || key == "XLYRICS") {
                        val text = comment.substring(eq + 1).trim()
                        if (text.isNotEmpty()) return text
                    }
                }
            }
        } catch (_: Exception) {}
        return null
    }

    fun extractFromFlacStream(inputStream: InputStream): Pair<String?, ByteArray?> {
        var lyrics: String? = null
        var pictureBytes: ByteArray? = null

        try {
            // Check for optional ID3v2 header prepended before FLAC
            val magic = ByteArray(4)
            if (inputStream.read(magic) != 4) return Pair(null, null)

            if (magic[0] == 'I'.code.toByte() && magic[1] == 'D'.code.toByte() && magic[2] == '3'.code.toByte()) {
                // Read remaining 6 bytes of ID3 header
                val id3Rem = ByteArray(6)
                if (inputStream.read(id3Rem) != 6) return Pair(null, null)
                // Size is 4 synchsafe bytes (7 bits each)
                val id3Size = ((id3Rem[2].toInt() and 0x7F) shl 21) or
                        ((id3Rem[3].toInt() and 0x7F) shl 14) or
                        ((id3Rem[4].toInt() and 0x7F) shl 7) or
                        (id3Rem[5].toInt() and 0x7F)
                skipFully(inputStream, id3Size.toLong())
                if (inputStream.read(magic) != 4) return Pair(null, null)
            }

            if (String(magic) != "fLaC") {
                return Pair(null, null)
            }

            var isLast = false
            while (!isLast) {
                val header = ByteArray(4)
                if (inputStream.read(header) != 4) break

                val byte0 = header[0].toInt() and 0xFF
                isLast = (byte0 and 0x80) != 0
                val blockType = byte0 and 0x7F
                val blockLen = ((header[1].toInt() and 0xFF) shl 16) or
                        ((header[2].toInt() and 0xFF) shl 8) or
                        (header[3].toInt() and 0xFF)

                if (blockLen < 0 || blockLen > 25 * 1024 * 1024) break
                if (blockLen == 0) continue

                // Only allocate and read payload for Vorbis Comment (4) and Picture (6)
                if (blockType == 4 || blockType == 6) {
                    val data = ByteArray(blockLen)
                    var readTotal = 0
                    while (readTotal < blockLen) {
                        val r = inputStream.read(data, readTotal, blockLen - readTotal)
                        if (r <= 0) break
                        readTotal += r
                    }
                    if (readTotal != blockLen) break

                    if (blockType == 4 && lyrics == null) {
                        lyrics = extractLyricsFromVorbisComment(data)
                    }
                    if (blockType == 6 && pictureBytes == null) {
                        pictureBytes = extractPicture(data)
                    }

                    if (lyrics != null && pictureBytes != null) break
                } else {
                    // Skip non-target blocks without allocating memory
                    skipFully(inputStream, blockLen.toLong())
                }
            }
        } catch (_: Exception) {}

        return Pair(lyrics, pictureBytes)
    }

    private fun skipFully(inputStream: InputStream, bytesToSkip: Long) {
        var remaining = bytesToSkip
        val buf = ByteArray(4096)
        while (remaining > 0) {
            val skipped = inputStream.skip(remaining)
            if (skipped > 0) {
                remaining -= skipped
            } else {
                val r = inputStream.read(buf, 0, minOf(buf.size.toLong(), remaining).toInt())
                if (r <= 0) break
                remaining -= r
            }
        }
    }

    private fun extractPicture(data: ByteArray): ByteArray? {
        try {
            val buffer = ByteBuffer.wrap(data).order(ByteOrder.BIG_ENDIAN)
            buffer.int // picture type
            val mimeLen = buffer.int
            if (mimeLen < 0 || mimeLen > buffer.remaining()) return null
            buffer.position(buffer.position() + mimeLen)

            val descLen = buffer.int
            if (descLen < 0 || descLen > buffer.remaining()) return null
            buffer.position(buffer.position() + descLen)

            if (buffer.remaining() < 16) return null
            buffer.position(buffer.position() + 16) // width, height, depth, colors

            val dataLen = buffer.int
            if (dataLen > 0 && dataLen <= buffer.remaining()) {
                val pic = ByteArray(dataLen)
                buffer.get(pic)
                return pic
            }
        } catch (_: Exception) {}
        return null
    }
}
