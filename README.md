<div align="center">

<img src="data/icons/hicolor/scalable/apps/tonewright.svg" width="128" alt="Tonewright Studio icon">

# Tonewright Studio

**Plug in. Play it. Play free.**

[![build](https://github.com/el0dlo/tonewright/actions/workflows/build.yml/badge.svg)](https://github.com/el0dlo/tonewright/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/el0dlo/tonewright?color=f5a524)](https://github.com/el0dlo/tonewright/releases/latest)
[![license](https://img.shields.io/badge/license-MIT-3ecf8e)](LICENSE)
![platform](https://img.shields.io/badge/platform-Linux-4f9cf5)

[Download](https://github.com/el0dlo/tonewright/releases/latest) · [User guide](https://github.com/el0dlo/tonewright/wiki) · [Report a problem](https://github.com/el0dlo/tonewright/issues)

<img src="docs/images/controls.png" alt="The main window: sound library, tracks, timeline, instrument controls and keyboard">

</div>

Tonewright Studio is a free, open-source music studio built for Linux. Pick a sound, play it from your
computer keyboard or a MIDI controller, stack up loops and recordings, shape them with effects, and export
a finished song. Every built-in instrument is synthesized live, so it is a small download with no sample
packs to install.

## Highlights

| | |
|---|---|
| 🎹 **Instruments** | Piano, electric piano, organ, analog synth, plucked strings and drum kits. 34 ready-made sounds, playable on all 128 MIDI keys. |
| 🎚️ **Sampler** | Load any WAV, FLAC, OGG or MP3 and play it across the keyboard, once or looped. |
| 🎛️ **Effects** | 16 built in: EQ, compressor, reverb, tempo delay, chorus, amp drive, phaser, tremolo, noise gate, flanger, de-esser, stereo tool, transient shaper, bitcrusher, auto filter and limiter. |
| 🔁 **Loops** | 61 original loops and melodies with preview and key selection. They arrive as notes you can edit. |
| 🎙️ **Recording** | Record MIDI performances or your microphone, and drag samples straight into the timeline or onto an instrument. |
| ✏️ **Editing** | Timeline with move, resize, loop, split, copy and reverse; piano roll with quantize, swing, humanise and scales; undo and redo. |
| 🕰️ **Metronome** | Tap the tempo, choose speed, sound and volume, or practise with a click that has its own tempo and gets faster. |
| 🥁 **MIDI controllers** | Plug in and play, with velocity, sustain pedal and pitch bend. Assign 16 pads in two banks, eight knobs and a joystick with **Learn**. |
| 🎶 **Smart pads** | Pads play drum hits on drum kits and chords or notes on everything else, or load a ready-made layout. |
| 📈 **Automation** | Draw or record changes over time for volume, pan, sends and every instrument or effect control. |
| 🎚️ **Mixer** | Shared effects, groups, sidechain compression and an EBU R 128 loudness meter. |
| ⏱️ **Time and pitch** | Stretch or transpose recordings, let them follow the tempo, and change the time signature anywhere. |
| 🔌 **Outside plugins** | Use instruments and effects in the CLAP, VST3 and LV2 formats. |
| 🤖 **AI review** | An assistant that supports MCP can read your songs and comment on them. It can never change them. |
| 🛟 **Safe work** | Autosave keeps unsaved work, even a take in progress, and offers it back after a crash. |
| 💾 **Export** | WAV, FLAC or Ogg Vorbis, one file per track, or a MIDI file, also from the command line. |

## Screenshots

**Piano roll**: click to add notes, drag to move them.

<img src="docs/images/piano-roll.png" alt="Piano roll editor">

**Loop library**: preview in any key, then drop into your song.

<img src="docs/images/loops.png" alt="Loop library">

**MIDI Controller**: see your pads, knobs and joystick, and choose what each one does.

<img src="docs/images/midi-controller.png" alt="MIDI Controller window">

## Platforms

| Platform | Status |
|---|---|
| 🐧 Linux | Available now |
| 🪟 Windows | Coming soon |
| 🍎 macOS | Coming soon |

## Install

Download the package for your distribution from the
[latest release](https://github.com/el0dlo/tonewright/releases/latest), then:

| Distribution | Command |
|---|---|
| Arch and derivatives | `sudo pacman -U ./tonewright-*.pkg.tar.zst` |
| Debian / Ubuntu | `sudo apt install ./tonewright-*.deb` |
| Fedora | `sudo dnf install ./tonewright-*.rpm` |
| Flatpak | `flatpak install ./tonewright-*.flatpak` |
| Any other (AppImage) | `chmod +x Tonewright_Studio-*.AppImage`, then double-click it |

The release packages are for 64-bit Intel/AMD (x86_64), built on Ubuntu 24.04, current Fedora and current
Arch. On an older or different distribution, use the AppImage or build from source.

If the AppImage reports that `libOpenGL.so.0` is missing, install `libopengl0` (Ubuntu, Debian) or `libglvnd-opengl` (Fedora).

To build the packages yourself, run `packaging/build-packages.sh` (needs Podman or Docker). They appear in `dist/`.
On Arch, `packaging/arch/install-gui.sh` builds and installs the package and asks for your password in a window.

### Build from source

    # Arch
    sudo pacman -S --needed base-devel cmake rust qt6-base portaudio libsndfile alsa-lib libx11 lilv lv2
    # Debian / Ubuntu
    sudo apt install build-essential cmake qt6-base-dev portaudio19-dev libsndfile1-dev libasound2-dev libx11-dev liblilv-dev lv2-dev cargo
    # Fedora
    sudo dnf install gcc-c++ cmake qt6-qtbase-devel portaudio-devel libsndfile-devel alsa-lib-devel libX11-devel lilv-devel lv2-devel cargo

    git clone https://github.com/el0dlo/tonewright.git
    cd tonewright
    ./install.sh        # installs into ~/.local, no root needed

Exporting and opening audio files run in a small Rust library ([rust/](rust)) that uses all CPU cores. Rust 1.73
or newer is enough; without it the app still builds and uses slower C++ code for those two jobs.

## Your first minute

1. Start **Tonewright Studio** from your app launcher, or run `tonewright --demo` to open the demo song.
2. Press <kbd>Space</kbd> to play.
3. Click a sound in the **Sound Library** and play it with the keys <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd> <kbd>F</kbd> <kbd>G</kbd>.
4. Open the **Loops** tab and double-click a loop to add it.
5. Choose **File → Export Song to Audio File…** when you are happy.

The [user guide](docs/USER_GUIDE.md) explains everything step by step.

## Good to know

This is an early release. A song has one tempo from start to end; it cannot change along the way yet.

## Contributing

Bug reports and pull requests are welcome. Run the built-in checks before sending a change:

    cmake -S . -B build && cmake --build build
    QT_QPA_PLATFORM=offscreen ./build/tonewright --selftest
    cargo test --release --manifest-path rust/Cargo.toml

[RELEASING.md](RELEASING.md) describes how versions are published.

## License

[MIT](LICENSE)
