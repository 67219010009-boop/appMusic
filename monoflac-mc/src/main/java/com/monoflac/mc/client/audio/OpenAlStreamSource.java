package com.monoflac.mc.client.audio;

import org.lwjgl.openal.AL10;
import org.lwjgl.openal.AL11;
import org.lwjgl.openal.ALC10;
import org.lwjgl.system.MemoryUtil;

import java.nio.ByteBuffer;
import java.util.ArrayDeque;
import java.util.Deque;

/**
 * Thread-safe LWJGL OpenAL streaming audio source supporting both 2D stereo (Headphones)
 * and 3D mono spatialized playback (Speaker / multiplayer remote streams).
 *
 * <p>Uses a pool of 8 OpenAL buffers, always guards every AL call with an active context check
 * ({@code ALC10.alcGetCurrentContext() != 0L}), and recovers transparently if Minecraft recreates
 * its OpenAL context (e.g. F3+T resource reload or audio device switch).
 */
public final class OpenAlStreamSource implements AutoCloseable {

    public static final int BUFFER_COUNT = 8;

    private record QueuedBuffer(int bufferId, int byteSize, int sampleRate, int channels) {
        double durationSeconds() {
            int bytesPerSec = sampleRate * channels * 2;
            return bytesPerSec > 0 ? (double) byteSize / (double) bytesPerSec : 0.0;
        }
    }

    private long createdContext = 0L;
    private boolean initialized = false;
    private int sourceId = 0;
    private final int[] allBuffers = new int[BUFFER_COUNT];
    private final Deque<Integer> freeBuffers = new ArrayDeque<>(BUFFER_COUNT);
    private final Deque<QueuedBuffer> queuedBuffers = new ArrayDeque<>(BUFFER_COUNT);

    private boolean is3D = false;
    private float refDistance = 4.0f;
    private float maxDistance = 32.0f;
    private double posX = 0.0;
    private double posY = 0.0;
    private double posZ = 0.0;
    private float gain = 1.0f;
    private boolean paused = false;

    public synchronized void configure2DStereo() {
        this.is3D = false;
        if (ensureContextReadyLocked(false)) {
            applyModeLocked();
        }
    }

    public synchronized void configure3DMono(float refDist, float maxDist) {
        this.is3D = true;
        this.refDistance = Math.max(0.5f, refDist);
        this.maxDistance = Math.max(this.refDistance + 1.0f, maxDist);
        if (ensureContextReadyLocked(false)) {
            applyModeLocked();
        }
    }

    public synchronized void update3DPosition(double x, double y, double z) {
        this.posX = x;
        this.posY = y;
        this.posZ = z;
        if (is3D && ensureContextReadyLocked(false)) {
            AL10.alSource3f(sourceId, AL10.AL_POSITION, (float) x, (float) y, (float) z);
        }
    }

    public synchronized void setGain(float gain) {
        float clamped = Float.isFinite(gain) ? Math.max(0.0f, Math.min(2.0f, gain)) : 0.0f;
        this.gain = clamped;
        if (ensureContextReadyLocked(false)) {
            AL10.alSourcef(sourceId, AL10.AL_GAIN, clamped);
        }
    }

    public synchronized int getFreeBufferCount() {
        if (!ensureContextReadyLocked(true)) {
            return 0;
        }
        reclaimProcessedLocked();
        return freeBuffers.size();
    }

    public synchronized int getQueuedBufferCount() {
        if (!ensureContextReadyLocked(false)) {
            return 0;
        }
        reclaimProcessedLocked();
        return queuedBuffers.size();
    }

    public synchronized boolean queuePcm(byte[] s16le, int sampleRate, int channels) {
        if (s16le == null || s16le.length == 0) {
            return false;
        }
        return queuePcm(s16le, 0, s16le.length, sampleRate, channels);
    }

