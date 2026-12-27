package com.monoflac.mc.common;

import com.monoflac.mc.client.ClientHooks;
import net.minecraft.ChatFormatting;
import net.minecraft.core.BlockPos;
import net.minecraft.core.component.DataComponents;
import net.minecraft.nbt.CompoundTag;
import net.minecraft.network.chat.Component;
import net.minecraft.resources.ResourceLocation;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.InteractionResult;
import net.minecraft.world.InteractionResultHolder;
import net.minecraft.world.entity.player.Player;
import net.minecraft.world.item.Item;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.TooltipFlag;
import net.minecraft.world.item.component.CustomData;
import net.minecraft.world.item.context.UseOnContext;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.neoforged.fml.loading.FMLEnvironment;
import org.jetbrains.annotations.Nullable;

import java.util.List;
import java.util.Optional;

public class PhoneItem extends Item {
    public static final String TAG_PAIRED_SPEAKER = "PairedSpeaker";
    private static final String TAG_X = "x";
    private static final String TAG_Y = "y";
    private static final String TAG_Z = "z";
    private static final String TAG_DIM = "dim";

    public PhoneItem(Properties properties) {
        super(properties);
    }

    @Override
    public InteractionResultHolder<ItemStack> use(Level level, Player player, InteractionHand hand) {
        ItemStack stack = player.getItemInHand(hand);
        if (level.isClientSide && FMLEnvironment.dist.isClient()) {
            ClientDispatch.openPhoneScreen();
        }
        return InteractionResultHolder.sidedSuccess(stack, level.isClientSide);
    }

    @Override
    public InteractionResult useOn(UseOnContext context) {
        Player player = context.getPlayer();
        if (player == null || !player.isShiftKeyDown()) {
            return InteractionResult.PASS;
        }

        Level level = context.getLevel();
        BlockPos pos = context.getClickedPos();
        if (!(level.getBlockState(pos).getBlock() instanceof SpeakerBlock)) {
            return InteractionResult.PASS;
        }

        ItemStack stack = context.getItemInHand();
        ResourceLocation dimensionId = level.dimension().location();
        boolean alreadyPairedHere = isPairedTo(stack, pos, dimensionId);

        if (!level.isClientSide) {
            if (alreadyPairedHere) {
                clearPairedSpeaker(stack);
                player.displayClientMessage(
                        Component.translatable("message.monoflac.speaker_unpaired", pos.getX(), pos.getY(), pos.getZ())
                                .withStyle(ChatFormatting.YELLOW),
                        true
                );
            } else {
                setPairedSpeaker(stack, pos, dimensionId);
                BlockEntity be = level.getBlockEntity(pos);
                if (be instanceof SpeakerBlockEntity speaker && speaker.getOwnerUuid() == null) {
                    speaker.setOwnerUuid(player.getUUID());
                }
                player.displayClientMessage(
                        Component.translatable("message.monoflac.speaker_paired", pos.getX(), pos.getY(), pos.getZ())
                                .withStyle(ChatFormatting.AQUA),
                        true
                );
            }
        } else if (FMLEnvironment.dist.isClient()) {
            ClientDispatch.onSpeakerPaired(alreadyPairedHere ? null : pos);
        }

        return InteractionResult.sidedSuccess(level.isClientSide);
    }

    @Override
    public void appendHoverText(ItemStack stack, TooltipContext context, List<Component> tooltipComponents, TooltipFlag tooltipFlag) {
        Optional<BlockPos> pairedPos = getPairedSpeakerPos(stack);
        if (pairedPos.isPresent()) {
            BlockPos pos = pairedPos.get();
            tooltipComponents.add(
                    Component.translatable("tooltip.monoflac.phone.paired", pos.getX(), pos.getY(), pos.getZ())
                            .withStyle(ChatFormatting.AQUA)
            );
        } else {
            tooltipComponents.add(
                    Component.translatable("tooltip.monoflac.phone.hint")
                            .withStyle(ChatFormatting.GRAY)
            );
        }
        super.appendHoverText(stack, context, tooltipComponents, tooltipFlag);
    }

    public static Optional<BlockPos> getPairedSpeakerPos(ItemStack stack) {
        CustomData customData = stack.get(DataComponents.CUSTOM_DATA);
        if (customData == null) {
            return Optional.empty();
        }
        CompoundTag root = customData.copyTag();
        if (!root.contains(TAG_PAIRED_SPEAKER, CompoundTag.TAG_COMPOUND)) {
            return Optional.empty();
        }
        CompoundTag speakerTag = root.getCompound(TAG_PAIRED_SPEAKER);
        if (!speakerTag.contains(TAG_X) || !speakerTag.contains(TAG_Y) || !speakerTag.contains(TAG_Z)) {
            return Optional.empty();
        }
        return Optional.of(new BlockPos(speakerTag.getInt(TAG_X), speakerTag.getInt(TAG_Y), speakerTag.getInt(TAG_Z)));
    }

    public static Optional<ResourceLocation> getPairedSpeakerDimension(ItemStack stack) {
        CustomData customData = stack.get(DataComponents.CUSTOM_DATA);
        if (customData == null) {
            return Optional.empty();
        }
        CompoundTag root = customData.copyTag();
        if (!root.contains(TAG_PAIRED_SPEAKER, CompoundTag.TAG_COMPOUND)) {
            return Optional.empty();
        }
        String dimStr = root.getCompound(TAG_PAIRED_SPEAKER).getString(TAG_DIM);
        if (dimStr.isEmpty()) {
            return Optional.empty();
        }
        return Optional.ofNullable(ResourceLocation.tryParse(dimStr));
    }

    public static boolean isPairedTo(ItemStack stack, BlockPos pos, ResourceLocation dimensionId) {
        return getPairedSpeakerPos(stack).filter(pos::equals).isPresent()
                && getPairedSpeakerDimension(stack).filter(dimensionId::equals).isPresent();
    }

    public static void setPairedSpeaker(ItemStack stack, BlockPos pos, ResourceLocation dimensionId) {
        CustomData.update(DataComponents.CUSTOM_DATA, stack, tag -> {
            CompoundTag speakerTag = new CompoundTag();
            speakerTag.putInt(TAG_X, pos.getX());
            speakerTag.putInt(TAG_Y, pos.getY());
            speakerTag.putInt(TAG_Z, pos.getZ());
            speakerTag.putString(TAG_DIM, dimensionId.toString());
            tag.put(TAG_PAIRED_SPEAKER, speakerTag);
        });
    }

    public static void clearPairedSpeaker(ItemStack stack) {
        CustomData.update(DataComponents.CUSTOM_DATA, stack, tag -> tag.remove(TAG_PAIRED_SPEAKER));
    }

    /**
     * Separate nested class keeps ClientHooks out of PhoneItem's constant pool on dedicated servers.
     */
    private static final class ClientDispatch {
        private static void openPhoneScreen() {
            ClientHooks.openPhoneScreen();
        }

        private static void onSpeakerPaired(@Nullable BlockPos pos) {
            ClientHooks.onSpeakerPaired(pos);
        }
    }
}
