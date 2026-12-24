// Project model and real-time audio engine.
#pragma once
#include "loudness.h"
#include "plugin.h"
#include <sndfile.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

struct AudioData {
    static constexpr int PEAK = 256;  // frames per waveform-overview bucket
    std::string path;
    std::vector<float> L, R;
    std::vector<float> pmin, pmax;
    double stretch = 1; float pitch = 0; bool reversed = false;  // how it was changed, for processed copies
    size_t frames() const { return L.size(); }
    void buildPeaks();
};
std::shared_ptr<AudioData> loadAudio(const std::string& path, int sr, std::string* err = nullptr);
SNDFILE* openAudioFile(const std::string& path, int sr, std::string* err);  // for writing; format from the extension
SNDFILE* openStemFile(const std::string& path, int sr, std::string* err);
bool useRustMedia();  // Rust export and import (src/media.cpp) are built in and not switched off
std::shared_ptr<AudioData> convertAudio(const std::vector<float>& raw, size_t frames, int channels, int fileRate, int sr);
bool writeAudio(const std::string& path, const std::vector<float>& L, const std::vector<float>& R, int sr,
                std::string* err = nullptr);

struct Note {
    double start = 0, len = 1;  // beats, relative to the clip
    int pitch = 60;
    float vel = 0.8f;
    bool sel = false;
};

// One of several recordings of the same passage.
struct Take {
    std::string name;
    std::vector<Note> notes;
    std::shared_ptr<AudioData> audio;
    double audioOffset = 0;
};

struct Clip {
    double start = 0, len = 4;  // beats on the timeline
    double contentLen = 4;      // MIDI: content repeats every contentLen beats when len is longer
    std::string name;
    std::vector<Note> notes;
    std::shared_ptr<AudioData> audio;
    double audioOffset = 0;  // seconds into the sound as it is played, so after stretching
    float gain = 1;
    // audio regions: length compared with the file (2 = twice as long) and pitch change in semitones
    double stretch = 1;
    float pitch = 0;
    bool reversed = false;              // plays backwards; audioOffset then counts from the end of the file
    bool followTempo = false;           // stretches along when the song tempo changes
    std::shared_ptr<AudioData> shaped;  // the audio with both applied; empty while neither is used
    double fadeIn = 0, fadeOut = 0;     // audio regions: beats
    bool joinL = false, joinR = false;  // runs on from or into the region next to it (after a split): no gap at the edge
    // Recordings of the same passage. The one in use lives in the fields above; its own entry only keeps the name.
    std::vector<Take> takes;
    int take = 0;

    bool isAudio() const { return (bool)audio; }
    bool isShaped() const { return audio && (reversed || std::fabs(stretch - 1) > 1e-6 || std::fabs(pitch) > 1e-4f); }
    const AudioData& sound() const { return shaped ? *shaped : *audio; }
    void useTake(int i);
    void dropTake(int i);
    void fades(double& in, double& out) const;  // as they are heard: shorter if the region is too short for both
};

// Automation: how one control moves over time. Values are 0..1 from the control's lowest to highest setting.
struct AutoPoint { double beat; float v; };
struct AutoLane {
    std::string target;  // "vol", "pan", "send:<bus id>", "inst:<parameter>" or "fx<effect id>:<parameter>"
    std::vector<AutoPoint> pts;  // in time order
    bool on = true;
    float at(double beat) const;
    bool active() const { return on && !pts.empty(); }
    int hint = 0;  // where the parameter was found last time
};

struct Send { int bus = 0; float level = 0; };

// Keeps a track in time with others whose effects take longer.
struct Align {
    std::vector<float> l, r;
    int w = 0, delay = 0;
    void set(int d);
    void run(float* L, float* R, int n);
};

