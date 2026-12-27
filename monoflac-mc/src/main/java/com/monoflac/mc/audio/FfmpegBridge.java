package com.monoflac.mc.audio;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.FileVisitResult;
import java.nio.file.Files;
import java.nio.file.InvalidPathException;
import java.nio.file.Path;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Optional;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Pure-Java bridge to {@code ffmpeg} and {@code ffprobe} for audio scanning,
 * metadata probing, cover-art extraction, and live {@code s16le} PCM streaming.
 */
public final class FfmpegBridge {

    public static final Set<String> SUPPORTED_EXTENSIONS = Set.of(
            ".flac", ".wav", ".mp3", ".m4a", ".aac", ".ogg",
            ".oga", ".opus", ".alac", ".wma", ".wv", ".ape"
    );

    private static final List<String> SIBLING_COVER_NAMES = List.of(
            "cover", "folder", "front", "album"
    );
    private static final Set<String> SIBLING_COVER_EXTS = Set.of(
            ".png", ".jpg", ".jpeg", ".webp"
    );
    private static final byte[] PNG_MAGIC = {
            (byte) 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A
    };

    private static final Pattern YEAR_PATTERN = Pattern.compile("\\b((?:1[89]|20)\\d{2})\\b");
    private static final long PROBE_TIMEOUT_MS = 10_000L;
    private static final long COVER_TIMEOUT_MS = 8_000L;
    private static final long VERSION_TIMEOUT_MS = 3_000L;
    private static final int MAX_PROBE_BYTES = 4 * 1024 * 1024;
    private static final int MAX_COVER_BYTES = 8 * 1024 * 1024;

    private final Path configDir;
    private final Path ffmpegPath;
    private final Path ffprobePath;

    /**
     * Structured availability result with human-readable diagnostic status.
     */
    public record AvailabilityStatus(
            boolean available,
            boolean ffmpegFound,
            boolean ffprobeFound,
            String ffmpegPath,
            String ffprobePath,
            String message
    ) {
    }

    /**
     * Live decoded {@code s16le} PCM stream backed by an {@code ffmpeg} child process.
     * Calling {@link #close()} forcibly terminates the process so no zombie processes leak.
     */
    public static final class PcmStream implements AutoCloseable {
        private final Process process;
        private final InputStream stdout;
        private final int sampleRate;
        private final int channels;
        private final AtomicBoolean closed = new AtomicBoolean(false);

        private PcmStream(Process process, int sampleRate, int channels) {
            this.process = process;
            this.stdout = process.getInputStream();
            this.sampleRate = sampleRate;
            this.channels = channels;
        }

        public int read(byte[] buf) throws IOException {
            return read(buf, 0, buf.length);
        }

        public int read(byte[] buf, int off, int len) throws IOException {
            if (closed.get()) {
                return -1;
            }
            return stdout.read(buf, off, len);
        }

        /**
         * Reads up to {@code len} bytes across partial pipe reads until either {@code len}
         * bytes have been read or EOF is reached. Returns total bytes read, or {@code -1} on immediate EOF.
         */
        public int readFully(byte[] buf, int off, int len) throws IOException {
            if (closed.get()) {
                return -1;
            }
            int total = 0;
            while (total < len) {
                if (closed.get()) {
                    return -1;
                }
                int n = stdout.read(buf, off + total, len - total);
                if (n < 0) {
                    return total == 0 ? -1 : total;
                }
                total += n;
            }
            return total;
        }

        public int getSampleRate() {
            return sampleRate;
        }

        public int getChannels() {
            return channels;
        }

        public boolean isOpen() {
            return !closed.get() && process.isAlive();
        }

