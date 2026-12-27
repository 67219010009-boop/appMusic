package com.monoflac.mc;

import com.mojang.logging.LogUtils;
import com.monoflac.mc.common.ModBlockEntities;
import com.monoflac.mc.common.ModBlocks;
import com.monoflac.mc.common.ModCreativeTabs;
import com.monoflac.mc.common.ModItems;
import com.monoflac.mc.common.MonoFlacConfig;
import net.neoforged.bus.api.IEventBus;
import net.neoforged.fml.ModContainer;
import net.neoforged.fml.common.Mod;
import net.neoforged.fml.config.ModConfig;
import org.slf4j.Logger;

@Mod(MonoFlacMod.MOD_ID)
public class MonoFlacMod {
    public static final String MOD_ID = "monoflac";
    public static final Logger LOGGER = LogUtils.getLogger();

    public MonoFlacMod(IEventBus modEventBus, ModContainer modContainer) {
        ModBlocks.register(modEventBus);
        ModItems.register(modEventBus);
        ModBlockEntities.register(modEventBus);
        ModCreativeTabs.register(modEventBus);

        modContainer.registerConfig(ModConfig.Type.CLIENT, MonoFlacConfig.CLIENT_SPEC);
        modContainer.registerConfig(ModConfig.Type.SERVER, MonoFlacConfig.SERVER_SPEC);

        LOGGER.info("MonoFLAC Phone mod initialized");
    }
}
