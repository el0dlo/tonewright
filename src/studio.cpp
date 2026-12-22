#include "studio.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <cmath>

Studio::Studio(QObject* parent) : QObject(parent) {
    resetMidiMap();
    loadMidiMap();
    midiMapEdited();
    eng.onMidi = [this](int type, int ch, int num, int val) {
        QMetaObject::invokeMethod(this, [this, type, ch, num, val] { handleMidi(type, ch, num, val); }, Qt::QueuedConnection);
    };
}

Clip* Studio::curClip() {
    Track* t = track(selClipTrack);
    if (!t || selClip < 0 || selClip >= (int)t->clips.size()) return nullptr;
    return &t->clips[selClip];
}

void Studio::selectTrack(int i) {
    if (i < 0 || i >= trackCount()) return;
    if (i == selTrack()) return;
    { auto lk = lock(); for (auto& t : eng.proj.tracks) if (t->inst) t->inst->allOff(); }
    eng.selTrack.store(i);
    emit selectionChanged();
}

void Studio::selectClip(int t, int c) {
    bool trackChange = t >= 0 && t < trackCount() && t != selTrack();
    if (t == selClipTrack && c == selClip && !trackChange) return;
    selClipTrack = t; selClip = c;
    if (trackChange) eng.selTrack.store(t);
    emit selectionChanged();
}

// ---------------------------------------------------------------------------------------
// Serialization
// ---------------------------------------------------------------------------------------
static QJsonObject pluginToJson(const Plugin& p) {
    QJsonObject o, params;
    o["type"] = QString::fromStdString(p.type);
    for (const Param& pr : p.params) params[QString::fromStdString(pr.id)] = pr.v;
    o["params"] = params;
    return o;
}

static QJsonObject instToJson(const Instrument& p) {
    QJsonObject o = pluginToJson(p);
    if (p.sample) o["sample"] = QString::fromStdString(p.sample->path);
    return o;
}

static void pluginParams(Plugin& p, const QJsonObject& o) {
    QJsonObject params = o["params"].toObject();
    for (auto it = params.begin(); it != params.end(); ++it) p.set(it.key().toStdString(), (float)it.value().toDouble());
}