        @Override
        public void close() {
            if (!closed.compareAndSet(false, true)) {
                return;
            }
            // Terminate child process BEFORE closing stdout so any decode thread blocked in
            // stdout.read() unblocks cleanly instead of contending on stream close.
            if (process.isAlive()) {
                process.destroyForcibly();
            }
            try {
                process.waitFor(500L, TimeUnit.MILLISECONDS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
            try {
                stdout.close();
            } catch (IOException ignored) {
            }
            try {
                process.getOutputStream().close();
            } catch (IOException ignored) {
            }
            try {
                process.getErrorStream().close();
            } catch (IOException ignored) {
            }
        }
    }

    /**
     * Creates a bridge discovering {@code ffmpeg} and {@code ffprobe} from the system {@code PATH}.
     */
    public FfmpegBridge() {
        this(null, null, null);
    }

    /**
     * Creates a bridge checking explicit paths first, then {@code configDir/ffmpeg(.exe)},
     * and finally the system {@code PATH}.
     */
    public FfmpegBridge(Path configDir, String configuredFfmpegPath, String configuredFfprobePath) {
        this.configDir = configDir;
        this.ffmpegPath = discoverBinary("ffmpeg", configuredFfmpegPath, configDir);
        this.ffprobePath = discoverBinary("ffprobe", configuredFfprobePath, configDir);
    }

    public Optional<Path> getFfmpegPath() {
        return Optional.ofNullable(ffmpegPath);
    }

    public Optional<Path> getFfprobePath() {
        return Optional.ofNullable(ffprobePath);
    }

    /**
     * Checks whether both {@code ffmpeg} and {@code ffprobe} are discovered and executable,
     * returning a detailed human-readable status.
     */
    public AvailabilityStatus checkAvailability() {
        boolean ffmpegOk = ffmpegPath != null && canExecuteVersion(ffmpegPath);
        boolean ffprobeOk = ffprobePath != null && canExecuteVersion(ffprobePath);
        String ffmpegStr = ffmpegPath == null ? "" : ffmpegPath.toString();
        String ffprobeStr = ffprobePath == null ? "" : ffprobePath.toString();

        if (ffmpegOk && ffprobeOk) {
            return new AvailabilityStatus(
                    true, true, true, ffmpegStr, ffprobeStr,
                    "FFmpeg & FFprobe ready (" + ffmpegStr + ")");
        }
        StringBuilder msg = new StringBuilder();
        if (!ffmpegOk && !ffprobeOk) {
            msg.append("FFmpeg and FFprobe were not found.");
        } else if (!ffmpegOk) {
            msg.append("FFmpeg was not found (FFprobe is at ").append(ffprobeStr).append(").");
        } else {
            msg.append("FFprobe was not found (FFmpeg is at ").append(ffmpegStr).append(").");
        }
        if (configDir != null) {
            msg.append(" Install FFmpeg on your PATH or place binaries in ").append(configDir).append('.');
        } else {
            msg.append(" Install FFmpeg on your system PATH or configure its path.");
        }
        return new AvailabilityStatus(false, ffmpegOk, ffprobeOk, ffmpegStr, ffprobeStr, msg.toString());
    }

    /**
     * Returns a clear human-readable availability status string.
     */
    public String isAvailableStatus() {
        return checkAvailability().message();
    }

    /**
     * Returns {@code true} if both {@code ffmpeg} and {@code ffprobe} are available and runnable.
     */
    public boolean isAvailable() {
        return checkAvailability().available();
    }

    /**
     * Returns {@code true} if {@code path} has a supported audio file extension.
     */
    public static boolean isSupportedAudioFile(Path path) {
        if (path == null || path.getFileName() == null) {
            return false;
        }
        String name = path.getFileName().toString();
        int dot = name.lastIndexOf('.');
        if (dot < 0) {
            return false;
        }
        String ext = name.substring(dot).toLowerCase(Locale.ROOT);
        return SUPPORTED_EXTENSIONS.contains(ext);
    }

    /**
     * Recursively scans {@code rootDir} for supported audio files, returning a cleanly sorted list.
     */
    public static List<Path> scanAudioFiles(Path rootDir) {
        if (rootDir == null || !Files.exists(rootDir)) {
            return List.of();
        }
        if (Files.isRegularFile(rootDir)) {
            return isSupportedAudioFile(rootDir)
                    ? List.of(rootDir.toAbsolutePath().normalize())
                    : List.of();
        }
        if (!Files.isDirectory(rootDir)) {
            return List.of();
        }

        List<Path> found = new ArrayList<>();
        try {
            Files.walkFileTree(rootDir, new SimpleFileVisitor<>() {
                @Override
                public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) {
                    if (attrs.isRegularFile() && isSupportedAudioFile(file)) {
                        found.add(file.toAbsolutePath().normalize());
                    }
                    return FileVisitResult.CONTINUE;
                }

                @Override
                public FileVisitResult visitFileFailed(Path file, IOException exc) {
                    return FileVisitResult.CONTINUE;
                }
            });
        } catch (IOException ignored) {
            // Return whatever was discovered before the error.
        }

        found.sort(Comparator.comparing((Path p) -> p.toString().toLowerCase(Locale.ROOT))
                .thenComparing(Path::toString));
        return List.copyOf(found);
    }

