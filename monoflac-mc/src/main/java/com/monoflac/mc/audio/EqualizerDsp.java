package com.monoflac.mc.audio;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Optional;

/**
 * Thread-safe 64-bit floating-point 10-band RBJ peaking biquad graphic equalizer
 * with bit-perfect bypass, smooth tanh soft limiter, zero-band state clearing,
 * and click-free ~10 ms raised-cosine parameter crossfading.
 */
public final class EqualizerDsp {

    public static final int BAND_COUNT = 10;
    public static final double MIN_DB = -12.0;
    public static final double MAX_DB = 12.0;
    public static final double DEFAULT_Q = 1.41;

    private static final double EPSILON_DB = 1e-4;
    private static final double CHANGE_EPSILON = 1e-6;
    private static final double LIMITER_KNEE = 0.95;

    public static final double[] BAND_FREQS = {
            32.0, 64.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0
    };

    public static final String[] BAND_LABELS = {
            "32", "64", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"
    };

    /**
     * Named 10-band EQ preset.
     */
    public static final class Preset {
        private final String name;
        private final double[] gains;

        private Preset(String name, double[] gains) {
            this.name = name;
            this.gains = Arrays.copyOf(gains, BAND_COUNT);
        }

        public String name() {
            return name;
        }

        public double[] gains() {
            return Arrays.copyOf(gains, BAND_COUNT);
        }

        public double gain(int band) {
            return gains[band];
        }
    }

    /**
     * Immutable snapshot of the current equalizer configuration.
     */
    public record State(boolean enabled, double preampDb, double[] bands) {
        public State {
            bands = bands == null ? new double[BAND_COUNT] : Arrays.copyOf(bands, BAND_COUNT);
        }

        @Override
        public double[] bands() {
            return Arrays.copyOf(bands, BAND_COUNT);
        }
    }

    private static final List<Preset> PRESETS = Collections.unmodifiableList(Arrays.asList(
            new Preset("Flat",       new double[]{ 0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0}),
            new Preset("Clarity",    new double[]{ 0.5,  0.0, -0.5, -0.5,  0.5,  1.0,  2.0,  2.5,  2.5,  2.0}),
            new Preset("Bass Boost", new double[]{ 5.5,  4.5,  3.5,  1.5,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0}),
            new Preset("Vocal",      new double[]{-2.0, -1.5, -1.0,  1.0,  3.0,  4.0,  3.0,  1.5,  0.0, -1.0}),
            new Preset("Rock",       new double[]{ 4.0,  3.0,  1.5,  0.0, -1.0,  0.0,  2.0,  3.5,  4.0,  3.0}),
            new Preset("Jazz",       new double[]{ 3.0,  2.0,  1.0,  1.5, -1.0, -1.0,  0.0,  1.5,  2.5,  3.0}),
            new Preset("Classical",  new double[]{ 3.0,  2.5,  1.5,  0.0,  0.0,  0.0, -1.0,  1.0,  2.5,  3.5}),
            new Preset("Acoustic",   new double[]{ 2.5,  2.0,  1.0,  0.5,  1.5,  1.5,  2.0,  2.5,  2.0,  1.0}),
            new Preset("Electronic", new double[]{ 5.0,  4.0,  1.5,  0.0, -1.5,  0.5,  1.5,  3.0,  4.0,  4.5})
    ));

    public static List<Preset> getPresets() {
        return PRESETS;
    }

    public static Optional<Preset> findPreset(String name) {
        if (name == null || name.isBlank()) {
            return Optional.empty();
        }
        String trimmed = name.trim();
        for (Preset preset : PRESETS) {
            if (preset.name().equalsIgnoreCase(trimmed)) {
                return Optional.of(preset);
            }
        }
        return Optional.empty();
    }

    private static final class BiquadCoeffs {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;

        void copyFrom(BiquadCoeffs other) {
            this.b0 = other.b0;
            this.b1 = other.b1;
            this.b2 = other.b2;
            this.a1 = other.a1;
            this.a2 = other.a2;
        }

        void setIdentity() {
            this.b0 = 1.0;
            this.b1 = 0.0;
            this.b2 = 0.0;
            this.a1 = 0.0;
            this.a2 = 0.0;
        }
    }

    private boolean enabled = false;
    private double preampDb = 0.0;
    private final double[] bands = new double[BAND_COUNT];

