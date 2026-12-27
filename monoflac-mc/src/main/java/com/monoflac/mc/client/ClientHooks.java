package com.monoflac.mc.client;

import com.monoflac.mc.client.audio.LocalPlaybackController;
import com.monoflac.mc.client.audio.RemoteAudioManager;
import com.monoflac.mc.client.ui.PhoneScreen;
import com.monoflac.mc.network.AudioChunkS2CPayload;
import com.monoflac.mc.network.AudioStopS2CPayload;
import net.minecraft.client.Minecraft;
import net.minecraft.core.BlockPos;
import net.neoforged.neoforge.network.handling.IPayloadContext;
import org.jetbrains.annotations.Nullable;

/**
 * Client-only hook bridge called from common/network code behind a {@code Dist.CLIENT} guard.
 */
public final class ClientHooks {
    private ClientHooks() {
    }

    public static void openPhoneScreen() {
        Minecraft mc = Minecraft.getInstance();
        if (mc != null) {
            mc.setScreen(new PhoneScreen());
        }
    }

    public static void onSpeakerPaired(@Nullable BlockPos pos) {
        LocalPlaybackController.getInstance().setPairedSpeaker(pos);
    }

    public static void handleRemoteAudioChunk(AudioChunkS2CPayload payload, IPayloadContext context) {
        context.enqueueWork(() -> RemoteAudioManager.getInstance().onChunkReceived(payload));
    }

    public static void handleRemoteAudioStop(AudioStopS2CPayload payload, IPayloadContext context) {
        context.enqueueWork(() -> RemoteAudioManager.getInstance().onStopReceived(payload.senderUuid()));
    }
}
