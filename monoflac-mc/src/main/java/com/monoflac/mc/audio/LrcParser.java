package com.monoflac.mc.audio;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TreeMap;

/**
 * Full pure-Java port of MonoFLAC's Apple Music-style Enhanced LRC (ELRC) parser.
 *
 * <p>Supports:
 * <ul>
 *   <li>UTF-8 BOM stripping (synced and unsynced fallback)</li>
 *   <li>{@code [mm:ss.xxx]} / {@code [mm:ss.xx]} / {@code [m:ss:xx]} timestamps &amp; multi-timestamp lines</li>
 *   <li>Voice tags ({@code v1:}, {@code v2:}, {@code M:}, {@code F:})</li>
 *   <li>Paired {@code <start>word<end>} (Mornye/Apple) and classic {@code <t1>word1 <t2>word2} syllable timing</li>
 *   <li>Sidecar metadata: {@code [x-romanized]}, {@code [x-translated]}, {@code [x-translated-th]},
 *       Base64 {@code [x-romaji]}, {@code [x-translation]}, {@code [x-translation-th]},
 *       and Base64 JSON {@code [x-romaji-words]}</li>
 *   <li>Duet sidecar attachment across all lines tied at {@code bestDiff} within ±50 ms</li>
 * </ul>
 */
public final class LrcParser {

    private static final double ACTIVE_LEAD_SEC = 0.05;
    private static final long SIDECAR_MAX_DIFF_MS = 50L;

    private LrcParser() {
    }

    /**
     * A single timed word/syllable span within a lyric line.
     */
    public record LyricWord(double startSec, double endSec, String text) {
        public LyricWord {
            text = text == null ? "" : text;
        }
    }

    /**
     * A parsed lyric line with optional voice tag, romanization, translations, and word-level timing.
     */
    public record LyricLine(
            double timeSec,
            double endSec,
            String text,
            String voice,
            String romaji,
            String translationTh,
            String translationEn,
            List<LyricWord> words,
            List<LyricWord> romajiWords
    ) {
        public LyricLine {
            text = text == null ? "" : text;
            voice = voice == null ? "" : voice;
            romaji = romaji == null ? "" : romaji;
            translationTh = translationTh == null ? "" : translationTh;
            translationEn = translationEn == null ? "" : translationEn;
            words = words == null ? List.of() : List.copyOf(words);
            romajiWords = romajiWords == null ? List.of() : List.copyOf(romajiWords);
        }
    }

    private static final class MutableWord {
        double startSec;
        double endSec;
        String text;

        MutableWord(double startSec, double endSec, String text) {
            this.startSec = startSec;
            this.endSec = endSec;
            this.text = text;
        }

        LyricWord freeze() {
            return new LyricWord(startSec, endSec, text);
        }
    }

    private static final class MutableLine {
        double timeSec = 0.0;
        double endSec = 0.0;
        String text = "";
        String voice = "";
        String romaji = "";
        String translationTh = "";
        String translationEn = "";
        final List<MutableWord> words = new ArrayList<>();
        final List<MutableWord> romajiWords = new ArrayList<>();

        LyricLine freeze() {
            List<LyricWord> frozenWords = new ArrayList<>(words.size());
            for (MutableWord w : words) {
                frozenWords.add(w.freeze());
            }
            List<LyricWord> frozenRomajiWords = new ArrayList<>(romajiWords.size());
            for (MutableWord w : romajiWords) {
                frozenRomajiWords.add(w.freeze());
            }
            return new LyricLine(
                    timeSec, endSec, text, voice, romaji, translationTh, translationEn,
                    frozenWords, frozenRomajiWords);
        }
    }

    private record InlineToken(boolean isTs, double tsSec, String text) {
    }

