import unittest
import numpy as np

from monoflac.core.equalizer import (
    EQ_BAND_FREQS,
    EQ_BAND_LABELS,
    EQ_PRESETS,
    EqualizerDSP,
)


class TestEqualizerDSP(unittest.TestCase):
    def test_constants_and_presets(self):
        self.assertEqual(len(EQ_BAND_FREQS), 10)
        self.assertEqual(len(EQ_BAND_LABELS), 10)
        self.assertIn("Flat", EQ_PRESETS)
        for name, gains in EQ_PRESETS.items():
            self.assertEqual(len(gains), 10, f"Preset {name} must have 10 bands")
            for g in gains:
                self.assertGreaterEqual(g, -12.0)
                self.assertLessEqual(g, 12.0)

    def test_bypass_when_disabled_or_flat(self):
        dsp = EqualizerDSP()
        sr = 44100
        t = np.arange(1024, dtype=np.float32) / sr
        stereo = np.column_stack([np.sin(2 * np.pi * 1000 * t), np.cos(2 * np.pi * 1000 * t)]).astype(np.float32)
        interleaved = stereo.reshape(-1)

        # Disabled by default -> bypass
        self.assertTrue(dsp.is_bypass())
        out_disabled = dsp.process_interleaved_f32(interleaved.copy(), sr, 2)
        np.testing.assert_array_equal(out_disabled, interleaved)

        # Enabled but flat -> still bypass
        dsp.set_enabled(True)
        self.assertTrue(dsp.is_bypass())
        out_flat = dsp.process_interleaved_f32(interleaved.copy(), sr, 2)
        np.testing.assert_array_equal(out_flat, interleaved)

    def test_gain_clamping(self):
        dsp = EqualizerDSP()
        dsp.set_preamp(25.0)
        self.assertEqual(dsp.preamp_db, 12.0)
        dsp.set_preamp(-30.0)
        self.assertEqual(dsp.preamp_db, -12.0)

        dsp.set_band_gain(0, 99.0)
        self.assertEqual(dsp.band_gains[0], 12.0)
        dsp.set_band_gain(9, -99.0)
        self.assertEqual(dsp.band_gains[9], -12.0)

    def test_peaking_boost_frequency_response(self):
        dsp = EqualizerDSP()
        dsp.set_enabled(True)
        # Boost 1kHz (index 5) by +12 dB
        dsp.set_band_gain(5, 12.0)
        self.assertFalse(dsp.is_bypass())

        sr = 44100
        n = 4096
        t = np.arange(n, dtype=np.float32) / sr

        # 1 kHz test tone (amplitude 0.1 so it doesn't clip when boosted)
        sig_1k = (0.1 * np.sin(2 * np.pi * 1000.0 * t)).astype(np.float32)
        stereo_1k = np.repeat(sig_1k[:, None], 2, axis=1).reshape(-1)
        out_1k = dsp.process_interleaved_f32(stereo_1k.copy(), sr, 2)

        # Measure RMS on second half (steady state)
        rms_in_1k = float(np.sqrt(np.mean(stereo_1k[n:] ** 2)))
        rms_out_1k = float(np.sqrt(np.mean(out_1k[n:] ** 2)))
        gain_db_1k = 20.0 * np.log10(rms_out_1k / rms_in_1k)
        self.assertGreater(gain_db_1k, 8.0)

        # 62 Hz test tone should be nearly unaffected
        dsp_low = EqualizerDSP()
        dsp_low.set_enabled(True)
        dsp_low.set_band_gain(5, 12.0)
        sig_62 = (0.1 * np.sin(2 * np.pi * 62.0 * t)).astype(np.float32)
        stereo_62 = np.repeat(sig_62[:, None], 2, axis=1).reshape(-1)
        out_62 = dsp_low.process_interleaved_f32(stereo_62.copy(), sr, 2)
        rms_in_62 = float(np.sqrt(np.mean(stereo_62[n:] ** 2)))
        rms_out_62 = float(np.sqrt(np.mean(out_62[n:] ** 2)))
        gain_db_62 = 20.0 * np.log10(rms_out_62 / rms_in_62)
        self.assertLess(abs(gain_db_62), 1.5)

    def test_sample_rate_and_channel_changes(self):
        dsp = EqualizerDSP()
        dsp.set_enabled(True)
        dsp.set_band_gain(0, 6.0)
        dsp.set_band_gain(9, -6.0)

        buf_44_stereo = np.zeros(512 * 2, dtype=np.float32)
        out1 = dsp.process_interleaved_f32(buf_44_stereo, 44100, 2)
        self.assertEqual(out1.shape, buf_44_stereo.shape)

        buf_96_mono = np.zeros(512, dtype=np.float32)
        out2 = dsp.process_interleaved_f32(buf_96_mono, 96000, 1)
        self.assertEqual(out2.shape, buf_96_mono.shape)

        buf_192_stereo = np.zeros(512 * 2, dtype=np.float32)
        out3 = dsp.process_interleaved_f32(buf_192_stereo, 192000, 2)
        self.assertEqual(out3.shape, buf_192_stereo.shape)

    def test_output_clipping_guard(self):
        dsp = EqualizerDSP()
        dsp.set_enabled(True)
        dsp.set_preamp(12.0)
        dsp.set_band_gain(5, 12.0)

        sr = 44100
        t = np.arange(1024, dtype=np.float32) / sr
        loud = (0.9 * np.sin(2 * np.pi * 1000.0 * t)).astype(np.float32)
        out = dsp.process_interleaved_f32(loud, sr, 1)
        self.assertLessEqual(float(np.max(out)), 1.0)
        self.assertGreaterEqual(float(np.min(out)), -1.0)


if __name__ == "__main__":
    unittest.main()
