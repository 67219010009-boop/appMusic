import unittest
import gi

gi.require_version('Gtk', '3.0')
from gi.repository import Gtk
from monoflac.ui.main_window import MainWindow

class TestMainWindow(unittest.TestCase):
    def test_main_window_creation(self):
        win = MainWindow()
        self.assertIsNotNone(win)
        self.assertIn("MonoFLAC", win.get_title())
        # Check child widgets exist
        self.assertIsNotNone(win.playlist_view)
        self.assertIsNotNone(win.lyrics_view)
        self.assertIsNotNone(win.audio_engine)
        self.assertIsNotNone(win.playlist_manager)
        win.destroy()

if __name__ == "__main__":
    unittest.main()
