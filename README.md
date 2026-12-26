# scrcpy-dex

Fork of [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (v5.2) with `--root` and `--dex` support for launching native Samsung DeX / Android 17 desktop mode over USB on rooted One UI 9.0 devices.

## Motivation

Upstream `scrcpy` drops root privileges (`Os.setuid(2000)`) on startup and runs as `shell`. On One UI 9.0 (Android 17), creating a trusted virtual display that triggers Samsung's native desktop windowing (`SecondaryLauncher`, `DexTaskbarWindow`, and `FREEFORM` desk tasks) requires `uid=0` and specific `VirtualDisplayConfig` flags.

This fork adds minimal, isolated patches on top of upstream `scrcpy` without altering standard non-root behavior.

## Requirements

- Samsung device running One UI 9.0 (Android 17 / API 37)
- Root access in ADB shell (`su`, tested with KernelSU)
- USB debugging enabled

## Tested Devices

| Device | Model | OS / UI | Root | Status |
| :--- | :--- | :--- | :--- | :--- |
| Galaxy A15 4G | `SM-A155F` | Android 17 / One UI 9.0 (`90000`) | KernelSU | Working (`Task(Desk)` + `FREEFORM`) |

Tested on another Samsung device (especially Galaxy A/M/F series without HDMI-out)? Open an Issue or PR to add it to this table.

## Usage

Prebuilt Windows x64 binaries are available on the [Releases](https://github.com/regarflowl/scrcpy-dex/releases) page (`scrcpy-win64.zip`).

```sh
# Standard DeX session (1920x1080/160, 60fps, 6M, SDK mouse with right-click forwarded, UHID keyboard, phone screen off)
scrcpy --dex

# With low-latency audio buffer
scrcpy --dex --audio-buffer=30

# Custom resolution and density (or switch to UHID mouse)
scrcpy --dex --new-display=2560x1440/200 --mouse=uhid
```

On Windows, `start-dex.bat` in the release archive runs the recommended preset directly.

## Added Options

- `--root`: Executes `scrcpy-server` as `uid=0` via `su -c 'CLASSPATH=... exec app_process ...'` and skips `dropRootPrivileges()`.
- `--dex`: Enables desktop session mode. Sets the following defaults unless overridden on the command line:
  - `--root`
  - `--vd-desktop-mode`
  - `--new-display=1920x1080/160`
  - `--keyboard=uhid`
  - `--mouse=sdk` + `--mouse-bind=++++` (right-click forwarded directly to DeX)
  - `--max-fps=60`
  - `--video-bit-rate=6M`
  - `--turn-screen-off`

## Implementation Notes

- **Client (`app/src/`)**: Adds `root_mode` and `dex_mode` options (`options.h`, `options.c`, `cli.c`, `scrcpy.c`, `server.h`). In `server.c`, wraps the remote `app_process` invocation in `su -c` using `exec` so signal/process teardown propagates cleanly.
- **Server (`server/src/main/java/com/genymobile/scrcpy/`)**:
  - `Server.java`: Parses `Options` before privilege drop; keeps `uid=0` when `root_mode=true`.
  - `FakeContext.java`: Uses `uid=0` / `"android"` in `AttributionSource` when running as root.
  - `wrappers/DisplayManager.java`: Creates the virtual display via `VirtualDisplayConfig.Builder` with `VIRTUAL_DISPLAY_FLAG_TRUSTED` and `VIRTUAL_DISPLAY_FLAG_SUPPORTS_TOUCH` (plus `VIRTUAL_DISPLAY_FLAG_SHOULD_SHOW_SYSTEM_DECORATIONS | VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY` when `VIRTUAL_DISPLAY_FLAG_ALLOWS_CONTENT_MODE_SWITCH` is not set). Falls back to standard flags with a warning if `uid != 0`.
  - `DexSessionManager.java` & `CleanUp.java`: Snapshots `enable_freeform_support`, `force_desktop_mode_on_external_displays`, and `enable_non_resizable_multi_window` from `Settings.Global`, sets them to `1`, writes `-500` to `/proc/self/oom_score_adj`, and restores the original values in the detached `CleanUp` process on disconnect or exit.

## Behavior vs. Physical DeX (HDMI/DP)

Matches native One UI 9.0 DeX:
- Runs inside Samsung's native `Task(Desk)` and `MinimizedDesk` containers with `mode=FREEFORM`.
- Uses the built-in `DexTaskbarWindow` and `com.sec.android.app.launcher/com.honeyspace.dexservice.SecondaryLauncher` (no third-party launcher).
- Full freeform window management (drag, resize, minimize, maximize), UHID keyboard, audio forwarding to the host, and physical phone screen off while the session is active.

Differences from a physical external monitor (`TYPE_EXTERNAL`):
- **Black wallpaper**: `SemWallpaperManagerService` on One UI 9.0 only binds `ImageWallpaper` surfaces to physical displays (`TYPE_INTERNAL` / `TYPE_EXTERNAL`), not `TYPE_VIRTUAL`.
- **Recents overlay**: Opening Recent Apps on a virtual display can occasionally freeze `RecentsTransitionOverlay`. Use the taskbar or `Alt+Tab` to switch windows. If stuck, reset One UI Home:
  ```sh
  adb shell am force-stop com.sec.android.app.launcher
  ```
- **Video transport**: Frames are streamed over USB as H.264 (hardware-decoded via D3D11VA on Windows) rather than raw HDMI/DisplayPort output.

## Building

### Server

Requires JDK 17+ and Android SDK platform 37 / build-tools 37.0.0:

```sh
ANDROID_HOME=/path/to/Android/Sdk \
ANDROID_PLATFORM=37.0 \
ANDROID_BUILD_TOOLS=37.0.0 \
BUILD_DIR=server/build_manual \
./server/build_without_gradle.sh
```

### Linux Client

```sh
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -Cx
./run x --dex
```

### Windows x64 Cross-Compile (from Linux / WSL)

Requires `mingw-w64`, `mingw-w64-tools`, `libz-mingw-w64-dev`, `cmake`, `nasm`, `meson`, `ninja`, and autotools:

```sh
./release/build_windows.sh 64
```

## License

Apache License 2.0, same as upstream [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy). See [LICENSE](LICENSE).
