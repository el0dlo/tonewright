// Self-test of autosave, count-in, MIDI files and exporting tracks (and more below).
#include "mcp.h"
#include "midifile.h"
#include "selftest.h"
#include <QApplication>
#include <QDir>
#include <QAction>
#include <QLocale>
#include <QCheckBox>
#include <QPushButton>
#include <QListWidget>
#include <QKeyEvent>
#include <QDoubleSpinBox>
#include <QDateTime>
#include <QStandardPaths>
#include <QMenu>
#include <QDirIterator>
#include <QUrl>
#include <QScrollBar>
#include <QMimeData>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFileInfo>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QMouseEvent>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <map>
#include <random>

static void section(const char* name, int before) { fprintf(stderr, "%s: %s\n", name, fails == before ? "ok" : "PROBLEMS"); }
static QByteArray bytesOf(const std::string& p) { QFile f(QString::fromStdString(p)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }

// A short song on a fresh project; synths carry random state on, so results are only comparable between fresh ones.
static void shortSong(Studio& s, double beats = 3) {
    s.newProject(true);
    for (auto& t : s.eng.proj.tracks) {
        std::vector<Clip> keep;
        for (Clip& c : t->clips) if (keep.empty()) { c.start = 0; c.len = std::min(c.len, beats); keep.push_back(c); }
        t->clips = keep;
    }
    s.dirty = false;
}

static void checkAutosave() {
    int before = fails;
    QString dir = Studio::autosaveDir();
    auto count = [&](const char* pat) { return QDir(dir).entryList({pat}, QDir::Files).size(); };
    CHECK(Studio::recoverable().isEmpty());
    Studio s;
    s.newProject(false);
    s.autosave();
    CHECK(count("*.twproj") == 0);  // nothing unsaved yet
    s.addTrack(Track::Midi, "Warm Pad"); s.commit(true);
    s.track(1)->name = "Precious ünicode";
    s.commit(true);
    s.autosave();
    CHECK(count("*.twproj") == 1 && count("*.lock") == 1);
    CHECK(Studio::recoverable().isEmpty());  // this program is still running
    QByteArray want = s.serialize();
    // the same files without a living owner look like a crash
    QString left = dir + "/crashed.twproj";
    QFile::copy(dir + "/" + QDir(dir).entryList({"*.twproj"}, QDir::Files).first(), left);
    auto found = Studio::recoverable();
    CHECK(found.size() == 1);
    Studio r;
    QString err;
    if (!found.isEmpty()) {
        CHECK(found[0].name == "Untitled" && found[0].when.isValid());
        CHECK(r.recover(found[0], &err));
        CHECK(r.serialize() == want && r.dirty && r.trackCount() == 2);
        CHECK(!QFile::exists(left));  // now kept under the recovering program's own name
        CHECK(count("*.twproj") == 2);
    }
    // saving ends it
    QTemporaryDir tmp;
    CHECK(r.save(tmp.path() + "/song.twproj", &err));
    CHECK(count("*.twproj") == 1);
    s.endAutosave();
    CHECK(count("*") == 0);
    // damaged leftovers are ignored
    for (const char* junk : {"", "{", "[]", "{\"project\":{}}", "{\"project\":5}"}) { QFile f(left); if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(junk); f.close(); CHECK(Studio::recoverable().isEmpty()); }
    QFile::remove(left);

    // work in the middle of a recording: audio
    s.newProject(false);
    int at = s.addTrack(Track::Audio, QString()); s.commit(true);
    s.eng.hasInput = true; s.eng.inCh = 2; s.eng.proj.countIn = 0; s.eng.seek(4);
    s.toggleRecord(); pump(s.eng, 48000); s.autosave(); pump(s.eng, 24000); s.autosave();
    QString own = QDir(dir).entryList({"*.twproj"}, QDir::Files).value(0);
    QFile::copy(dir + "/" + own, left); QFile::copy(dir + "/" + own.chopped(7) + "-take.wav", dir + "/crashed-take.wav");
    found = Studio::recoverable();
    CHECK(found.size() == 1);
    if (!found.isEmpty() && r.recover(found[0], &err)) {
        Track* t = r.track(at);
        CHECK(t && t->clips.size() == 1);
        if (t && t->clips.size() == 1) {
            const Clip& c = t->clips[0];
            CHECK(c.audio->frames() == 72192 || c.audio->frames() == 72000);  // whole blocks of 256
            CHECK(std::fabs(c.start - 4) < 1e-6 && std::fabs(c.audio->L[5000] - 0.25f) < 0.001f);
            QFile::remove(QString::fromStdString(c.audio->path));
        }
    } else CHECK(false);
    CHECK(!QFile::exists(dir + "/crashed-take.wav"));
    s.stop();
    if (Track* t = s.track(at)) if (!t->clips.empty()) QFile::remove(QString::fromStdString(t->clips[0].audio->path));
    s.autosave();
    CHECK(count("*-take.wav") == 0);
    s.endAutosave();
    r.endAutosave();
    // ... and notes
    s.newProject(false); s.eng.proj.countIn = 0;
    s.toggleRecord(); pump(s.eng, 4800); s.eng.liveNote(61, 0.5f, true); pump(s.eng, 9600); s.autosave();
    QFile::copy(dir + "/" + QDir(dir).entryList({"*.twproj"}, QDir::Files).value(0), left);
    s.stop(); s.endAutosave();
    found = Studio::recoverable();
    CHECK(found.size() == 1);
    if (!found.isEmpty()) { CHECK(r.recover(found[0], &err)); CHECK(r.track(0)->clips.size() == 1 && r.track(0)->clips[0].notes.size() == 1 && r.track(0)->clips[0].notes[0].pitch == 61); }
    r.endAutosave();
    CHECK(count("*") == 0);
    section("autosave and recovery", before);
}

static void checkCountIn() {
    int before = fails;
    Studio s;
    for (int bars : {1, 2}) for (int wait : {0, 1}) {
        s.newProject(false);
        s.eng.setTempo(120); s.eng.proj.countIn = bars;
        s.eng.seek(8);
        s.toggleRecord();
        CHECK(s.eng.recording.load() && s.eng.countInBeat() == 1);
        s.eng.masterPeakL.store(0);
        pump(s.eng, 2400);
        CHECK(s.eng.masterPeakL.load() > 0.05f);                     // the click is heard although the metronome is off
        CHECK(!s.eng.proj.metronome && std::fabs(s.eng.posBeats() - 8) < 1e-6);
        pump(s.eng, 24000);
        CHECK(s.eng.countInBeat() == 2 && std::fabs(s.eng.posBeats() - 8) < 1e-6);
        s.eng.liveNote(50, 0.9f, true); pump(s.eng, 1200); s.eng.liveNote(50, 0, false);  // warming up: not recorded
        int left = 96000 * bars - 2560 - 24064 - 1280;               // pump works in blocks of 256
        if (wait) { pump(s.eng, left - 2400); s.eng.liveNote(60, 0.8f, true); pump(s.eng, 2400 + 24000); }  // a little early
        else { pump(s.eng, left + 256); s.eng.liveNote(60, 0.8f, true); pump(s.eng, 24000); }
        CHECK(s.eng.countInBeat() == 0 && s.eng.posBeats() > 8.9);
        s.eng.liveNote(60, 0, false); pump(s.eng, 2400);
        s.stop();
        Track* t = s.track(0);
        CHECK(t->clips.size() == 1);
        if (t->clips.size() != 1) continue;
        CHECK(std::fabs(t->clips[0].start - 8) < 1e-6 && t->clips[0].notes.size() == 1);
        double at = t->clips[0].notes.empty() ? 9 : t->clips[0].notes[0].start;
        CHECK(wait ? at == 0 : (at >= 0 && at < 0.05));
    }
    // stopping during the count-in leaves nothing behind, and playing afterwards starts at once
    s.newProject(false); s.toggleRecord(); pump(s.eng, 4800); s.stop();
    CHECK(s.track(0)->clips.empty() && s.eng.countInBeat() == 0);
    s.togglePlay(); pump(s.eng, 24000); CHECK(s.eng.posBeats() > 0.9); s.togglePlay();
    // 6/8 counts six
    s.newProject(false); s.setTimeSig(0, 6, 8); s.eng.seek(0); s.toggleRecord();
    int most = 0;
    for (int i = 0; i < 70000; i += 256) { pump(s.eng, 256); most = std::max(most, s.eng.countInBeat()); if (!s.eng.countInBeat()) { CHECK(i > 71000 || std::abs(i - 72000) < 1000 || s.eng.posBeats() > 0); break; } }
    CHECK(most == 6);
    s.stop(); s.dirty = false;
    section("count-in", before);
}

static void checkMidi() {
    int before = fails;
    QTemporaryDir dir;
    QString path = dir.path() + "/song.mid", err;
    Studio s;
    s.newProject(true);
    s.eng.setTempo(93); s.setTimeSig(4, 3, 4); s.setTimeSig(9, 7, 8);
    // what should be in the file: every note as it is heard
    std::map<int, std::vector<Note>> want;
    for (int i = 0; i < s.trackCount(); i++) for (const Clip& c : s.track(i)->clips)
        for (int k = 0; k * c.contentLen < c.len - 1e-9; k++) for (const Note& n : c.notes) {
            double at = k * c.contentLen + n.start;
            if (n.start < c.contentLen && at < c.len) { Note m = n; m.start = c.start + at; m.len = std::min(n.len, c.len - at); want[i].push_back(m); }
        }
    CHECK(s.exportMidi(path, &err));
    Studio t;
    t.newProject(false);
    CHECK(t.importMidi(path, &err));
    CHECK(t.trackCount() == s.trackCount());  // the empty piano of the new project is replaced
    CHECK(std::fabs(t.eng.proj.tempo - 93) < 0.01);
    CHECK(t.eng.proj.sigs.size() == 3 && t.eng.proj.sigs[1].bar == 4 && t.eng.proj.sigs[1].num == 3 && t.eng.proj.sigs[2].bar == 9 && t.eng.proj.sigs[2].den == 8);
    for (int i = 0; i < std::min(s.trackCount(), t.trackCount()); i++) {
        CHECK(t.track(i)->name == s.track(i)->name);
        CHECK((t.track(i)->inst->type == "drums") == (s.track(i)->inst->type == "drums"));
        std::vector<Note> got;
        for (const Clip& c : t.track(i)->clips) for (Note n : c.notes) { n.start += c.start; got.push_back(n); }
        auto order = [](const Note& a, const Note& b) { long x = std::lround(a.start * 960), y = std::lround(b.start * 960); return x != y ? x < y : a.pitch < b.pitch; };
        std::sort(got.begin(), got.end(), order); std::sort(want[i].begin(), want[i].end(), order);
        CHECK(got.size() == want[i].size());
        bool same = got.size() == want[i].size();
        for (size_t k = 0; same && k < got.size(); k++) {
            same = std::fabs(got[k].start - want[i][k].start) < 0.001 && got[k].pitch == want[i][k].pitch && std::fabs(got[k].vel - want[i][k].vel) < 0.005;
            // a note cut short by the same key being struck again may be shorter
            same = same && got[k].len < want[i][k].len + 0.02;
        }
        CHECK(same);
    }
    // into a project that has music already: keeps its tempo and tracks
    int n0 = t.trackCount(); t.eng.setTempo(150);
    CHECK(t.importMidi(path, &err) && t.trackCount() == n0 * 2 && t.eng.proj.tempo == 150);
    t.dirty = false;

    // a hand-written file: one track with two channels, running status, sustain pedal, note-on with velocity 0
    auto file = [](int division, const std::vector<int>& body) {
        QByteArray b("MThd"); b.append(QByteArray::fromHex("00000006000000010000")); b[12] = (char)(division >> 8); b[13] = (char)division;
        b.append("MTrk"); int n = (int)body.size(); for (int s : {24, 16, 8, 0}) b.append((char)(n >> s));
        for (int x : body) b.append((char)x);
        return b;
    };
    std::vector<int> body{0, 0xFF, 3, 3, 'A', 'b', 'c', 0, 0xFF, 0x51, 3, 0x0B, 0x71, 0xB0,             // 80 BPM
                          0, 0xC0, 33, 0, 0x90, 40, 100, 0, 0x99, 36, 127, 48, 0x90, 40, 0, 0, 0xB0, 64, 127, 0, 0x90, 45, 90, 24, 45, 0,
                          0x81, 0x00, 0xB0, 64, 0, 0, 0x89, 36, 0, 0, 0xFF, 0x2F, 0};
    MidiSong m;
    CHECK(readMidi(file(96, body), m, &err));
    CHECK(m.parts.size() == 2 && std::fabs(m.tempo - 80) < 0.01);
    if (m.parts.size() == 2) {
        CHECK(m.parts[0].name == "Abc" && m.parts[0].program == 33 && m.parts[0].notes.size() == 2 && m.parts[1].channel == 9);
        CHECK(std::fabs(m.parts[0].notes[0].len - 0.5) < 1e-6);
        CHECK(std::fabs(m.parts[0].notes[1].start - 0.5) < 1e-6 && std::fabs(m.parts[0].notes[1].len - (24 + 128) / 96.0) < 1e-6);  // held by the pedal
    }
    CHECK(!readMidi("RIFF", m, &err) && !readMidi("", m, &err) && !readMidi(file(0, body), m, &err) && !readMidi(file(96, {0, 0xFF, 0x2F, 0}), m, &err));
    // damaged files must never crash or hang
    std::mt19937 rng(1);
    QByteArray good; { QFile f(path); if (f.open(QIODevice::ReadOnly)) good = f.readAll(); }
    QByteArray tiny = file(96, body);
    QElapsedTimer clock; clock.start();
    int parsed = 0;
    for (int i = 0; i < 20000 && clock.elapsed() < 8000; i++) {
        QByteArray b = i % 20 ? tiny : good.left(4000);
        for (int k = 1 + (int)(rng() % 6); k; k--) b[(int)(rng() % (unsigned)b.size())] = (char)rng();
        if (rng() % 4 == 0) b.truncate((int)(rng() % (unsigned)b.size()));
        MidiSong x;
        if (!readMidi(b, x, nullptr)) continue;
        parsed++;
        for (auto& p : x.parts) for (const Note& n : p.notes) if (!(n.start >= 0 && n.len > 0 && n.pitch >= 0 && n.pitch < 128 && std::isfinite(n.start + n.len))) { CHECK(false); break; }
    }
    CHECK(parsed > 100);
    s.dirty = false;
    section("MIDI files", before);
}

static std::vector<std::shared_ptr<AudioData>> readAll(const std::vector<std::string>& files) {
    std::vector<std::shared_ptr<AudioData>> out;
    for (auto& f : files) out.push_back(loadAudio(f, 48000));
    return out;
}

static void checkStems() {
    int before = fails;
    QTemporaryDir dir;
    for (const char* d : {"rust", "cpp", "flac"}) QDir(dir.path()).mkdir(d);
    auto sub = [&](const char* n) { return (dir.path() + "/" + n).toStdString(); };
    auto build = [](Studio& s) {
        shortSong(s);
        s.eng.proj.masterVol = 0.2f;  // quiet enough that the limiter stays out of it
        s.eng.proj.tracks[1]->mute = true;
        s.eng.proj.tracks[2]->name = "a/b: \"c\"?";
        s.eng.proj.tracks[3]->clips.clear();
    };
    std::vector<std::string> a, b, c;
    std::string e;
    { Studio s; build(s); CHECK(s.eng.exportStems(sub("rust"), "wav", &a, &e)); CHECK(s.eng.proj.tracks.size() == 6 && s.eng.proj.tracks[2]); }
    { qputenv("TONEWRIGHT_MEDIA", "cpp"); Studio s; build(s); CHECK(s.eng.exportStems(sub("cpp"), "wav", &b, &e)); qunsetenv("TONEWRIGHT_MEDIA"); }
    CHECK(a.size() == 4 && b.size() == 4);  // six tracks: one muted, one empty
    for (size_t i = 0; i < std::min(a.size(), b.size()); i++) CHECK(bytesOf(a[i]).size() > 10000 && bytesOf(a[i]) == bytesOf(b[i]));
    if (a.size() == 4) CHECK(QString::fromStdString(a[1]).endsWith("/03 a-b- -c--.wav"));
    // together they are the song
    Studio s; build(s);
    CHECK(s.eng.exportMix(sub("mix.wav"), &e));
    auto mix = loadAudio(sub("mix.wav"), 48000);
    auto parts = readAll(a);
    double worst = 0, loud = 0;
    size_t n = parts.empty() ? 0 : parts[0]->frames();
    for (auto& p : parts) CHECK(p && p->frames() == n);
    const int late = 47;  // look-ahead of the limiter on the master
    for (size_t i = 0; mix && i + late < mix->frames() && i < n; i++) {
        double sum = 0;
        for (auto& p : parts) sum += p->L[i];
        worst = std::max(worst, std::fabs(sum - mix->L[i + late])); loud = std::max(loud, std::fabs(sum));
    }
    CHECK(loud > 0.01 && worst < 1e-4);
    fprintf(stderr, "  tracks added up against the song: loudest %.3f, largest difference %.7f\n", loud, worst);
    { Studio f; build(f); CHECK(f.eng.exportStems(sub("flac"), "flac", &c, &e) && c.size() == 4); for (auto& p : readAll(c)) CHECK(p && p->frames() == n); }
    CHECK(!s.eng.exportStems("/nonexistent", "wav", nullptr, &e) && s.eng.proj.tracks.size() == 6 && s.eng.proj.tracks[0] && !s.eng.offline.load());
    s.dirty = false;
    section("exporting tracks", before);
}

// ---- helpers for signals ----
static std::shared_ptr<AudioData> sound(size_t frames, const std::function<float(size_t)>& f) {
    auto d = std::make_shared<AudioData>();
    d->L.resize(frames); d->R.resize(frames);
    for (size_t i = 0; i < frames; i++) d->L[i] = d->R[i] = f(i);
    d->buildPeaks();
    return d;
}
static std::function<float(size_t)> tone(double hz, float amp) { return [=](size_t i) { return amp * (float)std::sin(2 * M_PI * hz * i / 48000.0); }; }
static float rms(const std::vector<float>& x, size_t from, size_t n) {
    double e = 0; size_t c = 0;
    for (size_t i = from; i < from + n && i < x.size(); i++, c++) e += (double)x[i] * x[i];
    return c ? (float)std::sqrt(e / c) : 0;
}
// Strength of one frequency (Goertzel).
static double level(const std::vector<float>& x, size_t from, size_t n, double hz) {
    double re = 0, im = 0;
    for (size_t i = 0; i < n && from + i < x.size(); i++) { double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / n), a = 2 * M_PI * hz * i / 48000.0; re += w * x[from + i] * std::cos(a); im += w * x[from + i] * std::sin(a); }
    return 4 * std::sqrt(re * re + im * im) / n;
}
// Frequency from the first to the last upward zero crossing.
static double pitchOf(const std::vector<float>& x, size_t from, size_t n) {
    double first = -1, last = 0; int waves = -1;
    for (size_t i = from + 1; i < from + n; i++) if (x[i - 1] < 0 && x[i] >= 0) { last = i - x[i] / (double)(x[i] - x[i - 1]); if (first < 0) first = last; waves++; }
    return waves > 0 ? waves * 48000.0 / (last - first) : 0;
}
static int addAudio(Studio& s, std::shared_ptr<AudioData> d, double start = 0) {
    static QTemporaryDir dir;  // undo and project files find sounds by their file
    if (d->path.empty()) {
        static int n = 0;
        std::string p = (dir.path() + QString("/%1.wav").arg(n++)).toStdString();
        writeAudio(p, d->L, d->R, 48000);
        d = loadAudio(p, 48000);
    }
    int i = s.addTrack(Track::Audio, QString());
    Clip c; c.audio = std::move(d); c.start = start; c.len = c.contentLen = c.audio->frames() * s.eng.proj.tempo / 60.0 / 48000;
    s.track(i)->clips.push_back(c);
    s.track(i)->fx.clear();
    s.commit(true);
    return i;
}
static void silentStart(Studio& s) {  // no tracks at all, 120 BPM: one beat is 24000 frames
    s.newProject(false);
    { auto lk = s.lock(); s.eng.proj.tracks.clear(); }
    s.eng.setTempo(120); s.eng.proj.masterVol = 0.8f;
}
static std::vector<float> render(Studio& s) { std::vector<float> l, r; s.finishShaping(); s.eng.renderOffline(l, r, 0.5); return l; }
static void press(QWidget* w, QEvent::Type t, QPoint p, Qt::MouseButton b = Qt::LeftButton, Qt::KeyboardModifiers m = Qt::NoModifier) {
    QMouseEvent e(t, QPointF(p), QPointF(w->mapToGlobal(p)), b, t == QEvent::MouseButtonRelease ? Qt::NoButton : b, m);
    QApplication::sendEvent(w, &e);
}
// Exports with the Rust and the C++ code from two equal projects and compares the files.
static bool sameExport(const std::function<void(Studio&)>& build) {
    if (!useRustMedia()) return true;
    QTemporaryDir dir;
    std::string e, a = (dir.path() + "/a.wav").toStdString(), b = (dir.path() + "/b.wav").toStdString();
    { Studio s; build(s); s.finishShaping(); if (!s.eng.exportMix(a, &e)) return false; s.dirty = false; }
    { Studio s; build(s); s.finishShaping(); qputenv("TONEWRIGHT_MEDIA", "cpp"); bool ok = s.eng.exportMix(b, &e); qunsetenv("TONEWRIGHT_MEDIA"); s.dirty = false; if (!ok) return false; }
    return bytesOf(a).size() > 20000 && bytesOf(a) == bytesOf(b);
}

