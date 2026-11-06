package com.huhula.monoflac.ui.main

import android.app.Application
import android.content.Intent
import android.net.Uri
import android.provider.OpenableColumns
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.huhula.monoflac.audio.AudioEngine
import com.huhula.monoflac.core.LrcParser
import com.huhula.monoflac.core.LyricLine
import com.huhula.monoflac.core.PlaylistQueueManager
import com.huhula.monoflac.core.PlaylistSerializer
import com.huhula.monoflac.core.PrevAction
import com.huhula.monoflac.core.TrackItem
import com.huhula.monoflac.core.TrackMetadataReader
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

class MainScreenViewModel(application: Application) : AndroidViewModel(application) {

    val audioEngine = AudioEngine.getInstance(application)
    val queueManager = PlaylistQueueManager()

    private val _tracks = MutableStateFlow<List<TrackItem>>(emptyList())
    val tracks: StateFlow<List<TrackItem>> = _tracks.asStateFlow()

    private val _currentTrackIndex = MutableStateFlow(-1)
    val currentTrackIndex: StateFlow<Int> = _currentTrackIndex.asStateFlow()

    private val _currentTrack = MutableStateFlow<TrackItem?>(null)
    val currentTrack: StateFlow<TrackItem?> = _currentTrack.asStateFlow()

    private val _playMode = MutableStateFlow(1) // 0 = Off, 1 = Loop All, 2 = Repeat One
    val playMode: StateFlow<Int> = _playMode.asStateFlow()

    private val _shuffleMode = MutableStateFlow(false)
    val shuffleMode: StateFlow<Boolean> = _shuffleMode.asStateFlow()

    private val _volume = MutableStateFlow(1.0f)
    val volume: StateFlow<Float> = _volume.asStateFlow()

    private val _activeTab = MutableStateFlow(0) // 0 = Playlist, 1 = Synced Lyrics
    val activeTab: StateFlow<Int> = _activeTab.asStateFlow()

    private val _lyricLines = MutableStateFlow<List<LyricLine>>(emptyList())
    val lyricLines: StateFlow<List<LyricLine>> = _lyricLines.asStateFlow()

    private val _activeLyricIndex = MutableStateFlow(-1)
    val activeLyricIndex: StateFlow<Int> = _activeLyricIndex.asStateFlow()

    private val playlistCacheFile: File by lazy {
        File(getApplication<Application>().filesDir, "saved_playlist.json")
    }

    init {
        audioEngine.onTrackEndedListener = {
            onTrackEnded()
        }
        audioEngine.onNextListener = {
            viewModelScope.launch(Dispatchers.Main) {
                onNextClicked()
            }
        }
        audioEngine.onPrevListener = {
            viewModelScope.launch(Dispatchers.Main) {
                onPrevClicked()
            }
        }

        viewModelScope.launch {
            audioEngine.currentPositionMs.collect { posMs ->
                val lines = _lyricLines.value
                if (lines.isNotEmpty()) {
                    _activeLyricIndex.value = LrcParser.findActiveIndex(lines, posMs)
                }
            }
        }

        // Restore saved playlist from disk
        loadSavedPlaylist()
    }

    private fun loadSavedPlaylist() {
        viewModelScope.launch(Dispatchers.IO) {
            try {
                if (playlistCacheFile.exists()) {
                    val json = playlistCacheFile.readText()
                    val saved = PlaylistSerializer.fromJson(json)
                    if (saved.isNotEmpty()) {
                        withContext(Dispatchers.Main) {
                            queueManager.setTracks(saved)
                            _tracks.value = saved
                            selectTrack(0, autoPlay = false)
                        }
                    }
                }
            } catch (_: Exception) {}
        }
    }

    private fun savePlaylistToDisk() {
        viewModelScope.launch(Dispatchers.IO) {
            try {
                val json = PlaylistSerializer.toJson(queueManager.tracks)
                val tmp = File(playlistCacheFile.parentFile, "saved_playlist.tmp")
                tmp.writeText(json)
                if (!tmp.renameTo(playlistCacheFile)) {
                    playlistCacheFile.writeText(json)
                    tmp.delete()
                }
            } catch (_: Exception) {}
        }
    }

