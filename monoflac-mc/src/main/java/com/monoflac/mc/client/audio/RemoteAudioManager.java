package com.monoflac.mc.client.audio;

import com.monoflac.mc.audio.ImaAdpcmCodec;
import com.monoflac.mc.network.AudioChunkS2CPayload;
import net.minecraft.client.Minecraft;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.client.multiplayer.PlayerInfo;
import net.minecraft.sounds.SoundSource;

import java.util.Iterator;
import java.util.Map;
import java.util.Optional;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Client-side manager for 3D spatialized OpenAL audio streams received from nearby multiplayer players.
 */
public final class RemoteAudioManager {

    private static final long STREAM_TIMEOUT_MS = 1500L;
    private static final float REF_DISTANCE = 4.0f;

    private static final RemoteAudioManager INSTANCE = new RemoteAudioManager();

    /**
     * Snapshot of a nearby broadcasting player's track & active lyric for HUD display.
     */
    public record RemoteTrackInfo(
            UUID senderUuid,
            String senderName,
            String title,
            String artist,
            String activeLyric,
            double x,
            double y,
            double z,
            double distance
    ) {
    }

    private static final class RemoteStream {
        final UUID senderUuid;
        final OpenAlStreamSource source = new OpenAlStreamSource();
        double x;
        double y;
        double z;
        float maxDistance = 32.0f;
        String title = "";
        String artist = "";
        String activeLyric = "";
        long lastPacketMs = 0L;

        RemoteStream(UUID senderUuid) {
            this.senderUuid = senderUuid;
        }
    }

    private final Map<UUID, RemoteStream> streams = new ConcurrentHashMap<>();

    private RemoteAudioManager() {
    }

    public static RemoteAudioManager getInstance() {
        return INSTANCE;
    }

    public void onChunkReceived(AudioChunkS2CPayload payload) {
        if (payload == null) {
            return;
        }
        byte[] adpcm = payload.adpcmData();
        if (adpcm.length < ImaAdpcmCodec.HEADER_BYTES || payload.sampleCount() <= 0 || payload.sampleRate() <= 0) {
            return;
        }

        short[] decoded = ImaAdpcmCodec.decodeFrame(adpcm, payload.sampleCount());
        if (decoded.length == 0) {
            return;
        }
        byte[] pcmBytes = ImaAdpcmCodec.shortsToS16LeBytes(decoded);

        UUID sender = payload.senderUuid();
        RemoteStream stream = streams.computeIfAbsent(sender, id -> {
            RemoteStream created = new RemoteStream(id);
            created.maxDistance = Math.max(8.0f, payload.maxDistance());
            created.source.configure3DMono(REF_DISTANCE, created.maxDistance);
            return created;
        });

        synchronized (stream) {
            float maxDist = Math.max(8.0f, payload.maxDistance());
            if (Math.abs(stream.maxDistance - maxDist) > 0.25f) {
                stream.maxDistance = maxDist;
                stream.source.configure3DMono(REF_DISTANCE, maxDist);
            }
            stream.x = payload.x();
            stream.y = payload.y();
            stream.z = payload.z();
            stream.title = payload.title();
            stream.artist = payload.artist();
            stream.activeLyric = payload.activeLyric();
            stream.lastPacketMs = System.currentTimeMillis();

            stream.source.update3DPosition(stream.x, stream.y, stream.z);
            stream.source.setGain(computeRemoteGain(Minecraft.getInstance(), stream));
            stream.source.queuePcm(pcmBytes, payload.sampleRate(), 1);
        }
    }

    public void onStopReceived(UUID senderUuid) {
        if (senderUuid == null) {
            return;
        }
        RemoteStream removed = streams.remove(senderUuid);
        if (removed != null) {
            synchronized (removed) {
                removed.source.close();
            }
        }
    }

    public void tick() {
        tick(Minecraft.getInstance());
    }