    private int sampleRate = 0;
    private int channels = 0;
    private boolean coeffsDirty = true;
    private boolean hasProcessed = false;
    private double activePreampLin = 1.0;
    private final double[] activeBands = new double[BAND_COUNT];
    private final BiquadCoeffs[] coeffs = new BiquadCoeffs[BAND_COUNT];
    private double[] z1 = new double[0];
    private double[] z2 = new double[0];

    // ~10 ms click-free raised-cosine crossfade state
    private boolean crossfadePending = false;
    private int crossfadePos = 0;
    private int crossfadeTotal = 0;
    private double prevPreampLin = 1.0;
    private final double[] prevBands = new double[BAND_COUNT];
    private final BiquadCoeffs[] prevCoeffs = new BiquadCoeffs[BAND_COUNT];
    private double[] prevZ1 = new double[0];
    private double[] prevZ2 = new double[0];

    public EqualizerDsp() {
        for (int i = 0; i < BAND_COUNT; i++) {
            coeffs[i] = new BiquadCoeffs();
            prevCoeffs[i] = new BiquadCoeffs();
        }
    }

    private static double clampDb(double db) {
        if (!Double.isFinite(db)) {
            return 0.0;
        }
        return Math.max(MIN_DB, Math.min(MAX_DB, db));
    }

    private static void computePeaking(
            BiquadCoeffs out, double freqHz, int sampleRate, double gainDb, double q) {
        if (sampleRate <= 0 || Math.abs(gainDb) < EPSILON_DB) {
            out.setIdentity();
            return;
        }
        double nyquist = sampleRate * 0.48;
        double fc = Math.min(freqHz, nyquist);
        if (fc <= 1.0) {
            out.setIdentity();
            return;
        }

        double a = Math.pow(10.0, gainDb / 40.0);
        double w0 = 2.0 * Math.PI * fc / sampleRate;
        double cosW0 = Math.cos(w0);
        double sinW0 = Math.sin(w0);
        double alpha = sinW0 / (2.0 * q);

        double b0 = 1.0 + alpha * a;
        double b1 = -2.0 * cosW0;
        double b2 = 1.0 - alpha * a;
        double a0 = 1.0 + alpha / a;
        double a1 = -2.0 * cosW0;
        double a2 = 1.0 - alpha / a;

        double invA0 = 1.0 / a0;
        out.b0 = b0 * invA0;
        out.b1 = b1 * invA0;
        out.b2 = b2 * invA0;
        out.a1 = a1 * invA0;
        out.a2 = a2 * invA0;
    }

    /**
     * Transparent unity gain inside {@code [-0.95, 0.95]}; smooth {@code tanh} knee beyond {@code 0.95}.
     */
    public static double softLimit(double x) {
        if (x > LIMITER_KNEE) {
            return LIMITER_KNEE + (1.0 - LIMITER_KNEE) * Math.tanh((x - LIMITER_KNEE) / (1.0 - LIMITER_KNEE));
        }
        if (x < -LIMITER_KNEE) {
            return -LIMITER_KNEE + (1.0 - LIMITER_KNEE) * Math.tanh((x + LIMITER_KNEE) / (1.0 - LIMITER_KNEE));
        }
        return x;
    }

    private void clearBandStateLocked(int index) {
        if (channels <= 0) {
            return;
        }
        for (int ch = 0; ch < channels; ch++) {
            int st = index * channels + ch;
            if (st < z1.length) {
                z1[st] = 0.0;
                z2[st] = 0.0;
            }
        }
    }

    private void snapshotForCrossfadeLocked() {
        if (!hasProcessed || sampleRate <= 0 || channels <= 0) {
            return;
        }
        if (!crossfadePending && (crossfadeTotal == 0 || crossfadePos * 2 >= crossfadeTotal)) {
            prevPreampLin = activePreampLin;
            System.arraycopy(activeBands, 0, prevBands, 0, BAND_COUNT);
            for (int b = 0; b < BAND_COUNT; b++) {
                prevCoeffs[b].copyFrom(coeffs[b]);
            }
            prevZ1 = Arrays.copyOf(z1, z1.length);
            prevZ2 = Arrays.copyOf(z2, z2.length);
            crossfadePending = true;
        }
    }

