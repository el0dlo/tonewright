#!/bin/sh
# Installs the Arch package with a graphical password prompt (polkit) instead of sudo in a terminal.
set -e
cd "$(dirname "$0")/../.."
PKG=$(ls -t dist/tonewright-*.pkg.tar.zst 2>/dev/null | head -1)
[ -n "$PKG" ] || { (cd packaging/arch && makepkg -f) && mkdir -p dist && cp packaging/arch/tonewright-*.pkg.tar.zst dist/ && PKG=$(ls -t dist/tonewright-*.pkg.tar.zst | head -1); }
exec pkexec pacman -U --noconfirm "$(realpath "$PKG")"
