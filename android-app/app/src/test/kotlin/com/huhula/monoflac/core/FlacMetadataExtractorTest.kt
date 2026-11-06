package com.huhula.monoflac.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Test
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

class FlacMetadataExtractorTest {

    @Test
    fun testExtractVorbisCommentLyrics() {
        // Construct a synthetic Vorbis comment block containing LYRICS=tag
        // Vorbis comment spec:
        // vendor length (4 bytes LE)
        // vendor string
        // user comment list length (4 bytes LE)
        // [length (4 bytes LE), comment string]*
        val vendor = "reference libFLAC 1.4.3"
        val comment1 = "TITLE=Beyond the Clouds"
        val comment2 = "ARTIST=Yorushika"
        val lyricsText = "[00:15.00]First line of embedded lyrics\n[00:25.00]Second line"
        val comment3 = "LYRICS=$lyricsText"

        val baos = ByteArrayOutputStream()
        fun writeIntLe(v: Int) {
            val buf = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(v).array()
            baos.write(buf)
        }

        // Vendor
        val vendorBytes = vendor.toByteArray(Charsets.UTF_8)
        writeIntLe(vendorBytes.size)
        baos.write(vendorBytes)

        // Comments count
        writeIntLe(3)

        // Comment 1
        val c1Bytes = comment1.toByteArray(Charsets.UTF_8)
        writeIntLe(c1Bytes.size)
        baos.write(c1Bytes)

        // Comment 2
        val c2Bytes = comment2.toByteArray(Charsets.UTF_8)
        writeIntLe(c2Bytes.size)
        baos.write(c2Bytes)

        // Comment 3 (Lyrics)
        val c3Bytes = comment3.toByteArray(Charsets.UTF_8)
        writeIntLe(c3Bytes.size)
        baos.write(c3Bytes)

        val vorbisBytes = baos.toByteArray()
        val extractedLyrics = FlacTagParser.extractLyricsFromVorbisComment(vorbisBytes)

        assertNotNull(extractedLyrics)
        assertEquals(lyricsText, extractedLyrics)
    }
}