    private static final class SidecarBucket {
        final List<String> plainRomaji = new ArrayList<>();
        final List<String> b64Romaji = new ArrayList<>();
        final List<String> plainTranslationTh = new ArrayList<>();
        final List<String> b64TranslationTh = new ArrayList<>();
        final List<String> plainTranslationEn = new ArrayList<>();
        final List<String> b64TranslationEn = new ArrayList<>();
        final List<List<MutableWord>> romajiWords = new ArrayList<>();
    }

    private record ParsedSidecar(String tag, long ms, String payload) {
    }

    private record VoiceSplit(String voice, String body) {
    }

    private interface FieldAccessor {
        String get(MutableLine line);

        void set(MutableLine line, String value);
    }

    /**
     * Returns {@code true} if any line contains word/syllable-level timing spans.
     */
    public static boolean hasWordTiming(List<LyricLine> lines) {
        if (lines == null) {
            return false;
        }
        for (LyricLine line : lines) {
            if (!line.words().isEmpty()) {
                return true;
            }
        }
        return false;
    }

    /**
     * Parses LRC / Enhanced LRC text into a sorted, timing-finalized list of {@link LyricLine}s.
     */
    public static List<LyricLine> parseLrcContent(String content) {
        if (content == null || content.isEmpty()) {
            return List.of();
        }

        List<MutableLine> result = new ArrayList<>();
        TreeMap<Long, SidecarBucket> sidecars = new TreeMap<>();

        String stripped = stripUtf8Bom(content);
        List<String> rawLines = splitLines(stripped);

        for (String rawLine : rawLines) {
            String trimmedLine = trimAscii(rawLine);
            if (trimmedLine.isEmpty()) {
                continue;
            }

            // 1. Check sidecar metadata tags first ([x-romanized:...], [x-translated-th:...], etc.)
            ParsedSidecar sc = parseSidecarTag(trimmedLine);
            if (sc != null) {
                SidecarBucket bucket = sidecars.computeIfAbsent(sc.ms(), k -> new SidecarBucket());
                switch (sc.tag()) {
                    case "x-romanized" -> {
                        String val = trimAscii(sc.payload());
                        if (!val.isEmpty()) {
                            bucket.plainRomaji.add(val);
                        }
                    }
                    case "x-translated" -> {
                        String val = trimAscii(sc.payload());
                        if (!val.isEmpty()) {
                            bucket.plainTranslationEn.add(val);
                        }
                    }
                    case "x-translated-th" -> {
                        String val = trimAscii(sc.payload());
                        if (!val.isEmpty()) {
                            bucket.plainTranslationTh.add(val);
                        }
                    }
                    case "x-romaji" -> {
                        String val = trimAscii(decodeBase64Utf8(sc.payload()));
                        if (!val.isEmpty()) {
                            bucket.b64Romaji.add(val);
                        }
                    }
                    case "x-translation" -> {
                        String val = trimAscii(decodeBase64Utf8(sc.payload()));
                        if (!val.isEmpty()) {
                            bucket.b64TranslationEn.add(val);
                        }
                    }
                    case "x-translation-th" -> {
                        String val = trimAscii(decodeBase64Utf8(sc.payload()));
                        if (!val.isEmpty()) {
                            bucket.b64TranslationTh.add(val);
                        }
                    }
                    case "x-romaji-words" -> {
                        List<MutableWord> words = decodeRomajiWordsJson(sc.payload());
                        if (!words.isEmpty()) {
                            bucket.romajiWords.add(words);
                        }
                    }
                    default -> {
                    }
                }
                continue;
            }

            // 2. Scan leading [mm:ss.xxx] timestamps (using trimmedLine so indented lines parse cleanly)
            List<Double> timestamps = new ArrayList<>();
            int pos = 0;
            while (pos < trimmedLine.length() && trimmedLine.charAt(pos) == '[') {
                int close = trimmedLine.indexOf(']', pos + 1);
                if (close < 0) {
                    break;
                }
                double ts = parseTimestampBody(trimmedLine, pos + 1, close);
                if (Double.isNaN(ts)) {
                    break;
                }
                timestamps.add(ts);
                pos = close + 1;
            }
            if (timestamps.isEmpty()) {
                continue;
            }

            VoiceSplit voiceSplit = extractVoiceTag(trimmedLine.substring(pos));
            String voice = voiceSplit.voice();
            String body = voiceSplit.body();

            if (timestamps.size() == 1) {
                List<InlineToken> tokens = tokenizeInlineTimestamps(body);
                boolean hasInline = false;
                for (InlineToken tok : tokens) {
                    if (tok.isTs()) {
                        hasInline = true;
                        break;
                    }
                }

                MutableLine line = new MutableLine();
                line.timeSec = timestamps.get(0);
                line.voice = voice;
                if (hasInline) {
                    buildWordsFromTokens(tokens, line);
                } else {
                    line.text = trimAscii(body);
                }
                result.add(line);
            } else {
                String cleanText = stripInlineTags(body);
                for (double ts : timestamps) {
                    MutableLine line = new MutableLine();
                    line.timeSec = ts;
                    line.voice = voice;
                    line.text = cleanText;
                    result.add(line);
                }
            }
        }

        // Java List.sort uses TimSort, which is guaranteed stable.
        result.sort(Comparator.comparingDouble(l -> l.timeSec));

        attachSidecars(result, sidecars);
        finalizeTimings(result);

        List<LyricLine> frozen = new ArrayList<>(result.size());
        for (MutableLine line : result) {
            frozen.add(line.freeze());
        }
        return List.copyOf(frozen);
    }

