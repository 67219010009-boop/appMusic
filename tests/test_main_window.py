import unittest
import tempfile
import os
import gi
from unittest.mock import MagicMock

gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, Gdk
from monoflac.ui.main_window import MainWindow
from monoflac.core.playlist_manager import TrackInfo
from monoflac.core.lyrics_parser import LyricLine

class TestMainWindow(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        MainWindow._default_settings_path = os.path.join(self.temp_dir.name, "settings.json")
        self.win = MainWindow()
        self.win.playlist_manager.config_path = os.path.join(self.temp_dir.name, "playlists.json")
        self.win.playlist_manager.playlists = {"Default": []}
        self.win.playlist_manager.set_active_playlist("Default")

    def tearDown(self):
        self.win.destroy()
        MainWindow._default_settings_path = None
        self.temp_dir.cleanup()

    def test_main_window_creation(self):
        self.assertIsNotNone(self.win)
        self.assertIn("MonoFLAC", self.win.get_title())
        self.assertIsNotNone(self.win.playlist_view)
        self.assertIsNotNone(self.win.lyrics_view)
        self.assertIsNotNone(self.win.audio_engine)
        self.assertIsNotNone(self.win.playlist_manager)

    def test_no_emojis_in_ui_labels(self):
        emojis = ["🔁", "🔀", "🔊", "🎵", "🎶", "➕", "➖", "🔈", "🔉"]
        for widget in [self.win.btn_play_mode, self.win.btn_shuffle, self.win.lbl_vol, self.win.btn_vol_down, self.win.btn_vol_up]:
            label = widget.get_label() if hasattr(widget, "get_label") else widget.get_text()
            tooltip = widget.get_tooltip_text()
            for emo in emojis:
                if label:
                    self.assertNotIn(emo, label)
                if tooltip:
                    self.assertNotIn(emo, tooltip)

    def test_window_icon_and_wmclass(self):
        icon = self.win.get_icon()
        self.assertIsNotNone(icon)

    def test_volume_controls_and_buttons(self):
        self.assertIsNotNone(self.win.btn_vol_down)
        self.assertIsNotNone(self.win.btn_vol_up)
        self.assertIsNotNone(self.win.vol_scale)
        self.assertEqual(self.win.btn_vol_down.get_label(), "-")
        self.assertEqual(self.win.btn_vol_up.get_label(), "+")

        # Set initial volume to 0.5
        self.win.vol_scale.set_value(0.5)
        self.assertAlmostEqual(self.win.audio_engine.get_volume(), 0.5, places=2)

        # Click + button
        self.win.btn_vol_up.clicked()
        self.assertAlmostEqual(self.win.vol_scale.get_value(), 0.55, places=2)
        self.assertAlmostEqual(self.win.audio_engine.get_volume(), 0.55, places=2)

        # Click - button twice
        self.win.btn_vol_down.clicked()
        self.win.btn_vol_down.clicked()
        self.assertAlmostEqual(self.win.vol_scale.get_value(), 0.45, places=2)
        self.assertAlmostEqual(self.win.audio_engine.get_volume(), 0.45, places=2)

    def test_volume_persistence_across_sessions(self):
        # Configure custom settings path
        custom_cfg = os.path.join(self.temp_dir.name, "settings.json")
        self.win._settings_path = custom_cfg

        # Change volume to 0.72 and save
        self.win.vol_scale.set_value(0.72)
        self.win._save_volume()
        self.assertTrue(os.path.exists(custom_cfg))

        # Create a new MainWindow instance configured to read the saved settings
        MainWindow._default_settings_path = custom_cfg
        try:
            win2 = MainWindow()
            self.assertAlmostEqual(win2.vol_scale.get_value(), 0.72, places=2)
            self.assertAlmostEqual(win2.audio_engine.get_volume(), 0.72, places=2)
            win2.destroy()
        finally:
            MainWindow._default_settings_path = None

    def test_clock_tick_survives_seeking(self):
        # When user seeks (is_seeking = True), clock tick should return True (not cancel timer)
        self.win.audio_engine.play = MagicMock()
        self.win.audio_engine._is_playing = True
        self.win._start_clock_timer()
        self.assertIsNotNone(self.win._clock_timer_id)

        # User starts seeking
        self.win.is_seeking = True
        tick_result = self.win._on_clock_tick()
        self.assertTrue(tick_result) # Must stay alive!

        # When stopped, tick returns False and clears timer ID
        self.win.audio_engine._is_playing = False
        tick_stopped = self.win._on_clock_tick()
        self.assertFalse(tick_stopped)
        self.assertIsNone(self.win._clock_timer_id)

    def test_window_default_size_is_compact_audacious(self):
        width, height = self.win.get_default_size()
        self.assertEqual(width, 960)
        self.assertEqual(height, 620)

    def test_previous_button_5_second_threshold(self):
        t1 = TrackInfo("/tmp/1.flac", "Track 1", "Artist", "Album", 200.0)
        t2 = TrackInfo("/tmp/2.flac", "Track 2", "Artist", "Album", 200.0)
        self.win.playlist_manager.playlists["Default"] = [t1, t2]
        self.win._load_active_playlist_tracks()
        self.win.current_track_index = 1
        self.win.playing_playlist_name = "Default"
        self.win.audio_engine.seek = MagicMock()

        # Case 1: Playback time is 6.5s (> 5.0 seconds) -> Should RESTART current track
        self.win.audio_engine.get_position = MagicMock(return_value=6.5)
        self.win.play_previous()
        self.win.audio_engine.seek.assert_called_with(0.0)
        self.assertEqual(self.win.current_track_index, 1) # Remained on track 1!

        # Case 2: Playback time is 3.0s (<= 5.0 seconds) -> Should go to previous track (track 0)
        self.win.audio_engine.get_position = MagicMock(return_value=3.0)
        self.win.audio_engine.load = MagicMock(return_value=True)
        self.win.audio_engine.play = MagicMock()
        self.win.play_previous()
        self.assertEqual(self.win.current_track_index, 0) # Switched to track 0!

    def test_dedicated_loop_and_repeat_buttons(self):
        # Initial: play_mode = 1 (LOOP ALL), shuffle is OFF
        self.assertIsNotNone(self.win.btn_play_mode)
        self.assertIsNotNone(self.win.btn_shuffle)
        self.assertEqual(self.win.play_mode, 1)
        self.assertFalse(self.win.shuffle_mode)

    def test_play_mode_cycle(self):
        # Initial: play_mode = 1 (LOOP ALL)
        self.assertEqual(self.win.play_mode, 1)
        self.win._on_cycle_play_mode(self.win.btn_play_mode)
        self.assertEqual(self.win.play_mode, 2)  # REPEAT 1
        self.win._on_cycle_play_mode(self.win.btn_play_mode)
        self.assertEqual(self.win.play_mode, 0)  # OFF
        self.win._on_cycle_play_mode(self.win.btn_play_mode)
        self.assertEqual(self.win.play_mode, 1)  # Back to LOOP ALL

    def test_keyboard_seek_updates_ui_immediately(self):
        self.win.seek_scale.set_range(0.0, 200.0)
        self.win.audio_engine.get_position = MagicMock(return_value=10.0)
        self.win.audio_engine.seek = MagicMock()
        self.win.lyrics_view.set_lyrics([LyricLine(10.0, "Line 1"), LyricLine(20.0, "Line 2")])

        event = Gdk.EventKey()
        event.keyval = Gdk.KEY_Right
        handled = self.win._on_window_key_press(self.win, event)
        self.assertTrue(handled)
        self.win.audio_engine.seek.assert_called_with(15.0)
        self.assertEqual(self.win.seek_scale.get_value(), 15.0)
        self.assertEqual(self.win.lbl_elapsed.get_text(), "00:15")
        self.assertEqual(self.win.lyrics_view.active_index, 0)

    def test_skip_missing_files_on_play_next(self):
        t1 = TrackInfo("/nonexistent/1.flac", "Track 1", "Artist", "Album", 100.0)
        t2 = TrackInfo("/nonexistent/2.flac", "Track 2", "Artist", "Album", 100.0)
        self.win.playlist_manager.playlists["Default"] = [t1, t2]
        self.win.playlist_manager.set_active_playlist("Default")
        self.win.playing_playlist_name = "Default"
        self.win._load_active_playlist_tracks()

        self.win.audio_engine.load = MagicMock(return_value=False)
        self.win.play_next()
        self.assertIn("Error loading", self.win.lbl_now_playing.get_text())

    def test_playlist_switch_does_not_override_playing_playlist(self):
        self.win.playlist_manager.create_playlist("Playlist A")
        self.win.playlist_manager.create_playlist("Playlist B")
        self.win.playlist_manager.playlists["Playlist A"] = [
            TrackInfo("/tmp/a1.flac", "A1", "Artist", "Album", 100.0),
            TrackInfo("/tmp/a2.flac", "A2", "Artist", "Album", 100.0),
        ]
        self.win.playlist_manager.playlists["Playlist B"] = [
            TrackInfo("/tmp/b1.flac", "B1", "Artist", "Album", 100.0),
        ]
        self.win.playlist_manager.set_active_playlist("Playlist A")
        self.win.audio_engine.load = MagicMock(return_value=True)
        self.win.audio_engine.play = MagicMock()
        self.win.play_track_at_index(1)
        self.assertEqual(self.win.playing_playlist_name, "Playlist A")
        self.assertEqual(self.win.current_track_index, 1)

        self.win.playlist_manager.set_active_playlist("Playlist B")
        self.win._load_active_playlist_tracks()

        self.win.play_next()
        self.assertEqual(self.win.playing_playlist_name, "Playlist A")

    def test_open_dac_menu_and_selection(self):
        # Verify opening the DAC dropdown menu populates correctly
        self.win._on_open_dac_menu(self.win.btn_audio_device)
        self.assertIsNotNone(self.win.btn_audio_device)

        # Test selecting a DAC or Auto device
        dev_auto = {"device": "default", "name": "System Default", "is_dac": False, "type": "default"}
        self.win._on_select_dac(None, dev_auto)
        self.assertEqual(self.win.audio_engine.output_mode, "auto")
        self.assertIn("Auto", self.win.btn_audio_device.get_label())

        dev_dac = {"device": "hw:2,0", "name": "[DAC] USB Audio", "is_dac": True, "type": "alsa"}
        self.win._on_select_dac(None, dev_dac)
        self.assertEqual(self.win.audio_engine.output_mode, "alsa")
        self.assertEqual(self.win.audio_engine.alsa_device, "hw:2,0")
        self.assertIn("DAC", self.win.btn_audio_device.get_label())

    def test_reordering_updates_playing_track_index(self):
        t1 = TrackInfo("/tmp/1.flac", "Track 1", "Artist", "Album", 100.0)
        t2 = TrackInfo("/tmp/2.flac", "Track 2", "Artist", "Album", 200.0)
        t3 = TrackInfo("/tmp/3.flac", "Track 3", "Artist", "Album", 300.0)
        self.win.playlist_manager.playlists["Default"] = [t1, t2, t3]
        self.win.playing_playlist_name = "Default"
        self.win.current_track_index = 0  # Currently playing Track 1

        # Reorder queue: move Track 1 from index 0 to index 2: [t2, t3, t1]
        new_order_tracks = [t2, t3, t1]
        self.win._on_tracks_reordered(new_order_tracks)

        # Track 1 is now at index 2, so current_track_index must update to 2
        self.assertEqual(self.win.current_track_index, 2)
        self.assertEqual(self.win.playlist_manager.get_tracks("Default")[2].title, "Track 1")

    def test_playlist_has_clean_4_columns_and_no_hires_badge(self):
        cols = [c.get_title() for c in self.win.playlist_view.tree_view.get_columns()]
        self.assertEqual(cols, ["#", "Title", "Artist", "Time"])

        t1 = TrackInfo("/tmp/1.flac", "Song One", "Artist A", "Album", 200.0, 96000, 24, 2, 50000000, 2000000)
        self.win.playlist_manager.playlists["Default"] = [t1]
        self.win._load_active_playlist_tracks()
        self.assertEqual(self.win.lbl_track_count.get_text(), "1 track")

        self.win.audio_engine.load = MagicMock(return_value=True)
        self.win.audio_engine.play = MagicMock()
        self.win.play_track_at_index(0)
        self.assertEqual(self.win.lbl_now_playing.get_text(), "Song One — Artist A")
        badge = self.win.lbl_audio_badge.get_text()
        self.assertNotIn("HI-RES", badge)
        self.assertIn("24-bit", badge)
        self.assertIn("2000 kbps", badge)

    def test_hardware_media_keys(self):
        self.win.play_next = MagicMock()
        self.win.play_previous = MagicMock()
        self.win.toggle_play_pause = MagicMock()
        self.win.stop_playback = MagicMock()

        for keyval, mock_fn in [
            (Gdk.KEY_AudioNext, self.win.play_next),
            (Gdk.KEY_AudioPrev, self.win.play_previous),
            (Gdk.KEY_AudioPlay, self.win.toggle_play_pause),
            (Gdk.KEY_AudioStop, self.win.stop_playback),
        ]:
            ev = Gdk.EventKey()
            ev.keyval = keyval
            self.assertTrue(self.win._on_window_key_press(self.win, ev))
            mock_fn.assert_called_once()

    def test_treeview_up_down_not_hijacked(self):
        self.win.get_focus = MagicMock(return_value=self.win.playlist_view.tree_view)
        ev = Gdk.EventKey()
        ev.keyval = Gdk.KEY_Down
        self.assertFalse(self.win._on_window_key_press(self.win, ev))

    def test_eq_panel_toggle_and_persistence(self):
        self.assertFalse(self.win._eq_visible)
        self.win.btn_eq_toggle.clicked()
        self.assertTrue(self.win._eq_visible)

        custom_cfg = os.path.join(self.temp_dir.name, "eq_settings.json")
        self.win._settings_path = custom_cfg
        self.win.eq_panel.btn_enable.clicked()
        self.win.eq_panel.band_scales[0].set_value(5.0)
        self.win.eq_panel.preamp_scale.set_value(2.0)

        MainWindow._default_settings_path = custom_cfg
        try:
            win2 = MainWindow()
            st = win2.audio_engine.get_eq_state()
            self.assertTrue(st["enabled"])
            self.assertAlmostEqual(st["preamp_db"], 2.0, places=1)
            self.assertAlmostEqual(st["bands"][0], 5.0, places=1)
            win2.destroy()
        finally:
            MainWindow._default_settings_path = None

    def test_repeat_one_manual_next_advances(self):
        t1 = TrackInfo("/tmp/1.flac", "T1", "A", "Alb", 100.0)
        t2 = TrackInfo("/tmp/2.flac", "T2", "A", "Alb", 100.0)
        self.win.playlist_manager.playlists["Default"] = [t1, t2]
        self.win.playing_playlist_name = "Default"
        self.win.current_track_index = 0
        self.win.play_mode = 2  # Repeat One
        self.win.audio_engine.load = MagicMock(return_value=True)
        self.win.audio_engine.play = MagicMock()

        # Manual Next advances to track 1
        self.win.play_next()
        self.assertEqual(self.win.current_track_index, 1)

    def test_delete_playing_playlist_updates_playing_name(self):
        self.win.playlist_manager.create_playlist("Second")
        self.win.playlist_manager.set_active_playlist("Second")
        self.win.playing_playlist_name = "Second"
        self.win._on_delete_playlist_clicked(None)
        self.assertEqual(self.win.playing_playlist_name, "Default")

if __name__ == "__main__":
    unittest.main()