    public synchronized boolean queuePcm(byte[] s16le, int offset, int length, int sampleRate, int channels) {
        if (s16le == null || offset < 0 || length <= 0 || offset + length > s16le.length) {
            return false;
        }
        if (sampleRate <= 0 || (channels != 1 && channels != 2)) {
            return false;
        }
        int frameBytes = channels * 2;
        int alignedLen = length - (length % frameBytes);
        if (alignedLen <= 0) {
            return false;
        }
        if (!ensureContextReadyLocked(true)) {
            return false;
        }

        reclaimProcessedLocked();
        Integer bufId = freeBuffers.pollFirst();
        if (bufId == null) {
            return false;
        }

        int format = (channels == 1) ? AL10.AL_FORMAT_MONO16 : AL10.AL_FORMAT_STEREO16;
        ByteBuffer nativeBuf = MemoryUtil.memAlloc(alignedLen);
        try {
            nativeBuf.put(s16le, offset, alignedLen);
            nativeBuf.flip();
            AL10.alBufferData(bufId, format, nativeBuf, sampleRate);
        } finally {
            MemoryUtil.memFree(nativeBuf);
        }

        AL10.alSourceQueueBuffers(sourceId, bufId);
        queuedBuffers.addLast(new QueuedBuffer(bufId, alignedLen, sampleRate, channels));

        if (!paused) {
            int state = AL10.alGetSourcei(sourceId, AL10.AL_SOURCE_STATE);
            if (state != AL10.AL_PLAYING) {
                AL10.alSourcePlay(sourceId);
            }
        }
        return true;
    }

    public synchronized void pause() {
        paused = true;
        if (!ensureContextReadyLocked(false)) {
            return;
        }
        int state = AL10.alGetSourcei(sourceId, AL10.AL_SOURCE_STATE);
        if (state == AL10.AL_PLAYING) {
            AL10.alSourcePause(sourceId);
        }
    }

    public synchronized void resume() {
        paused = false;
        if (!ensureContextReadyLocked(false)) {
            return;
        }
        reclaimProcessedLocked();
        if (!queuedBuffers.isEmpty()) {
            int state = AL10.alGetSourcei(sourceId, AL10.AL_SOURCE_STATE);
            if (state != AL10.AL_PLAYING) {
                AL10.alSourcePlay(sourceId);
            }
        }
    }

    public synchronized void flush() {
        paused = false;
        if (!ensureContextReadyLocked(false)) {
            queuedBuffers.clear();
            return;
        }
        AL10.alSourceStop(sourceId);
        AL10.alSourcei(sourceId, AL10.AL_BUFFER, 0);
        queuedBuffers.clear();
        freeBuffers.clear();
        for (int buf : allBuffers) {
            if (buf != 0) {
                freeBuffers.addLast(buf);
            }
        }
    }

    public synchronized boolean isPlaying() {
        if (!ensureContextReadyLocked(false)) {
            return false;
        }
        reclaimProcessedLocked();
        int state = AL10.alGetSourcei(sourceId, AL10.AL_SOURCE_STATE);
        return state == AL10.AL_PLAYING;
    }

    /**
     * Returns exact buffered audio latency remaining in seconds using queued buffer sizes
     * minus the current OpenAL {@code AL_BYTE_OFFSET}.
     */
    public synchronized double getQueuedSeconds() {
        if (!ensureContextReadyLocked(false)) {
            return 0.0;
        }
        reclaimProcessedLocked();
        if (queuedBuffers.isEmpty()) {
            return 0.0;
        }

        double totalSec = 0.0;
        for (QueuedBuffer qb : queuedBuffers) {
            totalSec += qb.durationSeconds();
        }

        int byteOffset = Math.max(0, AL10.alGetSourcei(sourceId, AL11.AL_BYTE_OFFSET));
        double playedSec = 0.0;
        int remainingOffset = byteOffset;
        for (QueuedBuffer qb : queuedBuffers) {
            if (remainingOffset <= 0) {
                break;
            }
            int consumed = Math.min(remainingOffset, qb.byteSize());
            int bytesPerSec = qb.sampleRate() * qb.channels() * 2;
            if (bytesPerSec > 0) {
                playedSec += (double) consumed / (double) bytesPerSec;
            }
            remainingOffset -= consumed;
        }

        return Math.max(0.0, totalSec - playedSec);
    }

    @Override
    public synchronized void close() {
        long currentCtx = ALC10.alcGetCurrentContext();
        if (initialized && currentCtx != 0L && currentCtx == createdContext) {
            if (sourceId != 0 && AL10.alIsSource(sourceId)) {
                AL10.alSourceStop(sourceId);
                AL10.alSourcei(sourceId, AL10.AL_BUFFER, 0);
                AL10.alDeleteSources(sourceId);
            }
            for (int i = 0; i < allBuffers.length; i++) {
                int buf = allBuffers[i];
                if (buf != 0 && AL10.alIsBuffer(buf)) {
                    AL10.alDeleteBuffers(buf);
                }
                allBuffers[i] = 0;
            }
        } else {
            for (int i = 0; i < allBuffers.length; i++) {
                allBuffers[i] = 0;
            }
        }
        sourceId = 0;
        createdContext = 0L;
        initialized = false;
        paused = false;
        queuedBuffers.clear();
        freeBuffers.clear();
    }

