#!/bin/sh
# Builds the Arch package of this source tree if needed and installs it, asking for the password in a window (polkit).
set -e
cd "$(dirname "$0")/../.."
version="$(sed -n 's/^project(tonewright VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
find_package() { ls -t dist/tonewright-"$version"-*.pkg.tar.zst 2>/dev/null | head -1; }
pkg="$(find_package)"
# never install an older version, or a package made before the last change to the source
if [ -z "$pkg" ] || [ -n "$(find CMakeLists.txt src rust/src data third_party packaging/arch/PKGBUILD -newer "$pkg" -type f | head -1)" ]; then
  echo "Building Tonewright Studio $version…"
  (cd packaging/arch && makepkg -f)
  mkdir -p dist
  cp packaging/arch/tonewright-"$version"-*.pkg.tar.zst dist/
  pkg="$(find_package)"
fi
echo "Installing $pkg"
exec pkexec pacman -U --noconfirm "$(realpath "$pkg")"
