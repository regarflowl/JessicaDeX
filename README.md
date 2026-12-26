[English](README.md) | [Bahasa Indonesia](README_ID.md)

# JessicaDeX

Fork of [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (v5.2) for Samsung DeX (One UI 9.0 / Android 17 with root) and Android Gaming (works without root). Provides a native Windows GUI (`JessicaDeX.exe`, SDL3 + Dear ImGui), real-time USB & Wireless ADB detection, light/dark themes with 5 accent palettes, EN/ID language toggle, a C++17 multi-touch Keymapper compatible with `QtScrcpy` JSON profiles, custom center crosshair, and a drag-and-drop Keymap Editor.

## Overview

- **Native Windows GUI (`JessicaDeX.exe`)**: Built with the Windows GUI subsystem (no CMD window, no `.bat` wrapper). Includes real-time ADB device/root detection, Wireless ADB (`TCP/IP`), Dark/Light themes with 5 accent palettes, EN/ID switcher, custom DeX display (`WxH/DPI`), and bitrate up to `50M`.
- **Samsung DeX Mode (Root Required, `--root`, `--dex`)**: Runs `scrcpy-server` as `uid=0` via `su` and creates a trusted virtual display with `VIRTUAL_DISPLAY_FLAG_TRUSTED` and `VIRTUAL_DISPLAY_FLAG_ALLOWS_CONTENT_MODE_SWITCH`, launching One UI 9.0's native `Task(Desk)`, `FREEFORM` windowing, `DexTaskbarWindow`, and `SecondaryLauncher` cleanly without any sidebar.
- **Gaming Mode (No Root Required)**: Mirrors the main screen with a collapsible right sidebar (Home, Back, Volume +/-, PNG Screenshot, Phone Screen On/Off, Fullscreen, Keymapper popover, and live FPS Session Info).
- **QtScrcpy-Compatible Keymapper + Visual Editor**: Pure C++17 + SDL3 multi-touch engine (10-finger pointer pool, resizable WASD steer wheel, 250Hz FPS Aim Lock with right-side drag-fire support, tap/double-tap/multi-tap/drag, free-look Eye) + customizable 5-style center crosshair.

## Requirements

- Samsung device running One UI 9.0 (Android 17 / API 37)
- Root access in ADB shell (`su`, tested with KernelSU)
- USB debugging enabled

## Tested Devices

| Device | Model | OS / UI | Root | Status |
| :--- | :--- | :--- | :--- | :--- |
| Galaxy A15 4G | `SM-A155F` | Android 17 / One UI 9.0 (`90000`) | KernelSU | Working (`Task(Desk)` + `FREEFORM`) |

## Usage

### GUI Launcher (Windows)

Extract `JessicaDeX-win64.zip`, connect the device via USB or Wireless ADB, and double-click `JessicaDeX.exe`.

### CLI Flags

Passing arguments bypasses the launcher and runs directly:

```sh
# Native DeX session (1920x1080/160, 60fps, 6M, SDK mouse + right-click forwarded, UHID keyboard, screen off)
JessicaDeX --dex

# Force launcher GUI even with arguments
JessicaDeX --gui

# Custom resolution / UHID mouse
JessicaDeX --dex --new-display=2560x1440/200 --mouse=uhid
```

- `--root`: Run `scrcpy-server` as `uid=0` via `su -c` without dropping root privileges.
- `--dex`: Implies `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=sdk`, `--mouse-bind=++++`, `--max-fps=60`, `--video-bit-rate=6M`, and `--turn-screen-off` unless overridden.
- `--gui`: Open the startup launcher window.

## Keymapper & Visual Editor

Profiles live in `profiles/*.json` next to the executable (includes `fps_default.json` and `moba_default.json`). Schema is compatible with `barry-ran/QtScrcpy` (`switchKey`, `mouseMoveMap`, `keyMapNodes` with `KMT_CLICK`, `KMT_CLICK_TWICE`, `KMT_CLICK_MULTI`, `KMT_STEER_WHEEL`, `KMT_DRAG`, normalized `0.0–1.0` coordinates).

- Open the **KM** sidebar button to enable/disable the keymapper, switch profiles, toggle the HUD overlay, and adjust HUD opacity (persisted in `config.json`).
- Click **Edit Keymap** to enter Visual Edit Mode: add Tap / WASD / FPS Aim / Drag controls, drag nodes directly over the game screen, click a node to rebind keys or adjust sensitivity/radius, press `Delete` to remove, and click **Save** to write normalized JSON.
- Press `switchKey` (default `` ` ``) or `Esc` to toggle/release FPS Aim Lock. Focus loss automatically releases all active virtual touches and unlocks the cursor.

## Behavior vs. Physical DeX (HDMI/DP)

Matches native One UI 9.0 DeX:
- Runs inside Samsung's native `Task(Desk)` and `MinimizedDesk` containers with `mode=FREEFORM`.
- Uses the built-in `DexTaskbarWindow` and `com.sec.android.app.launcher/com.honeyspace.dexservice.SecondaryLauncher`.
- Freeform window management, UHID keyboard, audio forwarding, and physical screen off during active sessions.

Differences from a physical external monitor (`TYPE_EXTERNAL`):
- **Black wallpaper**: `SemWallpaperManagerService` on One UI 9.0 only binds `ImageWallpaper` to physical displays (`TYPE_INTERNAL` / `TYPE_EXTERNAL`), not `TYPE_VIRTUAL`.
- **Recents overlay**: Opening Recent Apps on a virtual display can freeze `RecentsTransitionOverlay`. Use the sidebar `SW` (`Alt+Tab`) button or the taskbar. If stuck, run `adb shell am force-stop com.sec.android.app.launcher`.
- **Video transport**: Streamed over USB as H.264 (hardware-decoded via D3D11VA on Windows) rather than raw HDMI/DP.

## Building from Source

### Server (JDK 17+, Android SDK API 37)

```sh
ANDROID_HOME=/path/to/Android/Sdk \
ANDROID_PLATFORM=37.0 \
ANDROID_BUILD_TOOLS=37.0.0 \
BUILD_DIR=server/build_manual \
./server/build_without_gradle.sh
```

### Windows x64 Cross-Compile (from Linux / WSL)

Requires `mingw-w64`, `mingw-w64-tools`, `libz-mingw-w64-dev`, `cmake`, `nasm`, `meson`, `ninja`, and autotools:

```sh
./release/build_windows.sh 64
```

### Linux Client

```sh
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -Cx
./run x --dex
```

## Attribution & License

- Based on [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (Apache License 2.0).
- Keymapper state machine and JSON schema adapted from [barry-ran/QtScrcpy](https://github.com/barry-ran/QtScrcpy) (Apache License 2.0).
- Bundles [Dear ImGui](https://github.com/ocornut/imgui) (MIT) and [nlohmann/json](https://github.com/nlohmann/json) (MIT).

See [LICENSE](LICENSE) for full license terms.
