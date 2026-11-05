import unittest
from monoflac.core.audio_engine import AudioEngine

class TestAudioEngine(unittest.TestCase):
    def test_engine_init(self):
        engine = AudioEngine(output_mode="auto")
        self.assertFalse(engine.is_playing)
        self.assertFalse(engine.is_paused)
        self.assertEqual(engine.get_position(), 0.0)
        self.assertEqual(engine.get_duration(), 0.0)

    def test_volume_control(self):
        engine = AudioEngine(output_mode="auto")
        engine.set_volume(0.8)
        self.assertAlmostEqual(engine.get_volume(), 0.8, places=2)
        engine.set_volume(1.5)
        self.assertEqual(engine.get_volume(), 1.0)
        engine.set_volume(-0.5)
        self.assertEqual(engine.get_volume(), 0.0)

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

if __name__ == "__main__":
    unittest.main()