struct Track {
    enum Type { Midi, Audio, Bus } type = Midi;  // Bus: a shared effect or group that other tracks play into
    int id = 0;  // never changes; sends, outputs and sidechains refer to tracks by it
    std::string name, patch;
    std::unique_ptr<Instrument> inst;
    std::vector<std::unique_ptr<Effect>> fx;
    float vol = 0.8f, pan = 0;
    bool mute = false, solo = false;
    int color = 0;
    std::vector<Clip> clips;
    std::vector<Send> sends;
    int out = 0;  // id of the bus this track plays into, 0 = straight to the master
    std::vector<AutoLane> lanes;
    int showLane = -1;  // automation drawn on the track, -1 = none

    void addEffect(std::unique_ptr<Effect> f);  // also gives it a number of its own
    template <class F> void dropLanes(F gone) {
        for (size_t i = 0; i < lanes.size();) if (gone(lanes[i].target)) { lanes.erase(lanes.begin() + (long)i); showLane = -1; } else i++;
    }
    AutoLane* lane(const std::string& target);
    Param* autoParam(AutoLane& l);  // the instrument or effect parameter a lane moves, or nullptr
    Effect* effect(int id) const;
    int latency() const;
    // Editing regions; `spb` is seconds per beat.
    bool split(size_t i, double at, double spb);           // the right half becomes the last region
    void clear(double from, double to, double spb);        // cuts everything between two beats out
    int crossfade(size_t i, double spb, double sr);        // with the regions before and after it; returns how many were made
    void findJoins(double spb);

    // runtime state
    Align align;
    float outL[64] = {0}, outR[64] = {0};  // after effects, volume and pan
    float tapL[64] = {0}, tapR[64] = {0};  // after effects only: what sidechains listen to
    bool visited = false;
    std::atomic<float> peakL{0}, peakR{0};
    float showL = 0, showR = 0;  // levels taken from the above for drawing (UI only)
    struct Active { int pitch; double end; };
    std::vector<Active> active;
    int liveKeys = 0;       // pads held that play this track directly
    int64_t liveLeft = 0;   // frames for which their sound still counts as being played, so the joystick bends it
};

// Beats are always quarter notes; a bar of 6/8 is three beats long.
struct TimeSig { int bar = 0, num = 4, den = 4; double beats() const { return num * 4.0 / den; } };  // from this bar on

struct Marker { double beat; std::string name; };

// How the metronome clicks.
struct Metronome {
    int rate = 1;         // clicks per beat; 0 = every other beat, -1 = once per bar
    int sound = 0;        // 0 beep, 1 wood block, 2 soft
    float vol = 1;
    bool accent = true;   // the first beat of a bar sounds different
    // Practice: clicking while the song is stopped
    double tempo = 0;     // its own tempo, 0 = the tempo of the song
    int rise = 0, riseBars = 4;  // gets faster by that many BPM every few bars
    bool operator==(const Metronome& o) const {
        return rate == o.rate && sound == o.sound && vol == o.vol && accent == o.accent && tempo == o.tempo && rise == o.rise && riseBars == o.riseBars;
    }
};

struct Project {
    double tempo = 120;
    std::vector<TimeSig> sigs{TimeSig()};  // in bar order; the first one starts at bar 0
    int countIn = 1;    // bars counted before recording starts
    int cycleTakes = 0; // recording in a cycle: 0 = takes, except drums which are layered; 1 = always takes; 2 = always layered
    float masterVol = 0.8f;
    bool loopOn = false, metronome = false;
    Metronome click;
    int scale = 0, scaleRoot = 0;  // shown in the note editor; 0 = none
    bool punch = false;  // record only inside the cycle range, replacing what is there
    std::vector<Marker> markers;  // in time order
    double loopStart = 0, loopEnd = 16;
    std::vector<std::unique_ptr<Track>> tracks;

    int sigIndex(double beat) const;
    const TimeSig& sigAt(double beat) const { return sigs[sigIndex(beat)]; }
    double sigStart(int index) const;      // beat where that time signature begins
    int barAt(double beat) const;
    double barStart(int bar) const;
    double barFloor(double beat) const { return barStart(barAt(beat)); }
    double barCeil(double beat) const { double b = barFloor(beat + 1e-9); return beat - b < 1e-6 ? b : barStart(barAt(beat) + 1); }
    void setSig(int bar, int num, int den);  // num 0 removes the change at that bar
    Track* byId(int id) const;
    int newId() const;
};

