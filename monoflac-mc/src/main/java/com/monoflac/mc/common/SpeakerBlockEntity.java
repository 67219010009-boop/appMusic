package com.monoflac.mc.common;

import net.minecraft.core.BlockPos;
import net.minecraft.core.HolderLookup;
import net.minecraft.core.particles.ParticleTypes;
import net.minecraft.nbt.CompoundTag;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.game.ClientGamePacketListener;
import net.minecraft.network.protocol.game.ClientboundBlockEntityDataPacket;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.state.BlockState;
import org.jetbrains.annotations.Nullable;

import java.util.UUID;

public class SpeakerBlockEntity extends BlockEntity {
    private static final String TAG_OWNER_UUID = "OwnerUuid";
    private static final String TAG_PLAYING = "Playing";
    private static final String TAG_CURRENT_TITLE = "CurrentTitle";

    @Nullable
    private UUID ownerUuid;
    private boolean playing;
    private String currentTitle = "";
    private int particleTickCounter;

    public SpeakerBlockEntity(BlockPos pos, BlockState state) {
        super(ModBlockEntities.SPEAKER.get(), pos, state);
    }

    @Nullable
    public UUID getOwnerUuid() {
        return ownerUuid;
    }

    public void setOwnerUuid(@Nullable UUID ownerUuid) {
        this.ownerUuid = ownerUuid;
        syncToClients();
    }

    public boolean isPlaying() {
        return playing;
    }

    public void setPlaying(boolean playing) {
        setPlaybackState(playing, playing ? this.currentTitle : "");
    }

    public String getCurrentTitle() {
        return currentTitle;
    }

    public void setCurrentTitle(String currentTitle) {
        this.currentTitle = currentTitle == null ? "" : currentTitle;
        syncToClients();
    }

    public void setPlaybackState(boolean playing, String title) {
        String normalizedTitle = title == null ? "" : title;
        boolean changed = (this.playing != playing) || !this.currentTitle.equals(normalizedTitle);
        this.playing = playing;
        this.currentTitle = normalizedTitle;

        if (level != null && !level.isClientSide) {
            BlockState state = getBlockState();
            if (state.hasProperty(SpeakerBlock.PLAYING) && state.getValue(SpeakerBlock.PLAYING) != playing) {
                level.setBlock(worldPosition, state.setValue(SpeakerBlock.PLAYING, playing), Block.UPDATE_ALL);
            }
        }
        if (changed) {
            syncToClients();
        }
    }

    private void syncToClients() {
        setChanged();
        if (level != null && !level.isClientSide) {
            BlockState state = getBlockState();
            level.sendBlockUpdated(worldPosition, state, state, Block.UPDATE_ALL);
        }
    }

    @Override
    protected void saveAdditional(CompoundTag tag, HolderLookup.Provider registries) {
        super.saveAdditional(tag, registries);
        if (ownerUuid != null) {
            tag.putUUID(TAG_OWNER_UUID, ownerUuid);
        }
        tag.putBoolean(TAG_PLAYING, playing);
        tag.putString(TAG_CURRENT_TITLE, currentTitle);
    }

    @Override
    protected void loadAdditional(CompoundTag tag, HolderLookup.Provider registries) {
        super.loadAdditional(tag, registries);
        ownerUuid = tag.hasUUID(TAG_OWNER_UUID) ? tag.getUUID(TAG_OWNER_UUID) : null;
        playing = tag.getBoolean(TAG_PLAYING);
        currentTitle = tag.getString(TAG_CURRENT_TITLE);
    }

    @Override
    public CompoundTag getUpdateTag(HolderLookup.Provider registries) {
        return saveWithoutMetadata(registries);
    }

    @Nullable
    @Override
    public Packet<ClientGamePacketListener> getUpdatePacket() {
        return ClientboundBlockEntityDataPacket.create(this);
    }

    public static void clientTick(Level level, BlockPos pos, BlockState state, SpeakerBlockEntity speaker) {
        boolean active = speaker.playing || (state.hasProperty(SpeakerBlock.PLAYING) && state.getValue(SpeakerBlock.PLAYING));
        if (!active) {
            speaker.particleTickCounter = 0;
            return;
        }
        speaker.particleTickCounter++;
        if (speaker.particleTickCounter % 12 == 0) {
            double x = pos.getX() + 0.5 + (level.random.nextDouble() - 0.5) * 0.4;
            double y = pos.getY() + 1.05;
            double z = pos.getZ() + 0.5 + (level.random.nextDouble() - 0.5) * 0.4;
            double noteColor = level.random.nextInt(24) / 24.0;
            level.addParticle(ParticleTypes.NOTE, x, y, z, noteColor, 0.0, 0.0);
        }
    }
}