    /**
     * Probes an audio file using {@code ffprobe -v quiet -print_format json -show_format -show_streams}.
     * Falls back cleanly to filename-derived metadata if {@code ffprobe} is missing or fails.
     */
    public TrackInfo probeTrack(Path file) {
        if (file == null) {
            return TrackInfo.fallback(null, 0L);
        }
        Path normalized = file.toAbsolutePath().normalize();
        long fileSize = 0L;
        if (Files.isRegularFile(normalized)) {
            try {
                fileSize = Files.size(normalized);
            } catch (IOException ignored) {
            }
        } else {
            return TrackInfo.fallback(normalized, 0L);
        }

        TrackInfo fallback = TrackInfo.fallback(normalized, fileSize);
        if (ffprobePath == null) {
            return fallback;
        }

        List<String> cmd = List.of(
                ffprobePath.toString(),
                "-v", "quiet",
                "-print_format", "json",
                "-show_format",
                "-show_streams",
                normalized.toString()
        );
        byte[] jsonBytes = runProcessCaptureStdout(cmd, MAX_PROBE_BYTES, PROBE_TIMEOUT_MS);
        if (jsonBytes.length == 0) {
            return fallback;
        }

        String json = new String(jsonBytes, StandardCharsets.UTF_8);
        return parseFfprobeJson(json, fallback);
    }

