package com.monoflac.mc.network;

import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.client.ClientHooks;
import net.neoforged.bus.api.SubscribeEvent;
import net.neoforged.fml.common.EventBusSubscriber;
import net.neoforged.fml.loading.FMLEnvironment;
import net.neoforged.neoforge.network.event.RegisterPayloadHandlersEvent;
import net.neoforged.neoforge.network.handling.IPayloadContext;
import net.neoforged.neoforge.network.registration.PayloadRegistrar;

/**
 * Registers MonoFLAC network payloads with strict dedicated-server safety.
 * Client-side S2C handlers are isolated inside {@link ClientDispatch} behind an
 * {@code FMLEnvironment.dist.isClient()} check so dedicated servers never load client classes.
 */
@SuppressWarnings("removal")
@EventBusSubscriber(modid = MonoFlacMod.MOD_ID, bus = EventBusSubscriber.Bus.MOD)
public final class NetworkSetup {

    private static final String PROTOCOL_VERSION = "1";

    private NetworkSetup() {
    }

    @SubscribeEvent
    public static void onRegisterPayloadHandlers(RegisterPayloadHandlersEvent event) {
        PayloadRegistrar registrar = event.registrar(PROTOCOL_VERSION);

        registrar.playToServer(
                AudioChunkC2SPayload.TYPE,
                AudioChunkC2SPayload.STREAM_CODEC,
                ServerAudioRelay::handleAudioChunk
        );

        registrar.playToServer(
                AudioStopC2SPayload.TYPE,
                AudioStopC2SPayload.STREAM_CODEC,
                ServerAudioRelay::handleAudioStop
        );

        registrar.playToClient(
                AudioChunkS2CPayload.TYPE,
                AudioChunkS2CPayload.STREAM_CODEC,
                (payload, context) -> {
                    if (FMLEnvironment.dist.isClient()) {
                        ClientDispatch.handleChunk(payload, context);
                    }
                }
        );

        registrar.playToClient(
                AudioStopS2CPayload.TYPE,
                AudioStopS2CPayload.STREAM_CODEC,
                (payload, context) -> {
                    if (FMLEnvironment.dist.isClient()) {
                        ClientDispatch.handleStop(payload, context);
                    }
                }
        );
    }

    private static final class ClientDispatch {
        private static void handleChunk(AudioChunkS2CPayload payload, IPayloadContext context) {
            ClientHooks.handleRemoteAudioChunk(payload, context);
        }

        private static void handleStop(AudioStopS2CPayload payload, IPayloadContext context) {
            ClientHooks.handleRemoteAudioStop(payload, context);
        }
    }
}
