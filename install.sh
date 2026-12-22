#!/bin/sh
# Build Tonewright Studio and install it (default: ~/.local, no root needed).
set -e
cd "$(dirname "$0")"
PREFIX="${PREFIX:-$HOME/.local}"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX"
cmake --build build -j"$(nproc)"
cmake --install build
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$PREFIX/share/applications" 2>/dev/null || true
echo "Installed to $PREFIX/bin/tonewright"
case ":$PATH:" in *":$PREFIX/bin:"*) ;; *) echo "Note: $PREFIX/bin is not in your PATH." ;; esac
