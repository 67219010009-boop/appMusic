import unittest
import gi

gi.require_version('Gtk', '3.0')
from gi.repository import Gtk
from monoflac.core.lyrics_parser import LyricLine
from monoflac.core.playlist_manager import TrackInfo
from monoflac.ui.lyrics_view import LyricsView
from monoflac.ui.playlist_view import PlaylistView

class TestWidgets(unittest.TestCase):
    def test_lyrics_view_set_and_sync(self):
        clicked_times = []
        view = LyricsView(on_line_clicked=lambda t: clicked_times.append(t))
        
        lines = [LyricLine(10.0, "Line 1"), LyricLine(20.0, "Line 2")]
        view.set_lyrics(lines)
        self.assertEqual(len(view.lines), 2)

        view.set_active_time(5.0)
        self.assertEqual(view.active_index, -1)

        view.set_active_time(12.0)
        self.assertEqual(view.active_index, 0)

        view.set_active_time(25.0)
        self.assertEqual(view.active_index, 1)

    def test_playlist_view_tracks_and_selection(self):
        activated = []
        view = PlaylistView(
            on_track_activated=lambda idx: activated.append(idx),
            on_files_dropped=lambda paths: None,
            on_remove_track=lambda idx: None
        )
        tracks = [
            TrackInfo("/tmp/1.flac", "Song 1", "Artist 1", "Album", 180.0, 96000, 24, 2),
            TrackInfo("/tmp/2.flac", "Song 2", "Artist 2", "Album", 200.0, 44100, 16, 2)
        ]
        view.set_tracks(tracks)
        self.assertEqual(len(view.list_store), 2)
        view.set_active_track_index(1)
        self.assertEqual(view.get_selected_track_index(), 1)

if __name__ == "__main__":
    unittest.main()
