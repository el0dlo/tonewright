// Scripted end-to-end check of the model and UI (run with: tonewright --selftest [audiofile]).
#include "selftest.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QMouseEvent>
#include <QTabWidget>
#include <QThread>
#include <algorithm>
#include <alsa/asoundlib.h>
#include <cmath>
#include <cstdio>
#include <sndfile.h>

int fails = 0;

static void mouse(QWidget* w, QEvent::Type t, QPoint p, Qt::MouseButton b = Qt::LeftButton, Qt::KeyboardModifiers m = Qt::NoModifier) {
    QMouseEvent e(t, QPointF(p), QPointF(w->mapToGlobal(p)), b, t == QEvent::MouseButtonRelease ? Qt::NoButton : b, m);
    QApplication::sendEvent(w, &e);
}
static void drag(QWidget* w, QPoint a, QPoint b) {
    mouse(w, QEvent::MouseButtonPress, a);
    mouse(w, QEvent::MouseMove, (a + b) / 2);
    mouse(w, QEvent::MouseMove, b);
    mouse(w, QEvent::MouseButtonRelease, b);
}
void pump(Engine& e, int frames) {
    std::vector<float> in(512 * 2, 0.25f), out(512 * 2);
    for (int done = 0; done < frames; done += 256) e.audioCallback(in.data(), out.data(), 256);
}

