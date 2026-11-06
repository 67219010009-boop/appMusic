package com.huhula.monoflac.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LrcParserTest {

    @Test
    fun testParseStandardLrc() {
        val lrc = """
            [ti:Masterpiece]
            [ar:Artist]
            [00:10.50]First line of lyrics
            [00:20.00]Second line of lyrics
        """.trimIndent()

        val lines = LrcParser.parse(lrc)
        assertEquals(2, lines.size)
        assertEquals(10500L, lines[0].timestampMs)
        assertEquals("First line of lyrics", lines[0].text)
        assertEquals(20000L, lines[1].timestampMs)
        assertEquals("Second line of lyrics", lines[1].text)
    }

    @Test
    fun testParseEnhancedKaraokeTags() {
        val lrc = """
            v1:<00:54.041>突<00:54.318><00:54.495>風一吹
            [00:57.902]v1:<00:57.902>とう<00:58.174>とう
        """.trimIndent()

        val lines = LrcParser.parse(lrc)
        assertEquals(1, lines.size)
        assertEquals(57902L, lines[0].timestampMs)
        assertEquals("とうとう", lines[0].text)
    }

    @Test
    fun testParseNoFractionsAndColonTags() {
        val lrc = """
            [01:15]Line without milliseconds
            [02:30:50]Line with colon centiseconds
        """.trimIndent()

        val lines = LrcParser.parse(lrc)
        assertEquals(2, lines.size)
        assertEquals(75000L, lines[0].timestampMs)
        assertEquals("Line without milliseconds", lines[0].text)
        assertEquals(150500L, lines[1].timestampMs)
        assertEquals("Line with colon centiseconds", lines[1].text)
    }

    @Test
    fun testFindActiveIndex() {
        val lines = listOf(
            LyricLine(10000L, "Line 1"),
            LyricLine(20000L, "Line 2"),
            LyricLine(30000L, "Line 3")
        )

        assertEquals(-1, LrcParser.findActiveIndex(lines, 5000L))
        assertEquals(0, LrcParser.findActiveIndex(lines, 10000L))
        assertEquals(0, LrcParser.findActiveIndex(lines, 15000L))
        assertEquals(1, LrcParser.findActiveIndex(lines, 25000L))
        assertEquals(2, LrcParser.findActiveIndex(lines, 35000L))
    }
}
