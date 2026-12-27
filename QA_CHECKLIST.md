# JessicaDeX Field QA Checklist

Use this checklist before tagging a public release.

## 1. Connectivity & Launcher
- [ ] **USB ADB:** Plug phone → model, Android version, `USB` badge, and `Root` / `Non-root` appear automatically within 2s.
- [ ] **Wireless ADB (`adb pair` + `Link`):** Pair Android 11+ via `Pair` modal (IP:Port + 6-digit code), then `Link` → status badge shows **`Wi-Fi`** (including mDNS `adb-tls-connect` serials).
- [ ] **Themes & DPI:** Toggle Dark/Light mode + all 5 accent palettes + EN/ID language at Windows 100%, 125%, and 150% DPI scaling; verify 3D raised cards and text contrast.

## 2. Samsung DeX Mode (Root)
- [ ] Launch at 1080p/160, 1440p/200, and Custom resolution; verify mouse/keyboard UHID input and unobstructed desktop (no sidebar).
- [ ] **Phone screen modes:** Test `On`, `Dim` (AMOLED low brightness, no FPS throttle), and `Off`.
- [ ] **Auto-restore:** Exit normally AND force-disconnect USB mid-session → verify phone brightness and `Settings.Global` DeX keys restore cleanly.

## 3. Gaming Mode & Keymapper
- [ ] **FPS Profile (30–60 min soak test):** Aim Lock (`~`), WASD movement, drag-fire (`LMB`), ADS (`RMB`), Free-Look (`Alt`), `F1` chat pause, `F11` fullscreen, `Ctrl+Shift+H` HUD toggle.
- [ ] **MOBA Profile:** Directional skill-aim (`KMT_MOBA_SKILL`) tracks cursor direction from center and casts on release.
- [ ] **Macro Recorder:** Open Editor → `Record Macro (Click)` → click 3+ points → `Stop Macro` → bind key → verify sequential tap playback.
- [ ] **Auto-switch Profile:** Set `packageName` in 2 profiles (e.g. `com.mobile.legends` & `com.tencent.ig`), switch games on phone → verify automatic profile switch toast.
- [ ] **Physical Gamepad:** Connect Xbox/PS/USB gamepad → Left Stick moves joystick, Right Stick rotates camera, `RT`/`LT` fire/ADS, `ABXY` trigger bound keys.
- [ ] **Sidebar & Aspect Ratio:** Collapse and expand sidebar repeatedly → window aspect ratio updates without black gaps or stretching.

## 4. Recording & Screenshots
- [ ] Enable `Record MP4` in Launcher → verify red `REC` badge in sidebar → exit session → play MP4 in `recordings/` (video + audio synced).
- [ ] Capture screenshot (`Ctrl+Shift+S` or sidebar camera) → verify PNG in `screenshots/`.
