package com.monoflac.mc.client.ui;

import com.mojang.blaze3d.systems.RenderSystem;
import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.audio.EqualizerDsp;
import com.monoflac.mc.audio.LrcParser;
import com.monoflac.mc.audio.TrackInfo;
import com.monoflac.mc.client.audio.LocalPlaybackController;
import com.monoflac.mc.common.MonoFlacConfig;
import net.minecraft.Util;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.Font;
import net.minecraft.client.gui.GuiGraphics;
import net.minecraft.client.gui.components.EditBox;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.client.resources.sounds.SimpleSoundInstance;
import net.minecraft.core.BlockPos;
import net.minecraft.network.chat.Component;
import net.minecraft.resources.ResourceLocation;
import net.minecraft.sounds.SoundEvents;
import net.minecraft.util.FormattedCharSequence;
import org.jetbrains.annotations.Nullable;
import org.lwjgl.glfw.GLFW;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * In-game MonoFLAC Smartphone UI featuring Studio Dark aesthetics, Now Playing controls,
 * searchable Library, Apple Music-style syllable-timed Lyrics, and a 10-band Graphic Equalizer.
 */
public class PhoneScreen extends Screen {

    private enum Tab {
        PLAY("Play"),
        LIBRARY("Library"),
        LYRICS("Lyrics"),
        EQ("EQ");

        final String label;

        Tab(String label) {
            this.label = label;
        }
    }

    // Studio Dark palette
    private static final int COL_BACKDROP = 0x44000000;
    private static final int COL_SHADOW = 0x66000000;
    private static final int COL_BEZEL = 0xFF07090C;
    private static final int COL_BODY = 0xF20B0D10;
    private static final int COL_CHROME = 0xFF0E1117;
    private static final int COL_CARD = 0xFF14181F;
    private static final int COL_CARD_HOVER = 0xFF1B212C;
    private static final int COL_CARD_ACTIVE = 0xFF17253B;
    private static final int COL_BORDER = 0xFF252D3D;
    private static final int COL_DIVIDER = 0xFF1D2432;
    private static final int COL_ACCENT = 0xFF5B9CF6;
    private static final int COL_ACCENT_DARK = 0xFF1A2D4A;
    private static final int COL_ACCENT_HOVER = 0xFF74AEFF;
    private static final int COL_TEXT = 0xFFE8ECF2;
    private static final int COL_WHITE = 0xFFFFFFFF;
    private static final int COL_SECONDARY = 0xFF9BA5B4;
    private static final int COL_MUTED = 0xFF636D7E;
    private static final int COL_UNSUNG = 0xFF7D889B;
    private static final int COL_PAST_LYRIC = 0xFF555E6E;
    private static final int COL_ROMAJI = 0xFF9BC4FC;
    private static final int COL_THAI = 0xFFC4D0E3;
    private static final int COL_GREEN = 0xFF34D399;
    private static final int COL_AMBER = 0xFFFBBF24;
    private static final int COL_WARN_BG = 0xFF2B1418;
    private static final int COL_WARN_BORDER = 0xFF7F1D1D;
    private static final int COL_WARN_TEXT = 0xFFFCA5A5;
    private static final int COL_TRACK_BG = 0xFF1E2430;

    private static final int BEZEL = 5;
    private static final int STATUS_BAR_H = 18;
    private static final int NAV_BAR_H = 26;
    private static final long MANUAL_SCROLL_PAUSE_MS = 4500L;

    private static Tab activeTab = Tab.PLAY;
    private static String persistedSearch = "";

    // Computed phone geometry
    private int phoneX, phoneY, phoneW, phoneH;
    private int screenX, screenY, screenW, screenH;
    private int contentX, contentY, contentW, contentH;

    // Library tab state
    private EditBox searchBox;
    private float libraryScrollY = 0.0f;
    private int libraryMaxScroll = 0;

    // Now Playing interactive drag state
    private boolean draggingSeek = false;
    private double dragSeekFrac = 0.0;
    private boolean draggingVolume = false;

    // Lyrics tab smooth scroll & seek hitboxes
    private float lyricsScrollY = 0.0f;
    private int lyricsMaxScroll = 0;
    private long manualLyricScrollUntilMs = 0L;
    private long lastFrameNanos = 0L;
    private String lastLyricsTrackPath = "";
    private final List<LyricHitBox> lyricHitBoxes = new ArrayList<>();

    // EQ tab interactive drag state (-1 = none, 0 = Preamp, 1..10 = bands 0..9)
    private int draggingEqCol = -1;

    // Cached dynamic rectangles computed during render/layout for accurate hit testing
    private final Rect seekBarRect = new Rect();
    private final Rect volumeBarRect = new Rect();
    private final Rect modeToggleRect = new Rect();
    private final Rect unpairBtnRect = new Rect();
    private final Rect[] transportRects = new Rect[6]; // SHF, PREV, PLAY, STOP, NEXT, RPT

    private final Rect reloadBtnRect = new Rect();
    private final Rect folderBtnRect = new Rect();
    private final Rect libraryListRect = new Rect();

    private final Rect chipRoRect = new Rect();
    private final Rect chipThRect = new Rect();
    private final Rect chipEnRect = new Rect();
    private final Rect chipHudRect = new Rect();
    private final Rect lyricsViewRect = new Rect();

    private final Rect eqToggleRect = new Rect();
    private final Rect eqPresetRect = new Rect();
    private final Rect eqResetRect = new Rect();
    private final Rect eqSliderAreaRect = new Rect();

    public PhoneScreen() {
        super(Component.translatable("screen.monoflac.phone.title"));
        for (int i = 0; i < transportRects.length; i++) {
            transportRects[i] = new Rect();
        }
    }

    @Override
    public boolean isPauseScreen() {
        return false;
    }

    @Override
    protected void init() {
        super.init();

        phoneW = Math.min(234, Math.max(190, this.width - 16));
        phoneH = Math.min(340, Math.max(180, this.height - 20));
        phoneX = (this.width - phoneW) / 2;
        phoneY = (this.height - phoneH) / 2;

        screenX = phoneX + BEZEL;
        screenY = phoneY + BEZEL;
        screenW = phoneW - BEZEL * 2;
        screenH = phoneH - BEZEL * 2;

        contentX = screenX;
        contentY = screenY + STATUS_BAR_H;
        contentW = screenW;
        contentH = screenH - STATUS_BAR_H - NAV_BAR_H;

        int pad = 8;
        int btnW = 38;
        int gap = 3;
        int searchW = Math.max(60, contentW - pad * 2 - btnW * 2 - gap * 2);
        int toolbarY = contentY + 6;

        searchBox = new EditBox(
                this.font,
                contentX + pad + 4,
                toolbarY + 4,
                searchW - 8,
                12,
                Component.literal("Search tracks")
        );
        searchBox.setBordered(false);
        searchBox.setMaxLength(128);
        searchBox.setTextColor(COL_TEXT);
        searchBox.setTextColorUneditable(COL_MUTED);
        searchBox.setHint(Component.literal("Search title, artist...").withColor(COL_MUTED));
        searchBox.setValue(persistedSearch);
        searchBox.setResponder(val -> {
            persistedSearch = val == null ? "" : val;
            libraryScrollY = 0.0f;
        });
        addRenderableWidget(searchBox);
        updateSearchBoxVisibility();

        LocalPlaybackController controller = LocalPlaybackController.getInstance();
        controller.ensureConfigSynced();
        if (controller.getTracks().isEmpty() && !controller.isScanning()) {
            controller.refreshLibraryAsync();
        }

        lastFrameNanos = System.nanoTime();
    }

    private void updateSearchBoxVisibility() {
        if (searchBox == null) {
            return;
        }
        boolean isLib = activeTab == Tab.LIBRARY;
        searchBox.visible = isLib;
        searchBox.active = isLib;
        if (!isLib) {
            searchBox.setFocused(false);
            if (this.getFocused() == searchBox) {
                this.setFocused(null);
            }
        }
    }

    private void switchTab(Tab tab) {
        if (activeTab == tab) {
            return;
        }
        activeTab = tab;
        draggingSeek = false;
        draggingVolume = false;
        draggingEqCol = -1;
        updateSearchBoxVisibility();
        playClickSound();
    }

    @Override
    public void renderBackground(GuiGraphics guiGraphics, int mouseX, int mouseY, float partialTick) {
        // Subtle dim without world blur so live Minecraft world stays crisp behind the phone
        guiGraphics.fill(0, 0, this.width, this.height, COL_BACKDROP);
    }

    @Override
    public void render(GuiGraphics gg, int mouseX, int mouseY, float partialTick) {
        long nowNanos = System.nanoTime();
        float dtSec = lastFrameNanos == 0L ? 0.016f : Math.min(0.1f, (nowNanos - lastFrameNanos) / 1_000_000_000.0f);
        lastFrameNanos = nowNanos;

        renderBackground(gg, mouseX, mouseY, partialTick);

        LocalPlaybackController controller = LocalPlaybackController.getInstance();

        drawPhoneFrame(gg);
        drawTopStatusBar(gg, controller);

        switch (activeTab) {
            case PLAY -> renderNowPlayingTab(gg, controller, mouseX, mouseY);
            case LIBRARY -> renderLibraryTab(gg, controller, mouseX, mouseY);
            case LYRICS -> renderLyricsTab(gg, controller, mouseX, mouseY, dtSec);
            case EQ -> renderEqTab(gg, controller, mouseX, mouseY);
        }

        drawBottomNavBar(gg, mouseX, mouseY);

        // Render active widgets (search EditBox when Library tab is open)
        if (searchBox != null && searchBox.visible) {
            searchBox.render(gg, mouseX, mouseY, partialTick);
        }
    }