    /**
     * Loads lyrics for an audio file:
     * <ol>
     *   <li>Checks sibling {@code <stem>.lrc} UTF-8 file first</li>
     *   <li>Falls back to {@code embeddedLyrics} parsed as LRC</li>
     *   <li>Falls back to unsynced {@code embeddedLyrics} lines ({@code timeSec = -1.0})</li>
     * </ol>
     */
    public static List<LyricLine> loadLyricsForAudioFile(Path audioPath, String embeddedLyrics) {
        if (audioPath != null) {
            Path lrcPath = siblingLrcPath(audioPath);
            if (lrcPath != null && Files.isRegularFile(lrcPath)) {
                try {
                    String content = Files.readString(lrcPath, StandardCharsets.UTF_8);
                    List<LyricLine> parsed = parseLrcContent(content);
                    if (!parsed.isEmpty()) {
                        return parsed;
                    }
                } catch (IOException ignored) {
                    // Fall through to embedded lyrics.
                }
            }
        }

        if (embeddedLyrics != null && !embeddedLyrics.isEmpty()) {
            List<LyricLine> parsed = parseLrcContent(embeddedLyrics);
            if (!parsed.isEmpty()) {
                return parsed;
            }

            // Unsynced embedded lyrics fallback
            List<LyricLine> unsynced = new ArrayList<>();
            for (String rawLine : splitLines(stripUtf8Bom(embeddedLyrics))) {
                unsynced.add(new LyricLine(
                        -1.0, -1.0, trimAscii(rawLine), "", "", "", "", List.of(), List.of()));
            }
            return List.copyOf(unsynced);
        }

        return List.of();
    }

    /**
     * Finds the index of the active lyric line at {@code timeSec} (with a +50 ms visual lead).
     * Returns {@code -1} if {@code lines} is empty, unsynced, or playback is before the first line.
     */
    public static int findActiveLineIndex(List<LyricLine> lines, double timeSec) {
        if (lines == null || lines.isEmpty() || !Double.isFinite(timeSec)) {
            return -1;
        }
        if (lines.get(0).timeSec() < 0.0) {
            return -1;
        }
        int active = -1;
        double threshold = timeSec + ACTIVE_LEAD_SEC;
        for (int i = 0; i < lines.size(); i++) {
            if (lines.get(i).timeSec() <= threshold) {
                active = i;
            } else {
                break;
            }
        }
        return active;
    }

