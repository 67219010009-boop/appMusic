package com.monoflac.mc.audio;

/**
 * Pure-Java stateless frame-based IMA-ADPCM 4-bit mono codec and PCM resampler/downmixer
 * for low-bandwidth multiplayer audio streaming (~16 KB/s at 32 kHz mono).
 *
 * <p>Packet layout:
 * <ul>
 *   <li>Bytes 0..1: signed 16-bit little-endian initial predictor (sample 0)</li>
 *   <li>Byte 2: initial IMA step table index {@code [0..88]}</li>
 *   <li>Byte 3: reserved ({@code 0})</li>
 *   <li>Bytes 4..end: 4-bit ADPCM nibbles for samples {@code 1..N-1}, two per byte
 *       (low nibble first, high nibble second)</li>
 * </ul>
 * Because every packet carries its own predictor and step index, dropped packets never
 * corrupt subsequent packets.
 */
public final class ImaAdpcmCodec {

    public static final int HEADER_BYTES = 4;
    private static final int MAX_STEP_INDEX = 88;

    private static final int[] INDEX_TABLE = {
            -1, -1, -1, -1, 2, 4, 6, 8,
            -1, -1, -1, -1, 2, 4, 6, 8
    };

    private static final int[] STEP_TABLE = {
            7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
            19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
            50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
            130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
            337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
            876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
            2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
            5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
            15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
    };

    private ImaAdpcmCodec() {
    }

    /**
     * Returns the encoded packet byte length for {@code sampleCount} mono PCM samples.
     */
    public static int encodedByteLength(int sampleCount) {
        if (sampleCount <= 0) {
            return 0;
        }
        int nibbleCount = sampleCount - 1;
        return HEADER_BYTES + ((nibbleCount + 1) >>> 1);
    }

    /**
     * Encodes a mono 16-bit PCM frame into a self-contained stateless IMA-ADPCM packet.
     */
    public static byte[] encodeFrame(short[] pcmMono) {
        if (pcmMono == null || pcmMono.length == 0) {
            return new byte[0];
        }
        return encodeFrame(pcmMono, 0, pcmMono.length);
    }

    /**
     * Encodes a slice of mono 16-bit PCM samples into a self-contained stateless IMA-ADPCM packet.
     */
    public static byte[] encodeFrame(short[] pcmMono, int offset, int length) {
        if (pcmMono == null || offset < 0 || length <= 0 || offset >= pcmMono.length) {
            return new byte[0];
        }
        int count = Math.min(length, pcmMono.length - offset);
        byte[] out = new byte[encodedByteLength(count)];

        int predictor = pcmMono[offset];
        int stepIndex = 0;
        if (count >= 2) {
            int initialDelta = Math.abs(pcmMono[offset + 1] - predictor);
            stepIndex = chooseInitialStepIndex(initialDelta);
        }

        out[0] = (byte) (predictor & 0xFF);
        out[1] = (byte) ((predictor >>> 8) & 0xFF);
        out[2] = (byte) stepIndex;
        out[3] = 0;

        int bytePos = HEADER_BYTES;
        boolean highNibble = false;
        int packed = 0;

        for (int i = 1; i < count; i++) {
            int sample = pcmMono[offset + i];
            int diff = sample - predictor;
            int nibble = 0;
            if (diff < 0) {
                nibble = 8;
                diff = -diff;
            }

            int step = STEP_TABLE[stepIndex];
            int vpdiff = step >> 3;

            if (diff >= step) {
                nibble |= 4;
                diff -= step;
                vpdiff += step;
            }
            step >>= 1;
            if (diff >= step) {
                nibble |= 2;
                diff -= step;
                vpdiff += step;
            }
            step >>= 1;
            if (diff >= step) {
                nibble |= 1;
                vpdiff += step;
            }

            if ((nibble & 8) != 0) {
                predictor -= vpdiff;
            } else {
                predictor += vpdiff;
            }
            predictor = clampS16(predictor);

            stepIndex = clampStepIndex(stepIndex + INDEX_TABLE[nibble]);

            if (!highNibble) {
                packed = nibble & 0x0F;
                highNibble = true;
            } else {
                packed |= (nibble & 0x0F) << 4;
                out[bytePos++] = (byte) packed;
                highNibble = false;
            }
        }

        if (highNibble) {
            out[bytePos] = (byte) packed;
        }
        return out;
    }

    /**
     * Decodes a stateless IMA-ADPCM packet into mono 16-bit PCM samples.
     *
     * @param packet          the encoded ADPCM packet (4-byte header + nibbles)
     * @param expectedSamples expected number of samples to decode (clamped to packet capacity)
     */
    public static short[] decodeFrame(byte[] packet, int expectedSamples) {
        if (packet == null || packet.length < HEADER_BYTES || expectedSamples <= 0) {
            return new short[0];
        }
        int maxSamples = 1 + (packet.length - HEADER_BYTES) * 2;
        int count = Math.min(expectedSamples, maxSamples);
        short[] out = new short[count];

        int predictor = (short) ((packet[0] & 0xFF) | ((packet[1] & 0xFF) << 8));
        int stepIndex = clampStepIndex(packet[2] & 0xFF);
        out[0] = (short) predictor;

        for (int i = 1; i < count; i++) {
            int nibbleIdx = i - 1;
            int rawByte = packet[HEADER_BYTES + (nibbleIdx >>> 1)] & 0xFF;
            int nibble = ((nibbleIdx & 1) == 0) ? (rawByte & 0x0F) : ((rawByte >>> 4) & 0x0F);

            int step = STEP_TABLE[stepIndex];
            int vpdiff = step >> 3;
            if ((nibble & 4) != 0) {
                vpdiff += step;
            }
            if ((nibble & 2) != 0) {
                vpdiff += step >> 1;
            }
            if ((nibble & 1) != 0) {
                vpdiff += step >> 2;
            }

            if ((nibble & 8) != 0) {
                predictor -= vpdiff;
            } else {
                predictor += vpdiff;
            }
            predictor = clampS16(predictor);
            stepIndex = clampStepIndex(stepIndex + INDEX_TABLE[nibble]);

            out[i] = (short) predictor;
        }
        return out;
    }