    // =========================================================================
    // Phone Frame, Status Bar & Navigation Bar
    // =========================================================================

    private void drawPhoneFrame(GuiGraphics gg) {
        // Drop shadow
        gg.fill(phoneX + 3, phoneY + 4, phoneX + phoneW + 3, phoneY + phoneH + 4, COL_SHADOW);

        // Outer metallic frame (1px cut corners)
        gg.fill(phoneX + 2, phoneY, phoneX + phoneW - 2, phoneY + phoneH, COL_BORDER);
        gg.fill(phoneX, phoneY + 2, phoneX + phoneW, phoneY + phoneH - 2, COL_BORDER);
        gg.fill(phoneX + 1, phoneY + 1, phoneX + phoneW - 1, phoneY + phoneH - 1, COL_BORDER);

        // Inner dark bezel
        gg.fill(phoneX + 1, phoneY + 2, phoneX + phoneW - 1, phoneY + phoneH - 2, COL_BEZEL);
        gg.fill(phoneX + 2, phoneY + 1, phoneX + phoneW - 2, phoneY + phoneH - 1, COL_BEZEL);

        // Screen surface
        gg.fill(screenX, screenY, screenX + screenW, screenY + screenH, COL_BODY);

        // Top earpiece notch
        int notchW = 34;
        int notchX = phoneX + (phoneW - notchW) / 2;
        gg.fill(notchX, phoneY + 2, notchX + notchW, phoneY + 4, 0xFF1F2736);

        // Bottom home indicator pill
        int homeW = 46;
        int homeX = phoneX + (phoneW - homeW) / 2;
        gg.fill(homeX, phoneY + phoneH - 3, homeX + homeW, phoneY + phoneH - 2, 0xFF333D52);
    }

    private void drawTopStatusBar(GuiGraphics gg, LocalPlaybackController controller) {
        gg.fill(screenX, screenY, screenX + screenW, screenY + STATUS_BAR_H, COL_CHROME);
        gg.fill(screenX, screenY + STATUS_BAR_H - 1, screenX + screenW, screenY + STATUS_BAR_H, COL_DIVIDER);

        int textY = screenY + 5;

        // Left: In-game Minecraft clock HH:mm
        String clock = formatMinecraftClock();
        gg.drawString(this.font, clock, screenX + 6, textY, COL_TEXT, false);

        // Center: MonoFLAC subtle wordmark
        String brand = "MonoFLAC";
        int brandW = this.font.width(brand);
        gg.drawString(this.font, brand, screenX + (screenW - brandW) / 2, textY, COL_MUTED, false);

        // Right: playback dot + mode badge
        int dotColor = controller.isPlaying() ? COL_GREEN : (controller.isPaused() ? COL_AMBER : COL_MUTED);
        int dotRight = screenX + screenW - 6;
        gg.fill(dotRight - 5, screenY + 6, dotRight, screenY + 11, dotColor);

        String modeLabel;
        boolean accentBadge;
        if (!controller.isSpeakerMode()) {
            modeLabel = "2D HP";
            accentBadge = false;
        } else if (controller.getPairedSpeakerPos() != null) {
            modeLabel = "3D BLK";
            accentBadge = true;
        } else {
            modeLabel = "3D SPK";
            accentBadge = true;
        }

        int badgeW = this.font.width(modeLabel) + 6;
        int badgeX = dotRight - 9 - badgeW;
        int badgeY = screenY + 3;
        int badgeH = 12;
        gg.fill(badgeX, badgeY, badgeX + badgeW, badgeY + badgeH, accentBadge ? COL_ACCENT_DARK : COL_CARD);
        drawOutline(gg, badgeX, badgeY, badgeW, badgeH, accentBadge ? COL_ACCENT : COL_BORDER);
        gg.drawString(this.font, modeLabel, badgeX + 3, badgeY + 2, accentBadge ? COL_ACCENT : COL_SECONDARY, false);
    }

    private void drawBottomNavBar(GuiGraphics gg, int mouseX, int mouseY) {
        int navY = screenY + screenH - NAV_BAR_H;
        gg.fill(screenX, navY, screenX + screenW, screenY + screenH, COL_CHROME);
        gg.fill(screenX, navY, screenX + screenW, navY + 1, COL_DIVIDER);

        Tab[] tabs = Tab.values();
        int tabCount = tabs.length;
        for (int i = 0; i < tabCount; i++) {
            int tx0 = screenX + (i * screenW) / tabCount;
            int tx1 = screenX + ((i + 1) * screenW) / tabCount;
            int tw = tx1 - tx0;
            Tab tab = tabs[i];
            boolean selected = (tab == activeTab);
            boolean hovered = mouseX >= tx0 && mouseX < tx1 && mouseY >= navY && mouseY < screenY + screenH;

            if (selected) {
                gg.fill(tx0, navY + 1, tx1, screenY + screenH, 0xFF131B28);
                gg.fill(tx0 + 6, navY, tx1 - 6, navY + 2, COL_ACCENT);
            } else if (hovered) {
                gg.fill(tx0, navY + 1, tx1, screenY + screenH, 0xFF131720);
            }

            int labelW = this.font.width(tab.label);
            int labelX = tx0 + (tw - labelW) / 2;
            int labelY = navY + (NAV_BAR_H - 8) / 2 + 1;
            int textColor = selected ? COL_ACCENT : (hovered ? COL_TEXT : COL_SECONDARY);
            gg.drawString(this.font, tab.label, labelX, labelY, textColor, false);
        }
    }

    // =========================================================================
    // Tab 1: Now Playing
    // =========================================================================

