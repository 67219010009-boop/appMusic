# MonoFLAC Desktop: Audacious-Style Minimalist UI, 10-Band Hybrid EQ, Media Keys & Bug Fixes

**Date:** 2026-12-01  
**Scope:** Linux Desktop (`monoflac/`) only. Android (`android-app/`) is untouched.

---

## 1. Intent & Why
Transform MonoFLAC Desktop into a clean, uncluttered, flat monochrome audio player inspired by **Audacious** (GTK interface), add a working **10-band Graphic Equalizer** that runs out-of-the-box without requiring extra system packages, support **hardware keyboard media keys** (both focused and global via MPRIS2), and fix playback/UI/metadata bugs discovered in the current codebase.

---

## 2. Goals, Non-Goals & Anti-Goals

### Goals
- **Audacious-style Flat Monochrome UI**: Remove heavy dark-blue gradients, bevels, box-shadows, oversized margins, and visual clutter. Compact default window (`960 x 620`).
- **Uncluttered Information Display**:
  - Playlist table shows only: `#`, `Title`, `Artist`, `Time`.
  - Status bar shows only: `Title — Artist`, track count (e.g., `12 tracks`), clean technical spec (e.g., `24-bit / 96.0 kHz • 2854 kbps`), and compact `OUT:` DAC selector.
  - **No `[HI-RES]` badge anywhere** in the UI or `format_badge()`.
- **10-Band Graphic Equalizer (Hybrid Engine)**:
  - Standard 10 bands: `31 Hz, 62 Hz, 125 Hz, 250 Hz, 500 Hz, 1 kHz, 2 kHz, 4 kHz, 8 kHz, 16 kHz` (`-12 dB` to `+12 dB`) + Preamp (`-12 dB` to `+12 dB`), ON/OFF bypass toggle, Reset button, and built-in presets (`Flat`, `Bass Boost`, `Vocal`, `Rock`, `Jazz`, `Classical`, `Acoustic`, `Electronic`).
  - Persisted to `settings.json` across sessions.
  - Collapsible panel inside the main window (hidden by default so the main UI stays clean; toggled via `[EQ]` button).
- **Collapsible Lyrics Panel**:
  - Synced `.lrc` lyrics panel hidden by default (or toggled via `[LRC]` button) so the playlist stays clean and spacious.
- **Hardware Keyboard Media Keys**:
  - Focused window handling for `XF86AudioPlay`, `XF86AudioPause`, `XF86AudioStop`, `XF86AudioNext`, `XF86AudioPrev`, `XF86AudioMute`.
  - Global **MPRIS2 D-Bus service** (`org.mpris.MediaPlayer2.monoflac`) using built-in `gi.repository.Gio` so keyboard media keys and `playerctl` work even when MonoFLAC is unfocused or minimized.
- **Bug Fixes**:
  1. Fix double volume attenuation (`AudioEngine` setting volume on both `playbin` and `volume` element).
  2. Fix keyboard shortcuts hijacking `Up`/`Down`/`Space` inside the playlist TreeView and dialog entries; clamp `Right` seek to track duration.
  3. Split/fix adding files AND folders (`+ Files` and `+ Folder` buttons, plus expanded audio extensions `.flac`, `.wav`, `.wave`, `.ogg`, `.oga`, `.mp3`, `.m4a`, `.opus`).
  4. Pure-Python FLAC header/Vorbis comment parser fallback when `mutagen` is not installed, PLUS dynamic duration updates from GStreamer `ASYNC_DONE` / clock tick so duration and seek bar never stick at `00:00`.
  5. Fix `Repeat One` mode: manual Next (`>|`) advances to next track; EOS loops current track and restarts the clock timer.
  6. Fix deleting the currently playing playlist so `playing_playlist_name` falls back to the new active playlist.
  7. Fix ALSA error fallback to `auto` notifying the UI so `OUT:` label stays accurate.
  8. Fix seek bar live elapsed-time updates while dragging and on release.

### Non-Goals
- No changes to `android-app/`.
- No spectrum visualizer, album art wall, or skin engine.
- No parametric/unlimited-band EQ (10-band graphic EQ is sufficient and matches Audacious).

