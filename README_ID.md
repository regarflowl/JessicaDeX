[English](README.md) | [Bahasa Indonesia](README_ID.md)

# JessicaDeX

Fork dari [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (v5.2) dengan launcher GUI Windows, keymapper sentuh kompatibel `QtScrcpy`, serta dukungan virtual display root untuk Samsung DeX pada One UI 9.0 (Android 17).

## Fitur

- **Launcher (`JessicaDeX.exe`)**: Binary GUI Windows HiDPI (tanpa jendela CMD) dengan deteksi ADB USB & Wireless (`TCP/IP`) async, template resolusi + Kustom untuk DeX maupun Gaming, preferensi FPS/bitrate (`8M–50M`) & layar HP (`Nyala / Redup / Mati`) per mode, penerusan audio, tema terang/gelap, 5 palet aksen, log error (`jessicadex.log`), dan bahasa EN/ID.
- **Mode Gaming (tanpa root)**: Mirror layar utama dengan sidebar kanan ramping bergaya MSI App Player (Layar Penuh `F11`, Volume, Kontrol Game, toggle HUD `Ctrl+Shift+H`, Editor Kontrol, Screenshot `Ctrl+Shift+S`, live FPS badge, Back/Home/Recent Apps, Info Sesi + Kembali ke Launcher) dan keyboard SDK.
- **Mode Samsung DeX (butuh root)**: Menjalankan `scrcpy-server` sebagai `uid=0` dan membuat trusted virtual display (`VIRTUAL_DISPLAY_FLAG_TRUSTED` + `VIRTUAL_DISPLAY_FLAG_ALLOWS_CONTENT_MODE_SWITCH`) untuk menjalankan `Task(Desk)` dan `DexTaskbarWindow` One UI 9.0 tanpa sidebar.
- **Keymapper & Editor**: Mesin input multi-touch yang mendukung profil JSON `barry-ran/QtScrcpy` (`profiles/*.json`), joystick WASD yang bisa diubah ukurannya, FPS mouse-look relatif (250 Hz), node tap/hold-toggle 2x/multi-tap/drag/free-look (keyboard + mouse + Numpad + fallback scancode non-Latin), hotkey jeda chat `F1` / ``Ctrl+` ``, dan overlay crosshair tengah.

## Persyaratan

- **Semua mode**: Perangkat Android dengan USB Debugging aktif.
- **Mode Samsung DeX**: Perangkat Samsung One UI 9.0 (Android 17 / API 37) dengan akses root (`su`) untuk ADB shell.

### Perangkat Teruji

| Perangkat | Model | OS / UI | Root | Hasil |
| :--- | :--- | :--- | :--- | :--- |
| Galaxy A15 4G | `SM-A155F` | Android 17 / One UI 9.0 | KernelSU | DeX (`Task(Desk)` + `FREEFORM`) dan mode Gaming berjalan normal |

## Cara Pakai

### Windows GUI

1. Ekstrak `JessicaDeX-v2.0.0-win64.zip`.
2. Hubungkan HP lewat USB (atau masukkan `IP:5555` di Wireless ADB).
3. Jalankan `JessicaDeX.exe`, pilih **Samsung DeX** atau **Gaming**, lalu klik **Mulai**.

### CLI

Menjalankan dengan argumen akan melewati launcher:

```sh
# Samsung DeX (virtual display root 1920x1080/160, 60fps, 8M, keyboard UHID, layar HP mati)
JessicaDeX --dex

# Paksa buka launcher
JessicaDeX --gui

# Mode Gaming dengan layar HP redup (hemat baterai tanpa throttle VSync/FPS)
JessicaDeX --dim-screen --max-size=1920
```

- `--root`: Menjalankan `scrcpy-server` sebagai `uid=0` via `su -c`.
- `--dex`: Mengaktifkan `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=sdk`, `--mouse-bind=++++`, `--max-fps=60`, `--video-bit-rate=8M`, dan `--turn-screen-off`.
- `--dim-screen`: Meredupkan brightness layar HP ke minimum tanpa `POWER_MODE_OFF` (menjaga VSync/FPS tetap penuh) dan mengembalikannya otomatis saat keluar.
- `--gui`: Menampilkan jendela launcher.

## Keymapper

Profil disimpan di `profiles/*.json` sejajar dengan `JessicaDeX.exe` (tersedia `fps_default.json` dan `moba_default.json`). Koordinat memakai skala ternormalisasi (`0.0–1.0`) sesuai format `QtScrcpy` (`switchKey`, `mouseMoveMap`, `keyMapNodes`).

- Klik tombol **Keymapper** di sidebar untuk mengaktifkan/mematikan engine, memilih profil, atau mengatur opasitas HUD (`0–100%`).
- Klik **Edit Keymap** untuk menambah, menggeser, mengubah ukuran WASD (lewat titik handle), mengganti tombol, menghapus (`Delete`), mengatur crosshair tengah, lalu simpan.
- Tekan `switchKey` (default `` ` ``) atau `Esc` untuk mengunci/melepas FPS Aim Lock, dan tekan `F1` (atau ``Ctrl+` ``) untuk menjeda/melanjutkan keybind saat mengetik chat in-game.

## Keterbatasan

- **Wallpaper hitam di DeX**: `SemWallpaperManagerService` pada One UI 9.0 hanya memasang `ImageWallpaper` ke display fisik (`TYPE_INTERNAL` / `TYPE_EXTERNAL`), bukan virtual display (`TYPE_VIRTUAL`).
- **Recent Apps di virtual display**: Membuka Recent Apps dapat membuat `RecentsTransitionOverlay` macet. Gunakan taskbar DeX atau `Alt+Tab`. Jika macet, jalankan `adb shell am force-stop com.sec.android.app.launcher`.
- **DeX membutuhkan root**: ADB shell non-root tidak diizinkan membuat trusted virtual display desktop; gunakan mode Gaming untuk perangkat tanpa root.

## Build dari Source

### Server (JDK 17+, Android SDK API 37)

```sh
ANDROID_HOME=/path/to/Android/Sdk \
ANDROID_PLATFORM=37.0 \
ANDROID_BUILD_TOOLS=37.0.0 \
BUILD_DIR=server/build_manual \
./server/build_without_gradle.sh
```

### Windows x64 (cross-compile di Linux / WSL)

Membutuhkan `mingw-w64`, `mingw-w64-tools`, `libz-mingw-w64-dev`, `cmake`, `nasm`, `meson`, `ninja`, dan autotools:

```sh
./release/build_windows.sh 64
```

### Linux

```sh
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -C x
./run x --dex
```

## Lisensi & Atribusi

- Berbasis [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (Apache-2.0).
- Desain keymapper dan skema JSON diadaptasi dari [barry-ran/QtScrcpy](https://github.com/barry-ran/QtScrcpy) (Apache-2.0).
- Menggunakan [Dear ImGui](https://github.com/ocornut/imgui) (MIT) dan [nlohmann/json](https://github.com/nlohmann/json) (MIT).

Lihat [LICENSE](LICENSE).
