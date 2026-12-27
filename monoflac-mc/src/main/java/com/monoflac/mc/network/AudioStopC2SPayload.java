package com.monoflac.mc.network;

import com.monoflac.mc.MonoFlacMod;
import net.minecraft.core.BlockPos;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.common.custom.CustomPacketPayload;
import net.minecraft.resources.ResourceLocation;

/**
 * Client-to-server notification that the player stopped broadcasting audio.
 */
public record AudioStopC2SPayload(
        boolean useSpeakerBlock,
        BlockPos speakerPos
) implements CustomPacketPayload {

    public static final Type<AudioStopC2SPayload> TYPE = new Type<>(
            ResourceLocation.fromNamespaceAndPath(MonoFlacMod.MOD_ID, "audio_stop_c2s")
    );

    public static final StreamCodec<FriendlyByteBuf, AudioStopC2SPayload> STREAM_CODEC = StreamCodec.of(
            AudioStopC2SPayload::encode,
            AudioStopC2SPayload::decode
    );

    public AudioStopC2SPayload {
        speakerPos = speakerPos == null ? BlockPos.ZERO : speakerPos.immutable();
    }

    private static void encode(FriendlyByteBuf buf, AudioStopC2SPayload payload) {
        buf.writeBoolean(payload.useSpeakerBlock);
        buf.writeBlockPos(payload.speakerPos);
    }

    private static AudioStopC2SPayload decode(FriendlyByteBuf buf) {
        boolean useSpeakerBlock = buf.readBoolean();
        BlockPos speakerPos = buf.readBlockPos();
        return new AudioStopC2SPayload(useSpeakerBlock, speakerPos);
    }

    @Override
    public Type<? extends CustomPacketPayload> type() {
        return TYPE;
    }
}
