import os
from typing import Optional, Callable, Dict, Any
import gi

gi.require_version('Gst', '1.0')
from gi.repository import Gst, GLib

# Initialize GStreamer once
if not Gst.is_initialized():
    Gst.init(None)

class AudioEngine:
    """
    High-Resolution Lossless Audio Engine built on GStreamer.
    Configured for audio-only decoding (no video overhead) and supports
    Bit-Perfect direct hardware output via ALSA (alsasink) or auto system routing (autoaudiosink).
    """

    def __init__(self, output_mode: str = "auto", alsa_device: str = "default"):
        self.output_mode = output_mode
        self.alsa_device = alsa_device
        self._current_file: Optional[str] = None
        self._on_eos_callback: Optional[Callable[[], None]] = None
        self._on_state_change_callback: Optional[Callable[[str], None]] = None
        self._is_playing: bool = False
        self._is_paused: bool = False
        self._volume: float = 1.0

        self._pipeline: Optional[Gst.Element] = None
        self._create_pipeline()

    def _create_sink_element(self) -> Gst.Element:
        """
        Creates the appropriate audio sink element.
        For bit-perfect ALSA output, uses alsasink with exact device.
        For standard audio, uses autoaudiosink.
        """
        if self.output_mode == "alsa":
            sink = Gst.ElementFactory.make("alsasink", "audio_sink")
            if sink is not None:
                if self.alsa_device:
                    sink.set_property("device", self.alsa_device)
                if hasattr(sink.props, "slave_method"):
                    sink.set_property("slave-method", 2)  # GST_AUDIO_BASE_SINK_SLAVE_NONE
                return sink

        # Fallback / default
        sink = Gst.ElementFactory.make("autoaudiosink", "audio_sink")
        if sink is None:
            sink = Gst.ElementFactory.make("fakesink", "audio_sink")
        return sink

    def _create_pipeline(self) -> None:
        if self._pipeline is not None:
            self._pipeline.set_state(Gst.State.NULL)
            self._pipeline = None

        # Using playbin configured strictly for audio (GST_PLAY_FLAG_AUDIO = 0x02)
        self._pipeline = Gst.ElementFactory.make("playbin", "monoflac_playbin")
        if self._pipeline is None:
            raise RuntimeError("Failed to create GStreamer playbin element")

        GST_PLAY_FLAG_AUDIO = 0x02
        self._pipeline.set_property("flags", GST_PLAY_FLAG_AUDIO)

        audio_sink = self._create_sink_element()
        self._pipeline.set_property("audio-sink", audio_sink)
        self._pipeline.set_property("volume", self._volume)

        # Bus signal watch for EOS and errors
        bus = self._pipeline.get_bus()
        bus.add_signal_watch()
        bus.connect("message::eos", self._on_bus_eos)
        bus.connect("message::error", self._on_bus_error)
        bus.connect("message::state-changed", self._on_bus_state_changed)

    def _on_bus_eos(self, bus, msg) -> None:
        self._is_playing = False
        self._is_paused = False
        if self._on_eos_callback:
            self._on_eos_callback()

    def _on_bus_error(self, bus, msg) -> None:
        err, debug = msg.parse_error()
        self.stop()
        if self.output_mode == "alsa":
            self.set_output_mode("auto")

    def _on_bus_state_changed(self, bus, msg) -> None:
        if msg.src == self._pipeline:
            old_state, new_state, pending = msg.parse_state_changed()
            state_str = new_state.value_nick
            if new_state == Gst.State.PLAYING:
                self._is_playing = True
                self._is_paused = False
            elif new_state == Gst.State.PAUSED:
                self._is_playing = False
                self._is_paused = True
            elif new_state == Gst.State.NULL or new_state == Gst.State.READY:
                self._is_playing = False
                self._is_paused = False

            if self._on_state_change_callback:
                self._on_state_change_callback(state_str)

    def set_output_mode(self, mode: str, device: str = "default") -> None:
        current_pos = self.get_position()
        was_playing = self.is_playing
        self.output_mode = mode
        self.alsa_device = device

        if self._pipeline:
            self._create_pipeline()
            if self._current_file:
                self.load(self._current_file)
                if current_pos > 0:
                    self.seek(current_pos)
                if was_playing:
                    self.play()

    def load(self, file_path: str) -> bool:
        if not os.path.isfile(file_path):
            return False

        self.stop()
        self._current_file = file_path
        abs_path = os.path.abspath(file_path)
        uri = Gst.filename_to_uri(abs_path)
        self._pipeline.set_property("uri", uri)
        self._pipeline.set_state(Gst.State.PAUSED)
        return True

    def play(self) -> None:
        if self._pipeline:
            self._pipeline.set_state(Gst.State.PLAYING)
            self._is_playing = True
            self._is_paused = False

    def pause(self) -> None:
        if self._pipeline:
            self._pipeline.set_state(Gst.State.PAUSED)
            self._is_playing = False
            self._is_paused = True

    def stop(self) -> None:
        if self._pipeline:
            self._pipeline.set_state(Gst.State.READY)
            self._is_playing = False
            self._is_paused = False

    def release_device(self) -> None:
        """Transitions pipeline to NULL state, fully releasing ALSA sound card locks."""
        if self._pipeline:
            self._pipeline.set_state(Gst.State.NULL)
            self._is_playing = False
            self._is_paused = False

    def seek(self, position_sec: float) -> bool:
        if not self._pipeline:
            return False
        pos_ns = int(max(0.0, position_sec) * Gst.SECOND)
        return self._pipeline.seek_simple(
            Gst.Format.TIME,
            Gst.SeekFlags.FLUSH | Gst.SeekFlags.KEY_UNIT,
            pos_ns
        )

    def get_position(self) -> float:
        if not self._pipeline:
            return 0.0
        success, pos_ns = self._pipeline.query_position(Gst.Format.TIME)
        if success and pos_ns >= 0:
            return pos_ns / Gst.SECOND
        return 0.0

    def get_duration(self) -> float:
        if not self._pipeline:
            return 0.0
        success, dur_ns = self._pipeline.query_duration(Gst.Format.TIME)
        if success and dur_ns >= 0:
            return dur_ns / Gst.SECOND
        return 0.0

    def set_volume(self, volume: float) -> None:
        self._volume = max(0.0, min(1.0, float(volume)))
        if self._pipeline:
            self._pipeline.set_property("volume", self._volume)

    def get_volume(self) -> float:
        return self._volume

    def get_audio_format(self) -> Dict[str, Any]:
        """
        Inspects the audio stream format (sample rate, channels, bit depth)
        from stream tags or underlying sink/decoder caps.
        """
        result = {"sample_rate": 0, "channels": 2, "bit_depth": 16}
        if not self._current_file:
            return result

        try:
            from mutagen.flac import FLAC
            audio = FLAC(self._current_file)
            if audio.info:
                result["sample_rate"] = int(audio.info.sample_rate)
                result["channels"] = int(audio.info.channels)
                result["bit_depth"] = int(audio.info.bits_per_sample)
        except Exception:
            pass
        return result

    @property
    def is_playing(self) -> bool:
        return self._is_playing

    @property
    def is_paused(self) -> bool:
        return self._is_paused

    def set_on_eos(self, callback: Callable[[], None]) -> None:
        self._on_eos_callback = callback

    def set_on_state_change(self, callback: Callable[[str], None]) -> None:
        self._on_state_change_callback = callback