class Engine {
public:
    Engine();
    ~Engine();

    std::mutex mtx;  // guards proj and transport; UI holds it while editing
    Project proj;
    int sr = 48000;
    std::atomic<bool> playing{false}, recording{false}, offline{false};
    std::atomic<int> selTrack{0};
    std::atomic<float> masterPeakL{0}, masterPeakR{0};
    std::string audioStatus = "No audio device", midiStatus = "MIDI off";
    bool hasInput = false;
    double ioLatency = 0;  // seconds between playing something and hearing it back through the input
    int inCh = 0;  // input channels of the open stream

    bool startAudio();
    void stopAudio();
    void startMidi();
    void stopMidi();

    double posBeats() const { return posBeatsA.load(); }
    void seek(double beats);
    void play();
    void stop();
    bool startRecording();                           // records onto the selected track
    int finishRecording(const std::string& recDir);  // index of the new or extended clip on the selected track, or -1
    double recStartBeat() const { return recStart; }
    int countInBeat() const { return countBeat.load(); }  // 1, 2, 3... while counting in, otherwise 0
    // Copies audio recorded since frame `from`, so a take can be saved while it is still being recorded.
    bool copyRecording(size_t from, std::vector<float>& L, std::vector<float>& R);
    std::vector<Note> copyRecordedNotes();  // notes played so far, start in song beats
    // Plays on a track (-1 = the selected track, which is also what gets recorded).
    void liveNote(int pitch, float vel, bool on, int track = -1);
    // Controller support. onMidi runs on the MIDI thread for every note/CC: type 0 note-on, 1 note-off, 2 CC,
    // 3 pitch-bend wheel/joystick (val 0..16383, centre 8192).
    void liveControl(int kind, float value);  // 1 = sustain pedal (0/1), 2 = pitch bend in semitones
    std::function<void(int type, int ch, int num, int val)> onMidi;
    std::atomic<bool> midiLearn{false};      // while set, incoming notes are not played
    std::atomic<bool> noteMapped[16][128];   // notes claimed by a controller mapping (not played directly)
    // Everything that can send MIDI now. Keyboards connect by themselves. Other programs do not, because whatever they
    // play would be heard on the selected track; the user can switch each of them on.
    struct MidiSource { std::string name; bool keyboard = false, on = false; };
    std::vector<MidiSource> midiSources();
    void useMidiSource(const std::string& name, bool on);  // also counts for whenever it appears again
    std::vector<std::string> midiDevices();                // names of those that are connected
    std::string midiSummary();
    // How the keys of a MIDI keyboard answer. Small keyboards report an ordinary press as a soft one, which sounded much
    // quieter than their pads. Pads with a job of their own and other programs are not changed.
    enum Touch { Light, AsPlayed, Full };
    std::atomic<int> keyTouch{Light};
    static float touched(float vel, int touch);
    void setTempo(double bpm);
    static void retime(Clip& c, double ratio);       // what a region needs when the tempo is multiplied by `ratio`
    void setPractice(bool on);                       // the metronome without the song
    bool practising() const { return practice.load(); }
    double practiceTempo() const { return practiceBpm.load(); }  // now, as it may be getting faster
    double songEnd();                                // beats
    void prepareTrack(Track& t);
    bool exportMix(const std::string& path, std::string* err);
    // Same result on several CPU cores. With `stems`, writes each track to its own file (empty name = skip) instead.
    bool exportFast(const std::string& path, std::string* err, const std::vector<std::string>* stems = nullptr);
    // Writes every audible track and shared effect to its own file. All files start at the beginning of the song and
    // have the same length, so they line up in any other program. ext is wav, flac or ogg.
    bool exportStems(const std::string& dir, const std::string& ext, std::vector<std::string>* files, std::string* err);
    void renderOffline(std::vector<float>& L, std::vector<float>& R, double tailSec);
    void updateRouting();  // call with the lock held after tracks, effects or sends changed
    Loudness loudness;     // of what is playing
    float exportLufs = Loudness::SILENT, exportPeak = Loudness::SILENT;  // of the last exported song
    void audioCallback(const float* in, float* out, int n);
    // Loop preview: plays clip 0 of the given track in a loop, independent of the transport. nullptr stops it.
    void setAudition(std::unique_ptr<Track> t);
    bool auditioning() { return (bool)audTrack; }

private:
    struct FastExport;
    // What the mixer reads from each instrument or audio track.
    struct MixIn { const Track* t; const float *l, *r, *kl, *kr; };
    std::vector<MixIn> mixIn;
    Align dry;          // keeps direct tracks in time with shared effects that take longer
    int songDelay = 0;  // samples by which everything comes out late
    bool wasPlaying = false;
    std::vector<Track*> order;
    bool anySolo = false, busSolo = false;
    int64_t preRoll = 0;  // frames left of the count-in
    std::atomic<int> countBeat{0};
    float early[128];     // keys pressed just before recording starts
    bool takesMode = false, punching = false;
    std::vector<std::vector<Note>> recPasses;
    std::vector<size_t> recWraps;
    std::vector<std::string> stemNames() const;
    std::function<void(int)> tap;  // called after each block of an offline render
    void renderTrack(Track& t, const float* in, int n, bool play, bool rec, double b0, double b1, Track* selT);
    void renderTracks(const float* in, int n, bool play, bool rec, double b0, double b1, Track* selT);
    void mixDown(const std::vector<MixIn>& in, int n, double b0, double b1);
    void applyLanes(Track& t, double beat);
    void faderGain(const Track& t, double beat, float& gl, float& gr) const;
    void scanSolo();
    void click(double from, double b0, double b1, const TimeSig& sig, int rate);
    std::atomic<bool> practice{false};
    std::atomic<double> practiceBpm{0};
    double practiceBeat = 0;
    SongPos songPos(double beat, bool play) const;
    void stemBlock(int n);  // renders the next frames of its tracks without mixing them
    struct LiveEv { int pitch; float vel; bool on; int track; int kind; };  // kind 0 note, 1 sustain pedal, 2 pitch bend
    float liveBend = 0;  // where the pitch joystick is now, in semitones
    bool sustainDown = false;
    bool sustained[128] = {false};
    struct MidiPort { int client = 0, port = 0; MidiSource src; };
    std::mutex midiMtx;  // guards the next two
    std::vector<MidiPort> midiPorts;
    std::map<std::string, bool> midiChoice;  // what the user decided, by name
    std::atomic<bool> midiAsked{false};      // the user decided something: look again
    struct Held { std::set<std::pair<int, int>> notes; std::set<int> pedals, bends; };
    std::map<int, Held> midiHeld;            // what each source is holding down; used by the MIDI thread only
    int midiPort = -1;
    bool midiOk = false;
    void scanMidi(bool asked);
    void midiMessage(int client, int type, int ch, int num, int val);
    void releaseMidi(int client);
    std::vector<LiveEv> liveQ;
    int64_t posFrame = 0;
    std::atomic<double> posBeatsA{0};
    double recStart = 0;
    bool recAudio = false;
    std::vector<Note> recNotes;
    double recOpen[128];
    float recVel[128];
    std::vector<float> recL, recR;
    std::vector<float> mixL, mixR, bufL, bufR;
    std::unique_ptr<Effect> limiter;
    std::unique_ptr<Track> audTrack;
    int64_t audFrame = 0;
    float clickEnv = 0, clickPh = 0, clickFreq = 1000, clickDecay = 0.9985f;
    void* stream = nullptr;
    bool paInit = false;
    std::thread midiThread;
    std::atomic<bool> midiRun{false};
    void* seq = nullptr;

    double bps() const { return proj.tempo / 60.0 / sr; }  // beats per sample
    void renderLocked(const float* in, float* out, int n);
    void renderBlock(const float* in, int n);
    double exportFrames() { return songEnd() / bps() + 3.0 * sr; }
    void releaseAll();
};