    private fun findMatchingLrc(title: String, fileName: String, lrcMap: Map<String, String>): String? {
        val titleKey = title.trim().lowercase()
        val normTitle = titleKey.replace(Regex("[^\\p{L}\\p{N}]"), "")
        val normFile = fileName.replace(Regex("[^\\p{L}\\p{N}]"), "")

        return (if (fileName.isNotEmpty()) lrcMap[fileName] else null)
            ?: lrcMap[titleKey]
            ?: (if (normFile.isNotEmpty()) lrcMap[normFile] else null)
            ?: (if (normTitle.isNotEmpty()) lrcMap[normTitle] else null)
            ?: lrcMap.entries.firstOrNull { entry ->
                val k = entry.key
                k.length >= 3 && (
                    (fileName.isNotEmpty() && (fileName.contains(k) || k.contains(fileName))) ||
                    titleKey.contains(k) || k.contains(titleKey) ||
                    (normTitle.isNotEmpty() && (normTitle.contains(k) || k.contains(normTitle)))
                )
            }?.value
    }

    fun addAudioUris(uris: List<Uri>) {
        viewModelScope.launch(Dispatchers.IO) {
            val app = getApplication<Application>()
            val lrcMap = mutableMapOf<String, String>()
            val audioUris = mutableListOf<Uri>()

            // 1. Separate LRC and audio URIs, and take persistable permissions
            for (uri in uris) {
                try {
                    app.contentResolver.takePersistableUriPermission(
                        uri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION
                    )
                } catch (_: Exception) {}

                var displayName = ""
                try {
                    app.contentResolver.query(uri, null, null, null, null)?.use { cursor ->
                        val nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                        if (cursor.moveToFirst() && nameIndex != -1) {
                            displayName = cursor.getString(nameIndex) ?: ""
                        }
                    }
                } catch (_: Exception) {}

                if (displayName.endsWith(".lrc", ignoreCase = true)) {
                    val lrcText = TrackMetadataReader.readLrcFromUri(app, uri)
                    if (lrcText != null) {
                        val baseName = displayName.substringBeforeLast('.').trim().lowercase()
                        lrcMap[baseName] = lrcText
                        // Also store Unicode-normalized version (letters and digits)
                        val normalized = baseName.replace(Regex("[^\\p{L}\\p{N}]"), "")
                        if (normalized.isNotEmpty()) {
                            lrcMap[normalized] = lrcText
                        }
                    }
                } else {
                    audioUris.add(uri)
                }
            }

            // 2. Read new tracks and pair with matching LRC if available
            val newTracks = audioUris.map { uri ->
                var track = TrackMetadataReader.readTrack(app, uri)
                if (track.lrcContent == null) {
                    var audioFileName = ""
                    try {
                        app.contentResolver.query(uri, null, null, null, null)?.use { cursor ->
                            val nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                            if (cursor.moveToFirst() && nameIndex != -1) {
                                audioFileName = cursor.getString(nameIndex)?.substringBeforeLast('.')?.trim()?.lowercase() ?: ""
                            }
                        }
                    } catch (_: Exception) {}

                    val matchedLrc = findMatchingLrc(track.title, audioFileName, lrcMap)
                    if (matchedLrc != null) {
                        track = track.copy(lrcContent = matchedLrc)
                    }
                }
                track
            }

            withContext(Dispatchers.Main) {
                // 3. Match LRC with existing tracks if LRC files were batch-added
                if (lrcMap.isNotEmpty() && queueManager.tracks.isNotEmpty()) {
                    val updatedExisting = queueManager.tracks.map { track ->
                        if (track.lrcContent == null) {
                            val matched = findMatchingLrc(track.title, "", lrcMap)
                            if (matched != null) track.copy(lrcContent = matched) else track
                        } else track
                    }
                    queueManager.setTracks(updatedExisting)
                    _tracks.value = updatedExisting
                    val curIdx = _currentTrackIndex.value
                    if (curIdx in updatedExisting.indices) {
                        _currentTrack.value = updatedExisting[curIdx]
                        updatedExisting[curIdx].lrcContent?.let {
                            _lyricLines.value = LrcParser.parse(it)
                        }
                    }
                }

                if (newTracks.isNotEmpty()) {
                    queueManager.addTracks(newTracks)
                    _tracks.value = queueManager.tracks
                }

                savePlaylistToDisk()

                if (_currentTrackIndex.value == -1 && queueManager.tracks.isNotEmpty()) {
                    selectTrack(0, autoPlay = false)
                }
            }
        }
    }

