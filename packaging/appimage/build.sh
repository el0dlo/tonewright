#!/bin/sh
# Builds Tonewright_Studio-<version>-x86_64.AppImage in the current folder: one file that runs on most distributions.
# Run it on the oldest system the result should work on. Releases use Ubuntu 22.04 with these packages:
#   build-essential cmake cargo curl file pkg-config qt6-base-dev libgl1-mesa-dev portaudio19-dev libsndfile1-dev
#   libasound2-dev libx11-dev liblilv-dev lv2-dev
set -e
src="$(cd "$(dirname "$0")/../.." && pwd)"
work="${WORK:-$PWD/appimage-build}"
version="$(sed -n 's/^project(tonewright VERSION \([0-9.]*\).*/\1/p' "$src/CMakeLists.txt")"
mkdir -p "$work"

fetch() {  # name, address, checksum
  [ -f "$work/$1" ] || curl -fsSL -o "$work/$1" "$2"
  echo "$3  $work/$1" | sha256sum -c -
  chmod +x "$work/$1"
}
site=https://github.com/linuxdeploy
fetch linuxdeploy-x86_64.AppImage $site/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage \
  c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
fetch linuxdeploy-plugin-qt-x86_64.AppImage $site/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage \
  15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724

cmake -S "$src" -B "$work/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$work/build" -j"$(nproc)"
[ -n "$SKIP_CHECK" ] || QT_QPA_PLATFORM=offscreen "$work/build/tonewright" --selftest

rm -rf "$work/AppDir"
DESTDIR="$work/AppDir" cmake --install "$work/build"
install -Dm644 "$src/LICENSE" "$work/AppDir/usr/share/licenses/tonewright/LICENSE"
# The window goes through X11 (XWayland on Wayland desktops), which is also what plugin windows need.
mkdir -p "$work/AppDir/apprun-hooks"
cat > "$work/AppDir/apprun-hooks/tonewright.sh" <<'HOOK'
case "$QT_QPA_PLATFORM" in offscreen*|minimal*) ;; *) export QT_QPA_PLATFORM=xcb ;; esac
HOOK

cd "$work"
export QMAKE="${QMAKE:-/usr/lib/qt6/bin/qmake}" EXTRA_PLATFORM_PLUGINS=libqoffscreen.so APPIMAGE_EXTRACT_AND_RUN=1
export LINUXDEPLOY_OUTPUT_VERSION="$version" LDAI_OUTPUT="Tonewright_Studio-$version-x86_64.AppImage"
# PortAudio needs a JACK library to start, which many systems do not have, so it is included.
jack="$(ldconfig -p | sed -n 's/.*libjack\.so\.0 .*x86-64.*=> //p' | head -1)"
./linuxdeploy-x86_64.AppImage --appdir AppDir ${jack:+--library "$jack"} --plugin qt --output appimage \
  --desktop-file AppDir/usr/share/applications/tonewright.desktop --icon-file AppDir/usr/share/icons/hicolor/scalable/apps/tonewright.svg
cd - >/dev/null
mv "$work/$LDAI_OUTPUT" .
echo "Made $LDAI_OUTPUT"
