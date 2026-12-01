# Discord Rich Presence, Window Taskbar Icon, and Lossless Badge Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a toggleable Discord Rich Presence plugin reporting live track title, artist, file size, duration, and elapsed progress bar on Discord; set the application window/taskbar icon from `monoflac.svg`/`png`; and display `[LOSSLESS]` badge for standard CD quality audio alongside `[HI-RES]` for high-resolution tracks.

**Architecture:** 
1. Window taskbar icon: Load `monoflac.svg`/`monoflac.png` via GdkPixbuf in `MainWindow`, call `set_icon()`, `Gtk.Window.set_default_icon()`, and set `set_wmclass("monoflac", "MonoFLAC")` so desktop docks/panels bind the icon properly.
2. Lossless badge: Update `TrackInfo.format_badge()` in `playlist_manager.py` to prepend `[LOSSLESS]` when `is_hi_res` is False, and `[HI-RES]` when True.
3. Discord RPC: Create a zero-dependency native Python Unix Domain Socket client in `monoflac/core/discord_rpc.py` communicating via `/run/user/<uid>/discord-ipc-0` using non-blocking I/O. Add a toggle button on the top bar with persistence in `settings.json`.

**Tech Stack:** Python 3, GTK 3 (PyGObject), GdkPixbuf, Discord IPC Unix Domain Sockets, JSON.

**Spec:** User request:
- Window taskbar icon fix (currently showing generic blank window placeholder).
- Show `[LOSSLESS]` for lower/CD-quality tracks instead of leaving it blank.
- Discord Rich Presence toggle plugin reporting song title, artist, duration, live position progress bar, and file size.

## Global Constraints
- Target platform: Linux desktop only (`monoflac/`, `tests/`). Do NOT touch `android-app/`.
- Zero heavy third-party dependencies for Discord RPC: use Python standard library `socket`, `struct`, `json`, `os`.
- Non-blocking: Discord RPC failures or disconnection must never freeze or stutter audio playback or the GTK UI.
- All tests in `tests/` must pass with 100% green status.

## Review Focus
1. Discord not running or closed: Client must fail silently/gracefully without UI delay.
2. Rapid seeking or volume adjustment: Presence updates must not flood Discord IPC socket (throttled/state-driven).
3. Window icon loading in various environments (system installed, git root, AppImage portable).
4. Tracks with 0 or unknown sample rate/bit depth: Fallback cleanly to `[LOSSLESS]`.
5. Persistence of Discord RPC toggle across app restarts in `settings.json`.

---

### Task 1: Application Window & Taskbar Icon Branding

**Files:**
- Modify: `monoflac/ui/main_window.py`
- Modify: `build_appimage.sh`
- Test: `tests/test_main_window.py`

**Interfaces:**
- Produces: `MainWindow._load_window_icon()` setting the window icon pixbuf and `wmclass`.

- [ ] **Step 1: Write failing test in `tests/test_main_window.py`**

```python
    def test_window_icon_and_wmclass(self):
        icon = self.win.get_icon()
        self.assertIsNotNone(icon)
```

- [ ] **Step 2: Run test to verify it fails**

Run: `./run_tests.sh`
Expected: FAIL (`AssertionError: None is not None`)

- [ ] **Step 3: Implement icon loading in `monoflac/ui/main_window.py`**

Locate `monoflac.svg` or `monoflac.png` from project root or `/usr/share/icons`, load with `GdkPixbuf.Pixbuf.new_from_file_at_scale`, call `self.set_icon(pixbuf)` and `self.set_wmclass("monoflac", "MonoFLAC")`. Also generate a proper 128x128 PNG raster icon from `monoflac.svg` in `build_appimage.sh`.

- [ ] **Step 4: Run test to verify it passes**

Run: `./run_tests.sh`
Expected: PASS

- [ ] **Step 5: Commit**

```bash
git add monoflac/ui/main_window.py build_appimage.sh tests/test_main_window.py
git commit -m "feat: set desktop window taskbar icon and wmclass"
```

---

### Task 2: Audio Quality Badge [LOSSLESS] and [HI-RES]

**Files:**
- Modify: `monoflac/core/playlist_manager.py:39-65`
- Test: `tests/test_playlist_manager.py`

**Interfaces:**
- Produces: `TrackInfo.format_badge() -> str` with `[HI-RES]` for hi-res and `[LOSSLESS]` for standard CD quality audio.

- [ ] **Step 1: Write failing test in `tests/test_playlist_manager.py`**

```python
    def test_lossless_badge_prefix_for_standard_cd_quality(self):
        t_cd = TrackInfo("/tmp/cd.flac", "CD Track", "Artist", "Album", 180.0, 44100, 16, 2, 25000000, 850000)
        self.assertIn("[LOSSLESS]", t_cd.format_badge())
        self.assertNotIn("[HI-RES]", t_cd.format_badge())

        t_hires = TrackInfo("/tmp/hires.flac", "HiRes Track", "Artist", "Album", 180.0, 96000, 24, 2, 80000000, 2800000)
        self.assertIn("[HI-RES]", t_hires.format_badge())
        self.assertNotIn("[LOSSLESS]", t_hires.format_badge())
```

- [ ] **Step 2: Run test to verify it fails**

