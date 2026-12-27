package com.monoflac.mc.network;

import com.monoflac.mc.MonoFlacMod;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.common.custom.CustomPacketPayload;
import net.minecraft.resources.ResourceLocation;

import java.util.UUID;

/**
 * Server-to-client notification that a remote player's audio stream has stopped.
 */
public record AudioStopS2CPayload(UUID senderUuid) implements CustomPacketPayload {

    public static final Type<AudioStopS2CPayload> TYPE = new Type<>(
            ResourceLocation.fromNamespaceAndPath(MonoFlacMod.MOD_ID, "audio_stop_s2c")
    );

    public static final StreamCodec<FriendlyByteBuf, AudioStopS2CPayload> STREAM_CODEC = StreamCodec.of(
            AudioStopS2CPayload::encode,
            AudioStopS2CPayload::decode
    );

    public AudioStopS2CPayload {
        if (senderUuid == null) {
            senderUuid = new UUID(0L, 0L);
        }
    }

    private static void encode(FriendlyByteBuf buf, AudioStopS2CPayload payload) {
        buf.writeUUID(payload.senderUuid);
    }

    private static AudioStopS2CPayload decode(FriendlyByteBuf buf) {
        return new AudioStopS2CPayload(buf.readUUID());
    }

    @Override
    public Type<? extends CustomPacketPayload> type() {
        return TYPE;
    }
}
