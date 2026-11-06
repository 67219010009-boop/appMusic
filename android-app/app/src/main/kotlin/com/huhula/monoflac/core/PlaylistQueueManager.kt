package com.huhula.monoflac.core

class PlaylistQueueManager {

    private val _tracks = mutableListOf<TrackItem>()
    val tracks: List<TrackItem>
        get() = _tracks.toList()

    var currentTrackIndex: Int = -1

    /**
     * Play mode:
     * 0 = OFF (No loop, stops at end of playlist)
     * 1 = LOOP ALL (Loops through playlist continuously)
     * 2 = REPEAT ONE (Repeats currently playing track)
     */
    var playMode: Int = 1
        private set

    var shuffleMode: Boolean = false
        private set

    private val shuffleDeck = mutableListOf<Int>()
    private var shufflePointer: Int = 0

    fun setTracks(newTracks: List<TrackItem>) {
        _tracks.clear()
        _tracks.addAll(newTracks)
        if (currentTrackIndex >= _tracks.size) {
            currentTrackIndex = if (_tracks.isEmpty()) -1 else 0
        } else if (currentTrackIndex < 0 && _tracks.isNotEmpty()) {
            currentTrackIndex = 0
        }
        if (shuffleMode) {
            regenerateShuffleDeck(keepCurrentAsFirst = true)
        }
    }

    fun addTracks(newTracks: List<TrackItem>) {
        _tracks.addAll(newTracks)
        if (currentTrackIndex < 0 && _tracks.isNotEmpty()) {
            currentTrackIndex = 0
        }
        if (shuffleMode) {
            regenerateShuffleDeck(keepCurrentAsFirst = true)
        }
    }

    fun clear() {
        _tracks.clear()
        currentTrackIndex = -1
        shuffleDeck.clear()
        shufflePointer = 0
    }

    fun currentTrack(): TrackItem? {
        return if (currentTrackIndex in _tracks.indices) _tracks[currentTrackIndex] else null
    }

    fun moveTrack(fromIndex: Int, toIndex: Int): Boolean {
        if (fromIndex !in _tracks.indices || toIndex !in _tracks.indices) {
            return false
        }
        if (fromIndex == toIndex) return true

        val item = _tracks.removeAt(fromIndex)
        _tracks.add(toIndex, item)

        // Adjust currentTrackIndex
        currentTrackIndex = when {
            currentTrackIndex == fromIndex -> toIndex
            fromIndex < toIndex && currentTrackIndex in (fromIndex + 1)..toIndex -> currentTrackIndex - 1
            fromIndex > toIndex && currentTrackIndex in toIndex until fromIndex -> currentTrackIndex + 1
            else -> currentTrackIndex
        }

        if (shuffleMode) {
            regenerateShuffleDeck(keepCurrentAsFirst = true)
        }

        return true
    }

    fun cyclePlayMode(): Int {
        playMode = when (playMode) {
            1 -> 2 // Loop All -> Repeat One
            2 -> 0 // Repeat One -> Off
            else -> 1 // Off -> Loop All
        }
        return playMode
    }

    fun toggleShuffle(): Boolean {
        shuffleMode = !shuffleMode
        if (shuffleMode) {
            regenerateShuffleDeck(keepCurrentAsFirst = true)
        }
        return shuffleMode
    }

    fun regenerateShuffleDeck(keepCurrentAsFirst: Boolean = true) {
        shuffleDeck.clear()
        if (_tracks.isEmpty()) return

        if (keepCurrentAsFirst && currentTrackIndex in _tracks.indices) {
            val others = _tracks.indices.filter { it != currentTrackIndex }.shuffled()
            shuffleDeck.add(currentTrackIndex)
            shuffleDeck.addAll(others)
        } else {
            // When recycling deck at end of playback, place current song at the back of new deck
            val others = _tracks.indices.filter { it != currentTrackIndex }.shuffled()
            shuffleDeck.addAll(others)
            if (currentTrackIndex in _tracks.indices) {
                shuffleDeck.add(currentTrackIndex)
            }
        }
        shufflePointer = 0
    }

    fun determinePrevAction(currentPosMs: Long): PrevAction {
        return if (currentPosMs > 5000L) {
            PrevAction.RESTART
        } else {
            PrevAction.PREVIOUS
        }
    }

    fun getNextIndex(ignoreRepeatOne: Boolean = false): Int {
        if (_tracks.isEmpty()) return -1
        if (!ignoreRepeatOne && playMode == 2) {
            // Repeat One (only on auto-advance)
            return currentTrackIndex
        }

        if (shuffleMode && _tracks.size > 1) {
            if (shuffleDeck.isEmpty() || shufflePointer >= shuffleDeck.size - 1) {
                if (playMode == 1) {
                    regenerateShuffleDeck(keepCurrentAsFirst = false)
                    val target = shuffleDeck.getOrNull(0) ?: -1
                    currentTrackIndex = target
                    return target
                } else {
                    return -1 // Stopped at end of shuffled queue
                }
            } else {
                shufflePointer++
            }
            val target = shuffleDeck.getOrNull(shufflePointer) ?: -1
            currentTrackIndex = target
            return target
        }

        val nextIndex = currentTrackIndex + 1
        return if (nextIndex < _tracks.size) {
            nextIndex
        } else {
            if (playMode == 1) 0 else -1
        }
    }

    fun getPrevIndex(): Int {
        if (_tracks.isEmpty()) return -1

        if (shuffleMode && _tracks.size > 1) {
            if (shufflePointer > 0) {
                shufflePointer--
                val target = shuffleDeck[shufflePointer]
                currentTrackIndex = target
                return target
            }
        }

        if (currentTrackIndex > 0) {
            return currentTrackIndex - 1
        }
        return if (playMode == 1) _tracks.size - 1 else 0
    }
}
