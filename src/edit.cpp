// Tap tempo, copying regions and notes, duplicating tracks and reversing regions.
#include "studio.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <chrono>
#include <cmath>

// ---- tap tempo ----
double Studio::tapBpm(double ms) {
    double gap = taps.empty() ? 0 : ms - taps.back();
    if (!taps.empty() && (gap > 2100 || gap <= 0)) { taps.clear(); tapStep = -1; }  // a new start; 2.1 s is slower than 30 BPM
    if (taps.size() >= 2) {  // clearly another speed than so far: measure it from here on
        double before = (taps.back() - taps.front()) / (double)(taps.size() - 1);
        if (gap < before * 0.65 || gap > before * 1.5) taps.erase(taps.begin(), taps.end() - 1);
    }
    taps.push_back(ms);
    if (taps.size() > 9) taps.erase(taps.begin());
    if (taps.size() < 2) return 0;
    return std::min(300.0, std::max(30.0, std::round(60000.0 * (double)(taps.size() - 1) / (taps.back() - taps.front()))));
}

double Studio::tapNow() {
    return tapBpm(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void Studio::tapTempo() {
    if (eng.recording.load()) { emit message("The tempo cannot be tapped while recording."); return; }
    double bpm = tapNow();
    if (bpm <= 0) { emit message("Keep tapping in time with the music…"); return; }
    if (bpm != eng.proj.tempo) {
        eng.setTempo(bpm);
        if (tapStep >= 0 && tapStep == undoIdx) undoIdx--;  // all taps of one go are a single step for undo
        commit();
        tapStep = undoIdx;
    }
    emit transportChanged();
    emit message(QString("Tempo: %1 BPM").arg(bpm));
}

// ---- copy and paste ----
bool Studio::copyRegion() {
    Clip* c = curClip();
    if (!c) { emit message("Select a region first."); return false; }
    copied = std::make_unique<Clip>(*c);
    copiedTempo = eng.proj.tempo;
    return true;
}

bool Studio::pasteRegion(double at) {
    if (!copied) { emit message("Nothing has been copied yet."); return false; }
    Track* t = curTrack();
    if (!t || t->type != (copied->isAudio() ? Track::Audio : Track::Midi)) {
        emit message(copied->isAudio() ? "Select an audio track to paste this region." : "Select an instrument track to paste this region.");
        return false;
    }
    Clip c = *copied;
    Engine::retime(c, eng.proj.tempo / copiedTempo);
    c.start = std::max(0.0, at);
    double end = c.start + c.len;
    { auto lk = lock(); t->clips.push_back(std::move(c)); }
    selClipTrack = selTrack(); selClip = (int)t->clips.size() - 1;
    commit();
    if (!eng.playing.load()) eng.seek(end);  // the next one follows on
    emit selectionChanged();
    return true;
}

// ---- tracks ----
int Studio::duplicateTrack(int i) {
    if (i < 0 || i >= trackCount()) return -1;
    if (eng.playing.load()) stop();
    double at = eng.posBeats();
    QJsonObject root = QJsonDocument::fromJson(serialize()).object();
    QJsonArray tracks = root["tracks"].toArray();
    QJsonObject t = tracks[i].toObject();
    t["id"] = 0;  // gets a number of its own
    t["name"] = t["name"].toString() + " copy";
    t["solo"] = false;
    tracks.insert(i + 1, t);
    root["tracks"] = tracks;
    QString err;
    if (!deserialize(QJsonDocument(root).toJson(QJsonDocument::Compact), &err)) { emit message(err); return -1; }
    selClipTrack = selClip = -1;
    eng.selTrack.store(i + 1);
    eng.seek(at);
    commit(true);
    emit selectionChanged();
    return i + 1;
}

// ---- reverse ----
bool Studio::reverseRegion() {
    Clip* c = curClip();
    if (!c) { emit message("Select a region first."); return false; }
    {
        auto lk = lock();
        if (c->isAudio()) {
            double heard = c->len * 60.0 / eng.proj.tempo;
            auto turn = [&](const AudioData& a, double offset) { return std::max(0.0, (double)a.frames() * c->stretch / eng.sr - offset - heard); };
            c->audioOffset = turn(*c->audio, c->audioOffset);
            for (Take& k : c->takes) if (k.audio) k.audioOffset = turn(*k.audio, k.audioOffset);
            c->reversed = !c->reversed;
        } else {
            for (Note& n : c->notes) n.start = std::max(0.0, c->contentLen - n.start - n.len);
        }
    }
    commit();
    return true;
}
