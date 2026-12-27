package com.monoflac.remote.audio

import android.os.Looper
import androidx.annotation.OptIn
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import androidx.media3.common.SimpleBasePlayer
import androidx.media3.common.util.UnstableApi
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import com.monoflac.remote.data.OutputMode

/**
 * Exposes BOTH PC Remote mode and Phone Streaming mode through a single Media3 Player so
 * Android 14 / HyperOS renders a full native MediaStyle notification (cover art, live scrubber
 * with real duration, Prev, Play/Pause, Next, Repeat, Shuffle) even while audio plays on PC.
 */
@OptIn(UnstableApi::class)
class HybridMediaPlayer(
    looper: Looper,
    private val engine: RemotePlayerEngine
) : SimpleBasePlayer(looper) {

    private val commands: Player.Commands = Player.Commands.Builder()
        .addAll(
            Player.COMMAND_PLAY_PAUSE,
            Player.COMMAND_STOP,
            Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM,
            Player.COMMAND_SEEK_TO_PREVIOUS,
            Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM,
            Player.COMMAND_SEEK_TO_NEXT,
            Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM,
            Player.COMMAND_SEEK_TO_MEDIA_ITEM,
            Player.COMMAND_GET_CURRENT_MEDIA_ITEM,
            Player.COMMAND_GET_TIMELINE,
            Player.COMMAND_GET_METADATA,
            Player.COMMAND_SET_REPEAT_MODE,
            Player.COMMAND_SET_SHUFFLE_MODE
        )
        .build()

    fun refreshState() {
        invalidateState()
    }

    override fun getState(): State {
        val st = engine.uiState.value
        val track = st.displayedTrack
        val durSec = st.displayedDurationSec
        val durUs = if (durSec > 0.0) (durSec * 1_000_000.0).toLong() else C.TIME_UNSET
        val modeTag = if (st.outputMode == OutputMode.PHONE) "Phone" else "PC"
        val isPlaying = st.displayedIsPlaying
        val hasTrack = st.displayedTrackIndex >= 0 && track.title.isNotBlank()

        val artBytes = if (hasTrack) {
            engine.getCachedArtworkBytes(st.displayedPlaylist, st.displayedTrackIndex, track)
        } else null

        val metaBuilder = MediaMetadata.Builder()
            .setTitle(if (hasTrack) track.title else "MonoFLAC Remote")
            .setArtist(
                if (hasTrack) {
                    val base = track.artist.ifBlank { "Unknown Artist" }
                    "$base • $modeTag"
                } else {
                    st.statusMessage
                }
            )
            .setAlbumTitle(track.album)

        if (artBytes != null && artBytes.isNotEmpty()) {
            metaBuilder.setArtworkData(artBytes, MediaMetadata.PICTURE_TYPE_FRONT_COVER)
        }

        val currentItem = MediaItemData.Builder("current-${st.displayedPlaylist}-${st.displayedTrackIndex}")
            .setMediaItem(
                MediaItem.Builder()
                    .setMediaId("current")
                    .setMediaMetadata(metaBuilder.build())
                    .build()
            )
            .setMediaMetadata(metaBuilder.build())
            .setDurationUs(durUs)
            .setIsSeekable(durSec > 0.0)
            .build()

        // 3-item virtual playlist so HyperOS / Android 14 always enables both Prev & Next buttons
        val playlist = if (hasTrack) {
            listOf(
                MediaItemData.Builder("prev-slot").setMediaItem(MediaItem.Builder().setMediaId("prev").build()).build(),
                currentItem,
                MediaItemData.Builder("next-slot").setMediaItem(MediaItem.Builder().setMediaId("next").build()).build()
            )
        } else {
            listOf(currentItem)
        }
        val curIndex = if (hasTrack) 1 else 0

        val repeatMode = when (st.playerState.playMode) {
            0 -> Player.REPEAT_MODE_OFF
            2 -> Player.REPEAT_MODE_ONE
            else -> Player.REPEAT_MODE_ALL
        }

        val playbackState = if (hasTrack) Player.STATE_READY else Player.STATE_IDLE
        val posSupplier = PositionSupplier {
            (engine.currentPosSec() * 1000.0).toLong().coerceAtLeast(0L)
        }

        return State.Builder()
            .setAvailableCommands(commands)
            .setPlaybackState(playbackState)
            .setPlayWhenReady(isPlaying, Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST)
            .setPlaylist(playlist)
            .setCurrentMediaItemIndex(curIndex)
            .setContentPositionMs(posSupplier)
            .setRepeatMode(repeatMode)
            .setShuffleModeEnabled(st.playerState.shuffle)
            .build()
    }

    override fun handleSetPlayWhenReady(playWhenReady: Boolean): ListenableFuture<*> {
        val curPlaying = engine.uiState.value.displayedIsPlaying
        if (playWhenReady != curPlaying) {
            engine.togglePlayPause()
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleStop(): ListenableFuture<*> {
        if (engine.uiState.value.displayedIsPlaying) {
            engine.togglePlayPause()
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleSeek(mediaItemIndex: Int, positionMs: Long, seekCommand: Int): ListenableFuture<*> {
        when (seekCommand) {
            Player.COMMAND_SEEK_TO_NEXT,
            Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM -> engine.nextTrack()

            Player.COMMAND_SEEK_TO_PREVIOUS,
            Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM -> engine.previousTrack()

            Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM -> {
                if (positionMs != C.TIME_UNSET) {
                    engine.seekTo(positionMs / 1000.0)
                }
            }

            Player.COMMAND_SEEK_TO_MEDIA_ITEM -> {
                when {
                    mediaItemIndex < 1 -> engine.previousTrack()
                    mediaItemIndex > 1 -> engine.nextTrack()
                    positionMs != C.TIME_UNSET -> engine.seekTo(positionMs / 1000.0)
                }
            }
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleSetRepeatMode(repeatMode: Int): ListenableFuture<*> {
        val targetMode = when (repeatMode) {
            Player.REPEAT_MODE_OFF -> 0
            Player.REPEAT_MODE_ONE -> 2
            else -> 1
        }
        engine.setPlayMode(targetMode)
        return Futures.immediateVoidFuture()
    }

    override fun handleSetShuffleModeEnabled(shuffleModeEnabled: Boolean): ListenableFuture<*> {
        if (shuffleModeEnabled != engine.uiState.value.playerState.shuffle) {
            engine.toggleShuffle()
        }
        return Futures.immediateVoidFuture()
    }
}
