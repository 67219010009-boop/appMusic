package com.monoflac.mc.client;

import com.mojang.blaze3d.platform.InputConstants;
import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.client.ui.LyricsHudOverlay;
import net.minecraft.client.KeyMapping;
import net.neoforged.api.distmarker.Dist;
import net.neoforged.bus.api.SubscribeEvent;
import net.neoforged.fml.common.EventBusSubscriber;
import net.neoforged.neoforge.client.event.RegisterGuiLayersEvent;
import net.neoforged.neoforge.client.event.RegisterKeyMappingsEvent;
import net.neoforged.neoforge.client.settings.KeyConflictContext;
import org.lwjgl.glfw.GLFW;

/**
 * Registers client-only keybindings and the MonoFLAC Lyrics HUD overlay layer on the mod event bus.
 */
@SuppressWarnings("removal")
@EventBusSubscriber(modid = MonoFlacMod.MOD_ID, value = Dist.CLIENT, bus = EventBusSubscriber.Bus.MOD)
public final class ModKeyMappings {

    public static final String CATEGORY = "key.categories.monoflac";

    public static final KeyMapping OPEN_PHONE = new KeyMapping(
            "key.monoflac.open_phone",
            KeyConflictContext.IN_GAME,
            InputConstants.Type.KEYSYM,
            GLFW.GLFW_KEY_M,
            CATEGORY
    );

    public static final KeyMapping PLAY_PAUSE = new KeyMapping(
            "key.monoflac.play_pause",
            KeyConflictContext.IN_GAME,
            InputConstants.Type.KEYSYM,
            GLFW.GLFW_KEY_K,
            CATEGORY
    );

    public static final KeyMapping TOGGLE_HUD = new KeyMapping(
            "key.monoflac.toggle_hud",
            KeyConflictContext.IN_GAME,
            InputConstants.Type.KEYSYM,
            GLFW.GLFW_KEY_L,
            CATEGORY
    );

    private ModKeyMappings() {
    }

    @SubscribeEvent
    public static void onRegisterKeyMappings(RegisterKeyMappingsEvent event) {
        event.register(OPEN_PHONE);
        event.register(PLAY_PAUSE);
        event.register(TOGGLE_HUD);
    }

    @SubscribeEvent
    public static void onRegisterGuiLayers(RegisterGuiLayersEvent event) {
        event.registerAboveAll(LyricsHudOverlay.LAYER_ID, LyricsHudOverlay::render);
    }
}
