[English](README.md) | [Bahasa Indonesia](README_ID.md)

# JessicaDeX

Fork dari [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (v5.2) dengan launcher GUI Windows native, keymapper sentuh kompatibel `QtScrcpy`, dukungan gamepad fisik ke sentuhan layar, serta virtual display root untuk Samsung DeX.

## Fitur

- **Launcher (`JessicaDeX.exe`)**
  - GUI Windows HiDPI (tanpa jendela CMD) dengan deteksi otomatis perangkat USB dan Wireless ADB (`IP:Port` serta `adb pair` Android 11+ & mDNS).
  - Template resolusi dan ukuran kustom untuk mode Samsung DeX maupun Gaming.
  - Pengaturan per mode untuk FPS (`60 / 90 / 120`), bitrate (`8M–50M`), audio, layar HP (`Nyala / Redup / Mati`), dan perekaman sesi MP4 (`recordings/`).
  - Tema Gelap dan Terang, 5 palet aksen, bahasa Indonesia/Inggris, serta log error (`jessicadex.log`).

- **Mode Gaming (Tanpa Root)**
  - Mirror layar utama dengan sidebar kanan minimalis yang dapat disembunyikan (Keymap, Editor, Layar Penuh `F11`, Screenshot `Ctrl+Shift+S`, badge `FPS`/`REC`, navigasi Android, serta Info & Alat Sesi).
  - Mendukung input keyboard SDK dan kembali ke launcher tanpa menutup aplikasi.

- **Keymapper & Visual Editor**
  - Kompatibel dengan profil JSON `barry-ran/QtScrcpy` (`profiles/*.json`).
  - Kontrol: Tap, Hold-Toggle (2x Tap), Multi-Tap Macro, Swipe/Drag, Joystick WASD (ukuran bisa diubah), FPS Aim Lock (mouse-look relatif 250 Hz + Free-Look), dan MOBA Directional Skill-Aim (`KMT_MOBA_SKILL`).
  - **Macro Recorder**: Klik titik langsung di layar editor untuk merekam urutan tap dan jeda secara otomatis.
  - **Auto-Switch Profil**: Isi `packageName` Android pada profil agar berpindah otomatis saat berganti game.
  - **Dukungan Gamepad Fisik (SDL3)**: Analog kiri → joystick, analog kanan → kamera, `RT`/`LT` → tembak/bidik, tombol ABXY/LB/RB/D-Pad → tombol profil.
  - **Jeda Chat**: Tekan `F1` atau ``Ctrl+` `` untuk menjeda keybind saat mengetik chat in-game.

- **Mode Samsung DeX (Butuh Root)**
  - Menjalankan `scrcpy-server` sebagai `uid=0` untuk membuat trusted virtual display Samsung DeX (`Task(Desk)` dan `DexTaskbarWindow`) tanpa sidebar.
  - Dilengkapi fallback flag virtual display untuk Android 14–17 (One UI 6–9) dan pemulihan otomatis `Settings.Global` saat sesi berakhir.

## Persyaratan

- **Semua mode**: Perangkat Android dengan USB Debugging (atau Wireless Debugging pada Android 11+) aktif.
- **Mode Samsung DeX**: Perangkat Samsung ber-root (`su` dapat diakses dari ADB shell). Terverifikasi di One UI 9.0 (Android 17 / API 37).

### Perangkat Teruji

| Perangkat | Model | OS / UI | Root | Status |
| :--- | :--- | :--- | :--- | :--- |
| Galaxy A15 4G | `SM-A155F` | Android 17 / One UI 9.0 | KernelSU | DeX (`Task(Desk)` + `FREEFORM`) dan mode Gaming berjalan normal |

## Cara Pakai

### Windows GUI

1. Ekstrak `JessicaDeX-v2.1.0-win64.zip`.
2. Hubungkan HP lewat USB, atau gunakan **Wireless ADB** (`Pair` untuk pairing kode 6 digit Android 11+, lalu `Konek` dengan `IP:Port`).
3. Jalankan `JessicaDeX.exe`, pilih **Samsung DeX** atau **Gaming**, sesuaikan pengaturan, lalu klik **Mulai**.

### CLI

Menjalankan dengan argumen akan melewati launcher:

```sh
# Samsung DeX (virtual display root 1920x1080/160, 60fps, 8M, keyboard UHID, layar HP mati)
JessicaDeX --dex

# Buka launcher secara eksplisit
JessicaDeX --gui

# Mode Gaming dengan layar HP redup (menjaga VSync/FPS tetap penuh)
JessicaDeX --dim-screen --max-size=1920
```

- `--root`: Menjalankan `scrcpy-server` sebagai `uid=0` via `su -c`.
- `--dex`: Mengaktifkan `--root`, `--vd-desktop-mode`, `--new-display=1920x1080/160`, `--keyboard=uhid`, `--mouse=sdk`, `--mouse-bind=++++`, `--max-fps=60`, `--video-bit-rate=8M`, dan `--turn-screen-off`.
- `--dim-screen`: Meredupkan brightness layar HP ke minimum tanpa mematikan panel layar, lalu mengembalikannya otomatis saat keluar.
- `--gui`: Menampilkan jendela launcher.

## Panduan Keymapper

Profil disimpan di `profiles/*.json` sejajar dengan `JessicaDeX.exe` (tersedia `fps_default.json` dan `moba_default.json`).

- **Aktifkan / Pilih Profil**: Klik tombol **Keymap** di sidebar untuk mengaktifkan engine, ganti profil, atur opasitas HUD (`0–100%`), atau tampilkan crosshair tengah.
- **Edit Kontrol**: Klik **Editor** untuk menambah, menggeser, mengubah ukuran WASD, mengganti tombol, merekam makro, mengisi `packageName` untuk auto-switch, atau menghapus (`Delete`) kontrol.
- **Pintasan**: `` ` `` atau `Esc` mengunci/melepas FPS Aim Lock; `F1` atau ``Ctrl+` `` menjeda keybind untuk chat; `F11` layar penuh; `Ctrl+Shift+H` tampil/sembunyikan HUD; `Ctrl+Shift+S` tangkapan layar.

## Keterbatasan

- **Wallpaper hitam di DeX**: `SemWallpaperManagerService` pada One UI 9.0 hanya memasang `ImageWallpaper` pada layar fisik, bukan virtual display.
- **Recent Apps di virtual display**: Membuka Recent Apps di virtual display dapat membuat `RecentsTransitionOverlay` macet. Gunakan taskbar DeX atau `Alt+Tab`. Jika macet, jalankan `adb shell am force-stop com.sec.android.app.launcher`.
- **DeX membutuhkan root**: ADB shell non-root tidak diizinkan membuat trusted virtual display desktop; gunakan mode Gaming untuk perangkat tanpa root.

## Build dari Source

### Server Android (JDK 17+, Android SDK API 37)

```sh
ANDROID_HOME=/path/to/Android/Sdk \
ANDROID_PLATFORM=37.0 \
ANDROID_BUILD_TOOLS=37.0.0 \
BUILD_DIR=server/build_manual \
./server/build_without_gradle.sh
```

### Windows x64 (Cross-Compile di Linux / WSL)

Membutuhkan `mingw-w64`, `mingw-w64-tools`, `libz-mingw-w64-dev`, `cmake`, `nasm`, `meson`, `ninja`, dan autotools:

```sh
./release/build_windows.sh 64
```

### Linux & Unit Test

```sh
# Build release
meson setup x --buildtype=release --strip -Dprebuilt_server=server/build_manual/scrcpy-server
ninja -C x

# Jalankan unit test
meson setup build-test --buildtype=debug -Dcompile_server=false
ninja -C build-test test
```

Lihat [QA_CHECKLIST.md](QA_CHECKLIST.md) untuk daftar uji perangkat nyata.

## Lisensi & Atribusi

- Berbasis [Genymobile/scrcpy](https://github.com/Genymobile/scrcpy) (Apache-2.0).
- Desain keymapper dan skema JSON diadaptasi dari [barry-ran/QtScrcpy](https://github.com/barry-ran/QtScrcpy) (Apache-2.0).
- Menggunakan [Dear ImGui](https://github.com/ocornut/imgui) (MIT) dan [nlohmann/json](https://github.com/nlohmann/json) (MIT).

Lihat [LICENSE](LICENSE).