    private void renderNowPlayingTab(GuiGraphics gg, LocalPlaybackController controller, int mouseX, int mouseY) {
        TrackInfo track = controller.getCurrentTrack();
        boolean ffmpegMissing = !controller.isFfmpegAvailable();
        BlockPos pairedPos = controller.getPairedSpeakerPos();
        boolean hasPaired = pairedPos != null;

        int pad = 10;
        int curY = contentY + 6;
        int innerW = contentW - pad * 2;

        // FFmpeg missing banner
        if (ffmpegMissing) {
            int bannerH = 18;
            gg.fill(contentX + pad, curY, contentX + contentW - pad, curY + bannerH, COL_WARN_BG);
            drawOutline(gg, contentX + pad, curY, innerW, bannerH, COL_WARN_BORDER);
            String warn = elide("! FFmpeg missing — check config", innerW - 8);
            gg.drawString(this.font, warn, contentX + pad + 4, curY + 5, COL_WARN_TEXT, false);
            curY += bannerH + 5;
        }

        // Compute dynamic cover art size so everything fits cleanly even at large GUI scale
        int bottomReserve = 148 + (hasPaired ? 16 : 0);
        int availForArt = (contentY + contentH - 4) - curY - bottomReserve;
        int artSize = Math.max(42, Math.min(104, availForArt));

        // Album Cover Art
        int artX = contentX + (contentW - artSize) / 2;
        int artY = curY;
        gg.fill(artX - 2, artY - 2, artX + artSize + 2, artY + artSize + 2, COL_CARD);
        drawOutline(gg, artX - 2, artY - 2, artSize + 4, artSize + 4, COL_BORDER);

        ResourceLocation coverTex = CoverTextureCache.getInstance().getOrRequest(track);
        if (coverTex != null) {
            RenderSystem.enableBlend();
            RenderSystem.defaultBlendFunc();
            gg.blit(coverTex, artX, artY, 0.0f, 0.0f, artSize, artSize, artSize, artSize);
            RenderSystem.disableBlend();
        } else {
            drawVinylFallback(gg, artX, artY, artSize);
        }
        curY += artSize + 7;

        // Track Title & Artist
        String title = track == null
                ? "No Track Playing"
                : (track.title().isEmpty() ? "Untitled Track" : track.title());
        String artist = track == null
                ? "Open Library to choose music"
                : (track.artist().isEmpty() ? "Unknown Artist" : track.artist());

        String elidedTitle = elide(title, innerW);
        gg.drawString(this.font, elidedTitle, contentX + (contentW - this.font.width(elidedTitle)) / 2, curY, COL_TEXT, false);
        curY += 11;

        String elidedArtist = elide(artist, innerW);
        gg.drawString(this.font, elidedArtist, contentX + (contentW - this.font.width(elidedArtist)) / 2, curY, COL_SECONDARY, false);
        curY += 11;

        // Format specification badge
        String spec = track != null ? track.formatSpec() : (controller.isScanning() ? "Scanning..." : "FLAC / MP3 / WAV / OGG");
        spec = elide(spec, innerW - 10);
        int specW = this.font.width(spec) + 10;
        int specX = contentX + (contentW - specW) / 2;
        gg.fill(specX, curY, specX + specW, curY + 12, COL_CARD);
        drawOutline(gg, specX, curY, specW, 12, COL_BORDER);
        gg.drawString(this.font, spec, specX + 5, curY + 2, track != null ? COL_ACCENT : COL_MUTED, false);
        curY += 16;

        // Interactive Seek Bar
        double duration = controller.getDurationSec();
        double currentPos = draggingSeek ? (dragSeekFrac * duration) : controller.getPositionSec();
        double frac = (duration > 0.0) ? clamp01(currentPos / duration) : 0.0;

        int barX = contentX + pad;
        int barW = innerW;
        int barY = curY + 3;
        seekBarRect.set(barX, curY - 2, barW, 12);

        boolean seekHovered = seekBarRect.contains(mouseX, mouseY) || draggingSeek;
        gg.fill(barX, barY, barX + barW, barY + 4, COL_TRACK_BG);
        int fillW = (int) Math.round(barW * frac);
        if (fillW > 0) {
            gg.fill(barX, barY, barX + fillW, barY + 4, seekHovered ? COL_ACCENT_HOVER : COL_ACCENT);
        }
        int knobX = barX + Math.max(0, Math.min(barW - 1, fillW));
        int knobR = seekHovered ? 3 : 2;
        gg.fill(knobX - knobR, barY + 2 - knobR, knobX + knobR + 1, barY + 2 + knobR + 1, COL_WHITE);
        curY += 10;

        // Time elapsed / total labels
        String elapsedStr = TrackInfo.formatSeconds(currentPos);
        String totalStr = TrackInfo.formatSeconds(duration);
        gg.drawString(this.font, elapsedStr, barX, curY, COL_SECONDARY, false);
        gg.drawString(this.font, totalStr, barX + barW - this.font.width(totalStr), curY, COL_MUTED, false);
        curY += 12;

        // Transport Buttons Row: [SHF] [|<] [PLAY/PAUSE] [STOP] [>|] [RPT]
        int btnH = 20;
        int[] btnWidths = {28, 26, 36, 26, 26, 30};
        int totalBtnW = 0;
        for (int w : btnWidths) {
            totalBtnW += w;
        }
        int btnGap = Math.max(2, (innerW - totalBtnW) / (btnWidths.length - 1));
        int rowTotalW = totalBtnW + btnGap * (btnWidths.length - 1);
        int bx = contentX + (contentW - rowTotalW) / 2;

        for (int i = 0; i < 6; i++) {
            int bw = btnWidths[i];
            transportRects[i].set(bx, curY, bw, btnH);
            boolean hovered = transportRects[i].contains(mouseX, mouseY);

            if (i == 2) {
                // Play / Pause primary accent button
                int bg = hovered ? COL_ACCENT_HOVER : COL_ACCENT;
                gg.fill(bx, curY, bx + bw, curY + btnH, bg);
                if (controller.isPlaying()) {
                    drawPauseIcon(gg, bx + bw / 2, curY + btnH / 2, COL_BEZEL);
                } else {
                    drawPlayIcon(gg, bx + bw / 2, curY + btnH / 2, COL_BEZEL);
                }
            } else {
                boolean activeToggle = (i == 0 && controller.isShuffle())
                        || (i == 5 && controller.getPlayMode() != LocalPlaybackController.PlayMode.OFF);
                int bg = activeToggle ? COL_ACCENT_DARK : (hovered ? COL_CARD_HOVER : COL_CARD);
                int border = activeToggle ? COL_ACCENT : COL_BORDER;
                gg.fill(bx, curY, bx + bw, curY + btnH, bg);
                drawOutline(gg, bx, curY, bw, btnH, border);

                int fg = activeToggle ? COL_ACCENT : (hovered ? COL_WHITE : COL_TEXT);
                switch (i) {
                    case 0 -> drawCenteredText(gg, "SHF", bx, curY + 6, bw, fg);
                    case 1 -> drawSkipIcon(gg, bx + bw / 2, curY + btnH / 2, false, fg);
                    case 3 -> drawStopIcon(gg, bx + bw / 2, curY + btnH / 2, fg);
                    case 4 -> drawSkipIcon(gg, bx + bw / 2, curY + btnH / 2, true, fg);
                    case 5 -> {
                        String rptLabel = switch (controller.getPlayMode()) {
                            case OFF -> "OFF";
                            case LOOP_ALL -> "ALL";
                            case REPEAT_ONE -> "1";
                        };
                        drawCenteredText(gg, rptLabel, bx, curY + 6, bw, fg);
                    }
                    default -> {
                    }
                }
            }
            bx += bw + btnGap;
        }
        curY += btnH + 9;

        // Volume Slider Row
        double vol = controller.getVolume();
        String volLabel = "VOL";
        String volPct = Math.round(vol * 100.0) + "%";
        int volLabelW = this.font.width(volLabel) + 5;
        int volPctW = 28;
        int volBarX = barX + volLabelW;
        int volBarW = Math.max(40, innerW - volLabelW - volPctW);
        int volBarY = curY + 3;
        volumeBarRect.set(volBarX, curY - 2, volBarW, 12);

        boolean volHovered = volumeBarRect.contains(mouseX, mouseY) || draggingVolume;
        gg.drawString(this.font, volLabel, barX, curY + 1, COL_MUTED, false);
        gg.fill(volBarX, volBarY, volBarX + volBarW, volBarY + 4, COL_TRACK_BG);
        int volFillW = (int) Math.round(volBarW * vol);
        if (volFillW > 0) {
            gg.fill(volBarX, volBarY, volBarX + volFillW, volBarY + 4, volHovered ? COL_ACCENT_HOVER : COL_ACCENT);
        }
        int volKnobX = volBarX + Math.max(0, Math.min(volBarW - 1, volFillW));
        gg.fill(volKnobX - 2, volBarY - 1, volKnobX + 3, volBarY + 5, COL_WHITE);
        gg.drawString(this.font, volPct, barX + innerW - this.font.width(volPct), curY + 1, COL_SECONDARY, false);
        curY += 16;

        // Output Mode Toggle (2D Headphones / 3D Speaker)
        boolean spkMode = controller.isSpeakerMode();
        int modeH = 18;
        modeToggleRect.set(barX, curY, innerW, modeH);
        boolean modeHover = modeToggleRect.contains(mouseX, mouseY);
        gg.fill(barX, curY, barX + innerW, curY + modeH, spkMode ? COL_ACCENT_DARK : (modeHover ? COL_CARD_HOVER : COL_CARD));
        drawOutline(gg, barX, curY, innerW, modeH, spkMode ? COL_ACCENT : COL_BORDER);
        String modeText = spkMode ? "Output: 3D Speaker" : "Output: 2D Headphones";
        drawCenteredText(gg, modeText, barX, curY + 5, innerW, spkMode ? COL_ACCENT : COL_TEXT);
        curY += modeH + 4;

        // Paired SpeakerBlock row + Unpair click
        if (hasPaired) {
            int pairH = 14;
            int unpairW = 40;
            unpairBtnRect.set(barX + innerW - unpairW, curY, unpairW, pairH);
            boolean unpairHover = unpairBtnRect.contains(mouseX, mouseY);

            String coordText = elide(
                    "Paired: " + pairedPos.getX() + ", " + pairedPos.getY() + ", " + pairedPos.getZ(),
                    innerW - unpairW - 4
            );
            gg.drawString(this.font, coordText, barX + 2, curY + 3, COL_ACCENT, false);

            gg.fill(unpairBtnRect.x, unpairBtnRect.y, unpairBtnRect.right(), unpairBtnRect.bottom(),
                    unpairHover ? 0xFF3E1B22 : COL_WARN_BG);
            drawOutline(gg, unpairBtnRect.x, unpairBtnRect.y, unpairBtnRect.w, unpairBtnRect.h, COL_WARN_BORDER);
            drawCenteredText(gg, "Unpair", unpairBtnRect.x, unpairBtnRect.y + 3, unpairBtnRect.w, COL_WARN_TEXT);
        } else {
            unpairBtnRect.clear();
        }
    }

    private void drawVinylFallback(GuiGraphics gg, int x, int y, int size) {
        gg.fill(x, y, x + size, y + size, 0xFF10141B);
        int cx = x + size / 2;
        int cy = y + size / 2;
        int outerR = Math.max(12, (size / 2) - 4);
        drawFilledCircle(gg, cx, cy, outerR, 0xFF1A202C);
        drawFilledCircle(gg, cx, cy, outerR - 3, 0xFF11151D);
        drawFilledCircle(gg, cx, cy, Math.max(8, outerR * 2 / 3), 0xFF1C2330);
        drawFilledCircle(gg, cx, cy, Math.max(6, outerR * 2 / 3 - 2), 0xFF11151D);
        int labelR = Math.max(6, outerR / 3);
        drawFilledCircle(gg, cx, cy, labelR, COL_ACCENT_DARK);
        drawFilledCircle(gg, cx, cy, Math.max(3, labelR - 2), COL_ACCENT);
        drawFilledCircle(gg, cx, cy, Math.max(1, labelR / 3), COL_BODY);
    }

    // =========================================================================
    // Tab 2: Library
    // =========================================================================

