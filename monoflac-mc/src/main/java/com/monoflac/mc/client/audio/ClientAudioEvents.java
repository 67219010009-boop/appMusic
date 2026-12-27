package com.monoflac.mc.client.audio;

import com.monoflac.mc.MonoFlacMod;
import net.minecraft.client.Minecraft;
import net.neoforged.api.distmarker.Dist;
import net.neoforged.bus.api.SubscribeEvent;
import net.neoforged.fml.common.EventBusSubscriber;
import net.neoforged.neoforge.client.event.ClientPlayerNetworkEvent;
import net.neoforged.neoforge.client.event.ClientTickEvent;
import net.neoforged.neoforge.event.level.LevelEvent;

/**
 * Client-only game event hooks that drive OpenAL position/gain updates and disconnect cleanup.
 */
@SuppressWarnings("removal")
@EventBusSubscriber(modid = MonoFlacMod.MOD_ID, value = Dist.CLIENT, bus = EventBusSubscriber.Bus.GAME)
public final class ClientAudioEvents {

    private ClientAudioEvents() {
    }

    @SubscribeEvent
    public static void onClientTick(ClientTickEvent.Post event) {
        LocalPlaybackController.getInstance().tickClient(Minecraft.getInstance());
    }

    @SubscribeEvent
    public static void onClientLoggingOut(ClientPlayerNetworkEvent.LoggingOut event) {
        LocalPlaybackController.getInstance().onDisconnect();
    }

    @SubscribeEvent
    public static void onLevelUnload(LevelEvent.Unload event) {
        if (event.getLevel().isClientSide()) {
            RemoteAudioManager.getInstance().clearAll();
        }
    }
}