QByteArray Studio::serialize() {
    const Project& pr = eng.proj;
    QJsonObject root;
    root["app"] = "Tonewright Studio";
    root["version"] = 1;
    root["tempo"] = pr.tempo;
    root["masterVol"] = pr.masterVol;
    root["loopOn"] = pr.loopOn;
    root["loopStart"] = pr.loopStart;
    root["loopEnd"] = pr.loopEnd;
    root["metronome"] = pr.metronome;
    QJsonArray tracks;
    for (auto& tp : pr.tracks) {
        const Track& t = *tp;
        QJsonObject o;
        o["type"] = t.type == Track::Midi ? "midi" : "audio";
        o["name"] = QString::fromStdString(t.name);
        o["patch"] = QString::fromStdString(t.patch);
        o["color"] = t.color; o["vol"] = t.vol; o["pan"] = t.pan; o["mute"] = t.mute; o["solo"] = t.solo;
        if (t.inst) o["inst"] = instToJson(*t.inst);
        QJsonArray fx;
        for (auto& f : t.fx) { QJsonObject fo = pluginToJson(*f); fo["bypass"] = f->bypass; fx.append(fo); }
        o["fx"] = fx;
        QJsonArray clips;
        for (const Clip& c : t.clips) {
            QJsonObject co;
            co["start"] = c.start; co["len"] = c.len; co["contentLen"] = c.contentLen;
            co["name"] = QString::fromStdString(c.name);
            if (c.audio) {
                co["audio"] = QString::fromStdString(c.audio->path);
                co["offset"] = c.audioOffset; co["gain"] = c.gain;
            } else {
                QJsonArray notes;
                for (const Note& n : c.notes) notes.append(QJsonArray{n.start, n.len, n.pitch, n.vel});
                co["notes"] = notes;
            }
            clips.append(co);
        }
        o["clips"] = clips;
        tracks.append(o);
    }
    root["tracks"] = tracks;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool Studio::deserialize(const QByteArray& data, QString* err) {
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
    if (!doc.isObject()) { if (err) *err = "Not a Tonewright project: " + pe.errorString(); return false; }
    QJsonObject root = doc.object();
    if (!root.contains("tracks")) { if (err) *err = "Not a Tonewright project file"; return false; }

    // Build the new track list outside the lock (audio files may need loading), then swap it in.
    std::vector<std::unique_ptr<Track>> tracks;
    QStringList missing;
    for (const QJsonValue& tv : root["tracks"].toArray()) {
        QJsonObject o = tv.toObject();
        auto t = std::make_unique<Track>();
        t->type = o["type"].toString() == "audio" ? Track::Audio : Track::Midi;
        t->name = o["name"].toString().toStdString();
        t->patch = o["patch"].toString().toStdString();
        t->color = o["color"].toInt();
        t->vol = (float)o["vol"].toDouble(0.8); t->pan = (float)o["pan"].toDouble();
        t->mute = o["mute"].toBool(); t->solo = o["solo"].toBool();
        if (t->type == Track::Midi) {
            QJsonObject io = o["inst"].toObject();
            t->inst = makeInstrument(io["type"].toString("synth").toStdString());
            pluginParams(*t->inst, io);
            if (io.contains("sample")) {
                t->inst->sample = loadAudio(io["sample"].toString().toStdString(), eng.sr);
                if (!t->inst->sample) missing << io["sample"].toString();
            }
        }
        for (const QJsonValue& fv : o["fx"].toArray()) {
            QJsonObject fo = fv.toObject();
            auto f = makeEffect(fo["type"].toString().toStdString());
            if (!f) continue;
            pluginParams(*f, fo);
            f->bypass = fo["bypass"].toBool();
            t->fx.push_back(std::move(f));
        }
        for (const QJsonValue& cv : o["clips"].toArray()) {
            QJsonObject co = cv.toObject();
            Clip c;
            c.start = co["start"].toDouble(); c.len = co["len"].toDouble(4);
            c.contentLen = co["contentLen"].toDouble(c.len);
            c.name = co["name"].toString().toStdString();
            if (co.contains("audio")) {
                QString path = co["audio"].toString();
                c.audio = loadAudio(path.toStdString(), eng.sr);
                if (!c.audio) { missing << path; continue; }
                c.audioOffset = co["offset"].toDouble(); c.gain = (float)co["gain"].toDouble(1);
            } else {
                for (const QJsonValue& nv : co["notes"].toArray()) {
                    QJsonArray na = nv.toArray();
                    if (na.size() < 4) continue;
                    Note n; n.start = na[0].toDouble(); n.len = na[1].toDouble(); n.pitch = na[2].toInt(); n.vel = (float)na[3].toDouble();
                    if (n.pitch < 0 || n.pitch > 127 || !(n.len > 0)) continue;
                    c.notes.push_back(n);
                }
            }
            t->clips.push_back(std::move(c));
        }
        eng.prepareTrack(*t);
        tracks.push_back(std::move(t));
    }
    {
        auto lk = lock();
        Project& pr = eng.proj;
        pr.tracks.swap(tracks);
        pr.tempo = std::min(300.0, std::max(30.0, root["tempo"].toDouble(120)));
        pr.masterVol = (float)root["masterVol"].toDouble(0.8);
        pr.loopOn = root["loopOn"].toBool();
        pr.loopStart = root["loopStart"].toDouble(); pr.loopEnd = root["loopEnd"].toDouble(16);
        pr.metronome = root["metronome"].toBool();
        if (eng.selTrack.load() >= (int)pr.tracks.size()) eng.selTrack.store(std::max(0, (int)pr.tracks.size() - 1));
    }
    // old tracks are destroyed here, outside the lock
    if (!curClip()) { selClipTrack = -1; selClip = -1; }
    if (!missing.isEmpty()) emit message("Missing audio files: " + missing.join(", "));
    return true;
}

// ---------------------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------------------
void Studio::resetHistory() {
    history.clear();
    history.push_back(serialize());
    undoIdx = 0;
    dirty = false;
}

void Studio::commit(bool structural) {
    history.resize(undoIdx + 1);
    history.push_back(serialize());
    if (history.size() > 200) history.erase(history.begin());
    undoIdx = (int)history.size() - 1;
    dirty = true;
    if (structural) emit structureChanged();
    emit contentChanged();
}

void Studio::undo() {
    if (!canUndo()) return;
    deserialize(history[--undoIdx]);
    dirty = true;
    emit structureChanged(); emit contentChanged(); emit selectionChanged();
}

void Studio::redo() {
    if (!canRedo()) return;
    deserialize(history[++undoIdx]);
    dirty = true;
    emit structureChanged(); emit contentChanged(); emit selectionChanged();
}

// ---------------------------------------------------------------------------------------
// Project lifecycle
// ---------------------------------------------------------------------------------------
void Studio::newProject(bool demo) {
    eng.stop();
    eng.seek(0);
    std::vector<std::unique_ptr<Track>> old;
    {
        auto lk = lock();
        old.swap(eng.proj.tracks);
        eng.proj.tempo = 120; eng.proj.loopOn = false; eng.proj.loopStart = 0; eng.proj.loopEnd = 16;
        eng.proj.metronome = false; eng.proj.masterVol = 0.8f;
        if (demo) buildDemoSong(eng);
        eng.selTrack.store(0);
    }
    selClipTrack = selClip = -1;
    filePath.clear();
    if (!demo) addTrack(Track::Midi, "Grand Piano");
    resetHistory();
    emit structureChanged(); emit contentChanged(); emit selectionChanged(); emit transportChanged();
}

bool Studio::load(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { if (err) *err = f.errorString(); return false; }
    eng.stop();
    if (!deserialize(f.readAll(), err)) return false;
    eng.seek(0);
    eng.selTrack.store(0);
    selClipTrack = selClip = -1;
    filePath = path;
    resetHistory();
    emit structureChanged(); emit contentChanged(); emit selectionChanged(); emit transportChanged();
    return true;
}

bool Studio::save(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) { if (err) *err = f.errorString(); return false; }
    QByteArray data = QJsonDocument::fromJson(serialize()).toJson(QJsonDocument::Indented);
    if (f.write(data) != data.size()) { if (err) *err = f.errorString(); return false; }
    filePath = path;
    dirty = false;
    return true;
}