### Anti-Goals
- Do not show `[HI-RES]` badges or cluttered file-size/format columns in the playlist.
- Do not degrade bit-perfect playback when EQ is turned OFF (must be true bypass).
- Do not break existing test contracts unnecessarily (update tests cleanly where intentional UI/format changes occur).

---

## 3. Approaches Considered

### Audio EQ Backend
1. **Approach 1 (Selected): Hybrid GStreamer `equalizer-10bands` + Built-in NumPy 10-Band Biquad DSP Fallback**
   - Uses GStreamer's native C `equalizer-10bands` element automatically when `gst-plugins-good` is installed.
   - Automatically falls back to a built-in NumPy 10-band peaking biquad IIR filter (`monoflac/core/equalizer.py`) attached to a GStreamer pad buffer probe (`audioconvert ! capsfilter(F32LE) ! identity(eq_probe) ! volume ! sink`) when `equalizer-10bands` is unavailable.
   - When EQ is disabled (`enabled=False`), the probe returns immediately with zero processing (true bypass), and `equalizer-10bands` sets all bands to `0.0 dB`.
   - **Tradeoff**: Slightly more code for the NumPy biquad DSP and modest CPU usage when EQ is ON without `gst-plugins-good`, in exchange for working out-of-the-box on this machine with zero extra package installs.
2. **Approach 2 (Rejected): GStreamer `equalizer-10bands` Only**
   - Minimal code and lowest CPU, but non-functional on this machine until `gst-plugins-good` is installed via `pacman`.

### EQ & Lyrics Panel Placement (Agent's Call)
- **Collapsible drawers inside the main window** (both hidden by default, toggled via `[EQ]` and `[LRC]` buttons in the top toolbar). Keeps the main window clean like Audacious while avoiding extra floating window clutter on tiling/floating Linux WMs.

---

## 4. Architecture & Component Design

### 4.1 `monoflac/core/equalizer.py` (New)
- Constants: `EQ_BAND_FREQS = [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]`, `EQ_PRESETS` dict.
- `EqualizerDSP`: Pure NumPy 10-band peaking EQ (RBJ Audio EQ Cookbook biquad coefficients, `Q = 1.41`) + preamp gain (`10 ** (preamp_db / 20)`), maintaining per-channel filter state (`z1, z2`) across audio buffers for click-free real-time streaming.
  - `process_interleaved_f32(samples: np.ndarray, sample_rate: int, channels: int) -> np.ndarray`
  - Vectorized across channels; fast inner loop or block processing with soft-clipping guard `np.clip(..., -1.0, 1.0)`.
  - Thread-safe parameter updates (lock or atomic snapshot of coefficients when slider moves).
  - `is_bypass` fast-path: if `not enabled` or (preamp == 0 and all bands == 0), returns input untouched.

### 4.2 `monoflac/core/audio_engine.py`
- Remove double volume setting: keep `playbin` volume fixed at `1.0` and control volume exclusively via `self._volume_element` (`volume` element in sink bin).
- Sink bin pipeline:
  - If `Gst.ElementFactory.find("equalizer-10bands")` exists:
    `audioconvert ! equalizer-10bands ! volume ! raw_sink`
  - Else (NumPy fallback):
    `audioconvert ! capsfilter(audio/x-raw,format=F32LE) ! identity(eq_dsp_node) ! audioconvert ! volume ! raw_sink`
    with a `Gst.PadProbeType.BUFFER` probe on `eq_dsp_node`'s `src` pad that maps buffer read-write and runs `EqualizerDSP` only when EQ is enabled and non-flat.
- Public EQ API on `AudioEngine`:
  - `set_eq_enabled(enabled: bool)`
  - `set_eq_band(band_index: int, gain_db: float)` (clamped `-12.0` to `+12.0`)
  - `set_eq_bands(gains_db: List[float])`
  - `set_eq_preamp(preamp_db: float)`
  - `get_eq_state() -> Dict[str, Any]`
  - `eq_backend: str` (`"gstreamer"` or `"numpy"`)
- Add `set_on_output_fallback(callback)` and `set_on_duration_changed(callback)` (triggered on `Gst.MessageType.ASYNC_DONE` / `DURATION_CHANGED`).

