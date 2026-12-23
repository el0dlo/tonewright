#pragma once
#include "ui.h"
#include <alsa/asoundlib.h>
#include <cstdio>
#include <memory>
class QTemporaryDir;

extern int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s line %d: %s\n", __FILE__ + (sizeof(__FILE__) > 24 ? sizeof(__FILE__) - 24 : 0), __LINE__, #c); } } while (0)
void pump(Engine& e, int frames);  // runs the audio callback as a sound card would
void checkFeatures(MainWindow& win, Studio& st);
std::unique_ptr<QTemporaryDir> selfTestFolders();  // settings, autosaves and recordings of the test; call before creating a Studio

// A pretend keyboard, or another program that sends MIDI. It is private: other open copies of the app cannot connect to
// it, so the test never plays in them.
class FakeKeys {
public:
    FakeKeys(const char* name, bool keyboard);
    ~FakeKeys() { unplug(); }
    FakeKeys(const FakeKeys&) = delete;
    bool ok() const { return seq; }  // false on machines without the ALSA sequencer, such as build servers
    int listeners() const;           // how many are connected to it
    void note(int n, int vel);       // vel 0 lets go
    void pedal(bool down);
    void unplug();
private:
    snd_seq_t* seq = nullptr;
    int port = -1;
    void send(snd_seq_event_t& e);
};