    fun selectTrack(index: Int, autoPlay: Boolean = true) {
        if (index !in queueManager.tracks.indices) return
        queueManager.currentTrackIndex = index
        _currentTrackIndex.value = index
        val track = queueManager.tracks[index]
        _currentTrack.value = track

        // Load lyrics if present
        track.lrcContent?.let {
            _lyricLines.value = LrcParser.parse(it)
        } ?: run {
            _lyricLines.value = emptyList()
        }
        _activeLyricIndex.value = -1

        if (autoPlay) {
            audioEngine.playTrack(track)
        }
    }

    fun togglePlayPause() {
        if (audioEngine.isPlaying.value) {
            audioEngine.pause()
        } else {
            val cur = _currentTrack.value
            if (cur != null) {
                if (audioEngine.exoPlayer.currentMediaItem == null) {
                    audioEngine.playTrack(cur)
                } else {
                    audioEngine.play()
                }
            } else if (queueManager.tracks.isNotEmpty()) {
                selectTrack(0, autoPlay = true)
            }
        }
    }

    fun stop() {
        audioEngine.stop()
        _activeLyricIndex.value = -1
    }

    fun onNextClicked() {
        val nextIdx = queueManager.getNextIndex(ignoreRepeatOne = true)
        if (nextIdx != -1) {
            selectTrack(nextIdx, autoPlay = true)
        } else {
            stop()
        }
    }

    fun onPrevClicked() {
        val currentPos = audioEngine.currentPositionMs.value
        val action = queueManager.determinePrevAction(currentPos)
        if (action == PrevAction.RESTART) {
            audioEngine.seekTo(0L)
        } else {
            val prevIdx = queueManager.getPrevIndex()
            if (prevIdx != -1) {
                selectTrack(prevIdx, autoPlay = true)
            } else {
                audioEngine.seekTo(0L)
            }
        }
    }

    private fun onTrackEnded() {
        if (queueManager.playMode == 2) {
            // Repeat one
            audioEngine.seekTo(0L)
            audioEngine.play()
        } else {
            val nextIdx = queueManager.getNextIndex()
            if (nextIdx != -1) {
                selectTrack(nextIdx, autoPlay = true)
            } else {
                stop()
            }
        }
    }

    fun cyclePlayMode() {
        _playMode.value = queueManager.cyclePlayMode()
    }

    fun toggleShuffle() {
        _shuffleMode.value = queueManager.toggleShuffle()
    }

    fun seekTo(posMs: Long) {
        audioEngine.seekTo(posMs)
    }

    fun setVolume(vol: Float) {
        val clamped = vol.coerceIn(0f, 1f)
        _volume.value = clamped
        audioEngine.setVolume(clamped)
    }

    fun adjustVolume(delta: Float) {
        setVolume(_volume.value + delta)
    }

    fun moveTrack(fromIndex: Int, toIndex: Int) {
        if (queueManager.moveTrack(fromIndex, toIndex)) {
            _tracks.value = queueManager.tracks
            _currentTrackIndex.value = queueManager.currentTrackIndex
            _currentTrack.value = queueManager.currentTrack()
            savePlaylistToDisk()
        }
    }

    fun setTab(tab: Int) {
        _activeTab.value = tab
    }

    fun loadLrcFromUri(uri: Uri) {
        val content = TrackMetadataReader.readLrcFromUri(getApplication(), uri)
        if (!content.isNullOrBlank()) {
            _lyricLines.value = LrcParser.parse(content)
            _activeLyricIndex.value = LrcParser.findActiveIndex(_lyricLines.value, audioEngine.currentPositionMs.value)

            // Update current track's lrcContent and save to disk
            val cur = _currentTrack.value
            val idx = _currentTrackIndex.value
            if (cur != null && idx in queueManager.tracks.indices) {
                val updated = cur.copy(lrcContent = content)
                val mutableTracks = queueManager.tracks.toMutableList()
                mutableTracks[idx] = updated
                queueManager.setTracks(mutableTracks)
                _tracks.value = mutableTracks
                _currentTrack.value = updated
                savePlaylistToDisk()
            }
        }
    }

    fun toggleDirectDac() {
        audioEngine.toggleDirectDac(!audioEngine.isDirectDacActive.value)
    }

    fun requestUsbPermission() {
        audioEngine.requestUsbPermission()
    }

    fun refreshDac() {
        audioEngine.refreshAudioDevices()
    }

    override fun onCleared() {
        super.onCleared()
        audioEngine.release(force = false)
    }
}