    private void renderLibraryTab(GuiGraphics gg, LocalPlaybackController controller, int mouseX, int mouseY) {
        int pad = 8;
        int btnW = 38;
        int gap = 3;
        int toolbarY = contentY + 6;
        int toolbarH = 18;
        int searchW = Math.max(60, contentW - pad * 2 - btnW * 2 - gap * 2);

        // Search box card frame
        int searchX = contentX + pad;
        boolean searchFocused = searchBox != null && searchBox.isFocused();
        gg.fill(searchX, toolbarY, searchX + searchW, toolbarY + toolbarH, COL_CARD);
        drawOutline(gg, searchX, toolbarY, searchW, toolbarH, searchFocused ? COL_ACCENT : COL_BORDER);

        // Reload button
        int reloadX = searchX + searchW + gap;
        reloadBtnRect.set(reloadX, toolbarY, btnW, toolbarH);
        boolean reloadHover = reloadBtnRect.contains(mouseX, mouseY);
        gg.fill(reloadX, toolbarY, reloadX + btnW, toolbarY + toolbarH, reloadHover ? COL_CARD_HOVER : COL_CARD);
        drawOutline(gg, reloadX, toolbarY, btnW, toolbarH, COL_BORDER);
        drawCenteredText(gg, "Reload", reloadX, toolbarY + 5, btnW, reloadHover ? COL_WHITE : COL_TEXT);

        // Folder button
        int folderX = reloadX + btnW + gap;
        folderBtnRect.set(folderX, toolbarY, btnW, toolbarH);
        boolean folderHover = folderBtnRect.contains(mouseX, mouseY);
        gg.fill(folderX, toolbarY, folderX + btnW, toolbarY + toolbarH, folderHover ? COL_CARD_HOVER : COL_CARD);
        drawOutline(gg, folderX, toolbarY, btnW, toolbarH, COL_BORDER);
        drawCenteredText(gg, "Folder", folderX, toolbarY + 5, btnW, folderHover ? COL_WHITE : COL_TEXT);

        // Subheader count / scan status
        List<TrackInfo> allTracks = controller.getTracks();
        List<TrackInfo> filtered = filterTracks(allTracks, persistedSearch);

        int infoY = toolbarY + toolbarH + 4;
        if (controller.isScanning()) {
            gg.drawString(this.font, "Scanning...", searchX, infoY, COL_ACCENT, false);
        } else {
            String countStr = filtered.size() + (filtered.size() == 1 ? " track" : " tracks");
            gg.drawString(this.font, countStr, searchX, infoY, COL_MUTED, false);
        }
        if (!controller.isFfmpegAvailable()) {
            String ffWarn = "No FFmpeg";
            gg.drawString(this.font, ffWarn, contentX + contentW - pad - this.font.width(ffWarn), infoY, COL_WARN_TEXT, false);
        }

        // Scrollable track list viewport
        int listTop = infoY + 12;
        int listBottom = contentY + contentH - 4;
        int listX = contentX + pad;
        int listW = contentW - pad * 2;
        int listH = Math.max(20, listBottom - listTop);
        libraryListRect.set(listX, listTop, listW, listH);

        gg.enableScissor(listX, listTop, listX + listW, listBottom);

        if (controller.isScanning() && allTracks.isEmpty()) {
            drawCenteredText(gg, "Scanning music library...", listX, listTop + listH / 2 - 4, listW, COL_ACCENT);
            libraryMaxScroll = 0;
            libraryScrollY = 0.0f;
        } else if (allTracks.isEmpty()) {
            renderLibraryEmptyState(gg, controller, listX, listTop, listW, listH);
            libraryMaxScroll = 0;
            libraryScrollY = 0.0f;
        } else if (filtered.isEmpty()) {
            drawCenteredText(gg, "No matching tracks", listX, listTop + listH / 2 - 4, listW, COL_MUTED);
            libraryMaxScroll = 0;
            libraryScrollY = 0.0f;
        } else {
            int rowH = 26;
            int rowGap = 2;
            int stride = rowH + rowGap;
            int totalH = filtered.size() * stride - rowGap;
            libraryMaxScroll = Math.max(0, totalH - listH);
            libraryScrollY = Math.max(0.0f, Math.min(libraryMaxScroll, libraryScrollY));

            boolean showScrollbar = libraryMaxScroll > 0;
            int rowW = showScrollbar ? (listW - 5) : listW;

            TrackInfo currentTrack = controller.getCurrentTrack();
            String currentPath = currentTrack != null ? currentTrack.path() : "";

            for (int i = 0; i < filtered.size(); i++) {
                int ry = listTop + i * stride - Math.round(libraryScrollY);
                if (ry + rowH < listTop || ry > listBottom) {
                    continue;
                }
                TrackInfo track = filtered.get(i);
                boolean isActive = !currentPath.isEmpty() && currentPath.equals(track.path());
                boolean hovered = mouseX >= listX && mouseX < listX + rowW
                        && mouseY >= Math.max(listTop, ry) && mouseY < Math.min(listBottom, ry + rowH);

                int bg = isActive ? COL_CARD_ACTIVE : (hovered ? COL_CARD_HOVER : COL_CARD);
                gg.fill(listX, ry, listX + rowW, ry + rowH, bg);
                drawOutline(gg, listX, ry, rowW, rowH, isActive ? COL_ACCENT : COL_DIVIDER);
                if (isActive) {
                    gg.fill(listX, ry, listX + 2, ry + rowH, COL_ACCENT);
                }

                String durStr = TrackInfo.formatSeconds(track.duration());
                int durW = this.font.width(durStr);
                String tTitle = track.title().isEmpty() ? "Untitled" : track.title();
                String elidedTitle = elide(tTitle, rowW - durW - 14);
                gg.drawString(this.font, elidedTitle, listX + 6, ry + 4, isActive ? COL_ACCENT : COL_TEXT, false);
                gg.drawString(this.font, durStr, listX + rowW - durW - 5, ry + 4, COL_MUTED, false);

                String artist = track.artist().isEmpty() ? "Unknown Artist" : track.artist();
                String sub = track.codec().isEmpty() ? artist : artist + " \u2022 " + track.codec().toUpperCase(Locale.ROOT);
                gg.drawString(this.font, elide(sub, rowW - 12), listX + 6, ry + 15, COL_SECONDARY, false);
            }

            if (showScrollbar) {
                drawScrollbar(gg, listX + listW - 3, listTop, 3, listH, libraryScrollY, libraryMaxScroll, totalH);
            }
        }

        gg.disableScissor();
    }

    private void renderLibraryEmptyState(GuiGraphics gg, LocalPlaybackController controller, int x, int y, int w, int h) {
        int cardH = Math.min(h - 8, 108);
        int cy = y + Math.max(4, (h - cardH) / 2);
        gg.fill(x, cy, x + w, cy + cardH, COL_CARD);
        drawOutline(gg, x, cy, w, cardH, COL_BORDER);

        int ty = cy + 8;
        drawCenteredText(gg, "No Audio Files Found", x, ty, w, COL_TEXT);
        ty += 14;
        drawCenteredText(gg, "Drop FLAC/MP3/WAV/OGG into:", x, ty, w, COL_SECONDARY);
        ty += 12;

        String pathStr = controller.getMusicFolder().toAbsolutePath().normalize().toString();
        List<FormattedCharSequence> wrapped = this.font.split(Component.literal(pathStr), w - 14);
        int maxLines = Math.min(3, wrapped.size());
        for (int i = 0; i < maxLines; i++) {
            int lw = this.font.width(wrapped.get(i));
            gg.drawString(this.font, wrapped.get(i), x + (w - lw) / 2, ty, COL_ACCENT, false);
            ty += 10;
        }
        ty += 4;
        if (ty + 8 < cy + cardH) {
            drawCenteredText(gg, "Click [Folder] above to open", x, ty, w, COL_MUTED);
        }
    }

    // =========================================================================
    // Tab 3: Lyrics (Apple Music Style)
    // =========================================================================

