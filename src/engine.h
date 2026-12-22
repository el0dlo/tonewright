// Project model and real-time audio engine.
#pragma once
#include "plugin.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct AudioData {
    static constexpr int PEAK = 256;  // frames per waveform-overview bucket
    std::string path;
    std::vector<float> L, R;
    std::vector<float> pmin, pmax;
    size_t frames() const { return L.size(); }
    void buildPeaks();
};
std::shared_ptr<AudioData> loadAudio(const std::string& path, int sr, std::string* err = nullptr);
struct sf_private_tag;
sf_private_tag* openAudioFile(const std::string& path, int sr, std::string* err);  // for writing; format from the extension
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

struct Clip {
    double start = 0, len = 4;  // beats on the timeline
    double contentLen = 4;      // MIDI: content repeats every contentLen beats when len is longer
    std::string name;
    std::vector<Note> notes;
    std::shared_ptr<AudioData> audio;
    double audioOffset = 0;  // seconds into the audio file
    float gain = 1;
    bool isAudio() const { return (bool)audio; }
};

struct Track {
    enum Type { Midi, Audio } type = Midi;
    std::string name, patch;
    std::unique_ptr<Instrument> inst;
    std::vector<std::unique_ptr<Effect>> fx;
    float vol = 0.8f, pan = 0;
    bool mute = false, solo = false;
    int color = 0;
    std::vector<Clip> clips;
    // runtime state
    std::atomic<float> peakL{0}, peakR{0};
    struct Active { int pitch; double end; };
    std::vector<Active> active;
};

struct Project {
    double tempo = 120;
    int beatsPerBar = 4;
    float masterVol = 0.8f;
    bool loopOn = false, metronome = false;
    double loopStart = 0, loopEnd = 16;
    std::vector<std::unique_ptr<Track>> tracks;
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
    bool finishRecording(const std::string& recDir); // true if a clip was created
    double recStartBeat() const { return recStart; }
    // Plays on a track (-1 = the selected track, which is also what gets recorded).
    void liveNote(int pitch, float vel, bool on, int track = -1);
    // Controller support. onMidi runs on the MIDI thread for every note/CC: type 0 note-on, 1 note-off, 2 CC,
    // 3 pitch-bend wheel/joystick (val 0..16383, centre 8192).
    void liveControl(int kind, float value);  // 1 = sustain pedal (0/1), 2 = pitch bend in semitones
    std::function<void(int type, int ch, int num, int val)> onMidi;
    std::atomic<bool> midiLearn{false};      // while set, incoming notes are not played
    std::atomic<bool> noteMapped[16][128];   // notes claimed by a controller mapping (not played directly)
    std::vector<std::string> midiDevices();  // connected hardware keyboards/controllers
    std::string midiSummary();
    void setTempo(double bpm);
    double songEnd();                                // beats
    void prepareTrack(Track& t);
    bool exportMix(const std::string& path, std::string* err);
    bool exportFast(const std::string& path, std::string* err);  // same result, on several CPU cores
    void renderOffline(std::vector<float>& L, std::vector<float>& R, double tailSec);
    void audioCallback(const float* in, float* out, int n);
    // Loop preview: plays clip 0 of the given track in a loop, independent of the transport. nullptr stops it.
    void setAudition(std::unique_ptr<Track> t);
    bool auditioning() { return (bool)audTrack; }

private:
    struct FastExport;
    bool stemOnly = false;  // renders its tracks without the master section, for exportFast
    struct LiveEv { int pitch; float vel; bool on; int track; int kind; };  // kind 0 note, 1 sustain pedal, 2 pitch bend
    bool sustainDown = false;
    bool sustained[128] = {false};
    std::mutex midiMtx;
    std::vector<std::pair<int, std::string>> midiSrc;
    bool midiOk = false;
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
    float clickEnv = 0, clickPh = 0, clickFreq = 1000;
    double ioLatency = 0;
    void* stream = nullptr;
    bool paInit = false;
    std::thread midiThread;
    std::atomic<bool> midiRun{false};
    void* seq = nullptr;

    double bps() const { return proj.tempo / 60.0 / sr; }  // beats per sample
    void renderLocked(const float* in, float* out, int n);
    void renderBlock(const float* in, int n);
    void releaseAll();
};
