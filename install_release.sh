#!/usr/bin/env bash
set -e

BUILDDIR=build-auto
LOCAL_SERVER=server/build_manual/scrcpy-server

if [[ ! -f "$LOCAL_SERVER" ]]; then
    echo "[JessicaDeX] Custom scrcpy-server not found at $LOCAL_SERVER"
    echo "[JessicaDeX] Build it first with:"
    echo "  ANDROID_HOME=/path/to/Android/Sdk ANDROID_PLATFORM=37.0 ANDROID_BUILD_TOOLS=37.0.0 BUILD_DIR=server/build_manual ./server/build_without_gradle.sh"
    exit 1
fi

echo "[JessicaDeX] Building client with local custom server ($LOCAL_SERVER)..."
rm -rf "$BUILDDIR"
meson setup "$BUILDDIR" --buildtype=release --strip -Db_lto=true \
    -Dprebuilt_server="$LOCAL_SERVER"
cd "$BUILDDIR"
ninja

echo "[JessicaDeX] Installing (sudo)..."
sudo ninja install
