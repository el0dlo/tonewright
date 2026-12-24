# Tonewright Studio user guide

[Main window](#the-main-window) · [First song](#make-your-first-song) · [Playing](#playing-instruments) ·
[Sounds and effects](#sounds-and-effects) · [Loops](#loops) · [Recording](#recording) ·
[Arranging](#arranging) · [Editing notes](#editing-notes) · [MIDI controllers](#midi-controllers) ·
[Saving and exporting](#saving-and-exporting) · [Shortcuts](#keyboard-shortcuts) · [Troubleshooting](#troubleshooting)

## The main window

![Main window](images/controls.png)

- **Top bar:** go to start, play, record, cycle, the position display (bar, beat, time), tempo, metronome and master volume.
- **Sound Library** (left): every built-in sound, by category.
- **Tracks:** one row per instrument or recording, with mute (M), solo (S), volume, pan and a level meter.
- **Timeline:** your song from left to right. The coloured blocks are called *regions*.
- **Lower panel:** three tabs. *Controls* shapes the sound, *Editor* edits notes, *Loops* holds ready-made patterns.
- **Keyboard** (bottom): click it, or use the computer keys printed on it.

The **Library** and **Keyboard** buttons at the top left hide those panels when you need more room.

## Make your first song

1. Choose **File → New Project**. You start with one piano track.
2. Open the **Loops** tab, set the filter to *Drums*, select a loop and click **Preview**.
3. Double-click the loop. It lands at the playhead on a new drum track.
4. Press <kbd>Return</kbd> to go back to the start, then add a *Bass* loop and a *Keys* loop the same way.
5. Drag the **upper-right edge** of each region to repeat it for as long as you like.
6. Press <kbd>Space</kbd> to listen, and balance the tracks with their volume sliders.
7. Choose **File → Export Song to Audio File…**

To learn from a finished arrangement, choose **File → New from Demo Song**.

## Playing instruments

Select a track; whatever you play uses that track's sound.

- **Computer keyboard:** <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd> <kbd>F</kbd> <kbd>G</kbd> <kbd>H</kbd> <kbd>J</kbd> <kbd>K</kbd> <kbd>L</kbd> <kbd>;</kbd>
  are white keys and <kbd>W</kbd> <kbd>E</kbd> <kbd>T</kbd> <kbd>Y</kbd> <kbd>U</kbd> <kbd>O</kbd> <kbd>P</kbd> are black keys.
  <kbd>Z</kbd> and <kbd>X</kbd> move down and up an octave. Turn this off with **View → Musical Typing**.
- **MIDI keyboard:** plug it in at any time and it connects by itself. Velocity, sustain pedal and pitch bend work.
  Other programs that send MIDI stay silent until you tick them in **View → MIDI Inputs**.
  If the keys are too quiet or all equally loud, choose another **View → Keyboard Touch**.
- **Mouse:** click the on-screen keys.

## Sounds and effects

Click a sound in the Sound Library to change the selected track. In the **Controls** tab:

- Drag a knob up or down to change it. Hold <kbd>Shift</kbd> for fine steps; double-click to reset it.
- Click **Add Effect** to add an effect. Sound flows through effects from left to right.
- **ON** switches an effect off and on; **✕** removes it.

**Use your own samples:** choose *Sampler* in the library, click **Load Sample…** in Controls and pick an audio
file. *Root Note* is the key that plays it at its original pitch. *Looping Sampler* repeats while you hold a key.

## Loops

![Loops tab](images/loops.png)

- Filter by category, pick a **Key**, and click **Preview** to hear the selected loop at your song's tempo.
- Double-click a loop, or click **Add at Playhead**, to place it at the start of the current bar.
- Loops marked *(major)* are written to fit together. The others are in a minor key. The Key menu moves
  melodic loops; drums stay as they are.
- Loops become ordinary notes, so you can change them in the Editor.

## Recording

**An instrument:** select its track, move the playhead, press <kbd>R</kbd> and play. Press <kbd>Space</kbd> to
stop. Your performance appears as a region. Use the metronome button to hear a click.

**A microphone or line input:** click **+ Track → Audio**, select the new track and press <kbd>R</kbd>. The app
records your system's default input, so choose the microphone in your desktop's sound settings first. Wear
headphones to keep the speakers out of the recording. Recordings are stored in `Tonewright/Recordings` inside
your Music folder.

**An existing file:** drag it from your file manager onto the timeline, or use **File → Import Audio File…**

### Tempo and metronome

Type a tempo into the **BPM** box (decimals are fine), turn the mouse wheel over it, or press **Tap** or <kbd>/</kbd> in
time with the music. A pad of your MIDI controller can tap the tempo too: assign **Tap tempo** to it.

<kbd>M</kbd> switches the metronome on and off. Right-click its button, or choose **Transport → Metronome Settings…**, to
change how often it clicks (from once per bar to four times per beat), its sound, its volume and the first beat of the bar.
Clicks are never part of an exported song.

**Practice without the song:** the same window has a practice click that runs while the song is stopped. It can have its
own tempo, which leaves the song alone, and can get faster every few bars.

### Count-in and takes

The **1 2 3 4** button counts one bar before recording starts; **Transport → Count-in Before Recording** offers two.

With cycle on, every time round becomes a new take of the same region. Recording audio again from the same place also
adds a take. Click the **Take** label on the region to choose, rename or delete takes. Split the region to use a
different take for each part. Drums are added to one pattern instead; change this under **Transport → Recording in a Cycle**.

## Arranging

| To do this | Do that |
|---|---|
| Create an empty region | Double-click an empty spot on an instrument track |
| Move a region | Drag it, also between tracks of the same kind |
| Change its length | Drag the **lower-right** edge |
| Repeat it | Drag the **upper-right** edge (note regions) |
| Split it | Select it, place the playhead, press <kbd>Ctrl</kbd>+<kbd>T</kbd> |
| Duplicate / delete it | <kbd>Ctrl</kbd>+<kbd>D</kbd> / <kbd>Delete</kbd> |
| Cut / copy / paste it | <kbd>Ctrl</kbd>+<kbd>X</kbd> / <kbd>C</kbd> / <kbd>V</kbd>; it is pasted at the playhead on the selected track |
| Play it backwards | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>R</kbd>; again turns it back |
| Copy a whole track | Right-click the track → **Duplicate Track** |
| Cycle a section | Drag in the strip at the very top of the ruler |
| Zoom / scroll sideways | <kbd>Ctrl</kbd>+wheel / <kbd>Shift</kbd>+wheel |
| Place without snapping | Hold <kbd>Alt</kbd> while dragging |

Right-click a region or a track header for more options, such as renaming and colours.

### Dragging samples in

Drag audio files from your file manager:

- **onto the timeline**: a preview shows where they will land and how long they are. Over an audio track the first file
  joins that track; other files get tracks of their own. Hold a file at the right edge to move further along.
- **onto the Controls tab**: the file becomes an instrument you can play from the keyboard.
- **anywhere else in the window**: a new track at the playhead.

MIDI files and `.twproj` projects can be dropped too.

### Length of the song

The timeline starts with 64 bars. When a region, a recording or a file you are dragging reaches the end, it grows by
10 seconds, as often as needed. There is no limit.

### Stretch and pitch

Right-click an audio region and choose **Stretch and Pitch…** to change its length, tempo or pitch, or hold
<kbd>Ctrl</kbd> while dragging its right edge. The original recording is never changed. Tick the box in the dialog
to let a region follow the song tempo.

### Time signatures

Click the **4/4** button next to the tempo to choose the time signature of the song. To change it in the middle,
right-click the ruler at that bar.

## Automation

Automation changes a control while the song plays.

- Click **A** on a track and choose what to change: volume, pan, a send, or any instrument or effect control.
  You can also right-click a knob and choose **Show Automation**.
- Click the line to add a point, drag to move it, right-click to remove it.
- Or press **W** in the toolbar, play, and move any knob or fader: the movement is written down.

A knob with a blue ring is being moved by automation.

## Mixer

The **Mixer** tab has one strip for every track.

- **Shared effects**: add one with **+ Shared Effect**, then turn up the send knob of each track that should use it.
- **Groups**: add an *Empty Group* and choose it instead of *Master* at the top of a strip to control several tracks with one fader.
- **Sidechain**: on a compressor, choose another track under **Reacts to**. A bass that reacts to the drums gets quieter on every hit.
- **Loudness**: the master strip shows loudness in LUFS and the true peak. Many streaming services play music at about -14 LUFS.

## Outside plugins

Tonewright can use CLAP, VST3 and LV2 plugins installed on your computer, for example from your distribution's
packages. Open **Outside Instruments…** below the sound library, or **Add Effect → Outside Plugin…**.
**Open Its Window** shows the plugin's own controls. On Wayland desktops this needs XWayland.

If a plugin stops a project from opening, start with `tonewright --without-plugins song.twproj`. The plugin's settings stay
in the project. Windows plugins do not work.

## Editing notes

Double-click a region to open it in the **Editor**.

![Piano roll](images/piano-roll.png)

| To do this | Do that |
|---|---|
| Add a note | Click an empty spot |
| Move a note / change its length | Drag it / drag its right edge |
| Delete a note | Right-click it |
| Select several | <kbd>Shift</kbd>+drag a box |
| Nudge the selection | Arrow keys; <kbd>Shift</kbd>+up or down moves an octave |
| Change loudness | Select notes, then move **Velocity** |
| Tidy the timing | **Quantize** (<kbd>Q</kbd>) snaps notes to the **Grid** |
| Copy notes | <kbd>Ctrl</kbd>+<kbd>C</kbd>, then <kbd>Ctrl</kbd>+<kbd>V</kbd> pastes at the playhead |
| Change the feel | **Notes** → Swing, Humanise, Connect Notes, Twice or Half as Fast |

These change the selected notes, or all of them if none are selected. **Scale** highlights the notes of a key, and
**Notes → Move into the Scale** corrects notes outside it.

On drum tracks the rows show drum names instead of piano keys.

## MIDI controllers

Click **MIDI Controller** or press <kbd>Ctrl</kbd>+<kbd>M</kbd>.

![MIDI Controller window](images/midi-controller.png)

The picture lights up as you play. The defaults suit small keyboards with eight pads and eight knobs, and any
control can be changed:

1. Click a pad, knob or joystick direction in the picture. **BANK A / B** switches between the two sets of pads.
2. If it does not react to your hardware, click **Learn** and touch the real control.
3. Choose what it **Does** and adjust the options below.

- **Pads** can play drum hits, notes or chords, run the transport, undo, switch tracks, mute and solo. *Automatic*
  pads play drums on a drum kit and chords or notes on everything else.
- **Knobs** can follow the selected instrument (*Smart control*), or set one parameter, volume, pan, master volume or tempo.
- **The joystick** bends pitch left and right (up to ±12 semitones), for every sound you play with the keys or pads,
  drums and samples too, and adds modulation up and down. Both can be reassigned.
- **Load pad layout…** sets all 16 pads at once. **Reset to Defaults** starts over.

Assignments are saved automatically and apply to every project.

## Saving and exporting

- <kbd>Ctrl</kbd>+<kbd>S</kbd> saves a `.twproj` project. It refers to recordings and samples by location, so keep
  those files where they are.
- **File → Export Song to Audio File…** (<kbd>Ctrl</kbd>+<kbd>E</kbd>) writes WAV, FLAC or Ogg Vorbis. The file
  extension you type decides the format.
- Without opening a window: `tonewright --render song.twproj song.wav`

**One file per track.** **File → Export Each Track as Its Own File…** makes a new folder of files that all start at the
beginning of the song, so they line up in any other program.

**MIDI files.** **File → Import MIDI File…** (or drag one into the timeline) adds its tracks; **Export MIDI File…** saves
the notes, tempo and time signatures.

**After a crash.** Unsaved work is kept every ten seconds, including a recording in progress. The next start offers to recover it.

From the command line: `tonewright --export-tracks song.twproj folder flac` and `tonewright --export-midi song.twproj song.mid`.

## Let an AI assistant review your songs

Assistants that support the Model Context Protocol (MCP) can read your songs. They can list your songs, read tracks, settings
and notes, and measure loudness, peaks and frequency balance. They **cannot change anything**, and only see `.twproj` files in the folder you choose.

**Help → Let an AI Assistant Review Your Songs…** shows the command to add to your assistant. With Claude Code, for example:

    claude mcp add tonewright -- tonewright --mcp ~/Music

Then ask something like “Review the mix of my latest song”. The assistant reads the last saved version, so save first.
What it reads is sent to the assistant's provider. Outside plugins are not started, so their sound is not measured.

## Keyboard shortcuts

| Key | Action | Key | Action |
|---|---|---|---|
| <kbd>Space</kbd> | Play / stop | <kbd>Ctrl</kbd>+<kbd>N</kbd> / <kbd>O</kbd> / <kbd>S</kbd> | New / open / save |
| <kbd>Return</kbd> | Go to start | <kbd>Ctrl</kbd>+<kbd>Z</kbd> | Undo |
| <kbd>R</kbd> | Record | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Z</kbd> | Redo |
| <kbd>C</kbd> | Cycle on / off | <kbd>Ctrl</kbd>+<kbd>D</kbd> | Duplicate region |
| <kbd>M</kbd> | Metronome | <kbd>Ctrl</kbd>+<kbd>T</kbd> | Split at playhead |
| <kbd>B</kbd> / <kbd>N</kbd> / <kbd>V</kbd> | Controls / Editor / Loops | <kbd>Ctrl</kbd>+<kbd>I</kbd> / <kbd>E</kbd> | Import / export audio |
| <kbd>Q</kbd> | Quantize | <kbd>Ctrl</kbd>+<kbd>M</kbd> | MIDI Controller |
| <kbd>/</kbd> | Tap tempo | <kbd>Ctrl</kbd>+<kbd>X</kbd> / <kbd>C</kbd> / <kbd>V</kbd> | Cut / copy / paste |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>M</kbd> | Metronome settings | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>R</kbd> | Reverse region |
| | | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>D</kbd> | Duplicate track |

## Troubleshooting

**No sound.** The bottom-right corner shows the audio device in use. If it says there is none, check that sound
works in other apps and restart Tonewright. On PipeWire systems, install `pipewire-alsa`. Also check that the
track is not muted and that no other track is soloed.

**Notes play by themselves.** The bottom-right corner names every keyboard or program that can play. Untick the ones you
do not want in **View → MIDI Inputs**. The computer keyboard also plays notes while the Tonewright window is active; turn
that off with **View → Musical Typing**.

**My MIDI keyboard does nothing.** Its name should appear in the bottom-right corner. If not, check that it is
ticked in **View → MIDI Inputs**, try another cable or USB port, and run `cat /proc/asound/seq/clients` to see
whether Linux detects it.

**A pad or knob does the wrong thing.** Open the MIDI Controller window. *Last received* shows what the control
sends; use **Learn** to assign it.

**The computer keyboard does not play notes.** Click the timeline first, and check that **View → Musical Typing** is on.

**Recording is refused.** Audio tracks need an input device. Connect a microphone, then restart the app.

**Something else?** [Open an issue](https://github.com/el0dlo/tonewright/issues) with your distribution and what you did.
