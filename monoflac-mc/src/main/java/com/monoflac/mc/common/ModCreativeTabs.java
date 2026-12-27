package com.monoflac.mc.common;

import com.monoflac.mc.MonoFlacMod;
import net.minecraft.core.registries.Registries;
import net.minecraft.network.chat.Component;
import net.minecraft.world.item.CreativeModeTab;
import net.minecraft.world.item.ItemStack;
import net.neoforged.bus.api.IEventBus;
import net.neoforged.neoforge.registries.DeferredHolder;
import net.neoforged.neoforge.registries.DeferredRegister;

public final class ModCreativeTabs {
    public static final DeferredRegister<CreativeModeTab> CREATIVE_MODE_TABS =
            DeferredRegister.create(Registries.CREATIVE_MODE_TAB, MonoFlacMod.MOD_ID);

    public static final DeferredHolder<CreativeModeTab, CreativeModeTab> MONOFLAC_TAB =
            CREATIVE_MODE_TABS.register("monoflac_tab", () -> CreativeModeTab.builder()
                    .title(Component.translatable("itemGroup.monoflac"))
                    .icon(() -> new ItemStack(ModItems.PHONE.get()))
                    .displayItems((parameters, output) -> {
                        output.accept(ModItems.PHONE.get());
                        output.accept(ModItems.SPEAKER_ITEM.get());
                    })
                    .build());

    private ModCreativeTabs() {
    }

    public static void register(IEventBus eventBus) {
        CREATIVE_MODE_TABS.register(eventBus);
    }
}