    /**
     * Package-private parser for {@code ffprobe} JSON output (also directly unit-testable).
     */
    static TrackInfo parseFfprobeJson(String json, TrackInfo fallback) {
        Object rootObj;
        try {
            rootObj = MinimalJson.parse(json);
        } catch (IllegalArgumentException ignored) {
            return fallback;
        }
        Map<String, Object> root = MinimalJson.asMap(rootObj);
        if (root == null) {
            return fallback;
        }

        String title = fallback.title();
        String artist = fallback.artist();
        String album = fallback.album();
        String year = "";
        String codec = "";
        String embeddedLyrics = "";
        double duration = 0.0;
        int sampleRate = 0;
        int bitDepth = 0;
        int channels = 2;
        long bitrate = 0L;
        long fileSize = fallback.fileSize();

        Map<String, Object> format = MinimalJson.asMap(root.get("format"));
        Map<String, Object> formatTags = null;
        if (format != null) {
            duration = MinimalJson.asDouble(format.get("duration"), 0.0);
            bitrate = MinimalJson.asLong(format.get("bit_rate"), 0L);
            if (fileSize <= 0L) {
                fileSize = MinimalJson.asLong(format.get("size"), 0L);
            }
            formatTags = MinimalJson.asMap(format.get("tags"));
        }

        Map<String, Object> audioStream = null;
        List<Object> streams = MinimalJson.asList(root.get("streams"));
        if (streams != null) {
            for (Object sObj : streams) {
                Map<String, Object> stream = MinimalJson.asMap(sObj);
                if (stream != null && "audio".equalsIgnoreCase(MinimalJson.asString(stream.get("codec_type")))) {
                    audioStream = stream;
                    break;
                }
            }
        }

        Map<String, Object> streamTags = null;
        if (audioStream != null) {
            sampleRate = MinimalJson.asInt(audioStream.get("sample_rate"), 0);
            int ch = MinimalJson.asInt(audioStream.get("channels"), 0);
            channels = ch > 0 ? ch : 2;
            if (duration <= 0.0) {
                duration = MinimalJson.asDouble(audioStream.get("duration"), 0.0);
            }
            if (bitrate <= 0L) {
                bitrate = MinimalJson.asLong(audioStream.get("bit_rate"), 0L);
            }

            int rawBits = MinimalJson.asInt(audioStream.get("bits_per_raw_sample"), 0);
            int codedBits = MinimalJson.asInt(audioStream.get("bits_per_sample"), 0);
            if (rawBits > 0) {
                bitDepth = rawBits;
            } else if (codedBits > 0) {
                bitDepth = codedBits;
            } else {
                bitDepth = bitDepthFromSampleFmt(MinimalJson.asString(audioStream.get("sample_fmt")));
            }

            String codecName = MinimalJson.asString(audioStream.get("codec_name"));
            if (codecName != null && !codecName.isBlank() && !"none".equalsIgnoreCase(codecName)) {
                String lower = codecName.toLowerCase(Locale.ROOT);
                codec = lower.startsWith("pcm_") ? "WAV" : codecName.toUpperCase(Locale.ROOT);
            }
            streamTags = MinimalJson.asMap(audioStream.get("tags"));
        }

        // Apply format tags first, then stream tags (stream tags can fill missing fields or override).
        List<Map<String, Object>> tagMaps = new ArrayList<>(2);
        if (formatTags != null) {
            tagMaps.add(formatTags);
        }
        if (streamTags != null) {
            tagMaps.add(streamTags);
        }
        for (Map<String, Object> tMap : tagMaps) {
            String t = findTag(tMap, "title");
            if (!t.isEmpty()) {
                title = t;
            }
            String a = findTag(tMap, "artist", "album_artist", "albumartist");
            if (!a.isEmpty()) {
                artist = a;
            }
            String alb = findTag(tMap, "album");
            if (!alb.isEmpty()) {
                album = alb;
            }
            if (year.isEmpty()) {
                String yrRaw = findTag(tMap, "date", "year", "tyer", "tdrc");
                if (!yrRaw.isEmpty()) {
                    Matcher m = YEAR_PATTERN.matcher(yrRaw);
                    if (m.find()) {
                        year = m.group(1);
                    }
                }
            }
            if (embeddedLyrics.isEmpty()) {
                embeddedLyrics = findLyricsTag(tMap);
            }
        }

        if (codec.isEmpty()) {
            codec = fallback.codec();
        }
        if (bitrate <= 0L && fileSize > 0L && duration > 0.0) {
            bitrate = Math.round((fileSize * 8.0) / duration);
        }

        return new TrackInfo(
                fallback.path(),
                title,
                artist,
                album,
                year,
                codec,
                duration,
                sampleRate,
                bitDepth,
                channels,
                bitrate,
                fileSize,
                embeddedLyrics
        );
    }

