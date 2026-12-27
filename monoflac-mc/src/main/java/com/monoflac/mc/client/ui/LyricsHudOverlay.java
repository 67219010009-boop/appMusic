package com.monoflac.mc.client.ui;

import com.monoflac.mc.MonoFlacMod;
import com.monoflac.mc.audio.LrcParser;
import com.monoflac.mc.audio.TrackInfo;
import com.monoflac.mc.client.audio.LocalPlaybackController;
import com.monoflac.mc.client.audio.RemoteAudioManager;
import com.monoflac.mc.common.MonoFlacConfig;
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.Font;
import net.minecraft.client.gui.GuiGraphics;
import net.minecraft.resources.ResourceLocation;
import org.jetbrains.annotations.Nullable;

import java.util.ArrayList;
import java.util.List;
import java.util.Optional;

/**
 * Compact translucent Studio Dark top-left HUD pill displaying Now Playing info and
 * Apple Music-style syllable-highlighted lyrics for local playback or nearby 3D remote streams.
 */
public final class LyricsHudOverlay {

    public static final ResourceLocation LAYER_ID =
            ResourceLocation.fromNamespaceAndPath(MonoFlacMod.MOD_ID, "lyrics_hud");

    private static final int COL_BG = 0xCC0B0D10;
    private static final int COL_BORDER = 0xAA252D3D;
    private static final int COL_ACCENT = 0xFF5B9CF6;
    private static final int COL_TEXT = 0xFFE8ECF2;
    private static final int COL_WHITE = 0xFFFFFFFF;
    private static final int COL_SECONDARY = 0xFF9BA5B4;
    private static final int COL_UNSUNG = 0xFF7D889B;
    private static final int COL_ROMAJI = 0xFFA5C8FA;
    private static final int COL_THAI = 0xFFC4D0E3;
    private static final int COL_GREEN = 0xFF34D399;
    private static final int COL_AMBER = 0xFFFBBF24;

    private LyricsHudOverlay() {
    }

    public static void render(GuiGraphics guiGraphics, DeltaTracker deltaTracker) {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null || mc.options == null || mc.options.hideGui || mc.player == null) {
            return;
        }
        if (mc.screen instanceof PhoneScreen) {
            return;
        }
        if (MonoFlacConfig.CLIENT_SPEC.isLoaded() && !MonoFlacConfig.CLIENT.hudEnabled.get()) {
            return;
        }

        LocalPlaybackController controller = LocalPlaybackController.getInstance();
        if (controller.hasActiveTrack() && (controller.isPlaying() || controller.isPaused())) {
            renderLocalHud(guiGraphics, mc.font, controller);
            return;
        }

