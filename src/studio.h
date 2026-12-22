// Studio: the application model shared by all UI widgets. Owns the engine, selection,
// undo history and project file handling.
#pragma once
#include "engine.h"
#include "patches.h"
#include <QByteArray>
#include <QObject>
#include <QString>
#include <mutex>
#include <vector>

// One physical control of a MIDI controller (pad or knob) and what it does in the app.
struct MidiSlot {
    bool knob = false;
    int type = -1, ch = 0, num = 0;  // incoming signal: type -1 unassigned, 0 note, 1 control change, 2 pitch-bend axis
    QString action;                  // pads: auto chord note play record rewind loop metronome undo redo prevTrack nextTrack mute solo none
                                     // knobs: smart instParam trackVol trackPan masterVol tempo none
                                     // joystick: bend (index = range in semitones - 1), mod, or any knob action
    int track = -1;                  // -1 selected track, -2 first drum track, >= 0 fixed track
    int pitch = 36, index = 0, mode = 0;
    int altPitch = 60, chord = 0;    // "auto"/"chord": root note and chord type (0 = single note)
    std::vector<int> heldNotes;      // runtime: what this pad is sounding
    QString param;
    float lo = 0, hi = 1;
    bool invert = false;
    int last = 0, heldTrack = -1;    // runtime
};

class Studio : public QObject {
    Q_OBJECT
public:
    explicit Studio(QObject* parent = nullptr);

    Engine eng;
    QString filePath;
    bool dirty = false;
    int selClipTrack = -1, selClip = -1;

    int selTrack() const { return eng.selTrack.load(); }
    int trackCount() const { return (int)eng.proj.tracks.size(); }
    Track* track(int i) { return i >= 0 && i < trackCount() ? eng.proj.tracks[i].get() : nullptr; }
    Track* curTrack() { return track(selTrack()); }
    Clip* curClip();
    std::unique_lock<std::mutex> lock() { return std::unique_lock<std::mutex>(eng.mtx); }

    void selectTrack(int i);
    void selectClip(int t, int c);

    // Call after an edit. structural = tracks, patches or effect chains changed.
    void commit(bool structural = false);
    void touch() { emit contentChanged(); }  // repaint during a drag, no undo step
    bool canUndo() const { return undoIdx > 0; }
    bool canRedo() const { return undoIdx + 1 < (int)history.size(); }
    void undo();
    void redo();

    void newProject(bool demo = false);
    bool load(const QString& path, QString* err);
    bool save(const QString& path, QString* err);
    QByteArray serialize();
    bool deserialize(const QByteArray& data, QString* err = nullptr);

    int addTrack(Track::Type type, const QString& patch, const QString& name = QString());
    void deleteTrack(int i);
    void setPatch(int trackIdx, const QString& patch);
    bool importAudio(const QString& path, int trackIdx, double beat, QString* err);
    int addLoop(const QString& loopName, double beat, int transpose = 0);
    void previewLoop(const QString& loopName, int transpose = 0);  // empty name stops the preview
    QString previewing;
    bool loadSample(int trackIdx, const QString& path, QString* err);

    void togglePlay();
    void stop();
    void toggleRecord();
    QString recordingsDir();

    // MIDI controller mapping: slots 0-7 pads of bank A, 8-15 knobs, 16 joystick left/right, 17 joystick up/down,
    // 18-25 pads of bank B.
    static constexpr int NSLOTS = 26;
    static bool isPad(int i) { return i < 8 || i >= 18; }
    static const QStringList& chordNames();
    static std::vector<int> chordNotes(int root, int chord);
    void applyPadPreset(int preset);  // 0 automatic, 1 drums, 2 chords and notes, 3 transport
    MidiSlot pads[NSLOTS];
    int learnSlot = -1;
    bool persistMap = true;                               // false: keep changes in memory only
    void handleMidi(int type, int ch, int num, int val);  // UI thread
    void setLearn(int slot);                              // -1 cancels
    void midiMapEdited();                                 // call after changing a slot
    void resetMidiMap();
    int resolveTrack(int t);
    Param* slotParam(const MidiSlot& s);
    QString slotSummary(int i);
    QString slotSignal(int i) const;

signals:
    void structureChanged();  // rebuild track headers and plugin panels
    void contentChanged();    // clips / notes changed: repaint
    void selectionChanged();
    void transportChanged();
    void message(const QString& text);
    void controlsChanged();                    // a controller moved a volume / parameter
    void midiActivity(int slot, int value, bool on);
    void midiRaw(int type, int ch, int num, int val);
    void midiMapChanged();

private:
    std::vector<QByteArray> history;
    int undoIdx = -1;
    void resetHistory();
    void loadMidiMap();
    void saveMidiMap();
    void runPad(MidiSlot& s, bool press, bool release, int vel);
    void runKnob(MidiSlot& s, float t);
};
