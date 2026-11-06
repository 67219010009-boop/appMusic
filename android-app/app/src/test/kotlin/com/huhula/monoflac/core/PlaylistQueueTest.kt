package com.huhula.monoflac.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class PlaylistQueueTest {

    @Test
    fun testMoveTrackReordering() {
        val manager = PlaylistQueueManager()
        val t1 = TrackItem("uri1", "Song 1", "Artist", "Album", 100000L, 96000, 24, 2500000)
        val t2 = TrackItem("uri2", "Song 2", "Artist", "Album", 200000L, 44100, 16, 900000)
        val t3 = TrackItem("uri3", "Song 3", "Artist", "Album", 300000L, 192000, 24, 4500000)

        manager.setTracks(listOf(t1, t2, t3))
        manager.currentTrackIndex = 0 // playing Song 1

        // Move Song 1 to index 2
        val moved = manager.moveTrack(0, 2)
        assertTrue(moved)
        assertEquals("Song 2", manager.tracks[0].title)
        assertEquals("Song 3", manager.tracks[1].title)
        assertEquals("Song 1", manager.tracks[2].title)
        // playing index should now be 2
        assertEquals(2, manager.currentTrackIndex)
    }

    @Test
    fun testCyclePlayMode() {
        val manager = PlaylistQueueManager()
        // initial mode: 1 (Loop All)
        assertEquals(1, manager.playMode)

        manager.cyclePlayMode()
        assertEquals(2, manager.playMode) // Repeat One

        manager.cyclePlayMode()
        assertEquals(0, manager.playMode) // Off

        manager.cyclePlayMode()
        assertEquals(1, manager.playMode) // Loop All
    }

    @Test
    fun testPreviousThresholdAction() {
        val manager = PlaylistQueueManager()
        val t1 = TrackItem("uri1", "Song 1", "Artist", "Album", 100000L, 96000, 24, 2500000)
        val t2 = TrackItem("uri2", "Song 2", "Artist", "Album", 200000L, 44100, 16, 900000)
        manager.setTracks(listOf(t1, t2))
        manager.currentTrackIndex = 1

        // If played for > 5000ms, action should be RESTART (keep index 1, seek to 0)
        assertEquals(PrevAction.RESTART, manager.determinePrevAction(6500L))

        // If played for <= 5000ms, action should be PREVIOUS (switch to index 0)
        assertEquals(PrevAction.PREVIOUS, manager.determinePrevAction(3000L))
    }

    @Test
    fun testRepeatOneNextButtonBypass() {
        val manager = PlaylistQueueManager()
        val t1 = TrackItem("uri1", "Song 1", "Artist", "Album", 100000L)
        val t2 = TrackItem("uri2", "Song 2", "Artist", "Album", 100000L)
        manager.setTracks(listOf(t1, t2))
        manager.currentTrackIndex = 0
        manager.cyclePlayMode() // mode 2 (Repeat 1)
        assertEquals(2, manager.playMode)

        // Automatic track end should repeat current song
        assertEquals(0, manager.getNextIndex(ignoreRepeatOne = false))

        // Manual user Next click should advance to next song (index 1)
        assertEquals(1, manager.getNextIndex(ignoreRepeatOne = true))
    }

    @Test
    fun testShuffleDeckRecycleDoesNotRepeatCurrentTrack() {
        val manager = PlaylistQueueManager()
        val tracks = (1..5).map { TrackItem("uri$it", "Song $it", "Artist", "Album", 100000L) }
        manager.setTracks(tracks)
        manager.toggleShuffle()
        assertTrue(manager.shuffleMode)

        // Set current track to index 2
        manager.currentTrackIndex = 2
        manager.regenerateShuffleDeck(keepCurrentAsFirst = false)
        // With keepCurrentAsFirst = false, index 0 is guaranteed not to be 2
        val firstInNewDeck = manager.currentTrack()
        val nextInDeck = manager.getNextIndex()
        assertTrue(nextInDeck != 2)
    }
}