        Optional<RemoteAudioManager.RemoteTrackInfo> remoteOpt = RemoteAudioManager.getInstance()
                .getNearestActiveRemoteInfo(mc.player.getX(), mc.player.getEyeY(), mc.player.getZ());
        remoteOpt.ifPresent(info -> renderRemoteHud(guiGraphics, mc.font, info));
    }

    private static void renderLocalHud(GuiGraphics gg, Font font, LocalPlaybackController controller) {
        TrackInfo track = controller.getCurrentTrack();
        if (track == null) {
            return;
        }

        int screenW = gg.guiWidth();
        int maxPillW = Math.max(140, Math.min(270, screenW - 16));
        int innerPadX = 8;
        int innerPadY = 6;
        int maxContentW = maxPillW - innerPadX * 2 - 4;

        String title = track.title().isEmpty() ? "Untitled" : track.title();
        String artist = track.artist();
        String headerRaw = artist.isEmpty() ? "\u266A " + title : "\u266A " + title + " \u2014 " + artist;
        String modeBadge = controller.isSpeakerMode() ? "[3D]" : "[2D]";
        int badgeW = font.width(modeBadge);
        int dotSpace = 8;
        String headerText = elide(font, headerRaw, maxContentW - badgeW - dotSpace - 6);

        double posSec = controller.getPositionSec();
        List<LrcParser.LyricLine> lyrics = controller.getCurrentLyrics();
        int activeIdx = LrcParser.findActiveLineIndex(lyrics, posSec);
        @Nullable LrcParser.LyricLine activeLine =
                (activeIdx >= 0 && activeIdx < lyrics.size()) ? lyrics.get(activeIdx) : null;

        boolean showRo = !MonoFlacConfig.CLIENT_SPEC.isLoaded() || MonoFlacConfig.CLIENT.showRomaji.get();
        boolean showTh = !MonoFlacConfig.CLIENT_SPEC.isLoaded() || MonoFlacConfig.CLIENT.showThai.get();
        boolean showEn = MonoFlacConfig.CLIENT_SPEC.isLoaded() && MonoFlacConfig.CLIENT.showEnglish.get();

        List<StyledSubtitle> subtitles = new ArrayList<>();
        if (activeLine != null) {
            if (showRo && !activeLine.romaji().isEmpty()) {
                subtitles.add(new StyledSubtitle(elide(font, activeLine.romaji(), maxContentW), COL_ROMAJI));
            }
            if (showTh && !activeLine.translationTh().isEmpty()) {
                subtitles.add(new StyledSubtitle(elide(font, activeLine.translationTh(), maxContentW), COL_THAI));
            }
            if (showEn && !activeLine.translationEn().isEmpty()) {
                subtitles.add(new StyledSubtitle(elide(font, activeLine.translationEn(), maxContentW), COL_SECONDARY));
            }
        }

        int contentW = dotSpace + font.width(headerText) + 6 + badgeW;
        boolean hasLyricText = activeLine != null && !activeLine.text().isEmpty();
        if (hasLyricText) {
            contentW = Math.max(contentW, Math.min(maxContentW, font.width(activeLine.text())));
        }
        for (StyledSubtitle sub : subtitles) {
            contentW = Math.max(contentW, font.width(sub.text));
        }

        int pillW = Math.min(maxPillW, Math.max(130, contentW + innerPadX * 2 + 4));
        int lineCount = 1 + (hasLyricText ? 1 : 0) + subtitles.size();
        int pillH = innerPadY * 2 + lineCount * 11 - 2 + (hasLyricText ? 2 : 0);

        int x = 8;
        int y = 8;
        drawPillFrame(gg, x, y, pillW, pillH, COL_ACCENT);

        int textX = x + innerPadX + 3;
        int curY = y + innerPadY;

        // Status dot
        int dotColor = controller.isPlaying() ? COL_GREEN : COL_AMBER;
        gg.fill(textX, curY + 2, textX + 4, curY + 6, dotColor);

        // Header + Mode badge
        gg.drawString(font, headerText, textX + dotSpace, curY, COL_TEXT, false);
        int badgeColor = controller.isSpeakerMode() ? COL_ACCENT : COL_SECONDARY;
        gg.drawString(font, modeBadge, x + pillW - innerPadX - badgeW, curY, badgeColor, false);
        curY += 12;

        // Active lyric line with syllable highlight
        if (hasLyricText) {
            drawSyllableLine(gg, font, activeLine, posSec, textX, curY, maxContentW);
            curY += 12;
        }

        // Subtitles
        for (StyledSubtitle sub : subtitles) {
            gg.drawString(font, sub.text, textX, curY, sub.color, false);
            curY += 10;
        }
    }

    private static void renderRemoteHud(GuiGraphics gg, Font font, RemoteAudioManager.RemoteTrackInfo info) {
        int screenW = gg.guiWidth();
        int maxPillW = Math.max(140, Math.min(270, screenW - 16));
        int innerPadX = 8;
        int innerPadY = 6;
        int maxContentW = maxPillW - innerPadX * 2 - 4;

        String title = info.title().isEmpty() ? "Audio Stream" : info.title();
        long distMeters = Math.max(0L, Math.round(info.distance()));
        String headerRaw = "\u266A " + info.senderName() + ": " + title + " (" + distMeters + "m)";
        String badge = "[3D]";
        int badgeW = font.width(badge);
        String headerText = elide(font, headerRaw, maxContentW - badgeW - 6);

        String lyricText = info.activeLyric().isEmpty() ? "" : elide(font, info.activeLyric(), maxContentW);

        int contentW = font.width(headerText) + 6 + badgeW;
        if (!lyricText.isEmpty()) {
            contentW = Math.max(contentW, font.width(lyricText));
        }

        int pillW = Math.min(maxPillW, Math.max(130, contentW + innerPadX * 2 + 4));
        int pillH = innerPadY * 2 + (lyricText.isEmpty() ? 10 : 22);

        int x = 8;
        int y = 8;
        drawPillFrame(gg, x, y, pillW, pillH, COL_ACCENT);

        int textX = x + innerPadX + 3;
        int curY = y + innerPadY;

        gg.drawString(font, headerText, textX, curY, COL_TEXT, false);
        gg.drawString(font, badge, x + pillW - innerPadX - badgeW, curY, COL_ACCENT, false);

        if (!lyricText.isEmpty()) {
            gg.drawString(font, lyricText, textX, curY + 12, COL_WHITE, false);
        }
    }

    private static void drawPillFrame(GuiGraphics gg, int x, int y, int w, int h, int accentColor) {
        // Translucent dark body
        gg.fill(x + 1, y + 1, x + w - 1, y + h - 1, COL_BG);
        // Subtle 1px border (cut corners for pill feel)
        gg.fill(x + 1, y, x + w - 1, y + 1, COL_BORDER);
        gg.fill(x + 1, y + h - 1, x + w - 1, y + h, COL_BORDER);
        gg.fill(x, y + 1, x + 1, y + h - 1, COL_BORDER);
        gg.fill(x + w - 1, y + 1, x + w, y + h - 1, COL_BORDER);
        // Left accent stripe
        gg.fill(x + 2, y + 3, x + 4, y + h - 3, accentColor);
    }

    private static void drawSyllableLine(
            GuiGraphics gg,
            Font font,
            LrcParser.LyricLine line,
            double posSec,
            int x,
            int y,
            int maxWidth
    ) {
        List<LrcParser.LyricWord> words = line.words();
        if (words.isEmpty()) {
            gg.drawString(font, elide(font, line.text(), maxWidth), x, y, COL_WHITE, false);
            return;
        }

        int drawX = x;
        int rightLimit = x + maxWidth;
        for (int i = 0; i < words.size(); i++) {
            LrcParser.LyricWord word = words.get(i);
            String txt = word.text();
            if (txt.isEmpty()) {
                continue;
            }
            double progress = LrcParser.computeWordProgress(word, posSec);
            int color;
            if (progress >= 1.0) {
                color = COL_WHITE;
            } else if (progress > 0.0) {
                color = COL_ACCENT;
            } else {
                color = COL_UNSUNG;
            }

            int wordW = font.width(txt);
            if (drawX + wordW > rightLimit) {
                int avail = rightLimit - drawX;
                if (avail > font.width("...")) {
                    gg.drawString(font, elide(font, txt, avail), drawX, y, color, false);
                }
                break;
            }
            gg.drawString(font, txt, drawX, y, color, false);
            drawX += wordW;
        }
    }

    private static String elide(Font font, String text, int maxWidth) {
        if (text == null || text.isEmpty() || maxWidth <= 0) {
            return "";
        }
        if (font.width(text) <= maxWidth) {
            return text;
        }
        int ellW = font.width("...");
        if (maxWidth <= ellW) {
            return ".";
        }
        return font.plainSubstrByWidth(text, maxWidth - ellW) + "...";
    }

    private record StyledSubtitle(String text, int color) {
    }
}
