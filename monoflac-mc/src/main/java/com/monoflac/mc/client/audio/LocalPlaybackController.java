package com.monoflac.mc.client.audio;

import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.audio.EqualizerDsp;
import com.monoflac.mc.audio.FfmpegBridge;
import com.monoflac.mc.audio.ImaAdpcmCodec;
import com.monoflac.mc.audio.LrcParser;
import com.monoflac.mc.audio.ShuffleQueue;
import com.monoflac.mc.audio.TrackInfo;
import com.monoflac.mc.audio.VolumeCurve;
import com.monoflac.mc.common.ModItems;
import com.monoflac.mc.common.MonoFlacConfig;
import com.monoflac.mc.common.PhoneItem;
import com.monoflac.mc.common.SpeakerBlock;
import com.monoflac.mc.network.AudioChunkC2SPayload;
import com.monoflac.mc.network.AudioStopC2SPayload;
import net.minecraft.client.Minecraft;
import net.minecraft.core.BlockPos;
import net.minecraft.resources.ResourceLocation;
import net.minecraft.sounds.SoundSource;
import net.minecraft.world.entity.player.Inventory;
import net.minecraft.world.entity.player.Player;
import net.minecraft.world.item.ItemStack;
import net.neoforged.fml.loading.FMLPaths;
import net.neoforged.neoforge.network.PacketDistributor;
import org.jetbrains.annotations.Nullable;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.function.Consumer;

/**
 * Thread-safe client singleton controlling local music library scanning, cover art caching,
 * FFmpeg PCM decoding, 10-band EQ, 2D/3D OpenAL playback, synced lyrics tracking, and
 * multiplayer IMA-ADPCM broadcasting.
 */
public final class LocalPlaybackController {

    public enum PlayMode {
        OFF,
        LOOP_ALL,
        REPEAT_ONE
    }

    private static final int LOCAL_SAMPLE_RATE = 48000;
    private static final int NETWORK_SAMPLE_RATE = 32000;
    private static final int CHUNK_MS = 50;
    private static final int LOCAL_CHUNK_FRAMES = (LOCAL_SAMPLE_RATE * CHUNK_MS) / 1000; // 2400 frames = 50 ms
    private static final float SPEAKER_REF_DISTANCE = 4.0f;
    private static final double MAX_SPEAKER_PAIR_DISTANCE_SQ = 64.0 * 64.0;
    private static final int MAX_COVER_CACHE_ENTRIES = 64;

    private static final LocalPlaybackController INSTANCE = new LocalPlaybackController();

    private final OpenAlStreamSource openAlSource = new OpenAlStreamSource();
    private final EqualizerDsp equalizer = new EqualizerDsp();
    private final ShuffleQueue shuffleQueue = new ShuffleQueue();

