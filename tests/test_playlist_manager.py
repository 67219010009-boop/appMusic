import unittest
import tempfile
import os
from unittest.mock import patch, MagicMock
from monoflac.core.playlist_manager import (
    PlaylistManager,
    TrackInfo,
    parse_uri_list,
    extract_track_info,
)

class TestPlaylistManager(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.config_path = os.path.join(self.temp_dir.name, "playlists.json")
        self.manager = PlaylistManager(config_path=self.config_path)

    def tearDown(self):
        self.temp_dir.cleanup()

    def test_create_and_switch_playlist(self):
        self.manager.create_playlist("Hi-Res Favorites")
        self.assertIn("Hi-Res Favorites", self.manager.get_playlist_names())
        self.manager.set_active_playlist("Hi-Res Favorites")
        self.assertEqual(self.manager.get_active_playlist_name(), "Hi-Res Favorites")

    def test_parse_drag_drop_uris(self):
        uri_data = "file:///home/user/Music/Song%20One.flac\r\nfile:///home/user/Music/Song%20Two.flac\r\n#comment\r\n"
        paths = parse_uri_list(uri_data)
        self.assertEqual(paths, ["/home/user/Music/Song One.flac", "/home/user/Music/Song Two.flac"])

    def test_missing_file_handling(self):
        info = extract_track_info("/non/existent/audio.flac")
        self.assertEqual(info.title, "audio.flac")
        self.assertEqual(info.duration, 0.0)
        self.assertEqual(info.sample_rate, 0)
        self.assertEqual(info.bit_depth, 0)

    def test_flac_metadata_extraction(self):
        # Create a dummy file and test extraction with mutagen FLAC mock
        dummy_flac = os.path.join(self.temp_dir.name, "hires_track.flac")
        with open(dummy_flac, "wb") as f:
            f.write(b"fLaCdummy")

        mock_flac = MagicMock()
        mock_flac.info.length = 245.5
        mock_flac.info.sample_rate = 96000
        mock_flac.info.bits_per_sample = 24
        mock_flac.info.channels = 2
        mock_flac.get.side_effect = lambda k: {
            "title": ["Masterpiece"],
            "artist": ["Audiophile Artist"],
            "album": ["Hi-Res Sessions"]
        }.get(k)
        mock_flac.__getitem__.side_effect = lambda k: {
            "title": ["Masterpiece"],
            "artist": ["Audiophile Artist"],
            "album": ["Hi-Res Sessions"]
        }[k]

        with patch("mutagen.flac.FLAC", return_value=mock_flac):
            info = extract_track_info(dummy_flac)
            self.assertEqual(info.title, "Masterpiece")
            self.assertEqual(info.artist, "Audiophile Artist")
            self.assertEqual(info.sample_rate, 96000)
            self.assertEqual(info.bit_depth, 24)
            self.assertTrue(info.is_hi_res)
            self.assertIn("[HI-RES]", info.format_badge())
            self.assertIn("24-bit / 96.0 kHz", info.format_badge())

    def test_save_and_load_persistence(self):
        self.manager.create_playlist("Jazz")
        self.manager.set_active_playlist("Jazz")
        # Add a dummy track
        dummy_track = TrackInfo(
            path="/tmp/test.flac",
            title="Take Five",
            artist="Dave Brubeck",
            album="Time Out",
            duration=324.0,
            sample_rate=96000,
            bit_depth=24,
            channels=2,
        )
        self.manager.add_track_to_playlist("Jazz", dummy_track)
        self.manager.save()

        # Load fresh manager
        manager2 = PlaylistManager(config_path=self.config_path)
        self.assertIn("Jazz", manager2.get_playlist_names())
        self.assertEqual(manager2.get_active_playlist_name(), "Jazz")
        tracks = manager2.get_tracks("Jazz")
        self.assertEqual(len(tracks), 1)
        self.assertEqual(tracks[0].title, "Take Five")
        self.assertEqual(tracks[0].sample_rate, 96000)
        self.assertEqual(tracks[0].bit_depth, 24)

    def test_remove_track_and_delete_playlist(self):
        self.manager.create_playlist("To Delete")
        dummy = TrackInfo("/tmp/1.flac", "Track 1", "Artist", "Album", 100.0, 44100, 16, 2)
        self.manager.add_track_to_playlist("To Delete", dummy)
        self.assertEqual(len(self.manager.get_tracks("To Delete")), 1)
        self.manager.remove_track("To Delete", 0)
        self.assertEqual(len(self.manager.get_tracks("To Delete")), 0)
        self.manager.remove_playlist("To Delete")
        self.assertNotIn("To Delete", self.manager.get_playlist_names())

if __name__ == "__main__":
    unittest.main()
