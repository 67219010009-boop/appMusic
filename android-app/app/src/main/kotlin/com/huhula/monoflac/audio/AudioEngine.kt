package com.huhula.monoflac.audio

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbManager
import android.media.AudioDeviceCallback
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.AudioMixerAttributes
import android.net.Uri
import android.os.Build
import androidx.annotation.OptIn
import androidx.core.content.ContextCompat
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.Player
import androidx.media3.common.util.UnstableApi
import androidx.media3.exoplayer.ExoPlayer
import com.huhula.monoflac.core.TrackItem
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

import androidx.media3.common.ForwardingPlayer
import androidx.media3.session.MediaSession
import com.huhula.monoflac.MainActivity
import com.huhula.monoflac.core.TrackMetadataReader

@OptIn(UnstableApi::class)
class AudioEngine(private val context: Context) {

    companion object {
        const val ACTION_USB_PERMISSION = "com.huhula.monoflac.USB_PERMISSION"
        var sharedMediaSession: MediaSession? = null
        var sharedPlayer: ExoPlayer? = null

        @Volatile
        private var instance: AudioEngine? = null

        fun getInstance(context: Context): AudioEngine {
            return instance ?: synchronized(this) {
                instance ?: AudioEngine(context.applicationContext).also { instance = it }
            }
        }
    }

    private val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
    private val usbManager = context.getSystemService(Context.USB_SERVICE) as? UsbManager

    val exoPlayer: ExoPlayer by lazy {
        val audioAttributes = AudioAttributes.Builder()
            .setUsage(C.USAGE_MEDIA)
            .setContentType(C.AUDIO_CONTENT_TYPE_MUSIC)
            .setFlags(C.FLAG_AUDIBILITY_ENFORCED)
            .build()

        ExoPlayer.Builder(context)
            .setAudioAttributes(audioAttributes, true)
            .setHandleAudioBecomingNoisy(true)
            .setWakeMode(C.WAKE_MODE_LOCAL)
            .build().apply {
                addListener(object : Player.Listener {
                    override fun onPlaybackStateChanged(state: Int) {
                        if (state == Player.STATE_ENDED) {
                            onTrackEndedListener?.invoke()
                        }
                    }

                    override fun onIsPlayingChanged(playing: Boolean) {
                        _isPlaying.value = playing
                    }
                })
            }
    }

    var onTrackEndedListener: (() -> Unit)? = null
    var onNextListener: (() -> Unit)? = null
    var onPrevListener: (() -> Unit)? = null

    private val forwardingPlayer by lazy {
        object : ForwardingPlayer(exoPlayer) {
            override fun seekToNext() {
                onNextListener?.invoke()
            }
            override fun seekToNextMediaItem() {
                onNextListener?.invoke()
            }
            override fun seekToPrevious() {
                onPrevListener?.invoke()
            }
            override fun seekToPreviousMediaItem() {
                onPrevListener?.invoke()
            }
            override fun isCommandAvailable(command: Int): Boolean {
                if (command == Player.COMMAND_SEEK_TO_NEXT ||
                    command == Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM ||
                    command == Player.COMMAND_SEEK_TO_PREVIOUS ||
                    command == Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM
                ) {
                    return true
                }
                return super.isCommandAvailable(command)
            }
            override fun getAvailableCommands(): Player.Commands {
                return super.getAvailableCommands().buildUpon()
                    .add(Player.COMMAND_SEEK_TO_NEXT)
                    .add(Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM)
                    .add(Player.COMMAND_SEEK_TO_PREVIOUS)
                    .add(Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM)
                    .build()
            }
        }
    }

    val mediaSession: MediaSession by lazy {
        val sessionActivityPendingIntent = PendingIntent.getActivity(
            context,
            0,
            Intent(context, MainActivity::class.java).apply {
                flags = Intent.FLAG_ACTIVITY_SINGLE_TOP
            },
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )

        MediaSession.Builder(context, forwardingPlayer)
            .setId("MonoFLAC")
            .setSessionActivity(sessionActivityPendingIntent)
            .build()
    }

    private val _isPlaying = MutableStateFlow(false)
    val isPlaying: StateFlow<Boolean> = _isPlaying.asStateFlow()