    /**
     * Computes clamped word karaoke fill progress in {@code [0.0, 1.0]} at {@code timeSec}.
     */
    public static double computeWordProgress(LyricWord word, double timeSec) {
        if (word == null || !Double.isFinite(timeSec)) {
            return 0.0;
        }
        if (timeSec <= word.startSec()) {
            return 0.0;
        }
        double duration = word.endSec() - word.startSec();
        if (duration <= 0.0) {
            return timeSec >= word.startSec() ? 1.0 : 0.0;
        }
        if (timeSec >= word.endSec()) {
            return 1.0;
        }
        return (timeSec - word.startSec()) / duration;
    }

    private static Path siblingLrcPath(Path audioPath) {
        Path fileNamePath = audioPath.getFileName();
        if (fileNamePath == null) {
            return null;
        }
        String fileName = fileNamePath.toString();
        int dot = fileName.lastIndexOf('.');
        String lrcName = (dot > 0 ? fileName.substring(0, dot) : fileName) + ".lrc";
        Path parent = audioPath.getParent();
        return parent == null ? Path.of(lrcName) : parent.resolve(lrcName);
    }

    private static String stripUtf8Bom(String s) {
        if (s != null && !s.isEmpty() && s.charAt(0) == '\uFEFF') {
            return s.substring(1);
        }
        return s == null ? "" : s;
    }

    private static List<String> splitLines(String s) {
        List<String> lines = new ArrayList<>();
        int len = s.length();
        int start = 0;
        for (int i = 0; i < len; i++) {
            char c = s.charAt(i);
            if (c == '\n') {
                int end = (i > start && s.charAt(i - 1) == '\r') ? i - 1 : i;
                lines.add(s.substring(start, end));
                start = i + 1;
            } else if (c == '\r') {
                if (i + 1 < len && s.charAt(i + 1) == '\n') {
                    lines.add(s.substring(start, i));
                    i++;
                    start = i + 1;
                } else {
                    lines.add(s.substring(start, i));
                    start = i + 1;
                }
            }
        }
        if (start < len) {
            lines.add(s.substring(start));
        }
        return lines;
    }

    private static boolean isAsciiWs(char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }

    private static String trimAscii(String s) {
        int start = 0;
        int end = s.length();
        while (start < end && isAsciiWs(s.charAt(start))) {
            start++;
        }
        while (end > start && isAsciiWs(s.charAt(end - 1))) {
            end--;
        }
        return (start == 0 && end == s.length()) ? s : s.substring(start, end);
    }

    private static String trimLeftAscii(String s) {
        int start = 0;
        int end = s.length();
        while (start < end && isAsciiWs(s.charAt(start))) {
            start++;
        }
        return start == 0 ? s : s.substring(start);
    }

    private static String trimRightAscii(String s) {
        int end = s.length();
        while (end > 0 && isAsciiWs(s.charAt(end - 1))) {
            end--;
        }
        return end == s.length() ? s : s.substring(0, end);
    }

    private static boolean isAsciiDigit(char c) {
        return c >= '0' && c <= '9';
    }

    private static double parseTimestampBody(String s, int start, int end) {
        int i = start;
        int minStart = i;
        while (i < end && isAsciiDigit(s.charAt(i))) {
            i++;
        }
        int minLen = i - minStart;
        if (minLen < 1 || minLen > 3 || i >= end || s.charAt(i) != ':') {
            return Double.NaN;
        }
        i++; // skip ':'

        int secStart = i;
        while (i < end && isAsciiDigit(s.charAt(i))) {
            i++;
        }
        if (i - secStart != 2) {
            return Double.NaN;
        }

        int mins = 0;
        for (int k = minStart; k < minStart + minLen; k++) {
            mins = mins * 10 + (s.charAt(k) - '0');
        }
        int secs = (s.charAt(secStart) - '0') * 10 + (s.charAt(secStart + 1) - '0');

        double frac = 0.0;
        if (i < end) {
            char sep = s.charAt(i);
            if (sep != '.' && sep != ':') {
                return Double.NaN;
            }
            i++;
            int fracStart = i;
            while (i < end && isAsciiDigit(s.charAt(i))) {
                i++;
            }
            int fracLen = i - fracStart;
            if (fracLen < 1 || fracLen > 3 || i != end) {
                return Double.NaN;
            }
            int fval = 0;
            for (int k = fracStart; k < i; k++) {
                fval = fval * 10 + (s.charAt(k) - '0');
            }
            if (fracLen == 1) {
                frac = fval / 10.0;
            } else if (fracLen == 2) {
                frac = fval / 100.0;
            } else {
                frac = fval / 1000.0;
            }
        }

        return (mins * 60 + secs) + frac;
    }

