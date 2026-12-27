package com.monoflac.mc.network;

import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.audio.ImaAdpcmCodec;
import com.monoflac.mc.common.ModItems;
import com.monoflac.mc.common.MonoFlacConfig;
import com.monoflac.mc.common.SpeakerBlockEntity;
import net.minecraft.core.BlockPos;
import net.minecraft.resources.ResourceKey;
import net.minecraft.server.MinecraftServer;
import net.minecraft.server.level.ServerLevel;
import net.minecraft.server.level.ServerPlayer;
import net.minecraft.world.entity.player.Inventory;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.neoforged.bus.api.SubscribeEvent;
import net.neoforged.fml.common.EventBusSubscriber;
import net.neoforged.neoforge.event.entity.player.PlayerEvent;
import net.neoforged.neoforge.event.server.ServerStoppingEvent;
import net.neoforged.neoforge.event.tick.ServerTickEvent;
import net.neoforged.neoforge.network.PacketDistributor;
import net.neoforged.neoforge.network.handling.IPayloadContext;
import org.jetbrains.annotations.Nullable;

import java.nio.charset.StandardCharsets;
import java.util.Iterator;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Server-side multiplayer audio relay with Phone ownership & speaker authorization,
 * full-payload token-bucket rate limiting, active-broadcaster tracking,
 * SpeakerBlockEntity state synchronization, and clean disconnect/shutdown teardown.
 *
 * <p>Dedicated-server safe: contains zero client or OpenAL imports.
 */
@SuppressWarnings("removal")
@EventBusSubscriber(modid = MonoFlacMod.MOD_ID, bus = EventBusSubscriber.Bus.GAME)
public final class ServerAudioRelay {

    private static final double MAX_SPEAKER_CONTROL_DISTANCE = 64.0;
    private static final double MAX_SPEAKER_CONTROL_DISTANCE_SQ = MAX_SPEAKER_CONTROL_DISTANCE * MAX_SPEAKER_CONTROL_DISTANCE;
    private static final int MIN_SAMPLE_RATE = 8000;
    private static final int MAX_SAMPLE_RATE = 48000;
    private static final int MAX_SAMPLE_COUNT = 4096;
    private static final int PACKET_OVERHEAD_BYTES = 48;
    private static final long STREAM_IDLE_TIMEOUT_MS = 2500L;

    private static final Map<UUID, TokenBucket> RATE_LIMITERS = new ConcurrentHashMap<>();
    private static final Map<UUID, ActiveBroadcast> ACTIVE_BROADCASTS = new ConcurrentHashMap<>();
    private static int cleanupTickCounter = 0;

    private ServerAudioRelay() {
    }

    private static final class TokenBucket {
        double tokens;
        long lastRefillNanos;

        TokenBucket(double initialTokens, long nowNanos) {
            this.tokens = initialTokens;
            this.lastRefillNanos = nowNanos;
        }

        boolean tryConsume(int bytes, int maxBytesPerSecond, long nowNanos) {
            double capacity = Math.max(maxBytesPerSecond, AudioChunkC2SPayload.MAX_ADPCM_BYTES * 2.0);
            long elapsedNanos = Math.max(0L, nowNanos - lastRefillNanos);
            lastRefillNanos = nowNanos;
            double refill = (elapsedNanos / 1_000_000_000.0) * maxBytesPerSecond;
            tokens = Math.min(capacity, tokens + refill);
            if (tokens < bytes) {
                return false;
            }
            tokens -= bytes;
            return true;
        }
    }

    private record ActiveBroadcast(
            ResourceKey<Level> dimension,
            @Nullable BlockPos speakerPos,
            long lastPacketMs
    ) {
    }