    private void renderLyricsTab(GuiGraphics gg, LocalPlaybackController controller, int mouseX, int mouseY, float dtSec) {
        int pad = 8;
        int chipY = contentY + 6;
        int chipH = 16;

        boolean showRo = getConfigBool(MonoFlacConfig.CLIENT.showRomaji, true);
        boolean showTh = getConfigBool(MonoFlacConfig.CLIENT.showThai, true);
        boolean showEn = getConfigBool(MonoFlacConfig.CLIENT.showEnglish, false);
        boolean hudOn = getConfigBool(MonoFlacConfig.CLIENT.hudEnabled, true);

        int cx = contentX + pad;
        chipRoRect.set(cx, chipY, 26, chipH);
        drawChip(gg, chipRoRect, "RO", showRo, mouseX, mouseY);
        cx += 29;

        chipThRect.set(cx, chipY, 26, chipH);
        drawChip(gg, chipThRect, "TH", showTh, mouseX, mouseY);
        cx += 29;

        chipEnRect.set(cx, chipY, 26, chipH);
        drawChip(gg, chipEnRect, "EN", showEn, mouseX, mouseY);

        int hudW = 36;
        chipHudRect.set(contentX + contentW - pad - hudW, chipY, hudW, chipH);
        drawChip(gg, chipHudRect, "HUD", hudOn, mouseX, mouseY);

        int viewTop = chipY + chipH + 6;
        int viewBottom = contentY + contentH - 4;
        int viewX = contentX + pad;
        int viewW = contentW - pad * 2;
        int viewH = Math.max(20, viewBottom - viewTop);
        lyricsViewRect.set(viewX, viewTop, viewW, viewH);

        lyricHitBoxes.clear();

        TrackInfo track = controller.getCurrentTrack();
        String curPath = track != null ? track.path() : "";
        if (!curPath.equals(lastLyricsTrackPath)) {
            lastLyricsTrackPath = curPath;
            lyricsScrollY = 0.0f;
            manualLyricScrollUntilMs = 0L;
        }

        List<LrcParser.LyricLine> lyrics = controller.getCurrentLyrics();

        gg.enableScissor(viewX, viewTop, viewX + viewW, viewBottom);

        if (track == null) {
            drawCenteredText(gg, "Play a track to view lyrics", viewX, viewTop + viewH / 2 - 4, viewW, COL_MUTED);
            lyricsMaxScroll = 0;
            lyricsScrollY = 0.0f;
            gg.disableScissor();
            return;
        }

        if (lyrics.isEmpty()) {
            drawCenteredText(gg, "No Lyrics Available", viewX, viewTop + viewH / 2 - 10, viewW, COL_TEXT);
            drawCenteredText(gg, "Add a matching .lrc file", viewX, viewTop + viewH / 2 + 2, viewW, COL_MUTED);
            lyricsMaxScroll = 0;
            lyricsScrollY = 0.0f;
            gg.disableScissor();
            return;
        }

        double posSec = controller.getPositionSec();
        int activeIdx = LrcParser.findActiveLineIndex(lyrics, posSec);

        // Pre-layout every lyric line block to calculate exact heights and smooth auto-follow target
        int textMaxW = viewW - 18;
        List<PreparedLyricBlock> blocks = new ArrayList<>(lyrics.size());
        int totalContentH = 8;
        int activeCenterY = -1;

        for (int i = 0; i < lyrics.size(); i++) {
            LrcParser.LyricLine line = lyrics.get(i);
            boolean isActive = (i == activeIdx);
            boolean rightAlign = isRightVoice(line.voice());

            List<List<LrcParser.LyricWord>> wordRows = (!line.words().isEmpty())
                    ? wrapSyllableWords(this.font, line.words(), textMaxW)
                    : List.of();
            List<FormattedCharSequence> plainRows = wordRows.isEmpty()
                    ? this.font.split(Component.literal(line.text().isEmpty() ? "\u266A" : line.text()), textMaxW)
                    : List.of();

            int mainLineCount = Math.max(1, wordRows.isEmpty() ? plainRows.size() : wordRows.size());
            int blockH = 8 + mainLineCount * 11;

            List<List<LrcParser.LyricWord>> romajiWordRows = List.of();
            List<FormattedCharSequence> romajiPlainRows = List.of();
            List<FormattedCharSequence> thaiRows = List.of();
            List<FormattedCharSequence> englishRows = List.of();

            if (isActive) {
                if (showRo && !line.romaji().isEmpty()) {
                    if (!line.romajiWords().isEmpty()) {
                        romajiWordRows = wrapSyllableWords(this.font, line.romajiWords(), textMaxW);
                        blockH += 3 + romajiWordRows.size() * 10;
                    } else {
                        romajiPlainRows = this.font.split(Component.literal(line.romaji()), textMaxW);
                        blockH += 3 + romajiPlainRows.size() * 10;
                    }
                }
                if (showTh && !line.translationTh().isEmpty()) {
                    thaiRows = this.font.split(Component.literal(line.translationTh()), textMaxW);
                    blockH += 2 + thaiRows.size() * 10;
                }
                if (showEn && !line.translationEn().isEmpty()) {
                    englishRows = this.font.split(Component.literal(line.translationEn()), textMaxW);
                    blockH += 2 + englishRows.size() * 10;
                }
            }

            int blockTop = totalContentH;
            if (isActive) {
                activeCenterY = blockTop + blockH / 2;
            }
            blocks.add(new PreparedLyricBlock(
                    line, blockTop, blockH, isActive, rightAlign,
                    wordRows, plainRows, romajiWordRows, romajiPlainRows, thaiRows, englishRows
            ));
            totalContentH += blockH + 4;
        }
        totalContentH += 16;

        lyricsMaxScroll = Math.max(0, totalContentH - viewH);

        // Smooth auto-follow unless user recently scrolled manually
        long nowMs = System.currentTimeMillis();
        if (activeCenterY >= 0 && nowMs >= manualLyricScrollUntilMs) {
            float targetScroll = Math.max(0.0f, Math.min(lyricsMaxScroll, activeCenterY - viewH * 0.36f));
            float alpha = Math.min(1.0f, dtSec * 8.5f);
            lyricsScrollY += (targetScroll - lyricsScrollY) * alpha;
            if (Math.abs(targetScroll - lyricsScrollY) < 0.5f) {
                lyricsScrollY = targetScroll;
            }
        }
        lyricsScrollY = Math.max(0.0f, Math.min(lyricsMaxScroll, lyricsScrollY));

        int scrollPx = Math.round(lyricsScrollY);
        int cardW = (lyricsMaxScroll > 0) ? (viewW - 5) : viewW;

        for (int i = 0; i < blocks.size(); i++) {
            PreparedLyricBlock block = blocks.get(i);
            int drawTop = viewTop + block.yOffset - scrollPx;
            int drawBottom = drawTop + block.height;
            if (drawBottom < viewTop || drawTop > viewBottom) {
                continue;
            }

            int clampedTop = Math.max(viewTop, drawTop);
            int clampedBottom = Math.min(viewBottom, drawBottom);
            lyricHitBoxes.add(new LyricHitBox(viewX, clampedTop, viewX + cardW, clampedBottom, block.line.timeSec()));

            boolean hovered = mouseX >= viewX && mouseX < viewX + cardW
                    && mouseY >= clampedTop && mouseY < clampedBottom;

            if (block.active) {
                gg.fill(viewX, drawTop, viewX + cardW, drawBottom, COL_CARD_ACTIVE);
                drawOutline(gg, viewX, drawTop, cardW, block.height, 0xFF28426B);
                if (block.rightAlign) {
                    gg.fill(viewX + cardW - 2, drawTop + 2, viewX + cardW, drawBottom - 2, COL_ACCENT);
                } else {
                    gg.fill(viewX, drawTop + 2, viewX + 2, drawBottom - 2, COL_ACCENT);
                }
            } else if (hovered && block.line.timeSec() >= 0.0) {
                gg.fill(viewX, drawTop, viewX + cardW, drawBottom, 0xFF131822);
            }

            int textLeft = viewX + 7;
            int textRight = viewX + cardW - 7;
            int curLineY = drawTop + 4;

            if (block.active) {
                if (!block.wordRows.isEmpty()) {
                    for (List<LrcParser.LyricWord> row : block.wordRows) {
                        drawSyllableRow(gg, row, posSec, textLeft, textRight, curLineY, block.rightAlign,
                                COL_WHITE, COL_ACCENT, COL_UNSUNG);
                        curLineY += 11;
                    }
                } else {
                    for (FormattedCharSequence seq : block.plainRows) {
                        int rw = this.font.width(seq);
                        int rx = block.rightAlign ? (textRight - rw) : textLeft;
                        gg.drawString(this.font, seq, rx, curLineY, COL_WHITE, false);
                        curLineY += 11;
                    }
                }

                // Optional Romaji / Thai / English subtitles below the active line
                if (!block.romajiWordRows.isEmpty()) {
                    curLineY += 3;
                    for (List<LrcParser.LyricWord> row : block.romajiWordRows) {
                        drawSyllableRow(gg, row, posSec, textLeft, textRight, curLineY, block.rightAlign,
                                COL_ROMAJI, COL_ACCENT, COL_MUTED);
                        curLineY += 10;
                    }
                } else if (!block.romajiPlainRows.isEmpty()) {
                    curLineY += 3;
                    for (FormattedCharSequence seq : block.romajiPlainRows) {
                        int rw = this.font.width(seq);
                        int rx = block.rightAlign ? (textRight - rw) : textLeft;
                        gg.drawString(this.font, seq, rx, curLineY, COL_ROMAJI, false);
                        curLineY += 10;
                    }
                }

                if (!block.thaiRows.isEmpty()) {
                    curLineY += 2;
                    for (FormattedCharSequence seq : block.thaiRows) {
                        int rw = this.font.width(seq);
                        int rx = block.rightAlign ? (textRight - rw) : textLeft;
                        gg.drawString(this.font, seq, rx, curLineY, COL_THAI, false);
                        curLineY += 10;
                    }
                }

                if (!block.englishRows.isEmpty()) {
                    curLineY += 2;
                    for (FormattedCharSequence seq : block.englishRows) {
                        int rw = this.font.width(seq);
                        int rx = block.rightAlign ? (textRight - rw) : textLeft;
                        gg.drawString(this.font, seq, rx, curLineY, COL_SECONDARY, false);
                        curLineY += 10;
                    }
                }
            } else {
                int inactiveColor;
                if (hovered) {
                    inactiveColor = COL_TEXT;
                } else if (activeIdx >= 0 && i < activeIdx) {
                    inactiveColor = COL_PAST_LYRIC;
                } else {
                    inactiveColor = COL_UNSUNG;
                }

                if (!block.wordRows.isEmpty()) {
                    for (List<LrcParser.LyricWord> row : block.wordRows) {
                        StringBuilder sb = new StringBuilder();
                        for (LrcParser.LyricWord w : row) {
                            sb.append(w.text());
                        }
                        String txt = sb.toString();
                        int rw = this.font.width(txt);
                        int rx = block.rightAlign ? (textRight - rw) : textLeft;
                        gg.drawString(this.font, txt, rx, curLineY, inactiveColor, false);
                        curLineY += 11;
                    }
                } else {
                    for (FormattedCharSequence seq : block.plainRows) {
                        int rw = this.font.width(seq);
                        int rx = block.rightAlign ? (textRight - rw) : textLeft;
                        gg.drawString(this.font, seq, rx, curLineY, inactiveColor, false);
                        curLineY += 11;
                    }
                }
            }
        }

        if (lyricsMaxScroll > 0) {
            drawScrollbar(gg, viewX + viewW - 3, viewTop, 3, viewH, lyricsScrollY, lyricsMaxScroll, totalContentH);
        }

        gg.disableScissor();
    }

    private void drawChip(GuiGraphics gg, Rect rect, String label, boolean active, int mouseX, int mouseY) {
        boolean hover = rect.contains(mouseX, mouseY);
        int bg = active ? COL_ACCENT_DARK : (hover ? COL_CARD_HOVER : COL_CARD);
        int border = active ? COL_ACCENT : COL_BORDER;
        int fg = active ? COL_ACCENT : (hover ? COL_TEXT : COL_MUTED);
        gg.fill(rect.x, rect.y, rect.right(), rect.bottom(), bg);
        drawOutline(gg, rect.x, rect.y, rect.w, rect.h, border);
        drawCenteredText(gg, label, rect.x, rect.y + 4, rect.w, fg);
    }