int Studio::addTrack(Track::Type type, const QString& patch, const QString& name) {
    auto t = std::make_unique<Track>();
    t->type = type;
    int idx;
    if (type == Track::Midi) {
        const PatchDef* pd = findPatch(patch.toStdString());
        if (!pd) pd = &patches()[0];
        applyPatch(*t, *pd, eng.sr);
        t->name = name.isEmpty() ? pd->name : name.toStdString();
    } else {
        t->name = name.isEmpty() ? "Audio" : name.toStdString();
    }
    {
        auto lk = lock();
        t->color = (int)eng.proj.tracks.size();
        eng.proj.tracks.push_back(std::move(t));
        idx = (int)eng.proj.tracks.size() - 1;
        eng.selTrack.store(idx);
    }
    return idx;
}

void Studio::deleteTrack(int i) {
    if (i < 0 || i >= trackCount()) return;
    std::unique_ptr<Track> dead;
    {
        auto lk = lock();
        dead = std::move(eng.proj.tracks[i]);
        eng.proj.tracks.erase(eng.proj.tracks.begin() + i);
        int n = (int)eng.proj.tracks.size();
        int sel = eng.selTrack.load();
        if (sel > i || sel >= n) eng.selTrack.store(std::max(0, sel - 1));
    }
    selClipTrack = selClip = -1;
    commit(true);
    emit selectionChanged();
}

void Studio::setPatch(int trackIdx, const QString& patch) {
    Track* t = track(trackIdx);
    const PatchDef* pd = findPatch(patch.toStdString());
    if (!t || !pd || t->type != Track::Midi) return;
    // Build the new instrument and effects first so the audio thread only sees a quick swap.
    Track tmp;
    applyPatch(tmp, *pd, eng.sr);
    bool rename = t->name == t->patch || t->name.empty();
    {
        auto lk = lock();
        t->inst.swap(tmp.inst);
        t->fx.swap(tmp.fx);
        t->patch = pd->name;
        if (rename) t->name = pd->name;
        t->active.clear();
    }
    commit(true);
}

