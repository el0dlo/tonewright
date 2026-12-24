// Studio: the application model shared by all UI widgets. Owns the engine, selection,
// undo history and project file handling.
#pragma once
#include "engine.h"
#include "host.h"
#include "patches.h"
#include <sndfile.h>
#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QLockFile>
#include <QObject>
#include <QSize>
#include <QString>
#include <future>
#include <map>
#include <mutex>
#include <vector>
class QTimer;

// One physical control of a MIDI controller (pad or knob) and what it does in the app.
struct MidiSlot {
    bool knob = false;
    int type = -1, ch = 0, num = 0;  // incoming signal: type -1 unassigned, 0 note, 1 control change, 2 pitch-bend axis
    QString action;                  // pads: auto chord note play record rewind loop metronome tap undo redo prevTrack nextTrack mute solo none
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

// A stretched and pitched copy (stretch.cpp). stretch 2 = twice as long.
std::shared_ptr<AudioData> shapeAudio(const AudioData& in, double stretch, float semitones, int sr, bool reversed = false);

class Studio : public QObject {
    Q_OBJECT
public:
    explicit Studio(QObject* parent = nullptr);
    ~Studio() override { closeTake(false); }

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

    // Autosave: while there are unsaved changes a copy is kept in autosaveDir(). It is removed when the project is saved
    // or closed normally, so a copy left behind by a program that no longer runs means there is work to recover.
    struct Recovery { QString file, name, original; QDateTime when; };
    static QString autosaveDir();
    void autosave();
    void endAutosave();  // the project was saved or deliberately discarded
    static QList<Recovery> recoverable();
    bool recover(const Recovery& r, QString* err);
    static void discard(const Recovery& r);

    // Stretch and pitch of audio regions (stretch.cpp)
    void updateShapes();   // starts what is missing in the background
    void finishShaping();  // waits until every region has its final sound; call before exporting
    bool isShaping() const { return !shaping.empty(); }
    static void reshape(Clip& c, double stretch, float pitch);  // caller holds the lock and commits

    // Mixer
    int addBus(const QString& kind);  // "reverb", "delay", "chorus" or "" for an empty group
    void setSend(int track, int bus, float level);
    void showAutomation(int track, const std::string& target);  // draws it on the track; empty = hide
    void removeAutomation(int track, const std::string& target);
    static QString targetName(Track& t, const std::string& target);  // "Cutoff" for an automation lane
    float targetValue(Track& t, AutoLane& l) const;                  // the control's own setting, 0..1
    // While on, moving any control during playback writes automation.
    bool autoWrite = false;
    void writeAutomation();  // call regularly during playback
    static void simplify(std::vector<AutoPoint>& p, float tolerance);

    // Outside plugins. The first two return false and a reason if the plugin cannot be used.
    bool useInstrument(int track, const PluginInfo& p, QString* err);
    bool addOutsideEffect(int track, const PluginInfo& p, QString* err);
    void idleHosts();  // call about 30 times a second
    Hosts hosts;

    // Markers name places in the song.
    void addMarker(double beat, const QString& name);  // empty: "Marker 1", "Marker 2" …
    void sortMarkers();                                // after one was moved
    void toMarker(int direction);                      // plays on from the next (1) or previous (-1) one
    float regionPeak(const Clip& c) const;             // loudest sample of the part that is heard, before the region's gain
    bool crossfade();                                  // the selected region with its neighbours

    static bool parseTimeSig(const QString& text, QSize& out);  // "7/8" -> 7, 8
    void setTimeSig(int bar, int num, int den);                 // from this bar on; num 0 removes a change

    bool importMidi(const QString& path, QString* err);
    bool exportMidi(const QString& path, QString* err);

    int addTrack(Track::Type type, const QString& patch, const QString& name = QString());
    void deleteTrack(int i);
    int duplicateTrack(int i);  // with its sound, effects and regions; returns the new one or -1

    // Editing (edit.cpp)
    void tapTempo();            // sets the tempo of the song after two or more calls in time
    double tapNow();            // the same for another use: returns the tempo, 0 = not known yet
    double tapBpm(double ms);   // with the time of the tap
    bool copyRegion();
    bool pasteRegion(double at);  // onto the selected track
    bool reverseRegion();
    std::vector<Note> copiedNotes;  // from the note editor; the first one starts at 0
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
    void setMidiSource(const QString& name, bool on);     // which keyboards and programs may play; remembered
    void setKeyTouch(int touch);  // Engine::Touch; remembered
    void resetMidiMap();
    int resolveTrack(int t);
    Param* slotParam(const MidiSlot& s);
    QString slotSummary(int i);
    QString slotSignal(int i) const;

signals:
    void lanesChanged();  // automation was written or removed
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
    std::vector<double> taps;
    int tapStep = -1;  // undo step made by the taps so far
    std::unique_ptr<Clip> copied;
    double copiedTempo = 120;
    std::unique_ptr<QLockFile> autosaveLock;  // shows other instances that this one is still running
    QString autosaveFile;
    QByteArray autosaved;
    SNDFILE* takeFile = nullptr;  // audio being recorded, written along the way
    size_t takeFrames = 0;
    void closeTake(bool remove);
    struct ShapeJob { std::shared_ptr<AudioData> src; double stretch; float pitch; bool reversed = false; std::promise<std::shared_ptr<AudioData>> done; std::future<std::shared_ptr<AudioData>> result; };
    std::vector<std::shared_ptr<ShapeJob>> shaping;
    QTimer *shapeTimer = nullptr, *settle = nullptr;
    void collectShapes(bool wait);
    std::map<std::pair<int, std::string>, float> written;  // last seen control settings while writing automation
    std::map<std::pair<int, std::string>, double> writtenAt;
    bool writing = false;
    bool hostEdits = false; qint64 hostEditAt = 0;  // something was changed in a plugin's own window
    std::vector<QByteArray> history;
    int undoIdx = -1;
    void resetHistory();
    void loadMidiMap();
    void saveMidiMap();
    void claimPadNotes();
    QJsonObject midiInputs;  // by name: switched on or off by the user
    void runPad(MidiSlot& s, bool press, bool release, int vel);
    void runKnob(MidiSlot& s, float t);
};