    private static VoiceSplit extractVoiceTag(String raw) {
        int pos = 0;
        int len = raw.length();
        while (pos < len && (raw.charAt(pos) == ' ' || raw.charAt(pos) == '\t')) {
            pos++;
        }
        if (pos >= len) {
            return new VoiceSplit("", "");
        }

        int i = pos;
        char c0 = Character.toLowerCase(raw.charAt(i));
        if (c0 == 'v' && i + 1 < len && isAsciiDigit(raw.charAt(i + 1))) {
            i++;
            while (i < len && isAsciiDigit(raw.charAt(i))) {
                i++;
            }
            if (i < len && raw.charAt(i) == ':') {
                String voice = raw.substring(pos, i).toLowerCase(Locale.ROOT);
                i++;
                while (i < len && (raw.charAt(i) == ' ' || raw.charAt(i) == '\t')) {
                    i++;
                }
                return new VoiceSplit(voice, raw.substring(i));
            }
        } else if ((c0 == 'm' || c0 == 'f') && i + 1 < len && raw.charAt(i + 1) == ':') {
            String voice = String.valueOf(c0);
            i += 2;
            while (i < len && (raw.charAt(i) == ' ' || raw.charAt(i) == '\t')) {
                i++;
            }
            return new VoiceSplit(voice, raw.substring(i));
        }

        return new VoiceSplit("", raw);
    }

    private static List<InlineToken> tokenizeInlineTimestamps(String raw) {
        List<InlineToken> tokens = new ArrayList<>();
        StringBuilder pending = new StringBuilder();
        int i = 0;
        int len = raw.length();
        while (i < len) {
            if (raw.charAt(i) == '<') {
                int close = raw.indexOf('>', i + 1);
                if (close >= 0) {
                    double ts = parseTimestampBody(raw, i + 1, close);
                    if (!Double.isNaN(ts)) {
                        if (!pending.isEmpty()) {
                            tokens.add(new InlineToken(false, 0.0, pending.toString()));
                            pending.setLength(0);
                        }
                        tokens.add(new InlineToken(true, ts, ""));
                        i = close + 1;
                        continue;
                    }
                }
            }
            pending.append(raw.charAt(i));
            i++;
        }
        if (!pending.isEmpty()) {
            tokens.add(new InlineToken(false, 0.0, pending.toString()));
        }
        return tokens;
    }

    private static String stripInlineTags(String raw) {
        List<InlineToken> tokens = tokenizeInlineTimestamps(raw);
        StringBuilder sb = new StringBuilder();
        for (InlineToken tok : tokens) {
            if (!tok.isTs()) {
                sb.append(tok.text());
            }
        }
        return trimAscii(sb.toString());
    }

    private static byte[] decodeBase64Bytes(String b64) {
        if (b64 == null || b64.isEmpty()) {
            return new byte[0];
        }
        StringBuilder cleaned = new StringBuilder(b64.length());
        for (int i = 0; i < b64.length(); i++) {
            char c = b64.charAt(i);
            if (!isAsciiWs(c)) {
                cleaned.append(c);
            }
        }
        int mod = cleaned.length() % 4;
        if (mod == 1) {
            return new byte[0];
        }
        if (mod == 2) {
            cleaned.append("==");
        } else if (mod == 3) {
            cleaned.append('=');
        }
        try {
            return Base64.getDecoder().decode(cleaned.toString());
        } catch (IllegalArgumentException ignored) {
            return new byte[0];
        }
    }

