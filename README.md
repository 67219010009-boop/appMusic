# MonoFLAC / appMusic

A minimalist, high-fidelity, bit-perfect lossless FLAC audio player engineered for audiophiles. Built with a strict monochrome dark aesthetic, zero CPU-wasting animations, and direct hardware DAC routing.

Contains two complete implementations:
1. **Desktop Edition (Linux)** — GTK4, PyGObject, Direct ALSA hardware routing, AppImage build.
2. **Mobile Edition (Android)** — Native Kotlin, Jetpack Compose, Media3 ExoPlayer, Bit-Perfect USB DAC mode.

---

## Architecture Overview

```
muhaha/
├── monoflac/                      # Desktop Linux App (Python / GTK4)
│   ├── core/
│   │   ├── audio_engine.py        # Direct ALSA hardware DAC stream & software volume
│   │   ├── playlist_manager.py    # Queue persistence, reordering, shuffle/loop modes
│   │   └── lrc_parser.py          # Synced LRC parser (syllables, karaoke tags stripped)
│   ├── ui/
│   │   ├── main_window.py         # Main GTK4 window, transport controls, tactile buttons
│   │   ├── playlist_view.py       # Drag-and-drop reorderable playlist, format badges
│   │   ├── lyrics_view.py         # Synced lyrics display with center scrolling
│   │   ├── icons.py               # Minimalist vector icon helpers
│   │   └── theme.css              # Pure monochrome (#000000, #FFFFFF, #121212)
│   └── main.py                    # Desktop entry point
├── tests/                         # Desktop Unit & Integration Test Suite (39 tests)
├── build_appimage.sh              # Standalone AppImage bundler for Linux
│
└── android-app/                   # Mobile Android App (Kotlin / Jetpack Compose)
    ├── app/
    │   ├── src/main/kotlin/com/huhula/monoflac/
    │   │   ├── MainActivity.kt    # Entry activity, volume rocker interception, intent handling
    │   │   ├── Navigation.kt      # Compose Navigation
    │   │   ├── audio/
    │   │   │   ├── AudioEngine.kt # Media3, AudioTrack, USB DAC Bit-Perfect routing
    │   │   │   └── MonoPlaybackService.kt # Foreground MediaSessionService for Lock Screen
    │   │   ├── core/
    │   │   │   ├── FlacTagParser.kt       # Binary Vorbis comment parser & artwork extractor
    │   │   │   ├── LrcParser.kt           # Synced .lrc lyrics parser
    │   │   │   ├── Models.kt              # TrackItem, LyricLine, format badge helpers
    │   │   │   ├── PlaylistQueueManager.kt# Queue manager (Loop Off/All/1, Shuffle)
    │   │   │   ├── PlaylistSerializer.kt  # Pure-Kotlin JSON playlist persistence
    │   │   │   └── TrackMetadataReader.kt # MediaMetadataRetriever, thumbnail generator
    │   │   └── ui/
    │   │       ├── main/
    │   │       │   ├── MainScreen.kt          # Compose UI, Track About dialog, volume row
    │   │       │   └── MainScreenViewModel.kt # State management, batch LRC matching
    │   │       └── theme/                     # Strict monochrome palette
    │   └── src/test/kotlin/       # Android JVM Unit Tests
    ├── build.gradle.kts
    └── settings.gradle.kts
```

---

## Features

### 1. Desktop Linux Edition
- **Pure Monochrome UI:** `#000000` deep black, `#FFFFFF` crisp text, `#121212` cards. No distracting animations.
- **Hardware ALSA DAC Output:** Enumerates USB and internal sound cards directly via `aplay -l` and `/proc/asound/cards`, routing raw lossless PCM without PulseAudio/PipeWire resamplers.
- **Dynamic Track Badges:** Automatically identifies audio quality (`[HI-RES] 24-bit / 96.0 kHz FLAC`, `16-bit / 44.1 kHz FLAC`), file size, and bitrate in kbit/s.
- **Reorderable Queue:** Drag-and-drop or use tactile `▲`/`▼` buttons to reorder tracks.
- **Threshold Skip:** Pressing Previous (`|<`) restarts the song if playback is past 5 seconds, or goes to previous song if within 5 seconds.
- **Standalone AppImage:** Build a portable Linux binary with `./build_appimage.sh`.

### 2. Mobile Android Edition
- **True Bit-Perfect USB DAC Mode:** Detects attached USB audio DACs, requests USB device permission, sets preferred audio device, and activates Android 14 `MIXER_BEHAVIOR_BIT_PERFECT` to bypass Android AudioFlinger downsampling.
- **Dedicated Volume Step Controls:** Features tactile `[-]` and `[+]` buttons flanking the volume slider, and intercepts hardware volume keys (`KEYCODE_VOLUME_UP`/`DOWN`) for digital attenuation when direct DAC output bypasses system volume.
- **Persistent Playlist:** Auto-saves and restores playlist state using persistent SAF permissions across reboots.
- **Embedded FLAC Lyrics & Art:** Binary Vorbis comment parser extracts embedded `LYRICS`, `UNSYNCEDLYRICS`, `USLT`, `SYNCEDLYRICS` and Type 6 `PICTURE` blocks.
- **Auto-Matching .lrc Files:** Automatically matches sibling and batch-selected `.lrc` files to loaded tracks by title and filename.
- **Track About Dialog:** Long-pressing any track name opens an About dialog displaying decoded album cover art, Title, Artist, Album, Format Badge, Bitrate, File Size (in MB and bytes), Sample Rate, and Duration.
- **Background & Lock Screen Media Player:** Full Media3 `MediaSessionService` implementation with Title, Artist, Album, seek bar, and transport controls (`|<<`, `▶ / ||`, `>>|`) on Android Lock Screen and Control Center (tested on Xiaomi HyperOS).

---

## Building and Running

### Linux Desktop
```bash
# Run tests
./run_tests.sh

# Run application directly
python3 -m monoflac.main

# Build standalone AppImage
./build_appimage.sh
```

### Android Mobile
```bash
cd android-app

# Run JVM Unit Tests
./gradlew testDebugUnitTest

# Assemble Debug APK
./gradlew assembleDebug

# Output APK location:
# app/build/outputs/apk/debug/app-debug.apk
```

---

## License
MIT License