    public synchronized void setEnabled(boolean enabled) {
        this.enabled = enabled;
        if (!this.enabled) {
            Arrays.fill(z1, 0.0);
            Arrays.fill(z2, 0.0);
            prevZ1 = new double[0];
            prevZ2 = new double[0];
            hasProcessed = false;
            crossfadePending = false;
            crossfadePos = 0;
            crossfadeTotal = 0;
        }
    }

    public synchronized void setPreamp(double gainDb) {
        double clamped = clampDb(gainDb);
        if (Math.abs(clamped - preampDb) <= CHANGE_EPSILON) {
            return;
        }
        snapshotForCrossfadeLocked();
        preampDb = clamped;
    }

    public synchronized void setBandGain(int index, double gainDb) {
        if (index < 0 || index >= BAND_COUNT) {
            return;
        }
        double clamped = clampDb(gainDb);
        if (Math.abs(clamped - bands[index]) <= CHANGE_EPSILON) {
            if (Math.abs(bands[index]) <= EPSILON_DB) {
                clearBandStateLocked(index);
            }
            return;
        }
        snapshotForCrossfadeLocked();
        bands[index] = clamped;
        coeffsDirty = true;
        if (Math.abs(bands[index]) <= EPSILON_DB) {
            clearBandStateLocked(index);
        }
    }

    public synchronized void setBands(double[] gains) {
        if (gains == null || gains.length < BAND_COUNT) {
            throw new IllegalArgumentException("Expected at least " + BAND_COUNT + " band gains");
        }
        boolean changed = false;
        for (int i = 0; i < BAND_COUNT; i++) {
            if (Math.abs(clampDb(gains[i]) - bands[i]) > CHANGE_EPSILON) {
                changed = true;
                break;
            }
        }
        if (changed) {
            snapshotForCrossfadeLocked();
        }
        for (int i = 0; i < BAND_COUNT; i++) {
            bands[i] = clampDb(gains[i]);
            if (Math.abs(bands[i]) <= EPSILON_DB) {
                clearBandStateLocked(i);
            }
        }
        if (changed) {
            coeffsDirty = true;
        }
    }

    /**
     * Applies a named preset (case-insensitive). Returns {@code true} if found and applied.
     */
    public synchronized boolean applyPreset(String presetName) {
        Optional<Preset> preset = findPreset(presetName);
        if (preset.isEmpty()) {
            return false;
        }
        setBands(preset.get().gains);
        return true;
    }

    public synchronized void reset() {
        preampDb = 0.0;
        Arrays.fill(bands, 0.0);
        coeffsDirty = true;
        Arrays.fill(z1, 0.0);
        Arrays.fill(z2, 0.0);
        prevZ1 = new double[0];
        prevZ2 = new double[0];
        hasProcessed = false;
        crossfadePending = false;
        crossfadePos = 0;
        crossfadeTotal = 0;
    }

    public synchronized void resetFilterState() {
        Arrays.fill(z1, 0.0);
        Arrays.fill(z2, 0.0);
        prevZ1 = new double[0];
        prevZ2 = new double[0];
        hasProcessed = false;
        crossfadePending = false;
        crossfadePos = 0;
        crossfadeTotal = 0;
    }

    public synchronized boolean isBypass() {
        if (!enabled) {
            return true;
        }
        if (crossfadePending || crossfadePos < crossfadeTotal) {
            return false;
        }
        if (Math.abs(preampDb) > EPSILON_DB) {
            return false;
        }
        for (double g : bands) {
            if (Math.abs(g) > EPSILON_DB) {
                return false;
            }
        }
        return true;
    }

    public synchronized State getState() {
        return new State(enabled, preampDb, bands);
    }

    private boolean isFlatLocked() {
        if (Math.abs(preampDb) > EPSILON_DB) {
            return false;
        }
        for (double g : bands) {
            if (Math.abs(g) > EPSILON_DB) {
                return false;
            }
        }
        return true;
    }