    public static void handleAudioChunk(AudioChunkC2SPayload payload, IPayloadContext context) {
        context.enqueueWork(() -> {
            if (!(context.player() instanceof ServerPlayer sender)) {
                return;
            }
            if (!MonoFlacConfig.SERVER.allowMultiplayerAudio.get()) {
                return;
            }
            if (!hasPhoneInInventory(sender)) {
                return;
            }

            byte[] adpcm = payload.adpcmData();
            if (adpcm.length < ImaAdpcmCodec.HEADER_BYTES || adpcm.length > AudioChunkC2SPayload.MAX_ADPCM_BYTES) {
                return;
            }
            if (payload.sampleRate() < MIN_SAMPLE_RATE || payload.sampleRate() > MAX_SAMPLE_RATE) {
                return;
            }
            if (payload.sampleCount() <= 0 || payload.sampleCount() > MAX_SAMPLE_COUNT) {
                return;
            }

            int totalPayloadBytes = adpcm.length
                    + payload.title().getBytes(StandardCharsets.UTF_8).length
                    + payload.artist().getBytes(StandardCharsets.UTF_8).length
                    + payload.activeLyric().getBytes(StandardCharsets.UTF_8).length
                    + PACKET_OVERHEAD_BYTES;

            int maxBytesPerSec = MonoFlacConfig.SERVER.maxBytesPerSecondPerPlayer.get();
            long nowNanos = System.nanoTime();
            UUID senderUuid = sender.getUUID();
            TokenBucket bucket = RATE_LIMITERS.computeIfAbsent(
                    senderUuid, k -> new TokenBucket(maxBytesPerSec, nowNanos));
            if (!bucket.tryConsume(totalPayloadBytes, maxBytesPerSec, nowNanos)) {
                return;
            }

            ServerLevel level = sender.serverLevel();
            SpeakerBlockEntity speaker = null;
            if (payload.useSpeakerBlock()) {
                SpeakerBlockEntity candidate = findValidSpeakerInRange(level, sender, payload.speakerPos());
                if (candidate != null) {
                    UUID owner = candidate.getOwnerUuid();
                    if (owner != null && !senderUuid.equals(owner)) {
                        // Reject hijacking another player's SpeakerBlock
                        return;
                    }
                    speaker = candidate;
                }
            }

            double sourceX;
            double sourceY;
            double sourceZ;
            long nowMs = System.currentTimeMillis();
            ActiveBroadcast previous = ACTIVE_BROADCASTS.get(senderUuid);

            if (speaker != null) {
                BlockPos pos = speaker.getBlockPos().immutable();
                sourceX = pos.getX() + 0.5;
                sourceY = pos.getY() + 0.5;
                sourceZ = pos.getZ() + 0.5;

                // Clear any previous speaker block if player switched speakers
                if (previous != null && previous.speakerPos() != null
                        && (!previous.speakerPos().equals(pos) || !previous.dimension().equals(level.dimension()))) {
                    clearSpeakerAt(level.getServer(), previous.dimension(), previous.speakerPos(), senderUuid);
                }

                if (speaker.getOwnerUuid() == null) {
                    speaker.setOwnerUuid(senderUuid);
                }
                speaker.setPlaybackState(true, payload.title());
                ACTIVE_BROADCASTS.put(senderUuid, new ActiveBroadcast(level.dimension(), pos, nowMs));
            } else {
                // Player is broadcasting from handheld phone: turn off any previously active speaker block
                if (previous != null && previous.speakerPos() != null) {
                    clearSpeakerAt(level.getServer(), previous.dimension(), previous.speakerPos(), senderUuid);
                }
                ACTIVE_BROADCASTS.put(senderUuid, new ActiveBroadcast(level.dimension(), null, nowMs));
                sourceX = sender.getX();
                sourceY = sender.getEyeY();
                sourceZ = sender.getZ();
            }

            float maxDist = MonoFlacConfig.SERVER.maxStreamDistance.get().floatValue();
            AudioChunkS2CPayload s2c = new AudioChunkS2CPayload(
                    senderUuid,
                    payload.seq(),
                    payload.sampleRate(),
                    payload.sampleCount(),
                    sourceX,
                    sourceY,
                    sourceZ,
                    maxDist,
                    payload.title(),
                    payload.artist(),
                    payload.activeLyric(),
                    adpcm
            );
            PacketDistributor.sendToPlayersNear(level, sender, sourceX, sourceY, sourceZ, maxDist, s2c);
        });
    }

    public static void handleAudioStop(AudioStopC2SPayload payload, IPayloadContext context) {
        context.enqueueWork(() -> {
            if (!(context.player() instanceof ServerPlayer sender)) {
                return;
            }
            ServerLevel level = sender.serverLevel();
            UUID senderUuid = sender.getUUID();

            ActiveBroadcast active = ACTIVE_BROADCASTS.remove(senderUuid);
            boolean hadSpeakerCleared = false;
            if (active != null && active.speakerPos() != null) {
                clearSpeakerAt(level.getServer(), active.dimension(), active.speakerPos(), senderUuid);
                hadSpeakerCleared = true;
            }

            if (payload.useSpeakerBlock()) {
                SpeakerBlockEntity explicitSpeaker = findValidSpeakerInRange(level, sender, payload.speakerPos());
                if (explicitSpeaker != null && senderUuid.equals(explicitSpeaker.getOwnerUuid())) {
                    if (explicitSpeaker.isPlaying()) {
                        explicitSpeaker.setPlaybackState(false, "");
                        hadSpeakerCleared = true;
                    }
                }
            }

            // Only broadcast stop if this player was actively broadcasting (prevents stop-packet amplification)
            if (active != null || hadSpeakerCleared) {
                PacketDistributor.sendToPlayersInDimension(level, new AudioStopS2CPayload(senderUuid));
            }
        });
    }