bool Studio::importAudio(const QString& path, int trackIdx, double beat, QString* err) {
    std::string e;
    auto data = loadAudio(path.toStdString(), eng.sr, &e);
    if (!data) { if (err) *err = QString::fromStdString(e); return false; }
    Track* t = track(trackIdx);
    bool newTrack = !t || t->type != Track::Audio;
    if (newTrack) { trackIdx = addTrack(Track::Audio, QString(), QFileInfo(path).completeBaseName()); t = track(trackIdx); }
    Clip c;
    c.audio = data;
    c.name = QFileInfo(path).completeBaseName().toStdString();
    c.start = std::max(0.0, beat);
    {
        auto lk = lock();
        c.len = c.contentLen = data->frames() * eng.proj.tempo / 60.0 / eng.sr;
        t->clips.push_back(std::move(c));
    }
    selClipTrack = trackIdx; selClip = (int)t->clips.size() - 1;
    commit(newTrack);
    emit selectionChanged();
    return true;
}

int Studio::addLoop(const QString& loopName, double beat, int transpose) {
    const LoopDef* l = findLoop(loopName.toStdString());
    if (!l) return -1;
    int ti = selTrack();
    Track* t = track(ti);
    bool newTrack = !t || t->type != Track::Midi || t->patch != l->patch;
    if (newTrack) { ti = addTrack(Track::Midi, QString::fromStdString(l->patch)); t = track(ti); }
    Clip c;
    c.name = l->name; c.start = beat; c.len = c.contentLen = l->bars * 4.0; c.notes = loopNotes(*l, transpose);
    { auto lk = lock(); t->clips.push_back(std::move(c)); }
    selClipTrack = ti; selClip = (int)t->clips.size() - 1;
    commit(newTrack);
    emit selectionChanged();
    return ti;
}

// ---------------------------------------------------------------------------------------
// Transport
// ---------------------------------------------------------------------------------------
QString Studio::recordingsDir() {
    QString d = QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/Tonewright/Recordings";
    QDir().mkpath(d);
    return d;
}

void Studio::stop() {
    if (eng.recording.load()) {
        if (eng.finishRecording(recordingsDir().toStdString())) {
            Track* t = curTrack();
            if (t) { selClipTrack = selTrack(); selClip = (int)t->clips.size() - 1; }
            commit(false);
            emit selectionChanged();
        }
    } else {
        eng.stop();
    }
    emit transportChanged();
}

void Studio::previewLoop(const QString& loopName, int transpose) {
    const LoopDef* l = findLoop(loopName.toStdString());
    const PatchDef* pd = l ? findPatch(l->patch) : nullptr;
    if (!l || !pd) { previewing.clear(); eng.setAudition(nullptr); return; }
    auto t = std::make_unique<Track>();
    applyPatch(*t, *pd, eng.sr);
    Clip c;
    c.len = c.contentLen = l->bars * 4.0; c.notes = loopNotes(*l, transpose);
    t->clips.push_back(std::move(c));
    previewing = loopName;
    eng.setAudition(std::move(t));
}

bool Studio::loadSample(int trackIdx, const QString& path, QString* err) {
    Track* t = track(trackIdx);
    if (!t || !t->inst) return false;
    std::string e;
    auto data = loadAudio(path.toStdString(), eng.sr, &e);
    if (!data) { if (err) *err = QString::fromStdString(e); return false; }
    if (data->frames() > (size_t)eng.sr * 600) { if (err) *err = "Samples are limited to 10 minutes."; return false; }
    { auto lk = lock(); t->inst->sample.swap(data); t->inst->allOff(); }
    commit(true);
    return true;
}

void Studio::togglePlay() {
    if (eng.playing.load()) stop();
    else {
        if (!previewing.isEmpty()) previewLoop(QString());
        eng.play();
        emit transportChanged();
    }
}

