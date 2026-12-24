#include "studio.h"
#include <QTimer>
#include "midifile.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <cmath>
#include <set>

// Settings are written only when the user changes one, and never half: another copy of the program may be reading them.
static QString settingsFile(const char* name) {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/tonewright/" + name;
}
static QJsonObject readSettings(const char* name) {
    QFile f(settingsFile(name));
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
static bool writeSettings(const char* name, const QJsonObject& o) {
    QDir().mkpath(QFileInfo(settingsFile(name)).path());
    QSaveFile f(settingsFile(name));
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit();
}

Studio::Studio(QObject* parent) : QObject(parent) {
    resetMidiMap();
    loadMidiMap();
    claimPadNotes();
    eng.keyTouch.store(std::min(2, std::max(0, readSettings("keyboard.json")["touch"].toInt())));
    midiInputs = readSettings("midi-inputs.json");
    for (auto i = midiInputs.begin(); i != midiInputs.end(); ++i) eng.useMidiSource(i.key().toStdString(), i.value().toBool());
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
    if (auto* h = dynamic_cast<const HostedPart*>(&p)) return h->toJson(p);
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

static QJsonArray notesToJson(const std::vector<Note>& v) {
    QJsonArray notes;
    for (const Note& n : v) notes.append(QJsonArray{n.start, n.len, n.pitch, n.vel});
    return notes;
}

static std::vector<Note> notesFromJson(const QJsonValue& v) {
    std::vector<Note> out;
    for (const QJsonValue& nv : v.toArray()) {
        QJsonArray na = nv.toArray();
        if (na.size() < 4) continue;
        Note n; n.start = na[0].toDouble(); n.len = na[1].toDouble(); n.pitch = na[2].toInt(); n.vel = (float)na[3].toDouble();
        if (n.pitch < 0 || n.pitch > 127 || !(n.len > 0)) continue;
        out.push_back(n);
    }
    return out;
}

QByteArray Studio::serialize() {
    const Project& pr = eng.proj;
    QJsonObject root;
    root["app"] = "Tonewright Studio";
    root["version"] = 2;
    root["tempo"] = pr.tempo;
    root["masterVol"] = pr.masterVol;
    root["loopOn"] = pr.loopOn;
    root["loopStart"] = pr.loopStart;
    root["loopEnd"] = pr.loopEnd;
    root["metronome"] = pr.metronome;
    root["countIn"] = pr.countIn;
    if (!(pr.click == Metronome())) {
        const Metronome& m = pr.click;
        root["click"] = QJsonObject{{"rate", m.rate}, {"sound", m.sound}, {"volume", m.vol}, {"accent", m.accent}, {"tempo", m.tempo}, {"rise", m.rise}, {"riseBars", m.riseBars}};
    }
    if (pr.scale) { root["scale"] = pr.scale; root["scaleRoot"] = pr.scaleRoot; }
    root["cycleTakes"] = pr.cycleTakes;
    if (pr.punch) root["punch"] = true;
    if (!pr.markers.empty()) {
        QJsonArray m;
        for (const Marker& k : pr.markers) m.append(QJsonArray{k.beat, QString::fromStdString(k.name)});
        root["markers"] = m;
    }
    QJsonArray sigs;
    for (const TimeSig& s : pr.sigs) sigs.append(QJsonArray{s.bar, s.num, s.den});
    root["timeSignatures"] = sigs;
    QJsonArray tracks;
    for (auto& tp : pr.tracks) {
        const Track& t = *tp;
        QJsonObject o;
        o["type"] = t.type == Track::Midi ? "midi" : (t.type == Track::Bus ? "bus" : "audio");
        o["id"] = t.id;
        if (t.out) o["out"] = t.out;
        if (!t.sends.empty()) {
            QJsonArray sends;
            for (const Send& s : t.sends) sends.append(QJsonArray{s.bus, s.level});
            o["sends"] = sends;
        }
        if (!t.lanes.empty()) {
            QJsonArray lanes;
            for (const AutoLane& l : t.lanes) {
                QJsonArray pts;
                for (const AutoPoint& p : l.pts) pts.append(QJsonArray{p.beat, p.v});
                lanes.append(QJsonObject{{"target", QString::fromStdString(l.target)}, {"on", l.on}, {"points", pts}});
            }
            o["automation"] = lanes;
        }
        if (t.showLane >= 0) o["showAutomation"] = t.showLane;
        o["name"] = QString::fromStdString(t.name);
        o["patch"] = QString::fromStdString(t.patch);
        o["color"] = t.color; o["vol"] = t.vol; o["pan"] = t.pan; o["mute"] = t.mute; o["solo"] = t.solo;
        if (t.inst) o["inst"] = instToJson(*t.inst);
        QJsonArray fx;
        for (auto& f : t.fx) { QJsonObject fo = pluginToJson(*f); fo["bypass"] = f->bypass; fo["id"] = f->id; if (f->key) fo["sidechain"] = f->key; fx.append(fo); }
        o["fx"] = fx;
        QJsonArray clips;
        for (const Clip& c : t.clips) {
            QJsonObject co;
            co["start"] = c.start; co["len"] = c.len; co["contentLen"] = c.contentLen;
            co["name"] = QString::fromStdString(c.name);
            if (c.audio) {
                co["audio"] = QString::fromStdString(c.audio->path);
                co["offset"] = c.audioOffset; co["gain"] = c.gain;
                if (c.stretch != 1) co["stretch"] = c.stretch;
                if (c.pitch != 0) co["pitch"] = c.pitch;
                if (c.reversed) co["reversed"] = true;
                if (c.followTempo) co["followTempo"] = true;
                if (c.fadeIn > 0) co["fadeIn"] = c.fadeIn;
                if (c.fadeOut > 0) co["fadeOut"] = c.fadeOut;
            } else co["notes"] = notesToJson(c.notes);
            if (!c.takes.empty()) {
                QJsonArray takes;
                for (size_t i = 0; i < c.takes.size(); i++) {
                    const Take& k = c.takes[i];
                    QJsonObject to{{"name", QString::fromStdString(k.name)}};
                    if ((int)i == c.take) {}
                    else if (k.audio) { to["audio"] = QString::fromStdString(k.audio->path); to["offset"] = k.audioOffset; }
                    else to["notes"] = notesToJson(k.notes);
                    takes.append(to);
                }
                co["takes"] = takes; co["take"] = c.take;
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
    QStringList missing, absent;
    hosts.beginLoad(); hosts.rate = eng.sr;
    for (const QJsonValue& tv : root["tracks"].toArray()) {
        QJsonObject o = tv.toObject();
        auto t = std::make_unique<Track>();
        QString kind = o["type"].toString();
        t->type = kind == "audio" ? Track::Audio : (kind == "bus" ? Track::Bus : Track::Midi);
        t->id = o["id"].toInt(); t->out = o["out"].toInt();
        for (const QJsonValue& sv : o["sends"].toArray())
            t->sends.push_back({sv.toArray()[0].toInt(), std::min(1.f, std::max(0.f, (float)sv.toArray()[1].toDouble()))});
        for (const QJsonValue& lv : o["automation"].toArray()) {
            QJsonObject lo = lv.toObject();
            AutoLane l; l.target = lo["target"].toString().toStdString(); l.on = lo["on"].toBool(true);
            for (const QJsonValue& pv : lo["points"].toArray())
                l.pts.push_back({std::max(0.0, pv.toArray()[0].toDouble()), std::min(1.f, std::max(0.f, (float)pv.toArray()[1].toDouble()))});
            std::stable_sort(l.pts.begin(), l.pts.end(), [](const AutoPoint& a, const AutoPoint& b) { return a.beat < b.beat; });
            t->lanes.push_back(std::move(l));
        }
        t->showLane = std::min((int)t->lanes.size() - 1, o["showAutomation"].toInt(-1));
        t->name = o["name"].toString().toStdString();
        t->patch = o["patch"].toString().toStdString();
        t->color = o["color"].toInt();
        t->vol = (float)o["vol"].toDouble(0.8); t->pan = (float)o["pan"].toDouble();
        t->mute = o["mute"].toBool(); t->solo = o["solo"].toBool();
        if (t->type == Track::Midi) {
            QJsonObject io = o["inst"].toObject();
            if (io["type"].toString() == "outside") {
                std::string why; t->inst = hosts.instrument(io, &why);
                if (!why.empty()) absent << QString::fromStdString(why);
            } else {
                t->inst = makeInstrument(io["type"].toString("synth").toStdString());
                pluginParams(*t->inst, io);
            }
            if (io.contains("sample")) {
                t->inst->sample = loadAudio(io["sample"].toString().toStdString(), eng.sr);
                if (!t->inst->sample) missing << io["sample"].toString();
            }
        }
        for (const QJsonValue& fv : o["fx"].toArray()) {
            QJsonObject fo = fv.toObject();
            std::unique_ptr<Effect> f;
            if (fo["type"].toString() == "outside") {
                std::string why; f = hosts.effect(fo, &why);
                if (!why.empty()) absent << QString::fromStdString(why);
            } else if ((f = makeEffect(fo["type"].toString().toStdString()))) pluginParams(*f, fo);
            if (!f) continue;
            f->bypass = fo["bypass"].toBool();
            f->id = fo["id"].toInt(); f->key = fo["sidechain"].toInt();
            t->addEffect(std::move(f));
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
                c.stretch = std::min(8.0, std::max(0.125, co["stretch"].toDouble(1)));
                c.pitch = std::min(36.f, std::max(-36.f, (float)co["pitch"].toDouble()));
                c.reversed = co["reversed"].toBool();
                c.followTempo = co["followTempo"].toBool();
                c.fadeIn = std::min(c.len, std::max(0.0, co["fadeIn"].toDouble())); c.fadeOut = std::min(c.len, std::max(0.0, co["fadeOut"].toDouble()));
            } else c.notes = notesFromJson(co["notes"]);
            for (const QJsonValue& kv : co["takes"].toArray()) {
                QJsonObject ko = kv.toObject();
                Take k; k.name = ko["name"].toString().toStdString();
                if (ko.contains("audio")) {
                    k.audio = loadAudio(ko["audio"].toString().toStdString(), eng.sr);
                    if (!k.audio) missing << ko["audio"].toString();
                    k.audioOffset = ko["offset"].toDouble();
                } else k.notes = notesFromJson(ko["notes"]);
                c.takes.push_back(std::move(k));
            }
            c.take = std::max(0, std::min((int)c.takes.size() - 1, co["take"].toInt()));
            // a take whose file is missing cannot be chosen
            for (int i = (int)c.takes.size() - 1; i >= 0 && c.audio; i--) if (i != c.take && !c.takes[i].audio) c.dropTake(i);
            t->clips.push_back(std::move(c));
        }
        eng.prepareTrack(*t);
        tracks.push_back(std::move(t));
    }
    // Track numbers must be unique, and everything that refers to one must point at something that exists.
    std::set<int> used;
    int next = 0;
    for (auto& t : tracks) next = std::max(next, t->id);
    for (auto& t : tracks) if (t->id <= 0 || !used.insert(t->id).second) used.insert(t->id = ++next);
    auto isBus = [&](int id) { for (auto& t : tracks) if (t->id == id) return t->type == Track::Bus; return false; };
    for (auto& t : tracks) {
        if (t->type == Track::Bus) { t->clips.clear(); t->sends.clear(); t->out = 0; }
        if (!isBus(t->out)) t->out = 0;
        for (size_t i = 0; i < t->sends.size();) if (!isBus(t->sends[i].bus)) t->sends.erase(t->sends.begin() + (long)i); else i++;
        for (auto& f : t->fx) if (f->key && (!used.count(f->key) || isBus(f->key) || f->key == t->id)) f->key = 0;
    }
    std::vector<TimeSig> sigs;
    {
        Project m;
        for (const QJsonValue& v : root["timeSignatures"].toArray()) if (m.sigs.size() < 1000) { QJsonArray a = v.toArray(); if (a[1].toInt() > 0) m.setSig(a[0].toInt(), a[1].toInt(), a[2].toInt()); }
        sigs = m.sigs;
    }
    {
        auto lk = lock();
        Project& pr = eng.proj;
        pr.tracks.swap(tracks);
        pr.sigs = sigs;
        pr.punch = root["punch"].toBool();
        pr.markers.clear();
        for (const QJsonValue& v : root["markers"].toArray()) { QJsonArray a = v.toArray(); if (pr.markers.size() < 1000) pr.markers.push_back({std::max(0.0, a[0].toDouble()), a[1].toString().left(200).toStdString()}); }
        std::stable_sort(pr.markers.begin(), pr.markers.end(), [](const Marker& a, const Marker& b) { return a.beat < b.beat; });
        pr.countIn = std::min(4, std::max(0, root["countIn"].toInt(1)));
        pr.cycleTakes = std::min(2, std::max(0, root["cycleTakes"].toInt()));
        pr.tempo = std::min(300.0, std::max(30.0, root["tempo"].toDouble(120)));
        pr.masterVol = (float)root["masterVol"].toDouble(0.8);
        pr.loopOn = root["loopOn"].toBool();
        pr.loopStart = root["loopStart"].toDouble(); pr.loopEnd = root["loopEnd"].toDouble(16);
        pr.metronome = root["metronome"].toBool();
        QJsonObject ck = root["click"].toObject();
        pr.click = Metronome();
        pr.click.rate = std::min(4, std::max(-1, ck["rate"].toInt(1)));
        pr.click.sound = std::min(2, std::max(0, ck["sound"].toInt()));
        pr.click.vol = std::min(1.5f, std::max(0.05f, (float)ck["volume"].toDouble(1)));
        pr.click.accent = ck["accent"].toBool(true);
        if (double own = ck["tempo"].toDouble(); own > 0) pr.click.tempo = std::min(300.0, std::max(30.0, own));
        pr.click.rise = std::min(20, std::max(0, ck["rise"].toInt()));
        pr.click.riseBars = std::min(32, std::max(1, ck["riseBars"].toInt(4)));
        pr.scale = std::min(8, std::max(0, root["scale"].toInt())); pr.scaleRoot = std::min(11, std::max(0, root["scaleRoot"].toInt()));
        if (eng.selTrack.load() >= (int)pr.tracks.size()) eng.selTrack.store(std::max(0, (int)pr.tracks.size() - 1));
        eng.updateRouting();
    }
    updateShapes();
    // old tracks are destroyed here, outside the lock
    if (!curClip()) { selClipTrack = -1; selClip = -1; }
    if (!missing.isEmpty()) emit message("Missing audio files: " + missing.join(", "));
    else if (!absent.isEmpty() && !hosts.disabled) emit message("Plugins that could not be started: " + absent.join("; "));
    return true;
}

// ---------------------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------------------
void Studio::resetHistory() {
    taps.clear(); tapStep = -1;
    history.clear();
    history.push_back(serialize());
    undoIdx = 0;
    dirty = false;
}

void Studio::commit(bool structural) {
    QByteArray now = serialize();
    if (undoIdx < 0 || now != history[undoIdx]) {  // an edit that changed nothing is not an undo step
        history.resize(undoIdx + 1);
        history.push_back(std::move(now));
        if (history.size() > 200) history.erase(history.begin());
        undoIdx = (int)history.size() - 1;
    }
    dirty = true;
    { auto lk = lock(); eng.updateRouting(); }
    updateShapes();
    if (structural) emit structureChanged();
    emit contentChanged();
}

void Studio::undo() {
    if (!canUndo()) return;
    tapStep = -1;
    deserialize(history[--undoIdx]);
    dirty = true;
    emit structureChanged(); emit contentChanged(); emit selectionChanged();
}

void Studio::redo() {
    if (!canRedo()) return;
    tapStep = -1;
    deserialize(history[++undoIdx]);
    dirty = true;
    emit structureChanged(); emit contentChanged(); emit selectionChanged();
}

// ---------------------------------------------------------------------------------------
// Project lifecycle
// ---------------------------------------------------------------------------------------
void Studio::newProject(bool demo) {
    eng.stop();
    hosts.disabled = false;
    eng.seek(0);
    std::vector<std::unique_ptr<Track>> old;
    {
        auto lk = lock();
        old.swap(eng.proj.tracks);
        eng.proj.tempo = 120; eng.proj.loopOn = false; eng.proj.loopStart = 0; eng.proj.loopEnd = 16;
        eng.proj.metronome = false; eng.proj.click = Metronome(); eng.proj.scale = eng.proj.scaleRoot = 0; eng.proj.masterVol = 0.8f;
        eng.proj.sigs = {TimeSig()}; eng.proj.countIn = 1; eng.proj.cycleTakes = 0; eng.proj.punch = false; eng.proj.markers.clear();
        if (demo) buildDemoSong(eng);
        for (auto& t : eng.proj.tracks) if (!t->id) t->id = eng.proj.newId();
        eng.updateRouting();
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
    QSaveFile f(path);  // replaces the old file only once the new one is completely written
    f.setDirectWriteFallback(true);
    if (!f.open(QIODevice::WriteOnly)) { if (err) *err = f.errorString(); return false; }
    QByteArray data = QJsonDocument::fromJson(serialize()).toJson(QJsonDocument::Indented);
    f.write(data);
    if (!f.commit()) { if (err) *err = f.errorString(); return false; }
    filePath = path;
    dirty = false;
    endAutosave();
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
        t->id = eng.proj.newId();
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
        int gone = dead->id;
        for (auto& t : eng.proj.tracks) if (t) {  // nothing may refer to the deleted track any more
            if (t->out == gone) t->out = 0;
            for (size_t k = 0; k < t->sends.size();) if (t->sends[k].bus == gone) t->sends.erase(t->sends.begin() + (long)k); else k++;
            for (auto& f : t->fx) if (f->key == gone) f->key = 0;
            t->dropLanes([&](const std::string& s) { return s == "send:" + std::to_string(gone); });
        }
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
        int id = 0;
        for (auto& f : t->fx) f->id = ++id;
        // automation of the old sound's effects and of parameters the new one does not have goes away
        t->dropLanes([&](const std::string& s) { AutoLane l; l.target = s; return !s.compare(0, 2, "fx") || (!s.compare(0, 5, "inst:") && !t->autoParam(l)); });
    }
    commit(true);
}

// ---------------------------------------------------------------------------------------
// Mixer and automation
// ---------------------------------------------------------------------------------------
bool Studio::useInstrument(int track, const PluginInfo& p, QString* err) {
    Track* t = this->track(track);
    if (!t || t->type != Track::Midi) { if (err) *err = "Select an instrument track first."; return false; }
    std::string why; hosts.rate = eng.sr;
    auto inst = hosts.instrument(Hosts::json(p), &why);
    if (!hostedPart(inst.get())->host) { if (err) *err = QString::fromStdString(why); return false; }
    inst->prepare(eng.sr);
    bool rename = t->name == t->patch || t->name.empty();
    {
        auto lk = lock();
        t->inst.swap(inst);
        t->patch = p.name;
        if (rename) t->name = p.name;
        t->active.clear();
        t->dropLanes([&](const std::string& s) { AutoLane l; l.target = s; return !s.compare(0, 5, "inst:") && !t->autoParam(l); });
    }
    commit(true);
    return true;
}

bool Studio::addOutsideEffect(int track, const PluginInfo& p, QString* err) {
    Track* t = this->track(track);
    if (!t) return false;
    std::string why; hosts.rate = eng.sr;
    auto fx = hosts.effect(Hosts::json(p), &why);
    if (!hostedPart(fx.get())->host) { if (err) *err = QString::fromStdString(why); return false; }
    fx->prepare(eng.sr);
    { auto lk = lock(); t->addEffect(std::move(fx)); }
    commit(true);
    return true;
}

void Studio::idleHosts() {
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool moved = false;
    std::vector<std::pair<int, float>> edits;
    auto visit = [&](Plugin* p) {
        HostedPart* h = p ? hostedPart(p) : nullptr;
        if (!h || !h->host) return;
        h->host->idle();
        if (h->host->latencyChanged.exchange(false)) { auto lk = lock(); eng.updateRouting(); }
        if (!h->host->edited.load()) return;
        moved = true;
        if (!h->host->takeEdits(edits)) return;
        auto lk = lock();
        for (auto& e : edits) if (e.first < (int)p->params.size()) p->params[(size_t)e.first].v = h->host->sent[(size_t)e.first] = e.second;
    };
    for (auto& t : eng.proj.tracks) { visit(t->inst.get()); for (auto& f : t->fx) visit(f.get()); }
    if (moved) { hostEdits = true; hostEditAt = now; emit controlsChanged(); }
    if (hostEdits && now - hostEditAt > 600) {  // one undo step once the movement has ended
        hostEdits = false;
        if (undoIdx < 0 || serialize() != history[(size_t)undoIdx]) commit();
    }
}

void Studio::sortMarkers() {
    auto lk = lock();
    std::stable_sort(eng.proj.markers.begin(), eng.proj.markers.end(), [](const Marker& a, const Marker& b) { return a.beat < b.beat; });
}

void Studio::addMarker(double beat, const QString& name) {
    std::string n = name.trimmed().left(200).toStdString();
    auto taken = [&](const std::string& s) { for (auto& m : eng.proj.markers) if (m.name == s) return true; return false; };
    for (int i = 1; n.empty(); i++) if (!taken("Marker " + std::to_string(i))) n = "Marker " + std::to_string(i);
    { auto lk = lock(); eng.proj.markers.push_back({std::max(0.0, beat), n}); }
    sortMarkers();
    commit();
}

void Studio::toMarker(int direction) {
    double now = eng.posBeats(), to = direction < 0 ? 0 : -1;
    // going back while playing: leave a moment to press again for the one before
    double edge = eng.playing.load() && direction < 0 ? now - 0.5 : now;
    for (const Marker& m : eng.proj.markers) {
        if (direction < 0 && m.beat < edge - 1e-6) to = m.beat;
        if (direction > 0 && m.beat > now + 1e-6) { to = m.beat; break; }
    }
    if (to >= 0) eng.seek(to);
}

float Studio::regionPeak(const Clip& c) const {
    if (!c.audio) return 0;
    const AudioData& a = c.sound();
    double spb = 60.0 / eng.proj.tempo;
    size_t from = (size_t)std::max(0.0, c.audioOffset * eng.sr), to = (size_t)std::max(0.0, (c.audioOffset + c.len * spb) * eng.sr);
    float most = 0;
    for (size_t i = from; i < std::min(to, a.frames()); i++) most = std::max({most, std::fabs(a.L[i]), std::fabs(a.R[i])});
    return most;
}

bool Studio::crossfade() {
    Track* t = track(selClipTrack);
    if (!t || !curClip()) return false;
    int made;
    { auto lk = lock(); made = t->crossfade((size_t)selClip, 60.0 / eng.proj.tempo, eng.sr); }
    if (made) commit();
    return made > 0;
}

int Studio::addBus(const QString& kind) {
    auto t = std::make_unique<Track>();
    t->type = Track::Bus;
    t->name = kind == "reverb" ? "Reverb" : (kind == "delay" ? "Delay" : (kind == "chorus" ? "Chorus" : "Group"));
    t->vol = 0.8165f;  // 0 dB
    if (auto f = kind.isEmpty() ? nullptr : makeEffect(kind.toStdString())) {
        f->set("mix", kind == "delay" ? 0.8f : 1); f->set("only", 1);  // tracks keep their own dry sound
        f->prepare(eng.sr);
        t->addEffect(std::move(f));
    }
    int i;
    {
        auto lk = lock();
        t->id = eng.proj.newId(); t->color = (int)eng.proj.tracks.size();
        eng.proj.tracks.push_back(std::move(t));
        i = (int)eng.proj.tracks.size() - 1;
    }
    commit(true);
    return i;
}

void Studio::setSend(int track, int bus, float level) {
    Track* t = this->track(track);
    if (!t || t->type == Track::Bus) return;
    auto lk = lock();
    for (Send& s : t->sends) if (s.bus == bus) { s.level = level; return; }
    t->sends.push_back({bus, level});
}

void Studio::showAutomation(int track, const std::string& target) {
    Track* t = this->track(track);
    if (!t) return;
    {
        auto lk = lock();
        t->showLane = -1;
        if (!target.empty()) {
            if (!t->lane(target)) { AutoLane l; l.target = target; t->lanes.push_back(l); }
            for (size_t i = 0; i < t->lanes.size(); i++) if (t->lanes[i].target == target) t->showLane = (int)i;
        }
        // lanes that were only looked at are not kept
        std::string shown = t->showLane >= 0 ? target : "";
        for (size_t i = 0; i < t->lanes.size();) if (t->lanes[i].pts.empty() && t->lanes[i].target != shown) t->lanes.erase(t->lanes.begin() + (long)i); else i++;
        for (size_t i = 0; i < t->lanes.size(); i++) if (!shown.empty() && t->lanes[i].target == shown) t->showLane = (int)i;
    }
    emit lanesChanged();
}

void Studio::removeAutomation(int track, const std::string& target) {
    Track* t = this->track(track);
    if (!t) return;
    { auto lk = lock(); t->dropLanes([&](const std::string& s) { return s == target; }); }
    commit();
    emit lanesChanged();
}

QString Studio::targetName(Track& t, const std::string& target) {
    if (target == "vol") return "Volume";
    if (target == "pan") return "Pan";
    if (!target.compare(0, 5, "send:")) return "Send";
    AutoLane l; l.target = target;
    Param* p = t.autoParam(l);
    if (!p) return "Unknown";
    QString n = QString::fromStdString(p->name);
    if (Effect* f = !target.compare(0, 2, "fx") ? t.effect(atoi(target.c_str() + 2)) : nullptr) n = QString::fromStdString(f->name) + ": " + n;
    return n;
}

float Studio::targetValue(Track& t, AutoLane& l) const {
    if (l.target == "vol") return t.vol;
    if (l.target == "pan") return (t.pan + 1) / 2;
    if (!l.target.compare(0, 5, "send:")) { for (const Send& s : t.sends) if (s.bus == atoi(l.target.c_str() + 5)) return s.level; return 0; }
    Param* p = t.autoParam(l);
    return p ? p->toNorm(p->v) : 0;
}

// Drops points that lie (almost) on the line between their neighbours.
void Studio::simplify(std::vector<AutoPoint>& p, float tol) {
    if (p.size() < 3) return;
    std::vector<bool> keep(p.size(), false);
    keep.front() = keep.back() = true;
    std::vector<std::pair<size_t, size_t>> todo{{0, p.size() - 1}};
    while (!todo.empty()) {
        auto [a, b] = todo.back(); todo.pop_back();
        size_t far = a; float worst = tol;
        for (size_t i = a + 1; i < b; i++) {
            double span = p[b].beat - p[a].beat;
            float on = span > 1e-9 ? p[a].v + (p[b].v - p[a].v) * (float)((p[i].beat - p[a].beat) / span) : p[b].v;
            if (std::fabs(p[i].v - on) > worst) { worst = std::fabs(p[i].v - on); far = i; }
        }
        if (far != a) { keep[far] = true; todo.push_back({a, far}); todo.push_back({far, b}); }
    }
    size_t n = 0;
    for (size_t i = 0; i < p.size(); i++) if (keep[i]) p[n++] = p[i];
    p.resize(n);
}

void Studio::writeAutomation() {
    bool on = autoWrite && eng.playing.load() && !eng.countInBeat();
    if (!on) {
        if (!writing) return;
        writing = false;
        bool any = !writtenAt.empty();
        { auto lk = lock(); for (auto& w : writtenAt) if (Track* t = eng.proj.byId(w.first.first)) if (AutoLane* l = t->lane(w.first.second)) simplify(l->pts, 0.008f); }
        written.clear(); writtenAt.clear();
        if (any) { commit(); emit lanesChanged(); }
        return;
    }
    double beat = eng.posBeats();
    bool first = !writing, touched = false;
    writing = true;
    auto lk = lock();
    for (auto& tp : eng.proj.tracks) {
        Track& t = *tp;
        auto look = [&](const std::string& target, float v) {
            auto key = std::make_pair(t.id, target);
            float& last = written[key];
            if (first) { last = v; return; }
            if (std::fabs(v - last) < 1e-6f) return;
            AutoLane* l = t.lane(target);
            if (!l) { t.lanes.emplace_back(); l = &t.lanes.back(); l->target = target; if (t.showLane < 0) t.showLane = (int)t.lanes.size() - 1; }
            l->on = true;
            auto w = writtenAt.find(key);
            double from = w == writtenAt.end() ? beat : w->second;
            bool gap = w == writtenAt.end() || beat < from || beat - from > 0.5;  // a new movement begins: hold the old value until here
            if (gap) { float hold = l->pts.empty() ? last : l->at(beat); from = beat; l->pts.push_back({std::max(0.0, beat - 0.02), hold}); }
            l->pts.erase(std::remove_if(l->pts.begin(), l->pts.end(), [&](const AutoPoint& p) { return p.beat > from && p.beat <= beat; }), l->pts.end());
            l->pts.push_back({beat, v});
            std::stable_sort(l->pts.begin(), l->pts.end(), [](const AutoPoint& a, const AutoPoint& b) { return a.beat < b.beat; });
            writtenAt[key] = beat;
            last = v; touched = true;
        };
        look("vol", t.vol); look("pan", (t.pan + 1) / 2);
        for (const Send& s : t.sends) look("send:" + std::to_string(s.bus), s.level);
        if (t.inst) for (const Param& p : t.inst->params) look("inst:" + p.id, p.toNorm(p.v));
        for (auto& f : t.fx) for (const Param& p : f->params) look("fx" + std::to_string(f->id) + ":" + p.id, p.toNorm(p.v));
    }
    lk.unlock();
    if (touched) emit lanesChanged();
}

bool Studio::parseTimeSig(const QString& text, QSize& out) {
    QStringList p = text.split('/');
    int n = p.value(0).trimmed().toInt(), d = p.value(1).trimmed().toInt();
    if (p.size() != 2 || n < 1 || n > 32 || !(d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32)) return false;
    out = QSize(n, d);
    return true;
}

void Studio::setTimeSig(int bar, int num, int den) {
    { auto lk = lock(); eng.proj.setSig(bar, num, den); }
    commit();
    emit transportChanged();
}

bool Studio::importMidi(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { if (err) *err = f.errorString(); return false; }
    if (f.size() > 64 * 1024 * 1024) { if (err) *err = "The file is too large to be a MIDI file."; return false; }
    MidiSong song;
    if (!readMidi(f.readAll(), song, err)) return false;
    bool empty = eng.songEnd() <= 0;  // a new project takes over tempo and time signatures
    std::vector<std::unique_ptr<Track>> old;
    {
        auto lk = lock();
        if (empty) {
            eng.proj.sigs = song.sigs;
            if (eng.proj.markers.empty()) eng.proj.markers = song.markers;
            for (auto it = eng.proj.tracks.begin(); it != eng.proj.tracks.end();)
                if ((*it)->type == Track::Midi) { old.push_back(std::move(*it)); it = eng.proj.tracks.erase(it); } else ++it;
        }
    }
    if (empty) eng.setTempo(song.tempo);
    int first = trackCount();
    for (MidiPart& p : song.parts) {
        QString patch = p.channel == 9 ? "Studio Kit" : patchForProgram(p.program);
        int i = addTrack(Track::Midi, patch, p.name.empty() ? patch : QString::fromStdString(p.name));
        const Project& pr = eng.proj;
        double end = 0;
        for (const Note& n : p.notes) end = std::max(end, n.start + n.len);
        Clip c;
        c.name = eng.proj.tracks[i]->name;
        c.start = pr.barFloor(p.notes.front().start);
        c.len = c.contentLen = std::max(pr.sigAt(c.start).beats(), pr.barCeil(end) - c.start);
        for (Note& n : p.notes) n.start -= c.start;
        c.notes = std::move(p.notes);
        auto lk = lock();
        Track& t = *eng.proj.tracks[i];
        if (p.vol >= 0) t.vol = p.vol;
        t.pan = p.pan;
        t.clips.push_back(std::move(c));
    }
    eng.selTrack.store(first < trackCount() ? first : 0);
    selClipTrack = selTrack(); selClip = 0;
    commit(true);
    emit selectionChanged(); emit transportChanged();
    QString note = QString("Imported %1 track%2 from %3").arg(song.parts.size()).arg(song.parts.size() == 1 ? "" : "s", QFileInfo(path).fileName());
    if (!empty && std::fabs(song.tempo - eng.proj.tempo) > 0.5) note += QString(". The file's own tempo is %1 BPM; the project keeps %2.").arg(std::lround(song.tempo)).arg(std::lround(eng.proj.tempo));
    else if (song.tempoChanges) note += ". The file changes tempo along the way; the first tempo is used throughout.";
    emit message(note);
    return true;
}

bool Studio::exportMidi(const QString& path, QString* err) {
    bool any = false;
    for (auto& t : eng.proj.tracks) if (t->type == Track::Midi) for (const Clip& c : t->clips) any |= !c.notes.empty();
    if (!any) { if (err) *err = "There are no notes to export. Only instrument tracks can be saved as MIDI."; return false; }
    QSaveFile f(path);
    f.setDirectWriteFallback(true);
    if (!f.open(QIODevice::WriteOnly)) { if (err) *err = f.errorString(); return false; }
    f.write(writeMidi(eng.proj));
    if (!f.commit()) { if (err) *err = f.errorString(); return false; }
    return true;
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
        int made = eng.finishRecording(recordingsDir().toStdString());
        if (made < 0 && eng.proj.punch) emit message("Nothing was recorded inside the punch range, so nothing was replaced.");
        if (made >= 0) {
            selClipTrack = selTrack(); selClip = made;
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
    if (t->type == Track::Bus) { emit message("A shared effect cannot be recorded. Select an instrument or audio track."); emit transportChanged(); return; }
    if (!eng.startRecording())
        emit message(t->type == Track::Audio ? "No audio input device is available for recording." : "Cannot record on this track.");
    emit transportChanged();
}

// ---------------------------------------------------------------------------------------
// MIDI controller mapping
// ---------------------------------------------------------------------------------------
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
    QJsonObject root = readSettings("controller.json");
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
    if (!writeSettings("controller.json", root)) emit message("The controller layout could not be saved.");
}

void Studio::claimPadNotes() {
    for (auto& row : eng.noteMapped) for (auto& b : row) b.store(false);
    for (const MidiSlot& s : pads) if (s.type == 0) eng.noteMapped[s.ch & 15][s.num & 127].store(true);
}

void Studio::setMidiSource(const QString& name, bool on) {
    eng.useMidiSource(name.toStdString(), on);
    midiInputs[name] = on;
    if (!writeSettings("midi-inputs.json", midiInputs)) emit message("The choice of MIDI inputs could not be saved.");
}

void Studio::setKeyTouch(int touch) {
    eng.keyTouch.store(touch);
    if (!writeSettings("keyboard.json", QJsonObject{{"touch", touch}})) emit message("The keyboard touch could not be saved.");
}

void Studio::midiMapEdited() {
    claimPadNotes();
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
        {"metronome", "Click"}, {"tap", "Tap Tempo"}, {"undo", "Undo"}, {"redo", "Redo"}, {"prevTrack", "Track ▲"}, {"nextTrack", "Track ▼"}, {"mute", "Mute"},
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
            if (notes.size() > 1 && s.mode != 1) v *= 0.8f;  // several notes at once are louder than one key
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
    else if (a == "tap") tapTempo();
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
    if (a == "tempo") {
        eng.setTempo(std::round(60 + x * 120));
        if (!settle) { settle = new QTimer(this); settle->setSingleShot(true); connect(settle, &QTimer::timeout, this, [this] { updateShapes(); }); }
        settle->start(300);  // regions that follow the tempo are stretched again once the knob rests
        emit transportChanged(); emit contentChanged(); return;
    }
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