    /**
     * Extracts embedded cover art scaled to {@code maxSizePx} as PNG bytes,
     * falling back to sibling folder images ({@code cover.jpg}, {@code cover.png},
     * {@code folder.jpg}, {@code folder.png}, etc.).
     * Returns an empty array if no cover art is found.
     */
    public byte[] extractCoverArtPng(Path file, int maxSizePx) {
        if (file == null || !Files.isRegularFile(file)) {
            return new byte[0];
        }
        int maxPx = maxSizePx <= 0 ? 256 : Math.min(maxSizePx, 2048);
        String scaleFilter = "scale='min(" + maxPx + ",iw)':-1";

        // 1. Embedded cover art via FFmpeg
        if (ffmpegPath != null) {
            List<String> cmd = List.of(
                    ffmpegPath.toString(),
                    "-nostdin",
                    "-v", "error",
                    "-i", file.toAbsolutePath().normalize().toString(),
                    "-an",
                    "-map", "0:v:0",
                    "-vf", scaleFilter,
                    "-vcodec", "png",
                    "-vframes", "1",
                    "-f", "image2pipe",
                    "pipe:1"
            );
            byte[] png = runProcessCaptureStdout(cmd, MAX_COVER_BYTES, COVER_TIMEOUT_MS);
            if (isPngBytes(png)) {
                return png;
            }
        }

        // 2. Sibling folder artwork fallback
        Path sibling = findSiblingCoverFile(file);
        if (sibling == null) {
            return new byte[0];
        }
        if (ffmpegPath != null) {
            List<String> cmd = List.of(
                    ffmpegPath.toString(),
                    "-nostdin",
                    "-v", "error",
                    "-i", sibling.toAbsolutePath().normalize().toString(),
                    "-vf", scaleFilter,
                    "-vcodec", "png",
                    "-vframes", "1",
                    "-f", "image2pipe",
                    "pipe:1"
            );
            byte[] png = runProcessCaptureStdout(cmd, MAX_COVER_BYTES, COVER_TIMEOUT_MS);
            if (isPngBytes(png)) {
                return png;
            }
        }
        // Raw PNG fallback if FFmpeg was unavailable
        try {
            long sz = Files.size(sibling);
            if (sz > 0 && sz <= MAX_COVER_BYTES) {
                byte[] raw = Files.readAllBytes(sibling);
                if (isPngBytes(raw)) {
                    return raw;
                }
            }
        } catch (IOException ignored) {
        }
        return new byte[0];
    }

    /**
     * Opens a live {@code s16le} PCM stream decoded by {@code ffmpeg}.
     *
     * @param file       audio file to decode
     * @param startSec   seek offset in seconds ({@code <= 0} starts at beginning)
     * @param sampleRate target output sample rate in Hz (e.g. {@code 48000} or {@code 32000})
     * @param channels   target output channel count ({@code 1} for mono 3D, {@code 2} for stereo 2D)
     */
    public PcmStream openPcmStream(Path file, double startSec, int sampleRate, int channels) throws IOException {
        if (ffmpegPath == null) {
            throw new IOException("FFmpeg executable not found");
        }
        if (file == null || !Files.isRegularFile(file)) {
            throw new IOException("Audio file does not exist: " + file);
        }
        if (sampleRate <= 0) {
            throw new IllegalArgumentException("Invalid sampleRate: " + sampleRate);
        }
        if (channels < 1 || channels > 8) {
            throw new IllegalArgumentException("Invalid channels: " + channels);
        }

        List<String> cmd = new ArrayList<>();
        cmd.add(ffmpegPath.toString());
        cmd.add("-nostdin");
        cmd.add("-v");
        cmd.add("error");
        if (Double.isFinite(startSec) && startSec > 0.001) {
            cmd.add("-ss");
            cmd.add(String.format(Locale.ROOT, "%.3f", startSec));
        }
        cmd.add("-i");
        cmd.add(file.toAbsolutePath().normalize().toString());
        cmd.add("-vn");
        cmd.add("-f");
        cmd.add("s16le");
        cmd.add("-ac");
        cmd.add(String.valueOf(channels));
        cmd.add("-ar");
        cmd.add(String.valueOf(sampleRate));
        cmd.add("pipe:1");

        ProcessBuilder pb = new ProcessBuilder(cmd);
        pb.redirectError(ProcessBuilder.Redirect.DISCARD);
        Process proc = pb.start();
        return new PcmStream(proc, sampleRate, channels);
    }

