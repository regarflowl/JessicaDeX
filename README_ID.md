[English](README.md) | [Bahasa Indonesia](README_ID.md)

# JessicaDeX

Fork dari [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (v5.2) untuk Samsung DeX (One UI 9.0 / Android 17 dengan root) dan Android Gaming (berjalan tanpa root). Menyediakan GUI Windows native (`JessicaDeX.exe`, SDL3 + Dear ImGui), deteksi ADB USB & Wireless real-time, tema gelap/terang dengan 5 palet warna, toggle bahasa EN/ID, mesin Keymapper multi-touch C++17 kompatibel profil JSON `QtScrcpy`, crosshair tengah kustom, dan Visual Keymap Editor drag-and-drop.

## Ringkasan

- **GUI Windows Native (`JessicaDeX.exe`)**: Dikompilasi sebagai Windows GUI subsystem (tanpa jendela CMD hitam dan tanpa `.bat`). Dilengkapi deteksi perangkat & root real-time, Wireless ADB (`TCP/IP`), tema Gelap/Terang + 5 palet aksen, ganti bahasa EN/ID, resolusi DeX kustom (`LxT/DPI`), dan bitrate hingga `50M`.
- **Mode Samsung DeX (Butuh Root, `--root`, `--dex`)**: Menjalankan `scrcpy-server` sebagai `uid=0` via `su` dan membuat trusted virtual display (`VIRTUAL_DISPLAY_FLAG_TRUSTED` + `VIRTUAL_DISPLAY_FLAG_ALLOWS_CONTENT_MODE_SWITCH`) agar One UI 9.0 menjalankan `Task(Desk)`, `FREEFORM`, `DexTaskbarWindow`, dan `SecondaryLauncher` secara bersih tanpa sidebar.
- **Mode Gaming (Tanpa Root)**: Mirror layar utama dengan sidebar kanan collapsible (Home, Back, Volume +/-, Screenshot PNG, Layar HP On/Off, Fullscreen, popover Keymapper, dan Info Sesi dengan live FPS).
- **Keymapper Kompatibel QtScrcpy + Visual Editor**: Mesin multi-touch C++17 + SDL3 (pool 10 jari, joystick WASD yang bisa di-resize, FPS Aim Lock 250 Hz dengan dukungan drag-fire kanan, tap/double-tap/multi-tap/drag, Free-Look Eye) + crosshair tengah 5 bentuk.

## Persyaratan

- Perangkat Samsung dengan One UI 9.0 (Android 17 / API 37)
- Akses root di ADB shell (`su`, teruji di KernelSU)
- USB Debugging aktif

## Perangkat Teruji

| Perangkat | Model | OS / UI | Root | Status |
| :--- | :--- | :--- | :--- | :--- |
| Galaxy A15 4G | `SM-A155F` | Android 17 / One UI 9.0 (`90000`) | KernelSU | Berjalan normal (`Task(Desk)` + `FREEFORM`) |

## Cara Pakai

### GUI Launcher (Windows)

Ekstrak `JessicaDeX-win64.zip`, sambungkan perangkat lewat USB atau Wireless ADB, lalu klik dua kali `JessicaDeX.exe`.

### Opsi CLI

Jika dijalankan dengan argumen CLI, launcher dilewati dan sesi langsung dimulai:

```sh
# Sesi DeX native (1920x1080/160, 60fps, 6M, mouse SDK + klik kanan langsung, keyboard UHID, layar HP mati)
JessicaDeX --dex

# Paksa buka jendela launcher GUI
JessicaDeX --gui

# Resolusi kustom / mouse UHID
JessicaDeX --dex --new-display=2560x1440/200 --mouse=uhid
```

- `--root`: Menjalankan `scrcpy-server` sebagai `uid=0` via `su -c` tanpa drop ke `uid=2000`.
- `--dex`: Otomatis menyetel `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=sdk`, `--mouse-bind=++++`, `--max-fps=60`, `--video-bit-rate=6M`, dan `--turn-screen-off` kecuali ditimpa user.
- `--gui`: Membuka jendela launcher awal.

## Keymapper & Visual Editor

Profil tersimpan di folder `profiles/*.json` sejajar dengan file `.exe` (tersedia bawaan `fps_default.json` dan `moba_default.json`). Skema JSON kompatibel dengan `barry-ran/QtScrcpy` (`switchKey`, `mouseMoveMap`, `keyMapNodes` dengan tipe `KMT_CLICK`, `KMT_CLICK_TWICE`, `KMT_CLICK_MULTI`, `KMT_STEER_WHEEL`, `KMT_DRAG`, koordinat ternormalisasi `0.0–1.0`).

- Klik tombol **KM** di sidebar kanan untuk mengaktifkan/mematikan keymapper, memilih profil, menyembunyikan/menampilkan HUD overlay, serta mengatur transparansi HUD (tersimpan di `config.json`).
- Klik **Edit Keymap** untuk masuk ke Visual Editor: tambah kontrol Tap / WASD / FPS Aim / Drag, geser langsung di atas layar game, klik node untuk mengganti tombol atau sensitivitas/radius, tekan `Delete` untuk menghapus, lalu klik **Save**.
- Tekan `switchKey` (default `` ` ``) atau `Esc` untuk mengunci/melepas FPS Aim Lock. Saat jendela kehilangan fokus, seluruh sentuhan virtual dan kunci kursor otomatis dilepas.

## Perbandingan dengan DeX HDMI/DP Fisik

Sama dengan DeX native One UI 9.0:
- Berjalan di container `Task(Desk)` dan `MinimizedDesk` bawaan Samsung dengan `mode=FREEFORM`.
- Memakai `DexTaskbarWindow` dan `com.sec.android.app.launcher/com.honeyspace.dexservice.SecondaryLauncher` asli.
- Multi-window freeform, keyboard UHID, audio ke Windows, dan layar HP mati saat sesi aktif.

Perbedaan dibanding monitor eksternal fisik (`TYPE_EXTERNAL`):
- **Wallpaper hitam**: `SemWallpaperManagerService` One UI 9.0 hanya memasang `ImageWallpaper` ke display fisik (`TYPE_INTERNAL` / `TYPE_EXTERNAL`), bukan `TYPE_VIRTUAL`.
- **Overlay Recent Apps**: Membuka Recent Apps di virtual display kadang membuat `RecentsTransitionOverlay` macet. Gunakan tombol `SW` (`Alt+Tab`) di sidebar atau taskbar. Jika macet, jalankan `adb shell am force-stop com.sec.android.app.launcher`.
- **Transport video**: Dikirim melalui stream H.264 USB (decode hardware D3D11VA di Windows), bukan sinyal HDMI/DP mentah.

## Build dari Source

### Server (JDK 17+, Android SDK API 37)

```sh
ANDROID_HOME=/path/to/Android/Sdk \
ANDROID_PLATFORM=37.0 \
ANDROID_BUILD_TOOLS=37.0.0 \
BUILD_DIR=server/build_manual \
./server/build_without_gradle.sh
```

### Cross-Compile Windows x64 (dari Linux / WSL)

Membutuhkan `mingw-w64`, `mingw-w64-tools`, `libz-mingw-w64-dev`, `cmake`, `nasm`, `meson`, `ninja`, dan autotools:

```sh
./release/build_windows.sh 64
```

### Client Linux

```sh
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -Cx
./run x --dex
```

## Atribusi & Lisensi

- Berbasis [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (Apache License 2.0).
- State machine keymapper dan format JSON diadaptasi dari [barry-ran/QtScrcpy](https://github.com/barry-ran/QtScrcpy) (Apache License 2.0).
- Menyertakan [Dear ImGui](https://github.com/ocornut/imgui) (MIT) dan [nlohmann/json](https://github.com/nlohmann/json) (MIT).

Lihat [LICENSE](LICENSE) untuk ketentuan lisensi lengkap.