static void checkAutomation(MainWindow& win, Studio& st) {
    int before = fails;
    auto flat = sound(48000 * 4, tone(1000, 0.05f));
    Studio s; silentStart(s);
    int a = addAudio(s, flat);
    Track* t = s.track(a);
    t->vol = 0.8f;
    std::vector<float> ref = render(s);
    // the fader moves from silence to 0.8 over eight beats; loudness follows the fader's own curve
    { AutoLane l; l.target = "vol"; l.pts = {{0, 0}, {8, 0.8f}}; t->lanes.push_back(l); }
    s.commit();
    std::vector<float> up = render(s);
    for (double beat : {1.0, 2.0, 4.0, 6.0, 7.5}) {
        size_t at = (size_t)(beat * 24000);
        double got = rms(up, at - 480, 960) / rms(ref, at - 480, 960), want = std::pow(beat / 8, 2);
        CHECK(std::fabs(got - want) < 0.01);
    }
    float jump = 0;  // no steps: a tone of 1 kHz at this level changes by at most 0.0066 * gain from one sample to the next
    for (size_t i = 1; i < up.size() && i < 190000; i++) jump = std::max(jump, std::fabs(up[i] - up[i - 1]));
    float still = 0; for (size_t i = 1; i < ref.size() && i < 190000; i++) still = std::max(still, std::fabs(ref[i] - ref[i - 1]));
    CHECK(jump < still * 1.02f);
    // switched off = the control's own setting again
    t->lanes[0].on = false; CHECK(render(s) == ref); t->lanes[0].on = true;
    // pan: left to right
    t->lanes[0].target = "pan"; t->lanes[0].pts = {{0, 0}, {8, 1}}; s.commit();
    { std::vector<float> l, r; s.eng.renderOffline(l, r, 0); CHECK(rms(l, 2000, 2000) > 20 * rms(r, 2000, 2000) && rms(r, 186000, 2000) > 20 * rms(l, 186000, 2000) && std::fabs(rms(l, 95000, 2000) / rms(r, 95000, 2000) - 1) < 0.02); }
    t->lanes.clear();

    // a filter that opens: noise gets brighter, and the knob keeps its own setting
    std::mt19937 rng(3);
    std::vector<float> noise(48000 * 4); for (float& x : noise) x = 0.05f * ((float)(rng() % 20001) / 10000.f - 1);
    Studio f; silentStart(f);
    int b = addAudio(f, sound(noise.size(), [&](size_t i) { return noise[i]; }));
    auto e = makeEffect("filter"); e->set("cut", 300); e->set("ldepth", 0); e->set("res", 0); e->prepare(48000);
    f.track(b)->addEffect(std::move(e)); f.commit(true);
    Effect* fx = f.track(b)->fx[0].get();
    std::string target = "fx" + std::to_string(fx->id) + ":cut";
    { AutoLane l; l.target = target; l.pts = {{0, 0.1f}, {8, 0.95f}}; f.track(b)->lanes.push_back(l); }
    f.commit();
    pump(f.eng, 256);  // the audio callback makes this thread round numbers near 1e-38 to zero; do so for every render below
    std::vector<float> open = render(f);
    auto bright = [&](size_t at) { double hi = 0; for (int k = 0; k < 8; k++) hi += level(open, at, 9600, 6000 + k * 500); return hi; };
    CHECK(bright(170000) > 8 * bright(4000));
    Param* cut = f.track(b)->autoParam(f.track(b)->lanes[0]);
    CHECK(cut && cut->v == 300 && cut->automated);
    f.eng.seek(4); f.eng.play(); pump(f.eng, 256);
    if (cut) CHECK(std::fabs(cut->toNorm(cut->value()) - 0.525f) < 0.01f);
    f.eng.stop();
    CHECK(Studio::targetName(*f.track(b), target).contains("Cutoff") && Studio::targetName(*f.track(b), "fx99:cut") == "Unknown");
    // kept in the project file, and undo brings back what was there
    QByteArray saved = f.serialize();
    Studio g; CHECK(g.deserialize(saved)); CHECK(g.track(0)->lanes.size() == 1 && g.track(0)->lanes[0].pts.size() == 2 && g.track(0)->lanes[0].target == target);
    for (float x : open) if (!std::isfinite(x)) { CHECK(false); break; }
    CHECK(render(g) == open);
    f.removeAutomation(b, target); CHECK(f.track(b)->lanes.empty() && !f.track(b)->fx[0]->params[1].automated);
    f.undo(); CHECK(f.track(b)->lanes.size() == 1);
    CHECK(sameExport([&](Studio& x) { silentStart(x); x.deserialize(saved); }));
    CHECK(sameExport([&](Studio& x) { shortSong(x); AutoLane l; l.target = "inst:" + x.track(4)->inst->params[2].id; l.pts = {{0, 0}, {1, 1}, {3, 0.3f}}; x.track(4)->lanes.push_back(l);
                                      l.target = "vol"; x.track(0)->lanes.push_back(l); x.commit(); }));

    // writing by moving a control while playing
    s.commit(); s.autoWrite = true; s.eng.seek(0); s.eng.play();
    for (int i = 0; i < 120; i++) {
        pump(s.eng, 1024);
        if (i > 30 && i <= 90) t->vol = 0.2f + 0.6f * (i - 30) / 60.f;  // a slow, even move
        s.writeAutomation();
    }
    s.eng.stop(); s.writeAutomation(); s.autoWrite = false;
    AutoLane* w = t->lane("vol");
    CHECK(w && w->pts.size() >= 2 && w->pts.size() < 12);  // an even move needs only a few points
    if (w) {
        CHECK(std::fabs(w->at(0) - 0.8f) < 0.02f && std::fabs(w->at(100) - 0.8f) < 0.02f);
        CHECK(std::fabs(w->at(61 * 1024 / 24000.0) - 0.5f) < 0.03f);
        for (size_t i = 1; i < w->pts.size(); i++) CHECK(w->pts[i].beat >= w->pts[i - 1].beat);
    }
    CHECK(s.canUndo());

    // drawing with the mouse
    st.newProject(true);
    auto* arr = win.findChild<ArrangeView*>();
    QWidget* v = arr->viewport();
    st.showAutomation(1, "vol");
    Track* m = st.track(1);
    auto lane = [&] { return m->lane("vol"); };
    size_t clips = m->clips.size();
    int y = ArrangeView::RULER + ArrangeView::TRACKH + ArrangeView::TRACKH / 2;
    for (int x : {80, 200, 320}) { press(v, QEvent::MouseButtonPress, {x, y}); press(v, QEvent::MouseButtonRelease, {x, y}); }
    CHECK(lane() && lane()->pts.size() == 3);
    if (lane() && lane()->pts.size() == 3) {
        double mid = lane()->pts[1].beat;
        CHECK(std::fabs(lane()->pts[1].v - 0.5f) < 0.03f);
        press(v, QEvent::MouseButtonPress, {200, y}); press(v, QEvent::MouseMove, {200, y - 10}); press(v, QEvent::MouseMove, {200, y - 20}); press(v, QEvent::MouseButtonRelease, {200, y - 20});
        CHECK(lane()->pts.size() == 3 && lane()->pts[1].v > 0.6f);
        int last = arr->beatToX(lane()->pts[2].beat);
        press(v, QEvent::MouseButtonPress, {last, y}); press(v, QEvent::MouseMove, {150, y}); press(v, QEvent::MouseMove, {20, y}); press(v, QEvent::MouseButtonRelease, {20, y});
        CHECK(lane()->pts[2].beat >= lane()->pts[1].beat);  // points cannot pass each other
        CHECK(std::fabs(lane()->pts[1].beat - mid) < 1e-9);
        QPoint first(arr->beatToX(lane()->pts[0].beat), y);
        press(v, QEvent::MouseButtonPress, first, Qt::RightButton); press(v, QEvent::MouseButtonRelease, first, Qt::RightButton);
        CHECK(lane()->pts.size() == 2);
        st.undo(); m = st.track(1); CHECK(lane() && lane()->pts.size() == 3);
    }
    CHECK(m->clips.size() == clips);  // the regions underneath stay as they are
    win.grab();
    st.showAutomation(1, ""); CHECK(st.track(1)->showLane == -1 && st.track(1)->lane("vol"));
    s.dirty = f.dirty = g.dirty = st.dirty = false;
    section("automation", before);
}

static void checkMixer(MainWindow& win, Studio& st) {
    int before = fails;
    const float G = 0.8f * 0.8f * 1.5f;  // gain of a fader at 0.8 (centre pan adds nothing)
    Studio s; silentStart(s);
    int a = addAudio(s, sound(96000, tone(500, 0.04f)));
    s.track(a)->vol = 0.8f;
    std::vector<float> alone = render(s);
    // an empty group with a send: adds the sent copy
    int b = s.addBus("");
    CHECK(render(s) == alone);
    int bus = s.track(b)->id;
    s.setSend(a, bus, 0.5f); s.commit();
    float busGain = s.track(b)->vol * s.track(b)->vol * 1.5f;
    CHECK(std::fabs(busGain - 1) < 0.001f);
    CHECK(std::fabs(rms(render(s), 20000, 40000) / rms(alone, 20000, 40000) - (1 + 0.25f)) < 0.002f);
    // routed into the group instead of the master: same loudness, and the group's fader and mute control it
    s.setSend(a, bus, 0); s.track(a)->out = bus; s.commit();
    CHECK(std::fabs(rms(render(s), 20000, 40000) / rms(alone, 20000, 40000) - 1) < 0.002f);
    s.track(b)->vol = 0.8165f / 2; CHECK(std::fabs(rms(render(s), 20000, 40000) / rms(alone, 20000, 40000) - 0.25f) < 0.002f); s.track(b)->vol = 0.8165f;
    s.track(b)->mute = true; CHECK(rms(render(s), 0, 96000) == 0); s.track(b)->mute = false;
    // solo on another track silences it, solo on itself does not
    int c = addAudio(s, sound(96000, tone(2000, 0.04f)));
    s.track(c)->solo = true; { auto x = render(s); CHECK(level(x, 20000, 40000, 500) < 1e-5 && level(x, 20000, 40000, 2000) > 0.01); } s.track(c)->solo = false;
    s.track(a)->solo = true; { auto x = render(s); CHECK(level(x, 20000, 40000, 500) > 0.01 && level(x, 20000, 40000, 2000) < 1e-5); } s.track(a)->solo = false;
    s.track(b)->solo = true; { auto x = render(s); CHECK(level(x, 20000, 40000, 500) > 0.01 && level(x, 20000, 40000, 2000) < 1e-5); } s.track(b)->solo = false;
    // deleting the group sends its tracks back to the master
    s.setSend(c, bus, 0.7f); s.commit(); s.deleteTrack(b);
    CHECK(s.track(a)->out == 0 && s.track(c - 1)->sends.empty() && level(render(s), 20000, 40000, 500) > 0.01);
    s.undo(); CHECK(s.trackCount() == 3 && s.track(a)->out == bus && s.track(c)->sends.size() == 1);

    // a shared reverb rings on after the sound; the dry sound is not doubled
    Studio r; silentStart(r);
    int d = addAudio(r, sound(24000, tone(500, 0.05f)));
    std::vector<float> dryOnly = render(r);
    int rev = r.addBus("reverb"); r.setSend(d, r.track(rev)->id, 0.9f); r.commit();
    std::vector<float> wet = render(r);
    CHECK(rms(dryOnly, 26000, 8000) < 1e-5f && rms(wet, 26000, 8000) > 5e-4f);
    CHECK(std::fabs(wet[200] - dryOnly[200]) < 1e-6f);  // the pre-delay has not passed yet
    { auto lk = r.lock(); r.track(d)->sends[0].level = 0; } CHECK(render(r) == dryOnly);

    // sidechain: a steady tone gets quieter only while the other track plays
    Studio k; silentStart(k);
    int pad = addAudio(k, sound(48000 * 4, tone(500, 0.05f)));
    int kick = addAudio(k, sound(48000, tone(60, 0.8f)), 4);  // beats 4 to 6
    k.track(kick)->vol = 0;  // it need not be heard
    auto comp = makeEffect("comp"); comp->set("thr", -30); comp->set("ratio", 20); comp->set("att", 1); comp->set("rel", 50); comp->set("makeup", 0); comp->prepare(48000);
    k.track(pad)->addEffect(std::move(comp)); k.track(pad)->fx[0]->key = k.track(kick)->id; k.commit(true);
    std::vector<float> duck = render(k);
    float loud = rms(duck, 48000, 24000), quiet = rms(duck, 110000, 24000), after = rms(duck, 165000, 20000);
    CHECK(loud > 0.02f && quiet < loud * 0.2f && std::fabs(after / loud - 1) < 0.02f);
    CHECK(std::fabs(loud - 0.05f / std::sqrt(2.f) * G * G) < 0.002f);  // untouched while the key is silent (track and master fader)
    // the order of the tracks makes no difference, and the key can be heard muted
    { auto lk = k.lock(); std::swap(k.eng.proj.tracks[0], k.eng.proj.tracks[1]); } k.commit(true); CHECK(render(k) == duck);
    QByteArray keep = k.serialize();
    Studio k2; CHECK(k2.deserialize(keep)); CHECK(k2.track(1)->fx[0]->key == k2.track(0)->id); CHECK(render(k2) == duck);
    k.deleteTrack(0); CHECK(k.track(0)->fx[0]->key == 0);
    // everything together, Rust against C++
    CHECK(sameExport([&](Studio& x) {
        shortSong(x);
        int rv = x.addBus("reverb"), gr = x.addBus("");
        for (int i : {0, 2, 4}) x.setSend(i, x.track(rv)->id, 0.3f + 0.1f * i);
        x.track(1)->out = x.track(3)->out = x.track(gr)->id;
        auto q = makeEffect("comp"); q->set("thr", -40); q->prepare(48000);
        x.track(3)->addEffect(std::move(q)); x.track(3)->fx.back()->key = x.track(0)->id;
        AutoLane l; l.target = "send:" + std::to_string(x.track(rv)->id); l.pts = {{0, 0}, {2, 1}}; x.track(2)->lanes.push_back(l);
        x.commit(true);
    }));
    // two tracks that listen to each other must not hang
    k.newProject(true);
    for (int i : {0, 1}) { auto q = makeEffect("comp"); q->prepare(48000); k.track(i)->addEffect(std::move(q)); k.track(i)->fx.back()->key = k.track(1 - i)->id; }
    k.commit(true); k.eng.seek(0); k.eng.play(); pump(k.eng, 4800); k.eng.stop();

    // the mixer tab
    st.newProject(true);
    auto* mx = win.findChild<MixerPanel*>();
    CHECK(mx);
    int rv = st.addBus("reverb");
    if (mx) {
        auto* tabs = win.findChild<QTabWidget*>(); tabs->setCurrentWidget(mx); QApplication::processEvents();
        st.setSend(0, st.track(rv)->id, 0.4f); st.commit();
        int knobs = 0; for (Knob* n : mx->findChildren<Knob*>()) knobs += n->toolTip().startsWith("How much");
        CHECK(knobs == st.trackCount() - 1);
        st.eng.seek(0); st.eng.play(); pump(st.eng, 48000); mx->tick(0.5f, 0.5f); win.grab(); st.eng.stop();
        st.deleteTrack(rv); QApplication::processEvents(); mx->tick(0, 0); win.grab();
        st.undo(); QApplication::processEvents(); mx->tick(0, 0); CHECK(st.track(0)->sends.size() == 1);
    }
    s.dirty = r.dirty = k.dirty = k2.dirty = st.dirty = false;
    section("mixer, shared effects and sidechain", before);
}

