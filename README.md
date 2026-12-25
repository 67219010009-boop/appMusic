# MonoFLAC / appMusic

A minimalist, high-fidelity lossless FLAC audio player engineered for audiophiles — built in native **C++20 + Qt6 + FFmpeg** for **Linux** (ALSA / PipeWire) and **Windows** (native WASAPI).

---

## Architecture Overview

```
appMusic/
├── monoflac-cpp/                  # Native Desktop App (C++20 / Qt6 / FFmpeg)
│   ├── Makefile                   # Linux cross-distro build, test & desktop install
│   ├── CMakeLists.txt             # Cross-platform CMake build (Windows & Linux)
│   ├── assets/
│   │   ├── monoflac.ico           # Windows executable icon
│   │   └── monoflac.rc            # Windows resource script
│   ├── src/
│   │   ├── main.cpp               # Entry point & Unicode CLI file opening
│   │   ├── core/
│   │   │   ├── audio_engine.*     # FFmpeg decode + ALSA/PipeWire (Linux) & WASAPI (Windows)
│   │   │   ├── equalizer.*        # 64-bit float 10-band RBJ biquad EQ (bit-perfect bypass)
│   │   │   ├── fs_utf8.hpp        # Cross-platform UTF-8 filesystem path helpers
│   │   │   ├── lrc_parser.*       # Syllable ELRC + Romaji / Thai / English sidecar parser
│   │   │   ├── metadata.*         # FFmpeg tags, embedded/sibling cover art, clipboard parser
│   │   │   ├── playlist_store.*   # Multi-playlist & settings JSON persistence
│   │   │   └── mpris.*            # MPRIS2 D-Bus media keys (Linux; no-op stub on Windows)
│   │   └── ui/
│   │       ├── main_window.*      # Audacious-inspired layout, shortcuts, DAC menu
│   │       ├── lyrics_view.*      # 60 FPS Apple Music-style lyrics & immersive split view
│   │       ├── track_hover_card.* # HiDPI floating cover art & metadata hover card
│   │       ├── eq_panel.*         # Collapsible 10-band equalizer drawer
│   │       ├── widgets.*          # Click-to-seek slider, drag-reorder, drag-select & drag-out
│   │       ├── icons.hpp          # Crisp vector icons (24x24 normalized)
│   │       └── theme.hpp          # Studio Dark palette & QSS
│   └── tests/test_core.cpp        # C++ core unit tests (10 suites)
│
├── .github/workflows/
│   └── build-windows.yml          # Automated Windows x86_64 CI build & Release packaging
├── MonoFLAC-linux-x86_64          # Prebuilt Arch Linux x86_64 binary
├── monoflac.svg / monoflac.png    # Application icons
└── monoflac.desktop               # Linux desktop launcher entry
```

---

## Features

- **Native Lossless Playback:** In-process FFmpeg decoding (`FLAC`, `WAV`, `MP3`, `M4A`, `OGG`, `Opus`) at native sample rate (up to 24-bit/192kHz).
  - **Linux:** Direct ALSA & PipeWire (`pipewire:NODE=...`) USB DAC routing.
  - **Windows:** Native WASAPI Core Audio render endpoints & USB DAC enumeration (`wasapi:<id>`) with automatic mix-format fallback.
- **64-bit 10-Band Equalizer:** RBJ peaking biquad filters with preamp and soft-limiter. Automatically runs true **bit-perfect bypass** when OFF or flat.
- **Apple Music-Style Lyrics:**
  - 60 FPS syllable-by-syllable feathered karaoke sweep & gentle float-up (`<mm:ss.xxx>` Enhanced LRC).
  - Duet alignment (`v1:` left / `v2:` right), interlude breathing dots (`• • •`), cached blurred album-art ambient backdrop, smooth spring scrolling, and click-to-seek.
  - Toggleable **`RO` / `TH` / `EN`** subtitle chips (saved across sessions) for `[x-romanized]`, `[x-translated-th]`, `[x-translated]`, Base64 Mornye tags, and `[x-romaji-words]`.
  - **Expand / Collapse** button for full-window immersive split view (cover art left, large lyrics right).
  - 100% offline — reads sibling `.lrc` files or embedded `LYRICS` tags directly.
