package com.monoflac.mc.audio;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Base64;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Pure-Java 21 standalone test suite for {@code com.monoflac.mc.audio}.
 * Runnable directly via {@code java com.monoflac.mc.audio.AudioCoreTest} or
 * callable via {@link #runAll()} from a JUnit 5 wrapper.
 */
public final class AudioCoreTest {

    private static int passed = 0;

    public static void main(String[] args) throws Exception {
        runAll();
        System.out.println("ALL " + passed + " TESTS PASSED!");
    }

    public static void runAll() throws Exception {
        passed = 0;
        run("TrackInfo formatting & defaults", AudioCoreTest::testTrackInfo);
        run("VolumeCurve perceptual cubic taper", AudioCoreTest::testVolumeCurve);
        run("EqualizerDsp bypass, presets & frequency response", AudioCoreTest::testEqualizerResponseAndBypass);
        run("EqualizerDsp mono/stereo s16le & soft limiter", AudioCoreTest::testEqualizerMonoStereoAndLimiter);
        run("EqualizerDsp zero-band state clear & crossfade to Flat", AudioCoreTest::testEqualizerCrossfadeAndZeroClear);
        run("EqualizerDsp thread safety", AudioCoreTest::testEqualizerThreadSafety);
        run("ImaAdpcmCodec encode/decode SNR & packet loss resilience", AudioCoreTest::testImaAdpcmCodec);
        run("ImaAdpcmCodec resample & stereo-to-mono downmix", AudioCoreTest::testResampleAndDownmix);
        run("LrcParser BOM, timestamps, voices, ELRC syllables & word progress", AudioCoreTest::testLrcParserCore);
        run("LrcParser sidecars, Base64 JSON romaji-words & duet attachment", AudioCoreTest::testLrcParserSidecarsAndDuets);
        run("LrcParser loadLyricsForAudioFile precedence & unsynced fallback", AudioCoreTest::testLrcFileLoading);
        run("ShuffleQueue cycles, anti-repeat, history & exclusions", AudioCoreTest::testShuffleQueue);
        run("FfmpegBridge real probe, scan, cover art & PCM streaming", AudioCoreTest::testFfmpegBridgeIntegration);
    }

    @FunctionalInterface
    private interface TestCase {
        void execute() throws Exception;
    }

    private static void run(String name, TestCase tc) throws Exception {
        tc.execute();
        passed++;
        System.out.println("[PASS] " + name);
    }

    private static void assertTrue(boolean cond, String msg) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + msg);
        }
    }

    private static void assertEquals(Object expected, Object actual, String msg) {
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(msg + " — expected: <" + expected + "> but got: <" + actual + ">");
        }
    }

    private static void assertNear(double expected, double actual, double tol, String msg) {
        if (Double.isNaN(actual) || Math.abs(expected - actual) > tol) {
            throw new AssertionError(msg + " — expected: " + expected + " (±" + tol + ") but got: " + actual);
        }
    }

    private static void testTrackInfo() {
        TrackInfo hiRes = new TrackInfo(
                "/music/song.flac", "Song", "Artist", "Album", "2024", "FLAC",
                215.4, 96000, 24, 2, 2_854_000L, 45_000_000L, "");
        assertEquals("24-bit / 96.0 kHz \u2022 2854 kbps", hiRes.formatSpec(), "Hi-res formatSpec");

        TrackInfo rateOnly = new TrackInfo(
                "/music/song.opus", "Song", "Artist", "Album", "", "OPUS",
                120.0, 48000, 0, 2, 160_000L, 2_400_000L, "");
        assertEquals("48.0 kHz \u2022 160 kbps", rateOnly.formatSpec(), "Rate+bitrate formatSpec");

        TrackInfo emptySpec = new TrackInfo(
                "/music/unknown.wv", null, null, null, null, "", -5.0, -1, -1, 0, -10L, -1L, null);
        assertEquals("WV", emptySpec.formatSpec(), "Fallback extension spec");
        assertEquals("", emptySpec.title(), "Null title normalized");
        assertNear(0.0, emptySpec.duration(), 1e-9, "Negative duration clamped");

        TrackInfo noExt = new TrackInfo(
                "/music/noext", "", "", "", "", "", 0.0, 0, 0, 0, 0L, 0L, "");
        assertEquals("AUDIO", noExt.formatSpec(), "Default AUDIO spec");

        assertEquals("00:00", TrackInfo.formatSeconds(-1.0), "formatSeconds negative");
        assertEquals("00:00", TrackInfo.formatSeconds(Double.NaN), "formatSeconds NaN");
        assertEquals("00:59", TrackInfo.formatSeconds(59.4), "formatSeconds 59.4");
        assertEquals("01:00", TrackInfo.formatSeconds(59.6), "formatSeconds 59.6 rounding");
        assertEquals("02:05", TrackInfo.formatSeconds(125.0), "formatSeconds 125");

        assertEquals("\u2014", TrackInfo.formatFileSize(0L), "formatFileSize 0");
        assertEquals("512 B", TrackInfo.formatFileSize(512L), "formatFileSize B");
        assertEquals("1.5 KB", TrackInfo.formatFileSize(1536L), "formatFileSize KB");
        assertEquals("2.0 MB", TrackInfo.formatFileSize(2L * 1024L * 1024L), "formatFileSize MB");
        assertEquals("1.50 GB", TrackInfo.formatFileSize(1610612736L), "formatFileSize GB");

        assertEquals("\u2014", TrackInfo.formatChannelLayout(0), "ch 0");
        assertEquals("Mono", TrackInfo.formatChannelLayout(1), "ch 1");
        assertEquals("Stereo", TrackInfo.formatChannelLayout(2), "ch 2");
        assertEquals("5.1", TrackInfo.formatChannelLayout(6), "ch 6");
        assertEquals("7.1", TrackInfo.formatChannelLayout(8), "ch 8");
        assertEquals("4 ch", TrackInfo.formatChannelLayout(4), "ch 4");
    }

    private static void testVolumeCurve() {
        assertEquals(0.0f, VolumeCurve.toLinearGain(0.0), "vol 0");
        assertEquals(0.0f, VolumeCurve.toLinearGain(-0.25), "vol negative");
        assertEquals(0.0f, VolumeCurve.toLinearGain(Double.NaN), "vol NaN");
        assertEquals(0.0f, VolumeCurve.toLinearGain(Double.NEGATIVE_INFINITY), "vol -Inf");
        assertEquals(1.0f, VolumeCurve.toLinearGain(0.9999), "vol unity threshold");
        assertEquals(1.0f, VolumeCurve.toLinearGain(1.0), "vol 1.0");
        assertEquals(1.0f, VolumeCurve.toLinearGain(1.5), "vol >1.0");
        assertEquals(1.0f, VolumeCurve.toLinearGain(Double.POSITIVE_INFINITY), "vol +Inf");
        assertNear(0.125, VolumeCurve.toLinearGain(0.5), 1e-6, "vol 0.5 cubic");
        assertNear(0.512, VolumeCurve.toLinearGain(0.8), 1e-6, "vol 0.8 cubic");
        assertTrue(VolumeCurve.toLinearGain(0.3) < VolumeCurve.toLinearGain(0.6), "monotonic");
    }

    private static void testEqualizerResponseAndBypass() {
        assertEquals(9, EqualizerDsp.getPresets().size(), "9 presets");
        for (String name : List.of("Flat", "Clarity", "Bass Boost", "Vocal", "Rock",
                "Jazz", "Classical", "Acoustic", "Electronic")) {
            assertTrue(EqualizerDsp.findPreset(name).isPresent(), "Preset exists: " + name);
        }

        EqualizerDsp eq = new EqualizerDsp();
        assertTrue(eq.isBypass(), "Disabled EQ is bypass");

        short[] original = generateSineS16(1000.0, 48000, 4800, 1, 10000.0);
        short[] copy = Arrays.copyOf(original, original.length);
        eq.setBandGain(5, 12.0); // 1000 Hz +12 dB, still disabled
        eq.processS16Pcm(copy, 48000, 1);
        assertTrue(Arrays.equals(original, copy), "Disabled EQ bit-perfect bypass");

        // Flat enabled is also bit-perfect bypass
        eq.reset();
        eq.setEnabled(true);
        assertTrue(eq.isBypass(), "Enabled Flat is bypass");
        eq.processS16Pcm(copy, 48000, 1);
        assertTrue(Arrays.equals(original, copy), "Enabled Flat bit-perfect bypass");

        // Boost 1000 Hz (+12 dB) should raise 1 kHz RMS significantly (~+12 dB => ~4x)
        eq.setBandGain(5, 12.0);
        double inRms = computeRms(original, 1000, original.length);
        short[] boosted = Arrays.copyOf(original, original.length);
        eq.processS16Pcm(boosted, 48000, 1);
        double boostRms = computeRms(boosted, 1000, boosted.length);
        double boostDb = 20.0 * Math.log10(boostRms / inRms);
        assertTrue(boostDb > 8.0 && boostDb < 13.0, "1 kHz +12 dB boost measured: " + boostDb + " dB");

        // Cut 1000 Hz (-12 dB) should attenuate 1 kHz RMS (~-12 dB)
        eq.resetFilterState();
        eq.setBandGain(5, -12.0);
        short[] cut = Arrays.copyOf(original, original.length);
        eq.processS16Pcm(cut, 48000, 1);
        double cutRms = computeRms(cut, 1000, cut.length);
        double cutDb = 20.0 * Math.log10(cutRms / inRms);
        assertTrue(cutDb < -9.0 && cutDb > -13.5, "1 kHz -12 dB cut measured: " + cutDb + " dB");
    }

    private static void testEqualizerMonoStereoAndLimiter() {
        assertNear(0.5, EqualizerDsp.softLimit(0.5), 1e-12, "softLimit below knee");
        assertNear(0.95, EqualizerDsp.softLimit(0.95), 1e-12, "softLimit at knee");
        double posKnee = EqualizerDsp.softLimit(1.05);
        assertTrue(posKnee > 0.95 && posKnee < 1.0, "softLimit smooth knee above 0.95: " + posKnee);
        double negKnee = EqualizerDsp.softLimit(-1.05);
        assertTrue(negKnee < -0.95 && negKnee > -1.0, "softLimit smooth knee below -0.95: " + negKnee);
        double posLim = EqualizerDsp.softLimit(5.0);
        assertTrue(posLim > 0.99 && posLim <= 1.0, "softLimit positive saturation: " + posLim);
        double negLim = EqualizerDsp.softLimit(-5.0);
        assertTrue(negLim < -0.99 && negLim >= -1.0, "softLimit negative saturation: " + negLim);

        // Compare short[] vs byte[] s16le processing for stereo (2ch)
        short[] stereoShort = generateSineS16(1000.0, 48000, 2048, 2, 16000.0);
        byte[] stereoBytes = ImaAdpcmCodec.shortsToS16LeBytes(stereoShort);

        EqualizerDsp eq1 = new EqualizerDsp();
        EqualizerDsp eq2 = new EqualizerDsp();
        eq1.setEnabled(true);
        eq2.setEnabled(true);
        eq1.applyPreset("Rock");
        eq2.applyPreset("Rock");
        eq1.setPreamp(6.0);
        eq2.setPreamp(6.0);

        eq1.processS16Pcm(stereoShort, 48000, 2);
        eq2.processS16LeBytes(stereoBytes, 48000, 2);

        for (int i = 0; i < stereoShort.length; i++) {
            short fromBytes = (short) ((stereoBytes[i * 2] & 0xFF) | (stereoBytes[i * 2 + 1] << 8));
            assertEquals(stereoShort[i], fromBytes, "short[] vs s16le byte[] parity at sample " + i);
        }

        // Verify extreme boost (+12 dB preamp + +12 dB band = +24 dB) soft-clips cleanly without s16 wraparound
        EqualizerDsp hotEq = new EqualizerDsp();
        hotEq.setEnabled(true);
        hotEq.setPreamp(12.0);
        hotEq.setBandGain(5, 12.0);
        short[] hotOrig = generateSineS16(1000.0, 48000, 4800, 1, 30000.0);
        short[] hotSine = Arrays.copyOf(hotOrig, hotOrig.length);
        hotEq.processS16Pcm(hotSine, 48000, 1);
        int posPeaksChecked = 0;
        int negPeaksChecked = 0;
        for (int i = 500; i < hotSine.length; i++) {
            // Peaking EQ has 0-degree phase shift at its center frequency (1 kHz)
            if (hotOrig[i] > 28000) {
                assertTrue(hotSine[i] > 30000, "Positive peak soft-clipped cleanly without wraparound at " + i);
                posPeaksChecked++;
            } else if (hotOrig[i] < -28000) {
                assertTrue(hotSine[i] < -30000, "Negative peak soft-clipped cleanly without wraparound at " + i);
                negPeaksChecked++;
            }
        }
        assertTrue(posPeaksChecked > 50 && negPeaksChecked > 50, "Checked both positive and negative peaks");
    }

    private static void testEqualizerCrossfadeAndZeroClear() {
        EqualizerDsp eq = new EqualizerDsp();
        eq.setEnabled(true);
        eq.applyPreset("Bass Boost");

        int rate = 48000;
        int frames = 4800; // 100 ms
        // Continuous 64 Hz sine wave split into two chunks so we switch Preset -> Flat mid-stream
        short[] full = generateSineS16(64.0, rate, frames * 2, 1, 14000.0);
        short[] chunk1 = Arrays.copyOfRange(full, 0, frames);
        short[] chunk2 = Arrays.copyOfRange(full, frames, frames * 2);
        short[] chunk2Orig = Arrays.copyOf(chunk2, chunk2.length);

        eq.processS16Pcm(chunk1, rate, 1);

        // Transition active preset -> Flat (must crossfade ~10 ms = 480 frames, then bit-perfect bypass!)
        assertTrue(eq.applyPreset("Flat"), "Apply Flat preset");
        assertTrue(!eq.isBypass(), "isBypass() must be false while Preset->Flat crossfade is pending");
        eq.processS16Pcm(chunk2, rate, 1);
        assertTrue(eq.isBypass(), "isBypass() returns true once Preset->Flat crossfade finishes");

        // Boundary step from chunk1 end to chunk2 start should be smooth (no sudden hard jump)
        int boundaryStep = Math.abs(chunk2[0] - chunk1[frames - 1]);
        assertTrue(boundaryStep < 2000, "Smooth crossfade boundary step=" + boundaryStep);

        // First few samples of chunk2 were crossfaded (modified relative to raw Flat input)
        boolean anyCrossfaded = false;
        for (int i = 0; i < 480; i++) {
            if (chunk2[i] != chunk2Orig[i]) {
                anyCrossfaded = true;
                break;
            }
        }
        assertTrue(anyCrossfaded, "Preset -> Flat performs smooth crossfade during first ~10 ms");

        // After 10 ms (480 samples), remainder of chunk2 must be bit-perfect untouched bypass!
        for (int i = 480; i < frames; i++) {
            assertEquals(chunk2Orig[i], chunk2[i], "Post-crossfade Flat bypass at sample " + i);
        }

        // Test setBands() clears zero-band filter states cleanly
        eq.setBandGain(0, 12.0);
        short[] pulse = new short[256];
        pulse[0] = 20000;
        eq.processS16Pcm(pulse, rate, 1);
        eq.setBands(new double[]{0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0});
        // After crossfade completes, processing silence should output exact zeros
        short[] silence = new short[1024];
        eq.processS16Pcm(silence, rate, 1);
        for (int i = 500; i < silence.length; i++) {
            assertEquals((short) 0, silence[i], "Zero-band state cleared at " + i);
        }
    }

    private static void testEqualizerThreadSafety() throws Exception {
        EqualizerDsp eq = new EqualizerDsp();
        eq.setEnabled(true);
        AtomicReference<Throwable> error = new AtomicReference<>();

        Thread audioThread = new Thread(() -> {
            try {
                byte[] buf = ImaAdpcmCodec.shortsToS16LeBytes(generateSineS16(440.0, 48000, 480, 2, 12000.0));
                for (int i = 0; i < 400; i++) {
                    eq.processS16LeBytes(buf, 48000, 2);
                }
            } catch (Throwable t) {
                error.set(t);
            }
        });

        Thread uiThread = new Thread(() -> {
            try {
                List<EqualizerDsp.Preset> presets = EqualizerDsp.getPresets();
                for (int i = 0; i < 400; i++) {
                    eq.applyPreset(presets.get(i % presets.size()).name());
                    eq.setPreamp((i % 7) - 3.0);
                }
            } catch (Throwable t) {
                error.set(t);
            }
        });

        audioThread.start();
        uiThread.start();
        audioThread.join(5000);
        uiThread.join(5000);
        assertTrue(error.get() == null, "No concurrent exception: " + error.get());
    }

    private static void testImaAdpcmCodec() {
        // 20 ms at 32 kHz mono = 640 samples -> 4 + 320 = 324 bytes (~16.2 KB/s)
        assertEquals(324, ImaAdpcmCodec.encodedByteLength(640), "640-sample ADPCM packet size");

        short[] sine = generateSineS16(440.0, 32000, 640, 1, 22000.0);
        byte[] packet = ImaAdpcmCodec.encodeFrame(sine);
        assertEquals(324, packet.length, "Encoded packet length");

        short[] decoded = ImaAdpcmCodec.decodeFrame(packet, 640);
        assertEquals(640, decoded.length, "Decoded sample count");
        assertEquals(sine[0], decoded[0], "Initial predictor exact match");

        double snrDb = computeSnrDb(sine, decoded);
        assertTrue(snrDb > 28.0, "ADPCM 440 Hz SNR should exceed 28 dB, got " + snrDb + " dB");

        // Packet-loss resilience: 5 independent packets; drop #2; #3 and #4 must be unaffected!
        short[] stream = generateSineS16(880.0, 32000, 640 * 5, 1, 20000.0);
        byte[][] packets = new byte[5][];
        for (int p = 0; p < 5; p++) {
            packets[p] = ImaAdpcmCodec.encodeFrame(stream, p * 640, 640);
        }
        // Decode packets 0, 1, (skip 2), 3, 4
        for (int p : new int[]{0, 1, 3, 4}) {
            short[] dec = ImaAdpcmCodec.decodeFrame(packets[p], 640);
            short[] origSlice = Arrays.copyOfRange(stream, p * 640, (p + 1) * 640);
            double sliceSnr = computeSnrDb(origSlice, dec);
            assertTrue(sliceSnr > 24.0, "Packet " + p + " independent SNR=" + sliceSnr + " dB");
        }

        // Edge cases: empty, single sample, odd length, truncated packet
        assertEquals(0, ImaAdpcmCodec.encodeFrame(new short[0]).length, "Empty encode");
        byte[] onePkt = ImaAdpcmCodec.encodeFrame(new short[]{12345});
        assertEquals(4, onePkt.length, "1-sample packet size");
        short[] oneDec = ImaAdpcmCodec.decodeFrame(onePkt, 1);
        assertEquals(1, oneDec.length, "1-sample decoded length");
        assertEquals((short) 12345, oneDec[0], "1-sample exact value");

        short[] odd = generateSineS16(500.0, 32000, 639, 1, 15000.0);
        byte[] oddPkt = ImaAdpcmCodec.encodeFrame(odd);
        short[] oddDec = ImaAdpcmCodec.decodeFrame(oddPkt, 639);
        assertEquals(639, oddDec.length, "Odd sample count decoded");
        assertTrue(computeSnrDb(odd, oddDec) > 25.0, "Odd frame SNR");

        assertEquals(0, ImaAdpcmCodec.decodeFrame(new byte[]{1, 2}, 10).length, "Truncated header safe");
    }

    private static void testResampleAndDownmix() {
        // 48 kHz Stereo (960 frames = 20 ms) -> 32 kHz Mono (640 samples)
        int inFrames = 960;
        byte[] s16leStereo = new byte[inFrames * 4];
        for (int i = 0; i < inFrames; i++) {
            short l = (short) Math.round(20000.0 * Math.sin(2.0 * Math.PI * 440.0 * i / 48000.0));
            short r = (short) Math.round(10000.0 * Math.sin(2.0 * Math.PI * 440.0 * i / 48000.0));
            s16leStereo[i * 4] = (byte) (l & 0xFF);
            s16leStereo[i * 4 + 1] = (byte) ((l >>> 8) & 0xFF);
            s16leStereo[i * 4 + 2] = (byte) (r & 0xFF);
            s16leStereo[i * 4 + 3] = (byte) ((r >>> 8) & 0xFF);
        }
        short[] mono32k = ImaAdpcmCodec.resampleAndDownmixToMono(s16leStereo, 48000, 2, 32000);
        assertEquals(640, mono32k.length, "48k->32k frame count");

        // Expected signal is 15000 * sin(2*pi*440*i/32000)
        short[] expected = generateSineS16(440.0, 32000, 640, 1, 15000.0);
        double snr = computeSnrDb(expected, mono32k);
        assertTrue(snr > 35.0, "48k stereo -> 32k mono resample accuracy SNR=" + snr + " dB");

        // Out-of-phase stereo downmix cancels to ~0
        short[] cancelStereo = new short[]{20000, -20000, -15000, 15000};
        short[] cancelled = ImaAdpcmCodec.resampleAndDownmixToMono(
                ImaAdpcmCodec.shortsToS16LeBytes(cancelStereo), 32000, 2, 32000);
        assertEquals(2, cancelled.length, "Same-rate downmix length");
        assertEquals((short) 0, cancelled[0], "Cancel frame 0");
        assertEquals((short) 0, cancelled[1], "Cancel frame 1");
    }

    private static void testLrcParserCore() {
        String lrc = "\uFEFF"
                + "[ar:Test Artist]\n"
                + "[00:01.500]v1:<00:01.500>Hello <00:02.000><00:02.100>World<00:02.800>\r\n"
                + "[00:04.00]v2:<00:04.00>Classic <00:04.50>style <00:05.00>words\n"
                + "[00:08.00][00:20.00]M: Chorus line\n"
                + "   [00:12:50]F: Alt colon frac\n";

        List<LrcParser.LyricLine> lines = LrcParser.parseLrcContent(lrc);
        assertEquals(5, lines.size(), "Parsed line count");
        assertTrue(LrcParser.hasWordTiming(lines), "Has word timing");

        // Line 0: paired Mornye/Apple words + v1 voice
        LrcParser.LyricLine l0 = lines.get(0);
        assertNear(1.5, l0.timeSec(), 1e-6, "l0 timeSec");
        assertEquals("v1", l0.voice(), "l0 voice");
        assertEquals("Hello World", l0.text(), "l0 text");
        assertEquals(2, l0.words().size(), "l0 word count");
        assertEquals("Hello ", l0.words().get(0).text(), "l0 word 0 preserves internal space");
        assertNear(1.5, l0.words().get(0).startSec(), 1e-6, "l0 w0 start");
        assertNear(2.0, l0.words().get(0).endSec(), 1e-6, "l0 w0 end");
        assertEquals("World", l0.words().get(1).text(), "l0 word 1");
        assertNear(2.1, l0.words().get(1).startSec(), 1e-6, "l0 w1 start");
        assertNear(2.8, l0.words().get(1).endSec(), 1e-6, "l0 w1 end");

        // Word progress helper
        assertNear(0.0, LrcParser.computeWordProgress(l0.words().get(0), 1.0), 1e-6, "progress before");
        assertNear(0.5, LrcParser.computeWordProgress(l0.words().get(0), 1.75), 1e-6, "progress mid");
        assertNear(1.0, LrcParser.computeWordProgress(l0.words().get(0), 2.5), 1e-6, "progress after");

        // Line 1: classic ELRC words + v2 voice
        LrcParser.LyricLine l1 = lines.get(1);
        assertEquals("v2", l1.voice(), "l1 voice");
        assertEquals("Classic style words", l1.text(), "l1 text");
        assertEquals(3, l1.words().size(), "l1 word count");
        assertNear(4.5, l1.words().get(0).endSec(), 1e-6, "l1 w0 end");

        // Multi-timestamp + M:/F: voice tags sorted properly
        assertEquals("m", lines.get(2).voice(), "Chorus 1 voice");
        assertNear(8.0, lines.get(2).timeSec(), 1e-6, "Chorus 1 time");
        assertEquals("Chorus line", lines.get(2).text(), "Chorus 1 text");
        assertEquals("f", lines.get(3).voice(), "Alt colon voice");
        assertNear(12.5, lines.get(3).timeSec(), 1e-6, "Alt colon time");
        assertNear(20.0, lines.get(4).timeSec(), 1e-6, "Chorus 2 time");

        // Active line index with +50 ms visual lead
        assertEquals(-1, LrcParser.findActiveLineIndex(lines, 1.0), "Before first line");
        assertEquals(0, LrcParser.findActiveLineIndex(lines, 1.46), "Within 50ms lead of line 0");
        assertEquals(1, LrcParser.findActiveLineIndex(lines, 5.0), "During line 1");
        assertEquals(4, LrcParser.findActiveLineIndex(lines, 99.0), "Past last line");
    }

    private static void testLrcParserSidecarsAndDuets() {
        String b64Romaji = Base64.getEncoder().encodeToString("Yoru ni kakeru".getBytes(StandardCharsets.UTF_8));
        String b64Th = Base64.getEncoder().encodeToString("วิ่งสู่ยามค่ำคืน".getBytes(StandardCharsets.UTF_8));
        String b64En = Base64.getEncoder().encodeToString("Racing into the night".getBytes(StandardCharsets.UTF_8));
        String romajiWordsJson = "[{\"text\":\"Yo\",\"startTimeMs\":10000,\"endTimeMs\":10400},"
                + "{\"text\":\"ru\",\"startTimeMs\":10400,\"endTimeMs\":10900}]";
        String b64RomajiWords = Base64.getEncoder().encodeToString(romajiWordsJson.getBytes(StandardCharsets.UTF_8));

        String lrc = ""
                + "[00:05.000]v1:第一行\n"
                + "[00:05.000]v2:第二行\n"
                + "[00:10.000]夜に駆ける\n"
                + "[00:15.000]夜\n"
                // Two distinct translations at 5000 ms -> paired in order to line 0 and line 1
                + "[x-translated:5010:First duet line]\n"
                + "[x-translated:5010:Second duet line]\n"
                // Single shared romanization at 5000 ms -> attaches to BOTH tied lines!
                + "[x-romanized:5000:Shared duet reading]\n"
                // Base64 sidecars + romaji-words JSON at 10020 ms (within +-50 ms of 10000 ms)
                + "[x-romaji:10020:" + b64Romaji + "]\n"
                + "[x-translation-th:10020:" + b64Th + "]\n"
                + "[x-translation:10020:" + b64En + "]\n"
                + "[x-romaji-words:10020:" + b64RomajiWords + "]\n"
                // Auto-join romaji from romaji-words when no explicit x-romaji is provided
                + "[x-romaji-words:15000:" + b64RomajiWords + "]\n";

        List<LrcParser.LyricLine> lines = LrcParser.parseLrcContent(lrc);
        assertEquals(4, lines.size(), "4 lines parsed");

        assertEquals("First duet line", lines.get(0).translationEn(), "Duet line 0 paired EN");
        assertEquals("Second duet line", lines.get(1).translationEn(), "Duet line 1 paired EN");
        assertEquals("Shared duet reading", lines.get(0).romaji(), "Duet line 0 shared romaji");
        assertEquals("Shared duet reading", lines.get(1).romaji(), "Duet line 1 shared romaji");

        LrcParser.LyricLine jp = lines.get(2);
        assertEquals("Yoru ni kakeru", jp.romaji(), "Base64 romaji");
        assertEquals("วิ่งสู่ยามค่ำคืน", jp.translationTh(), "Base64 Thai translation");
        assertEquals("Racing into the night", jp.translationEn(), "Base64 English translation");
        assertEquals(2, jp.romajiWords().size(), "romaji-words count");
        assertEquals("Yo", jp.romajiWords().get(0).text(), "romaji word 0");
        assertNear(10.4, jp.romajiWords().get(0).endSec(), 1e-6, "romaji word 0 end");

        LrcParser.LyricLine autoRomaji = lines.get(3);
        assertEquals("Yoru", autoRomaji.romaji(), "Auto-joined romaji from romaji-words");
    }

    private static void testLrcFileLoading() throws IOException {
        Path tmpDir = Files.createTempDirectory("monoflac-lrc-test-");
        try {
            Path audio = tmpDir.resolve("track.flac");
            Path lrc = tmpDir.resolve("track.lrc");
            Files.writeString(audio, "dummy");
            Files.writeString(lrc, "[00:02.00]From sibling LRC\n", StandardCharsets.UTF_8);

            // Sibling LRC wins over embedded
            List<LrcParser.LyricLine> fromSibling = LrcParser.loadLyricsForAudioFile(audio, "[00:01.00]Embedded");
            assertEquals(1, fromSibling.size(), "Sibling LRC count");
            assertEquals("From sibling LRC", fromSibling.get(0).text(), "Sibling LRC precedence");

            // Embedded unsynced fallback with UTF-8 BOM
            Files.delete(lrc);
            List<LrcParser.LyricLine> unsynced = LrcParser.loadLyricsForAudioFile(
                    audio, "\uFEFFLine one\nLine two");
            assertEquals(2, unsynced.size(), "Unsynced line count");
            assertEquals("Line one", unsynced.get(0).text(), "BOM stripped on unsynced line 0");
            assertTrue(unsynced.get(0).timeSec() < 0.0, "Unsynced negative timestamp");
            assertEquals(-1, LrcParser.findActiveLineIndex(unsynced, 5.0), "Unsynced returns -1");
        } finally {
            deleteRecursively(tmpDir);
        }
    }

    private static void testShuffleQueue() {
        ShuffleQueue q1 = new ShuffleQueue();
        ShuffleQueue q2 = new ShuffleQueue();
        q1.setSeed(42L);
        q2.setSeed(42L);
        q1.reset(10);
        q2.reset(10);

        Set<Integer> seen = new HashSet<>();
        List<Integer> seq1 = new ArrayList<>();
        for (int i = 0; i < 10; i++) {
            int a = q1.next(10);
            int b = q2.next(10);
            assertEquals(a, b, "Deterministic seeded shuffle at step " + i);
            assertTrue(seen.add(a), "Every track visited once per cycle (dup " + a + ")");
            seq1.add(a);
        }
        assertEquals(10, seen.size(), "Full cycle visited all 10 tracks");

        // History navigation: previous() then next() replays forward history
        int prev1 = q1.previous();
        assertEquals(seq1.get(8), prev1, "previous() steps back to index 8");
        int prev2 = q1.previous();
        assertEquals(seq1.get(7), prev2, "previous() steps back to index 7");
        assertEquals(seq1.get(8), q1.next(10), "next() replays forward history");
        assertEquals(seq1.get(9), q1.next(10), "next() replays to end of history");

        // Anti-repeat across cycle boundaries
        ShuffleQueue q3 = new ShuffleQueue(12345L);
        q3.reset(5);
        int last = -1;
        for (int i = 0; i < 200; i++) {
            int cur = q3.next(5);
            assertTrue(cur >= 0 && cur < 5, "Valid index");
            if (last >= 0) {
                assertTrue(cur != last, "No immediate repeat at step " + i + " (val=" + cur + ")");
            }
            last = cur;
        }

        // Exclusions
        ShuffleQueue q4 = new ShuffleQueue(99L);
        q4.reset(4);
        List<Integer> excluded = List.of(0, 2);
        for (int i = 0; i < 20; i++) {
            int picked = q4.next(4, excluded);
            assertTrue(picked == 1 || picked == 3, "Exclusion respected, got " + picked);
        }
        assertEquals(-1, q4.next(4, List.of(0, 1, 2, 3)), "All excluded returns -1");

        q4.invalidate();
        assertEquals(-1, q4.currentIndex(), "Invalidated currentIndex is -1");

        // Concurrent ShuffleQueue thread safety check
        ShuffleQueue qConcurrent = new ShuffleQueue(777L);
        qConcurrent.reset(20);
        AtomicReference<Throwable> err = new AtomicReference<>();
        Thread t1 = new Thread(() -> {
            try {
                for (int i = 0; i < 500; i++) {
                    int idx = qConcurrent.next(20);
                    if (idx < 0 || idx >= 20) {
                        throw new AssertionError("Out of bounds: " + idx);
                    }
                }
            } catch (Throwable t) {
                err.set(t);
            }
        });
        Thread t2 = new Thread(() -> {
            try {
                for (int i = 0; i < 500; i++) {
                    qConcurrent.previous();
                    qConcurrent.setCurrent(i % 20, 20);
                }
            } catch (Throwable t) {
                err.set(t);
            }
        });
        t1.start();
        t2.start();
        try {
            t1.join(5000);
            t2.join(5000);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw new AssertionError("Interrupted", e);
        }
        assertTrue(err.get() == null, "ShuffleQueue concurrent safety: " + err.get());
    }

    private static void testFfmpegBridgeIntegration() throws Exception {
        // Verify quoted and invalid paths never throw InvalidPathException
        Path quoted = FfmpegBridge.parsePathSafe("  \"/usr/bin\"  ");
        assertEquals(Path.of("/usr/bin"), quoted, "Quoted path stripped cleanly");
        assertEquals(null, FfmpegBridge.parsePathSafe("in\0valid"), "Embedded NUL invalid path returns null");
        assertEquals(null, FfmpegBridge.parsePathSafe("\0invalid"), "Leading NUL invalid path returns null");
        FfmpegBridge quotedBridge = new FfmpegBridge(null, "\"/usr/bin/ffmpeg\"", "\"in\0valid\"");
        assertTrue(quotedBridge.getFfmpegPath().isPresent(), "Quoted explicit ffmpeg path discovered");

        FfmpegBridge bridge = new FfmpegBridge();
        FfmpegBridge.AvailabilityStatus status = bridge.checkAvailability();
        assertTrue(status.available(), "FFmpeg/FFprobe must be available: " + status.message());
        assertTrue(bridge.isAvailable(), "isAvailable() true");

        Path tmpDir = Files.createTempDirectory("monoflac-ffmpeg-test-");
        try {
            Path subDir = Files.createDirectory(tmpDir.resolve("album"));
            Path wavFile = tmpDir.resolve("tone.wav");
            Path coverPng = subDir.resolve("cover.png");
            Path flacFile = subDir.resolve("tagged_track.flac");
            Path siblingWav = subDir.resolve("sibling_art.wav");
            Files.writeString(tmpDir.resolve("readme.txt"), "not audio");

            String ffmpeg = bridge.getFfmpegPath().orElseThrow().toString();

            // 1. Generate a real 1.0s 48 kHz stereo 440 Hz WAV file
            runCommandChecked(List.of(
                    ffmpeg, "-y", "-v", "error",
                    "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000:duration=1",
                    "-ac", "2", "-c:a", "pcm_s16le", wavFile.toString()
            ));

            // 2. Generate a real 320x320 PNG cover image
            runCommandChecked(List.of(
                    ffmpeg, "-y", "-v", "error",
                    "-f", "lavfi", "-i", "color=c=0x1e88e5:s=320x320:d=1",
                    "-vframes", "1", coverPng.toString()
            ));

            // 3. Create a real FLAC with metadata tags, embedded lyrics, and embedded cover art!
            runCommandChecked(List.of(
                    ffmpeg, "-y", "-v", "error",
                    "-i", wavFile.toString(),
                    "-i", coverPng.toString(),
                    "-map", "0:a:0", "-map", "1:v:0",
                    "-c:a", "flac", "-c:v", "png",
                    "-disposition:v:0", "attached_pic",
                    "-metadata", "title=Midnight Waveform",
                    "-metadata", "artist=MonoFLAC Test Band",
                    "-metadata", "album=Studio Sessions",
                    "-metadata", "date=2025-07-15",
                    "-metadata", "lyrics=[00:00.10]Hello Minecraft",
                    flacFile.toString()
            ));

            // 4. Copy WAV into subDir (no embedded art, but sibling cover.png exists)
            Files.copy(wavFile, siblingWav);

            // Verify recursive audio scan
            List<Path> scanned = FfmpegBridge.scanAudioFiles(tmpDir);
            assertEquals(3, scanned.size(), "scanAudioFiles finds 3 audio files");
            assertTrue(scanned.contains(wavFile.toAbsolutePath().normalize()), "Contains tone.wav");
            assertTrue(scanned.contains(flacFile.toAbsolutePath().normalize()), "Contains tagged_track.flac");
            assertTrue(scanned.contains(siblingWav.toAbsolutePath().normalize()), "Contains sibling_art.wav");

            // Verify ffprobe metadata parsing on FLAC
            TrackInfo flacInfo = bridge.probeTrack(flacFile);
            assertEquals("Midnight Waveform", flacInfo.title(), "Probed title");
            assertEquals("MonoFLAC Test Band", flacInfo.artist(), "Probed artist");
            assertEquals("Studio Sessions", flacInfo.album(), "Probed album");
            assertEquals("2025", flacInfo.year(), "Probed year");
            assertEquals("FLAC", flacInfo.codec(), "Probed codec");
            assertEquals(48000, flacInfo.sampleRate(), "Probed sampleRate");
            assertEquals(2, flacInfo.channels(), "Probed channels");
            assertEquals(16, flacInfo.bitDepth(), "Probed bitDepth");
            assertNear(1.0, flacInfo.duration(), 0.05, "Probed duration");
            assertTrue(flacInfo.fileSize() > 0L, "Probed fileSize");
            assertTrue(flacInfo.bitrate() > 0L, "Probed bitrate");
            assertEquals("[00:00.10]Hello Minecraft", flacInfo.embeddedLyrics(), "Probed embedded lyrics");

            // Verify graceful fallback on non-existent file
            TrackInfo missing = bridge.probeTrack(tmpDir.resolve("does_not_exist.mp3"));
            assertEquals("does_not_exist", missing.title(), "Fallback title");
            assertEquals("Unknown Artist", missing.artist(), "Fallback artist");

            // Verify embedded cover art extraction -> valid PNG
            byte[] embeddedPng = bridge.extractCoverArtPng(flacFile, 128);
            assertTrue(embeddedPng.length > 64, "Embedded cover PNG extracted");
            assertEquals((byte) 0x89, embeddedPng[0], "PNG magic byte 0");
            assertEquals((byte) 0x50, embeddedPng[1], "PNG magic byte 1");

            // Verify sibling cover art fallback -> valid PNG
            byte[] siblingPng = bridge.extractCoverArtPng(siblingWav, 128);
            assertTrue(siblingPng.length > 64, "Sibling cover PNG extracted");
            assertEquals((byte) 0x89, siblingPng[0], "Sibling PNG magic byte 0");

            // Verify live PCM stream decoding (48 kHz stereo)
            int totalBytes = 0;
            byte[] allPcm;
            try (FfmpegBridge.PcmStream stream = bridge.openPcmStream(wavFile, 0.0, 48000, 2)) {
                assertEquals(48000, stream.getSampleRate(), "Stream sampleRate");
                assertEquals(2, stream.getChannels(), "Stream channels");
                java.io.ByteArrayOutputStream baos = new java.io.ByteArrayOutputStream();
                byte[] buf = new byte[4096];
                int n;
                while ((n = stream.read(buf)) >= 0) {
                    baos.write(buf, 0, n);
                }
                allPcm = baos.toByteArray();
                totalBytes = allPcm.length;
            }
            // 1.0s * 48000 * 2 ch * 2 bytes = 192000 bytes
            assertTrue(totalBytes >= 188000 && totalBytes <= 196000,
                    "Decoded 48kHz stereo byte count expected ~192000, got " + totalBytes);

            // End-to-end pipeline: seek to 0.5s, decode 48kHz stereo -> EQ -> resample 32kHz mono -> IMA-ADPCM
            FfmpegBridge.PcmStream closedRef;
            try (FfmpegBridge.PcmStream seekStream = bridge.openPcmStream(flacFile, 0.5, 48000, 2)) {
                closedRef = seekStream;
                byte[] chunk = new byte[960 * 4]; // 20 ms stereo
                int n = seekStream.readFully(chunk, 0, chunk.length);
                assertEquals(chunk.length, n, "readFully 20 ms stereo chunk after 0.5s seek");

                EqualizerDsp eq = new EqualizerDsp();
                eq.setEnabled(true);
                eq.applyPreset("Clarity");
                eq.processS16LeBytes(chunk, 48000, 2);

                short[] mono32k = ImaAdpcmCodec.resampleAndDownmixToMono(chunk, 48000, 2, 32000);
                assertEquals(640, mono32k.length, "End-to-end 32kHz mono frame");

                byte[] adpcm = ImaAdpcmCodec.encodeFrame(mono32k);
                assertEquals(324, adpcm.length, "End-to-end ADPCM packet");
                short[] decoded = ImaAdpcmCodec.decodeFrame(adpcm, 640);
                double snr = computeSnrDb(mono32k, decoded);
                assertTrue(snr > 24.0, "End-to-end pipeline SNR=" + snr + " dB");
            }
            assertTrue(!closedRef.isOpen(), "Stream reports closed after exiting try-with-resources");
        } finally {
            deleteRecursively(tmpDir);
        }
    }

    private static void runCommandChecked(List<String> cmd) throws Exception {
        ProcessBuilder pb = new ProcessBuilder(cmd);
        pb.redirectErrorStream(true);
        Process p = pb.start();
        byte[] out = p.getInputStream().readAllBytes();
        int code = p.waitFor();
        if (code != 0) {
            throw new IOException("Command failed (" + code + "): " + cmd + "\n"
                    + new String(out, StandardCharsets.UTF_8));
        }
    }

    private static short[] generateSineS16(double freqHz, int sampleRate, int frames, int channels, double amp) {
        short[] out = new short[frames * channels];
        for (int f = 0; f < frames; f++) {
            short s = (short) Math.round(amp * Math.sin(2.0 * Math.PI * freqHz * f / sampleRate));
            for (int ch = 0; ch < channels; ch++) {
                out[f * channels + ch] = s;
            }
        }
        return out;
    }

    private static double computeRms(short[] samples, int start, int end) {
        double sumSq = 0.0;
        int count = end - start;
        for (int i = start; i < end; i++) {
            double v = samples[i];
            sumSq += v * v;
        }
        return Math.sqrt(sumSq / count);
    }

    private static double computeSnrDb(short[] ref, short[] test) {
        double sig = 0.0;
        double err = 0.0;
        int n = Math.min(ref.length, test.length);
        for (int i = 0; i < n; i++) {
            double r = ref[i];
            double e = r - test[i];
            sig += r * r;
            err += e * e;
        }
        if (err <= 1e-12) {
            return 100.0;
        }
        return 10.0 * Math.log10(sig / err);
    }

    private static void deleteRecursively(Path root) throws IOException {
        if (!Files.exists(root)) {
            return;
        }
        try (var walk = Files.walk(root)) {
            List<Path> paths = walk.sorted((a, b) -> b.compareTo(a)).toList();
            for (Path p : paths) {
                Files.deleteIfExists(p);
            }
        }
    }
}