    private static String decodeBase64Utf8(String b64) {
        byte[] decoded = decodeBase64Bytes(b64);
        if (decoded.length == 0) {
            return "";
        }
        return new String(decoded, StandardCharsets.UTF_8);
    }

    private static List<MutableWord> decodeRomajiWordsJson(String b64) {
        String json = decodeBase64Utf8(b64);
        if (json.isEmpty()) {
            return List.of();
        }
        Object parsed;
        try {
            parsed = MinimalJson.parse(json);
        } catch (IllegalArgumentException ignored) {
            return List.of();
        }
        List<Object> arr = MinimalJson.asList(parsed);
        if (arr == null || arr.isEmpty()) {
            return List.of();
        }

        List<MutableWord> words = new ArrayList<>(arr.size());
        for (Object item : arr) {
            Map<String, Object> obj = MinimalJson.asMap(item);
            if (obj == null) {
                continue;
            }
            String text = MinimalJson.asString(obj.get("text"));
            if (text == null || text.isEmpty()) {
                continue;
            }
            double startMs = MinimalJson.asDouble(obj.get("startTimeMs"), -1.0);
            double endMs = MinimalJson.asDouble(obj.get("endTimeMs"), -1.0);
            if (startMs < 0.0) {
                continue;
            }
            double startSec = startMs / 1000.0;
            double endSec = (endMs > startMs) ? (endMs / 1000.0) : 0.0;
            words.add(new MutableWord(startSec, endSec, text));
        }

        if (!words.isEmpty()) {
            words.get(0).text = trimLeftAscii(words.get(0).text);
            words.get(words.size() - 1).text = trimRightAscii(words.get(words.size() - 1).text);
        }
        return words;
    }

    private static ParsedSidecar parseSidecarTag(String line) {
        if (line.length() < 6 || line.charAt(0) != '[' || line.charAt(line.length() - 1) != ']') {
            return null;
        }
        char c1ch = Character.toLowerCase(line.charAt(1));
        if (c1ch != 'x' || line.charAt(2) != '-') {
            return null;
        }

        int c1 = line.indexOf(':', 3);
        if (c1 < 0) {
            return null;
        }
        int c2 = line.indexOf(':', c1 + 1);
        if (c2 < 0 || c2 <= c1 + 1) {
            return null;
        }

        String tag = line.substring(1, c1).toLowerCase(Locale.ROOT);
        if (!tag.equals("x-romanized")
                && !tag.equals("x-translated")
                && !tag.equals("x-translated-th")
                && !tag.equals("x-romaji")
                && !tag.equals("x-translation")
                && !tag.equals("x-translation-th")
                && !tag.equals("x-romaji-words")) {
            return null;
        }

        long ms = 0L;
        for (int i = c1 + 1; i < c2; i++) {
            char digit = line.charAt(i);
            if (!isAsciiDigit(digit)) {
                return null;
            }
            ms = ms * 10L + (digit - '0');
        }

        String payload = line.substring(c2 + 1, line.length() - 1);
        return new ParsedSidecar(tag, ms, payload);
    }

