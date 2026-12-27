package com.monoflac.mc.common;

import com.monoflac.mc.MonoFlacMod;
import net.minecraft.world.item.BlockItem;
import net.minecraft.world.item.Item;
import net.neoforged.bus.api.IEventBus;
import net.neoforged.neoforge.registries.DeferredItem;
import net.neoforged.neoforge.registries.DeferredRegister;

public final class ModItems {
    public static final DeferredRegister.Items ITEMS = DeferredRegister.createItems(MonoFlacMod.MOD_ID);

    public static final DeferredItem<PhoneItem> PHONE = ITEMS.register(
            "phone",
            () -> new PhoneItem(new Item.Properties().stacksTo(1))
    );

    public static final DeferredItem<BlockItem> SPEAKER_ITEM = ITEMS.registerSimpleBlockItem(
            "speaker",
            ModBlocks.SPEAKER
    );

    private ModItems() {
    }

    public static void register(IEventBus eventBus) {
        ITEMS.register(eventBus);
    }
}
