import unittest
from unittest.mock import MagicMock, patch
from monoflac.core.mpris import MPRISService


class TestMPRISService(unittest.TestCase):
    def test_method_dispatch_callbacks(self):
        on_play = MagicMock()
        on_pause = MagicMock()
        on_play_pause = MagicMock()
        on_stop = MagicMock()
        on_next = MagicMock()
        on_prev = MagicMock()
        on_seek = MagicMock()

        svc = MPRISService(
            on_play=on_play,
            on_pause=on_pause,
            on_play_pause=on_play_pause,
            on_stop=on_stop,
            on_next=on_next,
            on_previous=on_prev,
            on_seek=on_seek,
        )

        svc.handle_method_call("org.mpris.MediaPlayer2.Player", "Play", ())
        svc.handle_method_call("org.mpris.MediaPlayer2.Player", "Pause", ())
        svc.handle_method_call("org.mpris.MediaPlayer2.Player", "PlayPause", ())
        svc.handle_method_call("org.mpris.MediaPlayer2.Player", "Stop", ())
        svc.handle_method_call("org.mpris.MediaPlayer2.Player", "Next", ())
        svc.handle_method_call("org.mpris.MediaPlayer2.Player", "Previous", ())
        svc.handle_method_call("org.mpris.MediaPlayer2.Player", "Seek", (5_000_000,))

        on_play.assert_called_once()
        on_pause.assert_called_once()
        on_play_pause.assert_called_once()
        on_stop.assert_called_once()
        on_next.assert_called_once()
        on_prev.assert_called_once()
        on_seek.assert_called_once_with(5.0)

    def test_metadata_and_status_updates(self):
        svc = MPRISService()
        svc.update_playback_status("Playing")
        self.assertEqual(svc.playback_status, "Playing")

        svc.update_metadata(
            title="Track A",
            artist="Artist B",
            album="Album C",
            duration_sec=185.5,
            track_id="/org/mpris/MediaPlayer2/monoflac/track/0",
        )
        self.assertEqual(svc.metadata["xesam:title"], "Track A")
        self.assertEqual(svc.metadata["xesam:artist"], ["Artist B"])
        self.assertEqual(svc.metadata["mpris:length"], 185_500_000)

    def test_graceful_fallback_without_session_bus(self):
        svc = MPRISService()
        with patch("monoflac.core.mpris.Gio.bus_get_sync", side_effect=RuntimeError("No D-Bus")):
            started = svc.start()
            self.assertFalse(started)
        # Stopping when not started should be safe
        svc.stop()


if __name__ == "__main__":
    unittest.main()
