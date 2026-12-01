# MonoFLAC C++ (Qt6 + FFmpeg + ALSA/PipeWire) Design Spec

**Date:** 2026-12-01  
**Directory:** `monoflac-cpp/` (brand new native C++20 desktop player; `android-app/` and legacy Python `monoflac/` remain untouched).

---

## 1. Intent & Why
Replace the Python/GStreamer desktop implementation with a native **C++20 + Qt6 Widgets** audio player modeled after **Audacious**, using in-process **FFmpeg (`libavformat`/`libavcodec`/`libswresample`)** decoding and **ALSA (`libasound`)** output (routing `"default"` cleanly to PipeWire via `99-pipewire-default.conf`, and `hw:X,Y` directly to USB DACs). Eliminates Python GIL stalls, subprocess pipe jitter, and audio crackling while delivering crisp, instant UI responsiveness and a real-time 64-bit float 10-band EQ.

---

## 2. Requirements (Carried from User)
- **Audacious-style Flat Monochrome UI** (`#000000`, `#111111`, `#262626`, `#ffffff`, zero gradients/shadows, `960 × 620`).
- **Uncluttered Display**:
  - Playlist table shows only 4 columns: `#`, `Title`, `Artist`, `Time` (with `▶` marker on active track).
  - Bottom status bar shows only: `Title — Artist` | `N tracks` | `24-bit / 96.0 kHz • 2854 kbps` (**no `[HI-RES]` label anywhere**) | `OUT: Auto/DAC`.
- **10-Band Graphic Equalizer**:
  - Bands: `31, 62, 125, 250, 500, 1k, 2k, 4k, 8k, 16k` Hz (`-12 dB` to `+12 dB`) + Preamp (`-12 dB` to `+12 dB`), ON/OFF bypass toggle, Reset, and Presets (`Flat`, `Bass Boost`, `Vocal`, `Rock`, `Jazz`, `Classical`, `Acoustic`, `Electronic`).
  - True bypass when OFF; soft-clipping limiter (`tanh` knee above `0.95`) when ON so boosting bands never produces harsh digital crackling.
  - Collapsible drawer in main window (hidden by default, toggled via `[EQ]`).
- **Collapsible Synced Lyrics (`.lrc`)**:
  - Hidden by default, toggled via `[LRC]`, click-to-seek.
- **Hardware Keyboard Media Keys**:
  - Global **MPRIS2** (`org.mpris.MediaPlayer2.monoflac`) via `Qt6DBus` so keyboard media keys (`XF86AudioPlay/Pause/Stop/Next/Prev`) and `playerctl` work even when unfocused.
  - Focused window `keyPressEvent` handles `Qt::Key_MediaPlay/Pause/TogglePlayPause/Stop/Next/Previous` and `VolumeMute`, while preserving `Up`/`Down` navigation inside the playlist table.
- **Playlist Management**:
  - Audacious-style playlist tabs (`QTabBar` / flat tab buttons + `+` / `-`), `+ Files`, `+ Folder` (recursive scan), drag-and-drop files/folders, drag-and-drop row reordering, `Delete` key removal, JSON persistence in `~/.config/monoflac/playlists_cpp.json` and `settings_cpp.json`.

---

## 3. Architecture (`monoflac-cpp/`)

```text
monoflac-cpp/
├── Makefile                  # g++ -std=c++20 + /usr/lib/qt6/moc + pkg-config (zero cmake needed)
├── src/
│   ├── main.cpp              # QApplication entry, CLI file/folder args, icon, QSS theme
│   ├── core/
│   │   ├── equalizer.hpp/.cpp       # Lock-free/atomic 10-band RBJ peaking biquad (double precision) + soft limiter
│   │   ├── audio_engine.hpp/.cpp    # FFmpeg in-process decoder + dedicated ALSA/PipeWire PCM playback thread
│   │   ├── metadata.hpp/.cpp        # TrackInfo, FFmpeg tag/format probing, recursive folder scanner, clean spec formatter
│   │   ├── playlist_store.hpp/.cpp  # Multi-playlist JSON load/save
│   │   ├── lrc_parser.hpp/.cpp      # Synced .lrc parser (strips karaoke tags)
│   │   └── mpris.hpp/.cpp           # Qt6DBus MPRIS2 service (org.mpris.MediaPlayer2.monoflac)
│   └── ui/
│       ├── theme.hpp                # Flat Audacious monochrome Qt StyleSheet (QSS)
│       ├── eq_panel.hpp/.cpp        # Collapsible 10-band vertical EQ widget
│       ├── lyrics_view.hpp/.cpp     # Synced lyrics QListWidget with click-to-seek
│       └── main_window.hpp/.cpp     # Audacious-style MainWindow (top transport, playlist tabs, 4-col table, status bar)
└── tests/
    └── test_core.cpp                # Standalone C++ unit tests (EQ DSP, LRC parser, metadata/format spec, playlist store)
```

---

## 4. Audio Engine Zero-Crackling Design
- **In-process FFmpeg decoding** (`avformat_open_input` -> `avcodec_send_packet`/`avcodec_receive_frame` -> `swr_convert` to interleaved `float32` at native sample rate and channel count).
- **Dedicated playback thread** writes fixed-size frames (1024 frames) directly to ALSA `snd_pcm_writei` configured with `SND_PCM_FORMAT_FLOAT_LE` (fallback `S32_LE`/`S16_LE` if hardware DAC requires integer PCM) and generous 100ms ring buffer (`period_time = 20ms`, `buffer_time = 100ms`) with automatic `snd_pcm_recover()` on underrun (`-EPIPE`).
- **DSP chain in audio thread**:
  1. If EQ is ON: 64-bit float RBJ Direct Form II Transposed 10-band biquads + preamp + gentle soft-clipping guard (`tanh` above `0.95` threshold) -> zero harsh distortion even at `+12 dB` boost.
  2. Single-stage linear volume scaling (`0.0` to `1.0`).
  3. Direct write to ALSA/PipeWire PCM.
- **Seeking**: Thread-safe seek request via `std::atomic<double>` handled cleanly inside the playback thread with `av_seek_frame` + `avcodec_flush_buffers` + `snd_pcm_drop`/`snd_pcm_prepare` + EQ state reset -> instant, click-free seeking.

---

## 5. Verification Plan
- `make test` compiles and runs `tests/test_core.cpp` (testing 10-band biquad EQ bypass/frequency response/clipping guard/sample-rate changes, LRC parser, clean format spec with no `[HI-RES]`, and JSON playlist persistence).
- `make` compiles the release `monoflac-cpp/monoflac` binary with `-O2 -Wall -Wextra`.
- Live playback verification against PipeWire (`default` ALSA PCM) with a generated audio file confirming zero underruns/errors.
