# scrcpy-dex (One UI 9.0 / Android 17 + Root)

Minimal fork of [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) v5.2 that launches native Samsung DeX / Android 17 Desktop Windowing (`Task(Desk)` + `FREEFORM`) over USB on rooted One UI 9.0 (Android 17) devices.

## Features

- `--root`: Launches `scrcpy-server` directly as `uid=0` via `su -c 'CLASSPATH=... exec app_process ...'` without dropping root privileges.
- `--dex`: Enables `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=uhid` (unless overridden), and `--turn-screen-off`.
- **Trusted Virtual Display (`uid=0`)**: Injects `VIRTUAL_DISPLAY_FLAG_TRUSTED` and `VIRTUAL_DISPLAY_FLAG_SUPPORTS_TOUCH` (plus `VIRTUAL_DISPLAY_FLAG_SHOULD_SHOW_SYSTEM_DECORATIONS | VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY` when `--vd-desktop-mode` is not set) via `VirtualDisplayConfig.Builder`.
- **Clean Session Lifecycle (`DexSessionManager` + `CleanUp`)**:
  - Snapshots `enable_freeform_support`, `force_desktop_mode_on_external_displays`, and `enable_non_resizable_multi_window` from `Settings.Global` before enabling them.
  - Protects server PID via `/proc/self/oom_score_adj = -500`.
  - Restores exact pre-session `Settings.Global` values and destroys the virtual display on exit or disconnect.
- Standard non-root `scrcpy` behavior remains completely intact when `--root` / `--dex` are not passed.

## Quick Start (Windows)

Download `scrcpy-win64.zip` from [Releases](https://github.com/regarflowl/scrcpy-dex/releases), extract, connect your rooted One UI 9.0 device via USB, and run:

```cmd
start-dex.bat
```

Or run manually:

```cmd
scrcpy.exe --dex --mouse=sdk --mouse-bind=++++ --max-fps=60 --video-bit-rate=6M --video-buffer=0 --audio-buffer=30
```

## Build from Source

### Server
```bash
ANDROID_HOME=/path/to/Android/Sdk ANDROID_PLATFORM=37.0 ANDROID_BUILD_TOOLS=37.0.0 \
  BUILD_DIR=server/build_manual ./server/build_without_gradle.sh
```

### Linux Client
```bash
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -Cx
./run x --dex
```

### Windows x64 Cross-Compile (from Linux / WSL)
```bash
./release/build_windows.sh 64
```
