[English](README.md) | [Bahasa Indonesia](README_ID.md)

# JessicaDeX

A fork of [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (v5.2) with a native Windows GUI launcher, a `QtScrcpy`-compatible touch keymapper, physical gamepad-to-touch support, and root virtual-display support for Samsung DeX.

## Features

- **Launcher (`JessicaDeX.exe`)**
  - HiDPI Windows GUI (no console window) with automatic USB and Wireless ADB device detection (`IP:Port` and Android 11+ `adb pair` + mDNS).
  - Display presets and custom sizing for both Samsung DeX and Gaming modes.
  - Per-mode FPS (`60 / 90 / 120`), bitrate (`8M–50M`), audio forwarding, phone screen control (`On / Dim / Off`), and MP4 session recording (`recordings/`).
  - Dark and Light themes, 5 accent palettes, English/Indonesian UI, and file logging (`jessicadex.log`).

- **Gaming Mode (No Root Required)**
  - Mirrors the device screen with a minimal collapsible right sidebar (Keymap, Editor, Fullscreen `F11`, Screenshot `Ctrl+Shift+S`, live `FPS`/`REC` badges, Android navigation, and Session Info & Tools).
  - Supports SDK keyboard input and returning to the launcher without restarting the application.

- **Keymapper & Visual Editor**
  - Compatible with `barry-ran/QtScrcpy` JSON profiles (`profiles/*.json`).
  - Controls: Tap, Hold-Toggle (2x Tap), Multi-Tap Macro, Swipe/Drag, Resizable WASD Joystick, FPS Aim Lock (250 Hz relative mouse-look + Free-Look), and MOBA Directional Skill-Aim (`KMT_MOBA_SKILL`).
  - **Macro Recorder**: Click points directly on the canvas to record timed multi-tap sequences.
  - **Auto-Switch Profiles**: Bind an Android `packageName` to a profile to switch automatically when changing games.
  - **Physical Gamepad Support (SDL3)**: Maps Left Stick to joystick, Right Stick to camera look, `RT`/`LT` to primary/secondary fire, and face/shoulder/D-pad buttons to profile keys.
  - **Chat Pause**: Press `F1` or ``Ctrl+` `` to pause keybinds while typing in-game.

- **Samsung DeX Mode (Root Required)**
  - Runs `scrcpy-server` as `uid=0` to create a trusted virtual display for Samsung DeX (`Task(Desk)` and `DexTaskbarWindow`) without a sidebar.
  - Includes multi-version virtual-display flag fallbacks for Android 14–17 (One UI 6–9) and automatic `Settings.Global` state restoration on exit.

## Requirements

- **All modes**: Android device with USB Debugging (or Wireless Debugging on Android 11+) enabled.
- **Samsung DeX mode**: Rooted Samsung device (`su` accessible from ADB shell). Verified on One UI 9.0 (Android 17 / API 37).

### Tested Device

| Device | Model | OS / UI | Root | Status |
| :--- | :--- | :--- | :--- | :--- |
| Galaxy A15 4G | `SM-A155F` | Android 17 / One UI 9.0 | KernelSU | DeX (`Task(Desk)` + `FREEFORM`) and Gaming mode verified |

## Usage

### Windows GUI

1. Extract `JessicaDeX-v2.1.0-win64.zip`.
2. Connect your phone via USB, or use **Wireless ADB** (`Pair` for Android 11+ 6-digit pairing, then `Link` with `IP:Port`).
3. Run `JessicaDeX.exe`, choose **Samsung DeX** or **Gaming**, adjust settings, and click **Start**.

### CLI

Passing command-line flags bypasses the launcher:

```sh
# Samsung DeX (root virtual display 1920x1080/160, 60fps, 8M, UHID keyboard, screen off)
JessicaDeX --dex

# Open launcher explicitly
JessicaDeX --gui

# Mirror with dimmed phone screen (avoids VSync/FPS throttling)
JessicaDeX --dim-screen --max-size=1920
```

- `--root`: Run `scrcpy-server` as `uid=0` via `su -c`.
- `--dex`: Enables `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=sdk`, `--mouse-bind=++++`, `--max-fps=60`, `--video-bit-rate=8M`, and `--turn-screen-off`.
- `--dim-screen`: Dims phone brightness to minimum without turning off the display panel, restoring brightness automatically on exit.
- `--gui`: Open the launcher window.

## Keymapper Guide

Profiles are stored in `profiles/*.json` next to `JessicaDeX.exe` (`fps_default.json` and `moba_default.json` are included).

- **Toggle / Select Profile**: Click the **Keymap** button in the sidebar to enable the engine, switch profiles, adjust HUD opacity (`0–100%`), or toggle the center crosshair.
- **Edit Controls**: Click **Editor** to add, drag, resize (WASD handle), rebind, record macros, set an optional `packageName` for auto-switching, or delete (`Delete`) nodes.
- **Shortcuts**: `` ` `` or `Esc` toggles/releases FPS Aim Lock; `F1` or ``Ctrl+` `` pauses keybinds for chat; `F11` toggles fullscreen; `Ctrl+Shift+H` toggles HUD overlay; `Ctrl+Shift+S` saves a screenshot.

## Known Limitations

- **Black wallpaper in DeX**: `SemWallpaperManagerService` on One UI 9.0 only attaches `ImageWallpaper` to physical displays, not virtual displays.
- **Recent Apps on virtual display**: Opening Recents on the virtual display may freeze `RecentsTransitionOverlay`. Use the DeX taskbar or `Alt+Tab`. If stuck, run `adb shell am force-stop com.sec.android.app.launcher`.
- **DeX requires root**: Unrooted ADB shell cannot create trusted desktop virtual displays; use Gaming mode on unrooted devices.

## Building from Source

### Android Server (JDK 17+, Android SDK API 37)

```sh
ANDROID_HOME=/path/to/Android/Sdk \
ANDROID_PLATFORM=37.0 \
ANDROID_BUILD_TOOLS=37.0.0 \
BUILD_DIR=server/build_manual \
./server/build_without_gradle.sh
```

### Windows x64 (Cross-Compile on Linux / WSL)

Requires `mingw-w64`, `mingw-w64-tools`, `libz-mingw-w64-dev`, `cmake`, `nasm`, `meson`, `ninja`, and autotools:

```sh
./release/build_windows.sh 64
```

### Linux & Unit Tests

```sh
# Release build
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -C x

# Run unit tests
meson setup build-test --buildtype=debug -Dcompile_server=false
ninja -C build-test test
```

See [QA_CHECKLIST.md](QA_CHECKLIST.md) for manual hardware testing steps.

## License & Credits

- Based on [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (Apache-2.0).
- Keymapper design and JSON schema adapted from [barry-ran/QtScrcpy](https://github.com/barry-ran/QtScrcpy) (Apache-2.0).
- Uses [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and [nlohmann/json](https://github.com/nlohmann/json) (MIT).

See [LICENSE](LICENSE).