    /**
     * Converts mono/interleaved {@code short[]} PCM into little-endian {@code s16le} bytes.
     */
    public static byte[] shortsToS16LeBytes(short[] pcm) {
        if (pcm == null || pcm.length == 0) {
            return new byte[0];
        }
        byte[] bytes = new byte[pcm.length * 2];
        for (int i = 0; i < pcm.length; i++) {
            short s = pcm[i];
            bytes[i * 2] = (byte) (s & 0xFF);
            bytes[i * 2 + 1] = (byte) ((s >>> 8) & 0xFF);
        }
        return bytes;
    }

    /**
     * Linearly resamples and downmixes interleaved little-endian signed 16-bit PCM ({@code s16le})
     * into mono 16-bit PCM at {@code outRate} Hz.
     */
    public static short[] resampleAndDownmixToMono(
            byte[] s16leIn, int inRate, int inChannels, int outRate) {
        if (s16leIn == null) {
            return new short[0];
        }
        return resampleAndDownmixToMono(s16leIn, 0, s16leIn.length, inRate, inChannels, outRate);
    }

    /**
     * Linearly resamples and downmixes a byte slice of interleaved {@code s16le} PCM
     * into mono 16-bit PCM at {@code outRate} Hz.
     */
    public static short[] resampleAndDownmixToMono(
            byte[] s16leIn, int offsetBytes, int lengthBytes, int inRate, int inChannels, int outRate) {
        if (s16leIn == null || offsetBytes < 0 || lengthBytes <= 0
                || inRate <= 0 || outRate <= 0 || inChannels <= 0) {
            return new short[0];
        }
        int availBytes = Math.min(lengthBytes, s16leIn.length - offsetBytes);
        int frameBytes = inChannels * 2;
        int inFrames = availBytes / frameBytes;
        if (inFrames <= 0) {
            return new short[0];
        }

        double[] mono = new double[inFrames];
        double invChannels = 1.0 / inChannels;
        for (int f = 0; f < inFrames; f++) {
            int base = offsetBytes + f * frameBytes;
            if (inChannels == 1) {
                mono[f] = (short) ((s16leIn[base] & 0xFF) | (s16leIn[base + 1] << 8));
            } else {
                double sum = 0.0;
                for (int ch = 0; ch < inChannels; ch++) {
                    int idx = base + ch * 2;
                    sum += (short) ((s16leIn[idx] & 0xFF) | (s16leIn[idx + 1] << 8));
                }
                mono[f] = sum * invChannels;
            }
        }

        if (inRate == outRate) {
            short[] out = new short[inFrames];
            for (int i = 0; i < inFrames; i++) {
                out[i] = (short) clampS16((int) Math.round(mono[i]));
            }
            return out;
        }

        long outFramesLong = Math.max(1L, Math.round((double) inFrames * (double) outRate / (double) inRate));
        if (outFramesLong > Integer.MAX_VALUE) {
            throw new IllegalArgumentException("Resampled frame count overflow: " + outFramesLong);
        }
        int outFrames = (int) outFramesLong;
        short[] out = new short[outFrames];
        double ratio = (double) inRate / (double) outRate;

        for (int i = 0; i < outFrames; i++) {
            double srcPos = i * ratio;
            int idx0 = (int) srcPos;
            if (idx0 >= inFrames - 1) {
                out[i] = (short) clampS16((int) Math.round(mono[inFrames - 1]));
            } else {
                double frac = srcPos - idx0;
                double interp = mono[idx0] * (1.0 - frac) + mono[idx0 + 1] * frac;
                out[i] = (short) clampS16((int) Math.round(interp));
            }
        }
        return out;
    }

    private static int chooseInitialStepIndex(int initialDelta) {
        int bestIdx = 0;
        int bestErr = Math.abs(STEP_TABLE[0] - initialDelta);
        for (int i = 1; i <= MAX_STEP_INDEX; i++) {
            int err = Math.abs(STEP_TABLE[i] - initialDelta);
            if (err < bestErr) {
                bestErr = err;
                bestIdx = i;
            } else if (STEP_TABLE[i] > initialDelta) {
                break;
            }
        }
        return bestIdx;
    }

    private static int clampS16(int v) {
        if (v > 32767) {
            return 32767;
        }
        if (v < -32768) {
            return -32768;
        }
        return v;
    }

    private static int clampStepIndex(int idx) {
        if (idx < 0) {
            return 0;
        }
        if (idx > MAX_STEP_INDEX) {
            return MAX_STEP_INDEX;
        }
        return idx;
    }
}