static void checkStretch() {
    int before = fails;
    auto src = sound(96000, tone(440, 0.3f));
    double worst = 0;
    // length and pitch are independent of each other
    for (double st : {0.5, 0.8, 1.0, 1.5, 3.0}) for (float semi : {-12.f, 0.f, 7.f, 12.f}) {
        auto o = shapeAudio(*src, st, semi, 48000);
        CHECK(o->frames() == (size_t)std::llround(96000 * st));
        double hz = 440 * std::pow(2.0, semi / 12), got = pitchOf(o->L, o->frames() / 4, o->frames() / 2), cents = 1200 * std::log2(got / hz);
        worst = std::max(worst, std::fabs(cents));
        CHECK(std::fabs(cents) < 5);  // smaller than anyone can hear
        float loud = rms(o->L, o->frames() / 4, o->frames() / 2) * std::sqrt(2.f);
        if (std::fabs(loud - 0.3f) >= 0.03f) fprintf(stderr, "  length %.2f, pitch %+.0f: level %.3f instead of 0.300\n", st, semi, loud);
        CHECK(std::fabs(loud - 0.3f) < 0.03f);
        // nothing else but the tone, looked at in short pieces
        for (int k = 1; k < 4; k++) { size_t from = o->frames() * k / 5; double at = level(o->L, from, 4800, got); CHECK(at > (st * std::pow(2, semi / 12) > 4 ? 0.2 : 0.24)); for (double other : {got * 1.5, got * 2, got * 0.5}) CHECK(level(o->L, from, 4800, other) < at * 0.05); }
    }
    fprintf(stderr, "  largest pitch error %.2f cents\n", worst);
    CHECK(shapeAudio(*src, 1.3, 3, 48000)->L == shapeAudio(*src, 1.3, 3, 48000)->L);  // the same every time
    {
        auto minute = sound(48000 * 60, tone(330, 0.2f));
        QElapsedTimer c; c.start(); shapeAudio(*minute, 1.25, 0, 48000); double a = c.restart() / 1000.0; shapeAudio(*minute, 1, 3, 48000);
        fprintf(stderr, "  one minute of sound: stretched in %.1f s, pitch changed in %.1f s\n", a, c.elapsed() / 1000.0);
    }
    // hits stay where they belong
    auto hits = sound(96000, [](size_t i) { size_t k = i % 24000; return k < 2000 ? 0.7f * (float)std::exp(-(double)k / 300) * (float)std::sin(k * 0.3) : 0.f; });
    auto slow = shapeAudio(*hits, 1.5, 0, 48000);
    for (int h = 1; h < 4; h++) {
        size_t want = (size_t)(h * 24000 * 1.5), best = 0; float top = 0;
        for (size_t i = want - 6000; i < want + 6000; i++) if (std::fabs(slow->L[i]) > top) { top = std::fabs(slow->L[i]); best = i; }
        CHECK(std::abs((long)best - (long)want) < 960 && top > 0.2f);  // within 20 ms
    }
    // very short, silent and empty sounds
    for (size_t n : {(size_t)1, (size_t)100, (size_t)3000}) for (double st : {0.125, 1.0, 8.0}) {
        auto o = shapeAudio(*sound(n, tone(440, 0.3f)), st, 5, 48000);
        bool fine = o->frames() == std::max<size_t>(1, (size_t)std::llround(n * st));
        for (float x : o->L) fine &= std::isfinite(x) && std::fabs(x) < 2;
        CHECK(fine);
    }

    // a region: made in the background, then heard; undo restores the original without waiting
    Studio s; silentStart(s);
    int a = addAudio(s, src);
    std::vector<float> plain = render(s);
    { auto lk = s.lock(); Studio::reshape(s.track(a)->clips[0], 1.5, 12); }
    CHECK(std::fabs(s.track(a)->clips[0].len - 6) < 1e-6);
    s.commit();
    CHECK(s.isShaping() || s.track(a)->clips[0].shaped);
    QElapsedTimer clock; clock.start();
    while (s.isShaping() && clock.elapsed() < 10000) QApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
    CHECK(!s.isShaping() && s.track(a)->clips[0].shaped);
    std::vector<float> now = render(s);
    CHECK(level(now, 40000, 60000, 880) > 10 * level(now, 40000, 60000, 440) && rms(now, 130000, 10000) > 0.05f && rms(now, 145000, 5000) < 1e-3f);
    s.undo(); CHECK(!s.track(a)->clips[0].isShaped() && render(s) == plain);
    s.redo(); CHECK(s.track(a)->clips[0].isShaped() && s.track(a)->clips[0].shaped && !s.isShaping());  // still in memory
    CHECK(render(s) == now);
    // follow the song tempo: still six beats, now shorter in time and at the same pitch
    s.track(a)->clips[0].followTempo = true;
    s.eng.setTempo(180); s.commit();
    CHECK(std::fabs(s.track(a)->clips[0].len - 6) < 1e-6 && std::fabs(s.track(a)->clips[0].stretch - 1) < 1e-6);
    { auto x = render(s); CHECK(level(x, 20000, 60000, 880) > 0.02 && rms(x, 97000, 4000) < 1e-3f); }
    // saved with the project
    QTemporaryDir dir;
    writeAudio((dir.path() + "/tone.wav").toStdString(), src->L, src->R, 48000);
    Studio p; silentStart(p); QString err;
    CHECK(p.importAudio(dir.path() + "/tone.wav", -1, 0, &err));
    int pi = p.trackCount() - 1;
    { auto lk = p.lock(); Studio::reshape(p.track(pi)->clips[0], 0.75, -5.5f); p.track(pi)->clips[0].followTempo = true; } p.commit();
    CHECK(p.save(dir.path() + "/p.twproj", &err));
    auto before2 = render(p);
    Studio q; CHECK(q.load(dir.path() + "/p.twproj", &err));
    CHECK(q.track(pi) && q.track(pi)->clips.size() == 1 && q.track(pi)->clips[0].stretch == 0.75 && q.track(pi)->clips[0].pitch == -5.5f && q.track(pi)->clips[0].followTempo);
    CHECK(render(q) == before2);
    QString path = dir.path() + "/p.twproj";
    CHECK(sameExport([&](Studio& x) { QString e; x.load(path, &e); }));
    s.dirty = p.dirty = q.dirty = false;
    section("time-stretch and pitch", before);
}

static void checkTakes(MainWindow& win, Studio& st) {
    int before = fails;
    Studio s; s.newProject(false); s.eng.setTempo(120); s.eng.proj.countIn = 0;
    s.eng.proj.loopOn = true; s.eng.proj.loopStart = 0; s.eng.proj.loopEnd = 4; s.eng.seek(0);
    // three times round a cycle of four beats, one different note each time
    s.toggleRecord();
    for (int pass = 0; pass < 3; pass++) {
        pump(s.eng, 24000); s.eng.liveNote(60 + pass, 0.8f, true); pump(s.eng, 12000); s.eng.liveNote(60 + pass, 0, false);
        pump(s.eng, 59904);  // together exactly one time round
    }
    s.stop();
    Track* t = s.track(0);
    CHECK(t->clips.size() == 1);
    if (t->clips.size() == 1) {
        Clip& c = t->clips[0];
        CHECK(c.takes.size() == 3 && std::fabs(c.start) < 1e-9 && std::fabs(c.len - 4) < 1e-9);
        for (int i = 0; i < (int)c.takes.size(); i++) { c.useTake(i); CHECK(c.take == i && c.notes.size() == 1 && c.notes[0].pitch == 60 + i); }
        c.useTake(0); s.commit();
        QByteArray d = s.serialize();
        Studio r; CHECK(r.deserialize(d) && r.serialize() == d);
        CHECK(r.track(0)->clips[0].takes.size() == 3 && r.track(0)->clips[0].notes[0].pitch == 60);
        r.track(0)->clips[0].useTake(2); CHECK(r.track(0)->clips[0].notes[0].pitch == 62);
        c.dropTake(0); CHECK(c.takes.size() == 2 && c.take == 0 && c.notes[0].pitch == 61);
        c.useTake(1); c.dropTake(0); CHECK(c.takes.empty() && c.notes[0].pitch == 62);
        r.dirty = false;
    }
    // drums are layered into one pattern instead, unless takes are asked for
    for (int mode : {0, 1}) {
        s.newProject(false); s.setPatch(0, "Studio Kit"); s.eng.setTempo(120); s.eng.proj.countIn = 0; s.eng.proj.cycleTakes = mode;
        s.eng.proj.loopOn = true; s.eng.proj.loopStart = 0; s.eng.proj.loopEnd = 4; s.eng.seek(0);
        s.toggleRecord();
        for (int pass = 0; pass < 2; pass++) { pump(s.eng, 24000); s.eng.liveNote(36 + pass * 2, 0.8f, true); pump(s.eng, 2400); s.eng.liveNote(36 + pass * 2, 0, false); pump(s.eng, 69888); }
        s.stop();
        CHECK(s.track(0)->clips.size() == 1);
        if (s.track(0)->clips.size() == 1) CHECK(mode ? s.track(0)->clips[0].takes.size() == 2 : (s.track(0)->clips[0].takes.empty() && s.track(0)->clips[0].notes.size() == 2));
    }
    // audio: each time round is a take of its own; recording again from the same place adds another
    silentStart(s); s.eng.proj.countIn = 0;
    int a = s.addTrack(Track::Audio, QString()); s.selectTrack(a);
    s.eng.hasInput = true; s.eng.inCh = 2;
    s.eng.proj.loopOn = true; s.eng.proj.loopStart = 4; s.eng.proj.loopEnd = 6; s.eng.seek(4);
    std::vector<float> in(512), out(512);
    s.toggleRecord();
    for (int i = 0; i < 48000 * 3 / 256; i++) { float v = 0.1f * (1 + i * 256 / 48000); std::fill(in.begin(), in.end(), v); s.eng.audioCallback(in.data(), out.data(), 256); }
    s.stop();
    t = s.track(a);
    CHECK(t->clips.size() == 1);
    std::vector<std::string> files;
    if (t->clips.size() == 1) {
        Clip& c = t->clips[0];
        files.push_back(c.audio->path);
        CHECK(c.takes.size() == 3 && std::fabs(c.start - 4) < 1e-6 && std::fabs(c.len - 2) < 1e-6);
        for (int i = 0; i < (int)c.takes.size(); i++) { c.useTake(i); size_t mid = (size_t)((c.audioOffset + 0.5) * 48000); CHECK(mid < c.audio->frames() && std::fabs(c.audio->L[mid] - 0.1f * (1 + i)) < 0.001f); }
    }
    s.eng.proj.loopOn = false; s.eng.seek(16); s.toggleRecord(); pump(s.eng, 24000); s.stop();
    s.eng.seek(16); s.toggleRecord(); pump(s.eng, 48000); s.stop();
    CHECK(t->clips.size() == 2 && t->clips.back().takes.size() == 2 && t->clips.back().take == 1);
    if (t->clips.size() == 2 && t->clips[1].takes.size() == 2) {
        files.push_back(t->clips[1].audio->path); files.push_back(t->clips[1].takes[0].audio->path);
        CHECK(files[1] != files[2] && std::fabs(t->clips[1].len - 2) < 0.03);
    }
    for (auto& f : files) QFile::remove(QString::fromStdString(f));

    // picking the best parts: split a region with takes in the timeline and choose a different take on each side
    st.newProject(false);
    {
        auto lk = st.lock();
        Clip c; c.start = 0; c.len = c.contentLen = 8;
        for (int i = 0; i < 2; i++) { Take k; k.name = "Take " + std::to_string(i + 1); if (i == 0) for (int n = 0; n < 8; n++) k.notes.push_back({(double)n, 1, 60, 0.8f}); c.takes.push_back(k); }
        c.take = 1; for (int n = 0; n < 8; n++) c.notes.push_back({(double)n, 1, 72, 0.8f});
        st.track(0)->clips = {c};
    }
    st.commit(); st.selectClip(0, 0); st.eng.seek(4);
    auto* arr = win.findChild<ArrangeView*>();
    win.grab();
    arr->splitSelected();
    auto& cs = st.track(0)->clips;
    CHECK(cs.size() == 2);
    if (cs.size() == 2) {
        CHECK(cs[0].takes.size() == 2 && cs[1].takes.size() == 2);
        cs[1].useTake(0);
        CHECK(cs[0].notes.size() == 4 && cs[1].notes.size() == 4 && cs[0].notes[0].pitch == 72 && cs[1].notes[0].pitch == 60 && std::fabs(cs[1].notes[0].start) < 1e-9);
        cs[0].useTake(0); CHECK(cs[0].notes.size() == 4 && cs[0].notes[3].pitch == 60);
    }
    s.dirty = st.dirty = false;
    section("takes", before);
}

static void checkLoudness() {
    int before = fails;
    auto run = [](Loudness& m, const std::vector<float>& l, const std::vector<float>& r) { for (size_t i = 0; i < l.size(); i += 64) m.process(&l[i], &r[i], (int)std::min<size_t>(64, l.size() - i)); };
    // reference levels of EBU Tech 3341: a 1 kHz tone on both channels at -23 dBFS is -23 LUFS
    for (int rate : {44100, 48000, 96000}) for (double db : {-23.0, -33.0}) {
        Loudness m; m.prepare(rate);
        std::vector<float> x((size_t)rate * 5); for (size_t i = 0; i < x.size(); i++) x[i] = (float)(std::pow(10, db / 20) * std::sin(2 * M_PI * 1000 * i / rate));
        run(m, x, x);
        CHECK(std::fabs(m.integrated - db) < 0.1 && std::fabs(m.shortTerm - db) < 0.1 && std::fabs(m.momentary - db) < 0.1 && std::fabs(m.truePeak - db) < 0.2);
    }
    {   // case 3: quiet passages before and after do not count (-36, -23, -36)
        Loudness m; m.prepare(48000);
        std::vector<float> x;
        for (auto [db, sec] : {std::pair(-36.0, 10), std::pair(-23.0, 60), std::pair(-36.0, 10)}) for (int i = 0; i < sec * 48000; i++) x.push_back((float)(std::pow(10, db / 20) * std::sin(2 * M_PI * 1000 * i / 48000.0)));
        run(m, x, x); CHECK(std::fabs(m.integrated + 23) < 0.1);
        CHECK(std::fabs(m.momentary + 36) < 0.1);
        m.reset(); CHECK(m.integrated <= Loudness::SILENT);
    }
    {   // peaks between the samples: a tone at a quarter of the rate, sampled 45 degrees off its top
        Loudness m; m.prepare(48000);
        std::vector<float> x(48000); for (size_t i = 0; i < x.size(); i++) x[i] = 0.5f * (float)std::sin(2 * M_PI * i / 4 + M_PI / 4);
        run(m, x, x); CHECK(std::fabs(m.truePeak - 20 * std::log10(0.5)) < 0.3);
        std::vector<float> z(48000, 0.f); m.reset(); run(m, z, z); CHECK(m.integrated <= Loudness::SILENT && m.truePeak <= Loudness::SILENT);
    }
    // the values reported after an export belong to the file
    Studio s; silentStart(s); addAudio(s, sound(48000 * 4, tone(1000, 0.2f)));
    QTemporaryDir dir; std::string e, f = (dir.path() + "/x.wav").toStdString();
    float lufs[2], peak[2];
    for (int i = 0; i < 2; i++) { if (i) qputenv("TONEWRIGHT_MEDIA", "cpp"); CHECK(s.eng.exportMix(f, &e)); qunsetenv("TONEWRIGHT_MEDIA"); lufs[i] = s.eng.exportLufs; peak[i] = s.eng.exportPeak; }
    auto d = loadAudio(f, 48000); Loudness m; m.prepare(48000); if (d) run(m, d->L, d->R);
    CHECK(lufs[0] == lufs[1] && peak[0] == peak[1] && std::fabs(m.integrated - lufs[0]) < 0.02 && std::fabs(m.truePeak - peak[0]) < 0.02);
    s.dirty = false;
    section("loudness meter", before);
}

