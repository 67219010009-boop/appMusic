from typing import Callable, List, Optional
import gi

gi.require_version('Gtk', '3.0')
from gi.repository import Gtk

from monoflac.core.equalizer import (
    EQ_BAND_LABELS,
    EQ_MIN_DB,
    EQ_MAX_DB,
    EQ_PRESETS,
)


class EQPanel(Gtk.Box):
    """
    Compact, collapsible 10-band Graphic Equalizer drawer styled after Audacious.
    Includes Preamp, 10 frequency bands (31Hz-16kHz), ON/OFF bypass toggle,
    built-in presets, and Reset button.
    """

    def __init__(
        self,
        on_enabled_changed: Optional[Callable[[bool], None]] = None,
        on_band_changed: Optional[Callable[[int, float], None]] = None,
        on_preamp_changed: Optional[Callable[[float], None]] = None,
        on_reset: Optional[Callable[[], None]] = None,
        backend_label: str = "DSP",
    ) -> None:
        super().__init__(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        self.get_style_context().add_class("eq-panel")

        self._on_enabled_changed = on_enabled_changed
        self._on_band_changed = on_band_changed
        self._on_preamp_changed = on_preamp_changed
        self._on_reset = on_reset
        self._syncing: bool = False
        self._enabled: bool = False
        self._preset_name: str = "Flat"

        # Header controls row
        header = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)

        self.btn_enable = Gtk.Button(label="EQ: OFF")
        self.btn_enable.set_tooltip_text("Toggle Equalizer On/Off (Off = Bit-Perfect Bypass)")
        self.btn_enable.connect("clicked", self._on_enable_clicked)
        header.pack_start(self.btn_enable, False, False, 0)

        lbl_preset = Gtk.Label(label="Preset:")
        lbl_preset.get_style_context().add_class("dim-label")
        header.pack_start(lbl_preset, False, False, 0)

        self.preset_combo = Gtk.ComboBoxText()
        self._preset_names: List[str] = list(EQ_PRESETS.keys()) + ["Custom"]
        for name in self._preset_names:
            self.preset_combo.append_text(name)
        self.preset_combo.set_active(0)
        self.preset_combo.connect("changed", self._on_preset_changed)
        header.pack_start(self.preset_combo, False, False, 0)

        self.btn_reset = Gtk.Button(label="Reset")
        self.btn_reset.set_tooltip_text("Reset all EQ bands and preamp to 0 dB")
        self.btn_reset.connect("clicked", self._on_reset_clicked)
        header.pack_start(self.btn_reset, False, False, 0)

        spacer = Gtk.Box()
        header.pack_start(spacer, True, True, 0)

        lbl_engine = Gtk.Label(label=f"10-Band EQ ({backend_label})")
        lbl_engine.get_style_context().add_class("eq-band-label")
        header.pack_start(lbl_engine, False, False, 0)

        self.pack_start(header, False, False, 0)

        # Sliders row: Preamp | 10 frequency bands
        sliders_row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
        sliders_row.set_homogeneous(False)

        # Preamp column
        preamp_col, self.preamp_scale, self.lbl_preamp_db = self._create_slider_column(
            "Pre", self._handle_preamp_slider
        )
        sliders_row.pack_start(preamp_col, False, False, 4)

        sep = Gtk.Separator(orientation=Gtk.Orientation.VERTICAL)
        sliders_row.pack_start(sep, False, False, 4)

        # 10 frequency band columns
        self.band_scales: List[Gtk.Scale] = []
        self.band_db_labels: List[Gtk.Label] = []
        for idx, band_lbl in enumerate(EQ_BAND_LABELS):
            col, scale, db_lbl = self._create_slider_column(
                band_lbl, lambda s, i=idx: self._handle_band_slider(i, s)
            )
            self.band_scales.append(scale)
            self.band_db_labels.append(db_lbl)
            sliders_row.pack_start(col, True, True, 0)

        self.pack_start(sliders_row, False, False, 0)

    def _create_slider_column(
        self, title: str, on_value_changed: Callable[[Gtk.Scale], None]
    ):
        col = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2)

        db_lbl = Gtk.Label(label="0.0")
        db_lbl.get_style_context().add_class("eq-db-label")
        col.pack_start(db_lbl, False, False, 0)

        scale = Gtk.Scale.new_with_range(Gtk.Orientation.VERTICAL, EQ_MIN_DB, EQ_MAX_DB, 0.5)
        scale.set_inverted(True)  # +12 dB at top, -12 dB at bottom
        scale.set_draw_value(False)
        scale.set_value(0.0)
        scale.set_size_request(28, 96)
        scale.connect("value-changed", on_value_changed)
        col.pack_start(scale, True, True, 0)

        freq_lbl = Gtk.Label(label=title)
        freq_lbl.get_style_context().add_class("eq-band-label")
        col.pack_start(freq_lbl, False, False, 0)

        return col, scale, db_lbl

    def _format_db(self, val: float) -> str:
        if abs(val) < 0.05:
            return "0.0"
        return f"{val:+.1f}"

    def _update_enable_button_style(self) -> None:
        ctx = self.btn_enable.get_style_context()
        if self._enabled:
            self.btn_enable.set_label("EQ: ON")
            ctx.add_class("toggle-active")
        else:
            self.btn_enable.set_label("EQ: OFF")
            ctx.remove_class("toggle-active")

    def _on_enable_clicked(self, btn: Gtk.Button) -> None:
        self._enabled = not self._enabled
        self._update_enable_button_style()
        if self._on_enabled_changed:
            self._on_enabled_changed(self._enabled)

    def _handle_preamp_slider(self, scale: Gtk.Scale) -> None:
        val = round(scale.get_value(), 1)
        self.lbl_preamp_db.set_text(self._format_db(val))
        if self._syncing:
            return
        if self._on_preamp_changed:
            self._on_preamp_changed(val)

    def _handle_band_slider(self, index: int, scale: Gtk.Scale) -> None:
        val = round(scale.get_value(), 1)
        self.band_db_labels[index].set_text(self._format_db(val))
        if self._syncing:
            return
        self._select_preset_label("Custom")
        if self._on_band_changed:
            self._on_band_changed(index, val)

    def _select_preset_label(self, name: str) -> None:
        if name in self._preset_names:
            self._preset_name = name
            prev = self._syncing
            self._syncing = True
            try:
                self.preset_combo.set_active(self._preset_names.index(name))
            finally:
                self._syncing = prev

    def _on_preset_changed(self, combo: Gtk.ComboBoxText) -> None:
        if self._syncing:
            return
        name = combo.get_active_text()
        if not name or name not in EQ_PRESETS:
            return
        self._preset_name = name
        gains = EQ_PRESETS[name]
        self._syncing = True
        try:
            for idx, g in enumerate(gains):
                self.band_scales[idx].set_value(g)
                self.band_db_labels[idx].set_text(self._format_db(g))
        finally:
            self._syncing = False
        if self._on_band_changed:
            for idx, g in enumerate(gains):
                self._on_band_changed(idx, g)

    def _on_reset_clicked(self, btn: Gtk.Button) -> None:
        self._syncing = True
        try:
            self.preamp_scale.set_value(0.0)
            self.lbl_preamp_db.set_text("0.0")
            for idx, sc in enumerate(self.band_scales):
                sc.set_value(0.0)
                self.band_db_labels[idx].set_text("0.0")
            self._select_preset_label("Flat")
        finally:
            self._syncing = False
        if self._on_reset:
            self._on_reset()

    def set_state(
        self,
        enabled: bool,
        preamp_db: float,
        bands: List[float],
        preset_name: str = "Custom",
    ) -> None:
        self._syncing = True
        try:
            self._enabled = bool(enabled)
            self._update_enable_button_style()
            self.preamp_scale.set_value(preamp_db)
            self.lbl_preamp_db.set_text(self._format_db(preamp_db))
            for idx in range(min(len(bands), len(self.band_scales))):
                self.band_scales[idx].set_value(bands[idx])
                self.band_db_labels[idx].set_text(self._format_db(bands[idx]))
            self._select_preset_label(preset_name if preset_name in self._preset_names else "Custom")
        finally:
            self._syncing = False

    def get_preset_name(self) -> str:
        return self._preset_name