    private void ensureFormatAndCoeffsLocked(int rate, int ch) {
        boolean formatChanged = (rate != sampleRate || ch != channels);
        if (formatChanged) {
            crossfadePending = false;
            crossfadePos = 0;
            crossfadeTotal = 0;
            prevZ1 = new double[0];
            prevZ2 = new double[0];
            hasProcessed = false;
        }
        if (rate != sampleRate || coeffsDirty) {
            sampleRate = rate;
            for (int b = 0; b < BAND_COUNT; b++) {
                computePeaking(coeffs[b], BAND_FREQS[b], rate, bands[b], DEFAULT_Q);
            }
            System.arraycopy(bands, 0, activeBands, 0, BAND_COUNT);
            coeffsDirty = false;
        }
        activePreampLin = Math.abs(preampDb) > EPSILON_DB ? Math.pow(10.0, preampDb / 20.0) : 1.0;
        if (ch != channels) {
            channels = ch;
            z1 = new double[BAND_COUNT * ch];
            z2 = new double[BAND_COUNT * ch];
        }
        if (crossfadePending) {
            crossfadePending = false;
            if (prevZ1.length == z1.length && prevZ2.length == z2.length) {
                crossfadePos = 0;
                crossfadeTotal = Math.max(1, rate / 100);
            } else {
                crossfadePos = 0;
                crossfadeTotal = 0;
            }
        }
    }

    private double processSampleLocked(double rawIn, int ch, int channelsCount, boolean fading, double fadeAlpha) {
        double x = rawIn * activePreampLin;
        for (int b = 0; b < BAND_COUNT; b++) {
            if (Math.abs(activeBands[b]) <= EPSILON_DB) {
                continue;
            }
            BiquadCoeffs c = coeffs[b];
            int st = b * channelsCount + ch;
            double y = c.b0 * x + z1[st];
            z1[st] = c.b1 * x - c.a1 * y + z2[st];
            z2[st] = c.b2 * x - c.a2 * y;
            x = y;
        }

        if (fading) {
            double prevX = rawIn * prevPreampLin;
            for (int b = 0; b < BAND_COUNT; b++) {
                if (Math.abs(prevBands[b]) <= EPSILON_DB) {
                    continue;
                }
                BiquadCoeffs pc = prevCoeffs[b];
                int st = b * channelsCount + ch;
                double py = pc.b0 * prevX + prevZ1[st];
                prevZ1[st] = pc.b1 * prevX - pc.a1 * py + prevZ2[st];
                prevZ2[st] = pc.b2 * prevX - pc.a2 * py;
                prevX = py;
            }
            x = prevX * (1.0 - fadeAlpha) + x * fadeAlpha;
        }

        return softLimit(x);
    }

    private void finalizeCrossfadeStateLocked(boolean isFlat) {
        if (crossfadePos >= crossfadeTotal) {
            crossfadePos = 0;
            crossfadeTotal = 0;
            hasProcessed = !isFlat;
        } else {
            hasProcessed = true;
        }
    }

    private static short doubleToS16(double sample) {
        long scaled = Math.round(sample * 32768.0);
        if (scaled > 32767L) {
            return 32767;
        }
        if (scaled < -32768L) {
            return -32768;
        }
        return (short) scaled;
    }

    /**
     * Processes interleaved signed 16-bit PCM samples in-place.
     * Supports mono (1 ch), stereo (2 ch), or any multi-channel layout.
     */
    public synchronized void processS16Pcm(short[] samples, int sampleRate, int channels) {
        if (samples == null || channels <= 0) {
            return;
        }
        processS16Pcm(samples, samples.length / channels, sampleRate, channels);
    }

    /**
     * Processes {@code numFrames} of interleaved signed 16-bit PCM samples in-place.
     */
    public synchronized void processS16Pcm(short[] samples, int numFrames, int sampleRate, int channels) {
        if (samples == null || numFrames <= 0 || sampleRate <= 0 || channels <= 0) {
            return;
        }
        int maxFrames = Math.min(numFrames, samples.length / channels);
        if (maxFrames <= 0 || !enabled) {
            return;
        }
        boolean isFlat = isFlatLocked();
        if (isFlat && !crossfadePending && crossfadePos >= crossfadeTotal) {
            hasProcessed = false;
            return;
        }

        ensureFormatAndCoeffsLocked(sampleRate, channels);

        for (int f = 0; f < maxFrames; f++) {
            boolean fading = crossfadePos < crossfadeTotal;
            if (isFlat && !fading) {
                break;
            }
            double fadeAlpha = 1.0;
            if (fading) {
                double t = (double) (crossfadePos + 1) / (double) crossfadeTotal;
                fadeAlpha = 0.5 - 0.5 * Math.cos(Math.PI * t);
                crossfadePos++;
            }
            int base = f * channels;
            for (int ch = 0; ch < channels; ch++) {
                double rawIn = samples[base + ch] / 32768.0;
                double out = processSampleLocked(rawIn, ch, channels, fading, fadeAlpha);
                samples[base + ch] = doubleToS16(out);
            }
        }

        finalizeCrossfadeStateLocked(isFlat);
    }