static void checkTimeSigs(MainWindow& win, Studio& st) {
    int before = fails;
    Project p;
    p.setSig(0, 3, 4); p.setSig(4, 7, 8); p.setSig(6, 6, 8);  // 4 bars of 3 beats, 2 of 3.5, then 3 each
    double want[] = {0, 3, 6, 9, 12, 15.5, 19, 22, 25};
    for (int i = 0; i < 9; i++) { CHECK(std::fabs(p.barStart(i) - want[i]) < 1e-9); CHECK(p.barAt(want[i] + 1e-6) == i && p.barAt(want[i] + 2.9) == i); }
    CHECK(p.barCeil(12) == 12 && p.barCeil(12.1) == 15.5 && p.barFloor(18.9) == 15.5 && p.sigAt(20).num == 6);
    p.setSig(4, 0, 4); CHECK(p.sigs.size() == 2 && std::fabs(p.barStart(5) - 15) < 1e-9);
    p.setSig(4, 3, 4); CHECK(p.barStart(5) == 15);
    // random maps: every bar begins where the one before ends
    std::mt19937 rng(5);
    for (int round = 0; round < 200; round++) {
        Project q; const int dens[] = {1, 2, 4, 8, 16, 32};
        for (int k = 0; k < 6; k++) q.setSig(k ? (int)(rng() % 40) : 0, 1 + (int)(rng() % 32), dens[rng() % 6]);
        bool ok = q.sigs[0].bar == 0;
        for (int b = 0; b < 60 && ok; b++) { double x = q.barStart(b), y = q.barStart(b + 1); ok = std::fabs(y - x - q.sigAt(x + 1e-9).beats()) < 1e-9 && q.barAt((x + y) / 2) == b && std::fabs(q.barCeil((x + y) / 2) - y) < 1e-9; }
        CHECK(ok);
    }
    QSize z; CHECK(Studio::parseTimeSig(" 11/8 ", z) && z == QSize(11, 8));
    for (const char* bad : {"", "4", "0/4", "33/4", "4/3", "4/", "a/b", "4/4/4", "-3/4"}) CHECK(!Studio::parseTimeSig(bad, z));
    // the click marks every bar of a song that changes
    Studio s; silentStart(s); s.eng.proj.metronome = true;
    s.setTimeSig(0, 3, 4); s.setTimeSig(2, 7, 8); s.commit();
    s.eng.seek(0); s.eng.play();
    std::vector<float> heard, in(128), out(128);
    for (int i = 0; i < 24000 * 13 / 64; i++) { s.eng.audioCallback(in.data(), out.data(), 64); for (int k = 0; k < 64; k++) heard.push_back(out[k * 2]); }
    s.eng.stop();
    std::vector<double> bars, others;
    for (double b = 0; b < 12.9; b += 0.5) {
        size_t at = (size_t)(b * 24000);
        double hi = level(heard, at, 1440, 1600), lo = level(heard, at, 1440, 1050);
        if (std::max(hi, lo) < 0.01) continue;
        (hi > lo ? bars : others).push_back(b);
    }
    CHECK((bars == std::vector<double>{0, 3, 6, 9.5}));
    CHECK((others == std::vector<double>{1, 2, 4, 5, 6.5, 7, 7.5, 8, 8.5, 9, 10, 10.5, 11, 11.5, 12, 12.5}));
    QByteArray d = s.serialize(); Studio r; CHECK(r.deserialize(d) && r.eng.proj.sigs.size() == 2 && r.eng.proj.sigs[1].num == 7);
    s.undo(); CHECK(s.eng.proj.sigs.size() == 1);
    // drawn without trouble at every zoom
    st.newProject(true); st.setTimeSig(0, 5, 4); st.setTimeSig(3, 7, 8); st.setTimeSig(5, 12, 8); st.selectClip(0, 0);
    win.grab(); st.setTimeSig(3, 0, 4); win.grab();
    s.dirty = r.dirty = st.dirty = false;
    section("time signatures", before);
}

void checkPlugins(MainWindow& win, Studio& st);
void checkRegions(MainWindow& win, Studio& st);
void checkPunch(MainWindow& win, Studio& st);
void checkMarkers(MainWindow& win, Studio& st);
void checkNewEffects();
void checkDrop(MainWindow& win, Studio& st);
void checkMcp();
void checkKeyboards(MainWindow& win, Studio& st);
void checkSilence(MainWindow& win, Studio& st);
void checkMetronome(MainWindow& win, Studio& st);
void checkEditing(MainWindow& win, Studio& st);
void checkJoystick(Studio& st);

void checkFeatures(MainWindow& win, Studio& st) {
    // TONEWRIGHT_SELFTEST_PART=<name> runs one of these alone, so they can run side by side
    const QByteArray only = qgetenv("TONEWRIGHT_SELFTEST_PART");
    int ran = 0;
    auto part = [&](const char* name, auto run) { if (only.isEmpty() || only == "features" || only == name) { ran++; run(); } };
    part("autosave", checkAutosave);
    part("countin", checkCountIn);
    part("midi", checkMidi);
    part("stems", checkStems);
    part("automation", [&] { checkAutomation(win, st); });
    part("mixer", [&] { checkMixer(win, st); });
    part("stretch", checkStretch);
    part("takes", [&] { checkTakes(win, st); });
    part("loudness", checkLoudness);
    part("timesig", [&] { checkTimeSigs(win, st); });
    part("plugins", [&] { checkPlugins(win, st); });
    part("regions", [&] { checkRegions(win, st); });
    part("punch", [&] { checkPunch(win, st); });
    part("markers", [&] { checkMarkers(win, st); });
    part("effects", [&] { checkNewEffects(); });
    part("drop", [&] { checkDrop(win, st); });
    part("mcp", [&] { checkMcp(); });
    part("keyboards", [&] { checkKeyboards(win, st); });
    part("silence", [&] { checkSilence(win, st); });
    part("metronome", [&] { checkMetronome(win, st); });
    part("editing", [&] { checkEditing(win, st); });
    part("joystick", [&] { checkJoystick(st); });
    CHECK(ran > 0);  // no such part
}

// ---- outside plugins, with the small test plugin from tests/ ----
static HostedPart* part(Plugin* p) { return p ? hostedPart(p) : nullptr; }

void checkPlugins(MainWindow& win, Studio& st) {
    int before = fails;
    QString built = QCoreApplication::applicationDirPath() + "/test-plugins/test_plugin.clap";
    if (!QFile::exists(built)) { fprintf(stderr, "outside plugins: test plugin not built, skipped\n"); return; }
    QTemporaryDir dir;
    QDir(dir.path()).mkpath("clap/sub"); QDir(dir.path()).mkpath("none");
    QFile::copy(built, dir.path() + "/clap/sub/good.clap");
    { QFile f(dir.path() + "/clap/junk.clap"); if (f.open(QIODevice::WriteOnly)) f.write("not a plugin"); }
    qputenv("XDG_CACHE_HOME", dir.path().toLocal8Bit()); qputenv("CLAP_PATH", (dir.path() + "/clap").toLocal8Bit());
    const QByteArray home = qgetenv("HOME"); qputenv("HOME", (dir.path() + "/none").toLocal8Bit());
    PluginList& l = PluginList::get();
    auto wait = [&] { QElapsedTimer t; t.start(); while (l.scanning() && t.elapsed() < 60000) QApplication::processEvents(QEventLoop::WaitForMoreEvents, 50); CHECK(!l.scanning()); };
    auto find = [&](const char* id) { for (auto& p : l.plugins) if (p.id == id) return p; return PluginInfo(); };
    // a file that is no plugin and one that crashes do no harm
    qputenv("TONEWRIGHT_TEST_CRASH", "1"); l.scan(); wait();
    CHECK(find("test.gain").id.empty());
    int broken = 0; for (auto& b : l.broken) broken += (b.file.endsWith("good.clap") || b.file.endsWith("junk.clap")) && !b.why.isEmpty();
    CHECK(broken == 2);
    qunsetenv("TONEWRIGHT_TEST_CRASH");
    l.scan(); wait(); CHECK(find("test.gain").id.empty());  // remembered, not tried at every start
    l.scan(true); wait();
    PluginInfo gain = find("test.gain"), toneInfo = find("test.tone");
    CHECK(gain.name == "Test Gain" && !gain.instrument && toneInfo.instrument && toneInfo.vendor == "Tonewright");
    qputenv("HOME", home);
    if (gain.id.empty() || toneInfo.id.empty()) return;

    // an effect: same sound, 100 samples late, and other tracks kept in time with it
    QString err;
    Studio s; silentStart(s);
    int a = addAudio(s, sound(96000, tone(500, 0.05f)));
    std::vector<float> plain = render(s);
    CHECK(s.addOutsideEffect(a, gain, &err));
    HostedPart* h = part(s.track(a)->fx[0].get());
    CHECK(h && h->host && h->host->latency() == 100 && s.track(a)->fx[0]->params.size() == 2 && s.track(a)->fx[0]->canKey);
    CHECK(render(s) == plain);  // the delay is taken off again
    int b = addAudio(s, sound(96000, tone(500, -0.05f)));
    { auto x = render(s); float most = 0; for (float v : x) most = std::max(most, std::fabs(v)); CHECK(most < 1e-6f); }  // cancels only if both are exactly in time
    s.deleteTrack(b);
    // parameters, their texts, undo without starting the plugin again
    Hosted* running = part(s.track(a)->fx[0].get())->host.get();
    s.track(a)->fx[0]->set("7", 0.5f);
    CHECK(std::fabs(rms(render(s), 20000, 40000) / rms(plain, 20000, 40000) - 0.5f) < 1e-3f);
    CHECK(s.track(a)->fx[0]->params[0].show(0.5f) == "50 %");
    s.commit(); s.commit();  // the second one changed nothing
    s.undo();
    CHECK(part(s.track(a)->fx[0].get())->host.get() == running && s.track(a)->fx[0]->params[0].v == 1);
    CHECK(render(s) == plain);
    s.redo(); CHECK(s.track(a)->fx[0]->params[0].v == 0.5f);
    CHECK(std::fabs(rms(render(s), 20000, 40000) / rms(plain, 20000, 40000) - 0.5f) < 1e-3f);
    // the plugin moves one of its own controls: noticed, saved, one undo step
    s.track(a)->fx[0]->set("9", 2); render(s);
    s.idleHosts(); CHECK(s.track(a)->fx[0]->params[0].v == 0.25f);
    { QElapsedTimer t; t.start(); while (t.elapsed() < 800) { s.idleHosts(); QThread::msleep(30); } }
    QByteArray saved = s.serialize();
    s.undo(); CHECK(s.track(a)->fx[0]->params[0].v == 0.5f && s.track(a)->fx[0]->params[1].v == 0);
    // automation
    s.track(a)->fx[0]->set("9", 0); s.track(a)->fx[0]->set("7", 1);
    { AutoLane l; l.target = "fx" + std::to_string(s.track(a)->fx[0]->id) + ":7"; l.pts = {{0, 0}, {4, 0.5f}}; s.track(a)->lanes.push_back(l); } s.commit();
    { auto x = render(s); CHECK(std::fabs(rms(x, 47520, 960) / rms(plain, 47520, 960) - 0.5f) < 0.02f); }
    s.track(a)->lanes.clear(); s.commit();
    // sidechain
    int k = addAudio(s, sound(24000, tone(100, 0.9f)), 2); s.track(k)->vol = 0;
    s.track(a)->fx[0]->key = s.track(k)->id; s.commit();
    { auto x = render(s); CHECK(rms(x, 10000, 10000) > 0.01f && level(x, 50000, 20000, 500) < 0.1 * level(x, 10000, 20000, 500)); }
    // saved projects: settings come back in a new program, and are kept even if the plugin is gone
    Studio r; CHECK(r.deserialize(saved));
    CHECK(r.track(a)->fx[0]->params[0].v == 0.25f && r.track(a)->fx[0]->params[1].v == 2 && part(r.track(a)->fx[0].get())->host.get() != running);
    Studio off; off.hosts.disabled = true; CHECK(off.deserialize(saved));
    CHECK(!part(off.track(a)->fx[0].get())->host && off.track(a)->fx[0]->name == "Test Gain (not available)");
    CHECK(render(off) == plain);  // lets the sound through
    { Studio again; CHECK(again.deserialize(off.serialize())); CHECK(again.track(a)->fx[0]->params[0].v == 0.25f); }

    // an instrument
    Studio t; t.newProject(false); t.eng.setTempo(120);
    CHECK(t.useInstrument(0, toneInfo, &err)); t.track(0)->fx.clear();
    CHECK(t.track(0)->patch == "Test Tone");
    { Clip c; c.start = 0; c.len = c.contentLen = 4; c.notes = {{0, 1, 69, 1.f}, {2, 1, 81, 1.f}}; t.track(0)->clips = {c}; } t.commit(true);
    { auto x = render(t); CHECK(std::fabs(pitchOf(x, 4000, 16000) - 440) < 1 && rms(x, 26000, 20000) < 1e-5f && std::fabs(pitchOf(x, 52000, 16000) - 880) < 1); CHECK(render(t) == x); }
    t.eng.liveNote(69, 1, true); t.eng.liveControl(2, 2.f);
    { std::vector<float> in(512), out(512), x; for (int i = 0; i < 100; i++) { t.eng.audioCallback(in.data(), out.data(), 256); for (int j = 0; j < 256; j++) x.push_back(out[j * 2]); } CHECK(std::fabs(pitchOf(x, 6000, 19000) - 440 * std::pow(2, 2 / 12.0)) < 1); }  // pitch bend
    t.eng.liveControl(2, 0); t.eng.liveNote(69, 0, false);
    CHECK(!t.useInstrument(0, {"clap", "/nowhere.clap", "x", "Gone", "", "", true}, &err) && !err.isEmpty() && t.track(0)->patch == "Test Tone");
    // Rust and C++ exports agree, with plugins working on several cores
    QByteArray both = t.serialize();
    CHECK(sameExport([&](Studio& x) { x.deserialize(both); x.addTrack(Track::Midi, "Finger Bass"); QString e; x.addOutsideEffect(0, gain, &e); x.addOutsideEffect(1, gain, &e); }));
    // the window
    st.newProject(true); CHECK(st.addOutsideEffect(0, gain, &err)); st.selectTrack(0); QApplication::processEvents(); win.grab();
    { PluginDialog d(false, &win); d.show(); wait(); QApplication::processEvents(); d.grab(); CHECK(d.chosen().id == "test.gain"); }
    st.newProject(false);
    s.dirty = r.dirty = off.dirty = t.dirty = st.dirty = false;
    section("outside plugins", before);
}

