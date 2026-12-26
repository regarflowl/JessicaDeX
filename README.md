# scrcpy-dex

**Native Samsung DeX over USB for rooted One UI 9.0 (Android 17) devices — powered by [scrcpy](https://github.com/Genymobile/scrcpy).**

`scrcpy-dex` is a minimal, rebase-friendly fork of `scrcpy` v5.2 that launches Samsung's **native DeX / Android 17 Desktop Windowing environment** (`Task(Desk)` + `FREEFORM` multi-window + `DexTaskbarWindow`) on a trusted virtual display over a regular USB cable — no HDMI adapter, no custom Android launcher APK, and no display-out hardware required.

---

## What Problem Does This Solve?

Many Samsung Galaxy devices either lack USB-C DisplayPort Alt Mode (HDMI out) or restrict standard non-root `scrcpy` virtual displays from receiving full desktop privileges.

By running `scrcpy-server` as `root` (`uid=0`) and creating a **trusted virtual display** with Android 17 desktop mode flags, One UI 9.0 treats the virtual display as a real external monitor and automatically launches Samsung's built-in DeX desktop environment.

---

## Key Features

- **Native One UI 9.0 DeX (`--dex`)**: Automatically triggers Samsung's built-in `SecondaryLauncher`, `DexTaskbarWindow`, and `FREEFORM` desktop windowing (`Task(Desk)` + `MinimizedDesk`) — resizable, movable, minimizable windows out of the box.
- **Root Server Execution (`--root`)**: Runs `scrcpy-server` directly as `uid=0` via `su -c 'CLASSPATH=... exec app_process ...'` without dropping root privileges.
- **Trusted Virtual Display (`uid=0`)**: Injects `VIRTUAL_DISPLAY_FLAG_TRUSTED`, `VIRTUAL_DISPLAY_FLAG_SUPPORTS_TOUCH`, and Android 17 `VIRTUAL_DISPLAY_FLAG_ALLOWS_CONTENT_MODE_SWITCH` (or `VIRTUAL_DISPLAY_FLAG_SHOULD_SHOW_SYSTEM_DECORATIONS | VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY` when desktop mode switch is off) via `VirtualDisplayConfig.Builder`.
- **Clean Session Lifecycle**:
  - Snapshots `enable_freeform_support`, `force_desktop_mode_on_external_displays`, and `enable_non_resizable_multi_window` from `Settings.Global` before enabling them.
  - Protects the server process from Low Memory Killer via `/proc/self/oom_score_adj = -500`.
  - Automatically restores exact pre-session `Settings.Global` values and destroys the virtual display on exit or USB disconnect (handled via detached `CleanUp` process).
- **Hardware-Accelerated Windows Client**: Portable x64 Windows build with Direct3D 11 / D3D11VA hardware decoding, SDL3, FFmpeg, audio forwarding, and low-latency mouse/keyboard support.
- **100% Upstream Compatible**: Standard non-root `scrcpy` behavior is completely unchanged when `--root` or `--dex` is not passed.

---

## Requirements

- **Device**: Samsung Galaxy running **One UI 9.0 (Android 17)**
- **Root**: Working `su` in ADB shell (tested with KernelSU)
- **Connection**: USB cable with USB Debugging enabled
- **Host PC**: Windows 10/11 (x64) or Linux

---

## Quick Start (Windows)

1. Download **`scrcpy-win64.zip`** from the [Releases](https://github.com/regarflowl/scrcpy-dex/releases) page and extract it.
2. Connect your rooted One UI 9.0 device via USB and approve USB Debugging.
3. Double-click **`start-dex.bat`** (recommended — pre-configured for low-latency mouse, 60 FPS, and audio forwarding):
   ```cmd
   scrcpy.exe --dex --vd-desktop-mode --mouse=sdk --mouse-bind=++++ --max-fps=60 --video-bit-rate=6M --video-buffer=0 --audio-buffer=30
   ```

### Useful Shortcuts
| Shortcut | Action |
| :--- | :--- |
| `Alt + Tab` | Switch between open DeX apps |
| `Alt + F` | Toggle fullscreen on PC |
| `Alt + H` | Home |
| `Alt + B` | Back |
| `Alt + O` / `Alt + Shift + O` | Turn phone screen off / on |

---

## New CLI Options

| Flag | Description |
| :--- | :--- |
| `--root` | Launch `scrcpy-server` as `uid=0` via `su -c`. Keeps root privileges instead of dropping to `uid=2000`. |
| `--dex` | Start a full DeX desktop session. Automatically implies `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=uhid`, and `--turn-screen-off` unless explicitly overridden by the user. |

### Examples

```bash
# Default DeX session (1920x1080 @ 160 DPI, UHID keyboard/mouse, phone screen off)
scrcpy --dex

# Low-latency Windows cursor (no mouse capture needed) + right-click forwarding + audio
scrcpy --dex --mouse=sdk --mouse-bind=++++ --max-fps=60 --video-bit-rate=6M --video-buffer=0 --audio-buffer=30

# Custom resolution and DPI
scrcpy --dex --new-display=2560x1440/200
```

---

## How It Works

1. **Client (`app/src/`)**: Parses `--root` / `--dex`, applies desktop defaults without overriding user flags, and launches `scrcpy-server` inside `su -c 'CLASSPATH=/data/local/tmp/scrcpy-server.jar exec app_process / com.genymobile.scrcpy.Server ...'`.
2. **Server (`server/src/main/java/com/genymobile/scrcpy/`)**:
   - `Server.java` skips `dropRootPrivileges()` when `root_mode=true`.
   - `DexSessionManager.java` applies `/proc/self/oom_score_adj = -500`, snapshots & updates `Settings.Global`, and passes the snapshot to `CleanUp.java`.
   - `DisplayManager.java` creates the trusted `VirtualDisplay` with Android 17 desktop flags as `uid=0`.
   - One UI 9.0 detects the trusted desktop-capable display and automatically spawns `SecondaryLauncher`, `DexTaskbarWindow`, and `Task(Desk)` in `FREEFORM` mode.
3. **Teardown**: Closing `scrcpy` (or unplugging USB) destroys the virtual display and triggers `CleanUp` to restore all modified `Settings.Global` keys to their exact original values.

---

## Known Limitations

- **Black Desktop Wallpaper**: Samsung's `SemWallpaperManagerService` on One UI 9.0 only attaches `ImageWallpaper` surfaces to physical displays (`TYPE_INTERNAL` / `TYPE_EXTERNAL`), not `TYPE_VIRTUAL`. The desktop background remains solid black (which also reduces H.264 encoding overhead).
- **Recent Apps Overlay**: On some One UI 9.0 builds, tapping the Recents button on a virtual display can freeze `RecentsTransitionOverlay`. Prefer switching apps via the **DeX taskbar** or `Alt + Tab`. If it gets stuck, run:
  ```cmd
  adb shell am force-stop com.sec.android.app.launcher
  ```
- **Target Scope**: Designed specifically for **One UI 9.0 (Android 17) + root**. Older Android/One UI versions are not targeted.

---

## Building from Source

### 1. Build `scrcpy-server` (requires JDK 17+ & Android SDK Platform 37)
```bash
ANDROID_HOME=/path/to/Android/Sdk \
  ANDROID_PLATFORM=37.0 \
  ANDROID_BUILD_TOOLS=37.0.0 \
  BUILD_DIR=server/build_manual \
  ./server/build_without_gradle.sh
```

### 2. Build Linux Client (Meson + Ninja + SDL3 + FFmpeg)
```bash
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -Cx
./run x --dex
```

### 3. Cross-Compile Windows x64 Client (from Linux / WSL with `mingw-w64`)
```bash
./release/build_windows.sh 64
```

---

## Credits & License

Built on top of **[Genymobile/scrcpy](https://github.com/Genymobile/scrcpy)** (Apache License 2.0). See [LICENSE](LICENSE) for details.
