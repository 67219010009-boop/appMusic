import unittest
from unittest.mock import patch, MagicMock
from monoflac.core.audio_engine import AudioEngine, get_available_audio_devices

class TestAudioEngine(unittest.TestCase):
    def test_engine_init(self):
        engine = AudioEngine(output_mode="auto")
        self.assertFalse(engine.is_playing)
        self.assertFalse(engine.is_paused)
        self.assertEqual(engine.get_position(), 0.0)
        self.assertEqual(engine.get_duration(), 0.0)

    def test_volume_control_attenuation(self):
        engine = AudioEngine(output_mode="auto")
        engine.set_volume(0.8)
        self.assertAlmostEqual(engine.get_volume(), 0.8, places=2)
        # Verify internal volume element was updated (no double attenuation)
        self.assertIsNotNone(engine._volume_element)
        self.assertAlmostEqual(engine._volume_element.get_property("volume"), 0.8, places=2)
        if engine.decoder_backend == "gstreamer":
            self.assertAlmostEqual(engine._pipeline.get_property("volume"), 1.0, places=2)
        engine.set_volume(0.0)
        self.assertEqual(engine.get_volume(), 0.0)
        self.assertEqual(engine._volume_element.get_property("volume"), 0.0)
        if engine.decoder_backend == "gstreamer":
            self.assertAlmostEqual(engine._pipeline.get_property("volume"), 1.0, places=2)

    def test_output_mode_switch(self):
        engine = AudioEngine(output_mode="auto")
        self.assertEqual(engine.output_mode, "auto")
        engine.set_output_mode("alsa", device="default")
        self.assertEqual(engine.output_mode, "alsa")
        self.assertEqual(engine.alsa_device, "default")

    def test_get_audio_format_interface(self):
        engine = AudioEngine(output_mode="auto")
        fmt = engine.get_audio_format()
        self.assertIsInstance(fmt, dict)
        self.assertIn("sample_rate", fmt)
        self.assertIn("channels", fmt)
        self.assertIn("bit_depth", fmt)

    def test_get_available_audio_devices(self):
        devices = get_available_audio_devices()
        self.assertIsInstance(devices, list)
        self.assertGreater(len(devices), 0)
        self.assertEqual(devices[0]["device"], "default")

    def test_no_dacs_found_fallback(self):
        with patch("os.path.exists", return_value=False):
            devices = get_available_audio_devices()
            # If no hardware files exist, default and a notice should be returned
            self.assertTrue(any("ไม่มี" in d["name"] for d in devices))

    def test_equalizer_api_and_persistence_across_output_switch(self):
        engine = AudioEngine(output_mode="auto")
        self.assertIn(engine.eq_backend, ("gstreamer", "numpy"))

        engine.set_eq_enabled(True)
        engine.set_eq_preamp(2.5)
        engine.set_eq_band(0, 6.0)
        engine.set_eq_band(5, -3.5)

        state = engine.get_eq_state()
        self.assertTrue(state["enabled"])
        self.assertAlmostEqual(state["preamp_db"], 2.5, places=2)
        self.assertAlmostEqual(state["bands"][0], 6.0, places=2)
        self.assertAlmostEqual(state["bands"][5], -3.5, places=2)

        # Switching output mode rebuilds pipeline; EQ state must survive
        engine.set_output_mode("alsa", device="default")
        state_after = engine.get_eq_state()
        self.assertTrue(state_after["enabled"])
        self.assertAlmostEqual(state_after["preamp_db"], 2.5, places=2)
        self.assertAlmostEqual(state_after["bands"][0], 6.0, places=2)

        engine.reset_eq()
        state_reset = engine.get_eq_state()
        self.assertEqual(state_reset["preamp_db"], 0.0)
        self.assertEqual(state_reset["bands"], [0.0] * 10)

    def test_alsa_error_fallback_callback(self):
        engine = AudioEngine(output_mode="alsa", alsa_device="hw:99,0")
        cb = MagicMock()
        engine.set_on_output_fallback(cb)

        mock_msg = MagicMock()
        mock_msg.parse_error.return_value = ("ALSA error", "debug")
        engine._on_bus_error(None, mock_msg)

        self.assertEqual(engine.output_mode, "auto")
        cb.assert_called_once_with("auto", "default")

if __name__ == "__main__":
    unittest.main()