// tonewright --check-plugin <format> <path> <id> [seconds with its window open]
// Tries one installed plugin the way a project would use it and prints one line about it.
int checkOnePlugin(const PluginInfo& p, double window) {
    auto fail = [&](const QString& why) { printf("BAD  %-5s %-44s %s\n", p.format.c_str(), p.name.c_str(), why.toUtf8().constData()); fflush(stdout); return 1; };
    QElapsedTimer clock; clock.start();
    QString err; QStringList odd;
    Studio s; silentStart(s);
    int ti;
    if (p.instrument) {
        s.newProject(false); s.eng.setTempo(120);
        ti = 0; s.track(0)->fx.clear();
        if (!s.useInstrument(0, p, &err)) return fail(err);
        Clip c; c.start = 0; c.len = c.contentLen = 4; c.notes = {{0, 1, 60, 0.9f}, {1, 1, 64, 0.9f}, {2, 1, 67, 0.9f}}; s.track(0)->clips = {c}; s.commit(true);
    } else {
        uint32_t seed = 1;
        ti = addAudio(s, sound(96000, [&](size_t i) { seed = seed * 1664525 + 1013904223; return 0.15f * (float)std::sin(2 * M_PI * 220 * i / 48000.0) + 0.05f * ((float)(seed >> 8) / 8388608.f - 1); }));
        if (!s.addOutsideEffect(ti, p, &err)) return fail(err);
    }
    qint64 loaded = clock.elapsed();
    auto plug = [&](Studio& x) -> Plugin* { return p.instrument ? (Plugin*)x.track(ti)->inst.get() : (Plugin*)x.track(ti)->fx[0].get(); };
    Hosted* h = part(plug(s))->host.get();
    if (h->rate <= 0) return fail("it did not start");
    clock.restart();
    auto a = render(s);
    double speed = (double)a.size() / 48.0 / std::max<qint64>(1, clock.elapsed());
    float loud = rms(a, 0, 96000), most = 0;
    for (float v : a) { if (!std::isfinite(v)) return fail("the sound has invalid values"); most = std::max(most, std::fabs(v)); }
    if (loud < 1e-5f) odd << "silent";
    // move the first few controls, save, open again: the same settings
    size_t n = plug(s)->params.size(), stuck = 0; int moved = 0;
    for (auto& q : plug(s)->params) { if (q.integer || moved++ >= 5) continue; q.v = q.min + (q.max - q.min) * 0.4f; }
    render(s); s.idleHosts(); s.commit();
    QByteArray saved = s.serialize();
    std::vector<float> want; for (auto& q : plug(s)->params) want.push_back(q.v);
    {
        Studio r; if (!r.deserialize(saved, &err)) return fail("project: " + err);
        if (!part(plug(r))->host) return fail("could not be opened from a project");
        if (plug(r)->params.size() != want.size()) odd << "other controls after opening";
        else for (size_t i = 0; i < want.size(); i++) {
            auto& q = plug(r)->params[i];
            if (std::fabs(q.v - want[i]) > 0.002f * std::max(1e-6f, q.max - q.min) && q.show(q.v) != q.show(want[i])) { if (!stuck++) odd << QString("%1 is %2 instead of %3").arg(QString::fromStdString(q.name)).arg(q.v).arg(want[i]); }
        }
        if (stuck > 1) odd << QString("%1 settings differ").arg(stuck);
        render(r); r.idleHosts();
        r.dirty = false;
    }
    // undo keeps the running plugin
    if (s.canUndo() && moved) {
        s.undo(); if (!p.instrument && s.track(ti)->fx.empty()) odd << "moving a control was no undo step"; else if (part(plug(s))->host.get() != h) odd << "undo started it again";
        s.redo();
    }
    // every parameter to other places; each has a name and a text
    for (float where : {0.f, 1.f, 0.37f}) {
        for (auto& q : plug(s)->params) { q.v = q.min + (q.max - q.min) * where; if (q.integer) q.v = std::round(q.v); (void)q.show(q.v); if (q.name.empty()) odd << "a control without a name"; }
        for (float v : render(s)) if (!std::isfinite(v)) return fail("invalid values after moving the controls");
        s.idleHosts();
    }
    QString win = "-";
    if (window > 0 && h->hasEditor()) {
        std::string why;
        win = h->openEditor(&why) ? "window" : "no window: " + QString::fromStdString(why);
        QElapsedTimer t; t.start();
        while (win == "window" && t.elapsed() < window * 1000) { s.idleHosts(); QApplication::processEvents(QEventLoop::AllEvents, 10); if (s.eng.posBeats() < 1) { std::vector<float> in(512), out(512); s.eng.audioCallback(in.data(), out.data(), 256); } QThread::msleep(5); }
        if (win == "window" && !h->editorOpen()) odd << "the window closed by itself";
        if (h->editorOpen()) h->closeEditor();
        if (h->editorOpen()) odd << "the window stayed open";
        if (win == "window") { if (!h->openEditor(&why)) odd << "the window did not open twice"; for (int i = 0; i < 20; i++) { s.idleHosts(); QApplication::processEvents(); QThread::msleep(10); } }  // closed together with the project
    }
    s.dirty = false;
    printf("%s %-5s %-44s %4zu controls, %5d late, %s, load %lld ms, %.0fx real time, level %.3f peak %.2f%s%s\n", odd.isEmpty() ? "ok  " : "ODD ", p.format.c_str(), p.name.c_str(), n, h->latency(), win.toUtf8().constData(), (long long)loaded, speed, loud, most,
           odd.isEmpty() ? "" : "  <- ", odd.join("; ").toUtf8().constData());
    fflush(stdout);
    return odd.isEmpty() ? 0 : 3;
}

// ---- fades, gain, splits and crossfades ----
static float loudest(const std::vector<float>& a, const std::vector<float>& b, size_t from = 0, size_t to = (size_t)-1) {
    float d = 0;
    for (size_t i = from; i < std::min({a.size(), b.size(), to}); i++) d = std::max(d, std::fabs(a[i] - b[i]));
    return d;
}

void checkRegions(MainWindow& win, Studio& st) {
    int before = fails;
    Studio s; silentStart(s);
    int a = addAudio(s, sound(96000, [](size_t) { return 0.1f; }));  // four beats
    Clip* c = &s.track(a)->clips[0];
    std::vector<float> whole = render(s);
    float unit = whole[48000];  // the limiter at the end adds 47 samples
    c->fadeIn = 1; c->fadeOut = 2; s.commit();
    auto x = render(s);
    for (int k : {1, 4, 8, 12, 20}) CHECK(std::fabs(x[(size_t)k * 1000 + 47] / unit - std::sin(M_PI / 2 * k / 24.0)) < 2e-3f);
    CHECK(std::fabs(x[36000] - unit) < 1e-6f);
    for (int k : {1, 12, 24, 40}) CHECK(std::fabs(x[(size_t)(95999 - k * 1000 + 47)] / unit - std::sin(M_PI / 2 * k / 48.0)) < 2e-3f);
    // more fade than region: both get shorter, no jump
    c->fadeIn = 3; c->fadeOut = 3; s.commit(); x = render(s);
    { float jump = 0; for (size_t i = 1; i < 96000; i++) jump = std::max(jump, std::fabs(x[i] - x[i - 1])); CHECK(jump < unit * 1e-3f); CHECK(std::fabs(x[48000] - unit) < unit * 0.01f); }
    // kept in projects and undo
    c->fadeIn = 0.5; c->fadeOut = 0.25; s.commit();
    { Studio r; CHECK(r.deserialize(s.serialize())); CHECK(r.track(a)->clips[0].fadeIn == 0.5 && r.track(a)->clips[0].fadeOut == 0.25); }
    s.undo(); CHECK(s.track(a)->clips[0].fadeIn == 3); s.redo(); CHECK(s.track(a)->clips[0].fadeIn == 0.5);
    // stretching a region stretches its fades
    Studio::reshape(s.track(a)->clips[0], 2, 0); CHECK(s.track(a)->clips[0].fadeIn == 1 && s.track(a)->clips[0].fadeOut == 0.5);

    // splitting changes nothing, also at odd places, with an offset and at odd tempos
    for (double tempo : {120.0, 97.3, 133.7}) {
        Studio t; silentStart(t); t.eng.setTempo(tempo);
        int i = addAudio(t, sound(200000, tone(441, 0.3f)));
        Clip& r = t.track(i)->clips[0];
        r.start = 0.37; r.audioOffset = 0.123456; r.len = r.contentLen = 5.1; t.commit();
        auto one = render(t);
        CHECK(t.track(i)->split(0, 1.7131, 60.0 / tempo) && t.track(i)->split(1, 3.33333, 60.0 / tempo)); t.commit();
        CHECK(t.track(i)->clips.size() == 3 && loudest(one, render(t)) == 0);
        { Studio again; again.eng.setTempo(tempo); CHECK(again.deserialize(t.serialize())); CHECK(loudest(one, render(again)) == 0); }
        CHECK(!t.track(i)->split(0, 0.37, 60.0 / tempo));
        t.track(i)->clips[1].gain = 0.5f; t.commit();  // no longer one piece: the edge is softened again
        CHECK(loudest(one, render(t)) > 0.01f);
    }

    // crossfades: noise into other noise keeps its loudness
    {
        Studio t; silentStart(t);
        auto noise = [](uint32_t seed) { return [seed](size_t) mutable { seed = seed * 1664525 + 1013904223; return 0.1f * ((float)(seed >> 8) / 8388608.f - 1); }; };
        int i = addAudio(t, sound(96000, noise(1)));
        { auto d = sound(96000, noise(7)); int j = addAudio(t, d, 3); Clip m = t.track(j)->clips[0]; t.track(i)->clips.push_back(m); t.deleteTrack(j); }
        t.selClipTrack = i; t.selClip = 0;
        CHECK(t.crossfade());
        CHECK(std::fabs(t.track(i)->clips[0].fadeOut - 1) < 1e-9 && std::fabs(t.track(i)->clips[1].fadeIn - 1) < 1e-9 && t.track(i)->clips[1].fadeOut == 0);
        auto y = render(t);
        float base = rms(y, 10000, 50000);
        for (size_t at = 72000; at < 96000; at += 4000) CHECK(std::fabs(rms(y, at, 4000) / base - 1) < 0.06f);
        // regions that only touch run on a little under each other
        t.track(i)->clips[1].start = 6; t.track(i)->clips[1].fadeIn = 0; t.track(i)->clips[0].fadeOut = 0; t.track(i)->clips[0].len = 2; t.track(i)->clips[1].start = 2; t.track(i)->clips[1].audioOffset = 0.5; t.track(i)->clips[1].len = 2; t.commit();
        t.selClip = 1; CHECK(t.crossfade());
        const Clip &p = t.track(i)->clips[0], &q = t.track(i)->clips[1];
        CHECK(std::fabs(p.len - 2.04) < 1e-9 && std::fabs(q.start - 1.96) < 1e-9 && std::fabs(q.audioOffset - 0.48) < 1e-9 && std::fabs(p.fadeOut - 0.08) < 1e-9 && q.fadeIn == p.fadeOut);
        t.track(i)->clips.resize(1); t.commit(); t.selClip = 0; CHECK(!t.crossfade());  // no neighbour
    }
    // gain and normalise
    {
        Studio t; silentStart(t);
        int i = addAudio(t, sound(96000, [](size_t k) { return k < 48000 ? 0.05f : (k == 70000 ? -0.8f : 0.02f); }));
        Clip& r = t.track(i)->clips[0];
        CHECK(std::fabs(t.regionPeak(r) - 0.8f) < 1e-3f);
        r.len = 2; CHECK(std::fabs(t.regionPeak(r) - 0.05f) < 1e-3f);  // only what is heard counts
        auto y = render(t); r.gain = 2; t.commit(); auto z = render(t);
        CHECK(std::fabs(z[20000] / y[20000] - 2) < 1e-3f);
    }
    // with the mouse: the handles of the selected region
    st.newProject(false);
    { auto lk = st.lock(); st.eng.proj.tracks.clear(); }
    st.eng.setTempo(120);
    int m = addAudio(st, sound(192000, tone(200, 0.4f)));
    st.commit(true); st.selectClip(m, 0); win.show(); QApplication::processEvents();
    auto* v = win.findChild<ArrangeView*>(); QWidget* vp = v->viewport();
    int y = ArrangeView::RULER + 3 + 22;
    auto pt = [&](double beat, int dx = 0) { return QPoint(v->beatToX(beat) + dx, y); };
    press(vp, QEvent::MouseButtonPress, pt(0, 6)); press(vp, QEvent::MouseMove, pt(1)); press(vp, QEvent::MouseMove, pt(2)); press(vp, QEvent::MouseButtonRelease, pt(2));
    CHECK(std::fabs(st.track(m)->clips[0].fadeIn - 2) < 0.1 && st.track(m)->clips[0].start == 0);
    press(vp, QEvent::MouseButtonPress, pt(8, -5)); press(vp, QEvent::MouseMove, pt(6)); press(vp, QEvent::MouseMove, pt(5)); press(vp, QEvent::MouseButtonRelease, pt(5));
    CHECK(std::fabs(st.track(m)->clips[0].fadeOut - 3) < 0.1 && std::fabs(st.track(m)->clips[0].len - 8) < 1e-9);
    win.grab();
    s.dirty = st.dirty = false;
    section("fades, gain, splits and crossfades", before);
}

// ---- punch recording ----
void checkPunch(MainWindow& win, Studio& st) {
    (void)win; (void)st;
    int before = fails;
    QTemporaryDir dir;
    // sound: replaces beats 8 to 12 of a longer recording
    Studio s; silentStart(s); s.eng.hasInput = true; s.eng.inCh = 1; s.eng.ioLatency = 0.01;
    int a = addAudio(s, sound(480000, tone(300, 0.2f)));  // 20 beats
    s.selectTrack(a);
    auto old = render(s);
    s.eng.proj.punch = true; s.eng.proj.loopStart = 8; s.eng.proj.loopEnd = 12; s.eng.proj.countIn = 1; s.commit();
    auto run = [&](Studio& p, double beats, const std::function<float(double)>& in) {
        std::vector<float> i(256), o(512);
        double end = p.eng.posBeats() + beats;
        while (p.eng.posBeats() < end) {
            double b = p.eng.posBeats();
            for (int k = 0; k < 256; k++) i[(size_t)k] = in(b + k / 24000.0 - 0.02);  // the sound arrives 10 ms late
            p.eng.audioCallback(i.data(), o.data(), 256);
        }
    };
    s.eng.seek(0);
    CHECK(s.eng.startRecording());
    CHECK(s.eng.countInBeat() == 0 && std::fabs(s.eng.posBeats() - 4) < 1e-6);  // one bar of the song leads in
    run(s, 10, [](double beat) { return beat >= 8 && beat < 12 ? 0.3f : (beat < 8 ? -0.1f : 0.1f); });
    CHECK(s.eng.posBeats() > 13.9);  // it does not go round
    int made = s.eng.finishRecording(dir.path().toStdString()); s.commit();
    CHECK(made >= 0 && s.track(a)->clips.size() == 3);
    if (made >= 0) {
        const Clip& c = s.track(a)->clips[(size_t)made];
        CHECK(std::fabs(c.start - 7.96) < 0.001 && std::fabs(c.len - 4.08) < 0.002 && c.name == "Punch");
        auto x = render(s);
        CHECK(loudest(old, x, 0, 191000) == 0 && loudest(old, x, 289100) == 0);  // the rest is untouched
        float flat = x[240000]; CHECK(flat > 0.1f && std::fabs(x[193000] - flat) < 1e-3f && std::fabs(x[287000] - flat) < 1e-3f);  // exactly in place
        size_t step = 0; float most = 0; for (size_t i = 191500; i < 192500; i++) if (std::fabs(x[i] - x[i - 1]) > most) { most = std::fabs(x[i] - x[i - 1]); step = i; }
        CHECK(std::abs((long)step - 192047) <= 1);  // what was played on beat 8 is heard on beat 8 (the limiter at the end adds 47 samples)
    }
    s.undo(); CHECK(s.track(a)->clips.size() == 1 && render(s) == old);
    // stopped too early: nothing happens
    s.eng.seek(0); s.eng.startRecording(); run(s, 2, [](double) { return 0.5f; });
    CHECK(s.eng.finishRecording(dir.path().toStdString()) == -1 && s.track(a)->clips.size() == 1);
    // stopped in the middle: only up to there is replaced
    s.eng.seek(0); s.eng.startRecording(); run(s, 6, [](double) { return 0.3f; });
    made = s.eng.finishRecording(dir.path().toStdString()); s.commit();
    CHECK(made >= 0 && s.track(a)->clips.size() == 3);
    { auto x = render(s); CHECK(loudest(old, x, 0, 191000) == 0 && loudest(old, x, 243000) == 0 && loudest(old, x, 200000, 230000) > 0.1f);
      float jump = 0; for (size_t i = 190000; i < 245000; i++) jump = std::max(jump, std::fabs(x[i] - x[i - 1])); CHECK(jump < 0.02f); }  // no click where old and new meet

    // notes
    Studio t; t.newProject(false); t.eng.setTempo(120); t.track(0)->fx.clear();
    { Clip c; c.start = 0; c.len = c.contentLen = 16; for (int i = 0; i < 16; i++) c.notes.push_back({(double)i, 0.5, 60, 0.8f}); t.track(0)->clips = {c}; }
    t.eng.proj.punch = true; t.eng.proj.loopStart = 4; t.eng.proj.loopEnd = 8; t.commit(true); t.selectTrack(0);
    t.eng.seek(0); CHECK(t.eng.startRecording() && std::fabs(t.eng.posBeats()) < 1e-6 && t.eng.countInBeat() == 0);
    auto none = [](double) { return 0.f; };
    run(t, 1, none); t.eng.liveNote(40, 0.7f, true); run(t, 0.5, none); t.eng.liveNote(40, 0, false);     // while leading in: not kept
    run(t, 2.4, none); t.eng.liveNote(72, 0.7f, true); run(t, 1, none); t.eng.liveNote(72, 0, false);     // a little early: moved to the start
    run(t, 1, none); t.eng.liveNote(74, 0.7f, true); run(t, 4, none); t.eng.liveNote(74, 0, false);       // held past the end: cut there
    run(t, 0.5, none); t.eng.liveNote(41, 0.7f, true); run(t, 0.5, none); t.eng.liveNote(41, 0, false);   // after the end: not kept
    made = t.eng.finishRecording(dir.path().toStdString()); t.commit();
    CHECK(made >= 0 && t.track(0)->clips.size() == 3);
    if (made >= 0) {
        const Clip& c = t.track(0)->clips[(size_t)made];
        CHECK(c.start == 4 && c.len == 4 && c.notes.size() == 2);
        if (c.notes.size() == 2) CHECK(c.notes[0].pitch == 72 && c.notes[0].start == 0 && c.notes[1].pitch == 74 && std::fabs(c.notes[1].start + c.notes[1].len - 4) < 1e-6);
        size_t kept = 0; for (auto& k : t.track(0)->clips) kept += k.notes.size();
        CHECK(kept == 14);  // 4 of the 16 old notes made room for 2 new ones
    }
    { Studio r; CHECK(r.deserialize(t.serialize())); CHECK(r.eng.proj.punch); }
    // at the very start of the song there is nothing to lead in: the count-in is used
    t.eng.proj.loopStart = 0; t.eng.seek(0); t.eng.startRecording(); CHECK(t.eng.countInBeat() == 1); t.eng.finishRecording(dir.path().toStdString());
    s.dirty = t.dirty = false;
    section("punch recording", before);
}