    private static void buildWordsFromTokens(List<InlineToken> tokens, MutableLine line) {
        line.words.clear();
        line.endSec = 0.0;

        double currentStart = line.timeSec;
        boolean hasStart = true;
        int i = 0;
        while (i < tokens.size()) {
            if (tokens.get(i).isTs()) {
                currentStart = tokens.get(i).tsSec();
                hasStart = true;
                i++;
                continue;
            }

            String seg = tokens.get(i).text();
            double startSec = hasStart ? currentStart : line.timeSec;
            double endSec = 0.0;
            int advance = 1;

            if (i + 1 < tokens.size() && tokens.get(i + 1).isTs()) {
                endSec = tokens.get(i + 1).tsSec();
                // Mornye/Apple paired style: <start>word<end><next_start>next_word<next_end>
                if (i + 2 < tokens.size() && tokens.get(i + 2).isTs()) {
                    currentStart = tokens.get(i + 2).tsSec();
                    hasStart = true;
                    advance = 3;
                } else {
                    // Classic ELRC style: <t1>word1 <t2>word2
                    currentStart = tokens.get(i + 1).tsSec();
                    hasStart = true;
                    advance = 2;
                }
            } else {
                hasStart = false;
            }

            line.words.add(new MutableWord(startSec, endSec, seg));
            i += advance;
        }

        // Trim outer whitespace while keeping internal spaces between words
        while (!line.words.isEmpty()) {
            MutableWord first = line.words.get(0);
            first.text = trimLeftAscii(first.text);
            if (first.text.isEmpty()) {
                line.words.remove(0);
            } else {
                break;
            }
        }
        while (!line.words.isEmpty()) {
            MutableWord last = line.words.get(line.words.size() - 1);
            last.text = trimRightAscii(last.text);
            if (last.text.isEmpty()) {
                line.words.remove(line.words.size() - 1);
            } else {
                break;
            }
        }

        StringBuilder joined = new StringBuilder();
        for (int k = 0; k < line.words.size(); k++) {
            MutableWord w = line.words.get(k);
            joined.append(w.text);
            if (w.endSec <= w.startSec && k + 1 < line.words.size()) {
                double nextStart = line.words.get(k + 1).startSec;
                if (nextStart > w.startSec) {
                    w.endSec = nextStart;
                }
            }
            if (w.endSec > line.endSec) {
                line.endSec = w.endSec;
            }
        }
        line.text = trimAscii(joined.toString());
    }

    private static void attachStringField(
            List<MutableLine> lines,
            List<Integer> matchingIndices,
            List<String> vals,
            FieldAccessor accessor) {
        if (vals.isEmpty()) {
            return;
        }
        if (vals.size() == 1) {
            String value = vals.get(0);
            for (int idx : matchingIndices) {
                MutableLine target = lines.get(idx);
                if (accessor.get(target).isEmpty()) {
                    accessor.set(target, value);
                }
            }
        } else {
            int count = Math.min(vals.size(), matchingIndices.size());
            for (int k = 0; k < count; k++) {
                MutableLine target = lines.get(matchingIndices.get(k));
                if (accessor.get(target).isEmpty()) {
                    accessor.set(target, vals.get(k));
                }
            }
        }
    }

    private static void applyRomajiWords(MutableLine target, List<MutableWord> words) {
        if (target.romajiWords.isEmpty()) {
            for (MutableWord w : words) {
                target.romajiWords.add(new MutableWord(w.startSec, w.endSec, w.text));
            }
            if (target.romaji.isEmpty()) {
                StringBuilder joined = new StringBuilder();
                for (MutableWord w : target.romajiWords) {
                    joined.append(w.text);
                }
                target.romaji = trimAscii(joined.toString());
            }
        }
    }

