package com.monoflac.mc.client.ui;

import com.mojang.blaze3d.platform.NativeImage;
import com.mojang.blaze3d.systems.RenderSystem;
import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.audio.TrackInfo;
import com.monoflac.mc.client.audio.LocalPlaybackController;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.texture.DynamicTexture;
import net.minecraft.resources.ResourceLocation;
import org.jetbrains.annotations.Nullable;

import java.io.ByteArrayInputStream;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Client-only singleton LRU texture cache (max 16 GPU textures) for track album cover art.
 * Decodes PNG bytes via {@link NativeImage} into {@link DynamicTexture} on the render thread
 * and cleanly releases all textures on disconnect/world unload.
 */
public final class CoverTextureCache {

    private static final int MAX_TEXTURES = 16;
    private static final int MAX_NO_COVER_ENTRIES = 256;

    private static final CoverTextureCache INSTANCE = new CoverTextureCache();

    private final LinkedHashMap<String, ResourceLocation> textures = new LinkedHashMap<>(24, 0.75f, true);
    private final Set<String> pendingPaths = new HashSet<>();
    private final Set<String> noCoverPaths = new HashSet<>();
    private long cacheGeneration = 0L;

    private CoverTextureCache() {
    }

    public static CoverTextureCache getInstance() {
        return INSTANCE;
    }

    /**
     * Returns the cached GPU {@link ResourceLocation} for {@code track}, or {@code null} while
     * cover art is loading (or unavailable). Triggers at most one async extraction request per path.
     */
    @Nullable
    public ResourceLocation getOrRequest(@Nullable TrackInfo track) {
        if (track == null) {
            return null;
        }
        String path = track.path();
        if (path == null || path.isEmpty()) {
            return null;
        }

        final long gen;
        synchronized (this) {
            ResourceLocation existing = textures.get(path);
            if (existing != null) {
                return existing;
            }
            if (noCoverPaths.contains(path) || pendingPaths.contains(path)) {
                return null;
            }
            pendingPaths.add(path);
            gen = cacheGeneration;
        }

        LocalPlaybackController.getInstance().requestCoverArt(track, pngBytes -> handleCoverBytes(path, gen, pngBytes));

        synchronized (this) {
            return textures.get(path);
        }
    }

    private void handleCoverBytes(String path, long expectedGen, @Nullable byte[] pngBytes) {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null) {
            synchronized (this) {
                if (cacheGeneration == expectedGen) {
                    pendingPaths.remove(path);
                }
            }
            return;
        }

        Runnable uploadTask = () -> uploadOnRenderThread(mc, path, expectedGen, pngBytes);
        if (RenderSystem.isOnRenderThread()) {
            uploadTask.run();
        } else {
            mc.execute(uploadTask);
        }
    }

    private void uploadOnRenderThread(Minecraft mc, String path, long expectedGen, @Nullable byte[] pngBytes) {
        synchronized (this) {
            if (cacheGeneration != expectedGen) {
                return;
            }
        }

        if (pngBytes == null || pngBytes.length == 0) {
            synchronized (this) {
                if (cacheGeneration == expectedGen) {
                    pendingPaths.remove(path);
                    recordNoCoverLocked(path);
                }
            }
            return;
        }

        NativeImage image = null;
        ResourceLocation registered = null;
        try (ByteArrayInputStream in = new ByteArrayInputStream(pngBytes)) {
            image = NativeImage.read(in);
            DynamicTexture dynamicTexture = new DynamicTexture(image);
            // DynamicTexture now owns image and will close it on release()
            image = null;
            registered = mc.getTextureManager().register("monoflac_cover", dynamicTexture);
        } catch (Exception e) {
            MonoFlacMod.LOGGER.debug("Failed to decode cover art texture for {}", path, e);
            if (image != null) {
                image.close();
            }
            synchronized (this) {
                if (cacheGeneration == expectedGen) {
                    pendingPaths.remove(path);
                    recordNoCoverLocked(path);
                }
            }
            return;
        }

        List<ResourceLocation> toRelease = new ArrayList<>();
        synchronized (this) {
            if (cacheGeneration != expectedGen) {
                toRelease.add(registered);
            } else {
                pendingPaths.remove(path);
                noCoverPaths.remove(path);

                ResourceLocation previous = textures.put(path, registered);
                if (previous != null && !previous.equals(registered)) {
                    toRelease.add(previous);
                }

                while (textures.size() > MAX_TEXTURES) {
                    Iterator<Map.Entry<String, ResourceLocation>> it = textures.entrySet().iterator();
                    if (!it.hasNext()) {
                        break;
                    }
                    Map.Entry<String, ResourceLocation> eldest = it.next();
                    it.remove();
                    toRelease.add(eldest.getValue());
                }
            }
        }

        for (ResourceLocation loc : toRelease) {
            releaseTextureSafe(mc, loc);
        }
    }

    private void recordNoCoverLocked(String path) {
        if (noCoverPaths.size() >= MAX_NO_COVER_ENTRIES) {
            noCoverPaths.clear();
        }
        noCoverPaths.add(path);
    }

    /**
     * Releases all cached {@link DynamicTexture}s from GPU memory cleanly on disconnect/world unload.
     */
    public void clearAll() {
        List<ResourceLocation> toRelease;
        synchronized (this) {
            cacheGeneration++;
            toRelease = new ArrayList<>(textures.values());
            textures.clear();
            pendingPaths.clear();
            noCoverPaths.clear();
        }

        if (toRelease.isEmpty()) {
            return;
        }

        Minecraft mc = Minecraft.getInstance();
        if (mc == null) {
            return;
        }

        Runnable releaseTask = () -> {
            for (ResourceLocation loc : toRelease) {
                releaseTextureSafe(mc, loc);
            }
        };
        if (RenderSystem.isOnRenderThread()) {
            releaseTask.run();
        } else {
            mc.execute(releaseTask);
        }
    }

    private static void releaseTextureSafe(Minecraft mc, ResourceLocation loc) {
        try {
            mc.getTextureManager().release(loc);
        } catch (Exception e) {
            MonoFlacMod.LOGGER.debug("Failed to release cover texture {}", loc, e);
        }
    }
}