// The Rust export and import must give exactly the same result as the C++ versions.
static void checkFastMedia() {
    int failed = fails;
    if (!useRustMedia()) { fprintf(stderr, "fast media: not built in, skipped\n"); return; }
    QTemporaryDir dir;
    auto file = [&](const char* n) { return (dir.path() + "/" + n).toStdString(); };
    auto bytes = [](const std::string& p) { QFile f(QString::fromStdString(p)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
    // opening files: other sample rates, mono and stereo, tiny and long enough to use several cores
    for (int rate : {48000, 44100, 96000}) for (int ch : {1, 2}) for (size_t frames : {3, 200000}) {
        std::vector<float> raw(frames * ch);
        for (size_t i = 0; i < raw.size(); i++) raw[i] = 0.7f * std::sin(i * 0.013f + (i % ch));
        std::string p = file("in.wav");
        SF_INFO info{}; info.samplerate = rate; info.channels = ch; info.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
        SNDFILE* f = sf_open(p.c_str(), SFM_WRITE, &info);
        CHECK(f); if (!f) return;
        sf_writef_float(f, raw.data(), (sf_count_t)frames); sf_close(f);
        auto fast = loadAudio(p, 48000);
        CHECK(fast); if (!fast) return;
        AudioData a = *fast; fast.reset();  // drops it from the cache, so the next call reads the file again
        qputenv("TONEWRIGHT_MEDIA", "cpp"); auto b = loadAudio(p, 48000); qunsetenv("TONEWRIGHT_MEDIA");
        CHECK(b && a.L == b->L && a.R == b->R && a.pmin == b->pmin && a.pmax == b->pmax);
    }
    // exporting: mute, solo, audio regions and effects. Synths start with random phases that carry on from one
    // export to the next, so every comparison begins with a new project.
    std::string e;
    auto build = [&](Studio& s, int round) {
        s.newProject(true);
        for (auto& t : s.eng.proj.tracks) {
            std::vector<Clip> keep;
            for (Clip& c : t->clips) if (keep.empty()) { c.start = 0; c.len = std::min(c.len, 3.0); keep.push_back(c); }
            t->clips = keep;
        }
        auto t = std::make_unique<Track>(); t->type = Track::Audio; t->name = "Audio";
        Clip c; c.audio = loadAudio(file("in.wav"), 48000); c.start = 1; c.len = 2;
        t->clips.push_back(c); s.eng.proj.tracks.push_back(std::move(t));
        if (round == 1) s.eng.proj.tracks[1]->mute = true;
        if (round == 2) { s.eng.proj.tracks.front()->solo = true; s.eng.proj.tracks.back()->solo = true; }
        s.dirty = false;
    };
    for (int round = 0; round < 3; round++) {
        Studio s, old;
        build(s, round); build(old, round);
        std::vector<Track*> before; for (auto& t : s.eng.proj.tracks) before.push_back(t.get());
        CHECK(s.eng.exportMix(file("fast.wav"), &e));
        std::vector<Track*> after; for (auto& t : s.eng.proj.tracks) after.push_back(t.get());
        CHECK(before == after && !s.eng.offline.load() && !s.eng.playing.load());
        qputenv("TONEWRIGHT_MEDIA", "cpp"); CHECK(old.eng.exportMix(file("slow.wav"), &e)); qunsetenv("TONEWRIGHT_MEDIA");
        QByteArray a = bytes(file("fast.wav")), b = bytes(file("slow.wav"));
        CHECK(a.size() > 100000 && a == b);
    }
    Studio s; build(s, 0);
    size_t n = s.eng.proj.tracks.size();
    for (const char* x : {"x.flac", "x.ogg"}) { CHECK(s.eng.exportMix(file(x), &e)); auto d = loadAudio(file(x), 48000); CHECK(d && d->frames() > 48000 && *std::max_element(d->pmax.begin(), d->pmax.end()) > 0.05f); }
    CHECK(!s.eng.exportMix("/nonexistent/x.wav", &e) && !e.empty() && s.eng.proj.tracks.size() == n && s.eng.proj.tracks[0]);
    if (fails == failed) fprintf(stderr, "fast media: same results as the C++ code\n");
}

std::unique_ptr<QTemporaryDir> selfTestFolders() {
    auto d = std::make_unique<QTemporaryDir>();
    QDir(d->path()).mkpath("config"); QDir(d->path()).mkpath("data"); QDir(d->path()).mkpath("Music");
    QFile f(d->path() + "/config/user-dirs.dirs");
    if (f.open(QIODevice::WriteOnly)) f.write("XDG_MUSIC_DIR=\"" + d->path().toLocal8Bit() + "/Music\"\n");
    qputenv("XDG_CONFIG_HOME", (d->path() + "/config").toLocal8Bit());
    qputenv("XDG_DATA_HOME", (d->path() + "/data").toLocal8Bit());
    return d;
}

FakeKeys::FakeKeys(const char* name, bool keyboard) {
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) { seq = nullptr; return; }
    snd_seq_set_client_name(seq, name);
    port = snd_seq_create_simple_port(seq, "out", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ | SND_SEQ_PORT_CAP_NO_EXPORT,
                                      SND_SEQ_PORT_TYPE_MIDI_GENERIC | (keyboard ? SND_SEQ_PORT_TYPE_HARDWARE : SND_SEQ_PORT_TYPE_APPLICATION));
}
void FakeKeys::unplug() { if (seq) snd_seq_close(seq); seq = nullptr; }
int FakeKeys::listeners() const {
    snd_seq_query_subscribe_t* q; snd_seq_query_subscribe_alloca(&q);
    snd_seq_addr_t me{(unsigned char)snd_seq_client_id(seq), (unsigned char)port};
    snd_seq_query_subscribe_set_root(q, &me);
    snd_seq_query_subscribe_set_type(q, SND_SEQ_QUERY_SUBS_READ);
    for (int n = 0;; n++) { snd_seq_query_subscribe_set_index(q, n); if (snd_seq_query_port_subscribers(seq, q) < 0) return n; }
}
void FakeKeys::send(snd_seq_event_t& e) {
    snd_seq_ev_set_source(&e, port); snd_seq_ev_set_subs(&e); snd_seq_ev_set_direct(&e);
    snd_seq_event_output(seq, &e); snd_seq_drain_output(seq);
}
void FakeKeys::note(int n, int vel) {
    snd_seq_event_t e; snd_seq_ev_clear(&e);
    if (vel > 0) snd_seq_ev_set_noteon(&e, 0, n, vel); else snd_seq_ev_set_noteoff(&e, 0, n, 0);
    send(e);
}
void FakeKeys::pedal(bool down) { snd_seq_event_t e; snd_seq_ev_clear(&e); snd_seq_ev_set_controller(&e, 0, 64, down ? 127 : 0); send(e); }

int runSelfTest(MainWindow& win, Studio& st, const QString& audioFile) {
    if (!qEnvironmentVariableIsEmpty("TONEWRIGHT_SELFTEST_PART")) {
        checkFeatures(win, st);
        st.dirty = false;
        fprintf(stderr, fails ? "SELFTEST: %d FAILURES\n" : "SELFTEST: this part passed\n", fails);
        return fails ? 1 : 0;
    }
    for (int s : {16, 32, 256}) CHECK(win.windowIcon().availableSizes().contains(QSize(s, s)) && !win.windowIcon().pixmap(s).isNull());  // the built-in icon
    auto* arr = win.findChild<ArrangeView*>();
    auto* roll = win.findChild<PianoRoll*>();
    auto* tabs = win.findChild<QTabWidget*>();
    auto ev = [] { QApplication::processEvents(); QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QApplication::processEvents(); };
    st.newProject(false);
    ev();
    CHECK(st.trackCount() == 1);

    // tracks, patches, loops
    for (const PatchDef& p : patches()) { st.setPatch(0, QString::fromStdString(p.name)); ev(); }
    CHECK(st.track(0)->patch == patches().back().name);
    for (const LoopDef& l : loops()) { st.addLoop(QString::fromStdString(l.name), 0); ev(); }
    int nTracks = st.trackCount();
    CHECK(nTracks > 10);
    pump(st.eng, 4800);
    st.togglePlay(); pump(st.eng, 48000); st.togglePlay();
    CHECK(st.eng.posBeats() > 1.5);
    CHECK(st.eng.masterPeakL.load() > 0.01f);
    for (int i = 0; i < 5; i++) { st.undo(); ev(); }
    CHECK(st.trackCount() < nTracks);
    for (int i = 0; i < 5; i++) { st.redo(); ev(); }
    CHECK(st.trackCount() == nTracks);
    while (st.trackCount() > 2) { st.deleteTrack(st.trackCount() - 1); ev(); }

    // effects through the model
    st.selectTrack(0); ev();
    for (const TypeInfo& t : effectTypes()) {
        auto fx = makeEffect(t.type); fx->prepare(st.eng.sr);
        { auto lk = st.lock(); st.track(0)->addEffect(std::move(fx)); }
        st.commit(true); ev();
    }
    st.togglePlay(); pump(st.eng, 24000); st.togglePlay();
    st.eng.seek(0);

    // arrange: create a region by double-click on track 2, move, loop-extend, split, duplicate, delete
    win.resize(1500, 900); ev();
    QWidget* vp = arr->viewport();
    int y = ArrangeView::RULER + ArrangeView::TRACKH + 40;
    size_t before = st.track(1)->clips.size();
    { QMouseEvent e(QEvent::MouseButtonDblClick, QPointF(900, y), QPointF(vp->mapToGlobal(QPoint(900, y))), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(vp, &e); }
    ev();
    CHECK(st.track(1)->clips.size() == before + 1);
    CHECK(st.curClip() != nullptr);
    double s0 = st.curClip() ? st.curClip()->start : 0;
    drag(vp, QPoint(910, y), QPoint(1000, y)); ev();
    CHECK(st.curClip() && st.curClip()->start > s0);
    CHECK(tabs->currentIndex() == 1);

    // piano roll: add notes, move one, select all, nudge, delete
    QWidget* rv = roll->viewport();
    size_t n0 = st.curClip()->notes.size();
    for (int i = 0; i < 6; i++) { QPoint p(PianoRoll::KEYW + 20 + i * 40, 60 + i * 14); mouse(rv, QEvent::MouseButtonPress, p); mouse(rv, QEvent::MouseButtonRelease, p); ev(); }
    CHECK(st.curClip()->notes.size() == n0 + 6);
    pump(st.eng, 2048);
    drag(rv, QPoint(PianoRoll::KEYW + 24, 64), QPoint(PianoRoll::KEYW + 150, 120)); ev();
    CHECK(st.curClip()->notes.size() == n0 + 6);
    roll->selectAll(); roll->quantize(); roll->setSelectedVelocity(0.5f);
    { QKeyEvent k(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier); QApplication::sendEvent(roll, &k); }
    mouse(rv, QEvent::MouseButtonPress, QPoint(PianoRoll::KEYW + 150, 120), Qt::RightButton);
    mouse(rv, QEvent::MouseButtonRelease, QPoint(PianoRoll::KEYW + 150, 120), Qt::RightButton); ev();
    roll->deleteSelected(); ev();
    CHECK(st.curClip()->notes.empty());
    st.undo(); ev();
    CHECK(st.curClip() && !st.curClip()->notes.empty());

    // loop-extend + split + duplicate + delete on a loop region
    st.selectClip(1, 0); ev();
    { auto lk = st.lock(); st.curClip()->len = st.curClip()->contentLen * 3; }
    st.commit();
    st.eng.seek(st.curClip()->start + st.curClip()->contentLen * 1.5);
    size_t cn = st.track(1)->clips.size();
    arr->splitSelected(); ev();
    CHECK(st.track(1)->clips.size() == cn + 1);
    arr->duplicateSelected(); ev();
    arr->deleteSelected(); ev();
    CHECK(st.track(1)->clips.size() == cn + 1);

    // MIDI recording
    st.selectTrack(0); st.eng.seek(0); ev();
    size_t c0 = st.track(0)->clips.size();
    st.eng.proj.countIn = 0;
    st.toggleRecord();
    CHECK(st.eng.recording.load());
    pump(st.eng, 9600); st.eng.liveNote(60, 0.8f, true); pump(st.eng, 24000); st.eng.liveNote(60, 0, false);
    st.eng.liveNote(64, 0.7f, true); pump(st.eng, 24000);
    st.stop(); ev();
    CHECK(st.track(0)->clips.size() == c0 + 1);
    CHECK(st.track(0)->clips.back().notes.size() == 2);
    for (const Note& n : st.track(0)->clips.back().notes) fprintf(stderr, "  note p%d start %.3f len %.3f vel %.2f\n", n.pitch, n.start, n.len, n.vel);
    fprintf(stderr, "recorded notes: %zu, clip start %.2f len %.2f\n", st.track(0)->clips.back().notes.size(), st.track(0)->clips.back().start, st.track(0)->clips.back().len);

    // audio: recording and import
    QString takePath;
    int at = st.addTrack(Track::Audio, QString()); st.commit(true); ev();
    st.eng.hasInput = true; st.eng.inCh = 2;
    st.eng.seek(4);
    st.toggleRecord();
    CHECK(st.eng.recording.load());
    pump(st.eng, 48000);
    st.stop(); ev();
    CHECK(st.track(at)->clips.size() == 1);
    if (!st.track(at)->clips.empty()) {
        CHECK(st.track(at)->clips[0].audio->frames() >= 47000);
        takePath = QString::fromStdString(st.track(at)->clips[0].audio->path);
    }
    if (!audioFile.isEmpty()) {
        QString err;
        CHECK(st.importAudio(audioFile, at, 8, &err)); ev();
        CHECK(st.track(at)->clips.size() == 2);
        st.selectClip(at, 1); st.eng.seek(10); arr->splitSelected(); ev();
        CHECK(st.track(at)->clips.size() == 3);
        st.eng.setTempo(140); st.commit(); ev();
    }
    st.eng.seek(0); st.togglePlay(); pump(st.eng, 96000); st.togglePlay();

    // save / load round trip
    QTemporaryDir saveDir;  // its own folder, so several self-tests can run at once
    QString path = saveDir.path() + "/song.twproj", err;
    QByteArray a = st.serialize();
    CHECK(st.save(path, &err));
    st.newProject(true); ev();
    CHECK(st.trackCount() == 6);
    CHECK(st.load(path, &err)); ev();
    QByteArray b = st.serialize();
    CHECK(a == b);
    if (a != b) { for (int i = 0; i < std::min(a.size(), b.size()); i++) if (a[i] != b[i]) { fprintf(stderr, "diff at %d:\n A: %s\n B: %s\n", i, a.mid(std::max(0, i - 150), 300).constData(), b.mid(std::max(0, i - 150), 300).constData()); break; } }
    QFile::remove(path);
    if (!takePath.isEmpty()) QFile::remove(takePath);
    for (int t = 0; t < 3; t++) { tabs->setCurrentIndex(t); ev(); win.grab(); }

    // loop preview and the sampler
    for (const LoopDef& l : loops()) { st.previewLoop(QString::fromStdString(l.name), 3); pump(st.eng, 2048); }
    st.eng.masterPeakL.store(0); pump(st.eng, 24000);
    CHECK(st.eng.auditioning() && st.eng.masterPeakL.load() > 0.01f);
    st.previewLoop(QString()); CHECK(!st.eng.auditioning());
    if (!audioFile.isEmpty()) {
        int si = st.addTrack(Track::Midi, "Sampler"); st.commit(true); ev();
        CHECK(st.track(si)->inst->type == "sampler");
        CHECK(st.loadSample(si, audioFile, &err)); ev();
        pump(st.eng, 9600); st.track(si)->peakL.store(0);
        st.eng.liveNote(64, 0.9f, true); pump(st.eng, 48000);
        CHECK(st.track(si)->peakL.load() > 0.005f);
        st.eng.liveNote(64, 0, false); pump(st.eng, 4800);
        QByteArray sa = st.serialize(); CHECK(sa.contains("\"sample\""));
        st.undo(); ev(); st.redo(); ev();
        CHECK(st.track(si)->inst->sample != nullptr);
    }

    // MIDI controller mapping (kept in memory only so the user's saved mapping is untouched)
    st.persistMap = false;
    st.resetMidiMap(); st.midiMapEdited();
    st.newProject(true); ev();
    ControllerDialog dlg(&st); dlg.show(); ev();
    CHECK(st.eng.noteMapped[9][36].load());
    st.selectTrack(2); ev();  // electric piano
    Param* bell = &st.track(2)->inst->params[st.track(2)->inst->find("bell")];
    st.handleMidi(2, 0, 70, 127); CHECK(bell->v == bell->max);
    st.handleMidi(2, 0, 70, 0); CHECK(bell->v == bell->min);
    st.handleMidi(2, 0, 76, 0); CHECK(st.track(2)->vol == 0.f);
    st.handleMidi(2, 0, 76, 127); CHECK(st.track(2)->vol == 1.f);
    st.handleMidi(2, 0, 77, 64); CHECK(std::fabs(st.eng.proj.masterVol - 0.504f) < 0.01f);
    pump(st.eng, 4800); st.track(0)->peakL.store(0);
    st.applyPadPreset(1); st.midiMapEdited();                     // "drums" layout: pads always play the drum track
    st.handleMidi(0, 9, 36, 110); pump(st.eng, 4800);            // pad 1 = kick on the drum track
    CHECK(st.track(0)->peakL.load() > 0.02f);
    st.handleMidi(1, 9, 36, 0);
    st.setLearn(3); CHECK(st.eng.midiLearn.load());
    st.handleMidi(2, 0, 20, 100);                                 // learn: pad 4 now listens to CC 20
    CHECK(st.learnSlot == -1 && st.pads[3].type == 1 && st.pads[3].num == 20);
    CHECK(!st.eng.noteMapped[9][39].load());
    st.pads[3].action = "play"; st.midiMapEdited(); ev();
    st.handleMidi(2, 0, 20, 0); st.handleMidi(2, 0, 20, 127); CHECK(st.eng.playing.load());
    st.handleMidi(2, 0, 20, 0); st.handleMidi(2, 0, 20, 127); CHECK(!st.eng.playing.load());
    st.pads[1].action = "mute"; st.pads[1].mode = 1; st.pads[1].track = -1; st.midiMapEdited();
    st.handleMidi(0, 9, 37, 90); CHECK(st.track(2)->mute);
    st.handleMidi(1, 9, 37, 0); CHECK(!st.track(2)->mute);
    for (int i = 0; i < Studio::NSLOTS; i++) { QPoint c(i < 8 ? 60 + (i % 4) * 78 : 405 + (i % 4) * 78, 60 + ((i < 4 || i >= 12) ? 78 : 0)); mouse(dlg.findChild<ControllerPanel*>(), QEvent::MouseButtonPress, c); ev(); dlg.grab(); }
    st.resetMidiMap(); st.midiMapEdited(); ev();

    // pad banks and instrument-aware pads
    CHECK(st.pads[0].action == "auto" && st.pads[18].action == "auto");
    CHECK(st.eng.noteMapped[9][44].load() && st.eng.noteMapped[9][51].load());
    st.selectTrack(0); ev(); pump(st.eng, 9600);                  // drum kit selected: pad A1 is a kick
    st.track(0)->peakL.store(0); st.handleMidi(0, 9, 36, 110); pump(st.eng, 4800);
    CHECK(st.pads[0].heldNotes == std::vector<int>{36}); CHECK(st.track(0)->peakL.load() > 0.02f);
    st.handleMidi(1, 9, 36, 0); CHECK(st.pads[0].heldNotes.empty());
    CHECK(st.slotSummary(0) == "Kick");
    st.selectTrack(2); ev(); pump(st.eng, 240000);                // electric piano selected (kick tail has died away): pad A1 is a C minor chord
    CHECK(st.slotSummary(0) == "Cm");
    st.track(2)->peakL.store(0); st.track(0)->peakL.store(0);
    st.handleMidi(0, 9, 36, 110); pump(st.eng, 4800);
    CHECK((st.pads[0].heldNotes == std::vector<int>{48, 51, 55})); CHECK(st.track(2)->peakL.load() > 0.01f);
    CHECK(st.track(0)->peakL.load() < 0.001f);
    st.handleMidi(1, 9, 36, 0); pump(st.eng, 4800);
    st.handleMidi(0, 9, 46, 100);                                 // bank B pad 3: a single scale note
    CHECK(st.pads[20].heldNotes == std::vector<int>{65});
    st.handleMidi(1, 9, 46, 0);
    st.applyPadPreset(3); st.midiMapEdited();                     // transport layout
    st.handleMidi(0, 9, 36, 100); CHECK(st.eng.playing.load()); st.handleMidi(1, 9, 36, 0);
    st.handleMidi(0, 9, 36, 100); CHECK(!st.eng.playing.load()); st.handleMidi(1, 9, 36, 0);
    st.handleMidi(0, 9, 44, 100); CHECK(st.track(0)->mute); st.handleMidi(1, 9, 44, 0);
    st.handleMidi(0, 9, 44, 100); CHECK(!st.track(0)->mute); st.handleMidi(1, 9, 44, 0);
    st.resetMidiMap(); st.midiMapEdited(); ev();

    // joystick: pitch bend (default +/- 2 semitones, then customized to an octave) and modulation
    st.selectTrack(4); ev();  // saw lead (analog synth)
    Instrument* lead = st.track(4)->inst.get();
    st.handleMidi(3, 0, 0, 16383); pump(st.eng, 512); CHECK(std::fabs(lead->bend - 2.f) < 0.01f);
    st.handleMidi(3, 0, 0, 8192); pump(st.eng, 512); CHECK(lead->bend == 0.f);
    st.pads[16].index = 11; st.midiMapEdited();
    st.handleMidi(3, 0, 0, 0); pump(st.eng, 512); CHECK(std::fabs(lead->bend + 12.f) < 0.01f);
    st.handleMidi(3, 0, 0, 8192); pump(st.eng, 512);
    Param* vib = &lead->params[lead->find("vib")];
    st.handleMidi(2, 0, 1, 127); CHECK(vib->v == vib->max);
    st.handleMidi(2, 0, 1, 0); CHECK(vib->v == vib->min);
    st.setLearn(17); st.handleMidi(2, 0, 2, 100); CHECK(st.pads[17].type == 1 && st.pads[17].num == 2);
    st.resetMidiMap(); st.midiMapEdited(); dlg.close(); ev();

    // sustain pedal: a released key keeps sounding until the pedal comes up
    st.selectTrack(3); ev();  // pad: sustains while held
    pump(st.eng, 48000);
    st.eng.liveControl(1, 1.f); st.eng.liveNote(60, 0.8f, true); pump(st.eng, 4800); st.eng.liveNote(60, 0, false);
    pump(st.eng, 96000); st.track(3)->peakL.store(0); pump(st.eng, 4800);
    float held = st.track(3)->peakL.load();
    st.eng.liveControl(1, 0.f); pump(st.eng, 480000); st.track(3)->peakL.store(0); pump(st.eng, 4800);
    float released = st.track(3)->peakL.load();
    CHECK(held > 0.01f); CHECK(released < held * 0.1f);

    // the real path: a pretend USB keyboard sends every key through ALSA into the app
    {
        FakeKeys keys("Selftest Keys", true);
        if (!keys.ok()) fprintf(stderr, "keyboard path: skipped (no ALSA sequencer on this machine)\n");
        else {
            st.eng.startMidi();
            auto d = st.eng.midiDevices();
            bool alone = std::find(d.begin(), d.end(), "Selftest Keys") != d.end() && keys.listeners() == 1;
            CHECK(alone);  // connected by itself, and nobody else hears what is played now
            const char* kinds[] = {"Grand Piano", "Vintage Electric Piano", "Jazz Organ", "Classic Saw Lead", "Nylon Guitar", "Studio Kit"};
            for (const char* patch : kinds) {
                if (!alone) break;
                st.newProject(false); st.setPatch(0, patch); ev();
                int silent = 0; QString which;
                for (int note = 0; note < 128; note++) {
                    keys.note(note, 100);
                    for (int w = 0; w < 40; w++) { QThread::msleep(1); pump(st.eng, 256); if (st.track(0)->peakL.load() > 0.0005f) break; }
                    pump(st.eng, 2400);
                    if (st.track(0)->peakL.load() < 0.0005f) { silent++; which += QString::number(note) + " "; }
                    keys.note(note, 0); QThread::msleep(2); pump(st.eng, 256);
                    st.track(0)->inst->reset(); st.track(0)->peakL.store(0);
                }
                fprintf(stderr, "keyboard -> %-24s %d of 128 keys sounded%s%s\n", patch, 128 - silent, silent ? ", silent: " : "", qPrintable(which));
                CHECK(silent == 0);
            }
            st.eng.stopMidi();
        }
    }
    st.newProject(true); ev();
    st.dirty = false;
    checkFastMedia();
    checkFeatures(win, st);
    st.dirty = false;
    fprintf(stderr, fails ? "SELFTEST: %d FAILURES\n" : "SELFTEST: all checks passed\n", fails);
    return fails ? 1 : 0;
}
