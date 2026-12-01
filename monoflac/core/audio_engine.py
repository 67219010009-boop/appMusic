import json
import os
import re
import shutil
import subprocess
import threading
from typing import Optional, Callable, Dict, Any, List
import numpy as np
import gi

gi.require_version('Gst', '1.0')
from gi.repository import Gst, GLib

from monoflac.core.equalizer import EqualizerDSP
from monoflac.core.playlist_manager import parse_flac_metadata

# Initialize GStreamer once
if not Gst.is_initialized():
    Gst.init(None)


def get_available_audio_devices() -> List[Dict[str, Any]]:
    """
    Discovers available playback audio hardware cards, USB DACs, and system outputs.
    Scans /proc/asound/cards and /proc/asound/pcm directly.
    """
    devices: List[Dict[str, Any]] = [
        {
            "device": "default",
            "name": "System Default (Auto / PipeWire / Pulse)",
            "is_dac": False,
            "type": "default"
        }
    ]

    card_names: Dict[int, str] = {}
    if os.path.exists("/proc/asound/cards"):
        try:
            with open("/proc/asound/cards", "r", encoding="utf-8", errors="replace") as f:
                for line in f:
                    m = re.match(r'\s*(\d+)\s+\[([^\]]+)\]:\s+(.*)', line)
                    if m:
                        card_num = int(m.group(1))
                        desc = m.group(3).strip()
                        card_names[card_num] = desc
        except Exception:
            pass

    dac_found = False
    if os.path.exists("/proc/asound/pcm"):
        try:
            with open("/proc/asound/pcm", "r", encoding="utf-8", errors="replace") as f:
                for line in f:
                    if "playback" in line:
                        parts = line.split(":")
                        if len(parts) >= 2:
                            card_dev = parts[0].strip()
                            dev_name = parts[1].strip()
                            cd = card_dev.split("-")
                            if len(cd) == 2:
                                try:
                                    c_num = int(cd[0])
                                    d_num = int(cd[1])
                                    card_desc = card_names.get(c_num, f"Card {c_num}")
                                    is_dac = any(k in card_desc.lower() or k in dev_name.lower() for k in [
                                        "dac", "usb-audio", "usb audio", "hifi", "dragonfly", "topping", "fiio", "schiit", "ifi", "chord"
                                    ])
                                    if is_dac:
                                        dac_found = True
                                        prefix = "[DAC]"
                                    else:
                                        prefix = "[ALSA]"
                                    devices.append({
                                        "device": f"hw:{c_num},{d_num}",
                                        "name": f"{prefix} {dev_name} ({card_desc})",
                                        "is_dac": is_dac,
                                        "type": "alsa"
                                    })
                                except ValueError:
                                    pass
        except Exception:
            pass

    if not dac_found:
        devices.append({
            "device": "none",
            "name": "DAC: ไม่มี (ไม่พบ DAC ภายนอก)",
            "is_dac": False,
            "type": "none"
        })

    return devices


def _probe_audio_stream(file_path: str) -> Dict[str, Any]:
    """
    Probes sample_rate, channels, bit_depth, and duration for an audio file.
    Uses pure-Python FLAC parsing first (instant), falling back to ffprobe.
    """
    info = {"sample_rate": 44100, "channels": 2, "bit_depth": 16, "duration": 0.0}
    flac_meta = parse_flac_metadata(file_path)
    if flac_meta and flac_meta.get("sample_rate", 0) > 0:
        info["sample_rate"] = int(flac_meta["sample_rate"])
        info["channels"] = int(flac_meta.get("channels", 2))
        info["bit_depth"] = int(flac_meta.get("bit_depth", 16))
        info["duration"] = float(flac_meta.get("duration", 0.0))
        if info["duration"] > 0:
            return info

    ffprobe = shutil.which("ffprobe")
    if ffprobe:
        try:
            proc = subprocess.run(
                [
                    ffprobe, "-v", "quiet",
                    "-print_format", "json",
                    "-show_format", "-show_streams",
                    "-select_streams", "a:0",
                    file_path,
                ],
                capture_output=True,
                text=True,
                timeout=3.0,
            )
            if proc.returncode == 0 and proc.stdout:
                data = json.loads(proc.stdout)
                streams = data.get("streams") or []
                if streams:
                    st = streams[0]
                    if st.get("sample_rate"):
                        info["sample_rate"] = int(st["sample_rate"])
                    if st.get("channels"):
                        info["channels"] = int(st["channels"])
                    if st.get("bits_per_raw_sample"):
                        info["bit_depth"] = int(st["bits_per_raw_sample"])
                    elif st.get("bits_per_sample"):
                        bps = int(st["bits_per_sample"])
                        if bps > 0:
                            info["bit_depth"] = bps
                    if st.get("duration"):
                        info["duration"] = float(st["duration"])
                fmt = data.get("format") or {}
                if info["duration"] <= 0 and fmt.get("duration"):
                    info["duration"] = float(fmt["duration"])
        except Exception:
            pass
    return info