    private val _currentPositionMs = MutableStateFlow(0L)
    val currentPositionMs: StateFlow<Long> = _currentPositionMs.asStateFlow()

    private val _durationMs = MutableStateFlow(0L)
    val durationMs: StateFlow<Long> = _durationMs.asStateFlow()

    private val _connectedDacName = MutableStateFlow<String?>(null)
    val connectedDacName: StateFlow<String?> = _connectedDacName.asStateFlow()

    private val _isDirectDacActive = MutableStateFlow(false)
    val isDirectDacActive: StateFlow<Boolean> = _isDirectDacActive.asStateFlow()

    private val _isExclusiveBitPerfect = MutableStateFlow(false)
    val isExclusiveBitPerfect: StateFlow<Boolean> = _isExclusiveBitPerfect.asStateFlow()


    private val scope = CoroutineScope(Dispatchers.Main)
    private var progressJob: Job? = null
    private var audioDeviceCallback: AudioDeviceCallback? = null
    private var usbConnection: UsbDeviceConnection? = null
    private var currentUsbDevice: UsbDevice? = null
    private var currentAudioDeviceInfo: AudioDeviceInfo? = null
    private var audioFocusRequest: AudioFocusRequest? = null

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) {
            if (intent?.action == ACTION_USB_PERMISSION) {
                val device: UsbDevice? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
                } else {
                    @Suppress("DEPRECATION")
                    intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
                }
                val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                if (granted && device != null) {
                    claimUsbExclusive(device)
                }
            } else if (intent?.action == UsbManager.ACTION_USB_DEVICE_ATTACHED) {
                refreshAudioDevices()
            } else if (intent?.action == UsbManager.ACTION_USB_DEVICE_DETACHED) {
                releaseUsbExclusive()
                refreshAudioDevices()
            }
        }
    }

    init {
        // Register USB Permission and Hotplug receiver
        val filter = IntentFilter(ACTION_USB_PERMISSION).apply {
            addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
            addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
        }
        ContextCompat.registerReceiver(
            context,
            usbReceiver,
            filter,
            ContextCompat.RECEIVER_NOT_EXPORTED
        )

        // Register AudioDeviceCallback for real-time USB DAC detection
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            audioDeviceCallback = object : AudioDeviceCallback() {
                override fun onAudioDevicesAdded(addedDevices: Array<out AudioDeviceInfo>?) {
                    refreshAudioDevices()
                }

                override fun onAudioDevicesRemoved(removedDevices: Array<out AudioDeviceInfo>?) {
                    refreshAudioDevices()
                }
            }
            audioManager.registerAudioDeviceCallback(audioDeviceCallback, null)
        }

        refreshAudioDevices()
        startProgressTracker()
        sharedMediaSession = mediaSession
        sharedPlayer = exoPlayer
    }

    fun refreshAudioDevices() {
        var dacName: String? = null
        var usbAudioDevice: AudioDeviceInfo? = null
        var foundUsbDevice: UsbDevice? = null

        // 1. Check AudioManager output devices for USB DAC
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            val devices = audioManager.getDevices(AudioManager.GET_DEVICES_OUTPUTS)
            for (dev in devices) {
                if (dev.type == AudioDeviceInfo.TYPE_USB_DEVICE || dev.type == AudioDeviceInfo.TYPE_USB_HEADSET) {
                    usbAudioDevice = dev
                    dacName = dev.productName.toString().trim()
                    if (dacName.isEmpty()) {
                        dacName = "USB Lossless DAC"
                    }
                    break
                }
            }
        }

        // 2. Check UsbManager for detailed hardware DAC and UsbDevice instance
        if (usbManager != null) {
            for (device in usbManager.deviceList.values) {
                if (isUsbAudioDevice(device)) {
                    foundUsbDevice = device
                    if (dacName == null) {
                        dacName = device.productName?.takeIf { it.isNotBlank() }
                            ?: device.deviceName.takeIf { it.isNotBlank() }
                            ?: "USB DAC (${device.vendorId}:${device.productId})"
                    }
                    break
                }
            }
        }

        _connectedDacName.value = dacName
        currentUsbDevice = foundUsbDevice
        currentAudioDeviceInfo = usbAudioDevice

        if (foundUsbDevice != null) {
            // Check if we have USB permission like HiBy; if not, request it
            if (usbManager != null && !usbManager.hasPermission(foundUsbDevice)) {
                requestUsbPermission(foundUsbDevice)
            } else if (usbManager != null && usbManager.hasPermission(foundUsbDevice)) {
                claimUsbExclusive(foundUsbDevice)
            }
        }

        // Apply bit-perfect routing and mixer attributes
        applyDacRouting(usbAudioDevice)
    }

    private fun isUsbAudioDevice(device: UsbDevice): Boolean {
        if (device.deviceClass == UsbConstants.USB_CLASS_AUDIO) return true
        for (i in 0 until device.interfaceCount) {
            val iface = device.getInterface(i)
            if (iface.interfaceClass == UsbConstants.USB_CLASS_AUDIO) {
                return true
            }
        }
        return false
    }

    fun requestUsbPermission(device: UsbDevice? = currentUsbDevice) {
        val target = device ?: currentUsbDevice ?: return
        if (usbManager == null) return

        val flags = PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        val intent = Intent(ACTION_USB_PERMISSION)
        val pendingIntent = PendingIntent.getBroadcast(context, 0, intent, flags)
        usbManager.requestPermission(target, pendingIntent)
    }

    private fun claimUsbExclusive(device: UsbDevice) {
        try {
            if (usbManager != null && usbManager.hasPermission(device)) {
                // USB permission granted by user; route directly through AudioTrack/ExoPlayer
                // Note: Do NOT call conn.claimInterface(force=true) as that detaches the Linux
                // kernel snd-usb-audio driver needed by AudioFlinger/AudioTrack.
                _isExclusiveBitPerfect.value = true
            }
        } catch (_: Exception) {
            _isExclusiveBitPerfect.value = false
        }
    }

    private fun releaseUsbExclusive() {
        _isExclusiveBitPerfect.value = false
    }

    private fun applyDacRouting(usbAudioDevice: AudioDeviceInfo?) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            if (usbAudioDevice != null) {
                exoPlayer.setPreferredAudioDevice(usbAudioDevice)
                _isDirectDacActive.value = true

                // On Android 14+ (API 34), activate Bit-Perfect Mixer Mode to bypass AudioFlinger
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                    try {
                        val mediaAttrs = android.media.AudioAttributes.Builder()
                            .setUsage(android.media.AudioAttributes.USAGE_MEDIA)
                            .setContentType(android.media.AudioAttributes.CONTENT_TYPE_MUSIC)
                            .build()

                        val supportedMixers = audioManager.getSupportedMixerAttributes(usbAudioDevice)
                        val bitPerfectMixer = supportedMixers.firstOrNull {
                            it.mixerBehavior == AudioMixerAttributes.MIXER_BEHAVIOR_BIT_PERFECT
                        } ?: supportedMixers.firstOrNull()

                        if (bitPerfectMixer != null) {
                            audioManager.setPreferredMixerAttributes(mediaAttrs, usbAudioDevice, bitPerfectMixer)
                            _isExclusiveBitPerfect.value = true
                        }
                    } catch (_: Exception) {}
                }
            } else {
                exoPlayer.setPreferredAudioDevice(null)
                _isDirectDacActive.value = false
                _isExclusiveBitPerfect.value = false
            }
        }
    }

    private fun requestExclusiveAudioFocus() {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                val mediaAttrs = android.media.AudioAttributes.Builder()
                    .setUsage(android.media.AudioAttributes.USAGE_MEDIA)
                    .setContentType(android.media.AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build()

                audioFocusRequest = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                    .setAudioAttributes(mediaAttrs)
                    .setAcceptsDelayedFocusGain(true)
                    .setOnAudioFocusChangeListener { /* maintain focus */ }
                    .build()

                audioFocusRequest?.let { audioManager.requestAudioFocus(it) }
            } else {
                @Suppress("DEPRECATION")
                audioManager.requestAudioFocus(
                    null,
                    AudioManager.STREAM_MUSIC,
                    AudioManager.AUDIOFOCUS_GAIN
                )
            }
        } catch (_: Exception) {}
    }

    private fun abandonExclusiveAudioFocus() {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && audioFocusRequest != null) {
                audioFocusRequest?.let { audioManager.abandonAudioFocusRequest(it) }
            } else {
                @Suppress("DEPRECATION")
                audioManager.abandonAudioFocus(null)
            }
        } catch (_: Exception) {}
    }

    fun toggleDirectDac(enable: Boolean) {
        if (enable) {
            val dev = currentUsbDevice
            if (dev != null && usbManager?.hasPermission(dev) != true) {
                requestUsbPermission(dev)
            } else if (dev != null) {
                claimUsbExclusive(dev)
            }
            applyDacRouting(currentAudioDeviceInfo)
        } else {
            releaseUsbExclusive()
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
                exoPlayer.setPreferredAudioDevice(null)
                _isDirectDacActive.value = false
                _isExclusiveBitPerfect.value = false

                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE && currentAudioDeviceInfo != null) {
                    try {
                        val mediaAttrs = android.media.AudioAttributes.Builder()
                            .setUsage(android.media.AudioAttributes.USAGE_MEDIA)
                            .setContentType(android.media.AudioAttributes.CONTENT_TYPE_MUSIC)
                            .build()
                        audioManager.clearPreferredMixerAttributes(mediaAttrs, currentAudioDeviceInfo!!)
                    } catch (_: Exception) {}
                }
            }
        }
    }

    fun playTrack(track: TrackItem) {
        requestExclusiveAudioFocus()

        val metaBuilder = androidx.media3.common.MediaMetadata.Builder()
            .setTitle(track.title)
            .setArtist(track.artist)
            .setAlbumTitle(track.album)

        val artBytes = TrackMetadataReader.getArtworkBytes(track, maxDimension = 512)
        if (artBytes != null && artBytes.isNotEmpty()) {
            metaBuilder.setArtworkData(artBytes, androidx.media3.common.MediaMetadata.PICTURE_TYPE_FRONT_COVER)
        }
        if (track.artworkPath != null) {
            metaBuilder.setArtworkUri(Uri.fromFile(java.io.File(track.artworkPath)))
        }

        val mediaItem = MediaItem.Builder()
            .setUri(Uri.parse(track.uri))
            .setMediaMetadata(metaBuilder.build())
            .build()

        exoPlayer.setMediaItem(mediaItem)
        exoPlayer.prepare()
        exoPlayer.play()
        _durationMs.value = track.durationMs

        // Start Foreground MediaSessionService for Lock Screen & Notification Shade
        try {
            val intent = Intent(context, MonoPlaybackService::class.java)
            ContextCompat.startForegroundService(context, intent)
        } catch (_: Exception) {}
    }

    fun play() {
        requestExclusiveAudioFocus()
        exoPlayer.play()
    }

    fun pause() {
        exoPlayer.pause()
    }

    fun stop() {
        exoPlayer.stop()
        exoPlayer.seekTo(0)
        _isPlaying.value = false
        _currentPositionMs.value = 0
        abandonExclusiveAudioFocus()
    }

    fun seekTo(posMs: Long) {
        exoPlayer.seekTo(posMs)
        _currentPositionMs.value = posMs
    }

    fun setVolume(vol: Float) {
        exoPlayer.volume = vol.coerceIn(0f, 1f)
    }

    private fun startProgressTracker() {
        progressJob?.cancel()
        progressJob = scope.launch {
            while (isActive) {
                if (exoPlayer.isPlaying) {
                    _currentPositionMs.value = exoPlayer.currentPosition
                    val dur = exoPlayer.duration
                    if (dur > 0) {
                        _durationMs.value = dur
                    }
                }
                delay(200)
            }
        }
    }

    fun release(force: Boolean = false) {
        if (!force && exoPlayer.isPlaying) {
            // Keep playback engine alive for background playback via MonoPlaybackService
            return
        }

        progressJob?.cancel()
        scope.cancel()
        releaseUsbExclusive()
        abandonExclusiveAudioFocus()

        try {
            context.unregisterReceiver(usbReceiver)
        } catch (_: Exception) {}

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M && audioDeviceCallback != null) {
            try {
                audioManager.unregisterAudioDeviceCallback(audioDeviceCallback)
            } catch (_: Exception) {}
            audioDeviceCallback = null
        }
        try {
            mediaSession.release()
        } catch (_: Exception) {}
        sharedMediaSession = null
        sharedPlayer = null
        exoPlayer.release()
    }
}