    private static Path discoverBinary(String baseName, String configuredPath, Path configDir) {
        boolean isWindows = System.getProperty("os.name", "")
                .toLowerCase(Locale.ROOT).contains("win");
        List<String> names = isWindows
                ? List.of(baseName + ".exe", baseName)
                : List.of(baseName, baseName + ".exe");

        // 1. Explicit configured path
        Path explicit = parsePathSafe(configuredPath);
        if (explicit != null) {
            if (isUsableExecutable(explicit)) {
                return explicit.toAbsolutePath().normalize();
            }
            if (Files.isDirectory(explicit)) {
                for (String name : names) {
                    Path candidate = explicit.resolve(name);
                    if (isUsableExecutable(candidate)) {
                        return candidate.toAbsolutePath().normalize();
                    }
                }
            }
        }

        // 2. configDir/ffmpeg(.exe) or configDir/bin/ffmpeg(.exe)
        if (configDir != null) {
            for (String name : names) {
                Path candidate = configDir.resolve(name);
                if (isUsableExecutable(candidate)) {
                    return candidate.toAbsolutePath().normalize();
                }
            }
            Path binDir = configDir.resolve("bin");
            for (String name : names) {
                Path candidate = binDir.resolve(name);
                if (isUsableExecutable(candidate)) {
                    return candidate.toAbsolutePath().normalize();
                }
            }
        }

        // 3. System PATH
        String pathEnv = System.getenv("PATH");
        if (pathEnv != null && !pathEnv.isEmpty()) {
            String[] entries = pathEnv.split(Pattern.quote(File.pathSeparator));
            for (String entry : entries) {
                Path dir = parsePathSafe(entry);
                if (dir == null) {
                    continue;
                }
                for (String name : names) {
                    try {
                        Path candidate = dir.resolve(name);
                        if (isUsableExecutable(candidate)) {
                            return candidate.toAbsolutePath().normalize();
                        }
                    } catch (InvalidPathException ignored) {
                    }
                }
            }
        }

        // 4. Common Unix fallback locations
        if (!isWindows) {
            for (String dirStr : new String[]{"/usr/bin", "/usr/local/bin", "/opt/homebrew/bin"}) {
                Path candidate = Path.of(dirStr, baseName);
                if (isUsableExecutable(candidate)) {
                    return candidate.toAbsolutePath().normalize();
                }
            }
        }

        return null;
    }

    /**
     * Strips surrounding whitespace and quotes (common in Windows {@code PATH} and user config)
     * and converts to a {@link Path}, returning {@code null} if blank or invalid.
     */
    static Path parsePathSafe(String raw) {
        if (raw == null || raw.indexOf('\0') >= 0) {
            return null;
        }
        String s = raw.strip();
        if (s.length() >= 2 && ((s.startsWith("\"") && s.endsWith("\""))
                || (s.startsWith("'") && s.endsWith("'")))) {
            s = s.substring(1, s.length() - 1).strip();
        }
        if (s.isEmpty()) {
            return null;
        }
        try {
            return Path.of(s);
        } catch (InvalidPathException ignored) {
            return null;
        }
    }

