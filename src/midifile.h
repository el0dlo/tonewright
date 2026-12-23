// Standard MIDI Files: reading and writing.
#pragma once
#include "engine.h"
#include <QByteArray>
#include <QString>

struct MidiPart {
    std::string name;
    int channel = 0, program = 0;  // channel 9 is drums
    float vol = -1, pan = 0;       // vol -1 = not given in the file
    std::vector<Note> notes;       // start in beats from the beginning of the song
};
struct MidiSong {
    double tempo = 120;
    bool tempoChanges = false;     // the file changes tempo; only the first one is used
    std::vector<TimeSig> sigs{TimeSig()};
    std::vector<Marker> markers;
    std::vector<MidiPart> parts;
};
bool readMidi(const QByteArray& data, MidiSong& song, QString* err);
QByteArray writeMidi(const Project& pr);  // every instrument track, as heard: loops written out, notes cut at region ends
const char* patchForProgram(int program); // the closest built-in sound for a General MIDI instrument number
