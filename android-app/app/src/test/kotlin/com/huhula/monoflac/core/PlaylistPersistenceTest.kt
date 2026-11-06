package com.huhula.monoflac.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Test

class PlaylistPersistenceTest {

    @Test
    fun testSerializeAndDeserializePlaylist() {
        val originalTracks = listOf(
            TrackItem(
                uri = "content://media/external/audio/1",
                title = "Beyond the Clouds",
                artist = "Yorushika",
                album = "Creation",
                durationMs = 238000L,
                sampleRate = 96000,
                bitDepth = 24,
                bitrate = 2500000,
                fileSize = 45000000L,
                lrcContent = "[00:10.00]Song lyrics line",
                artworkPath = "/cache/art1.jpg"
            ),
            TrackItem(
                uri = "content://media/external/audio/2",
                title = "Spring Thief",
                artist = "Yorushika",
                album = "Creation",
                durationMs = 290000L,
                sampleRate = 44100,
                bitDepth = 16,
                bitrate = 900000,
                fileSize = 25000000L,
                lrcContent = null,
                artworkPath = null
            )
        )

        val json = PlaylistSerializer.toJson(originalTracks)
        assertNotNull(json)

        val restoredTracks = PlaylistSerializer.fromJson(json)
        assertEquals(2, restoredTracks.size)

        val t1 = restoredTracks[0]
        assertEquals("content://media/external/audio/1", t1.uri)
        assertEquals("Beyond the Clouds", t1.title)
        assertEquals("Yorushika", t1.artist)
        assertEquals(96000, t1.sampleRate)
        assertEquals(24, t1.bitDepth)
        assertEquals("[00:10.00]Song lyrics line", t1.lrcContent)
        assertEquals("/cache/art1.jpg", t1.artworkPath)

        val t2 = restoredTracks[1]
        assertEquals("content://media/external/audio/2", t2.uri)
        assertEquals(44100, t2.sampleRate)
        assertEquals(16, t2.bitDepth)
    }
}