    private static void terminateAndReap(Process proc) {
        if (proc == null) {
            return;
        }
        if (proc.isAlive()) {
            proc.destroyForcibly();
        }
        try {
            proc.waitFor(500L, TimeUnit.MILLISECONDS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    private static boolean isUsableExecutable(Path path) {
        return path != null && Files.isRegularFile(path) && Files.isExecutable(path);
    }

    private static boolean canExecuteVersion(Path binary) {
        Process proc = null;
        try {
            ProcessBuilder pb = new ProcessBuilder(binary.toString(), "-version");
            pb.redirectOutput(ProcessBuilder.Redirect.DISCARD);
            pb.redirectError(ProcessBuilder.Redirect.DISCARD);
            proc = pb.start();
            boolean finished = proc.waitFor(VERSION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
            if (!finished) {
                terminateAndReap(proc);
                return false;
            }
            return proc.exitValue() == 0;
        } catch (IOException e) {
            return false;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            terminateAndReap(proc);
            return false;
        }
    }

    private static byte[] runProcessCaptureStdout(List<String> cmd, int maxBytes, long timeoutMs) {
        Process proc = null;
        try {
            ProcessBuilder pb = new ProcessBuilder(cmd);
            pb.redirectError(ProcessBuilder.Redirect.DISCARD);
            proc = pb.start();

            Process running = proc;
            ByteArrayOutputStream baos = new ByteArrayOutputStream();
            AtomicBoolean overflow = new AtomicBoolean(false);

            Thread reader = new Thread(() -> {
                byte[] buf = new byte[8192];
                try (InputStream in = running.getInputStream()) {
                    int n;
                    while ((n = in.read(buf)) >= 0) {
                        if (baos.size() + n > maxBytes) {
                            overflow.set(true);
                            running.destroyForcibly();
                            break;
                        }
                        baos.write(buf, 0, n);
                    }
                } catch (IOException ignored) {
                }
            }, "monoflac-proc-reader");
            reader.setDaemon(true);
            reader.start();

            boolean finished = proc.waitFor(timeoutMs, TimeUnit.MILLISECONDS);
            if (!finished) {
                terminateAndReap(proc);
                reader.join(500L);
                return new byte[0];
            }
            reader.join(1000L);
            if (reader.isAlive() || overflow.get() || proc.exitValue() != 0) {
                return new byte[0];
            }
            return baos.toByteArray();
        } catch (IOException e) {
            return new byte[0];
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            terminateAndReap(proc);
            return new byte[0];
        } finally {
            if (proc != null && proc.isAlive()) {
                terminateAndReap(proc);
            }
        }
    }

    private static Path findSiblingCoverFile(Path audioFile) {
        Path parent = audioFile.getParent();
        if (parent == null || !Files.isDirectory(parent)) {
            return null;
        }
        Path bestPath = null;
        int bestRank = Integer.MAX_VALUE;
        try (var stream = Files.list(parent)) {
            for (Path entry : stream.toList()) {
                if (!Files.isRegularFile(entry) || entry.getFileName() == null) {
                    continue;
                }
                String fileName = entry.getFileName().toString();
                int dot = fileName.lastIndexOf('.');
                if (dot <= 0) {
                    continue;
                }
                String ext = fileName.substring(dot).toLowerCase(Locale.ROOT);
                if (!SIBLING_COVER_EXTS.contains(ext)) {
                    continue;
                }
                String stem = fileName.substring(0, dot).toLowerCase(Locale.ROOT);
                int idx = SIBLING_COVER_NAMES.indexOf(stem);
                if (idx >= 0) {
                    // Prefer earlier cover names and prefer PNG over JPG on exact tie
                    int rank = idx * 2 + (ext.equals(".png") ? 0 : 1);
                    if (rank < bestRank) {
                        bestRank = rank;
                        bestPath = entry;
                    }
                }
            }
        } catch (IOException ignored) {
        }
        return bestPath;
    }

    private static boolean isPngBytes(byte[] bytes) {
        if (bytes == null || bytes.length < PNG_MAGIC.length) {
            return false;
        }
        for (int i = 0; i < PNG_MAGIC.length; i++) {
            if (bytes[i] != PNG_MAGIC[i]) {
                return false;
            }
        }
        return true;
    }

    private static int bitDepthFromSampleFmt(String sampleFmt) {
        if (sampleFmt == null || sampleFmt.isBlank()) {
            return 0;
        }
        return switch (sampleFmt.toLowerCase(Locale.ROOT)) {
            case "u8", "u8p" -> 8;
            case "s16", "s16p" -> 16;
            case "s32", "s32p", "flt", "fltp" -> 32;
            case "s64", "s64p", "dbl", "dblp" -> 64;
            default -> 0;
        };
    }

    private static String findTag(Map<String, Object> tags, String... keys) {
        for (String want : keys) {
            for (Map.Entry<String, Object> entry : tags.entrySet()) {
                if (entry.getKey().equalsIgnoreCase(want)) {
                    String val = MinimalJson.asString(entry.getValue());
                    if (val != null && !val.isEmpty()) {
                        return val;
                    }
                }
            }
        }
        return "";
    }

    private static String findLyricsTag(Map<String, Object> tags) {
        String[] prefixes = {"lyrics", "unsyncedlyrics", "syncedlyrics", "uslt"};
        for (String prefix : prefixes) {
            for (Map.Entry<String, Object> entry : tags.entrySet()) {
                String keyLower = entry.getKey().toLowerCase(Locale.ROOT);
                if (keyLower.equals(prefix) || keyLower.startsWith(prefix + "-") || keyLower.startsWith(prefix + "_")) {
                    String val = MinimalJson.asString(entry.getValue());
                    if (val != null && !val.isEmpty()) {
                        return val;
                    }
                }
            }
        }
        return "";
    }
}