    private void drawSyllableRow(
            GuiGraphics gg,
            List<LrcParser.LyricWord> row,
            double posSec,
            int textLeft,
            int textRight,
            int y,
            boolean rightAlign,
            int sungColor,
            int activeColor,
            int unsungColor
    ) {
        int totalW = 0;
        for (LrcParser.LyricWord w : row) {
            totalW += this.font.width(w.text());
        }
        int drawX = rightAlign ? Math.max(textLeft, textRight - totalW) : textLeft;
        for (LrcParser.LyricWord w : row) {
            String txt = w.text();
            if (txt.isEmpty()) {
                continue;
            }
            double progress = LrcParser.computeWordProgress(w, posSec);
            int color;
            if (progress >= 1.0) {
                color = sungColor;
            } else if (progress > 0.0) {
                color = activeColor;
            } else {
                color = unsungColor;
            }
            gg.drawString(this.font, txt, drawX, y, color, false);
            drawX += this.font.width(txt);
        }
    }

    // =========================================================================
    // Tab 4: 10-Band Graphic Equalizer
    // =========================================================================

    private void renderEqTab(GuiGraphics gg, LocalPlaybackController controller, int mouseX, int mouseY) {
        int pad = 8;
        int topY = contentY + 6;
        int btnH = 18;
        int gap = 4;
        int innerW = contentW - pad * 2;

        EqualizerDsp.State state = controller.getEqualizer().getState();
        boolean eqOn = state.enabled();

        // Top controls: [EQ ON/OFF] [Preset: ...] [Reset]
        int toggleW = 46;
        int resetW = 38;
        int presetW = Math.max(60, innerW - toggleW - resetW - gap * 2);

        eqToggleRect.set(contentX + pad, topY, toggleW, btnH);
        eqPresetRect.set(eqToggleRect.right() + gap, topY, presetW, btnH);
        eqResetRect.set(eqPresetRect.right() + gap, topY, resetW, btnH);

        boolean toggleHover = eqToggleRect.contains(mouseX, mouseY);
        gg.fill(eqToggleRect.x, eqToggleRect.y, eqToggleRect.right(), eqToggleRect.bottom(),
                eqOn ? COL_ACCENT_DARK : (toggleHover ? COL_CARD_HOVER : COL_CARD));
        drawOutline(gg, eqToggleRect.x, eqToggleRect.y, eqToggleRect.w, eqToggleRect.h, eqOn ? COL_ACCENT : COL_BORDER);
        drawCenteredText(gg, eqOn ? "EQ: ON" : "EQ: OFF", eqToggleRect.x, eqToggleRect.y + 5, eqToggleRect.w,
                eqOn ? COL_ACCENT : COL_SECONDARY);

        boolean presetHover = eqPresetRect.contains(mouseX, mouseY);
        gg.fill(eqPresetRect.x, eqPresetRect.y, eqPresetRect.right(), eqPresetRect.bottom(),
                presetHover ? COL_CARD_HOVER : COL_CARD);
        drawOutline(gg, eqPresetRect.x, eqPresetRect.y, eqPresetRect.w, eqPresetRect.h, COL_BORDER);
        String presetLabel = elide(controller.getEqPreset(), eqPresetRect.w - 8);
        drawCenteredText(gg, presetLabel, eqPresetRect.x, eqPresetRect.y + 5, eqPresetRect.w, COL_TEXT);

        boolean resetHover = eqResetRect.contains(mouseX, mouseY);
        gg.fill(eqResetRect.x, eqResetRect.y, eqResetRect.right(), eqResetRect.bottom(),
                resetHover ? COL_CARD_HOVER : COL_CARD);
        drawOutline(gg, eqResetRect.x, eqResetRect.y, eqResetRect.w, eqResetRect.h, COL_BORDER);
        drawCenteredText(gg, "Reset", eqResetRect.x, eqResetRect.y + 5, eqResetRect.w, resetHover ? COL_WHITE : COL_SECONDARY);

        // Slider card container
        int readoutY = topY + btnH + 6;
        int cardTop = readoutY + 13;
        int cardBottom = contentY + contentH - 6;
        int cardX = contentX + 6;
        int cardW = contentW - 12;
        int cardH = Math.max(80, cardBottom - cardTop);

        gg.fill(cardX, cardTop, cardX + cardW, cardBottom, COL_CARD);
        drawOutline(gg, cardX, cardTop, cardW, cardH, COL_BORDER);

        int trackTop = cardTop + 12;
        int trackBottom = cardBottom - 18;
        int trackH = Math.max(40, trackBottom - trackTop);
        int zeroY = trackTop + trackH / 2;

        eqSliderAreaRect.set(cardX + 4, trackTop - 6, cardW - 8, trackH + 12);

        // Reference horizontal dB lines (+12, 0, -12)
        gg.fill(cardX + 4, trackTop, cardX + cardW - 4, trackTop + 1, 0xFF1E2430);
        gg.fill(cardX + 4, zeroY, cardX + cardW - 4, zeroY + 1, 0xFF2D3648);
        gg.fill(cardX + 4, trackBottom, cardX + cardW - 4, trackBottom + 1, 0xFF1E2430);

        int cols = 11; // 0 = Pre, 1..10 = bands 0..9
        int usableX = cardX + 4;
        int usableW = cardW - 8;
        double[] gains = state.bands();

        int activeCol = draggingEqCol;
        if (activeCol < 0 && eqSliderAreaRect.contains(mouseX, mouseY)) {
            activeCol = getEqColumnAt(mouseX);
        }

        // Readout text above slider card
        if (activeCol >= 0 && activeCol < cols) {
            String colName = activeCol == 0 ? "Preamp" : EqualizerDsp.BAND_LABELS[activeCol - 1] + " Hz";
            double val = activeCol == 0 ? state.preampDb() : gains[activeCol - 1];
            String readout = String.format(Locale.ROOT, "%s: %+.1f dB", colName, val);
            drawCenteredText(gg, readout, contentX, readoutY, contentW, COL_ACCENT);
        } else {
            drawCenteredText(gg, "-12 dB  to  +12 dB  (Right-click to zero)", contentX, readoutY, contentW, COL_MUTED);
        }

        for (int col = 0; col < cols; col++) {
            int colX0 = usableX + (col * usableW) / cols;
            int colX1 = usableX + ((col + 1) * usableW) / cols;
            int centerX = (colX0 + colX1) / 2;

            // Subtle separator between Preamp and 10 bands
            if (col == 1) {
                gg.fill(colX0, cardTop + 4, colX0 + 1, cardBottom - 4, COL_DIVIDER);
            }

            double db = (col == 0) ? state.preampDb() : gains[col - 1];
            double norm = (db - EqualizerDsp.MIN_DB) / (EqualizerDsp.MAX_DB - EqualizerDsp.MIN_DB); // 0..1
            int knobY = trackBottom - (int) Math.round(clamp01(norm) * trackH);

            boolean isFocusedCol = (col == activeCol);

            // Vertical track
            gg.fill(centerX - 1, trackTop, centerX + 1, trackBottom, COL_TRACK_BG);

            // Fill between 0 dB and knobY
            int fillColor = eqOn ? (isFocusedCol ? COL_ACCENT_HOVER : COL_ACCENT) : COL_MUTED;
            int yMin = Math.min(zeroY, knobY);
            int yMax = Math.max(zeroY, knobY);
            if (yMax > yMin) {
                gg.fill(centerX - 1, yMin, centerX + 1, yMax, fillColor);
            }

            // Thumb knob
            int knobW = isFocusedCol ? 8 : 6;
            int knobH = 4;
            int knobColor = isFocusedCol ? COL_WHITE : (eqOn ? COL_TEXT : COL_SECONDARY);
            gg.fill(centerX - knobW / 2, knobY - knobH / 2, centerX + knobW / 2, knobY + knobH / 2, knobColor);

            // Scaled crisp bottom label
            String label = (col == 0) ? "Pre" : EqualizerDsp.BAND_LABELS[col - 1];
            drawScaledCenteredText(gg, label, centerX, cardBottom - 11, 0.72f,
                    isFocusedCol ? COL_ACCENT : (col == 0 ? COL_TEXT : COL_SECONDARY));
        }
    }

    private int getEqColumnAt(double mouseX) {
        if (eqSliderAreaRect.w <= 0) {
            return -1;
        }
        double rel = (mouseX - eqSliderAreaRect.x) / (double) eqSliderAreaRect.w;
        int col = (int) Math.floor(rel * 11.0);
        return Math.max(0, Math.min(10, col));
    }

    private void applyEqDrag(int col, double mouseY) {
        if (col < 0 || col > 10) {
            return;
        }
        int trackTop = eqSliderAreaRect.y + 6;
        int trackBottom = eqSliderAreaRect.bottom() - 6;
        int trackH = Math.max(1, trackBottom - trackTop);
        double norm = clamp01((trackBottom - mouseY) / (double) trackH);
        double rawDb = EqualizerDsp.MIN_DB + norm * (EqualizerDsp.MAX_DB - EqualizerDsp.MIN_DB);
        // Snap to 0.5 dB steps and gently magnetize to 0.0 dB
        double snapped = Math.round(rawDb * 2.0) / 2.0;
        if (Math.abs(snapped) < 0.4) {
            snapped = 0.0;
        }

        LocalPlaybackController controller = LocalPlaybackController.getInstance();
        if (col == 0) {
            controller.setEqPreamp(snapped);
        } else {
            controller.setEqBandGain(col - 1, snapped);
        }
    }

