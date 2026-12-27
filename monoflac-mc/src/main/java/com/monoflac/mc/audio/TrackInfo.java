package com.monoflac.mc.audio;

import java.nio.file.Path;
import java.util.Locale;

/**
 * Immutable metadata and technical audio specification for a single track.
 */
public record TrackInfo(
        String path,
        String title,
        String artist,
        String album,
        String year,
        String codec,
        double duration,
        int sampleRate,
        int bitDepth,
        int channels,
        long bitrate,
        long fileSize,
        String embeddedLyrics
) {
    public TrackInfo {
        path = path == null ? "" : path;
        title = title == null ? "" : title;
        artist = artist == null ? "" : artist;
        album = album == null ? "" : album;
        year = year == null ? "" : year;
        codec = codec == null ? "" : codec;
        duration = (Double.isFinite(duration) && duration > 0.0) ? duration : 0.0;
        sampleRate = Math.max(0, sampleRate);
        bitDepth = Math.max(0, bitDepth);
        channels = Math.max(0, channels);
        bitrate = Math.max(0L, bitrate);
        fileSize = Math.max(0L, fileSize);
        embeddedLyrics = embeddedLyrics == null ? "" : embeddedLyrics;
    }

    /**
     * Creates a fallback TrackInfo derived purely from a file path and size when probing fails.
     */
    public static TrackInfo fallback(Path file, long fileSize) {
        String pathStr = file == null ? "" : file.toAbsolutePath().normalize().toString();
        String fileName = (file == null || file.getFileName() == null) ? "" : file.getFileName().toString();
        String stem = stripExtension(fileName);
        String ext = extractExtensionUpper(fileName);
        return new TrackInfo(
                pathStr,
                stem.isEmpty() ? fileName : stem,
                "Unknown Artist",
                "Unknown Album",
                "",
                ext,
                0.0,
                0,
                0,
                2,
                0L,
                Math.max(0L, fileSize),
                ""
        );
    }

    /**
     * Formats a clean technical specification string such as
     * {@code "24-bit / 96.0 kHz • 2854 kbps"}.
     */
    public String formatSpec() {
        StringBuilder sb = new StringBuilder();
        if (bitDepth > 0 && sampleRate > 0) {
            sb.append(String.format(Locale.ROOT, "%d-bit / %.1f kHz", bitDepth, sampleRate / 1000.0));
        } else if (bitDepth > 0) {
            sb.append(bitDepth).append("-bit");
        } else if (sampleRate > 0) {
            sb.append(String.format(Locale.ROOT, "%.1f kHz", sampleRate / 1000.0));
        }

        if (bitrate > 0) {
            long kbps = Math.round(bitrate / 1000.0);
            if (!sb.isEmpty()) {
                sb.append(" \u2022 ");
            }
            sb.append(kbps).append(" kbps");
        }

        if (sb.isEmpty()) {
            if (!codec.isBlank()) {
                return codec.toUpperCase(Locale.ROOT);
            }
            String ext = extractExtensionUpper(path);
            return ext.isEmpty() ? "AUDIO" : ext;
        }
        return sb.toString();
    }

    /**
     * Formats a duration in seconds as {@code "mm:ss"}.
     */
    public static String formatSeconds(double seconds) {
        if (!Double.isFinite(seconds) || seconds < 0.0) {
            seconds = 0.0;
        }
        long total = Math.round(seconds);
        long mins = total / 60L;
        long secs = total % 60L;
        return String.format(Locale.ROOT, "%02d:%02d", mins, secs);
    }

    /**
     * Formats a byte count into a human-readable string ({@code B}, {@code KB}, {@code MB}, {@code GB}).
     */
    public static String formatFileSize(long bytes) {
        if (bytes <= 0L) {
            return "\u2014";
        }
        if (bytes < 1024L) {
            return bytes + " B";
        }
        double kb = bytes / 1024.0;
        if (kb < 1024.0) {
            return String.format(Locale.ROOT, "%.1f KB", kb);
        }
        double mb = kb / 1024.0;
        if (mb < 1024.0) {
            return String.format(Locale.ROOT, "%.1f MB", mb);
        }
        double gb = mb / 1024.0;
        return String.format(Locale.ROOT, "%.2f GB", gb);
    }

    /**
     * Formats a channel count into a human-readable layout label.
     */
    public static String formatChannelLayout(int channels) {
        if (channels <= 0) {
            return "\u2014";
        }
        return switch (channels) {
            case 1 -> "Mono";
            case 2 -> "Stereo";
            case 6 -> "5.1";
            case 8 -> "7.1";
            default -> channels + " ch";
        };
    }

    private static String stripExtension(String fileName) {
        int dot = fileName.lastIndexOf('.');
        if (dot <= 0) {
            return fileName;
        }
        return fileName.substring(0, dot);
    }

    private static String extractExtensionUpper(String pathOrName) {
        if (pathOrName == null || pathOrName.isEmpty()) {
            return "";
        }
        int slash = Math.max(pathOrName.lastIndexOf('/'), pathOrName.lastIndexOf('\\'));
        int dot = pathOrName.lastIndexOf('.');
        if (dot <= slash || dot == pathOrName.length() - 1) {
            return "";
        }
        return pathOrName.substring(dot + 1).toUpperCase(Locale.ROOT);
    }
}
