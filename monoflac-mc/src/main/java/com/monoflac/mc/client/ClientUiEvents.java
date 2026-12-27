package com.monoflac.mc.client;

import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.client.audio.LocalPlaybackController;
import com.monoflac.mc.client.ui.CoverTextureCache;
import com.monoflac.mc.client.ui.PhoneScreen;
import com.monoflac.mc.common.ModItems;
import com.monoflac.mc.common.MonoFlacConfig;
import net.minecraft.ChatFormatting;
import net.minecraft.client.Minecraft;
import net.minecraft.network.chat.Component;
import net.minecraft.world.entity.player.Inventory;
import net.minecraft.world.entity.player.Player;
import net.minecraft.world.item.ItemStack;
import net.neoforged.api.distmarker.Dist;
import net.neoforged.bus.api.SubscribeEvent;
import net.neoforged.fml.common.EventBusSubscriber;
import net.neoforged.neoforge.client.event.ClientPlayerNetworkEvent;
import net.neoforged.neoforge.client.event.ClientTickEvent;
import net.neoforged.neoforge.event.level.LevelEvent;

/**
 * Client-only game bus event handler for MonoFLAC keybindings and cover texture cache lifecycle.
 */
@SuppressWarnings("removal")
@EventBusSubscriber(modid = MonoFlacMod.MOD_ID, value = Dist.CLIENT, bus = EventBusSubscriber.Bus.GAME)
public final class ClientUiEvents {

    private ClientUiEvents() {
    }

    @SubscribeEvent
    public static void onClientTick(ClientTickEvent.Post event) {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null || mc.player == null) {
            return;
        }

        while (ModKeyMappings.OPEN_PHONE.consumeClick()) {
            if (mc.screen == null) {
                if (mc.player.isCreative() || hasPhoneInInventory(mc.player)) {
                    mc.setScreen(new PhoneScreen());
                } else {
                    mc.player.displayClientMessage(
                            Component.literal("You need a MonoFLAC Phone in your inventory to open it.")
                                    .withStyle(ChatFormatting.GRAY),
                            true
                    );
                }
            }
        }

        while (ModKeyMappings.PLAY_PAUSE.consumeClick()) {
            LocalPlaybackController.getInstance().togglePlayPause();
        }

        while (ModKeyMappings.TOGGLE_HUD.consumeClick()) {
            if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
                boolean next = !MonoFlacConfig.CLIENT.hudEnabled.get();
                MonoFlacConfig.CLIENT.hudEnabled.set(next);
                MonoFlacConfig.CLIENT.hudEnabled.save();
                mc.player.displayClientMessage(
                        Component.literal("MonoFLAC Lyrics HUD: " + (next ? "ON" : "OFF"))
                                .withStyle(next ? ChatFormatting.AQUA : ChatFormatting.GRAY),
                        true
                );
            }
        }
    }

    @SubscribeEvent
    public static void onClientLoggingOut(ClientPlayerNetworkEvent.LoggingOut event) {
        CoverTextureCache.getInstance().clearAll();
    }

    @SubscribeEvent
    public static void onLevelUnload(LevelEvent.Unload event) {
        if (event.getLevel().isClientSide()) {
            CoverTextureCache.getInstance().clearAll();
        }
    }

    private static boolean hasPhoneInInventory(Player player) {
        Inventory inv = player.getInventory();
        for (ItemStack stack : inv.items) {
            if (!stack.isEmpty() && stack.is(ModItems.PHONE.get())) {
                return true;
            }
        }
        for (ItemStack stack : inv.offhand) {
            if (!stack.isEmpty() && stack.is(ModItems.PHONE.get())) {
                return true;
            }
        }
        return false;
    }
}
