# MonoFLAC Desktop Audacious UI, 10-Band Hybrid EQ & Media Keys Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Redesign MonoFLAC Desktop with a flat, uncluttered Audacious-style monochrome UI (no `[HI-RES]` badges), add a 10-band Hybrid EQ (GStreamer `equalizer-10bands` + NumPy biquad fallback), add hardware media key + MPRIS2 support, and fix playback/metadata/UI bugs.

**Architecture:** Modularize audio DSP (`monoflac/core/equalizer.py`), global media keys (`monoflac/core/mpris.py`), and the collapsible EQ widget (`monoflac/ui/eq_panel.py`) as independent units wired cleanly into `AudioEngine` and `MainWindow`. Pure-Python FLAC header parsing ensures accurate metadata and duration even when `mutagen` is absent.

**Tech Stack:** Python 3, PyGObject (GTK 3.0, GStreamer 1.0, Gio D-Bus), NumPy (for built-in 10-band biquad DSP fallback), `unittest`.

**Spec:** [2026-12-01-desktop-audacious-ui-eq-design.md](file:///home/arch-acer-aspirelite15/games/muhaha/docs/superpowers/specs/2026-12-01-desktop-audacious-ui-eq-design.md)

## Global Constraints
- Linux Desktop (`monoflac/`) only; do not modify `android-app/`.
- No `[HI-RES]` label anywhere in UI or `TrackInfo.format_badge()`.
- Zero emojis in UI labels/tooltips.
- Flat monochrome CSS (`#000000`, `#ffffff`, `transition-duration: 0s`, no gradients or drop-shadows).
- True bypass when EQ is disabled (`enabled=False`) so bit-perfect output is preserved.
- Must work out-of-the-box without `gst-plugins-good` or `mutagen` installed.

## Review Focus
- **Non-flat EQ with varying sample rates (44.1 kHz, 48 kHz, 96 kHz, 192 kHz) and mono/stereo channels**: `EqualizerDSP` must recompute biquad coefficients cleanly when sample rate changes and resize filter state when channel count changes without crashing.
- **Invalid/NaN/out-of-range EQ gains or audio buffers**: Clamp band/preamp gains to `[-12.0, +12.0]` dB and clamp output audio to `[-1.0, 1.0]` to prevent digital clipping or NaN blowup.
- **Keyboard focus inside `Gtk.TreeView` / `Gtk.Entry`**: Up/Down/Space must NOT hijack navigation or typing in inputs, while `XF86AudioNext/Prev/Play/Pause/Stop/Mute` work globally regardless of focused widget.
- **Missing `mutagen` on real/synthetic FLAC files**: Pure-Python FLAC parser must safely parse `STREAMINFO` + `VORBIS_COMMENT` and never raise on corrupt or non-FLAC files.
- **Deleting the currently playing playlist or last track**: `playing_playlist_name` must update cleanly so subsequent Play/Next calls never target a deleted playlist.

---

### Task 1: Built-in 10-Band Biquad EQ DSP (`monoflac/core/equalizer.py`)

**Files:**
- Create: `monoflac/core/equalizer.py`
- Create: `tests/test_equalizer.py`

**Interfaces:**
- Produces:
  - `EQ_BAND_FREQS: List[int] = [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]`
  - `EQ_BAND_LABELS: List[str] = ["31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"]`
  - `EQ_PRESETS: Dict[str, List[float]]` (`Flat`, `Bass Boost`, `Vocal`, `Rock`, `Jazz`, `Classical`, `Acoustic`, `Electronic`)
  - `EqualizerDSP`:
    - `enabled: bool`, `preamp_db: float`, `band_gains: List[float]`
    - `set_enabled(enabled: bool) -> None`
    - `set_preamp(gain_db: float) -> None`
    - `set_band_gain(index: int, gain_db: float) -> None`
    - `set_bands(gains_db: List[float]) -> None`
    - `reset() -> None`
    - `is_bypass() -> bool`
    - `process_interleaved_f32(samples: np.ndarray, sample_rate: int, channels: int) -> np.ndarray`
    - `get_state() -> Dict[str, Any]`

- [ ] **Step 1: Write failing tests in `tests/test_equalizer.py`**
  - Test bypass when disabled or flat (returns exact input values).
  - Test clamping of band gains and preamp to `[-12.0, +12.0]`.
  - Test frequency response sanity: boosting `1000 Hz` band (+12 dB) increases RMS of a 1000 Hz sine wave significantly (> 6 dB) while leaving a 62 Hz sine wave nearly unchanged (< 1.5 dB).
  - Test sample rate change (44100 -> 96000) and channel count change (2 -> 1 -> 2) without error.
  - Test output clipping guard stays within `[-1.0, 1.0]`.
  - Test all `EQ_PRESETS` have exactly 10 bands within `[-12.0, 12.0]`.
- [ ] **Step 2: Run tests to verify failure**
  - `python3 -m unittest tests/test_equalizer.py -v`
- [ ] **Step 3: Implement `monoflac/core/equalizer.py`**
  - Thread-safe RBJ Audio EQ Cookbook peaking biquad filters (`Q = 1.41`), per-band per-channel Direct Form II Transposed state (`z1, z2`), preamp scaling, bypass fast-path, and output clamp `[-1.0, 1.0]`.
- [ ] **Step 4: Run tests to verify pass**
  - `python3 -m unittest tests/test_equalizer.py -v`

---

### Task 2: Pure-Python FLAC Parser & Clean Format Spec (`monoflac/core/playlist_manager.py`)

**Files:**
- Modify: `monoflac/core/playlist_manager.py`
- Modify: `tests/test_playlist_manager.py`

**Interfaces:**
- Produces:
  - `parse_flac_metadata(file_path: str) -> Optional[Dict[str, Any]]` (pure Python binary parser for `fLaC` `STREAMINFO` + `VORBIS_COMMENT`)
  - `TrackInfo.format_badge() -> str` — returns clean spec WITHOUT `[HI-RES]`, e.g. `24-bit / 96.0 kHz • 2854 kbps`
  - `SUPPORTED_AUDIO_EXTENSIONS` expanded to `{".flac", ".wav", ".wave", ".ogg", ".oga", ".mp3", ".m4a", ".opus"}`

- [ ] **Step 1: Update & add failing tests in `tests/test_playlist_manager.py`**
  - Test `parse_flac_metadata` on a minimal valid synthetic FLAC file (STREAMINFO + VORBIS_COMMENT with TITLE/ARTIST/ALBUM) without requiring `mutagen`.
  - Test `extract_track_info` works when `mutagen` is unavailable.
  - Test `TrackInfo.format_badge()` NEVER contains `[HI-RES]` and outputs `24-bit / 96.0 kHz • 2854 kbps`.
- [ ] **Step 2: Run tests to verify failure**
  - `python3 -m unittest tests/test_playlist_manager.py -v`
- [ ] **Step 3: Implement `parse_flac_metadata`, update `extract_track_info`, `format_badge`, and `SUPPORTED_AUDIO_EXTENSIONS`**
- [ ] **Step 4: Run tests to verify pass**
  - `python3 -m unittest tests/test_playlist_manager.py -v`

---

### Task 3: Hybrid EQ, Single-Stage Volume & Callbacks in `AudioEngine` (`monoflac/core/audio_engine.py`)

**Files:**
- Modify: `monoflac/core/audio_engine.py`
- Modify: `tests/test_audio_engine.py`

**Interfaces:**
- Consumes: `EqualizerDSP`, `EQ_BAND_FREQS` from `monoflac.core.equalizer`; `parse_flac_metadata` from `monoflac.core.playlist_manager`.
- Produces on `AudioEngine`:
  - `eq_backend: str` (`"gstreamer"` or `"numpy"`)
  - `set_eq_enabled(enabled: bool) -> None`
  - `set_eq_band(band_index: int, gain_db: float) -> None`
  - `set_eq_bands(gains_db: List[float]) -> None`
  - `set_eq_preamp(preamp_db: float) -> None`
  - `reset_eq() -> None`
  - `get_eq_state() -> Dict[str, Any]`
  - `set_on_output_fallback(callback: Callable[[str, str], None]) -> None`
  - `set_on_duration_changed(callback: Callable[[float], None]) -> None`

- [ ] **Step 1: Add failing tests in `tests/test_audio_engine.py`**
  - Verify single-stage volume: `engine.set_volume(0.5)` sets `engine._volume_element` to `0.5` while `engine._pipeline.get_property("volume")` remains `1.0` (no double attenuation).
  - Verify EQ API (`set_eq_enabled`, `set_eq_band`, `set_eq_preamp`, `set_eq_bands`, `reset_eq`, `get_eq_state`) and persistence across `set_output_mode()` pipeline rebuild.
  - Verify `set_on_output_fallback` is invoked when ALSA bus error falls back to `auto`.
- [ ] **Step 2: Run tests to verify failure**
  - `python3 -m unittest tests/test_audio_engine.py -v`
- [ ] **Step 3: Implement Hybrid EQ sink bin, single-stage volume fix, `ASYNC_DONE` duration callback, and ALSA fallback callback in `monoflac/core/audio_engine.py`**
- [ ] **Step 4: Run tests to verify pass**
  - `python3 -m unittest tests/test_audio_engine.py -v`

---

### Task 4: Global Media Keys via MPRIS2 D-Bus (`monoflac/core/mpris.py`)

**Files:**
- Create: `monoflac/core/mpris.py`
- Create: `tests/test_mpris.py`

**Interfaces:**
- Produces:
  - `MPRISService(on_play, on_pause, on_play_pause, on_stop, on_next, on_previous, on_seek)`
  - `start() -> bool` (registers `org.mpris.MediaPlayer2.monoflac` on session bus; returns `False` safely if D-Bus unavailable)
  - `stop() -> None`
  - `update_playback_status(status: str) -> None` (`"Playing"`, `"Paused"`, `"Stopped"`)
  - `update_metadata(title: str, artist: str, album: str, duration_sec: float, track_id: str) -> None`
  - `handle_method_call(interface: str, method: str, params: tuple) -> None` (testable dispatcher)

- [ ] **Step 1: Write failing tests in `tests/test_mpris.py`**
  - Test method dispatch (`Play`, `Pause`, `PlayPause`, `Stop`, `Next`, `Previous`, `Seek`) triggers corresponding callbacks.
  - Test `update_playback_status` and `update_metadata` update internal property state cleanly.
  - Test graceful fallback when session bus is unavailable.
- [ ] **Step 2: Run tests to verify failure**
  - `python3 -m unittest tests/test_mpris.py -v`
- [ ] **Step 3: Implement `monoflac/core/mpris.py`**
- [ ] **Step 4: Run tests to verify pass**
  - `python3 -m unittest tests/test_mpris.py -v`

---

### Task 5: Audacious-Style Flat Theme, Simplified PlaylistView & Collapsible EQPanel

**Files:**
- Modify: `monoflac/ui/theme.css`
- Modify: `monoflac/ui/playlist_view.py`
- Create: `monoflac/ui/eq_panel.py`
- Modify: `tests/test_theme.py`
- Modify: `tests/test_widgets.py`

**Interfaces:**
- `PlaylistView`: 4 clean columns (`#`, `Title`, `Artist`, `Time`), no Bitrate/Size/Format clutter; active track row shows `▶` in `#` column.
- `EQPanel(Gtk.Box)`:
  - Constructor: `EQPanel(on_enabled_changed, on_band_changed, on_preamp_changed, on_reset)`
  - Methods: `set_state(enabled: bool, preamp_db: float, bands: List[float], preset_name: str = "Custom") -> None`, `get_preset_name() -> str`

- [ ] **Step 1: Update `monoflac/ui/theme.css`**
  - Flat monochrome Audacious-style CSS (keep `#000000`, `#ffffff`, `transition-duration: 0s`, zero gradients, zero box-shadows, crisp 1px borders, compact vertical EQ slider styles).
- [ ] **Step 2: Simplify `monoflac/ui/playlist_view.py`**
  - Reduce to 4 columns: `#`, `Title`, `Artist`, `Time`. Mark active playing track with `▶`.
- [ ] **Step 3: Create `monoflac/ui/eq_panel.py`**
  - Compact 10-band vertical EQ strip + Preamp + ON/OFF toggle + Preset dropdown + Reset button.
- [ ] **Step 4: Run `tests/test_theme.py` to verify CSS checks pass**

---

### Task 6: Audacious MainWindow Integration, Media Keys & Bug Fixes (`monoflac/ui/main_window.py`)

**Files:**
- Modify: `monoflac/ui/main_window.py`
- Modify: `tests/test_main_window.py`

**Interfaces:**
- Consumes: `AudioEngine` (EQ + fallback + duration callbacks), `MPRISService`, `EQPanel`, `PlaylistView`, `LyricsView`.
- Preserves existing public attributes/methods used by `main.py` and tests (`playlist_view`, `lyrics_view`, `audio_engine`, `playlist_manager`, `btn_play_mode`, `btn_shuffle`, `lbl_vol`, `btn_vol_down`, `btn_vol_up`, `vol_scale`, `seek_scale`, `btn_audio_device`, `play_track_at_index`, `toggle_play_pause`, `stop_playback`, `play_next`, `play_previous`, `eq_panel`, `btn_eq_toggle`, `btn_lyrics_toggle`).

- [ ] **Step 1: Refactor `monoflac/ui/main_window.py`**
  - Compact `960 x 620` Audacious-style layout:
    - Top bar: Transport `[|<] [▶/||] [■] [>|]` + Seek bar (`elapsed` / slider / `total`) + Compact `VOL - [slider] +` + `[EQ]` + `[LRC]` toggles.
    - Playlist strip: Playlist tabs (`Gtk.Box` of flat tab buttons + `[+]` + `[-]`) + `[+ Files]` + `[+ Folder]` + `[Shuffle]` + `[Repeat]`.
    - Center: `PlaylistView` (full width; `LyricsView` side panel toggled via `[LRC]`, hidden by default).
    - Collapsible `EQPanel` (toggled via `[EQ]`, hidden by default).
    - Clean bottom status bar: `Title — Artist` | `N tracks` | `24-bit / 96.0 kHz • 2854 kbps` (no `[HI-RES]`) | `OUT: Auto ▾`.
  - Fix all bugs:
    - Keyboard focus safety (`Up`/`Down`/`Space` don't hijack `Gtk.TreeView`/`Gtk.Entry`/`Gtk.ComboBox`); `Right` clamped to duration; `XF86AudioPlay/Pause/Stop/Next/Prev/Mute` handled unconditionally.
    - Connect `MPRISService` for global media keys.
    - Separate `+ Files` and `+ Folder` (`Gtk.FileChooserAction.SELECT_FOLDER`) buttons.
    - `Repeat One`: manual `play_next()` advances; `_on_audio_eos()` loops and restarts `_start_clock_timer()`.
    - Deleting active playing playlist updates `playing_playlist_name` to new active playlist.
    - Live elapsed label update during seek drag & release.
    - Dynamic duration update via `set_on_duration_changed` and clock tick.
    - ALSA error fallback callback updates `btn_audio_device` label.
    - Persist EQ settings (`eq_enabled`, `eq_preamp`, `eq_bands`, `eq_preset`) alongside `volume` in `settings.json`.
- [ ] **Step 2: Update & expand `tests/test_main_window.py`**
  - Update default size assertion to `960 x 620`, add tests for media keys, keyboard focus safety, EQ toggle & persistence, Repeat One manual Next, deleting playing playlist, clean status bar (no `[HI-RES]`, shows track count).
- [ ] **Step 3: Run full test suite (`./run_tests.sh`) and verify all tests pass**