Run: `./run_tests.sh`
Expected: FAIL (`AssertionError: '[LOSSLESS]' not found in ...`)

- [ ] **Step 3: Implement `format_badge` in `monoflac/core/playlist_manager.py`**

Update `format_badge()`:
```python
        badge_type = "[HI-RES] " if self.is_hi_res else "[LOSSLESS] "
        return f"{badge_type}{res_str} {ext}{extra_str}"
```

- [ ] **Step 4: Run test to verify it passes**

Run: `./run_tests.sh`
Expected: PASS

- [ ] **Step 5: Commit**

```bash
git add monoflac/core/playlist_manager.py tests/test_playlist_manager.py
git commit -m "feat: display [LOSSLESS] badge for standard CD quality audio"
```

---

### Task 3: Discord Rich Presence Unix Domain Socket Client

**Files:**
- Create: `monoflac/core/discord_rpc.py`
- Test: `tests/test_discord_rpc.py`

**Interfaces:**
- Produces: `DiscordRPCClient` with methods:
  - `connect() -> bool`
  - `disconnect() -> None`
  - `update_presence(title: str, artist: str, album: str, duration: float, position: float, file_size_bytes: int, is_playing: bool) -> bool`
  - `clear_presence() -> None`
  - `is_connected: bool`

- [ ] **Step 1: Write unit tests in `tests/test_discord_rpc.py`**

Mock Unix domain socket and verify:
- Handshake packet formatting (Opcode 0, JSON payload with client_id).
- `SET_ACTIVITY` packet formatting (Opcode 1, details, state including file size, timestamps with start and end for progress bar).
- Clear activity packet formatting.
- Graceful handling when socket is unavailable (returns False, no exception thrown).

- [ ] **Step 2: Run test to verify it fails**

Run: `./run_tests.sh`
Expected: FAIL (ModuleNotFoundError: No module named 'monoflac.core.discord_rpc')

- [ ] **Step 3: Implement `monoflac/core/discord_rpc.py`**

Implement lightweight Unix domain socket IPC client checking `/run/user/<uid>/discord-ipc-0` through `discord-ipc-9` and `/tmp/discord-ipc-0`. Encode and decode length-prefixed binary frames (Opcode + Length + Payload).

- [ ] **Step 4: Run test to verify it passes**

Run: `./run_tests.sh`
Expected: PASS

- [ ] **Step 5: Commit**

```bash
git add monoflac/core/discord_rpc.py tests/test_discord_rpc.py
git commit -m "feat: implement native Discord IPC client with file size and progress bar"
```

---

### Task 4: UI Toggle Button and Playback Integration

**Files:**
- Modify: `monoflac/ui/main_window.py`
- Modify: `monoflac/ui/theme.css`
- Test: `tests/test_main_window.py`

**Interfaces:**
- Consumes: `DiscordRPCClient` from `monoflac.core.discord_rpc`
- Produces: `self.btn_discord: Gtk.Button`, `self.discord_enabled: bool`, `_on_toggle_discord()`, `_update_discord_presence()`.

- [ ] **Step 1: Write unit test in `tests/test_main_window.py`**

```python
    def test_discord_rpc_toggle_and_persistence(self):
        self.assertIsNotNone(self.win.btn_discord)
        initial_state = self.win.discord_enabled

        # Click toggle
        self.win.btn_discord.clicked()
        self.assertNotEqual(self.win.discord_enabled, initial_state)

        # Verify saved in settings
        cfg_path = self.win._get_settings_path()
        with open(cfg_path, "r") as f:
            data = json.load(f)
        self.assertEqual(data.get("discord_rpc"), self.win.discord_enabled)
```

- [ ] **Step 2: Run test to verify it fails**

Run: `./run_tests.sh`
Expected: FAIL (`AttributeError: 'MainWindow' object has no attribute 'btn_discord'`)

- [ ] **Step 3: Implement Discord RPC integration in `main_window.py` and styling in `theme.css`**

- Add `self.discord_rpc = DiscordRPCClient()`
- Read `discord_rpc` boolean from settings (default `True` or `False`).
- Add `self.btn_discord` to top bar with tactile badge styling (`DISCORD: ON` / `DISCORD: OFF`).
- Call `_update_discord_presence()` on track load/play, pause, and stop.
- On toggle: connect or disconnect and save setting.

- [ ] **Step 4: Run test to verify it passes**

Run: `./run_tests.sh`
Expected: PASS

- [ ] **Step 5: Commit**

```bash
git add monoflac/ui/main_window.py monoflac/ui/theme.css tests/test_main_window.py
git commit -m "feat: add Discord RPC toggle button and playback presence integration"
```

---

### Task 5: Full Regression Testing and AppImage Build

**Files:**
- Test: All tests via `./run_tests.sh`
- Build: `./build_appimage.sh`

- [ ] **Step 1: Run full test suite**

Run: `./run_tests.sh`
Expected: PASS (all tests pass, 0 errors, 0 warnings)

- [ ] **Step 2: Run AppImage build**

Run: `./build_appimage.sh`
Expected: Success, updated `MonoFLAC-x86_64.AppImage`

- [ ] **Step 3: Final Git status check**

Run: `git status`
Expected: Clean working tree
