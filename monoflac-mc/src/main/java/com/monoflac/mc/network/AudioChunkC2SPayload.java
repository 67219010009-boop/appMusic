package com.monoflac.mc.network;

import com.monoflac.mc.MonoFlacMod;
import net.minecraft.core.BlockPos;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.common.custom.CustomPacketPayload;
import net.minecraft.resources.ResourceLocation;

import java.util.Arrays;

/**
 * Client-to-server live IMA-ADPCM audio chunk packet.
 */
public record AudioChunkC2SPayload(
        int seq,
        int sampleRate,
        int sampleCount,
        boolean useSpeakerBlock,
        BlockPos speakerPos,
        String title,
        String artist,
        String activeLyric,
        byte[] adpcmData
) implements CustomPacketPayload {

    public static final int MAX_ADPCM_BYTES = 2048;
    public static final int MAX_TITLE_LENGTH = 128;
    public static final int MAX_ARTIST_LENGTH = 128;
    public static final int MAX_LYRIC_LENGTH = 256;

    public static final Type<AudioChunkC2SPayload> TYPE = new Type<>(
            ResourceLocation.fromNamespaceAndPath(MonoFlacMod.MOD_ID, "audio_chunk_c2s")
    );

    public static final StreamCodec<FriendlyByteBuf, AudioChunkC2SPayload> STREAM_CODEC = StreamCodec.of(
            AudioChunkC2SPayload::encode,
            AudioChunkC2SPayload::decode
    );

    public AudioChunkC2SPayload {
        speakerPos = speakerPos == null ? BlockPos.ZERO : speakerPos.immutable();
        title = truncate(title, MAX_TITLE_LENGTH);
        artist = truncate(artist, MAX_ARTIST_LENGTH);
        activeLyric = truncate(activeLyric, MAX_LYRIC_LENGTH);
        if (adpcmData == null) {
            adpcmData = new byte[0];
        } else if (adpcmData.length > MAX_ADPCM_BYTES) {
            adpcmData = Arrays.copyOf(adpcmData, MAX_ADPCM_BYTES);
        }
    }

    private static void encode(FriendlyByteBuf buf, AudioChunkC2SPayload payload) {
        buf.writeVarInt(payload.seq);
        buf.writeVarInt(payload.sampleRate);
        buf.writeVarInt(payload.sampleCount);
        buf.writeBoolean(payload.useSpeakerBlock);
        buf.writeBlockPos(payload.speakerPos);
        buf.writeUtf(payload.title, MAX_TITLE_LENGTH);
        buf.writeUtf(payload.artist, MAX_ARTIST_LENGTH);
        buf.writeUtf(payload.activeLyric, MAX_LYRIC_LENGTH);
        buf.writeByteArray(payload.adpcmData);
    }

    private static AudioChunkC2SPayload decode(FriendlyByteBuf buf) {
        int seq = buf.readVarInt();
        int sampleRate = buf.readVarInt();
        int sampleCount = buf.readVarInt();
        boolean useSpeakerBlock = buf.readBoolean();
        BlockPos speakerPos = buf.readBlockPos();
        String title = buf.readUtf(MAX_TITLE_LENGTH);
        String artist = buf.readUtf(MAX_ARTIST_LENGTH);
        String activeLyric = buf.readUtf(MAX_LYRIC_LENGTH);
        byte[] adpcmData = buf.readByteArray(MAX_ADPCM_BYTES);
        return new AudioChunkC2SPayload(
                seq, sampleRate, sampleCount, useSpeakerBlock, speakerPos,
                title, artist, activeLyric, adpcmData
        );
    }

    static String truncate(String value, int maxLength) {
        if (value == null || value.isEmpty()) {
            return "";
        }
        return value.length() <= maxLength ? value : value.substring(0, maxLength);
    }

    @Override
    public Type<? extends CustomPacketPayload> type() {
        return TYPE;
    }
}