    @SubscribeEvent
    public static void onPlayerLoggedOut(PlayerEvent.PlayerLoggedOutEvent event) {
        if (!(event.getEntity() instanceof ServerPlayer player)) {
            return;
        }
        UUID playerUuid = player.getUUID();
        RATE_LIMITERS.remove(playerUuid);

        ActiveBroadcast active = ACTIVE_BROADCASTS.remove(playerUuid);
        if (active == null) {
            return;
        }

        ServerLevel level = player.serverLevel();
        if (active.speakerPos() != null) {
            clearSpeakerAt(level.getServer(), active.dimension(), active.speakerPos(), playerUuid);
        }
        PacketDistributor.sendToPlayersInDimension(level, new AudioStopS2CPayload(playerUuid));
    }

    @SubscribeEvent
    public static void onServerStopping(ServerStoppingEvent event) {
        MinecraftServer server = event.getServer();
        for (Map.Entry<UUID, ActiveBroadcast> entry : ACTIVE_BROADCASTS.entrySet()) {
            ActiveBroadcast active = entry.getValue();
            if (active.speakerPos() != null) {
                clearSpeakerAt(server, active.dimension(), active.speakerPos(), entry.getKey());
            }
        }
        ACTIVE_BROADCASTS.clear();
        RATE_LIMITERS.clear();
        cleanupTickCounter = 0;
    }

    @SubscribeEvent
    public static void onServerTick(ServerTickEvent.Post event) {
        cleanupTickCounter++;
        if (cleanupTickCounter < 20) {
            return;
        }
        cleanupTickCounter = 0;
        if (ACTIVE_BROADCASTS.isEmpty()) {
            return;
        }

        long now = System.currentTimeMillis();
        MinecraftServer server = event.getServer();
        Iterator<Map.Entry<UUID, ActiveBroadcast>> it = ACTIVE_BROADCASTS.entrySet().iterator();
        while (it.hasNext()) {
            Map.Entry<UUID, ActiveBroadcast> entry = it.next();
            ActiveBroadcast active = entry.getValue();
            if (now - active.lastPacketMs() > STREAM_IDLE_TIMEOUT_MS) {
                if (active.speakerPos() != null) {
                    clearSpeakerAt(server, active.dimension(), active.speakerPos(), entry.getKey());
                }
                it.remove();
            }
        }
    }

    private static boolean hasPhoneInInventory(ServerPlayer player) {
        if (player.getMainHandItem().is(ModItems.PHONE.get())
                || player.getOffhandItem().is(ModItems.PHONE.get())) {
            return true;
        }
        Inventory inv = player.getInventory();
        for (ItemStack stack : inv.items) {
            if (stack.is(ModItems.PHONE.get())) {
                return true;
            }
        }
        for (ItemStack stack : inv.offhand) {
            if (stack.is(ModItems.PHONE.get())) {
                return true;
            }
        }
        return false;
    }

    @Nullable
    private static SpeakerBlockEntity findValidSpeakerInRange(ServerLevel level, ServerPlayer player, BlockPos pos) {
        if (pos == null) {
            return null;
        }
        double dx = (pos.getX() + 0.5) - player.getX();
        double dy = (pos.getY() + 0.5) - player.getY();
        double dz = (pos.getZ() + 0.5) - player.getZ();
        if (dx * dx + dy * dy + dz * dz > MAX_SPEAKER_CONTROL_DISTANCE_SQ) {
            return null;
        }
        if (!level.isLoaded(pos)) {
            return null;
        }
        BlockEntity be = level.getBlockEntity(pos);
        if (be instanceof SpeakerBlockEntity speaker) {
            return speaker;
        }
        return null;
    }

    private static void clearSpeakerAt(
            @Nullable MinecraftServer server,
            ResourceKey<Level> dimension,
            BlockPos pos,
            UUID ownerUuid
    ) {
        if (server == null || dimension == null || pos == null) {
            return;
        }
        ServerLevel level = server.getLevel(dimension);
        if (level == null || !level.isLoaded(pos)) {
            return;
        }
        BlockEntity be = level.getBlockEntity(pos);
        if (be instanceof SpeakerBlockEntity speaker) {
            if (speaker.getOwnerUuid() == null || ownerUuid.equals(speaker.getOwnerUuid())) {
                speaker.setPlaybackState(false, "");
            }
        }
    }
}
