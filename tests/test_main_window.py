import unittest
import gi
from unittest.mock import MagicMock

gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, Gdk
from monoflac.ui.main_window import MainWindow
from monoflac.core.playlist_manager import TrackInfo
from monoflac.core.lyrics_parser import LyricLine

class TestMainWindow(unittest.TestCase):
    def setUp(self):
        self.win = MainWindow()

    def tearDown(self):
        self.win.destroy()

    def test_main_window_creation(self):
        self.assertIsNotNone(self.win)
        self.assertIn("MonoFLAC", self.win.get_title())
        self.assertIsNotNone(self.win.playlist_view)
        self.assertIsNotNone(self.win.lyrics_view)
        self.assertIsNotNone(self.win.audio_engine)
        self.assertIsNotNone(self.win.playlist_manager)

    def test_keyboard_seek_updates_ui_immediately(self):
        # Setup lyrics and scale
        self.win.seek_scale.set_range(0.0, 200.0)
        self.win.audio_engine.get_position = MagicMock(return_value=10.0)
        self.win.audio_engine.seek = MagicMock()
        self.win.lyrics_view.set_lyrics([LyricLine(10.0, "Line 1"), LyricLine(20.0, "Line 2")])

        # Simulate Right Arrow key press
        event = Gdk.EventKey()
        event.keyval = Gdk.KEY_Right
        handled = self.win._on_window_key_press(self.win, event)
        self.assertTrue(handled)
        self.win.audio_engine.seek.assert_called_with(15.0)
        # Verify UI was updated immediately without waiting for clock tick
        self.assertEqual(self.win.seek_scale.get_value(), 15.0)
        self.assertEqual(self.win.lbl_elapsed.get_text(), "00:15")
        self.assertEqual(self.win.lyrics_view.active_index, 0)

    def test_skip_missing_files_on_play_next(self):
        # Add 2 missing tracks and 1 mockable track
        t1 = TrackInfo("/nonexistent/1.flac", "Track 1", "Artist", "Album", 100.0)
        t2 = TrackInfo("/nonexistent/2.flac", "Track 2", "Artist", "Album", 100.0)
        self.win.playlist_manager.playlists["Default"] = [t1, t2]
        self.win._load_active_playlist_tracks()

        # Mock audio engine load to fail for both
        self.win.audio_engine.load = MagicMock(return_value=False)
        self.win.play_next()
        # Should not crash and should attempt to find a valid track
        self.assertIn("Error loading", self.win.lbl_now_playing.get_text())

    def test_playlist_switch_does_not_override_playing_playlist(self):
        # Playlist A has 3 tracks, Playlist B has 1 track
        self.win.playlist_manager.create_playlist("Playlist A")
        self.win.playlist_manager.create_playlist("Playlist B")
        self.win.playlist_manager.playlists["Playlist A"] = [
            TrackInfo("/tmp/a1.flac", "A1", "Artist", "Album", 100.0),
            TrackInfo("/tmp/a2.flac", "A2", "Artist", "Album", 100.0),
        ]
        self.win.playlist_manager.playlists["Playlist B"] = [
            TrackInfo("/tmp/b1.flac", "B1", "Artist", "Album", 100.0),
        ]
        # Start playing from Playlist A, track 1
        self.win.playlist_manager.set_active_playlist("Playlist A")
        self.win.audio_engine.load = MagicMock(return_value=True)
        self.win.audio_engine.play = MagicMock()
        self.win.play_track_at_index(1)
        self.assertEqual(self.win.playing_playlist_name, "Playlist A")
        self.assertEqual(self.win.current_track_index, 1)

        # Now view Playlist B in UI
        self.win.playlist_manager.set_active_playlist("Playlist B")
        self.win._load_active_playlist_tracks()

        # Calling play_next should continue playing next track in Playlist A (index 0 because loop ALL)
        self.win.play_next()
        self.assertEqual(self.win.playing_playlist_name, "Playlist A")

if __name__ == "__main__":
    unittest.main()