### 4.3 `monoflac/core/mpris.py` (New)
- Implements `org.mpris.MediaPlayer2` and `org.mpris.MediaPlayer2.Player` on session D-Bus (`org.mpris.MediaPlayer2.monoflac`) using `Gio.bus_own_name`.
- Handles `Play`, `Pause`, `PlayPause`, `Stop`, `Next`, `Previous`, `Seek`, `SetPosition`, and exposes `PlaybackStatus`, `Metadata`, `CanGoNext`, `CanGoPrevious`, `CanPlay`, `CanPause`, `CanSeek`, `CanControl`.
- Gracefully no-ops in headless/sandboxed environments where D-Bus session bus is unavailable.

### 4.4 `monoflac/core/playlist_manager.py`
- Add pure-Python FLAC `STREAMINFO` + `VORBIS_COMMENT` binary parser fallback when `mutagen` is not installed, extracting `title`, `artist`, `album`, `sample_rate`, `bit_depth`, `channels`, `duration`, and `bitrate`.
- Update `TrackInfo.format_badge()` to remove `[HI-RES] ` prefix and output clean spec: e.g. `24-bit / 96.0 kHz • 2854 kbps` (or `16-bit / 44.1 kHz • 950 kbps`).
- Expand `SUPPORTED_AUDIO_EXTENSIONS` to include `.flac`, `.wav`, `.wave`, `.ogg`, `.oga`, `.mp3`, `.m4a`, `.opus`.

### 4.5 `monoflac/ui/` (Audacious-Style UI & EQ Panel)
- **`theme.css`**: Flat monochrome Audacious palette (`#0e0e0e` base, `#161616` toolbar/tabs, `#1e1e1e` active/hover, `#2a2a2a` crisp 1px borders, `#e5e5e5` primary text, `#888888` muted text, `#ffffff` accent). Zero gradients, zero drop-shadows.
- **`eq_panel.py` (New)**: Compact 10-band vertical slider strip (`Gtk.Scale` vertical, inverted so `+12 dB` is at top and `-12 dB` at bottom) + Preamp slider + `ON/OFF` toggle button + Preset `ComboBoxText` + `Reset` button.
- **`playlist_view.py`**: Simplified 4-column table (`#`, `Title`, `Artist`, `Time`) with flat styling, active playing indicator (`▶`), drag-and-drop reordering, external file/folder drop, and `Delete` key removal.
- **`main_window.py`**:
  - Compact top toolbar: `[|<] [▶/||] [■] [>|]` + elapsed/seek/total + compact `VOL` slider (`-`/`+`) + `[EQ]` toggle + `[LRC]` toggle.
  - Playlist tab bar (Audacious-style `Gtk.Notebook` or flat tab strip with `+` / close tab) + `[+ Files]`, `[+ Folder]`, `[Shuffle]`, `[Repeat]`.
  - Center area: Playlist table (full width when Lyrics hidden; Paned split when Lyrics toggled ON).
  - Bottom collapsible `EQPanel` (hidden by default).
  - Bottom compact status bar: `Title — Artist` | `N tracks` | `24-bit / 96.0 kHz • 2854 kbps` | `OUT: Auto ▾`.
  - Keyboard handling: Media keys (`XF86Audio*`) always work; `Up`/`Down`/`Space` respect focused widgets (`Gtk.Entry`, `Gtk.TreeView`, `Gtk.ComboBox`) so playlist navigation works properly.
  - Persist `volume`, `eq_enabled`, `eq_preamp`, `eq_bands`, `eq_preset` in `settings.json`.

---

## 5. Verification Plan
- Unit tests for `EqualizerDSP` (flat bypass, boost/cut frequency response sanity, state continuity, clamping, preset values).
- Unit tests for `AudioEngine` EQ API, single-stage volume attenuation (no double attenuation), and fallback callback.
- Unit tests for pure-Python FLAC parser fallback and clean `format_badge()` (no `[HI-RES]`).
- Unit tests for `MPRISService` graceful degradation and method dispatch.
- Updated `MainWindow` / `PlaylistView` / `EQPanel` UI tests (including media keys, keyboard focus safety, folder chooser, Repeat One Next behavior, playlist deletion fallback, and EQ persistence).