    // =========================================================================
    // Mouse & Keyboard Input
    // =========================================================================

    @Override
    public boolean mouseClicked(double mouseX, double mouseY, int button) {
        // Bottom Navigation Bar (left click)
        int navY = screenY + screenH - NAV_BAR_H;
        if (button == 0 && mouseX >= screenX && mouseX < screenX + screenW && mouseY >= navY && mouseY < screenY + screenH) {
            Tab[] tabs = Tab.values();
            int idx = (int) (((mouseX - screenX) * tabs.length) / screenW);
            idx = Math.max(0, Math.min(tabs.length - 1, idx));
            switchTab(tabs[idx]);
            return true;
        }

        LocalPlaybackController controller = LocalPlaybackController.getInstance();

        if (activeTab == Tab.LIBRARY && searchBox != null && searchBox.visible) {
            int pad = 8;
            int btnW = 38;
            int gap = 3;
            int toolbarY = contentY + 6;
            int searchW = Math.max(60, contentW - pad * 2 - btnW * 2 - gap * 2);
            if (mouseX >= contentX + pad && mouseX < contentX + pad + searchW
                    && mouseY >= toolbarY && mouseY < toolbarY + 18) {
                setFocused(searchBox);
                searchBox.setFocused(true);
                searchBox.mouseClicked(mouseX, mouseY, button);
                return true;
            } else {
                searchBox.setFocused(false);
                if (getFocused() == searchBox) {
                    setFocused(null);
                }
            }
        }

        switch (activeTab) {
            case PLAY -> {
                if (button != 0) {
                    return super.mouseClicked(mouseX, mouseY, button);
                }
                if (seekBarRect.contains(mouseX, mouseY) && controller.hasActiveTrack() && controller.getDurationSec() > 0.0) {
                    draggingSeek = true;
                    dragSeekFrac = clamp01((mouseX - seekBarRect.x) / (double) Math.max(1, seekBarRect.w));
                    return true;
                }
                if (volumeBarRect.contains(mouseX, mouseY)) {
                    draggingVolume = true;
                    double vol = clamp01((mouseX - volumeBarRect.x) / (double) Math.max(1, volumeBarRect.w));
                    controller.setVolume(vol);
                    return true;
                }
                for (int i = 0; i < transportRects.length; i++) {
                    if (transportRects[i].contains(mouseX, mouseY)) {
                        playClickSound();
                        switch (i) {
                            case 0 -> controller.toggleShuffle();
                            case 1 -> controller.previousTrack();
                            case 2 -> controller.togglePlayPause();
                            case 3 -> controller.stop();
                            case 4 -> controller.nextTrack();
                            case 5 -> controller.cyclePlayMode();
                            default -> {
                            }
                        }
                        return true;
                    }
                }
                if (modeToggleRect.contains(mouseX, mouseY)) {
                    playClickSound();
                    controller.toggleSpeakerMode();
                    saveConfigSafe();
                    return true;
                }
                if (unpairBtnRect.contains(mouseX, mouseY)) {
                    playClickSound();
                    controller.setPairedSpeaker(null);
                    return true;
                }
            }
            case LIBRARY -> {
                if (button != 0) {
                    return super.mouseClicked(mouseX, mouseY, button);
                }
                if (reloadBtnRect.contains(mouseX, mouseY)) {
                    playClickSound();
                    controller.refreshLibraryAsync();
                    return true;
                }
                if (folderBtnRect.contains(mouseX, mouseY)) {
                    playClickSound();
                    openMusicFolder(controller);
                    return true;
                }
                if (libraryListRect.contains(mouseX, mouseY)) {
                    List<TrackInfo> filtered = filterTracks(controller.getTracks(), persistedSearch);
                    int stride = 28;
                    int idx = (int) Math.floor((mouseY - libraryListRect.y + libraryScrollY) / stride);
                    if (idx >= 0 && idx < filtered.size()) {
                        playClickSound();
                        controller.playTrack(filtered.get(idx));
                        return true;
                    }
                }
            }
            case LYRICS -> {
                if (button != 0) {
                    return super.mouseClicked(mouseX, mouseY, button);
                }
                if (chipRoRect.contains(mouseX, mouseY)) {
                    toggleConfigBool(MonoFlacConfig.CLIENT.showRomaji);
                    playClickSound();
                    return true;
                }
                if (chipThRect.contains(mouseX, mouseY)) {
                    toggleConfigBool(MonoFlacConfig.CLIENT.showThai);
                    playClickSound();
                    return true;
                }
                if (chipEnRect.contains(mouseX, mouseY)) {
                    toggleConfigBool(MonoFlacConfig.CLIENT.showEnglish);
                    playClickSound();
                    return true;
                }
                if (chipHudRect.contains(mouseX, mouseY)) {
                    toggleConfigBool(MonoFlacConfig.CLIENT.hudEnabled);
                    playClickSound();
                    return true;
                }
                if (lyricsViewRect.contains(mouseX, mouseY)) {
                    for (LyricHitBox box : lyricHitBoxes) {
                        if (mouseX >= box.x0 && mouseX < box.x1 && mouseY >= box.y0 && mouseY < box.y1) {
                            if (box.timeSec >= 0.0) {
                                playClickSound();
                                controller.seekTo(box.timeSec);
                                manualLyricScrollUntilMs = 0L;
                            }
                            return true;
                        }
                    }
                }
            }
            case EQ -> {
                if (button == 0) {
                    if (eqToggleRect.contains(mouseX, mouseY)) {
                        playClickSound();
                        controller.setEqEnabled(!controller.isEqEnabled());
                        saveConfigSafe();
                        return true;
                    }
                    if (eqPresetRect.contains(mouseX, mouseY)) {
                        playClickSound();
                        cycleEqPreset(controller);
                        saveConfigSafe();
                        return true;
                    }
                    if (eqResetRect.contains(mouseX, mouseY)) {
                        playClickSound();
                        controller.resetEq();
                        saveConfigSafe();
                        return true;
                    }
                    if (eqSliderAreaRect.contains(mouseX, mouseY)) {
                        int col = getEqColumnAt(mouseX);
                        if (col >= 0) {
                            draggingEqCol = col;
                            applyEqDrag(col, mouseY);
                            return true;
                        }
                    }
                } else if (button == 1 && eqSliderAreaRect.contains(mouseX, mouseY)) {
                    int col = getEqColumnAt(mouseX);
                    if (col == 0) {
                        playClickSound();
                        controller.setEqPreamp(0.0);
                        return true;
                    } else if (col >= 1 && col <= 10) {
                        playClickSound();
                        controller.setEqBandGain(col - 1, 0.0);
                        saveConfigSafe();
                        return true;
                    }
                }
            }
        }

        return super.mouseClicked(mouseX, mouseY, button);
    }

    @Override
    public boolean mouseDragged(double mouseX, double mouseY, int button, double dragX, double dragY) {
        if (button == 0) {
            if (draggingSeek) {
                dragSeekFrac = clamp01((mouseX - seekBarRect.x) / (double) Math.max(1, seekBarRect.w));
                return true;
            }
            if (draggingVolume) {
                double vol = clamp01((mouseX - volumeBarRect.x) / (double) Math.max(1, volumeBarRect.w));
                LocalPlaybackController.getInstance().setVolume(vol);
                return true;
            }
            if (draggingEqCol >= 0) {
                applyEqDrag(draggingEqCol, mouseY);
                return true;
            }
        }
        return super.mouseDragged(mouseX, mouseY, button, dragX, dragY);
    }

    @Override
    public boolean mouseReleased(double mouseX, double mouseY, int button) {
        if (button == 0) {
            if (draggingSeek) {
                draggingSeek = false;
                LocalPlaybackController controller = LocalPlaybackController.getInstance();
                double dur = controller.getDurationSec();
                if (dur > 0.0) {
                    controller.seekTo(dragSeekFrac * dur);
                }
                return true;
            }
            if (draggingVolume) {
                draggingVolume = false;
                saveConfigSafe();
                return true;
            }
            if (draggingEqCol >= 0) {
                draggingEqCol = -1;
                saveConfigSafe();
                return true;
            }
        }
        return super.mouseReleased(mouseX, mouseY, button);
    }

    @Override
    public boolean mouseScrolled(double mouseX, double mouseY, double scrollX, double scrollY) {
        if (activeTab == Tab.LIBRARY && libraryListRect.contains(mouseX, mouseY)) {
            libraryScrollY = Math.max(0.0f, Math.min(libraryMaxScroll, libraryScrollY - (float) (scrollY * 22.0)));
            return true;
        }
        if (activeTab == Tab.LYRICS && lyricsViewRect.contains(mouseX, mouseY)) {
            lyricsScrollY = Math.max(0.0f, Math.min(lyricsMaxScroll, lyricsScrollY - (float) (scrollY * 22.0)));
            manualLyricScrollUntilMs = System.currentTimeMillis() + MANUAL_SCROLL_PAUSE_MS;
            return true;
        }
        return super.mouseScrolled(mouseX, mouseY, scrollX, scrollY);
    }