    private final ExecutorService libraryExecutor = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "monoflac-library-scanner");
        t.setDaemon(true);
        return t;
    });
    private final ExecutorService coverExecutor = Executors.newFixedThreadPool(2, r -> {
        Thread t = new Thread(r, "monoflac-cover-loader");
        t.setDaemon(true);
        return t;
    });
    private final ExecutorService playbackExecutor = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "monoflac-audio-decoder");
        t.setDaemon(true);
        return t;
    });

    private final Map<String, byte[]> coverArtCache = Collections.synchronizedMap(
            new LinkedHashMap<>(32, 0.75f, true) {
                @Override
                protected boolean removeEldestEntry(Map.Entry<String, byte[]> eldest) {
                    return size() > MAX_COVER_CACHE_ENTRIES;
                }
            }
    );
    private final Map<String, List<Consumer<byte[]>>> inFlightCoverCallbacks = new ConcurrentHashMap<>();

    private final AtomicLong playbackGen = new AtomicLong(0L);
    private final AtomicInteger packetSeq = new AtomicInteger(0);
    private final AtomicBoolean scanning = new AtomicBoolean(false);
    private final AtomicBoolean ffmpegProbeInFlight = new AtomicBoolean(false);

    private volatile FfmpegBridge ffmpegBridge;
    private volatile boolean ffmpegAvailable = false;
    private volatile String ffmpegStatusMessage = "Checking FFmpeg...";
    private volatile boolean configLoadedOnce = false;
    private volatile boolean syncedPairedSpeakerOnJoin = false;

    private volatile List<TrackInfo> tracks = List.of();
    private volatile int currentTrackIndex = -1;
    @Nullable
    private volatile TrackInfo currentTrack = null;
    private volatile List<LrcParser.LyricLine> currentLyrics = List.of();

    private volatile PlayMode playMode = PlayMode.LOOP_ALL;
    private volatile boolean shuffle = false;
    private volatile double volume = 0.8;
    private volatile float cachedMcGain = 1.0f;
    private volatile boolean speakerMode = false;
    private volatile String eqPreset = "Flat";

    @Nullable
    private volatile BlockPos pairedSpeakerPos = null;
    @Nullable
    private volatile ResourceLocation pairedSpeakerDimension = null;
    private volatile boolean activeSpeakerBlockInRange = false;

    private volatile boolean playing = false;
    private volatile boolean paused = false;
    private volatile boolean pendingSeekWhilePaused = false;

    private final Object positionLock = new Object();
    private volatile double seekOriginSec = 0.0;
    private volatile double decodedSec = 0.0;
    private double lastReportedPosSec = 0.0;
    private volatile double pausedPositionSec = 0.0;

    private volatile String statusMessage = "";
    private final AtomicInteger consecutiveDecodeFailures = new AtomicInteger(0);
    private final Object streamLock = new Object();
    @Nullable
    private FfmpegBridge.PcmStream activePcmStream = null;
    // Accessed strictly on the Minecraft client thread via mc.execute(...) to enforce FIFO ordering with packets.
    private boolean broadcastActiveOnClientThread = false;

    private LocalPlaybackController() {
        this.ffmpegBridge = createFfmpegBridgeSafe();
        boolean pathsFound = this.ffmpegBridge.getFfmpegPath().isPresent()
                && this.ffmpegBridge.getFfprobePath().isPresent();
        this.ffmpegAvailable = pathsFound;
        this.ffmpegStatusMessage = pathsFound
                ? "Checking FFmpeg..."
                : "FFmpeg/FFprobe not found. Install FFmpeg or configure its path.";
        probeFfmpegAsync();
    }

    public static LocalPlaybackController getInstance() {
        return INSTANCE;
    }

    /**
     * Synchronizes volume, speaker mode, and equalizer settings from {@link MonoFlacConfig.CLIENT}
     * once the client config spec is loaded (non-blocking: FFmpeg verification runs asynchronously).
     */
    public synchronized void ensureConfigSynced() {
        if (configLoadedOnce || !MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            return;
        }
        configLoadedOnce = true;
        this.volume = clamp01(MonoFlacConfig.CLIENT.volume.get());
        this.speakerMode = MonoFlacConfig.CLIENT.speakerMode.get();
        this.eqPreset = MonoFlacConfig.CLIENT.eqPreset.get();
        this.equalizer.setEnabled(MonoFlacConfig.CLIENT.eqEnabled.get());
        if (this.eqPreset != null && !this.eqPreset.isBlank()) {
            this.equalizer.applyPreset(this.eqPreset);
        }
        probeFfmpegAsync();
        updateLocalOpenAlGain(Minecraft.getInstance());
    }

    // -------------------------------------------------------------------------
    // Library & Cover Art
    // -------------------------------------------------------------------------

    public void refreshLibraryAsync() {
        ensureConfigSynced();
        if (!scanning.compareAndSet(false, true)) {
            return;
        }
        statusMessage = "Scanning music library...";

        libraryExecutor.submit(() -> {
            try {
                rebuildFfmpegBridgeBlocking();
                Path musicDir = MonoFlacConfig.resolveMusicFolder();
                String configured = MonoFlacConfig.CLIENT_SPEC.isLoaded()
                        ? MonoFlacConfig.CLIENT.musicFolderPath.get()
                        : "";
                if ((configured == null || configured.isBlank()) && !Files.exists(musicDir)) {
                    try {
                        Files.createDirectories(musicDir);
                    } catch (IOException e) {
                        MonoFlacMod.LOGGER.warn("Could not create default music folder {}", musicDir, e);
                    }
                }

                List<Path> files = FfmpegBridge.scanAudioFiles(musicDir);
                FfmpegBridge bridge = this.ffmpegBridge;
                List<TrackInfo> probed = new ArrayList<>(files.size());
                for (Path file : files) {
                    probed.add(bridge.probeTrack(file));
                }

                List<TrackInfo> immutable = List.copyOf(probed);
                TrackInfo cur = this.currentTrack;
                int newIdx = -1;
                if (cur != null) {
                    for (int i = 0; i < immutable.size(); i++) {
                        if (immutable.get(i).path().equals(cur.path())) {
                            newIdx = i;
                            break;
                        }
                    }
                }

                this.tracks = immutable;
                this.currentTrackIndex = newIdx;
                this.shuffleQueue.reset(immutable.size(), newIdx);

                if (!ffmpegAvailable) {
                    statusMessage = ffmpegStatusMessage;
                } else if (immutable.isEmpty()) {
                    statusMessage = "No audio files in " + musicDir;
                } else {
                    statusMessage = immutable.size() + " tracks loaded";
                }
            } catch (Exception e) {
                MonoFlacMod.LOGGER.error("Failed to refresh music library", e);
                statusMessage = "Scan error: " + e.getMessage();
            } finally {
                scanning.set(false);
            }
        });
    }

    public List<TrackInfo> getTracks() {
        return tracks;
    }

    public boolean isScanning() {
        return scanning.get();
    }

    public Path getMusicFolder() {
        return MonoFlacConfig.resolveMusicFolder();
    }

    public boolean isFfmpegAvailable() {
        return ffmpegAvailable;
    }

    public String getFfmpegStatusMessage() {
        return ffmpegStatusMessage;
    }

    public String getStatusMessage() {
        return statusMessage;
    }

    @Nullable
    public byte[] getCachedCoverArt(String trackPath) {
        if (trackPath == null || trackPath.isEmpty()) {
            return null;
        }
        return coverArtCache.get(trackPath);
    }

    /**
     * Asynchronously extracts (or returns cached) PNG cover art for {@code track}.
     * Callbacks are delivered on the Minecraft client thread when resolved asynchronously.
     */
    public void requestCoverArt(@Nullable TrackInfo track, @Nullable Consumer<byte[]> callback) {
        if (track == null || track.path().isEmpty() || callback == null) {
            return;
        }
        String key = track.path();
        byte[] cached = coverArtCache.get(key);
        if (cached != null) {
            callback.accept(cached);
            return;
        }

        boolean shouldStartTask = false;
        synchronized (inFlightCoverCallbacks) {
            List<Consumer<byte[]>> waiters = inFlightCoverCallbacks.get(key);
            if (waiters == null) {
                waiters = new ArrayList<>();
                waiters.add(callback);
                inFlightCoverCallbacks.put(key, waiters);
                shouldStartTask = true;
            } else {
                waiters.add(callback);
            }
        }

        if (!shouldStartTask) {
            return;
        }

        coverExecutor.submit(() -> {
            byte[] png = new byte[0];
            try {
                FfmpegBridge bridge = this.ffmpegBridge;
                if (bridge != null) {
                    png = bridge.extractCoverArtPng(Path.of(key), 256);
                }
            } catch (Exception e) {
                MonoFlacMod.LOGGER.debug("Cover art extraction failed for {}", key, e);
            }
            if (png == null) {
                png = new byte[0];
            }
            coverArtCache.put(key, png);

            List<Consumer<byte[]>> callbacks;
            synchronized (inFlightCoverCallbacks) {
                callbacks = inFlightCoverCallbacks.remove(key);
            }
            if (callbacks != null && !callbacks.isEmpty()) {
                byte[] finalPng = png;
                Minecraft mc = Minecraft.getInstance();
                if (mc != null) {
                    mc.execute(() -> {
                        for (Consumer<byte[]> cb : callbacks) {
                            cb.accept(finalPng);
                        }
                    });
                } else {
                    for (Consumer<byte[]> cb : callbacks) {
                        cb.accept(finalPng);
                    }
                }
            }
        });
    }

    // -------------------------------------------------------------------------
    // Playback Controls
    // -------------------------------------------------------------------------

    public void playTrack(int index) {
        playTrack(index, 0.0);
    }

    public void playTrack(TrackInfo track) {
        if (track == null) {
            return;
        }
        List<TrackInfo> snapshot = this.tracks;
        for (int i = 0; i < snapshot.size(); i++) {
            if (snapshot.get(i).path().equals(track.path())) {
                playTrack(i, 0.0);
                return;
            }
        }
        startPlaybackInternal(-1, track, 0.0, true, true);
    }

    public void playTrack(int index, double startSec) {
        ensureConfigSynced();
        List<TrackInfo> snapshot = this.tracks;
        if (index < 0 || index >= snapshot.size()) {
            return;
        }
        TrackInfo track = snapshot.get(index);
        if (shuffle) {
            shuffleQueue.setCurrent(index, snapshot.size());
        }
        consecutiveDecodeFailures.set(0);
        startPlaybackInternal(index, track, startSec, true, true);
    }

    public void togglePlayPause() {
        ensureConfigSynced();
        if (playing && !paused) {
            pause();
        } else if (paused && currentTrack != null) {
            resume();
        } else if (currentTrack != null) {
            startPlaybackInternal(currentTrackIndex, currentTrack, 0.0, false, true);
        } else if (!tracks.isEmpty()) {
            int idx = shuffle ? shuffleQueue.next(tracks.size()) : 0;
            if (idx >= 0) {
                playTrack(idx, 0.0);
            }
        }
    }

    public void pause() {
        if (!playing || paused) {
            return;
        }
        pausedPositionSec = getPositionSec();
        paused = true;
        playing = false;
        openAlSource.pause();
        sendStopToServerIfBroadcasting(activeSpeakerBlockInRange, pairedSpeakerPos);
    }

    public void resume() {
        if (!paused || currentTrack == null) {
            return;
        }
        if (pendingSeekWhilePaused) {
            pendingSeekWhilePaused = false;
            startPlaybackInternal(currentTrackIndex, currentTrack, pausedPositionSec, false, false);
            return;
        }
        paused = false;
        playing = true;
        openAlSource.resume();
    }

    public void stop() {
        playbackGen.incrementAndGet();
        closeActivePcmStream();
        playing = false;
        paused = false;
        pendingSeekWhilePaused = false;
        resetPositionTracking(0.0);
        openAlSource.flush();
        sendStopToServerIfBroadcasting(activeSpeakerBlockInRange, pairedSpeakerPos);
    }

    public void nextTrack() {
        ensureConfigSynced();
        List<TrackInfo> snapshot = this.tracks;
        if (snapshot.isEmpty()) {
            return;
        }
        int nextIdx;
        if (shuffle) {
            nextIdx = shuffleQueue.next(snapshot.size());
        } else {
            nextIdx = (currentTrackIndex + 1) % snapshot.size();
        }
        if (nextIdx >= 0 && nextIdx < snapshot.size()) {
            consecutiveDecodeFailures.set(0);
            startPlaybackInternal(nextIdx, snapshot.get(nextIdx), 0.0, true, true);
        }
    }

    public void previousTrack() {
        ensureConfigSynced();
        List<TrackInfo> snapshot = this.tracks;
        if (snapshot.isEmpty()) {
            return;
        }
        if (currentTrack != null && getPositionSec() > 3.0) {
            seekTo(0.0);
            return;
        }
        int prevIdx = -1;
        if (shuffle) {
            prevIdx = shuffleQueue.previous();
        }
        if (prevIdx < 0 || prevIdx >= snapshot.size()) {
            if (currentTrackIndex <= 0) {
                prevIdx = snapshot.size() - 1;
            } else {
                prevIdx = currentTrackIndex - 1;
            }
            if (shuffle) {
                shuffleQueue.setCurrent(prevIdx, snapshot.size());
            }
        }
        consecutiveDecodeFailures.set(0);
        startPlaybackInternal(prevIdx, snapshot.get(prevIdx), 0.0, true, true);
    }

    public void seekTo(double seconds) {
        TrackInfo track = this.currentTrack;
        if (track == null) {
            return;
        }
        double clamped = Double.isFinite(seconds) ? Math.max(0.0, seconds) : 0.0;
        if (track.duration() > 0.0) {
            clamped = Math.min(clamped, Math.max(0.0, track.duration() - 0.1));
        }

        if (paused) {
            resetPositionTracking(clamped);
            pendingSeekWhilePaused = true;
            return;
        }
        startPlaybackInternal(currentTrackIndex, track, clamped, false, false);
    }

    // -------------------------------------------------------------------------
    // State Queries
    // -------------------------------------------------------------------------

    public boolean isPlaying() {
        return playing && !paused;
    }

    public boolean isPaused() {
        return paused;
    }

    public boolean hasActiveTrack() {
        return currentTrack != null;
    }

    @Nullable
    public TrackInfo getCurrentTrack() {
        return currentTrack;
    }

    public int getCurrentTrackIndex() {
        return currentTrackIndex;
    }

    public double getDurationSec() {
        TrackInfo track = this.currentTrack;
        return track != null ? track.duration() : 0.0;
    }

    /**
     * Latency-compensated playback position in seconds (monotonic except after seek or track change).
     */
    public double getPositionSec() {
        TrackInfo track = this.currentTrack;
        if (track == null) {
            return 0.0;
        }
        if (paused) {
            return pausedPositionSec;
        }
        synchronized (positionLock) {
            if (!playing) {
                return lastReportedPosSec;
            }
            double raw = computeRawPositionSec(track);
            double mono = Math.max(lastReportedPosSec, raw);
            lastReportedPosSec = mono;
            return mono;
        }
    }

    public List<LrcParser.LyricLine> getCurrentLyrics() {
        return currentLyrics;
    }

    public int getActiveLyricIndex() {
        return LrcParser.findActiveLineIndex(currentLyrics, getPositionSec());
    }

    public String getActiveLyricText() {
        return getActiveLyricTextAt(getPositionSec());
    }

    // -------------------------------------------------------------------------
    // PlayMode, Shuffle, Volume, Speaker Mode, Paired Speaker, Equalizer
    // -------------------------------------------------------------------------

    public PlayMode getPlayMode() {
        return playMode;
    }

    public void setPlayMode(PlayMode mode) {
        this.playMode = mode == null ? PlayMode.OFF : mode;
    }

    public PlayMode cyclePlayMode() {
        PlayMode next = switch (this.playMode) {
            case OFF -> PlayMode.LOOP_ALL;
            case LOOP_ALL -> PlayMode.REPEAT_ONE;
            case REPEAT_ONE -> PlayMode.OFF;
        };
        this.playMode = next;
        return next;
    }

    public boolean isShuffle() {
        return shuffle;
    }

    public void setShuffle(boolean shuffle) {
        this.shuffle = shuffle;
        if (shuffle) {
            shuffleQueue.reset(tracks.size(), currentTrackIndex);
        }
    }

    public boolean toggleShuffle() {
        setShuffle(!this.shuffle);
        return this.shuffle;
    }

    public double getVolume() {
        ensureConfigSynced();
        return volume;
    }

    public void setVolume(double volume) {
        ensureConfigSynced();
        double clamped = clamp01(volume);
        this.volume = clamped;
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            MonoFlacConfig.CLIENT.volume.set(clamped);
        }
        updateLocalOpenAlGain(Minecraft.getInstance());
    }

    public boolean isSpeakerMode() {
        ensureConfigSynced();
        return speakerMode;
    }

    public void setSpeakerMode(boolean enabled) {
        ensureConfigSynced();
        if (this.speakerMode == enabled) {
            return;
        }
        this.speakerMode = enabled;
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            MonoFlacConfig.CLIENT.speakerMode.set(enabled);
        }
        if (!enabled) {
            sendStopToServerIfBroadcasting(activeSpeakerBlockInRange, pairedSpeakerPos);
        }

        // Seamlessly switch channel layout (2D stereo <-> 3D mono) if currently playing or paused
        TrackInfo track = this.currentTrack;
        if (track != null) {
            double pos = getPositionSec();
            if (playing && !paused) {
                startPlaybackInternal(currentTrackIndex, track, pos, false, false);
            } else if (paused) {
                pendingSeekWhilePaused = true;
                pausedPositionSec = pos;
            }
        }
    }

    public boolean toggleSpeakerMode() {
        setSpeakerMode(!isSpeakerMode());
        return this.speakerMode;
    }

    @Nullable
    public BlockPos getPairedSpeakerPos() {
        return pairedSpeakerPos;
    }

    @Nullable
    public ResourceLocation getPairedSpeakerDimension() {
        return pairedSpeakerDimension;
    }

    public void setPairedSpeaker(@Nullable BlockPos pos) {
        Minecraft mc = Minecraft.getInstance();
        ResourceLocation dim = (pos != null && mc != null && mc.level != null)
                ? mc.level.dimension().location()
                : null;
        setPairedSpeaker(pos, dim);
    }

    public void setPairedSpeaker(@Nullable BlockPos pos, @Nullable ResourceLocation dimensionId) {
        BlockPos oldPos = this.pairedSpeakerPos;
        BlockPos newPos = pos == null ? null : pos.immutable();
        this.pairedSpeakerPos = newPos;
        this.pairedSpeakerDimension = newPos == null ? null : dimensionId;
        this.syncedPairedSpeakerOnJoin = true;

        if (oldPos != null && !oldPos.equals(newPos)) {
            sendStopToServerIfBroadcasting(true, oldPos);
        }
        if (newPos != null) {
            statusMessage = "Paired speaker at " + newPos.getX() + ", " + newPos.getY() + ", " + newPos.getZ();
        } else if (oldPos != null) {
            statusMessage = "Speaker unpaired";
        }
        schedule3DSourcePositionUpdate();
    }

    public EqualizerDsp getEqualizer() {
        ensureConfigSynced();
        return equalizer;
    }

    public boolean isEqEnabled() {
        ensureConfigSynced();
        return equalizer.getState().enabled();
    }

    public void setEqEnabled(boolean enabled) {
        ensureConfigSynced();
        equalizer.setEnabled(enabled);
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            MonoFlacConfig.CLIENT.eqEnabled.set(enabled);
        }
    }

    public String getEqPreset() {
        ensureConfigSynced();
        return eqPreset;
    }

    public boolean applyEqPreset(String presetName) {
        ensureConfigSynced();
        boolean ok = equalizer.applyPreset(presetName);
        if (ok) {
            this.eqPreset = presetName;
            if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
                MonoFlacConfig.CLIENT.eqPreset.set(presetName);
            }
        }
        return ok;
    }

    public void setEqBandGain(int band, double gainDb) {
        ensureConfigSynced();
        equalizer.setBandGain(band, gainDb);
        this.eqPreset = "Custom";
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            MonoFlacConfig.CLIENT.eqPreset.set("Custom");
        }
    }

    public void setEqPreamp(double preampDb) {
        ensureConfigSynced();
        equalizer.setPreamp(preampDb);
    }

    public void resetEq() {
        ensureConfigSynced();
        equalizer.reset();
        this.eqPreset = "Flat";
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            MonoFlacConfig.CLIENT.eqPreset.set("Flat");
        }
    }

    // -------------------------------------------------------------------------
    // Client Lifecycle & Tick Integration
    // -------------------------------------------------------------------------

    public void tickClient(Minecraft mc) {
        if (mc == null) {
            return;
        }
        ensureConfigSynced();
        RemoteAudioManager.getInstance().tick(mc);

        if (mc.player != null && mc.level != null && !syncedPairedSpeakerOnJoin) {
            syncedPairedSpeakerOnJoin = true;
            syncPairedSpeakerFromInventory(mc.player);
        }

        updateLocalOpenAlGain(mc);
        if (speakerMode) {
            update3DSourcePositionOnClientThread(mc);
        }
    }

    public void onDisconnect() {
        playbackGen.incrementAndGet();
        closeActivePcmStream();
        playing = false;
        paused = false;
        pendingSeekWhilePaused = false;
        resetPositionTracking(0.0);
        pairedSpeakerPos = null;
        pairedSpeakerDimension = null;
        activeSpeakerBlockInRange = false;
        syncedPairedSpeakerOnJoin = false;
        broadcastActiveOnClientThread = false;
        openAlSource.close();
        RemoteAudioManager.getInstance().clearAll();
    }

    // -------------------------------------------------------------------------
    // Internal Playback Worker
    // -------------------------------------------------------------------------

    private void startPlaybackInternal(
            int index,
            TrackInfo track,
            double startSec,
            boolean reloadLyrics,
            boolean resetFailures
    ) {
        if (track == null) {
            return;
        }
        if (resetFailures) {
            consecutiveDecodeFailures.set(0);
        }

        long gen = playbackGen.incrementAndGet();
        closeActivePcmStream();

        this.currentTrackIndex = index;
        this.currentTrack = track;
        if (reloadLyrics) {
            this.currentLyrics = LrcParser.loadLyricsForAudioFile(Path.of(track.path()), track.embeddedLyrics());
        }

        double clampedStart = Double.isFinite(startSec) ? Math.max(0.0, startSec) : 0.0;
        resetPositionTracking(clampedStart);
        this.pendingSeekWhilePaused = false;
        this.paused = false;
        this.playing = true;
        this.statusMessage = "Playing: " + track.title();

        boolean use3DSpeaker = this.speakerMode;
        int channels = use3DSpeaker ? 1 : 2;

        playbackExecutor.submit(() -> runPlaybackWorker(gen, track, clampedStart, channels, use3DSpeaker));
    }

    private void runPlaybackWorker(
            long gen,
            TrackInfo track,
            double startSec,
            int channels,
            boolean use3DSpeaker
    ) {
        if (playbackGen.get() != gen) {
            return;
        }

        if (!ffmpegAvailable) {
            rebuildFfmpegBridgeBlocking();
            if (playbackGen.get() != gen) {
                return;
            }
            if (!ffmpegAvailable) {
                playing = false;
                paused = false;
                statusMessage = ffmpegStatusMessage;
                return;
            }
        }

        openAlSource.flush();
        if (use3DSpeaker) {
            openAlSource.configure3DMono(SPEAKER_REF_DISTANCE, getEffectiveMaxStreamDistance());
            schedule3DSourcePositionUpdate();
        } else {
            openAlSource.configure2DStereo();
        }
        openAlSource.setGain(VolumeCurve.toLinearGain(this.volume) * this.cachedMcGain);
        equalizer.resetFilterState();

        FfmpegBridge bridge = this.ffmpegBridge;
        FfmpegBridge.PcmStream stream;
        try {
            stream = bridge.openPcmStream(Path.of(track.path()), startSec, LOCAL_SAMPLE_RATE, channels);
        } catch (Exception e) {
            MonoFlacMod.LOGGER.warn("Failed to open FFmpeg stream for {}: {}", track.path(), e.getMessage());
            handleDecodeFailure(gen, track);
            return;
        }

        synchronized (streamLock) {
            if (playbackGen.get() != gen) {
                stream.close();
                return;
            }
            activePcmStream = stream;
        }

        final int frameBytes = channels * 2;
        final int chunkBytes = LOCAL_CHUNK_FRAMES * frameBytes;
        byte[] pcmBuf = new byte[chunkBytes];
        boolean producedAnyAudio = false;

        try {
            while (playbackGen.get() == gen) {
                if (paused) {
                    Thread.sleep(20L);
                    continue;
                }

                // Backpressure: wait until OpenAL has at least one free buffer slot
                while (playbackGen.get() == gen && !paused && openAlSource.getFreeBufferCount() == 0) {
                    Thread.sleep(10L);
                }
                if (playbackGen.get() != gen) {
                    break;
                }
                if (paused) {
                    continue;
                }

                int bytesRead = stream.readFully(pcmBuf, 0, chunkBytes);
                if (bytesRead <= 0) {
                    break;
                }
                int validBytes = bytesRead - (bytesRead % frameBytes);
                if (validBytes <= 0) {
                    break;
                }
                producedAnyAudio = true;

                equalizer.processS16LeBytes(pcmBuf, 0, validBytes, LOCAL_SAMPLE_RATE, channels);

                while (playbackGen.get() == gen && !paused) {
                    if (openAlSource.queuePcm(pcmBuf, 0, validBytes, LOCAL_SAMPLE_RATE, channels)) {
                        break;
                    }
                    Thread.sleep(10L);
                }
                if (playbackGen.get() != gen) {
                    break;
                }

                decodedSec += (double) (validBytes / frameBytes) / (double) LOCAL_SAMPLE_RATE;

                if (use3DSpeaker && this.speakerMode && playbackGen.get() == gen && !paused) {
                    broadcastChunkIfConnected(gen, track, pcmBuf, validBytes, channels);
                }
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return;
        } catch (IOException e) {
            if (playbackGen.get() == gen) {
                MonoFlacMod.LOGGER.warn("PCM decode error on {}: {}", track.path(), e.getMessage());
            }
        } finally {
            synchronized (streamLock) {
                if (activePcmStream == stream) {
                    activePcmStream = null;
                }
            }
            stream.close();
        }

        if (playbackGen.get() != gen) {
            return;
        }

        if (!producedAnyAudio) {
            handleDecodeFailure(gen, track);
            return;
        }

        consecutiveDecodeFailures.set(0);

        // Let remaining OpenAL buffers drain naturally before advancing
        try {
            while (playbackGen.get() == gen) {
                if (paused) {
                    Thread.sleep(20L);
                    continue;
                }
                if (openAlSource.getQueuedSeconds() <= 0.015 && !openAlSource.isPlaying()) {
                    break;
                }
                Thread.sleep(20L);
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return;
        }

        if (playbackGen.get() != gen) {
            return;
        }

        handleNaturalEndOfStream(gen, track);
    }

    private void broadcastChunkIfConnected(
            long gen,
            TrackInfo track,
            byte[] pcmBuf,
            int validBytes,
            int channels
    ) {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null) {
            return;
        }

        short[] mono32k = ImaAdpcmCodec.resampleAndDownmixToMono(
                pcmBuf, 0, validBytes, LOCAL_SAMPLE_RATE, channels, NETWORK_SAMPLE_RATE);
        if (mono32k.length == 0) {
            return;
        }
        byte[] adpcm = ImaAdpcmCodec.encodeFrame(mono32k);
        if (adpcm.length < ImaAdpcmCodec.HEADER_BYTES || adpcm.length > AudioChunkC2SPayload.MAX_ADPCM_BYTES) {
            return;
        }

        BlockPos paired = this.pairedSpeakerPos;
        boolean useSpeakerBlock = this.activeSpeakerBlockInRange && paired != null;
        BlockPos speakerPos = useSpeakerBlock ? paired : BlockPos.ZERO;
        String activeLyric = getActiveLyricTextAt(computeRawPositionSec(track));

        AudioChunkC2SPayload payload = new AudioChunkC2SPayload(
                packetSeq.incrementAndGet(),
                NETWORK_SAMPLE_RATE,
                mono32k.length,
                useSpeakerBlock,
                speakerPos,
                track.title(),
                track.artist(),
                activeLyric,
                adpcm
        );

        mc.execute(() -> {
            if (playbackGen.get() == gen && !paused && speakerMode && mc.getConnection() != null) {
                broadcastActiveOnClientThread = true;
                PacketDistributor.sendToServer(payload);
            }
        });
    }

    private void sendStopToServerIfBroadcasting(boolean useSpeakerBlock, @Nullable BlockPos speakerPos) {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null) {
            return;
        }
        AudioStopC2SPayload stopPayload = new AudioStopC2SPayload(
                useSpeakerBlock && speakerPos != null,
                speakerPos == null ? BlockPos.ZERO : speakerPos
        );
        mc.execute(() -> {
            if (broadcastActiveOnClientThread) {
                broadcastActiveOnClientThread = false;
                if (mc.getConnection() != null) {
                    PacketDistributor.sendToServer(stopPayload);
                }
            }
        });
    }

    private void handleDecodeFailure(long gen, TrackInfo failedTrack) {
        if (playbackGen.get() != gen) {
            return;
        }
        List<TrackInfo> snapshot = this.tracks;
        int failures = consecutiveDecodeFailures.incrementAndGet();
        if (snapshot.size() > 1 && failures <= snapshot.size() - 1) {
            int nextIdx = shuffle
                    ? shuffleQueue.next(snapshot.size())
                    : (currentTrackIndex + 1) % snapshot.size();
            if (nextIdx >= 0 && nextIdx < snapshot.size()) {
                statusMessage = "Skipped unreadable file: " + failedTrack.title();
                startPlaybackInternal(nextIdx, snapshot.get(nextIdx), 0.0, true, false);
                return;
            }
        }
        playing = false;
        paused = false;
        statusMessage = "Unable to play: " + failedTrack.title();
        sendStopToServerIfBroadcasting(activeSpeakerBlockInRange, pairedSpeakerPos);
    }

    private void handleNaturalEndOfStream(long gen, TrackInfo finishedTrack) {
        if (playbackGen.get() != gen) {
            return;
        }
        List<TrackInfo> snapshot = this.tracks;
        PlayMode mode = this.playMode;

        if (mode == PlayMode.REPEAT_ONE) {
            startPlaybackInternal(currentTrackIndex, finishedTrack, 0.0, false, true);
            return;
        }

        if (snapshot.isEmpty()) {
            finishStoppedState();
            return;
        }

        if (mode == PlayMode.LOOP_ALL) {
            int nextIdx = shuffle
                    ? shuffleQueue.next(snapshot.size())
                    : (currentTrackIndex + 1) % snapshot.size();
            if (nextIdx >= 0 && nextIdx < snapshot.size()) {
                startPlaybackInternal(nextIdx, snapshot.get(nextIdx), 0.0, true, true);
                return;
            }
        } else {
            // PlayMode.OFF: play forward sequentially or stop at end of list
            int nextIdx = currentTrackIndex + 1;
            if (!shuffle && nextIdx >= 0 && nextIdx < snapshot.size()) {
                startPlaybackInternal(nextIdx, snapshot.get(nextIdx), 0.0, true, true);
                return;
            }
        }

        finishStoppedState();
    }

    private void finishStoppedState() {
        playing = false;
        paused = false;
        sendStopToServerIfBroadcasting(activeSpeakerBlockInRange, pairedSpeakerPos);
    }

    private void closeActivePcmStream() {
        FfmpegBridge.PcmStream toClose;
        synchronized (streamLock) {
            toClose = activePcmStream;
            activePcmStream = null;
        }
        if (toClose != null) {
            toClose.close();
        }
    }

    private void resetPositionTracking(double sec) {
        synchronized (positionLock) {
            this.seekOriginSec = sec;
            this.decodedSec = sec;
            this.lastReportedPosSec = sec;
            this.pausedPositionSec = sec;
        }
    }

    private double computeRawPositionSec(@Nullable TrackInfo track) {
        double raw = Math.max(seekOriginSec, decodedSec - openAlSource.getQueuedSeconds());
        if (track != null && track.duration() > 0.0) {
            raw = Math.min(raw, track.duration());
        }
        return raw;
    }

    private String getActiveLyricTextAt(double posSec) {
        List<LrcParser.LyricLine> lines = this.currentLyrics;
        int idx = LrcParser.findActiveLineIndex(lines, posSec);
        if (idx >= 0 && idx < lines.size()) {
            return lines.get(idx).text();
        }
        return "";
    }

    private void updateLocalOpenAlGain(@Nullable Minecraft mc) {
        float linear = VolumeCurve.toLinearGain(this.volume);
        float mcGain = this.cachedMcGain;
        if (mc != null && mc.options != null) {
            mcGain = mc.options.getSoundSourceVolume(SoundSource.MASTER)
                    * mc.options.getSoundSourceVolume(SoundSource.RECORDS);
            this.cachedMcGain = mcGain;
        }
        openAlSource.setGain(linear * mcGain);
    }

    private void schedule3DSourcePositionUpdate() {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null) {
            return;
        }
        if (mc.isSameThread()) {
            update3DSourcePositionOnClientThread(mc);
        } else {
            mc.execute(() -> update3DSourcePositionOnClientThread(mc));
        }
    }

    private void update3DSourcePositionOnClientThread(@Nullable Minecraft mc) {
        if (mc == null || mc.player == null || mc.level == null) {
            activeSpeakerBlockInRange = false;
            return;
        }
        BlockPos pos = this.pairedSpeakerPos;
        ResourceLocation pairedDim = this.pairedSpeakerDimension;
        ResourceLocation currentDim = mc.level.dimension().location();
        boolean sameDimension = pairedDim == null || pairedDim.equals(currentDim);

        if (pos != null && sameDimension && mc.level.isLoaded(pos)
                && mc.level.getBlockState(pos).getBlock() instanceof SpeakerBlock) {
            double sx = pos.getX() + 0.5;
            double sy = pos.getY() + 0.5;
            double sz = pos.getZ() + 0.5;
            double dx = sx - mc.player.getX();
            double dy = sy - mc.player.getY();
            double dz = sz - mc.player.getZ();
            if (dx * dx + dy * dy + dz * dz <= MAX_SPEAKER_PAIR_DISTANCE_SQ) {
                activeSpeakerBlockInRange = true;
                openAlSource.update3DPosition(sx, sy, sz);
                return;
            }
        }
        activeSpeakerBlockInRange = false;
        openAlSource.update3DPosition(mc.player.getX(), mc.player.getEyeY(), mc.player.getZ());
    }

    private void syncPairedSpeakerFromInventory(Player player) {
        if (this.pairedSpeakerPos != null || player == null) {
            return;
        }
        ResourceLocation currentDim = player.level().dimension().location();
        Inventory inv = player.getInventory();
        for (ItemStack stack : inv.items) {
            if (trySyncPairedSpeakerFromStack(stack, currentDim)) {
                return;
            }
        }
        for (ItemStack stack : inv.offhand) {
            if (trySyncPairedSpeakerFromStack(stack, currentDim)) {
                return;
            }
        }
    }

    private boolean trySyncPairedSpeakerFromStack(ItemStack stack, ResourceLocation currentDim) {
        if (!stack.is(ModItems.PHONE.get())) {
            return false;
        }
        Optional<BlockPos> posOpt = PhoneItem.getPairedSpeakerPos(stack);
        if (posOpt.isEmpty()) {
            return false;
        }
        Optional<ResourceLocation> dimOpt = PhoneItem.getPairedSpeakerDimension(stack);
        if (dimOpt.isPresent() && !dimOpt.get().equals(currentDim)) {
            return false;
        }
        this.pairedSpeakerPos = posOpt.get().immutable();
        this.pairedSpeakerDimension = dimOpt.orElse(currentDim);
        return true;
    }

    private float getEffectiveMaxStreamDistance() {
        if (MonoFlacConfig.SERVER_SPEC.isLoaded()) {
            return MonoFlacConfig.SERVER.maxStreamDistance.get().floatValue();
        }
        return 32.0f;
    }

    private void probeFfmpegAsync() {
        if (!ffmpegProbeInFlight.compareAndSet(false, true)) {
            return;
        }
        libraryExecutor.submit(() -> {
            try {
                rebuildFfmpegBridgeBlocking();
            } finally {
                ffmpegProbeInFlight.set(false);
            }
        });
    }

    private void rebuildFfmpegBridgeBlocking() {
        FfmpegBridge bridge = createFfmpegBridgeSafe();
        FfmpegBridge.AvailabilityStatus status = bridge.checkAvailability();
        this.ffmpegBridge = bridge;
        this.ffmpegAvailable = status.available();
        this.ffmpegStatusMessage = status.message();
    }

    private static FfmpegBridge createFfmpegBridgeSafe() {
        Path configDir = null;
        String ffmpegPath = "";
        String ffprobePath = "";
        try {
            configDir = FMLPaths.CONFIGDIR.get().resolve("monoflac");
        } catch (Throwable ignored) {
        }
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            ffmpegPath = MonoFlacConfig.CLIENT.ffmpegPath.get();
            ffprobePath = MonoFlacConfig.CLIENT.ffprobePath.get();
        }
        return new FfmpegBridge(configDir, ffmpegPath, ffprobePath);
    }

    private static double clamp01(double v) {
        if (!Double.isFinite(v)) {
            return 0.0;
        }
        return Math.max(0.0, Math.min(1.0, v));
    }
}