// ---- markers ----
void checkMarkers(MainWindow& win, Studio& st) {
    int before = fails;
    st.newProject(true);
    st.addMarker(16, "Verse"); st.addMarker(0, "Intro"); st.addMarker(32, "Chorus äöü"); st.addMarker(8, "");
    auto& m = st.eng.proj.markers;
    CHECK(m.size() == 4 && m[0].name == "Intro" && m[1].name == "Marker 1" && m[2].name == "Verse" && m[3].beat == 32);
    st.eng.seek(0); st.toMarker(1); CHECK(std::fabs(st.eng.posBeats() - 8) < 1e-3); st.toMarker(1); CHECK(std::fabs(st.eng.posBeats() - 16) < 1e-3);
    st.toMarker(-1); CHECK(std::fabs(st.eng.posBeats() - 8) < 1e-3); st.eng.seek(100); st.toMarker(1); CHECK(std::fabs(st.eng.posBeats() - 100) < 1e-3); st.toMarker(-1); CHECK(std::fabs(st.eng.posBeats() - 32) < 1e-3);
    { Studio r; CHECK(r.deserialize(st.serialize())); CHECK(r.eng.proj.markers.size() == 4 && r.eng.proj.markers[3].name == "Chorus äöü"); r.undo(); }
    st.undo(); CHECK(m.size() == 3); st.redo(); CHECK(m.size() == 4);
    // in MIDI files, together with time signatures
    st.setTimeSig(4, 3, 4);
    MidiSong song; CHECK(readMidi(writeMidi(st.eng.proj), song, nullptr));
    CHECK(song.markers.size() == 4 && song.sigs.size() == 2);
    for (size_t i = 0; i < std::min(m.size(), song.markers.size()); i++) CHECK(std::fabs(song.markers[i].beat - m[i].beat) < 1e-3 && song.markers[i].name == m[i].name);
    // with the mouse: a click goes there, dragging moves it
    win.show(); QApplication::processEvents();
    auto* v = win.findChild<ArrangeView*>(); QWidget* vp = v->viewport();
    auto pt = [&](double beat, int y = 19) { return QPoint(v->beatToX(beat) + 3, y); };
    st.eng.seek(0); press(vp, QEvent::MouseButtonPress, pt(16)); press(vp, QEvent::MouseButtonRelease, pt(16));
    CHECK(std::fabs(st.eng.posBeats() - 16) < 1e-3 && m[2].beat == 16);
    press(vp, QEvent::MouseButtonPress, pt(16)); press(vp, QEvent::MouseMove, pt(18)); press(vp, QEvent::MouseMove, pt(20)); press(vp, QEvent::MouseButtonRelease, pt(20));
    CHECK(std::fabs(m[2].beat - 20) < 0.6 && m[2].name == "Verse");
    win.grab();
    st.newProject(false); CHECK(st.eng.proj.markers.empty() && !st.eng.proj.punch);
    st.dirty = false;
    section("markers", before);
}

// ---- gate, flanger, de-esser, transient shaper, stereo tool ----
void checkNewEffects() {
    int before = fails;
    auto run = [](Effect& e, const std::function<float(size_t)>& l, const std::function<float(size_t)>& r, size_t n, std::vector<float>& L, std::vector<float>& R) {
        e.prepare(48000); L.resize(n); R.resize(n);
        for (size_t i = 0; i < n; i++) { L[i] = l(i); R[i] = r(i); }
        for (size_t at = 0; at < n; at += 64) e.process(&L[at], &R[at], (int)std::min<size_t>(64, n - at));
    };
    std::vector<float> L, R;
    auto db = [](double v) { return 20 * std::log10(v + 1e-12); };
    {   // the gate lets loud parts through unchanged and turns quiet ones down by the chosen amount
        auto g = makeEffect("gate"); g->set("thr", -40); g->set("red", 30);
        auto in = [](size_t i) { return (float)std::sin(2 * M_PI * 400 * i / 48000.0) * (i < 48000 ? 0.2f : 0.002f); };
        run(*g, in, in, 144000, L, R);
        std::vector<float> dryv(144000); for (size_t i = 0; i < dryv.size(); i++) dryv[i] = in(i);
        CHECK(loudest(dryv, L, 1000, 48000) < 1e-4f);
        CHECK(std::fabs(db(rms(L, 100000, 40000)) - db(rms(dryv, 100000, 40000)) + 30) < 0.2);
        CHECK(g->canKey);
        static const float nothing[64] = {0};
        std::vector<float> loudKey(64, 0.5f), quiet(64, 0.001f), other(64, 0.001f);  // opened by another track
        g->reset(); for (int i = 0; i < 1500; i++) { quiet.assign(64, 0.001f); other = quiet; g->keyL = g->keyR = nothing; g->process(quiet.data(), other.data(), 64); }
        CHECK(quiet[63] < 0.0001f);
        for (int i = 0; i < 100; i++) { quiet.assign(64, 0.001f); other = quiet; g->keyL = g->keyR = loudKey.data(); g->process(quiet.data(), other.data(), 64); }
        CHECK(std::fabs(quiet[63] - 0.001f) < 1e-5f);
    }
    {   // the flanger moves a comb through the sound; with no mix it does nothing
        auto f = makeEffect("flanger"); f->set("mix", 0);
        uint32_t seed = 5; std::vector<float> noise(96000); for (float& v : noise) { seed = seed * 1664525 + 1013904223; v = 0.2f * ((float)(seed >> 8) / 8388608.f - 1); }
        auto in = [&](size_t i) { return noise[i]; };
        run(*f, in, in, noise.size(), L, R); CHECK(loudest(noise, L) < 1e-6f);
        f->set("mix", 1); run(*f, in, in, noise.size(), L, R);
        CHECK(loudest(noise, L) > 0.05f && loudest(L, R) > 0.05f); float most = 0; for (float v : L) most = std::max(most, std::fabs(v)); CHECK(most < 1.5f);
        for (float fb : {-0.9f, 0.9f}) { f->set("fb", fb); f->set("depth", 1); f->set("time", 10); run(*f, in, in, noise.size(), L, R); most = 0; for (float v : L) most = std::max(most, std::fabs(v)); CHECK(most < 3.f); }
    }
    {   // the de-esser turns down hissing only
        auto d = makeEffect("deess"); d->set("freq", 5000); d->set("thr", -40); d->set("amount", 12);
        auto lowTone = [](size_t i) { return 0.3f * (float)std::sin(2 * M_PI * 300 * i / 48000.0); }; auto hiss = [](size_t i) { return 0.3f * (float)std::sin(2 * M_PI * 9500 * i / 48000.0); };
        run(*d, lowTone, lowTone, 48000, L, R); CHECK(std::fabs(db(rms(L, 24000, 24000) / (0.3 / std::sqrt(2)))) < 0.3);
        run(*d, hiss, hiss, 48000, L, R); double cut = db(rms(L, 24000, 24000) / (0.3 / std::sqrt(2))); CHECK(cut < -8 && cut > -13);
        auto soft = [&](size_t i) { return hiss(i) * 0.01f; }; run(*d, soft, soft, 48000, L, R); CHECK(std::fabs(L[30001] - soft(30001)) < 1e-7f);  // quiet: exactly as it was
    }
    {   // the transient shaper makes hits sharper or softer and leaves an even sound alone
        auto hit = [](size_t i) { double t = (double)(i % 24000) / 48000; return (float)(0.3 * std::exp(-t * 14) * std::sin(2 * M_PI * 180 * t + 1)); };
        auto even = [](size_t i) { return 0.2f * (float)std::sin(2 * M_PI * 1000 * i / 48000.0); };
        auto peakOf = [&](float at, float su, bool tail) { auto t = makeEffect("transient"); t->set("attack", at); t->set("sustain", su); run(*t, hit, hit, 96000, L, R); return tail ? rms(L, 24000 + 9000, 9000) : *std::max_element(L.begin() + 48000, L.begin() + 49000); };
        CHECK(peakOf(0.8f, 0, false) > 1.5f * peakOf(0, 0, false) && peakOf(-0.8f, 0, false) < 0.8f * peakOf(0, 0, false));
        CHECK(peakOf(0, 0.8f, true) > 1.4f * peakOf(0, 0, true) && peakOf(0, -0.8f, true) < 0.7f * peakOf(0, 0, true));
        auto t = makeEffect("transient"); t->set("attack", 1); run(*t, even, even, 96000, L, R); CHECK(std::fabs(db(rms(L, 48000, 48000) / (0.2 / std::sqrt(2)))) < 0.6);
    }
    {   // the stereo tool
        auto lt = [](size_t i) { return 0.2f * (float)std::sin(2 * M_PI * 500 * i / 48000.0); }; auto rt = [](size_t i) { return 0.1f * (float)std::cos(2 * M_PI * 700 * i / 48000.0); };
        auto t = makeEffect("stereo"); run(*t, lt, rt, 4800, L, R); CHECK(std::fabs(L[4000] - lt(4000)) < 1e-6f && std::fabs(R[4000] - rt(4000)) < 1e-6f);
        t->set("width", 0); run(*t, lt, rt, 4800, L, R); CHECK(loudest(L, R) < 1e-7f);
        t->set("width", 1); t->set("flip", 1); run(*t, lt, rt, 4800, L, R); CHECK(std::fabs(L[4000] - rt(4000)) < 1e-6f);
        t->set("flip", 0); t->set("mono", 200); auto deep = [](size_t i) { return 0.2f * (float)std::sin(2 * M_PI * 40 * i / 48000.0); }; auto off = [](size_t) { return 0.f; };
        run(*t, deep, off, 48000, L, R); CHECK(loudest(L, R, 24000) < 0.004f);  // deep sounds end up in the middle
    }
    for (const TypeInfo& i : effectTypes()) { auto e = makeEffect(i.type); CHECK(e && e->type == i.type && e->name == i.name); }
    section("new effects", before);
}

// ---- dropping files, and the length of the timeline ----
static void waitFor(int ms) { QElapsedTimer t; t.start(); while (t.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 10); }