    public void tick(Minecraft mc) {
        if (streams.isEmpty()) {
            return;
        }
        long now = System.currentTimeMillis();
        Iterator<Map.Entry<UUID, RemoteStream>> it = streams.entrySet().iterator();
        while (it.hasNext()) {
            Map.Entry<UUID, RemoteStream> entry = it.next();
            RemoteStream stream = entry.getValue();
            synchronized (stream) {
                if (now - stream.lastPacketMs > STREAM_TIMEOUT_MS) {
                    stream.source.close();
                    it.remove();
                    continue;
                }
                stream.source.setGain(computeRemoteGain(mc, stream));
            }
        }
    }

    public void clearAll() {
        for (RemoteStream stream : streams.values()) {
            synchronized (stream) {
                stream.source.close();
            }
        }
        streams.clear();
    }

    public int getActiveStreamCount() {
        return streams.size();
    }

    /**
     * Returns metadata for the nearest active remote audio stream within audible distance for HUD display.
     */
    public Optional<RemoteTrackInfo> getNearestActiveRemoteInfo(double playerX, double playerY, double playerZ) {
        if (streams.isEmpty()) {
            return Optional.empty();
        }

        long now = System.currentTimeMillis();
        RemoteStream best = null;
        double bestDistSq = Double.MAX_VALUE;
        String bestTitle = "";
        String bestArtist = "";
        String bestLyric = "";
        double bx = 0.0;
        double by = 0.0;
        double bz = 0.0;

        for (RemoteStream stream : streams.values()) {
            synchronized (stream) {
                if (now - stream.lastPacketMs > STREAM_TIMEOUT_MS) {
                    continue;
                }
                double dx = stream.x - playerX;
                double dy = stream.y - playerY;
                double dz = stream.z - playerZ;
                double distSq = dx * dx + dy * dy + dz * dz;
                double maxDistSq = (double) stream.maxDistance * (double) stream.maxDistance;
                if (distSq <= maxDistSq && distSq < bestDistSq) {
                    bestDistSq = distSq;
                    best = stream;
                    bestTitle = stream.title;
                    bestArtist = stream.artist;
                    bestLyric = stream.activeLyric;
                    bx = stream.x;
                    by = stream.y;
                    bz = stream.z;
                }
            }
        }

        if (best == null) {
            return Optional.empty();
        }
        String senderName = resolvePlayerName(best.senderUuid);
        return Optional.of(new RemoteTrackInfo(
                best.senderUuid,
                senderName,
                bestTitle,
                bestArtist,
                bestLyric,
                bx,
                by,
                bz,
                Math.sqrt(bestDistSq)
        ));
    }

    private static float computeRemoteGain(Minecraft mc, RemoteStream stream) {
        float baseGain = 1.0f;
        if (mc != null && mc.options != null) {
            baseGain = mc.options.getSoundSourceVolume(SoundSource.MASTER)
                    * mc.options.getSoundSourceVolume(SoundSource.RECORDS);
        }
        if (mc != null && mc.player != null) {
            double dx = stream.x - mc.player.getX();
            double dy = stream.y - mc.player.getEyeY();
            double dz = stream.z - mc.player.getZ();
            double dist = Math.sqrt(dx * dx + dy * dy + dz * dz);
            double maxDist = Math.max(8.0, stream.maxDistance);
            if (dist >= maxDist) {
                return 0.0f;
            }
            double fadeStart = maxDist * 0.85;
            if (dist > fadeStart) {
                double t = (maxDist - dist) / (maxDist - fadeStart);
                baseGain *= (float) Math.max(0.0, Math.min(1.0, t));
            }
        }
        return baseGain;
    }

    private static String resolvePlayerName(UUID uuid) {
        Minecraft mc = Minecraft.getInstance();
        if (mc != null) {
            ClientPacketListener connection = mc.getConnection();
            if (connection != null) {
                PlayerInfo info = connection.getPlayerInfo(uuid);
                if (info != null && info.getProfile() != null && info.getProfile().getName() != null) {
                    return info.getProfile().getName();
                }
            }
        }
        return "Player";
    }
}