class AudioEngine:
    """
    Lossless Audio Engine built on GStreamer with automatic FFmpeg decoder fallback.
    - Uses native GStreamer `playbin` when GStreamer decoders (`flacdec`/`avdec_flac`)
      are installed, or automatically decodes via `ffmpeg -> appsrc` when they are absent.
    - Single-stage software volume element for consistent attenuation across all sinks.
    - Hybrid 10-band Graphic Equalizer: uses native GStreamer `equalizer-10bands` when
      available, or seamlessly falls back to the built-in NumPy FFT Overlap-Add EQ DSP.
    """

    def __init__(self, output_mode: str = "auto", alsa_device: str = "default"):
        self.output_mode = output_mode
        self.alsa_device = alsa_device
        self._current_file: Optional[str] = None
        self._on_eos_callback: Optional[Callable[[], None]] = None
        self._on_state_change_callback: Optional[Callable[[str], None]] = None
        self._on_output_fallback_callback: Optional[Callable[[str, str], None]] = None
        self._on_duration_changed_callback: Optional[Callable[[float], None]] = None
        self._on_error_callback: Optional[Callable[[str], None]] = None
        self._is_playing: bool = False
        self._is_paused: bool = False
        self._volume: float = 1.0

        # Backend detection
        has_gst_flac = bool(
            Gst.ElementFactory.find("flacdec") or Gst.ElementFactory.find("avdec_flac")
        )
        has_ffmpeg = bool(shutil.which("ffmpeg"))
        self.decoder_backend: str = "gstreamer" if has_gst_flac or not has_ffmpeg else "ffmpeg"

        # Hybrid 10-band EQ state
        self._eq_dsp = EqualizerDSP()
        self._eq_element: Optional[Gst.Element] = None
        self._eq_preamp_element: Optional[Gst.Element] = None
        self.eq_backend: str = (
            "gstreamer" if Gst.ElementFactory.find("equalizer-10bands") is not None else "numpy"
        )

        # FFmpeg feeder state
        self._appsrc: Optional[Gst.Element] = None
        self._ffmpeg_proc: Optional[subprocess.Popen] = None
        self._feeder_thread: Optional[threading.Thread] = None
        self._feed_lock = threading.Lock()
        self._feed_gen: int = 0
        self._seek_offset_sec: float = 0.0
        self._ffmpeg_duration: float = 0.0
        self._stream_sample_rate: int = 44100
        self._stream_channels: int = 2
        self._stream_bit_depth: int = 16

        self._volume_element: Optional[Gst.Element] = None
        self._pipeline: Optional[Gst.Element] = None
        self._create_pipeline()

    def _create_raw_sink(self) -> Gst.Element:
        if self.output_mode == "alsa":
            candidates = ["alsasink", "pipewiresink", "autoaudiosink", "pulsesink", "fakesink"]
        else:
            candidates = ["autoaudiosink", "pipewiresink", "pulsesink", "alsasink", "fakesink"]

        for factory_name in candidates:
            sink = Gst.ElementFactory.make(factory_name, "raw_audio_sink")
            if sink is not None:
                if factory_name == "alsasink":
                    if self.alsa_device:
                        sink.set_property("device", self.alsa_device)
                    if hasattr(sink.props, "slave_method"):
                        sink.set_property("slave-method", 2)
                return sink
        raise RuntimeError("No GStreamer audio sink available")

    def _on_eq_buffer_probe(self, pad: Gst.Pad, info: Gst.PadProbeInfo) -> Gst.PadProbeReturn:
        if self._eq_dsp.is_bypass():
            return Gst.PadProbeReturn.OK

        buf = info.get_buffer()
        if buf is None:
            return Gst.PadProbeReturn.OK

        caps = pad.get_current_caps()
        if caps is None or caps.get_size() == 0:
            return Gst.PadProbeReturn.OK

        struct = caps.get_structure(0)
        ok_rate, sample_rate = struct.get_int("rate")
        ok_ch, channels = struct.get_int("channels")
        if not ok_rate or not ok_ch or sample_rate <= 0 or channels <= 0:
            return Gst.PadProbeReturn.OK

        if not buf.is_writable():
            return Gst.PadProbeReturn.OK

        success, map_info = buf.map(Gst.MapFlags.READ | Gst.MapFlags.WRITE)
        if not success:
            return Gst.PadProbeReturn.OK
        try:
            samples = np.frombuffer(map_info.data, dtype=np.float32)
            if samples.size > 0:
                processed = self._eq_dsp.process_interleaved_f32(samples, sample_rate, channels)
                if processed is not samples:
                    np.copyto(samples, processed)
        except Exception:
            pass
        finally:
            buf.unmap(map_info)

        return Gst.PadProbeReturn.OK

    def _apply_gst_eq_properties(self) -> None:
        if self.eq_backend != "gstreamer":
            return
        state = self._eq_dsp.get_state()
        enabled = state["enabled"]
        if self._eq_preamp_element is not None:
            preamp_lin = (10.0 ** (state["preamp_db"] / 20.0)) if enabled else 1.0
            self._eq_preamp_element.set_property("volume", float(preamp_lin))
        if self._eq_element is not None:
            for idx, gain in enumerate(state["bands"]):
                self._eq_element.set_property(f"band{idx}", float(gain) if enabled else 0.0)

    def _create_sink_bin(self) -> Gst.Element:
        bin_elem = Gst.Bin.new("audio_sink_bin")

        conv_in = Gst.ElementFactory.make("audioconvert", "sink_conv_in")
        vol = Gst.ElementFactory.make("volume", "audio_volume")
        self._volume_element = vol
        if vol:
            vol.set_property("volume", self._volume)

        raw_sink = self._create_raw_sink()
        self._eq_element = None
        self._eq_preamp_element = None

        if self.eq_backend == "gstreamer":
            preamp = Gst.ElementFactory.make("volume", "eq_preamp")
            eq = Gst.ElementFactory.make("equalizer-10bands", "audio_eq")
            self._eq_preamp_element = preamp
            self._eq_element = eq
            self._apply_gst_eq_properties()

            for el in (conv_in, preamp, eq, vol, raw_sink):
                bin_elem.add(el)
            conv_in.link(preamp)
            preamp.link(eq)
            eq.link(vol)
            vol.link(raw_sink)
        elif self.decoder_backend == "gstreamer":
            capsfilter = Gst.ElementFactory.make("capsfilter", "eq_caps")
            if capsfilter is not None:
                capsfilter.set_property("caps", Gst.Caps.from_string("audio/x-raw,format=F32LE"))
            identity = Gst.ElementFactory.make("identity", "eq_dsp_node")
            conv_out = Gst.ElementFactory.make("audioconvert", "sink_conv_out")

            if capsfilter is not None and identity is not None and conv_out is not None:
                src_pad = identity.get_static_pad("src")
                if src_pad is not None:
                    src_pad.add_probe(Gst.PadProbeType.BUFFER, self._on_eq_buffer_probe)
                for el in (conv_in, capsfilter, identity, conv_out, vol, raw_sink):
                    bin_elem.add(el)
                conv_in.link(capsfilter)
                capsfilter.link(identity)
                identity.link(conv_out)
                conv_out.link(vol)
                vol.link(raw_sink)
            else:
                for el in (conv_in, vol, raw_sink):
                    bin_elem.add(el)
                conv_in.link(vol)
                vol.link(raw_sink)
        else:
            # FFmpeg backend applies NumPy EQ directly in the feeder thread
            for el in (conv_in, vol, raw_sink):
                bin_elem.add(el)
            conv_in.link(vol)
            vol.link(raw_sink)

        pad = conv_in.get_static_pad("sink")
        ghost_pad = Gst.GhostPad.new("sink", pad)
        bin_elem.add_pad(ghost_pad)
        return bin_elem

    def _create_pipeline(self) -> None:
        self._stop_ffmpeg_feeder()
        if self._pipeline is not None:
            self._pipeline.set_state(Gst.State.NULL)
            self._pipeline = None
        self._appsrc = None

        audio_sink_bin = self._create_sink_bin()

        if self.decoder_backend == "gstreamer":
            self._pipeline = Gst.ElementFactory.make("playbin", "monoflac_playbin")
            if self._pipeline is None:
                raise RuntimeError("Failed to create GStreamer playbin element")
            GST_PLAY_FLAG_AUDIO = 0x02
            self._pipeline.set_property("flags", GST_PLAY_FLAG_AUDIO)
            self._pipeline.set_property("audio-sink", audio_sink_bin)
            self._pipeline.set_property("volume", 1.0)
        else:
            pipeline = Gst.Pipeline.new("monoflac_ffmpeg_pipeline")
            appsrc = Gst.ElementFactory.make("appsrc", "ffmpeg_src")
            if appsrc is None:
                raise RuntimeError("Failed to create GStreamer appsrc element")
            appsrc.set_property("format", Gst.Format.TIME)
            appsrc.set_property("stream-type", 0)  # GST_APP_STREAM_TYPE_STREAM
            appsrc.set_property("block", True)
            appsrc.set_property("max-bytes", 262144)  # ~150-350ms buffer for low-latency EQ
            self._appsrc = appsrc

            pipeline.add(appsrc)
            pipeline.add(audio_sink_bin)
            appsrc.link(audio_sink_bin)
            self._pipeline = pipeline

        bus = self._pipeline.get_bus()
        bus.add_signal_watch()
        bus.connect("message::eos", self._on_bus_eos)
        bus.connect("message::error", self._on_bus_error)
        bus.connect("message::state-changed", self._on_bus_state_changed)
        bus.connect("message::async-done", self._on_bus_async_done)
        bus.connect("message::duration-changed", self._on_bus_async_done)

    def _stop_ffmpeg_feeder(self) -> None:
        with self._feed_lock:
            self._feed_gen += 1
            proc = self._ffmpeg_proc
            self._ffmpeg_proc = None
        if proc is not None:
            try:
                proc.terminate()
                proc.wait(timeout=0.3)
            except Exception:
                try:
                    proc.kill()
                except Exception:
                    pass

    def _start_ffmpeg_feeder(self, file_path: str, start_sec: float) -> None:
        self._stop_ffmpeg_feeder()
        sr = max(8000, self._stream_sample_rate)
        ch = max(1, self._stream_channels)
        self._seek_offset_sec = max(0.0, float(start_sec))

        if self._appsrc is not None:
            caps = Gst.Caps.from_string(
                f"audio/x-raw,format=F32LE,layout=interleaved,rate={sr},channels={ch}"
            )
            self._appsrc.set_property("caps", caps)

        with self._feed_lock:
            gen_id = self._feed_gen

        t = threading.Thread(
            target=self._ffmpeg_feeder_loop,
            args=(gen_id, file_path, self._seek_offset_sec, sr, ch),
            daemon=True,
        )
        self._feeder_thread = t
        t.start()

    def _ffmpeg_feeder_loop(
        self, gen_id: int, file_path: str, start_sec: float, sr: int, ch: int
    ) -> None:
        ffmpeg_bin = shutil.which("ffmpeg")
        if not ffmpeg_bin:
            return

        cmd = [ffmpeg_bin, "-v", "error"]
        if start_sec > 0.0:
            cmd += ["-ss", f"{start_sec:.3f}"]
        cmd += [
            "-i", file_path,
            "-vn",
            "-f", "f32le",
            "-acodec", "pcm_f32le",
            "-ar", str(sr),
            "-ac", str(ch),
            "pipe:1",
        ]

        try:
            proc = subprocess.Popen(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                bufsize=0,
            )
        except Exception as e:
            if self._on_error_callback:
                GLib.idle_add(self._on_error_callback, str(e))
            return

        with self._feed_lock:
            if gen_id != self._feed_gen:
                proc.terminate()
                return
            self._ffmpeg_proc = proc

        frames_per_chunk = 4096
        bytes_per_frame = ch * 4
        chunk_bytes = frames_per_chunk * bytes_per_frame
        frames_pushed = 0

        try:
            stdout = proc.stdout
            while stdout is not None:
                with self._feed_lock:
                    if gen_id != self._feed_gen:
                        break
                raw = stdout.read(chunk_bytes)
                if not raw:
                    break

                # Ensure whole-frame alignment
                rem = len(raw) % bytes_per_frame
                if rem:
                    raw = raw[:-rem]
                if not raw:
                    continue

                n_frames = len(raw) // bytes_per_frame

                # Apply NumPy 10-band EQ when enabled (true bypass when OFF)
                if self.eq_backend == "numpy" and not self._eq_dsp.is_bypass():
                    samples = np.frombuffer(raw, dtype=np.float32)
                    processed = self._eq_dsp.process_interleaved_f32(samples, sr, ch)
                    payload = processed.tobytes()
                else:
                    payload = raw

                buf = Gst.Buffer.new_wrapped(payload)
                buf.pts = int((frames_pushed * Gst.SECOND) // sr)
                buf.duration = int((n_frames * Gst.SECOND) // sr)
                frames_pushed += n_frames

                appsrc = self._appsrc
                if appsrc is None:
                    break
                ret = appsrc.emit("push-buffer", buf)
                if ret != Gst.FlowReturn.OK:
                    break
        finally:
            try:
                if proc.stdout:
                    proc.stdout.close()
                proc.wait(timeout=0.3)
            except Exception:
                try:
                    proc.kill()
                except Exception:
                    pass

        with self._feed_lock:
            still_current = (gen_id == self._feed_gen)
            if self._ffmpeg_proc is proc:
                self._ffmpeg_proc = None

        if still_current and self._appsrc is not None:
            try:
                self._appsrc.emit("end-of-stream")
            except Exception:
                pass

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
            if self._on_output_fallback_callback:
                self._on_output_fallback_callback("auto", "default")
        elif self._on_error_callback:
            self._on_error_callback(str(err))

    def _on_bus_async_done(self, bus, msg) -> None:
        if self._on_duration_changed_callback:
            dur = self.get_duration()
            if dur > 0:
                self._on_duration_changed_callback(dur)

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

        if self.decoder_backend == "gstreamer":
            uri = Gst.filename_to_uri(abs_path)
            self._pipeline.set_property("uri", uri)
            self._pipeline.set_state(Gst.State.PAUSED)
        else:
            meta = _probe_audio_stream(abs_path)
            self._stream_sample_rate = meta["sample_rate"]
            self._stream_channels = meta["channels"]
            self._stream_bit_depth = meta["bit_depth"]
            self._ffmpeg_duration = meta["duration"]
            self._seek_offset_sec = 0.0
            self._pipeline.set_state(Gst.State.READY)
            self._start_ffmpeg_feeder(abs_path, 0.0)
            self._pipeline.set_state(Gst.State.PAUSED)
            if self._ffmpeg_duration > 0 and self._on_duration_changed_callback:
                self._on_duration_changed_callback(self._ffmpeg_duration)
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
        self._stop_ffmpeg_feeder()
        if self._pipeline:
            self._pipeline.set_state(Gst.State.READY)
            self._is_playing = False
            self._is_paused = False
        self._seek_offset_sec = 0.0

    def release_device(self) -> None:
        self._stop_ffmpeg_feeder()
        if self._pipeline:
            self._pipeline.set_state(Gst.State.NULL)
            self._is_playing = False
            self._is_paused = False

    def seek(self, position_sec: float) -> bool:
        if not self._pipeline:
            return False
        target = max(0.0, float(position_sec))
        if self.decoder_backend == "gstreamer":
            pos_ns = int(target * Gst.SECOND)
            return self._pipeline.seek_simple(
                Gst.Format.TIME,
                Gst.SeekFlags.FLUSH | Gst.SeekFlags.KEY_UNIT,
                pos_ns
            )
        else:
            if not self._current_file:
                return False
            was_playing = self._is_playing
            self._stop_ffmpeg_feeder()
            self._pipeline.set_state(Gst.State.READY)
            self._start_ffmpeg_feeder(os.path.abspath(self._current_file), target)
            self._pipeline.set_state(Gst.State.PLAYING if was_playing else Gst.State.PAUSED)
            return True

    def get_position(self) -> float:
        if not self._pipeline:
            return 0.0
        success, pos_ns = self._pipeline.query_position(Gst.Format.TIME)
        if success and pos_ns >= 0:
            if self.decoder_backend == "ffmpeg":
                return self._seek_offset_sec + (pos_ns / Gst.SECOND)
            return pos_ns / Gst.SECOND
        return self._seek_offset_sec if self.decoder_backend == "ffmpeg" else 0.0

    def get_duration(self) -> float:
        if not self._pipeline:
            return 0.0
        if self.decoder_backend == "ffmpeg":
            return self._ffmpeg_duration
        success, dur_ns = self._pipeline.query_duration(Gst.Format.TIME)
        if success and dur_ns >= 0:
            return dur_ns / Gst.SECOND
        return 0.0

    def set_volume(self, volume: float) -> None:
        self._volume = max(0.0, min(1.0, float(volume)))
        if self._volume_element:
            self._volume_element.set_property("volume", self._volume)

    def get_volume(self) -> float:
        return self._volume

    # --- Equalizer Public API ---

    def set_eq_enabled(self, enabled: bool) -> None:
        self._eq_dsp.set_enabled(enabled)
        self._apply_gst_eq_properties()

    def set_eq_preamp(self, preamp_db: float) -> None:
        self._eq_dsp.set_preamp(preamp_db)
        self._apply_gst_eq_properties()

    def set_eq_band(self, band_index: int, gain_db: float) -> None:
        self._eq_dsp.set_band_gain(band_index, gain_db)
        self._apply_gst_eq_properties()

    def set_eq_bands(self, gains_db: List[float]) -> None:
        self._eq_dsp.set_bands(gains_db)
        self._apply_gst_eq_properties()

    def reset_eq(self) -> None:
        self._eq_dsp.reset()
        self._apply_gst_eq_properties()

    def get_eq_state(self) -> Dict[str, Any]:
        return self._eq_dsp.get_state()

    def get_audio_format(self) -> Dict[str, Any]:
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
                return result
        except Exception:
            pass

        meta = _probe_audio_stream(self._current_file)
        if meta:
            result["sample_rate"] = int(meta.get("sample_rate", 0))
            result["channels"] = int(meta.get("channels", 2))
            result["bit_depth"] = int(meta.get("bit_depth", 16))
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

    def set_on_output_fallback(self, callback: Callable[[str, str], None]) -> None:
        self._on_output_fallback_callback = callback

    def set_on_duration_changed(self, callback: Callable[[float], None]) -> None:
        self._on_duration_changed_callback = callback

    def set_on_error(self, callback: Callable[[str], None]) -> None:
        self._on_error_callback = callback
