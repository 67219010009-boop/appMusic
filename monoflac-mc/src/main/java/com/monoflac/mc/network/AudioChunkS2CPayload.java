package com.monoflac.mc.network;

import com.monoflac.mc.MonoFlacMod;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.common.custom.CustomPacketPayload;
import net.minecraft.resources.ResourceLocation;

import java.util.Arrays;
import java.util.UUID;

/**
 * Server-to-client relayed 3D IMA-ADPCM audio chunk packet.
 */
public record AudioChunkS2CPayload(
        UUID senderUuid,
        int seq,
        int sampleRate,
        int sampleCount,
        double x,
        double y,
        double z,
        float maxDistance,
        String title,
        String artist,
        String activeLyric,
        byte[] adpcmData
) implements CustomPacketPayload {

    public static final Type<AudioChunkS2CPayload> TYPE = new Type<>(
            ResourceLocation.fromNamespaceAndPath(MonoFlacMod.MOD_ID, "audio_chunk_s2c")
    );

    public static final StreamCodec<FriendlyByteBuf, AudioChunkS2CPayload> STREAM_CODEC = StreamCodec.of(
            AudioChunkS2CPayload::encode,
            AudioChunkS2CPayload::decode
    );

    public AudioChunkS2CPayload {
        if (senderUuid == null) {
            senderUuid = new UUID(0L, 0L);
        }
        title = AudioChunkC2SPayload.truncate(title, AudioChunkC2SPayload.MAX_TITLE_LENGTH);
        artist = AudioChunkC2SPayload.truncate(artist, AudioChunkC2SPayload.MAX_ARTIST_LENGTH);
        activeLyric = AudioChunkC2SPayload.truncate(activeLyric, AudioChunkC2SPayload.MAX_LYRIC_LENGTH);
        if (adpcmData == null) {
            adpcmData = new byte[0];
        } else if (adpcmData.length > AudioChunkC2SPayload.MAX_ADPCM_BYTES) {
            adpcmData = Arrays.copyOf(adpcmData, AudioChunkC2SPayload.MAX_ADPCM_BYTES);
        }
    }

    private static void encode(FriendlyByteBuf buf, AudioChunkS2CPayload payload) {
        buf.writeUUID(payload.senderUuid);
        buf.writeVarInt(payload.seq);
        buf.writeVarInt(payload.sampleRate);
        buf.writeVarInt(payload.sampleCount);
        buf.writeDouble(payload.x);
        buf.writeDouble(payload.y);
        buf.writeDouble(payload.z);
        buf.writeFloat(payload.maxDistance);
        buf.writeUtf(payload.title, AudioChunkC2SPayload.MAX_TITLE_LENGTH);
        buf.writeUtf(payload.artist, AudioChunkC2SPayload.MAX_ARTIST_LENGTH);
        buf.writeUtf(payload.activeLyric, AudioChunkC2SPayload.MAX_LYRIC_LENGTH);
        buf.writeByteArray(payload.adpcmData);
    }

    private static AudioChunkS2CPayload decode(FriendlyByteBuf buf) {
        UUID senderUuid = buf.readUUID();
        int seq = buf.readVarInt();
        int sampleRate = buf.readVarInt();
        int sampleCount = buf.readVarInt();
        double x = buf.readDouble();
        double y = buf.readDouble();
        double z = buf.readDouble();
        float maxDistance = buf.readFloat();
        String title = buf.readUtf(AudioChunkC2SPayload.MAX_TITLE_LENGTH);
        String artist = buf.readUtf(AudioChunkC2SPayload.MAX_ARTIST_LENGTH);
        String activeLyric = buf.readUtf(AudioChunkC2SPayload.MAX_LYRIC_LENGTH);
        byte[] adpcmData = buf.readByteArray(AudioChunkC2SPayload.MAX_ADPCM_BYTES);
        return new AudioChunkS2CPayload(
                senderUuid, seq, sampleRate, sampleCount,
                x, y, z, maxDistance,
                title, artist, activeLyric, adpcmData
        );
    }

    @Override
    public Type<? extends CustomPacketPayload> type() {
        return TYPE;
    }
}