    private boolean ensureContextReadyLocked(boolean createIfMissing) {
        long ctx = ALC10.alcGetCurrentContext();
        if (ctx == 0L) {
            return false;
        }
        if (initialized) {
            if (ctx == createdContext && sourceId != 0 && AL10.alIsSource(sourceId)) {
                return true;
            }
            // Context was recreated (e.g. F3+T audio reload); discard stale handles
            resetLocalHandlesLocked();
        }
        if (!createIfMissing) {
            return false;
        }

        int src = AL10.alGenSources();
        if (src == 0) {
            return false;
        }
        sourceId = src;
        freeBuffers.clear();
        queuedBuffers.clear();
        for (int i = 0; i < BUFFER_COUNT; i++) {
            int buf = AL10.alGenBuffers();
            allBuffers[i] = buf;
            if (buf != 0) {
                freeBuffers.addLast(buf);
            }
        }
        if (freeBuffers.isEmpty()) {
            if (AL10.alIsSource(sourceId)) {
                AL10.alDeleteSources(sourceId);
            }
            for (int buf : allBuffers) {
                if (buf != 0 && AL10.alIsBuffer(buf)) {
                    AL10.alDeleteBuffers(buf);
                }
            }
            resetLocalHandlesLocked();
            return false;
        }
        createdContext = ctx;
        initialized = true;
        applyModeLocked();
        AL10.alSourcef(sourceId, AL10.AL_GAIN, gain);
        return true;
    }

    private void resetLocalHandlesLocked() {
        sourceId = 0;
        createdContext = 0L;
        initialized = false;
        queuedBuffers.clear();
        freeBuffers.clear();
        for (int i = 0; i < allBuffers.length; i++) {
            allBuffers[i] = 0;
        }
    }

    private void applyModeLocked() {
        if (!initialized || sourceId == 0) {
            return;
        }
        if (is3D) {
            AL10.alSourcei(sourceId, AL10.AL_SOURCE_RELATIVE, AL10.AL_FALSE);
            AL10.alSourcef(sourceId, AL10.AL_REFERENCE_DISTANCE, refDistance);
            AL10.alSourcef(sourceId, AL10.AL_MAX_DISTANCE, maxDistance);
            AL10.alSourcef(sourceId, AL10.AL_ROLLOFF_FACTOR, 1.0f);
            AL10.alSource3f(sourceId, AL10.AL_POSITION, (float) posX, (float) posY, (float) posZ);
            AL10.alSource3f(sourceId, AL10.AL_VELOCITY, 0.0f, 0.0f, 0.0f);
        } else {
            AL10.alSourcei(sourceId, AL10.AL_SOURCE_RELATIVE, AL10.AL_TRUE);
            AL10.alSource3f(sourceId, AL10.AL_POSITION, 0.0f, 0.0f, 0.0f);
            AL10.alSource3f(sourceId, AL10.AL_VELOCITY, 0.0f, 0.0f, 0.0f);
            AL10.alSourcef(sourceId, AL10.AL_ROLLOFF_FACTOR, 0.0f);
        }
    }

    private void reclaimProcessedLocked() {
        if (!initialized || sourceId == 0) {
            return;
        }
        int processed = AL10.alGetSourcei(sourceId, AL10.AL_BUFFERS_PROCESSED);
        while (processed > 0) {
            int unqueued = AL10.alSourceUnqueueBuffers(sourceId);
            processed--;
            if (unqueued == 0) {
                continue;
            }
            if (!queuedBuffers.isEmpty() && queuedBuffers.peekFirst().bufferId() == unqueued) {
                queuedBuffers.removeFirst();
            } else {
                queuedBuffers.removeIf(qb -> qb.bufferId() == unqueued);
            }
            if (!freeBuffers.contains(unqueued)) {
                freeBuffers.addLast(unqueued);
            }
        }
    }
}