void Studio::toggleRecord() {
    if (eng.recording.load()) { stop(); return; }
    Track* t = curTrack();
    if (!t) { emit message("Select a track to record onto."); return; }
    if (!eng.startRecording())
        emit message(t->type == Track::Audio ? "No audio input device is available for recording." : "Cannot record on this track.");
    emit transportChanged();
}

// ---------------------------------------------------------------------------------------
// MIDI controller mapping
// ---------------------------------------------------------------------------------------
static QString midiMapPath() {
    QString d = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/tonewright";
    QDir().mkpath(d);
    return d + "/controller.json";
}

// The six most useful parameters of each instrument, for the "smart control" knobs.
static const char* const* smartIds(const std::string& type) {
    static const char* synth[] = {"cut", "res", "env", "a", "r", "det"};
    static const char* piano[] = {"bright", "decay", "rel", "hammer", "width", "vol"};
    static const char* epiano[] = {"bell", "bark", "decay", "rel", "tdepth", "trate"};
    static const char* organ[] = {"d16", "d8", "d4", "perc", "drive", "rotary"};
    static const char* pluck[] = {"bright", "damp", "sustain", "pick", "body", "rel"};
    static const char* drums[] = {"ktune", "kdecay", "stune", "ssnap", "hdecay", "drive"};
    static const char* sampler[] = {"start", "tune", "att", "rel", "vol", "root"};
    if (type == "sampler") return sampler;
    if (type == "piano") return piano;
    if (type == "epiano") return epiano;
    if (type == "organ") return organ;
    if (type == "pluck") return pluck;
    if (type == "drums") return drums;
    return synth;
}

const QStringList& Studio::chordNames() {
    static const QStringList n{"Single note", "Major", "Minor", "Major 7", "Minor 7", "Sus 4", "Power (5th + octave)"};
    return n;
}

std::vector<int> Studio::chordNotes(int root, int chord) {
    static const std::vector<int> iv[7] = {{0}, {0, 4, 7}, {0, 3, 7}, {0, 4, 7, 11}, {0, 3, 7, 10}, {0, 5, 7}, {0, 7, 12}};
    std::vector<int> out;
    for (int d : iv[std::min(6, std::max(0, chord))]) if (root + d >= 0 && root + d <= 127) out.push_back(root + d);
    return out;
}

// Pad layouts for both banks. Only what the pads do changes; the learned signals stay.
void Studio::applyPadPreset(int preset) {
    static const int drumA[8] = {36, 38, 42, 46, 39, 43, 48, 49};   // kick snare hat open-hat clap low-tom high-tom crash
    static const int drumB[8] = {37, 40, 44, 51, 41, 45, 57, 56};   // stick snare-2 pedal-hat ride floor-tom mid-tom crash-2 cowbell
    static const int chRoot[8] = {48, 51, 53, 55, 56, 58, 48, 53};  // Cm Eb Fm Gm Ab Bb Cm7 Fm7
    static const int chType[8] = {2, 1, 2, 2, 1, 1, 4, 4};
    static const int scale[8] = {60, 63, 65, 67, 70, 72, 75, 77};   // C minor pentatonic
    static const char* transport[8] = {"play", "record", "rewind", "loop", "metronome", "undo", "prevTrack", "nextTrack"};
    for (int k = 0; k < 16; k++) {
        bool B = k >= 8; int i = k % 8;
        MidiSlot& s = pads[B ? 18 + i : i];
        s.knob = false; s.mode = 0; s.track = -1;
        s.pitch = B ? drumB[i] : drumA[i];
        s.altPitch = B ? scale[i] : chRoot[i];
        s.chord = B ? 0 : chType[i];
        if (preset == 1) { s.action = "note"; s.track = -2; }
        else if (preset == 2) s.action = "chord";
        else if (preset == 3) {
            if (!B) s.action = transport[i];
            else { s.action = i < 4 ? "mute" : "solo"; s.track = i % 4; }  // bank B: mute / solo tracks 1-4
        } else s.action = "auto";
    }
}

