// Autosave and crash recovery.
//
// Every running program owns three files in autosaveDir(): <id>.lock (held while it runs), <id>.twproj (the project, while
// there are unsaved changes) and <id>-take.wav (audio being recorded right now). They are removed when the project is
// saved or closed. A .twproj whose lock belongs to no running program was left behind by a crash.
#include "studio.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <sndfile.h>

QString Studio::autosaveDir() {
    QString d = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/tonewright/autosave";
    QDir().mkpath(d);
    return d;
}

static QString base(const QString& project) { return project.left(project.size() - 7); }  // without ".twproj"

void Studio::closeTake(bool remove) {
    if (takeFile) sf_close(takeFile);
    takeFile = nullptr; takeFrames = 0;
    if (remove && !autosaveFile.isEmpty()) QFile::remove(base(autosaveFile) + "-take.wav");
}

void Studio::autosave() {
    bool rec = eng.recording.load();
    if (!dirty && !rec) { if (!autosaved.isEmpty()) endAutosave(); return; }
    if (!autosaveLock) {
        QString id = autosaveDir() + "/" + QUuid::createUuid().toString(QUuid::Id128);
        autosaveLock = std::make_unique<QLockFile>(id + ".lock");
        autosaveLock->setStaleLockTime(0);
        if (!autosaveLock->tryLock(0)) { autosaveLock.reset(); return; }  // folder not writable: nothing we can do here
        autosaveFile = id + ".twproj";
    }
    QByteArray project = serialize();
    QJsonObject take;
    if (rec) {
        std::vector<float> l, r;
        std::vector<Note> notes = eng.copyRecordedNotes();
        if (eng.copyRecording(takeFrames, l, r)) {
            QString file = base(autosaveFile) + "-take.wav";
            if (!takeFile) {
                SF_INFO info{}; info.samplerate = eng.sr; info.channels = 2; info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_24;
                takeFile = sf_open(file.toLocal8Bit().constData(), SFM_WRITE, &info);
            }
            if (takeFile) {
                std::vector<float> x(l.size() * 2);
                for (size_t i = 0; i < l.size(); i++) { x[i * 2] = l[i]; x[i * 2 + 1] = r[i]; }
                takeFrames += (size_t)sf_writef_float(takeFile, x.data(), (sf_count_t)l.size());
                sf_command(takeFile, SFC_UPDATE_HEADER_NOW, nullptr, 0);  // playable even if this is the last write
                sf_write_sync(takeFile);
                take["audio"] = QFileInfo(file).fileName();
            }
        } else if (!notes.empty()) {
            QJsonArray a;
            for (const Note& n : notes) a.append(QJsonArray{n.start, n.len, n.pitch, n.vel});
            take["notes"] = a;
        }
        if (!take.isEmpty()) { take["track"] = selTrack(); take["start"] = eng.recStartBeat(); }
    } else closeTake(true);
    if (project == autosaved && take.isEmpty()) return;
    QJsonObject o{{"app", "Tonewright Studio"}, {"original", filePath}, {"saved", QDateTime::currentDateTime().toString(Qt::ISODate)},
                  {"project", QJsonDocument::fromJson(project).object()}};
    if (!take.isEmpty()) o["take"] = take;
    QSaveFile f(autosaveFile);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    if (f.commit()) autosaved = project;
}

void Studio::endAutosave() {
    closeTake(true);
    if (!autosaveFile.isEmpty()) QFile::remove(autosaveFile);
    autosaved.clear(); autosaveFile.clear();
    autosaveLock.reset();  // also removes the lock file
}

QList<Studio::Recovery> Studio::recoverable() {
    QList<Recovery> out;
    QDir dir(autosaveDir());
    for (const QFileInfo& i : dir.entryInfoList({"*.twproj"}, QDir::Files, QDir::Time)) {
        QLockFile lock(base(i.filePath()) + ".lock");
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) continue;  // belongs to a program that is still running
        QFile f(i.filePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        if (!o["project"].toObject().contains("tracks")) continue;
        Recovery r;
        r.file = i.filePath(); r.original = o["original"].toString(); r.when = QDateTime::fromString(o["saved"].toString(), Qt::ISODate);
        r.name = r.original.isEmpty() ? "Untitled" : QFileInfo(r.original).completeBaseName();
        out << r;
    }
    return out;
}

void Studio::discard(const Recovery& r) {
    QFile::remove(r.file);
    QFile::remove(base(r.file) + "-take.wav");
    QFile::remove(base(r.file) + ".lock");
}

bool Studio::recover(const Recovery& r, QString* err) {
    QFile f(r.file);
    if (!f.open(QIODevice::ReadOnly)) { if (err) *err = f.errorString(); return false; }
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    eng.stop();
    if (!deserialize(QJsonDocument(o["project"].toObject()).toJson(QJsonDocument::Compact), err)) return false;
    eng.seek(0);
    selClipTrack = selClip = -1;
    QJsonObject take = o["take"].toObject();
    int ti = take["track"].toInt(-1);
    if (Track* t = track(ti)) {  // the recording that was running
        Clip c;
        c.name = "Recovered recording";
        double start = std::max(0.0, take["start"].toDouble());
        QString wav = base(r.file) + "-take.wav", kept = recordingsDir() + "/recovered-" + r.when.toString("yyyyMMdd-HHmmss") + ".wav";
        if (take.contains("audio") && t->type == Track::Audio && !QFile::exists(kept) && QFile::copy(wav, kept)) {
            if ((c.audio = loadAudio(kept.toStdString(), eng.sr))) {
                auto lk = lock();
                c.start = start; c.len = c.contentLen = c.audio->frames() * eng.proj.tempo / 60.0 / eng.sr;
                t->clips.push_back(std::move(c));
            }
        } else if (take.contains("notes") && t->type == Track::Midi) {
            double lo = 1e18, hi = 0;
            for (const QJsonValue& v : take["notes"].toArray()) {
                QJsonArray a = v.toArray();
                Note n; n.start = a[0].toDouble(); n.len = std::max(0.01, a[1].toDouble()); n.pitch = std::min(127, std::max(0, a[2].toInt())); n.vel = (float)a[3].toDouble();
                lo = std::min(lo, n.start); hi = std::max(hi, n.start + n.len);
                c.notes.push_back(n);
            }
            if (!c.notes.empty()) {
                auto lk = lock();
                const Project& pr = eng.proj;
                c.start = pr.barFloor(std::max(0.0, lo));
                c.len = c.contentLen = std::max(pr.sigAt(c.start).beats(), pr.barCeil(hi) - c.start);
                for (Note& n : c.notes) n.start -= c.start;
                t->clips.push_back(std::move(c));
            }
        }
        eng.selTrack.store(ti);
    }
    filePath = QFileInfo::exists(r.original) ? r.original : QString();
    resetHistory();
    dirty = true;
    endAutosave();
    autosave();  // the work is safe under this program's name before the old copy goes
    if (!autosaved.isEmpty()) discard(r);
    emit structureChanged(); emit contentChanged(); emit selectionChanged(); emit transportChanged();
    return true;
}