QT_WARNING_PUSH
QT_WARNING_DISABLE_DEPRECATED  // Qt 6.2 has only the older constructors of these events
static void drop(QWidget* w, const QPoint& at, const QStringList& files, int hold = 0) {
    QMimeData md; QList<QUrl> urls;
    for (const QString& f : files) urls << QUrl::fromLocalFile(f);
    md.setUrls(urls);
    QDragEnterEvent in(at, Qt::CopyAction, &md, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(w, &in);
    CHECK(in.isAccepted());
    QDragMoveEvent mv(at, Qt::CopyAction, &md, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(w, &mv);
    if (hold) waitFor(hold);
    w->grab();
    QDropEvent d(at, Qt::CopyAction, &md, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(w, &d);
    waitFor(30);
}

void checkDrop(MainWindow& win, Studio& st) {
    int before = fails;
    QTemporaryDir dir;
    std::vector<float> x((size_t)st.eng.sr * 2);
    for (size_t i = 0; i < x.size(); i++) x[i] = 0.3f * std::sin(i * 0.05f);
    QString a = dir.path() + "/kick one.wav", b = dir.path() + "/b.flac", junk = dir.path() + "/broken.wav", text = dir.path() + "/readme.txt";
    CHECK(writeAudio(a.toStdString(), x, x, st.eng.sr) && writeAudio(b.toStdString(), x, x, st.eng.sr));
    { QFile f(text); CHECK(f.open(QIODevice::WriteOnly)); f.write("hello"); }
    auto* arr = win.findChild<ArrangeView*>();
    QWidget* v = arr->viewport();
    auto rowY = [](int t) { return ArrangeView::RULER + t * ArrangeView::TRACKH + 20; };
    st.newProject(false); st.eng.setTempo(120); st.touch();
    double start = 256;                                                 // 64 bars of 4/4
    CHECK(std::fabs(arr->timelineEnd() - start) < 1e-6);
    // two files at beat 8: the instrument track cannot hold them, so each gets a track
    drop(v, QPoint(arr->beatToX(8) + 1, rowY(0)), {a, b});
    CHECK(st.trackCount() == 3 && st.track(1)->type == Track::Audio && st.track(2)->clips.size() == 1);
    CHECK(st.trackCount() == 3 && std::fabs(st.track(1)->clips[0].start - 8) < 0.51 && st.track(1)->clips[0].name == "kick one" && std::fabs(st.track(1)->clips[0].len - 4) < 0.01);
    // onto an audio track: stays there
    drop(v, QPoint(arr->beatToX(20) + 1, rowY(1)), {a});
    CHECK(st.trackCount() == 3 && st.track(1)->clips.size() == 2);
    st.undo(); CHECK(st.track(1)->clips.size() == 1);
    // anything else is refused
    { QMimeData md; md.setUrls({QUrl::fromLocalFile(text)}); QDragEnterEvent in(QPoint(5, 60), Qt::CopyAction, &md, Qt::LeftButton, Qt::NoModifier); in.ignore(); QApplication::sendEvent(v, &in); CHECK(!in.isAccepted()); }

    // 64 bars are 128 s; a song that reaches them gets 10 s (20 beats) more, again and again
    auto endWith = [&](double at) { st.track(1)->clips[0].start = at; st.touch(); return arr->timelineEnd(); };
    CHECK(std::fabs(endWith(251) - 256) < 1e-6);                        // ends at 255
    CHECK(std::fabs(endWith(252) - 276) < 1e-6);                        // reaches 256
    CHECK(std::fabs(endWith(271) - 276) < 1e-6 && std::fabs(endWith(272) - 296) < 1e-6);
    CHECK(std::fabs(endWith(1000) - 1016) < 1e-6 && std::fabs(endWith(8) - 256) < 1e-6);
    st.eng.setTempo(60); st.track(1)->clips[0].start = 300; CHECK(std::fabs(arr->timelineEnd() - 306) < 1e-6);  // 10 s are 10 beats now
    st.eng.setTempo(120); endWith(8);
    // holding a file at the right edge moves on past the end
    auto* bar = arr->horizontalScrollBar();
    bar->setValue(bar->maximum());
    int max0 = bar->maximum();
    drop(v, QPoint(v->width() - 10, rowY(2)), {a}, 700);
    CHECK(st.track(2)->clips.size() == 2 && st.track(2)->clips.back().start > 256 && arr->timelineEnd() > 256 && bar->maximum() > max0);
    bar->setValue(0);
    // recording or playing past the end makes room too
    st.track(2)->clips.clear(); st.eng.seek(300); st.eng.play(); arr->setPlayhead(300); CHECK(std::fabs(arr->timelineEnd() - 316) < 1e-6); st.stop(); arr->setPlayhead(0);
    CHECK(std::fabs(arr->timelineEnd() - 256) < 1e-6);

    // on the controls: becomes an instrument. Elsewhere in the window: a new track at the playhead
    auto* tabs = win.findChild<QTabWidget*>(); tabs->setCurrentIndex(0); st.selectTrack(0); waitFor(30);
    auto* panel = win.findChild<PluginPanel*>();
    int n = st.trackCount();
    drop(&win, panel->mapTo(&win, QPoint(30, 40)), {a});
    CHECK(st.trackCount() == n + 1 && st.curTrack()->inst && st.curTrack()->inst->type == "sampler" && st.curTrack()->inst->sample);
    drop(&win, panel->mapTo(&win, QPoint(30, 40)), {b});
    CHECK(st.trackCount() == n + 1 && st.curTrack()->inst->sample && QString::fromStdString(st.curTrack()->inst->sample->path).endsWith("b.flac"));
    st.eng.seek(12);
    drop(&win, QPoint(20, win.height() - 10), {a});
    CHECK(st.trackCount() == n + 2 && std::fabs(st.track(n + 1)->clips[0].start - 12) < 1e-6);
    // a project opens
    QString err, song = dir.path() + "/song.twproj";
    { Studio o; o.newProject(true); CHECK(o.save(song, &err)); }
    st.dirty = false;
    drop(&win, QPoint(20, win.height() - 10), {song});
    CHECK(st.trackCount() == 6 && st.filePath == song);
    st.newProject(false); st.dirty = false;
    section("dropping files and song length", before);
}
QT_WARNING_POP

// ---- read-only access for AI assistants ----
void checkMcp() {
    int before = fails;
    QTemporaryDir dir;
    QString err, root = dir.path() + "/shared";
    QDir().mkpath(root + "/more");
    { Studio s; shortSong(s, 8); s.track(0)->mute = true; s.addMarker(4, "Drop"); CHECK(s.save(root + "/more/one.twproj", &err)); s.newProject(false); CHECK(s.save(root + "/empty.twproj", &err)); CHECK(s.save(dir.path() + "/secret.twproj", &err)); }
    QFile::link(dir.path() + "/secret.twproj", root + "/link.twproj");
    { QFile f(root + "/bad.twproj"); if (f.open(QIODevice::WriteOnly)) f.write("{ not a song"); }
    std::map<QString, QByteArray> files;
    auto snapshot = [&] { std::map<QString, QByteArray> m; QDirIterator it(dir.path(), QDir::Files, QDirIterator::Subdirectories); while (it.hasNext()) { QString p = it.next(); m[p] = bytesOf(p.toStdString()) + QFileInfo(p).lastModified().toString(Qt::ISODateWithMs).toUtf8(); } return m; };
    files = snapshot();
    McpServer m({root});
    auto ask = [&](const QString& method, const QJsonObject& params = {}) {
        QByteArray r = m.handle(QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", 7}, {"method", method}, {"params", params}}).toJson(QJsonDocument::Compact));
        CHECK(!r.contains('\n'));
        QJsonObject o = QJsonDocument::fromJson(r).object();
        CHECK(o["id"].toInt() == 7 && o["jsonrpc"].toString() == "2.0");
        return o;
    };
    bool failed = false;
    auto call = [&](const char* tool, const QJsonObject& args = {}) {
        QJsonObject r = ask("tools/call", {{"name", tool}, {"arguments", args}})["result"].toObject();
        failed = r["isError"].toBool();
        return QJsonDocument::fromJson(r["content"].toArray()[0].toObject()["text"].toString().toUtf8()).object();
    };
    QJsonObject init = ask("initialize", {{"protocolVersion", "2025-06-18"}})["result"].toObject();
    CHECK(init["protocolVersion"].toString() == "2025-06-18" && init["capabilities"].toObject().contains("tools"));
    CHECK(ask("initialize", {{"protocolVersion", "1999-01-01"}})["result"].toObject()["protocolVersion"].toString() == "2025-11-25");
    QJsonArray tools = ask("tools/list")["result"].toObject()["tools"].toArray();
    CHECK(tools.size() == 4);
    for (const QJsonValue& t : tools) CHECK(t["annotations"].toObject()["readOnlyHint"].toBool() && t["inputSchema"].toObject()["type"].toString() == "object");
    CHECK(m.handle("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}").isEmpty());
    CHECK(QJsonDocument::fromJson(m.handle("nonsense")).object()["error"].toObject()["code"].toInt() == -32700);
    CHECK(QJsonDocument::fromJson(m.handle("[1]")).object()["error"].toObject()["code"].toInt() == -32600);
    CHECK(ask("tools/delete")["error"].toObject()["code"].toInt() == -32601 && ask("tools/call", {{"name", "save_song"}}).contains("error"));

    QJsonArray songs = call("list_songs")["songs"].toArray();
    QStringList names; for (const QJsonValue& s : songs) names << s["song"].toString();
    names.sort(); CHECK(names == QStringList({"bad.twproj", "empty.twproj", "more/one.twproj"}));
    QJsonObject one{{"song", "more/one.twproj"}}, s = call("get_song", one);
    CHECK(!failed && s["tracks"].toArray().size() == 6 && s["tempo_bpm"].toDouble() == 96 && s["markers"].toArray()[0].toObject()["at"].toString() == "2:1");
    CHECK(s["tracks"].toArray()[0].toObject()["mute"].toBool() && s["tracks"].toArray()[1].toObject()["regions"].toArray().size() == 1);
    CHECK(!QJsonDocument(s).toJson().contains(dir.path().toUtf8()));    // where files are is not told
    QJsonObject notes = call("get_notes", {{"song", "more/one.twproj"}, {"track", 1}});
    int total = notes["total"].toInt();
    CHECK(!failed && total > 10 && notes["notes"].toArray().size() == total);
    int part = call("get_notes", {{"song", "more/one.twproj"}, {"track", 1}, {"from_bar", 1}, {"to_bar", 1}})["total"].toInt();
    int rest = call("get_notes", {{"song", "more/one.twproj"}, {"track", 1}, {"from_bar", 2}})["total"].toInt();
    CHECK(part > 0 && rest > 0 && part + rest == total);
    call("get_notes", {{"song", "more/one.twproj"}, {"track", 99}}); CHECK(failed);
    QJsonObject mix = call("analyze_mix", one);
    CHECK(!failed && mix["tracks"].toArray().size() == 5);             // one of six is muted
    { Studio o; CHECK(o.load(root + "/more/one.twproj", &err)); std::string e; CHECK(o.eng.exportMix((dir.path() + "/x.wav").toStdString(), &e)); CHECK(std::fabs(o.eng.exportLufs - mix["loudness_lufs"].toDouble()) < 0.11); QFile::remove(dir.path() + "/x.wav"); }
    double shares = 0; for (const QJsonValue& v : mix["share_of_energy"].toObject()) shares += v.toString().chopped(1).toDouble();
    CHECK(std::fabs(shares - 100) < 0.5);
    call("analyze_mix", {{"song", "empty.twproj"}}); CHECK(failed);
    // nothing outside of the shared folder, whatever it is called
    for (const QString& bad : {QString("../secret.twproj"), dir.path() + "/secret.twproj", QString("more/../../secret.twproj"), QString("link.twproj"), QString("/etc/passwd"), QString(""), QString("more"), QString("bad.twproj")})
        for (const char* t : {"get_song", "analyze_mix"}) { call(t, {{"song", bad}}); CHECK(failed); }
    CHECK(snapshot() == files);                                         // and nothing was written
    section("read-only access for AI assistants", before);
}

// ---- which keyboards and programs may play ----
void checkKeyboards(MainWindow& win, Studio& st) {
    int before = fails;
    // starting the app does not touch the settings, and other copies never see a half-written file
    QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation), layout = config + "/tonewright/controller.json";
    CHECK(config.startsWith(QDir::tempPath()) && st.recordingsDir().startsWith(QDir::tempPath()));  // none of the user's folders
    {
        Studio a; a.pads[2].num = 99; a.pads[2].action = "play"; a.midiMapEdited();
        QByteArray saved = bytesOf(layout.toStdString());
        QDateTime when = QFileInfo(layout).lastModified();
        CHECK(saved.size() > 1000);
        waitFor(20);
        Studio b; CHECK(b.pads[2].num == 99 && b.pads[2].action == "play" && b.eng.noteMapped[9][99].load());
        CHECK(QFileInfo(layout).lastModified() == when && bytesOf(layout.toStdString()) == saved);
        QFile::remove(layout);
    }

    FakeKeys keys("Selftest Keys", true), program("Selftest Program", false);
    if (!keys.ok()) { fprintf(stderr, "keyboards: skipped (no ALSA sequencer on this machine)\n"); return; }
    auto source = [&](const char* name) { for (auto& s : st.eng.midiSources()) if (s.name == name) return s; return Engine::MidiSource(); };
    auto until = [](auto done) { QElapsedTimer t; t.start(); while (t.elapsed() < 3000) { if (done()) return true; waitFor(5); } return false; };
    auto level = [&](double seconds) { waitFor(30); pump(st.eng, (int)(seconds * 48000)); st.track(0)->peakL.store(0); pump(st.eng, 4800); return st.track(0)->peakL.load(); };
    st.eng.startMidi();
    // a key pressed normally on a small keyboard is about as loud as a pad
    if (keys.listeners() == 1) for (const char* patch : {"Grand Piano", "Vintage Electric Piano", "Nylon Guitar"}) {
        auto loud = [&](int touch, bool pad) {
            st.newProject(false); st.setPatch(0, patch); st.eng.keyTouch.store(touch);
            if (pad) for (int n : Studio::chordNotes(48, 2)) st.eng.liveNote(n, 0.8f * 100 / 127.f, true); else keys.note(60, 45);
            float l = level(0.02);
            if (pad) for (int n : Studio::chordNotes(48, 2)) st.eng.liveNote(n, 0, false); else keys.note(60, 0);
            waitFor(20);
            return 20 * std::log10(std::max(1e-6f, l));
        };
        float pad = loud(0, true), light = loud(Engine::Light, false), was = loud(Engine::AsPlayed, false), full = loud(Engine::Full, false);
        fprintf(stderr, "  %s: pad %.1f dB, key %.1f, before %.1f, full %.1f\n", patch, pad, light, was, full);
        CHECK(light > was + 1 && full >= light - 0.1f && pad - light < 7);
    }
    for (int i = 1; i < 127; i++) CHECK(Engine::touched((i + 1) / 127.f, 0) > Engine::touched(i / 127.f, 0) && Engine::touched(i / 127.f, 1) == i / 127.f);
    CHECK(Engine::touched(1, 0) == 1);
    st.setKeyTouch(2); { Studio next; CHECK(next.eng.keyTouch.load() == 2); } st.setKeyTouch(0);
    st.newProject(false); st.setPatch(0, "Jazz Organ");                 // sounds for as long as a key is held
    // a keyboard is connected at once. Another program is only offered: what it sends stays silent
    CHECK(source("Selftest Keys").on && source("Selftest Keys").keyboard && keys.listeners() == 1);
    CHECK(source("Selftest Program").name == "Selftest Program" && !source("Selftest Program").on && !source("Selftest Program").keyboard && program.listeners() == 0);
    for (auto& s : st.eng.midiSources()) if (s.name == "Midi Through") CHECK(!s.on && !s.keyboard);  // passes on what any program sends
    program.note(60, 110); CHECK(level(0.2) == 0);
    program.note(60, 0);
    if (keys.listeners() == 1) {
        keys.note(60, 110); CHECK(level(0.2) > 0.01f);
        keys.note(60, 0); CHECK(level(4) < 0.0005f);
        // unplugged with a key down, and with the pedal down
        keys.note(60, 110); keys.note(64, 110); CHECK(level(0.2) > 0.01f);
        keys.unplug();
        CHECK(until([&] { return source("Selftest Keys").name.empty(); }) && level(4) < 0.0005f);
        {
            FakeKeys again("Selftest Keys", true);                      // plugged in while the app is running
            CHECK(until([&] { return source("Selftest Keys").on; }) && again.listeners() == 1);
            again.pedal(true); again.note(60, 110); again.note(60, 0); CHECK(level(1) > 0.01f);  // the pedal holds it
        }
        CHECK(until([&] { return source("Selftest Keys").name.empty(); }) && level(4) < 0.0005f);
    }

    // switched on in the menu, the other program can play; switched off again it falls silent
    QMenu* menu = nullptr;
    for (QMenu* m : win.findChildren<QMenu*>()) if (m->title() == "MIDI Inputs") menu = m;
    CHECK(menu); if (!menu) return;
    auto entry = [&](const QString& text) { QMetaObject::invokeMethod(menu, "aboutToShow"); for (QAction* a : menu->actions()) if (a->text() == text) return a; return (QAction*)nullptr; };
    QAction* a = entry("Selftest Program  (software)");
    CHECK(a && a->isCheckable() && !a->isChecked());
    if (a) a->trigger();
    CHECK(until([&] { return source("Selftest Program").on; }) && program.listeners() == 1);
    if (program.listeners() == 1) { program.note(60, 110); CHECK(level(0.2) > 0.01f); }
    a = entry("Selftest Program  (software)"); CHECK(a && a->isChecked());
    if (a) a->trigger();
    CHECK(until([&] { return !source("Selftest Program").on; }) && program.listeners() == 0 && level(4) < 0.0005f);
    // choices are remembered, also for a keyboard that was switched off
    st.setMidiSource("Selftest Program", true); st.setMidiSource("Selftest Keys", false);
    CHECK(until([&] { return source("Selftest Program").on; }));
    {
        FakeKeys again("Selftest Keys", true);
        Studio next; next.eng.startMidi();
        int on = 0, off = 0;
        for (auto& s : next.eng.midiSources()) { on += s.name == "Selftest Program" && s.on; off += s.name == "Selftest Keys" && !s.on && s.keyboard; }
        CHECK(on == 1 && off == 1);
        CHECK(until([&] { return !source("Selftest Keys").name.empty(); }) && !source("Selftest Keys").on && again.listeners() == 0);
    }
    st.eng.stopMidi();
    CHECK(st.eng.midiSources().empty());
    st.newProject(false); st.dirty = false;
    section("keyboards and other MIDI sources", before);
}

// ---- nothing goes on sounding by itself ----
void checkSilence(MainWindow& win, Studio& st) {
    int before = fails;
    auto level = [&](double seconds) {  // loudest moment of the next second, after waiting
        pump(st.eng, (int)(seconds * 48000)); float l = 0;
        for (int i = 0; i < 10; i++) { st.eng.masterPeakL.store(0); pump(st.eng, 4800); l = std::max(l, st.eng.masterPeakL.load()); }
        return l;
    };
    auto key = [&](bool down, int k, Qt::KeyboardModifiers m = Qt::NoModifier, quint32 scan = 0) {
        QKeyEvent e(down ? QEvent::KeyPress : QEvent::KeyRelease, k, m, scan, 0, 0); QApplication::sendEvent(&win, &e);
    };
    auto* arr = win.findChild<ArrangeView*>();
    auto* tempo = win.findChild<QDoubleSpinBox*>();
    st.eng.stop(); st.newProject(false); st.setPatch(0, "Jazz Organ");   // sounds for as long as a key is held
    win.activateWindow(); arr->setFocus(); waitFor(30);
    CHECK(level(3) < 0.0005f);
    // computer keyboard: however a key is let go, its note ends
    auto plays = [&] { float l = level(0.1); CHECK(l > 0.01f); };
    key(true, Qt::Key_A); plays(); key(false, Qt::Key_A); CHECK(level(3) < 0.0005f);
    for (auto m : {Qt::ControlModifier, Qt::AltModifier, Qt::MetaModifier}) { key(true, Qt::Key_A); plays(); key(false, Qt::Key_A, m); CHECK(level(3) < 0.0005f); }
    key(true, Qt::Key_Semicolon, Qt::NoModifier, 47); plays(); key(false, Qt::Key_Colon, Qt::ShiftModifier, 47); CHECK(level(3) < 0.0005f);
    key(true, Qt::Key_D); plays(); tempo->setFocus(); key(false, Qt::Key_D); CHECK(level(3) < 0.0005f);
    key(true, Qt::Key_D); CHECK(level(0.1) < 0.0005f); key(false, Qt::Key_D);  // typing into a field plays nothing
    arr->setFocus();
    key(true, Qt::Key_A, Qt::ControlModifier); CHECK(level(0.1) < 0.0005f); key(false, Qt::Key_A, Qt::ControlModifier);  // nor do shortcuts
    // a loop preview ends when its tab is left
    auto* tabs = win.findChild<QTabWidget*>();
    auto* loops = win.findChild<LoopBrowser*>();
    tabs->setCurrentWidget(loops); waitFor(20);
    loops->findChild<QListWidget*>()->setCurrentRow(0);
    QPushButton* preview = nullptr;
    for (auto* b : loops->findChildren<QPushButton*>()) if (b->isCheckable()) preview = b;
    CHECK(preview); if (!preview) return;
    preview->click(); CHECK(st.eng.auditioning() && level(0) > 0.01f);
    tabs->setCurrentIndex(0); waitFor(20);
    CHECK(!st.eng.auditioning() && !preview->isChecked() && level(3) < 0.0005f);
    tabs->setCurrentWidget(loops); waitFor(20); CHECK(!st.eng.auditioning());
    tabs->setCurrentIndex(0);
    st.newProject(false); st.dirty = false;
    section("nothing sounds by itself", before);
}

// ---- metronome, practice click and tap tempo ----
void checkMetronome(MainWindow& win, Studio& st) {
    int before = fails;
    st.eng.stop(); st.newProject(false);
    struct Click { double at; float peak; };  // seconds
    auto listen = [&](double seconds) {
        std::vector<Click> out; std::vector<float> in(512, 0.f), o(512);
        long n = 0, quiet = 5000, total = (long)(seconds * 48000);
        while (n < total) {
            st.eng.audioCallback(in.data(), o.data(), 256);
            for (int i = 0; i < 256; i++, n++) {
                float a = std::fabs(o[(size_t)i * 2]);
                if (a > 0.01f) { if (quiet > 600) out.push_back({n / 48000.0, 0}); quiet = 0; } else quiet++;
                if (!out.empty()) out.back().peak = std::max(out.back().peak, a);
            }
        }
        return out;
    };
    auto even = [](const std::vector<Click>& c, double gap) {
        for (size_t i = 1; i < c.size(); i++) if (std::fabs(c[i].at - c[i - 1].at - gap) > 0.004) return false;
        return c.size() > 1;
    };
    Project& p = st.eng.proj;
    auto song = [&](double seconds) { st.eng.stop(); listen(0.3); st.eng.seek(0); st.eng.play(); auto c = listen(seconds); st.eng.stop(); listen(0.3); return c; };
    CHECK(song(1).empty());
    p.metronome = true;
    struct { int rate; size_t count; double gap; } rates[] = {{1, 8, 0.5}, {0, 4, 1}, {-1, 2, 2}, {2, 16, 0.25}, {3, 24, 1 / 6.0}, {4, 32, 0.125}};
    float normal = 0;
    for (auto& r : rates) { p.click.rate = r.rate; auto c = song(3.99); CHECK(c.size() == r.count && even(c, r.gap)); if (r.rate == 1 && !c.empty()) normal = c[0].peak; }
    p.click.rate = 1; p.click.vol = 0.5f; { auto c = song(1); CHECK(!c.empty() && std::fabs(c[0].peak / normal - 0.5f) < 0.03f); }
    p.click.vol = 1;
    for (int k = 1; k < 3; k++) { p.click.sound = k; auto c = song(1.99); CHECK(c.size() == 4 && even(c, 0.5)); }
    p.click.sound = 0;
    st.setTimeSig(0, 3, 4); p.click.rate = -1; { auto c = song(5.9); CHECK(c.size() == 4 && even(c, 1.5)); }
    st.setTimeSig(0, 4, 4); p.click = Metronome();
    // practice: its own tempo, silent while the song plays, no movement of the song
    p.metronome = false; p.click.tempo = 90; st.eng.seek(2);
    st.eng.setPractice(true);
    { auto c = listen(3.99); CHECK(c.size() == 6 && even(c, 60.0 / 90)); }
    CHECK(std::fabs(st.eng.posBeats() - 2) < 1e-6 && st.eng.practiceTempo() == 90);
    CHECK(song(1.5).empty());
    p.click.rise = 10; p.click.riseBars = 1; p.click.tempo = 240; st.eng.setPractice(true);
    listen(1.05); CHECK(st.eng.practiceTempo() == 250); listen(1); CHECK(st.eng.practiceTempo() == 260);
    p.click.tempo = 0; p.click.rise = 0; st.eng.setPractice(true); { auto c = listen(1.99); CHECK(c.size() == 4 && even(c, 0.5)); }
    st.eng.setPractice(false); listen(0.2); CHECK(listen(1).empty());
    // tap tempo
    auto taps = [&](std::initializer_list<double> t) { double r = 0; for (double x : t) r = st.tapBpm(x); return r; };
    CHECK(taps({10000}) == 0 && taps({10500}) == 120 && taps({11000, 11500}) == 120);
    CHECK(taps({12500, 13500}) == 60);           // another speed
    CHECK(taps({20000}) == 0 && taps({20405, 20795, 21200}) == 150);  // a break, then not quite even
    CHECK(taps({30000}) == 0 && taps({30050}) == 300);
    // through the pads, as one undo step
    MidiSlot keep = st.pads[0];
    st.pads[0] = MidiSlot(); st.pads[0].type = 0; st.pads[0].num = 36; st.pads[0].ch = 9; st.pads[0].action = "tap"; st.persistMap = false;
    QThread::msleep(5); st.tapBpm(1e12);  // forget the made-up times above
    double old = p.tempo; bool could = st.canUndo();
    for (int i = 0; i < 5; i++) { st.handleMidi(0, 9, 36, 100); st.handleMidi(1, 9, 36, 0); QThread::msleep(i == 4 ? 0 : 400); }
    CHECK(p.tempo > 140 && p.tempo < 152 && std::fabs(p.tempo - old) > 1);
    st.undo(); CHECK(p.tempo == old && st.canUndo() == could);
    st.pads[0] = keep;
    // the window
    MetronomeDialog d(&st);
    auto boxes = d.findChildren<TempoBox*>();
    CHECK(boxes.size() == 2);
    boxes[0]->setValue(92.5); CHECK(p.tempo == 92.5 && win.findChild<TempoBox*>()->value() == 92.5 && win.findChild<TempoBox*>()->text() == "92" + QLocale().decimalPoint() + "5 BPM");
    boxes[1]->setValue(75); CHECK(p.click.tempo == 0);
    for (auto* c : d.findChildren<QCheckBox*>()) if (c->text().contains("own tempo")) c->setChecked(true);
    CHECK(p.click.tempo == 75);
    for (auto* b : d.findChildren<QPushButton*>()) if (b->text().startsWith("Start")) { b->click(); CHECK(st.eng.practising() && b->text().startsWith("Stop")); b->click(); CHECK(!st.eng.practising()); break; }
    st.undo(); CHECK(p.click.tempo == 0); st.redo(); CHECK(p.click.tempo == 75);
    p.click = {3, 1, 0.6f, false, 101.5, 5, 8};
    { Studio q; CHECK(q.deserialize(st.serialize()) && q.eng.proj.click == p.click); q.newProject(false); CHECK(q.eng.proj.click == Metronome() && !q.serialize().contains("\"click\"")); }
    { Studio q; CHECK(q.deserialize("{\"tracks\":[],\"click\":{\"rate\":99,\"sound\":-4,\"volume\":1e9,\"tempo\":-5,\"rise\":-1,\"riseBars\":0}}"));
      const Metronome& m = q.eng.proj.click; CHECK(m.rate == 4 && m.sound == 0 && m.vol == 1.5f && m.tempo == 0 && m.rise == 0 && m.riseBars == 1); }
    st.newProject(false); st.dirty = false;
    section("metronome and tap tempo", before);
}

// ---- copy and paste, duplicate, reverse, note tools ----
void checkEditing(MainWindow& win, Studio& st) {
    int before = fails;
    st.eng.stop(); st.newProject(false);
    QTemporaryDir dir;
    auto* roll = win.findChild<PianoRoll*>();
    auto region = [&](std::vector<Note> notes, double len = 4) {
        Clip c; c.start = 4; c.len = c.contentLen = len; c.notes = std::move(notes);
        { auto lk = st.lock(); st.track(0)->clips = {c}; }
        st.commit(); st.selectTrack(0); st.selectClip(0, 0);
    };
    auto now = [&]() -> std::vector<Note>& { return st.track(0)->clips[0].notes; };
    auto near = [](double a, double b) { return std::fabs(a - b) < 1e-6; };
    // regions
    region({{0, 1, 60}, {1, 1, 64}});
    st.eng.seek(12); CHECK(st.copyRegion() && st.pasteRegion(st.eng.posBeats()) && st.pasteRegion(st.eng.posBeats()));
    CHECK(st.track(0)->clips.size() == 3 && near(st.track(0)->clips[1].start, 12) && near(st.track(0)->clips[2].start, 16) && st.track(0)->clips[2].notes.size() == 2 && st.selClip == 2);
    st.undo(); st.undo(); CHECK(st.track(0)->clips.size() == 1);
    int au = st.addTrack(Track::Audio, QString()); st.commit(true); st.selectTrack(au);
    CHECK(!st.pasteRegion(0) && st.track(au)->clips.empty());  // notes do not go onto an audio track
    // audio: a rising ramp, so that direction and position can be read off
    int n = 96000; std::vector<float> ramp((size_t)n);
    for (int i = 0; i < n; i++) ramp[(size_t)i] = 0.9f * i / n;
    std::string wav = dir.path().toStdString() + "/ramp.wav"; CHECK(writeAudio(wav, ramp, ramp, 48000));
    QString err; CHECK(st.importAudio(QString::fromStdString(wav), au, 0, &err));
    Clip* c = &st.track(au)->clips[0];
    c->audioOffset = 0.25; c->len = c->contentLen = 2; st.commit();  // hears 0.25 s to 1.25 s
    st.selectClip(au, 0);
    auto at = [&](double sec) { const Clip& k = st.track(au)->clips[0]; return k.sound().L[(size_t)((k.audioOffset + sec) * 48000)]; };
    float a = at(0.1), b = at(0.9);
    CHECK(a < b && st.reverseRegion()); st.finishShaping();
    CHECK(std::fabs(at(0.9) - a) < 0.001f && std::fabs(at(0.1) - b) < 0.001f);
    { Studio q; CHECK(q.deserialize(st.serialize())); q.finishShaping(); const Clip& k = q.track(au)->clips[0]; CHECK(k.reversed && near(k.audioOffset, 0.75) && k.sound().L == st.track(au)->clips[0].sound().L); }
    { auto lk = st.lock(); CHECK(st.track(au)->split(0, 1, 0.5)); st.track(au)->findJoins(0.5); }
    CHECK(st.track(au)->clips.size() == 2 && st.track(au)->clips[0].joinR);
    st.undo(); CHECK(!st.track(au)->clips[0].reversed); st.redo(); CHECK(st.track(au)->clips.size() == 1 && st.track(au)->clips[0].reversed); st.selectClip(au, 0);
    CHECK(st.reverseRegion()); st.finishShaping(); CHECK(std::fabs(at(0.1) - a) < 0.001f && !st.track(au)->clips[0].isShaped());
    CHECK(st.copyRegion()); st.eng.setTempo(60); CHECK(st.pasteRegion(8));
    CHECK(near(st.track(au)->clips.back().len, 1) && near(st.track(au)->clips[0].len, 1));  // the same second at half the tempo
    st.eng.setTempo(120);
    // tracks
    st.track(0)->vol = 0.42f; st.commit(true);
    int tracks = st.trackCount(), d = st.duplicateTrack(0);
    CHECK(d == 1 && st.trackCount() == tracks + 1 && st.track(1)->vol == 0.42f && st.track(1)->patch == st.track(0)->patch && st.track(1)->clips.size() == 1);
    CHECK(st.track(1)->id != st.track(0)->id && st.track(1)->name == st.track(0)->name + " copy" && st.selTrack() == 1 && st.track(2)->type == Track::Audio);
    st.track(1)->clips[0].notes[0].pitch = 99; CHECK(now()[0].pitch == 60);
    st.undo(); CHECK(st.trackCount() == tracks);
    // notes
    roll->snap = 0.5;
    region({{0, 0.4, 60}, {0.5, 0.4, 61}, {1, 0.4, 62}, {1.52, 0.4, 63}});
    roll->swing(2 / 3.0); roll->swing(2 / 3.0);
    CHECK(near(now()[0].start, 0) && near(now()[1].start, 2 / 3.0) && near(now()[2].start, 1) && near(now()[3].start, 5 / 3.0));
    roll->swing(0.5); CHECK(near(now()[1].start, 0.5) && near(now()[3].start, 1.5));
    roll->legato(); CHECK(near(now()[0].len, 0.5) && near(now()[3].len, 2.5));
    { auto old = now(); roll->humanize(); bool moved = false; for (size_t i = 0; i < 4; i++) { moved |= !near(now()[i].start, old[i].start); CHECK(now()[i].start >= 0 && std::fabs(now()[i].start - old[i].start) < 0.0241 && std::fabs(now()[i].vel - old[i].vel) < 0.081f); } CHECK(moved); }
    region({{0, 1, 60}, {2, 2, 62}});
    roll->changeSpeed(2); CHECK(near(now()[1].start, 1) && near(now()[1].len, 1));
    roll->changeSpeed(0.5); roll->changeSpeed(0.5); CHECK(near(now()[1].start, 4) && near(now()[1].len, 4) && near(st.track(0)->clips[0].len, 8));
    region({{0, 1, 60}, {3, 1, 62}}); CHECK(st.reverseRegion() && near(now()[0].start, 3) && near(now()[1].start, 0));
    const std::map<int, std::vector<int>> want{{1, {0, 2, 4, 5, 7, 9, 11}}, {2, {0, 2, 3, 5, 7, 8, 10}}, {3, {0, 2, 3, 5, 7, 8, 11}}, {4, {0, 2, 3, 5, 7, 9, 10}},
        {5, {0, 2, 4, 5, 7, 9, 10}}, {6, {0, 2, 4, 7, 9}}, {7, {0, 3, 5, 7, 10}}, {8, {0, 3, 5, 6, 7, 10}}};
    CHECK(PianoRoll::scales().size() == 9);
    for (auto& w : want) for (int root = 0; root < 12; root++) for (int i = 0; i < 12; i++)
        if (PianoRoll::inScale(48 + root + i, root, w.first) != (std::count(w.second.begin(), w.second.end(), i) > 0)) CHECK(!"scale");
    st.eng.proj.scale = 1; st.eng.proj.scaleRoot = 2;  // D major
    region({{0, 1, 60}, {1, 1, 65}, {2, 1, 62}, {3, 1, 0}});
    roll->fitScale(); CHECK(now()[0].pitch == 59 && now()[1].pitch == 64 && now()[2].pitch == 62 && now()[3].pitch == 1);
    { Studio q; CHECK(q.deserialize(st.serialize()) && q.eng.proj.scale == 1 && q.eng.proj.scaleRoot == 2); }
    // copying notes: only the selected ones change or are copied
    roll->snap = 0.25;
    region({{1, 0.5, 60, 0.8f, true}, {1.3, 0.5, 64, 0.8f, true}, {2, 1, 67}});
    roll->copyNotes(); st.eng.seek(6); roll->pasteNotes();
    CHECK(now().size() == 5 && near(now()[3].start, 2) && near(now()[4].start, 2.3) && now()[4].sel && !now()[0].sel && near(st.eng.posBeats(), 7));
    st.eng.seek(0); roll->pasteNotes(); CHECK(now().size() == 5);   // not inside the region
    st.eng.seek(8); roll->pasteNotes(); CHECK(now().size() == 7 && near(st.track(0)->clips[0].len, 8));  // it grows by a bar
    // the menu reaches the right thing
    auto act = [&](const char* text) { for (auto* x : win.findChildren<QAction*>()) if (x->text() == text) { x->trigger(); return; } CHECK(!"no such menu entry"); };
    win.activateWindow(); win.findChild<ArrangeView*>()->setFocus(); waitFor(20);
    act("Copy"); st.eng.seek(20); act("Paste at Playhead"); CHECK(st.track(0)->clips.size() == 2 && near(st.track(0)->clips[1].start, 20));
    act("Cut"); CHECK(st.track(0)->clips.size() == 1);
    act("Duplicate Selected Track"); CHECK(st.trackCount() == tracks + 1);
    st.newProject(false); st.dirty = false;
    section("copying, reversing and note tools", before);
}

// ---- the joystick bends whatever is played ----
void checkJoystick(Studio& st) {
    int before = fails;
    st.persistMap = false;
    MidiSlot keep[Studio::NSLOTS]; for (int i = 0; i < Studio::NSLOTS; i++) keep[i] = st.pads[i];
    st.resetMidiMap();
    st.pads[16].index = 6;  // a fifth: easy to measure, and the overtones of the two notes do not coincide
    auto stick = [&](int v) { st.handleMidi(3, 0, 0, v); };
    // Loudness on a scale of 48 frequencies per octave. If the pitch goes up, the whole picture moves by that many steps.
    using Picture = std::vector<double>;
    auto picture = [&](int frames) {
        std::vector<float> in(512, 0.f), o(512), x;
        while ((int)x.size() < frames) { st.eng.audioCallback(in.data(), o.data(), 256); for (int i = 0; i < 256; i++) x.push_back(o[(size_t)i * 2]); }
        Picture out;
        for (double f = 50; f < 18000; f *= std::pow(2, 1 / 48.0)) {
            double c = 2 * std::cos(2 * M_PI * f / 48000), a = 0, b = 0;
            for (int i = 0; i < frames; i++) { double v = x[(size_t)i] * (0.5 + 0.5 * std::cos(M_PI * i / frames)) + c * a - b; b = a; a = v; }
            out.push_back(a * a + b * b - c * a * b);
        }
        return out;
    };
    auto moved = [](const Picture& a, const Picture& b) {  // semitones from a to b
        auto level = [](const Picture& p, size_t i) { double s = 0; for (size_t k = i < 2 ? 0 : i - 2; k < std::min(p.size(), i + 3); k++) s += p[k]; return std::sqrt(std::sqrt(s)); };
        double best = -1; int at = -99;
        for (int d = -16; d <= 44; d++) {  // less than an octave, which would match as well
            double ab = 0, aa = 1e-30, bb = 1e-30;
            for (size_t i = 0; i < a.size(); i++) if ((int)i + d >= 0 && i + d < b.size()) { double u = level(a, i), v = level(b, i + d); ab += u * v; aa += u * u; bb += v * v; }
            if (double r = ab / std::sqrt(aa * bb); r > best) { best = r; at = d; }
        }
        return at / 4.0;
    };
    auto quiet = [&] { st.eng.seek(0); for (int i = 0; i < 24 && (st.track(0)->peakL.store(0), pump(st.eng, 24000), st.track(0)->peakL.load()) > 1e-5f; i++) {} };
    auto measure = [&](int note, bool drum, bool during) {  // during: the stick is pushed while the note sounds
        Picture sum[2];
        for (int k = 0; k < 2; k++) for (int hit = 0; hit < (drum ? 6 : 1); hit++) {
            stick(k && !during ? 16383 : 8192); pump(st.eng, 512);
            st.eng.liveNote(note, 0.8f, true); if (!drum) pump(st.eng, 4800);
            if (during) { stick(k ? 16383 : 8192); pump(st.eng, 512); }
            Picture x = picture(drum ? 4096 : 9600);
            if (sum[k].empty()) sum[k] = x; else for (size_t i = 0; i < x.size(); i++) sum[k][i] += x[i];
            st.eng.liveNote(note, 0, false); quiet();
        }
        stick(8192); pump(st.eng, 512);
        return moved(sum[0], sum[1]);
    };
    st.eng.stop(); st.newProject(false);
    QTemporaryDir dir; std::vector<float> tone(96000); QString err;
    for (size_t i = 0; i < tone.size(); i++) tone[i] = 0.5f * (float)std::sin(i * 2 * M_PI * 220 / 48000);
    CHECK(writeAudio(dir.path().toStdString() + "/tone.wav", tone, tone, 48000));
    for (const PatchDef& d : patches()) {  // every sound of the library
        st.setPatch(0, QString::fromStdString(d.name));
        if (st.track(0)->inst->type == "drums") continue;
        if (st.track(0)->inst->type == "sampler") CHECK(st.loadSample(0, dir.path() + "/tone.wav", &err));
        for (auto& f : st.track(0)->fx) f->bypass = true;  // their echoes keep the old pitch
        double a = measure(48, false, false), b = measure(48, false, true);
        if (std::fabs(a - 7) > 1 || std::fabs(b - 7) > 1) { CHECK(!"the joystick moves this sound by a fifth"); fprintf(stderr, "  %s: %.2f, while sounding %.2f\n", d.name.c_str(), a, b); }
    }
    st.setPatch(0, "Studio Kit");
    for (int n = 0; n < 128; n++) if (drumName(n)) { double r = measure(n, true, false); if (r < 3) { CHECK(!"the joystick moves this drum"); fprintf(stderr, "  %s: %.2f\n", drumName(n), r); } }
    // a pad that plays another track; tracks nobody plays stay in tune
    st.newProject(false); st.addTrack(Track::Midi, "Studio Kit"); st.addTrack(Track::Midi, "Warm Pad"); st.commit(true); st.selectTrack(0);
    auto bend = [&](int t) { return st.track(t)->inst->bend; };
    st.pads[0].action = "note"; st.pads[0].track = 1;
    stick(16383); st.handleMidi(0, 9, 36, 100); pump(st.eng, 512);
    CHECK(bend(0) > 6.9f && bend(1) > 6.9f && bend(2) == 0);
    st.handleMidi(1, 9, 36, 0); pump(st.eng, 512); CHECK(bend(1) > 6.9f);   // still ringing
    stick(8192); pump(st.eng, 48000 * 3); stick(16383); pump(st.eng, 512); CHECK(bend(1) == 0);
    // changing the track or the sound while the stick is pushed
    st.selectTrack(2); pump(st.eng, 512); CHECK(bend(0) == 0 && bend(2) > 6.9f);
    st.setPatch(2, "Grand Piano"); pump(st.eng, 512); CHECK(bend(2) > 6.9f);
    stick(8192); pump(st.eng, 512); CHECK(bend(0) == 0 && bend(1) == 0 && bend(2) == 0);
    for (int i = 0; i < Studio::NSLOTS; i++) st.pads[i] = keep[i];
    st.midiMapEdited();
    st.newProject(false); st.dirty = false;
    section("joystick on every sound", before);
}
