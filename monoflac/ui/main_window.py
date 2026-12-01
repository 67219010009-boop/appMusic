import os
import random
from typing import Optional, List, Dict, Any
import json
import gi

gi.require_version('Gtk', '3.0')
gi.require_version('GdkPixbuf', '2.0')
from gi.repository import Gtk, Gdk, GLib, Pango, GdkPixbuf

from monoflac.core.audio_engine import AudioEngine, get_available_audio_devices
from monoflac.core.equalizer import EQ_BAND_FREQS
from monoflac.core.mpris import MPRISService
from monoflac.core.playlist_manager import PlaylistManager, TrackInfo
from monoflac.core.lyrics_parser import load_lyrics_for_file
from monoflac.ui.playlist_view import PlaylistView, format_seconds
from monoflac.ui.lyrics_view import LyricsView
from monoflac.ui.eq_panel import EQPanel
from monoflac.ui.theme import apply_monochrome_theme
from monoflac.ui.icons import get_icon_pixbuf


class MainWindow(Gtk.Window):
    """
    Main Application Window for MonoFLAC (Desktop Edition).
    Flat Audacious-style monochrome interface with collapsible 10-band EQ,
    collapsible synced lyrics, hardware media keys + MPRIS2, and direct DAC routing.
    """
    _default_settings_path: Optional[str] = None

    def _get_settings_path(self) -> str:
        if getattr(self, "_settings_path", None):
            return self._settings_path
        if MainWindow._default_settings_path:
            return MainWindow._default_settings_path

        candidate_dirs = [
            os.path.expanduser("~/.config/monoflac"),
            os.path.join(os.getcwd(), ".monoflac_data"),
            "/tmp/monoflac",
        ]
        chosen_dir = "/tmp"
        for d in candidate_dirs:
            try:
                os.makedirs(d, exist_ok=True)
                test_file = os.path.join(d, ".write_test")
                with open(test_file, "w") as f:
                    f.write("ok")
                os.remove(test_file)
                chosen_dir = d
                break
            except OSError:
                continue
        self._settings_path = os.path.join(chosen_dir, "settings.json")
        return self._settings_path

    def _load_settings(self) -> Dict[str, Any]:
        defaults: Dict[str, Any] = {
            "volume": 1.0,
            "eq_enabled": False,
            "eq_preamp": 0.0,
            "eq_bands": [0.0] * len(EQ_BAND_FREQS),
            "eq_preset": "Flat",
        }
        cfg_path = self._get_settings_path()
        try:
            if os.path.exists(cfg_path):
                with open(cfg_path, "r", encoding="utf-8") as f:
                    data = json.load(f)
                    if isinstance(data, dict):
                        defaults["volume"] = max(0.0, min(1.0, float(data.get("volume", 1.0))))
                        defaults["eq_enabled"] = bool(data.get("eq_enabled", False))
                        defaults["eq_preamp"] = float(data.get("eq_preamp", 0.0))
                        bands = data.get("eq_bands")
                        if isinstance(bands, list) and len(bands) == len(EQ_BAND_FREQS):
                            defaults["eq_bands"] = [float(b) for b in bands]
                        defaults["eq_preset"] = str(data.get("eq_preset", "Flat"))
        except Exception:
            pass
        return defaults

    def _save_settings(self) -> None:
        cfg_path = self._get_settings_path()
        try:
            os.makedirs(os.path.dirname(cfg_path), exist_ok=True)
            cur_data: Dict[str, Any] = {}
            if os.path.exists(cfg_path):
                try:
                    with open(cfg_path, "r", encoding="utf-8") as f:
                        cur_data = json.load(f)
                except Exception:
                    cur_data = {}

            if hasattr(self, "vol_scale"):
                cur_data["volume"] = round(self.vol_scale.get_value(), 4)
            eq_state = self.audio_engine.get_eq_state()
            cur_data["eq_enabled"] = eq_state["enabled"]
            cur_data["eq_preamp"] = round(eq_state["preamp_db"], 2)
            cur_data["eq_bands"] = [round(b, 2) for b in eq_state["bands"]]
            if hasattr(self, "eq_panel"):
                cur_data["eq_preset"] = self.eq_panel.get_preset_name()

            tmp_path = f"{cfg_path}.tmp.{os.getpid()}"
            with open(tmp_path, "w", encoding="utf-8") as f:
                json.dump(cur_data, f, indent=2)
            os.replace(tmp_path, cfg_path)
        except Exception:
            pass

    def _save_volume(self) -> None:
        """Persist current settings (volume + EQ) immediately."""
        self._save_settings()

    def _adjust_volume(self, delta: float) -> None:
        current = self.vol_scale.get_value()
        new_val = max(0.0, min(1.0, round(current + delta, 3)))
        self.vol_scale.set_value(new_val)

    def _toggle_mute(self) -> None:
        cur = self.vol_scale.get_value()
        if cur > 0.0:
            self._pre_mute_volume = cur
            self.vol_scale.set_value(0.0)
        else:
            restore = getattr(self, "_pre_mute_volume", 0.5)
            self.vol_scale.set_value(restore if restore > 0.0 else 0.5)

    def _setup_window_icon(self) -> None:
        base_dir = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        candidates = [
            os.path.join(base_dir, "monoflac.svg"),
            os.path.join(base_dir, "monoflac.png"),
            os.path.join(base_dir, "dist", "MonoFLAC.AppDir", "monoflac.svg"),
            "/usr/share/icons/hicolor/scalable/apps/monoflac.svg",
            "/usr/share/pixmaps/monoflac.png",
        ]
        for path in candidates:
            if os.path.isfile(path):
                try:
                    pixbuf = GdkPixbuf.Pixbuf.new_from_file_at_scale(path, 128, 128, True)
                    self.set_icon(pixbuf)
                    Gtk.Window.set_default_icon(pixbuf)
                    break
                except Exception:
                    pass

    def __init__(self, application: Optional[Gtk.Application] = None):
        self._settings_path: Optional[str] = None
        super().__init__(title="MonoFLAC")
        if application:
            self.set_application(application)

        # Compact Audacious-style default dimensions
        self.set_default_size(960, 620)
        self.set_position(Gtk.WindowPosition.CENTER)
        try:
            GLib.set_prgname("monoflac")
            GLib.set_application_name("MonoFLAC")
            self.set_wmclass("monoflac", "MonoFLAC")
        except Exception:
            pass
        self.get_style_context().add_class("monoflac-window")

        self._setup_window_icon()
        apply_monochrome_theme()

        # Core Components
        self.audio_engine = AudioEngine(output_mode="auto", alsa_device="default")
        self.playlist_manager = PlaylistManager()
        self.playing_playlist_name: str = self.playlist_manager.get_active_playlist_name()
        self.current_track_index: int = -1

        # Load persisted volume and EQ settings
        settings = self._load_settings()
        self._saved_volume: float = settings["volume"]
        self._saved_eq_preset: str = settings["eq_preset"]
        self._pre_mute_volume: float = self._saved_volume if self._saved_volume > 0 else 0.5
        self.audio_engine.set_volume(self._saved_volume)
        self.audio_engine.set_eq_preamp(settings["eq_preamp"])
        self.audio_engine.set_eq_bands(settings["eq_bands"])
        self.audio_engine.set_eq_enabled(settings["eq_enabled"])

        self.is_seeking: bool = False
        self._eq_visible: bool = False
        self._lyrics_visible: bool = False

        # Playback Modes: 0 = off, 1 = loop all, 2 = repeat one
        self.play_mode: int = 1
        self.shuffle_mode: bool = False
        self._clock_timer_id: Optional[int] = None

        self._build_ui()
        self.eq_panel.set_state(
            enabled=settings["eq_enabled"],
            preamp_db=settings["eq_preamp"],
            bands=settings["eq_bands"],
            preset_name=self._saved_eq_preset,
        )
        self._load_active_playlist_tracks()

        # Connect audio engine signals
        self.audio_engine.set_on_eos(self._on_audio_eos)
        self.audio_engine.set_on_state_change(self._on_audio_state_change)
        self.audio_engine.set_on_output_fallback(self._on_audio_output_fallback)
        self.audio_engine.set_on_duration_changed(self._on_audio_duration_changed)
        self.audio_engine.set_on_error(self._on_audio_error)

        # Global hardware media keys via MPRIS2
        self.mpris = MPRISService(
            on_play=self._mpris_play,
            on_pause=self._mpris_pause,
            on_play_pause=self.toggle_play_pause,
            on_stop=self.stop_playback,
            on_next=self.play_next,
            on_previous=self.play_previous,
            on_seek=self._seek_relative,
            on_raise=self.present,
            on_quit=self.close,
        )
        self.mpris.start()

        self.connect("destroy", self._on_window_destroy)
        self.connect("key-press-event", self._on_window_key_press)

    def _mpris_play(self) -> None:
        if not self.audio_engine.is_playing:
            self.toggle_play_pause()

    def _mpris_pause(self) -> None:
        if self.audio_engine.is_playing:
            self.toggle_play_pause()

    def _start_clock_timer(self) -> None:
        if self._clock_timer_id is None:
            self._clock_timer_id = GLib.timeout_add(100, self._on_clock_tick)

    def _stop_clock_timer(self) -> None:
        if self._clock_timer_id is not None:
            GLib.source_remove(self._clock_timer_id)
            self._clock_timer_id = None

    def _on_clock_tick(self) -> bool:
        if not self.audio_engine.is_playing:
            self._clock_timer_id = None
            return False
        if not self.is_seeking:
            pos = self.audio_engine.get_position()
            self.seek_scale.set_value(pos)
            self.lbl_elapsed.set_text(format_seconds(pos))
            self.lyrics_view.set_active_time(pos)

            # Update duration dynamically if track metadata didn't have it
            if self.seek_scale.get_adjustment().get_upper() <= 1.0:
                dur = self.audio_engine.get_duration()
                if dur > 1.0:
                    self._on_audio_duration_changed(dur)
        return True

    def _build_ui(self) -> None:
        main_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=0)
        self.add(main_box)

        # 1. Top Audacious-style Transport Toolbar
        top_bar = self._create_top_bar()
        main_box.pack_start(top_bar, False, False, 0)

        # 2. Playlist Tab Strip & Compact Actions
        tab_bar = self._create_tab_bar()
        main_box.pack_start(tab_bar, False, False, 0)

        # 3. Center Area: Playlist (full width) + Optional Collapsible Lyrics
        self.paned = Gtk.Paned(orientation=Gtk.Orientation.HORIZONTAL)
        self.paned.set_position(660)

        self.playlist_view = PlaylistView(
            on_track_activated=self._on_track_activated,
            on_files_dropped=self._on_files_dropped,
            on_remove_track=self._on_remove_track,
            on_tracks_reordered=self._on_tracks_reordered,
        )
        self.paned.pack1(self.playlist_view, resize=True, shrink=False)

        self.lyrics_card = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=0)
        self.lyrics_card.get_style_context().add_class("panel-card")
        lyrics_title = Gtk.Label(label="LYRICS")
        lyrics_title.set_xalign(0.0)
        lyrics_title.get_style_context().add_class("section-title")
        self.lyrics_card.pack_start(lyrics_title, False, False, 0)

        self.lyrics_view = LyricsView(on_line_clicked=self._on_lyric_line_clicked)
        self.lyrics_card.pack_start(self.lyrics_view, True, True, 0)
        self.lyrics_card.set_no_show_all(True)
        self.lyrics_card.hide()
        self.paned.pack2(self.lyrics_card, resize=False, shrink=False)

        main_box.pack_start(self.paned, True, True, 0)

        # 4. Collapsible 10-Band EQ Drawer (hidden by default)
        backend_lbl = "GST" if self.audio_engine.eq_backend == "gstreamer" else "DSP"
        self.eq_panel = EQPanel(
            on_enabled_changed=self._on_eq_enabled_changed,
            on_band_changed=self._on_eq_band_changed,
            on_preamp_changed=self._on_eq_preamp_changed,
            on_reset=self._on_eq_reset,
            backend_label=backend_lbl,
        )
        self.eq_panel.set_no_show_all(True)
        self.eq_panel.hide()
        main_box.pack_start(self.eq_panel, False, False, 0)

        # 5. Clean Bottom Status Bar
        status_bar = self._create_status_bar()
        main_box.pack_start(status_bar, False, False, 0)

    def _create_top_bar(self) -> Gtk.Box:
        bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
        bar.get_style_context().add_class("top-bar-deck")

        # Transport controls
        self.btn_prev = Gtk.Button(label="|<")
        self.btn_prev.set_tooltip_text("Previous track (or restart if > 5s)")
        self.btn_prev.connect("clicked", lambda b: self.play_previous())
        bar.pack_start(self.btn_prev, False, False, 0)

        self.btn_play_pause = Gtk.Button(label="▶")
        self.btn_play_pause.set_tooltip_text("Play / Pause (Space)")
        self.btn_play_pause.get_style_context().add_class("play-pause-btn")
        self.btn_play_pause.connect("clicked", lambda b: self.toggle_play_pause())
        bar.pack_start(self.btn_play_pause, False, False, 0)

        self.btn_stop = Gtk.Button(label="■")
        self.btn_stop.set_tooltip_text("Stop")
        self.btn_stop.connect("clicked", lambda b: self.stop_playback())
        bar.pack_start(self.btn_stop, False, False, 0)

        self.btn_next = Gtk.Button(label=">|")
        self.btn_next.set_tooltip_text("Next track")
        self.btn_next.connect("clicked", lambda b: self.play_next())
        bar.pack_start(self.btn_next, False, False, 0)

        # Inline seek bar (Audacious style)
        self.lbl_elapsed = Gtk.Label(label="00:00")
        self.lbl_elapsed.get_style_context().add_class("time-label")
        self.lbl_elapsed.set_margin_start(6)
        bar.pack_start(self.lbl_elapsed, False, False, 0)

        self.seek_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0.0, 100.0, 1.0)
        self.seek_scale.set_draw_value(False)
        self.seek_scale.connect("button-press-event", self._on_seek_pressed)
        self.seek_scale.connect("button-release-event", self._on_seek_released)
        self.seek_scale.connect("value-changed", self._on_seek_value_changed)
        bar.pack_start(self.seek_scale, True, True, 0)

        self.lbl_total = Gtk.Label(label="00:00")
        self.lbl_total.get_style_context().add_class("time-label")
        self.lbl_total.set_margin_end(6)
        bar.pack_start(self.lbl_total, False, False, 0)

        # Compact Volume Controls
        self.lbl_vol = Gtk.Label(label="VOL")
        self.lbl_vol.get_style_context().add_class("vol-label")
        bar.pack_start(self.lbl_vol, False, False, 0)

        self.btn_vol_down = Gtk.Button(label="-")
        self.btn_vol_down.set_tooltip_text("Decrease volume")
        self.btn_vol_down.get_style_context().add_class("vol-btn")
        self.btn_vol_down.connect("clicked", lambda b: self._adjust_volume(-0.05))
        bar.pack_start(self.btn_vol_down, False, False, 0)

        self.vol_scale = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0.0, 1.0, 0.05)
        self.vol_scale.set_value(self._saved_volume)
        self.vol_scale.set_size_request(86, -1)
        self.vol_scale.set_draw_value(False)
        self.vol_scale.connect("value-changed", self._on_volume_changed)
        bar.pack_start(self.vol_scale, False, False, 0)

        self.btn_vol_up = Gtk.Button(label="+")
        self.btn_vol_up.set_tooltip_text("Increase volume")
        self.btn_vol_up.get_style_context().add_class("vol-btn")
        self.btn_vol_up.connect("clicked", lambda b: self._adjust_volume(0.05))
        bar.pack_start(self.btn_vol_up, False, False, 0)

        # EQ & Lyrics Drawer Toggles
        self.btn_eq_toggle = Gtk.Button(label="EQ")
        self.btn_eq_toggle.set_tooltip_text("Show / Hide 10-Band Equalizer")
        self.btn_eq_toggle.connect("clicked", self._on_toggle_eq_panel)
        bar.pack_start(self.btn_eq_toggle, False, False, 2)

        self.btn_lyrics_toggle = Gtk.Button(label="LRC")
        self.btn_lyrics_toggle.set_tooltip_text("Show / Hide Synced Lyrics")
        self.btn_lyrics_toggle.connect("clicked", self._on_toggle_lyrics_panel)
        bar.pack_start(self.btn_lyrics_toggle, False, False, 0)

        return bar

    def _create_tab_bar(self) -> Gtk.Box:
        bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=4)
        bar.get_style_context().add_class("tab-strip")

        # Audacious-style playlist tab strip
        self.playlist_tabs_box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=2)
        bar.pack_start(self.playlist_tabs_box, False, False, 0)

        btn_add_pl = Gtk.Button(label="+")
        btn_add_pl.set_tooltip_text("New playlist")
        btn_add_pl.connect("clicked", self._on_add_playlist_clicked)
        bar.pack_start(btn_add_pl, False, False, 0)

        btn_del_pl = Gtk.Button(label="-")
        btn_del_pl.set_tooltip_text("Delete current playlist")
        btn_del_pl.connect("clicked", self._on_delete_playlist_clicked)
        bar.pack_start(btn_del_pl, False, False, 0)

        self._refresh_playlist_tabs()

        spacer = Gtk.Box()
        bar.pack_start(spacer, True, True, 0)

        # Add Files & Add Folder
        self.btn_add_files = Gtk.Button(label="+ Files")
        self.btn_add_files.set_tooltip_text("Add audio files to playlist")
        self.btn_add_files.connect("clicked", self._on_add_files_clicked)
        bar.pack_start(self.btn_add_files, False, False, 0)

        self.btn_add_folder = Gtk.Button(label="+ Folder")
        self.btn_add_folder.set_tooltip_text("Add folder recursively to playlist")
        self.btn_add_folder.connect("clicked", self._on_add_folder_clicked)
        bar.pack_start(self.btn_add_folder, False, False, 0)

        # Play mode & Shuffle
        self.btn_play_mode = Gtk.Button()
        self.btn_play_mode.get_style_context().add_class("icon-btn")
        self.img_play_mode = Gtk.Image()
        self.btn_play_mode.set_image(self.img_play_mode)
        self.btn_play_mode.set_always_show_image(True)
        self.btn_play_mode.connect("clicked", self._on_cycle_play_mode)
        bar.pack_start(self.btn_play_mode, False, False, 0)

        self.btn_shuffle = Gtk.Button()
        self.btn_shuffle.get_style_context().add_class("icon-btn")
        self.img_shuffle = Gtk.Image()
        self.btn_shuffle.set_image(self.img_shuffle)
        self.btn_shuffle.set_always_show_image(True)
        self.btn_shuffle.connect("clicked", self._on_toggle_shuffle)
        bar.pack_start(self.btn_shuffle, False, False, 0)

        self._update_play_mode_ui()
        self._update_shuffle_ui()

        return bar

    def _create_status_bar(self) -> Gtk.Box:
        bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
        bar.get_style_context().add_class("status-bar")

        # Track Title — Artist
        self.lbl_now_playing = Gtk.Label(label="Ready")
        self.lbl_now_playing.set_xalign(0.0)
        self.lbl_now_playing.set_ellipsize(Pango.EllipsizeMode.END)
        self.lbl_now_playing.get_style_context().add_class("status-track")
        bar.pack_start(self.lbl_now_playing, True, True, 0)

        # Playlist track count
        self.lbl_track_count = Gtk.Label(label="0 tracks")
        self.lbl_track_count.get_style_context().add_class("status-meta")
        bar.pack_start(self.lbl_track_count, False, False, 0)

        # Clean technical spec (e.g. "24-bit / 96.0 kHz • 2854 kbps", no [HI-RES])
        self.lbl_audio_badge = Gtk.Label(label="")
        self.lbl_audio_badge.get_style_context().add_class("status-meta")
        bar.pack_start(self.lbl_audio_badge, False, False, 0)

        # Output / DAC selector
        self.btn_audio_device = Gtk.Button(label="OUT: Auto ▾")
        self.btn_audio_device.get_style_context().add_class("dac-btn")
        self.btn_audio_device.set_tooltip_text("Select Audio Output / DAC")
        self.btn_audio_device.connect("clicked", self._on_open_dac_menu)
        bar.pack_start(self.btn_audio_device, False, False, 0)

        return bar

    # --- Drawer Toggles & EQ Callbacks ---

    def _on_toggle_eq_panel(self, btn: Gtk.Button) -> None:
        self._eq_visible = not self._eq_visible
        ctx = self.btn_eq_toggle.get_style_context()
        if self._eq_visible:
            self.eq_panel.set_no_show_all(False)
            self.eq_panel.show_all()
            ctx.add_class("toggle-active")
        else:
            self.eq_panel.hide()
            ctx.remove_class("toggle-active")

    def _on_toggle_lyrics_panel(self, btn: Gtk.Button) -> None:
        self._lyrics_visible = not self._lyrics_visible
        ctx = self.btn_lyrics_toggle.get_style_context()
        if self._lyrics_visible:
            self.lyrics_card.set_no_show_all(False)
            self.lyrics_card.show_all()
            ctx.add_class("toggle-active")
        else:
            self.lyrics_card.hide()
            ctx.remove_class("toggle-active")

    def _on_eq_enabled_changed(self, enabled: bool) -> None:
        self.audio_engine.set_eq_enabled(enabled)
        self._save_settings()

    def _on_eq_band_changed(self, index: int, gain_db: float) -> None:
        self.audio_engine.set_eq_band(index, gain_db)
        self._save_settings()

    def _on_eq_preamp_changed(self, preamp_db: float) -> None:
        self.audio_engine.set_eq_preamp(preamp_db)
        self._save_settings()

    def _on_eq_reset(self) -> None:
        self.audio_engine.reset_eq()
        self._save_settings()

    # --- DAC / Output Menu ---

    def _on_open_dac_menu(self, btn: Gtk.Button) -> None:
        devices = get_available_audio_devices()
        menu = Gtk.Menu()

        default_devs = [d for d in devices if d.get("type") == "default"]
        dac_devs = [d for d in devices if d.get("is_dac")]
        alsa_devs = [d for d in devices if d.get("type") == "alsa" and not d.get("is_dac")]

        for dev in default_devs:
            item = Gtk.MenuItem(label=dev["name"])
            item.connect("activate", self._on_select_dac, dev)
            menu.append(item)

        menu.append(Gtk.SeparatorMenuItem())

        if dac_devs:
            for dev in dac_devs:
                item = Gtk.MenuItem(label=dev["name"])
                item.connect("activate", self._on_select_dac, dev)
                menu.append(item)
        else:
            item = Gtk.MenuItem(label="DAC: ไม่มี (ไม่พบ DAC ภายนอก)")
            item.set_sensitive(False)
            menu.append(item)

        if alsa_devs:
            menu.append(Gtk.SeparatorMenuItem())
            for dev in alsa_devs:
                item = Gtk.MenuItem(label=dev["name"])
                item.connect("activate", self._on_select_dac, dev)
                menu.append(item)

        menu.show_all()
        menu.popup_at_widget(btn, Gdk.Gravity.NORTH_WEST, Gdk.Gravity.SOUTH_WEST, Gtk.get_current_event())

    def _on_select_dac(self, item: Optional[Gtk.MenuItem], dev_info: Dict[str, Any]) -> None:
        dev_id = dev_info["device"]
        if dev_id == "default":
            self.audio_engine.set_output_mode("auto")
            short_name = "Auto"
        elif dev_info.get("is_dac"):
            self.audio_engine.set_output_mode("alsa", device=dev_id)
            short_name = f"DAC ({dev_id})"
        else:
            self.audio_engine.set_output_mode("alsa", device=dev_id)
            short_name = f"ALSA ({dev_id})"

        self.btn_audio_device.set_label(f"OUT: {short_name} ▾")

    def _on_audio_output_fallback(self, mode: str, device: str) -> None:
        self.btn_audio_device.set_label("OUT: Auto ▾")

    def _on_audio_error(self, message: str) -> None:
        self.lbl_now_playing.set_text(f"Audio error: {message}")

    def _on_audio_duration_changed(self, duration_sec: float) -> None:
        if duration_sec <= 0:
            return
        self.lbl_total.set_text(format_seconds(duration_sec))
        self.seek_scale.set_range(0.0, max(1.0, duration_sec))
        tracks = self.playlist_manager.get_tracks(self.playing_playlist_name)
        if 0 <= self.current_track_index < len(tracks):
            track = tracks[self.current_track_index]
            if track.duration <= 0:
                track.duration = duration_sec
                if track.bitrate <= 0 and track.file_size > 0:
                    track.bitrate = int(round((track.file_size * 8.0) / duration_sec))
                    self.lbl_audio_badge.set_text(track.format_badge())
                if self.playlist_manager.get_active_playlist_name() == self.playing_playlist_name:
                    self.playlist_view.update_track_duration(self.current_track_index, duration_sec)
            self.mpris.update_metadata(
                track.title,
                track.artist,
                track.album,
                duration_sec,
                f"/org/mpris/MediaPlayer2/monoflac/track/{self.current_track_index}",
            )

    # --- Playlist Tabs & Management ---

    def _refresh_playlist_tabs(self) -> None:
        for child in self.playlist_tabs_box.get_children():
            self.playlist_tabs_box.remove(child)
        names = self.playlist_manager.get_playlist_names()
        active = self.playlist_manager.get_active_playlist_name()
        for name in names:
            btn = Gtk.Button(label=name)
            ctx = btn.get_style_context()
            ctx.add_class("pl-tab")
            if name == active:
                ctx.add_class("pl-tab-active")
            btn.connect("clicked", self._on_playlist_tab_clicked, name)
            self.playlist_tabs_box.pack_start(btn, False, False, 0)
        self.playlist_tabs_box.show_all()

    def _on_playlist_tab_clicked(self, btn: Gtk.Button, name: str) -> None:
        if name in self.playlist_manager.get_playlist_names():
            self.playlist_manager.set_active_playlist(name)
            self._refresh_playlist_tabs()
            self._load_active_playlist_tracks()
            self.playlist_manager.save()

    def _update_track_count_label(self, count: int) -> None:
        suffix = "track" if count == 1 else "tracks"
        self.lbl_track_count.set_text(f"{count} {suffix}")

    def _load_active_playlist_tracks(self) -> None:
        tracks = self.playlist_manager.get_tracks()
        self.playlist_view.set_tracks(tracks)
        self._update_track_count_label(len(tracks))
        if self.playlist_manager.get_active_playlist_name() == self.playing_playlist_name:
            if 0 <= self.current_track_index < len(tracks):
                self.playlist_view.set_active_track_index(self.current_track_index)

    def _on_add_playlist_clicked(self, btn: Gtk.Button) -> None:
        dialog = Gtk.Dialog(
            title="New Playlist",
            parent=self,
            flags=Gtk.DialogFlags.MODAL,
            buttons=(Gtk.STOCK_CANCEL, Gtk.ResponseType.CANCEL, Gtk.STOCK_OK, Gtk.ResponseType.OK)
        )
        content_area = dialog.get_content_area()
        entry = Gtk.Entry()
        entry.set_placeholder_text("Playlist Name")
        entry.set_margin_start(12)
        entry.set_margin_end(12)
        entry.set_margin_top(12)
        entry.set_margin_bottom(12)
        entry.connect("activate", lambda e: dialog.response(Gtk.ResponseType.OK))
        content_area.add(entry)
        dialog.show_all()

        response = dialog.run()
        if response == Gtk.ResponseType.OK:
            name = entry.get_text().strip()
            if name and self.playlist_manager.create_playlist(name):
                self.playlist_manager.set_active_playlist(name)
                self._refresh_playlist_tabs()
                self._load_active_playlist_tracks()
                self.playlist_manager.save()
        dialog.destroy()

    def _on_delete_playlist_clicked(self, btn: Gtk.Button) -> None:
        current = self.playlist_manager.get_active_playlist_name()
        names = self.playlist_manager.get_playlist_names()
        if len(names) <= 1:
            return

        was_playing_deleted = (current == self.playing_playlist_name)
        if was_playing_deleted:
            self.stop_playback()
            self.current_track_index = -1

        self.playlist_manager.remove_playlist(current)
        if was_playing_deleted:
            self.playing_playlist_name = self.playlist_manager.get_active_playlist_name()

        self._refresh_playlist_tabs()
        self._load_active_playlist_tracks()
        self.playlist_manager.save()

    def _on_add_files_clicked(self, btn: Gtk.Button) -> None:
        dialog = Gtk.FileChooserDialog(
            title="Add Audio Files",
            parent=self,
            action=Gtk.FileChooserAction.OPEN,
            buttons=(Gtk.STOCK_CANCEL, Gtk.ResponseType.CANCEL, Gtk.STOCK_OPEN, Gtk.ResponseType.OK)
        )
        dialog.set_select_multiple(True)

        audio_filter = Gtk.FileFilter()
        audio_filter.set_name("Audio Files (*.flac, *.wav, *.ogg, *.mp3, *.m4a, *.opus)")
        for pat in ("*.flac", "*.FLAC", "*.wav", "*.WAV", "*.ogg", "*.oga", "*.mp3", "*.m4a", "*.opus"):
            audio_filter.add_pattern(pat)
        dialog.add_filter(audio_filter)

        all_filter = Gtk.FileFilter()
        all_filter.set_name("All Files")
        all_filter.add_pattern("*")
        dialog.add_filter(all_filter)

        response = dialog.run()
        if response == Gtk.ResponseType.OK:
            files = dialog.get_filenames()
            if files:
                active_pl = self.playlist_manager.get_active_playlist_name()
                self.playlist_manager.add_paths_to_playlist(active_pl, files)
                self._load_active_playlist_tracks()
                self.playlist_manager.save()
        dialog.destroy()

    def _on_add_folder_clicked(self, btn: Gtk.Button) -> None:
        dialog = Gtk.FileChooserDialog(
            title="Add Audio Folder",
            parent=self,
            action=Gtk.FileChooserAction.SELECT_FOLDER,
            buttons=(Gtk.STOCK_CANCEL, Gtk.ResponseType.CANCEL, Gtk.STOCK_OPEN, Gtk.ResponseType.OK)
        )
        dialog.set_select_multiple(True)

        response = dialog.run()
        if response == Gtk.ResponseType.OK:
            folders = dialog.get_filenames()
            if folders:
                active_pl = self.playlist_manager.get_active_playlist_name()
                self.playlist_manager.add_paths_to_playlist(active_pl, folders)
                self._load_active_playlist_tracks()
                self.playlist_manager.save()
        dialog.destroy()

    def _on_track_activated(self, index: int) -> None:
        active_pl = self.playlist_manager.get_active_playlist_name()
        self.play_track_at_index(index, playlist_name=active_pl)

    def _on_files_dropped(self, paths: List[str]) -> None:
        active_pl = self.playlist_manager.get_active_playlist_name()
        count = self.playlist_manager.add_paths_to_playlist(active_pl, paths)
        if count > 0:
            self._load_active_playlist_tracks()
            self.playlist_manager.save()
            if not self.audio_engine.is_playing and self.current_track_index == -1:
                tracks = self.playlist_manager.get_tracks()
                if tracks:
                    self.play_track_at_index(0, playlist_name=active_pl)

    def _on_remove_track(self, index: int) -> None:
        active_pl = self.playlist_manager.get_active_playlist_name()
        if active_pl == self.playing_playlist_name:
            if index < self.current_track_index:
                self.current_track_index -= 1
            elif index == self.current_track_index:
                self.stop_playback()
                self.current_track_index = -1

        self.playlist_manager.remove_track(active_pl, index)
        self._load_active_playlist_tracks()
        self.playlist_manager.save()

    # --- Playback Controls ---

    def play_track_at_index(self, index: int, playlist_name: Optional[str] = None) -> bool:
        target_pl = playlist_name if playlist_name is not None else self.playlist_manager.get_active_playlist_name()
        tracks = self.playlist_manager.get_tracks(target_pl)
        if not (0 <= index < len(tracks)):
            return False

        track = tracks[index]
        self.playing_playlist_name = target_pl
        self.current_track_index = index

        if self.playlist_manager.get_active_playlist_name() == self.playing_playlist_name:
            self.playlist_view.set_active_track_index(index)

        if not self.audio_engine.load(track.path):
            self.lbl_now_playing.set_text(f"Error loading: {os.path.basename(track.path)}")
            return False

        lyrics = load_lyrics_for_file(track.path)
        self.lyrics_view.set_lyrics(lyrics)

        dur = track.duration if track.duration > 0 else self.audio_engine.get_duration()
        self.lbl_total.set_text(format_seconds(dur))
        self.seek_scale.set_range(0.0, max(1.0, dur))
        self.seek_scale.set_value(0.0)
        self.lbl_elapsed.set_text("00:00")
        self.lbl_now_playing.set_text(f"{track.title} — {track.artist}")
        self.lbl_audio_badge.set_text(track.format_badge())

        self.audio_engine.play()
        self.btn_play_pause.set_label("||")
        self._start_clock_timer()

        self.mpris.update_metadata(
            track.title,
            track.artist,
            track.album,
            dur,
            f"/org/mpris/MediaPlayer2/monoflac/track/{index}",
        )
        self.mpris.update_playback_status("Playing")
        return True

    def toggle_play_pause(self) -> None:
        if self.audio_engine.is_playing:
            self.audio_engine.pause()
            self.btn_play_pause.set_label("▶")
            self._stop_clock_timer()
            self.mpris.update_playback_status("Paused")
        elif self.audio_engine.is_paused:
            self.audio_engine.play()
            self.btn_play_pause.set_label("||")
            self._start_clock_timer()
            self.mpris.update_playback_status("Playing")
        else:
            tracks = self.playlist_manager.get_tracks(self.playing_playlist_name)
            if not tracks:
                self.playing_playlist_name = self.playlist_manager.get_active_playlist_name()
                tracks = self.playlist_manager.get_tracks(self.playing_playlist_name)
            if tracks:
                target_idx = max(0, min(self.current_track_index, len(tracks) - 1))
                self.play_track_at_index(target_idx, playlist_name=self.playing_playlist_name)

    def stop_playback(self) -> None:
        self.audio_engine.stop()
        self._stop_clock_timer()
        self.btn_play_pause.set_label("▶")
        self.seek_scale.set_value(0.0)
        self.lbl_elapsed.set_text("00:00")
        self.lyrics_view.set_active_time(0.0)
        self.mpris.update_playback_status("Stopped")

    def play_next(self, from_eos: bool = False) -> None:
        tracks = self.playlist_manager.get_tracks(self.playing_playlist_name)
        if not tracks:
            return

        if from_eos and self.play_mode == 2:
            self.play_track_at_index(self.current_track_index, playlist_name=self.playing_playlist_name)
            return

        attempts = 0
        total_tracks = len(tracks)

        while attempts < total_tracks:
            if self.shuffle_mode and total_tracks > 1:
                next_idx = random.choice([i for i in range(total_tracks) if i != self.current_track_index])
            else:
                next_idx = self.current_track_index + 1
                if next_idx >= total_tracks:
                    if self.play_mode in (1, 2):
                        next_idx = 0
                    else:
                        self.stop_playback()
                        return

            if self.play_track_at_index(next_idx, playlist_name=self.playing_playlist_name):
                return
            else:
                self.current_track_index = next_idx
                attempts += 1

        self.stop_playback()

    def play_previous(self) -> None:
        tracks = self.playlist_manager.get_tracks(self.playing_playlist_name)
        if not tracks:
            return

        if self.audio_engine.get_position() > 5.0:
            self.audio_engine.seek(0.0)
            self.seek_scale.set_value(0.0)
            self.lbl_elapsed.set_text("00:00")
            self.lyrics_view.set_active_time(0.0)
        else:
            prev_idx = self.current_track_index - 1
            if prev_idx < 0:
                prev_idx = len(tracks) - 1
            self.play_track_at_index(prev_idx, playlist_name=self.playing_playlist_name)

    def _on_audio_eos(self) -> None:
        if self.play_mode == 2:
            self.audio_engine.seek(0.0)
            self.audio_engine.play()
            self.seek_scale.set_value(0.0)
            self.lbl_elapsed.set_text("00:00")
            self.lyrics_view.set_active_time(0.0)
            self._start_clock_timer()
            self.mpris.update_playback_status("Playing")
        else:
            self.play_next(from_eos=True)

    def _on_audio_state_change(self, state_str: str) -> None:
        if state_str == "playing":
            self.btn_play_pause.set_label("||")
            self._start_clock_timer()
            self.mpris.update_playback_status("Playing")
        elif state_str == "paused":
            self.btn_play_pause.set_label("▶")
            self._stop_clock_timer()
            self.mpris.update_playback_status("Paused")
        elif state_str in ("ready", "null"):
            self.btn_play_pause.set_label("▶")
            self._stop_clock_timer()
            self.mpris.update_playback_status("Stopped")

    def _seek_relative(self, delta_sec: float) -> None:
        max_dur = self.seek_scale.get_adjustment().get_upper()
        target = self.audio_engine.get_position() + delta_sec
        if max_dur > 1.0:
            target = min(max_dur, target)
        target = max(0.0, target)
        self.audio_engine.seek(target)
        self.seek_scale.set_value(target)
        self.lbl_elapsed.set_text(format_seconds(target))
        self.lyrics_view.set_active_time(target)

    def _on_seek_pressed(self, scale, event) -> bool:
        self.is_seeking = True
        return False

    def _on_seek_value_changed(self, scale: Gtk.Scale) -> None:
        if self.is_seeking:
            self.lbl_elapsed.set_text(format_seconds(scale.get_value()))

    def _on_seek_released(self, scale, event) -> bool:
        target_sec = self.seek_scale.get_value()
        self.audio_engine.seek(target_sec)
        self.lbl_elapsed.set_text(format_seconds(target_sec))
        self.lyrics_view.set_active_time(target_sec)
        self.is_seeking = False
        return False

    def _on_lyric_line_clicked(self, time_sec: float) -> None:
        self.audio_engine.seek(time_sec)
        self.seek_scale.set_value(time_sec)
        self.lbl_elapsed.set_text(format_seconds(time_sec))
        self.lyrics_view.set_active_time(time_sec)

    def _on_volume_changed(self, scale: Gtk.Scale) -> None:
        val = scale.get_value()
        self.audio_engine.set_volume(val)
        self._save_settings()

    def _on_toggle_shuffle(self, btn: Gtk.Button) -> None:
        self.shuffle_mode = not self.shuffle_mode
        self._update_shuffle_ui()

    def _on_cycle_play_mode(self, btn: Gtk.Button) -> None:
        self.play_mode = (self.play_mode % 3) + 1
        if self.play_mode > 2:
            self.play_mode = 0
        self._update_play_mode_ui()

    def _update_play_mode_ui(self) -> None:
        if not hasattr(self, "img_play_mode"):
            return
        ctx = self.btn_play_mode.get_style_context()
        if self.play_mode == 0:
            self.img_play_mode.set_from_pixbuf(get_icon_pixbuf("repeat_off", 16))
            self.btn_play_mode.set_tooltip_text("Repeat: Off")
            ctx.remove_class("icon-btn-active")
        elif self.play_mode == 1:
            self.img_play_mode.set_from_pixbuf(get_icon_pixbuf("repeat_all", 16))
            self.btn_play_mode.set_tooltip_text("Repeat: All (Loop Playlist)")
            ctx.add_class("icon-btn-active")
        elif self.play_mode == 2:
            self.img_play_mode.set_from_pixbuf(get_icon_pixbuf("repeat_one", 16))
            self.btn_play_mode.set_tooltip_text("Repeat: One (Current Track)")
            ctx.add_class("icon-btn-active")

    def _update_shuffle_ui(self) -> None:
        if not hasattr(self, "img_shuffle"):
            return
        ctx = self.btn_shuffle.get_style_context()
        if self.shuffle_mode:
            self.img_shuffle.set_from_pixbuf(get_icon_pixbuf("shuffle_on", 16))
            self.btn_shuffle.set_tooltip_text("Shuffle: On")
            ctx.add_class("icon-btn-active")
        else:
            self.img_shuffle.set_from_pixbuf(get_icon_pixbuf("shuffle_off", 16))
            self.btn_shuffle.set_tooltip_text("Shuffle: Off")
            ctx.remove_class("icon-btn-active")

    @property
    def btn_loop_all(self) -> Gtk.Button:
        return self.btn_play_mode

    @property
    def loop_all_enabled(self) -> bool:
        return self.play_mode == 1

    @loop_all_enabled.setter
    def loop_all_enabled(self, val: bool) -> None:
        if val:
            self.play_mode = 1
        elif self.play_mode == 1:
            self.play_mode = 0
        self._update_play_mode_ui()

    @property
    def repeat_one_enabled(self) -> bool:
        return self.play_mode == 2

    @repeat_one_enabled.setter
    def repeat_one_enabled(self, val: bool) -> None:
        if val:
            self.play_mode = 2
        elif self.play_mode == 2:
            self.play_mode = 0
        self._update_play_mode_ui()

    def _on_tracks_reordered(self, new_tracks: List[TrackInfo]) -> None:
        active_pl = self.playlist_manager.get_active_playlist_name()
        old_tracks = self.playlist_manager.get_tracks(active_pl)
        if self.playing_playlist_name == active_pl and 0 <= self.current_track_index < len(old_tracks):
            playing_track = old_tracks[self.current_track_index]
            self.current_track_index = next(
                (idx for idx, t in enumerate(new_tracks) if t is playing_track),
                self.current_track_index
            )
        self.playlist_manager.playlists[active_pl] = list(new_tracks)
        self.playlist_manager.save()

    def _on_track_reordered(self, new_order: List[int]) -> None:
        active_pl = self.playlist_manager.get_active_playlist_name()
        old_tracks = self.playlist_manager.get_tracks(active_pl)
        if not old_tracks:
            return
        valid_indices = [i for i in new_order if 0 <= i < len(old_tracks)]
        if len(valid_indices) == len(old_tracks):
            new_tracks = [old_tracks[i] for i in valid_indices]
            self._on_tracks_reordered(new_tracks)

    def _on_window_key_press(self, widget, event: Gdk.EventKey) -> bool:
        kv = event.keyval

        # Hardware keyboard media keys always work regardless of focused widget
        if kv in (Gdk.KEY_AudioPlay, Gdk.KEY_AudioPause):
            self.toggle_play_pause()
            return True
        elif kv == Gdk.KEY_AudioStop:
            self.stop_playback()
            return True
        elif kv == Gdk.KEY_AudioNext:
            self.play_next()
            return True
        elif kv == Gdk.KEY_AudioPrev:
            self.play_previous()
            return True
        elif kv == Gdk.KEY_AudioMute:
            self._toggle_mute()
            return True

        focused = self.get_focus()
        if isinstance(focused, (Gtk.Entry, Gtk.TextView, Gtk.ComboBox)):
            return False

        # Allow Up/Down navigation inside the playlist TreeView
        if isinstance(focused, Gtk.TreeView) and kv in (Gdk.KEY_Up, Gdk.KEY_Down):
            return False

        if kv == Gdk.KEY_space:
            self.toggle_play_pause()
            return True
        elif kv == Gdk.KEY_Left:
            self._seek_relative(-5.0)
            return True
        elif kv == Gdk.KEY_Right:
            self._seek_relative(5.0)
            return True
        elif kv == Gdk.KEY_Up:
            self._adjust_volume(0.05)
            return True
        elif kv == Gdk.KEY_Down:
            self._adjust_volume(-0.05)
            return True
        return False

    def _on_window_destroy(self, widget) -> None:
        self._stop_clock_timer()
        self.mpris.stop()
        self.audio_engine.release_device()
        self.playlist_manager.save()
        self._save_settings()
