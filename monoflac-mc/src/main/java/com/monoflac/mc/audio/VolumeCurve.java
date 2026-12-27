package com.monoflac.mc.audio;

/**
 * Perceptual cubic volume taper matching MonoFLAC desktop's audio engine.
 */
public final class VolumeCurve {

    private static final double UNITY_THRESHOLD = 0.9999;

    private VolumeCurve() {
    }

    /**
     * Converts a normalized UI slider volume in {@code [0.0, 1.0]} into a linear gain multiplier.
     * <ul>
     *   <li>{@code volume <= 0.0} or {@code NaN} returns {@code 0.0f} (silence)</li>
     *   <li>{@code volume >= 0.9999} returns {@code 1.0f} (exact unity bypass)</li>
     *   <li>Otherwise returns {@code (float) (volume * volume * volume)} (cubic perceptual taper)</li>
     * </ul>
     */
    public static float toLinearGain(double volume) {
        if (!(volume > 0.0)) {
            return 0.0f;
        }
        if (volume >= UNITY_THRESHOLD) {
            return 1.0f;
        }
        return (float) (volume * volume * volume);
    }

    /**
     * Double-precision variant of {@link #toLinearGain(double)}.
     */
    public static double toLinearGainDouble(double volume) {
        if (!(volume > 0.0)) {
            return 0.0;
        }
        if (volume >= UNITY_THRESHOLD) {
            return 1.0;
        }
        return volume * volume * volume;
    }
}