    private static void attachSidecars(List<MutableLine> lines, TreeMap<Long, SidecarBucket> sidecars) {
        if (lines.isEmpty() || sidecars.isEmpty()) {
            return;
        }

        FieldAccessor romajiAccessor = new FieldAccessor() {
            @Override
            public String get(MutableLine line) {
                return line.romaji;
            }

            @Override
            public void set(MutableLine line, String value) {
                line.romaji = value;
            }
        };
        FieldAccessor transThAccessor = new FieldAccessor() {
            @Override
            public String get(MutableLine line) {
                return line.translationTh;
            }

            @Override
            public void set(MutableLine line, String value) {
                line.translationTh = value;
            }
        };
        FieldAccessor transEnAccessor = new FieldAccessor() {
            @Override
            public String get(MutableLine line) {
                return line.translationEn;
            }

            @Override
            public void set(MutableLine line, String value) {
                line.translationEn = value;
            }
        };

        for (Map.Entry<Long, SidecarBucket> entry : sidecars.entrySet()) {
            long ms = entry.getKey();
            SidecarBucket bucket = entry.getValue();

            long bestDiff = SIDECAR_MAX_DIFF_MS + 1L;
            for (MutableLine line : lines) {
                long lineMs = Math.round(line.timeSec * 1000.0);
                long diff = Math.abs(lineMs - ms);
                if (diff < bestDiff) {
                    bestDiff = diff;
                }
            }
            if (bestDiff > SIDECAR_MAX_DIFF_MS) {
                continue;
            }

            List<Integer> matchingIndices = new ArrayList<>();
            for (int i = 0; i < lines.size(); i++) {
                long lineMs = Math.round(lines.get(i).timeSec * 1000.0);
                if (Math.abs(lineMs - ms) == bestDiff) {
                    matchingIndices.add(i);
                }
            }
            if (matchingIndices.isEmpty()) {
                continue;
            }

            attachStringField(lines, matchingIndices, bucket.plainRomaji, romajiAccessor);
            attachStringField(lines, matchingIndices, bucket.b64Romaji, romajiAccessor);
            attachStringField(lines, matchingIndices, bucket.plainTranslationTh, transThAccessor);
            attachStringField(lines, matchingIndices, bucket.b64TranslationTh, transThAccessor);
            attachStringField(lines, matchingIndices, bucket.plainTranslationEn, transEnAccessor);
            attachStringField(lines, matchingIndices, bucket.b64TranslationEn, transEnAccessor);

            if (!bucket.romajiWords.isEmpty()) {
                if (bucket.romajiWords.size() == 1) {
                    List<MutableWord> words = bucket.romajiWords.get(0);
                    for (int idx : matchingIndices) {
                        applyRomajiWords(lines.get(idx), words);
                    }
                } else {
                    int count = Math.min(bucket.romajiWords.size(), matchingIndices.size());
                    for (int k = 0; k < count; k++) {
                        applyRomajiWords(lines.get(matchingIndices.get(k)), bucket.romajiWords.get(k));
                    }
                }
            }
        }
    }

    private static void finalizeTimings(List<MutableLine> lines) {
        int n = lines.size();
        for (int i = 0; i < n; i++) {
            MutableLine line = lines.get(i);
            if (line.timeSec < 0.0) {
                continue;
            }

            if (line.endSec <= line.timeSec) {
                if (i + 1 < n && lines.get(i + 1).timeSec > line.timeSec) {
                    line.endSec = Math.min(lines.get(i + 1).timeSec, line.timeSec + 8.0);
                } else {
                    line.endSec = line.timeSec + 5.0;
                }
            }

            for (int k = 0; k < line.words.size(); k++) {
                MutableWord w = line.words.get(k);
                if (w.endSec <= w.startSec) {
                    if (k + 1 < line.words.size() && line.words.get(k + 1).startSec > w.startSec) {
                        w.endSec = line.words.get(k + 1).startSec;
                    } else {
                        w.endSec = Math.max(w.startSec + 0.25, line.endSec);
                    }
                }
                if (w.endSec > line.endSec) {
                    line.endSec = w.endSec;
                }
            }

            for (int k = 0; k < line.romajiWords.size(); k++) {
                MutableWord w = line.romajiWords.get(k);
                if (w.endSec <= w.startSec) {
                    if (k + 1 < line.romajiWords.size() && line.romajiWords.get(k + 1).startSec > w.startSec) {
                        w.endSec = line.romajiWords.get(k + 1).startSec;
                    } else {
                        w.endSec = Math.max(w.startSec + 0.25, line.endSec);
                    }
                }
            }
        }
    }
}