    @Override
    public boolean keyPressed(int keyCode, int scanCode, int modifiers) {
        if (searchBox != null && searchBox.visible && searchBox.isFocused()) {
            if (keyCode == GLFW.GLFW_KEY_ESCAPE) {
                searchBox.setFocused(false);
                setFocused(null);
                return true;
            }
            return searchBox.keyPressed(keyCode, scanCode, modifiers);
        }
        if (keyCode == GLFW.GLFW_KEY_SPACE) {
            LocalPlaybackController.getInstance().togglePlayPause();
            return true;
        }
        return super.keyPressed(keyCode, scanCode, modifiers);
    }

    @Override
    public boolean charTyped(char codePoint, int modifiers) {
        if (searchBox != null && searchBox.visible && searchBox.isFocused()) {
            return searchBox.charTyped(codePoint, modifiers);
        }
        return super.charTyped(codePoint, modifiers);
    }

    // =========================================================================
    // Helpers
    // =========================================================================

    private static void openMusicFolder(LocalPlaybackController controller) {
        Path folder = controller.getMusicFolder();
        try {
            if (!Files.exists(folder)) {
                Files.createDirectories(folder);
            }
            Util.getPlatform().openPath(folder);
        } catch (Exception e) {
            MonoFlacMod.LOGGER.warn("Failed to open music folder {}", folder, e);
        }
    }

    private static void cycleEqPreset(LocalPlaybackController controller) {
        List<EqualizerDsp.Preset> presets = EqualizerDsp.getPresets();
        if (presets.isEmpty()) {
            return;
        }
        String current = controller.getEqPreset();
        int nextIdx = 0;
        for (int i = 0; i < presets.size(); i++) {
            if (presets.get(i).name().equalsIgnoreCase(current)) {
                nextIdx = (i + 1) % presets.size();
                break;
            }
        }
        controller.applyEqPreset(presets.get(nextIdx).name());
    }

    private static List<TrackInfo> filterTracks(List<TrackInfo> all, String query) {
        if (query == null || query.isBlank()) {
            return all;
        }
        String q = query.trim().toLowerCase(Locale.ROOT);
        List<TrackInfo> out = new ArrayList<>();
        for (TrackInfo t : all) {
            if (t.title().toLowerCase(Locale.ROOT).contains(q)
                    || t.artist().toLowerCase(Locale.ROOT).contains(q)
                    || t.album().toLowerCase(Locale.ROOT).contains(q)) {
                out.add(t);
            }
        }
        return out;
    }

    private static List<List<LrcParser.LyricWord>> wrapSyllableWords(
            Font font,
            List<LrcParser.LyricWord> words,
            int maxWidth
    ) {
        List<List<LrcParser.LyricWord>> rows = new ArrayList<>();
        List<LrcParser.LyricWord> current = new ArrayList<>();
        int currentW = 0;
        for (LrcParser.LyricWord word : words) {
            int w = font.width(word.text());
            if (!current.isEmpty() && currentW + w > maxWidth) {
                rows.add(current);
                current = new ArrayList<>();
                currentW = 0;
            }
            current.add(word);
            currentW += w;
        }
        if (!current.isEmpty()) {
            rows.add(current);
        }
        return rows;
    }

    private static boolean isRightVoice(String voice) {
        if (voice == null || voice.isEmpty()) {
            return false;
        }
        String v = voice.toLowerCase(Locale.ROOT);
        return v.equals("v2") || v.equals("f");
    }

    private static boolean getConfigBool(net.neoforged.neoforge.common.ModConfigSpec.BooleanValue val, boolean fallback) {
        if (!MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            return fallback;
        }
        return val.get();
    }

    private static void toggleConfigBool(net.neoforged.neoforge.common.ModConfigSpec.BooleanValue val) {
        if (!MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            return;
        }
        val.set(!val.get());
        val.save();
    }

    private static void saveConfigSafe() {
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded()) {
            try {
                MonoFlacConfig.CLIENT_SPEC.save();
            } catch (Exception ignored) {
            }
        }
    }

    private String formatMinecraftClock() {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null || mc.level == null) {
            return "--:--";
        }
        long ticks = (mc.level.getDayTime() + 6000L) % 24000L;
        int hours = (int) (ticks / 1000L);
        int minutes = (int) ((ticks % 1000L) * 60L / 1000L);
        return String.format(Locale.ROOT, "%02d:%02d", hours, minutes);
    }

    private String elide(String text, int maxWidth) {
        if (text == null || text.isEmpty() || maxWidth <= 0) {
            return "";
        }
        if (this.font.width(text) <= maxWidth) {
            return text;
        }
        int ellW = this.font.width("...");
        if (maxWidth <= ellW) {
            return ".";
        }
        return this.font.plainSubstrByWidth(text, maxWidth - ellW) + "...";
    }

    private void drawCenteredText(GuiGraphics gg, String text, int x, int y, int width, int color) {
        int tw = this.font.width(text);
        gg.drawString(this.font, text, x + (width - tw) / 2, y, color, false);
    }

    private void drawScaledCenteredText(GuiGraphics gg, String text, int centerX, int y, float scale, int color) {
        int tw = this.font.width(text);
        gg.pose().pushPose();
        gg.pose().translate(centerX, y, 0.0f);
        gg.pose().scale(scale, scale, 1.0f);
        gg.drawString(this.font, text, -tw / 2, 0, color, false);
        gg.pose().popPose();
    }

    private static void drawOutline(GuiGraphics gg, int x, int y, int w, int h, int color) {
        gg.fill(x, y, x + w, y + 1, color);
        gg.fill(x, y + h - 1, x + w, y + h, color);
        gg.fill(x, y, x + 1, y + h, color);
        gg.fill(x + w - 1, y, x + w, y + h, color);
    }

    private static void drawScrollbar(
            GuiGraphics gg,
            int x,
            int y,
            int w,
            int h,
            float scrollY,
            int maxScroll,
            int totalContentH
    ) {
        gg.fill(x, y, x + w, y + h, 0xFF14181F);
        int thumbH = Math.max(16, (int) ((h * (long) h) / Math.max(1, totalContentH)));
        int thumbRange = Math.max(1, h - thumbH);
        int thumbY = y + (int) Math.round((scrollY / (double) Math.max(1, maxScroll)) * thumbRange);
        gg.fill(x, thumbY, x + w, thumbY + thumbH, COL_BORDER);
    }

    private static void drawFilledCircle(GuiGraphics gg, int cx, int cy, int r, int color) {
        int r2 = r * r;
        for (int dy = -r; dy <= r; dy++) {
            int dx = (int) Math.floor(Math.sqrt(r2 - dy * dy));
            gg.fill(cx - dx, cy + dy, cx + dx + 1, cy + dy + 1, color);
        }
    }

    // Crisp geometric transport icons
    private static void drawPlayIcon(GuiGraphics gg, int cx, int cy, int color) {
        for (int i = 0; i < 5; i++) {
            int h = 9 - i * 2;
            int top = cy - h / 2;
            gg.fill(cx - 2 + i, top, cx - 1 + i, top + h, color);
        }
    }

    private static void drawPauseIcon(GuiGraphics gg, int cx, int cy, int color) {
        gg.fill(cx - 3, cy - 4, cx - 1, cy + 5, color);
        gg.fill(cx + 1, cy - 4, cx + 3, cy + 5, color);
    }

    private static void drawStopIcon(GuiGraphics gg, int cx, int cy, int color) {
        gg.fill(cx - 3, cy - 3, cx + 4, cy + 4, color);
    }

    private static void drawSkipIcon(GuiGraphics gg, int cx, int cy, boolean forward, int color) {
        if (forward) {
            for (int i = 0; i < 4; i++) {
                int h = 7 - i * 2;
                int top = cy - h / 2;
                gg.fill(cx - 3 + i, top, cx - 2 + i, top + h, color);
            }
            gg.fill(cx + 2, cy - 3, cx + 4, cy + 4, color);
        } else {
            gg.fill(cx - 4, cy - 3, cx - 2, cy + 4, color);
            for (int i = 0; i < 4; i++) {
                int h = 7 - i * 2;
                int top = cy - h / 2;
                gg.fill(cx + 2 - i, top, cx + 3 - i, top + h, color);
            }
        }
    }

    private static void playClickSound() {
        Minecraft mc = Minecraft.getInstance();
        if (mc != null && mc.getSoundManager() != null) {
            mc.getSoundManager().play(SimpleSoundInstance.forUI(SoundEvents.UI_BUTTON_CLICK, 1.0f));
        }
    }

    private static double clamp01(double v) {
        if (!Double.isFinite(v)) {
            return 0.0;
        }
        return Math.max(0.0, Math.min(1.0, v));
    }

    private static final class Rect {
        int x, y, w, h;

        void set(int x, int y, int w, int h) {
            this.x = x;
            this.y = y;
            this.w = w;
            this.h = h;
        }

        void clear() {
            this.x = 0;
            this.y = 0;
            this.w = 0;
            this.h = 0;
        }

        int right() {
            return x + w;
        }

        int bottom() {
            return y + h;
        }

        boolean contains(double mx, double my) {
            return w > 0 && h > 0 && mx >= x && mx < x + w && my >= y && my < y + h;
        }
    }

    private record LyricHitBox(int x0, int y0, int x1, int y1, double timeSec) {
    }

    private record PreparedLyricBlock(
            LrcParser.LyricLine line,
            int yOffset,
            int height,
            boolean active,
            boolean rightAlign,
            List<List<LrcParser.LyricWord>> wordRows,
            List<FormattedCharSequence> plainRows,
            List<List<LrcParser.LyricWord>> romajiWordRows,
            List<FormattedCharSequence> romajiPlainRows,
            List<FormattedCharSequence> thaiRows,
            List<FormattedCharSequence> englishRows
    ) {
    }
}