void Studio::resetMidiMap() {
    // Factory layout of small 8-pad / 8-knob keyboards: pads send notes 36-43 (bank A) and 44-51 (bank B)
    // on channel 10, knobs CC 70-77.
    for (int i = 0; i < 8; i++) {
        MidiSlot a; a.type = 0; a.ch = 9; a.num = 36 + i; pads[i] = a;
        MidiSlot b; b.type = 0; b.ch = 9; b.num = 44 + i; pads[18 + i] = b;
        MidiSlot k; k.knob = true; k.type = 1; k.ch = 0; k.num = 70 + i;
        if (i < 6) { k.action = "smart"; k.index = i; }
        else if (i == 6) k.action = "trackVol";
        else k.action = "masterVol";
        pads[8 + i] = k;
    }
    applyPadPreset(0);
    // joystick: left/right bends the pitch, up/down is the modulation wheel (CC 1)
    MidiSlot jx; jx.knob = true; jx.type = 2; jx.action = "bend"; jx.index = 1;
    MidiSlot jy; jy.knob = true; jy.type = 1; jy.ch = 0; jy.num = 1; jy.action = "mod";
    pads[16] = jx; pads[17] = jy;
}

void Studio::loadMidiMap() {
    QFile f(midiMapPath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    QJsonArray arr = root["slots"].toArray();
    bool old = root["version"].toInt(1) < 2;  // files from before pad banks: keep learned signals, take the new pad defaults
    for (int i = 0; i < NSLOTS && i < arr.size(); i++) {
        QJsonObject o = arr[i].toObject();
        MidiSlot& s = pads[i];
        s.type = o["type"].toInt(-1); s.ch = o["ch"].toInt() & 15; s.num = o["num"].toInt() & 127;
        if (old && isPad(i) && o["action"].toString() == "note" && o["track"].toInt() == -2) continue;
        s.action = o["action"].toString("none"); s.track = o["track"].toInt(-1);
        s.pitch = o["pitch"].toInt(36) & 127; s.index = std::min(11, std::max(0, o["index"].toInt()));
        s.mode = o["mode"].toInt(); s.param = o["param"].toString();
        s.altPitch = o["altPitch"].toInt(s.altPitch) & 127; s.chord = std::min(6, std::max(0, o["chord"].toInt(s.chord)));
        s.lo = (float)o["lo"].toDouble(0); s.hi = (float)o["hi"].toDouble(1); s.invert = o["invert"].toBool();
    }
}

void Studio::saveMidiMap() {
    if (!persistMap) return;
    QJsonArray arr;
    for (const MidiSlot& s : pads) {
        QJsonObject o;
        o["type"] = s.type; o["ch"] = s.ch; o["num"] = s.num; o["action"] = s.action; o["track"] = s.track;
        o["pitch"] = s.pitch; o["index"] = s.index; o["mode"] = s.mode; o["param"] = s.param;
        o["lo"] = s.lo; o["hi"] = s.hi; o["invert"] = s.invert;
        o["altPitch"] = s.altPitch; o["chord"] = s.chord;
        arr.append(o);
    }
    QJsonObject root; root["slots"] = arr; root["version"] = 2;
    QFile f(midiMapPath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(root).toJson());
}

void Studio::midiMapEdited() {
    for (auto& row : eng.noteMapped) for (auto& b : row) b.store(false);
    for (const MidiSlot& s : pads) if (s.type == 0) eng.noteMapped[s.ch & 15][s.num & 127].store(true);
    saveMidiMap();
    emit midiMapChanged();
}

void Studio::setLearn(int slot) {
    learnSlot = slot >= 0 && slot < NSLOTS ? slot : -1;
    eng.midiLearn.store(learnSlot >= 0);
    emit midiMapChanged();
}

int Studio::resolveTrack(int t) {
    if (t == -2) {
        for (int i = 0; i < trackCount(); i++) if (track(i)->inst && track(i)->inst->type == "drums") return i;
        return selTrack();
    }
    return t >= 0 && t < trackCount() ? t : selTrack();
}

Param* Studio::slotParam(const MidiSlot& s) {
    Track* t = curTrack();
    if (!t || !t->inst) return nullptr;
    std::string id = s.param.toStdString();
    if (s.action == "smart") id = smartIds(t->inst->type)[std::min(5, std::max(0, s.index))];
    else if (s.action == "mod") {  // the most expressive live control of each instrument
        const std::string& ty = t->inst->type;
        id = ty == "synth" ? "vib" : ty == "epiano" ? "tdepth" : ty == "organ" ? "rotary" : ty == "pluck" ? "damp" : ty == "piano" ? "bright" : "tune";
    }
    int i = t->inst->find(id);
    return i >= 0 ? &t->inst->params[i] : nullptr;
}

QString Studio::slotSignal(int i) const {
    const MidiSlot& s = pads[i];
    if (s.type < 0) return "not assigned";
    if (s.type == 2) return "Pitch-bend axis";
    return QString("%1 %2 · ch %3").arg(s.type == 0 ? "Note" : "CC").arg(s.num).arg(s.ch + 1);
}

QString Studio::slotSummary(int i) {
    const MidiSlot& s = pads[i];
    static const QHash<QString, QString> names{{"play", "Play / Stop"}, {"record", "Record"}, {"rewind", "To Start"}, {"loop", "Cycle"},
        {"metronome", "Click"}, {"undo", "Undo"}, {"redo", "Redo"}, {"prevTrack", "Track ▲"}, {"nextTrack", "Track ▼"}, {"mute", "Mute"},
        {"solo", "Solo"}, {"trackVol", "Volume"}, {"trackPan", "Pan"}, {"masterVol", "Master"}, {"tempo", "Tempo"}};
    static const char* nn[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    auto chordLabel = [&] {
        static const char* suffix[7] = {"", "", "m", "maj7", "m7", "sus4", "5"};
        if (s.chord == 0) return QString("%1%2").arg(nn[s.altPitch % 12]).arg(s.altPitch / 12 - 1);
        return QString("%1%2").arg(nn[s.altPitch % 12]).arg(suffix[std::min(6, s.chord)]);
    };
    if (s.action == "auto") {  // shows what it will do on the track that is selected right now
        Track* t = curTrack();
        if (t && t->inst && t->inst->type == "drums") { const char* dn = drumName(s.pitch); return dn ? QString(dn) : QString("Drum %1").arg(s.pitch); }
        return chordLabel();
    }
    if (s.action == "chord") return chordLabel();
    if (s.action == "note") {
        Track* t = track(resolveTrack(s.track));
        const char* dn = t && t->inst && t->inst->type == "drums" ? drumName(s.pitch) : nullptr;
        return dn ? QString(dn) : QString("%1%2").arg(nn[s.pitch % 12]).arg(s.pitch / 12 - 1);
    }
    if (s.action == "bend") return QString("Pitch ±%1").arg(s.index + 1);
    if (s.action == "mod") { Param* p = slotParam(s); return p ? QString::fromStdString(p->name) : QString("Modulation"); }
    if (s.action == "smart" || s.action == "instParam") {
        Param* p = slotParam(s);
        if (p) return QString::fromStdString(p->name);
        return s.action == "smart" ? QString("Smart %1").arg(s.index + 1) : (s.param.isEmpty() ? "Parameter" : s.param);
    }
    return names.value(s.action, "—");
}

void Studio::runPad(MidiSlot& s, bool press, bool release, int vel) {
    const QString& a = s.action;
    if (a == "note" || a == "auto" || a == "chord") {
        if (press || release) {  // always let go of what the pad was sounding first
            for (int n : s.heldNotes) eng.liveNote(n, 0, false, s.heldTrack);
            s.heldNotes.clear();
        }
        if (press) {
            int t = a == "auto" ? selTrack() : resolveTrack(s.track);
            Track* tr = track(t);
            bool drums = tr && tr->inst && tr->inst->type == "drums";
            std::vector<int> notes;
            if (a == "note" || (a == "auto" && drums)) notes = {s.pitch};
            else notes = chordNotes(s.altPitch, s.chord);
            s.heldTrack = t == selTrack() ? -1 : t;  // -1 so the selected track records it
            float v = s.mode == 1 ? 1.f : std::max(0.05f, vel / 127.f);
            for (int n : notes) eng.liveNote(n, v, true, s.heldTrack);
            s.heldNotes = notes;
        }
        return;
    }
    if (a == "mute" || a == "solo") {
        Track* t = track(resolveTrack(s.track));
        if (!t || (!press && !(release && s.mode == 1))) return;
        bool& flag = a == "mute" ? t->mute : t->solo;
        flag = s.mode == 1 ? press : !flag;
        emit controlsChanged();
        return;
    }
    if (!press) return;
    if (a == "play") togglePlay();
    else if (a == "record") toggleRecord();
    else if (a == "rewind") eng.seek(0);
    else if (a == "loop") { { auto lk = lock(); eng.proj.loopOn = !eng.proj.loopOn; } emit transportChanged(); }
    else if (a == "metronome") { eng.proj.metronome = !eng.proj.metronome; emit transportChanged(); }
    else if (a == "undo") undo();
    else if (a == "redo") redo();
    else if (a == "prevTrack") selectTrack(selTrack() - 1);
    else if (a == "nextTrack") selectTrack(selTrack() + 1);
}

void Studio::runKnob(MidiSlot& s, float t) {
    if (s.invert) t = 1.f - t;
    if (s.action == "bend") { eng.liveControl(2, (t * 2.f - 1.f) * (s.index + 1)); return; }
    float x = s.lo + (s.hi - s.lo) * t;
    const QString& a = s.action;
    if (a == "masterVol") { eng.proj.masterVol = x; emit transportChanged(); return; }
    if (a == "tempo") { eng.setTempo(std::round(60 + x * 120)); emit transportChanged(); emit contentChanged(); return; }
    if (a == "trackVol" || a == "trackPan") {
        Track* tr = track(resolveTrack(s.track));
        if (!tr) return;
        if (a == "trackVol") tr->vol = x; else tr->pan = x * 2.f - 1.f;
        emit controlsChanged();
        return;
    }
    if (a == "smart" || a == "instParam" || a == "mod") {
        Param* p = slotParam(s);
        if (!p) return;
        float v = p->log && p->min > 0 ? p->min * std::pow(p->max / p->min, x) : p->min + (p->max - p->min) * x;
        p->v = p->integer ? std::round(v) : v;
        dirty = true;
        emit controlsChanged();
    }
}

void Studio::handleMidi(int type, int ch, int num, int val) {
    emit midiRaw(type, ch, num, val);
    int sigType = type == 3 ? 2 : (type == 2 ? 1 : 0);  // as stored in a slot
    if (learnSlot >= 0) {
        if (type == 1) return;
        if (type == 3 && std::abs(val - 8192) < 2500) return;  // wait for a clear push of the stick
        for (MidiSlot& o : pads) if (o.type == sigType && (sigType == 2 || (o.ch == ch && o.num == num))) o.type = -1;  // a signal drives one control
        MidiSlot& s = pads[learnSlot];
        s.type = sigType; s.ch = ch; s.num = num; s.last = val;
        learnSlot = -1;
        eng.midiLearn.store(false);
        midiMapEdited();
        return;
    }
    bool handled = false;
    for (int i = 0; i < NSLOTS; i++) {
        MidiSlot& s = pads[i];
        if (s.type < 0 || s.type != (type == 1 ? 0 : sigType)) continue;
        if (s.type != 2 && (s.ch != ch || s.num != num)) continue;
        handled = true;
        if (s.knob) {
            if (type == 1) continue;
            float t = type == 3 ? val / 16383.f : val / 127.f;
            if (type == 3 && std::abs(val - 8192) < 2) t = 0.5f;  // exact centre
            runKnob(s, t);
            emit midiActivity(i, (int)std::lround(t * 127), true);
        } else {
            bool press = type == 0 || (type == 2 && val >= 64 && s.last < 64);
            bool release = type == 1 || (type == 2 && val < 64 && s.last >= 64);
            s.last = val;
            runPad(s, press, release, val);
            emit midiActivity(i, val, type == 0 || (type == 2 && val >= 64));
        }
    }
    if (type == 3 && !handled) eng.liveControl(2, 2.f * (val - 8192) / 8192.f);  // unassigned: plain +/- 2 semitone bend
}
