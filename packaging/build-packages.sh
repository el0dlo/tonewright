#!/bin/sh
# Builds the packages of this source tree into dist/, each in a clean container (needs podman or docker):
#   packaging/build-packages.sh            all of them
#   packaging/build-packages.sh deb rpm    only these; possible are arch, deb, rpm and appimage
# JOBS sets how many compilers run at once for each package.
set -e
cd "$(dirname "$0")/.."
engine="$(command -v podman || command -v docker)" || { echo "Install podman or docker first." >&2; exit 1; }
[ $# -gt 0 ] || set -- arch deb rpm appimage
jobs="${JOBS:-$(nproc)}"
mkdir -p dist

run() {  # name, image, commands; the source arrives as a copy, so nothing is written to it
  echo "== $1"
  tar -c --exclude=./dist --exclude=./build --exclude=./.git --exclude=./rust/target --exclude=./packaging/arch/src --exclude=./packaging/arch/pkg \
      --exclude='*.pkg.tar.zst' --exclude=./packaging/aur/src --exclude=./packaging/aur/pkg . |
    "$engine" run --rm -i -v "$PWD/dist:/out" -e JOBS="$jobs" -e DEBIAN_FRONTEND=noninteractive "$2" sh -c "set -e; mkdir /work; tar -x -C /work; cd /work; exec </dev/null
$3"
}

ubuntu_packages="cargo qt6-base-dev portaudio19-dev libsndfile1-dev libasound2-dev libx11-dev liblilv-dev lv2-dev pkg-config cmake"
for kind in "$@"; do
  case "$kind" in
    arch) run arch docker.io/library/archlinux:base-devel "
      pacman -Syu --noconfirm --needed git cmake rust qt6-base portaudio libsndfile alsa-lib libx11 lilv lv2 hicolor-icon-theme
      useradd -m builder; chown -R builder /work; cd packaging/arch
      su builder -c 'makepkg -f --nodeps'; cp *.pkg.tar.zst /out/" ;;
    deb) run deb docker.io/library/ubuntu:24.04 "
      apt-get update; apt-get install -y --no-install-recommends build-essential file $ubuntu_packages
      cmake -S . -B build -DCMAKE_BUILD_TYPE=Release; cmake --build build -j\$JOBS
      QT_QPA_PLATFORM=offscreen ./build/tonewright --selftest; cd build; cpack -G DEB; cp *.deb /out/" ;;
    rpm) run rpm registry.fedoraproject.org/fedora:latest "
      dnf install -y gcc-c++ cmake rpm-build qt6-qtbase-devel portaudio-devel libsndfile-devel alsa-lib-devel libX11-devel lilv-devel lv2-devel cargo
      cmake -S . -B build -DCMAKE_BUILD_TYPE=Release; cmake --build build -j\$JOBS
      QT_QPA_PLATFORM=offscreen ./build/tonewright --selftest; cd build; cpack -G RPM; cp *.rpm /out/" ;;
    appimage) run appimage docker.io/library/ubuntu:22.04 "
      apt-get update; apt-get install -y --no-install-recommends build-essential file curl ca-certificates libgl1-mesa-dev $ubuntu_packages
      WORK=/appimage packaging/appimage/build.sh; cp *.AppImage /out/" ;;
    *) echo "Unknown package kind: $kind" >&2; exit 1 ;;
  esac
done
ls -l dist