    /**
     * Processes interleaved little-endian signed 16-bit PCM bytes ({@code s16le}) in-place.
     */
    public synchronized void processS16LeBytes(byte[] s16le, int sampleRate, int channels) {
        if (s16le == null) {
            return;
        }
        processS16LeBytes(s16le, 0, s16le.length, sampleRate, channels);
    }

    /**
     * Processes a slice of interleaved little-endian signed 16-bit PCM bytes ({@code s16le}) in-place.
     */
    public synchronized void processS16LeBytes(
            byte[] s16le, int offsetBytes, int lengthBytes, int sampleRate, int channels) {
        if (s16le == null || offsetBytes < 0 || lengthBytes <= 0 || sampleRate <= 0 || channels <= 0) {
            return;
        }
        int availBytes = Math.min(lengthBytes, s16le.length - offsetBytes);
        int frameBytes = channels * 2;
        int numFrames = availBytes / frameBytes;
        if (numFrames <= 0 || !enabled) {
            return;
        }
        boolean isFlat = isFlatLocked();
        if (isFlat && !crossfadePending && crossfadePos >= crossfadeTotal) {
            hasProcessed = false;
            return;
        }

        ensureFormatAndCoeffsLocked(sampleRate, channels);

        for (int f = 0; f < numFrames; f++) {
            boolean fading = crossfadePos < crossfadeTotal;
            if (isFlat && !fading) {
                break;
            }
            double fadeAlpha = 1.0;
            if (fading) {
                double t = (double) (crossfadePos + 1) / (double) crossfadeTotal;
                fadeAlpha = 0.5 - 0.5 * Math.cos(Math.PI * t);
                crossfadePos++;
            }
            int frameOff = offsetBytes + f * frameBytes;
            for (int ch = 0; ch < channels; ch++) {
                int idx = frameOff + ch * 2;
                short sample = (short) ((s16le[idx] & 0xFF) | (s16le[idx + 1] << 8));
                double rawIn = sample / 32768.0;
                double out = processSampleLocked(rawIn, ch, channels, fading, fadeAlpha);
                short outSample = doubleToS16(out);
                s16le[idx] = (byte) (outSample & 0xFF);
                s16le[idx + 1] = (byte) ((outSample >>> 8) & 0xFF);
            }
        }

        finalizeCrossfadeStateLocked(isFlat);
    }

    /**
     * Processes interleaved 32-bit float PCM samples ({@code [-1.0, 1.0]}) in-place.
     */
    public synchronized void processFloatPcm(float[] samples, int numFrames, int sampleRate, int channels) {
        if (samples == null || numFrames <= 0 || sampleRate <= 0 || channels <= 0) {
            return;
        }
        int maxFrames = Math.min(numFrames, samples.length / channels);
        if (maxFrames <= 0 || !enabled) {
            return;
        }
        boolean isFlat = isFlatLocked();
        if (isFlat && !crossfadePending && crossfadePos >= crossfadeTotal) {
            hasProcessed = false;
            return;
        }

        ensureFormatAndCoeffsLocked(sampleRate, channels);

        for (int f = 0; f < maxFrames; f++) {
            boolean fading = crossfadePos < crossfadeTotal;
            if (isFlat && !fading) {
                break;
            }
            double fadeAlpha = 1.0;
            if (fading) {
                double t = (double) (crossfadePos + 1) / (double) crossfadeTotal;
                fadeAlpha = 0.5 - 0.5 * Math.cos(Math.PI * t);
                crossfadePos++;
            }
            int base = f * channels;
            for (int ch = 0; ch < channels; ch++) {
                double out = processSampleLocked(samples[base + ch], ch, channels, fading, fadeAlpha);
                samples[base + ch] = (float) out;
            }
        }

        finalizeCrossfadeStateLocked(isFlat);
    }
}
