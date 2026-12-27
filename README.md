[English](README.md) | [Bahasa Indonesia](README_ID.md)

# JessicaDeX

A fork of [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (v5.2) with a Windows GUI launcher, a `QtScrcpy`-compatible touch keymapper, and root virtual-display support for Samsung DeX on One UI 9.0 (Android 17).

## Features

- **Launcher (`JessicaDeX.exe`)**: HiDPI Windows GUI executable (no console window) with USB and async Wireless ADB (`TCP/IP`) device detection, display templates + custom sizing for both DeX and Gaming, per-mode FPS/bitrate (`8M–50M`) & phone screen (`On / Dim / Off`), audio forwarding, light/dark themes, 5 accent palettes, error logging (`jessicadex.log`), and EN/ID UI.
- **Gaming mode (no root required)**: Mirrors the main screen with an MSI App Player-style collapsible right sidebar (Fullscreen `F11`, Volume, Game Controls, HUD toggle `Ctrl+Shift+H`, Controls Editor, Screenshot `Ctrl+Shift+S`, live FPS badge, Back/Home/Recent Apps, Session Info with Back to Launcher) and SDK keyboard input.
- **Samsung DeX mode (root required)**: Runs `scrcpy-server` as `uid=0` and creates a trusted virtual display (`VIRTUAL_DISPLAY_FLAG_TRUSTED` + `VIRTUAL_DISPLAY_FLAG_ALLOWS_CONTENT_MODE_SWITCH`) to start One UI 9.0's `Task(Desk)` and `DexTaskbarWindow` without a sidebar.
- **Keymapper & Editor**: Multi-touch input engine supporting `barry-ran/QtScrcpy` JSON profiles (`profiles/*.json`), resizable WASD wheel, relative FPS mouse-look (250 Hz), tap/hold-toggle/multi-tap/drag/free-look nodes (keyboard + mouse + Numpad + non-Latin scancode fallback), `F1` / `Ctrl+~` chat-pause hotkey, and a center crosshair overlay.

## Requirements

- **All modes**: Android device with USB debugging enabled.
- **Samsung DeX mode**: Samsung device on One UI 9.0 (Android 17 / API 37) with root access (`su`) available to ADB shell.

### Tested Device

| Device | Model | OS / UI | Root | Result |
| :--- | :--- | :--- | :--- | :--- |
| Galaxy A15 4G | `SM-A155F` | Android 17 / One UI 9.0 | KernelSU | DeX (`Task(Desk)` + `FREEFORM`) and Gaming mode working |

## Usage

### Windows GUI

1. Extract `JessicaDeX-v2.0.0-win64.zip`.
2. Connect the device via USB (or enter `IP:5555` under Wireless ADB).
3. Run `JessicaDeX.exe`, select **Samsung DeX** or **Gaming**, and click **Start**.

### CLI

Passing arguments skips the launcher:

```sh
# Samsung DeX (root virtual display 1920x1080/160, 60fps, 8M, UHID keyboard, screen off)
JessicaDeX --dex

# Open launcher explicitly
JessicaDeX --gui

# Gaming / Mirror with dimmed screen (avoids VSync/FPS throttling)
JessicaDeX --dim-screen --max-size=1920
```

- `--root`: Run `scrcpy-server` as `uid=0` via `su -c`.
- `--dex`: Enables `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=sdk`, `--mouse-bind=++++`, `--max-fps=60`, `--video-bit-rate=8M`, and `--turn-screen-off`.
- `--dim-screen`: Dims phone brightness to minimum without `POWER_MODE_OFF` (preserves hardware VSync/FPS) and restores it automatically on exit.
- `--gui`: Show the launcher window.

## Keymapper

Profiles are stored in `profiles/*.json` next to `JessicaDeX.exe` (`fps_default.json` and `moba_default.json` are included). Coordinates are normalized (`0.0–1.0`) and follow the `QtScrcpy` schema (`switchKey`, `mouseMoveMap`, `keyMapNodes`).

- Open the **Keymapper** button on the sidebar to toggle the engine, select a profile, or adjust HUD opacity (`0–100%`).
- Click **Edit Keymap** to add, drag, resize (WASD handle), rebind, or delete (`Delete`) controls, configure the center crosshair, and save.
- Press `switchKey` (default `` ` ``) or `Esc` to toggle/release FPS Aim Lock, and `F1` (or ``Ctrl+` ``) to pause/resume keybinds for in-game chat.

## Known Limitations

- **Black wallpaper in DeX**: `SemWallpaperManagerService` on One UI 9.0 only binds `ImageWallpaper` to physical displays (`TYPE_INTERNAL` / `TYPE_EXTERNAL`), not virtual displays (`TYPE_VIRTUAL`).
- **Recent Apps on virtual display**: Opening Recents can freeze `RecentsTransitionOverlay`. Use the DeX taskbar or `Alt+Tab`. If stuck, run `adb shell am force-stop com.sec.android.app.launcher`.
- **DeX requires root**: Non-root ADB shell cannot set trusted virtual-display desktop flags; use Gaming mode on unrooted devices.

## Building from Source

### Server (JDK 17+, Android SDK API 37)

```sh
ANDROID_HOME=/path/to/Android/Sdk \
ANDROID_PLATFORM=37.0 \
ANDROID_BUILD_TOOLS=37.0.0 \
BUILD_DIR=server/build_manual \
./server/build_without_gradle.sh
```

### Windows x64 (cross-compile on Linux / WSL)

Requires `mingw-w64`, `mingw-w64-tools`, `libz-mingw-w64-dev`, `cmake`, `nasm`, `meson`, `ninja`, and autotools:

```sh
./release/build_windows.sh 64
```

### Linux

```sh
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -C x
./run x --dex
```

## License & Credits

- Based on [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (Apache-2.0).
- Keymapper design and JSON schema adapted from [barry-ran/QtScrcpy](https://github.com/barry-ran/QtScrcpy) (Apache-2.0).
- Uses [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and [nlohmann/json](https://github.com/nlohmann/json) (MIT).

See [LICENSE](LICENSE).