- **Smart Playlist Management:**
  - Multi-playlist tabs, positional drag-and-drop insertion & reordering (single or multi-track), and paste from clipboard (`Ctrl+V`).
  - **`Select` toggle button (`Ctrl+B`)**: OFF for instant drag-reorder & double-click track switching; ON for rubber-band drag selection without holding modifiers (blocks accidental track switching).
  - `Ctrl+A`, `Shift+Click`, `Ctrl+Click`, `Ctrl+C` (exports `text/uri-list`, `x-special/gnome-copied-files`, and `text/plain` so tracks paste or drag directly into **Audacious** or file managers), `Delete` for multi-track removal.
- **Track Hover Card:** HiDPI floating card displaying album art, artist, album, year, codec, bit-depth/kHz/kbps, channels, duration, and file size.
- **Desktop Integration:** MPRIS2 media keys on Linux (`Qt6DBus`), `.desktop` entry & scalable SVG icon for Wofi/Rofi/app launchers, native UTF-8 Unicode file support on Windows & Linux.

---

## Building and Installing

### Windows (x86_64)

#### Option 1: Download Prebuilt Portable ZIP (Recommended)
1. Download `MonoFLAC-windows-x86_64.zip` from [GitHub Releases](https://github.com/67219010009-boop/appMusic/releases) or the latest run in [GitHub Actions](https://github.com/67219010009-boop/appMusic/actions).
2. Extract the ZIP folder and run **`MonoFLAC.exe`** (all required Qt6 and FFmpeg DLLs are bundled — no installation required).

#### Option 2: Build from Source on Windows (MSYS2 UCRT64)
Open the **MSYS2 UCRT64** shell:
```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-qt6-svg \
  mingw-w64-ucrt-x86_64-ffmpeg
git clone https://github.com/67219010009-boop/appMusic.git
cd appMusic
cmake -S monoflac-cpp -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win --parallel
./build-win/test_core.exe
./build-win/MonoFLAC.exe
```

---

### Linux Desktop (`monoflac-cpp/`)

The `Makefile` automatically locates Qt6 `moc` across Linux distributions (Arch, Ubuntu/Debian, Fedora, openSUSE).

#### Arch Linux / EndeavourOS / CachyOS
```bash
sudo pacman -S --needed base-devel qt6-base ffmpeg alsa-lib pipewire-alsa
git clone https://github.com/67219010009-boop/appMusic.git
cd appMusic/monoflac-cpp
make test && make && make install
```

#### Ubuntu / Debian / Linux Mint / Pop!_OS
```bash
sudo apt install build-essential pkg-config qt6-base-dev \
  libavformat-dev libavcodec-dev libswresample-dev libavutil-dev libasound2-dev
git clone https://github.com/67219010009-boop/appMusic.git
cd appMusic/monoflac-cpp
make test && make && make install
```

#### Fedora
```bash
sudo dnf install gcc-c++ make pkgconf-pkg-config \
  qt6-qtbase-devel ffmpeg-free-devel alsa-lib-devel
git clone https://github.com/67219010009-boop/appMusic.git
cd appMusic/monoflac-cpp
make test && make && make install
```

#### openSUSE Tumbleweed / Leap
```bash
sudo zypper install gcc-c++ make pkg-config \
  qt6-base-devel ffmpeg-libavformat-devel ffmpeg-libavcodec-devel \
  ffmpeg-libswresample-devel ffmpeg-libavutil-devel alsa-devel
git clone https://github.com/67219010009-boop/appMusic.git
cd appMusic/monoflac-cpp
make test && make && make install
```

> `make install` installs `~/.local/bin/monoflac`, `~/.local/share/applications/monoflac.desktop`, and the SVG icon. Make sure `~/.local/bin` is in your `$PATH`.

---

## Keyboard Shortcuts
| Key | Action |
|---|---|
| `Space` | Play / Pause |
| `Left` / `Right` | Seek backward / forward 5s |
| `Alt + Up / Down` | Reorder selected track |
| `Enter` | Play selected track |
| `Ctrl + B` | Toggle drag-select mode |
| `Ctrl + A` | Select all tracks |
| `Ctrl + C` | Copy selected tracks to clipboard (Audacious-compatible) |
| `Ctrl + V` | Paste audio files into playlist |
| `Delete` | Remove selected track(s) |
| `F1` | Open About & Shortcuts |
