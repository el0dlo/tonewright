#include "midifile.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace {
constexpr int PPQ = 960;

// Reads big-endian numbers and never runs past the end: afterwards `bad` is set and everything reads as zero.
struct Reader {
    const uint8_t *p, *end;
    bool bad = false;
    size_t left() const { return (size_t)(end - p); }
    int u8() { if (p >= end) { bad = true; return 0; } return *p++; }
    uint32_t num(int bytes) { uint32_t v = 0; while (bytes--) v = v << 8 | (uint32_t)u8(); return v; }
    uint32_t var() { uint32_t v = 0; for (int i = 0; i < 4; i++) { int b = u8(); v = v << 7 | (uint32_t)(b & 127); if (!(b & 128)) return v; } bad = true; return v; }
};

struct Open { bool on = false, held = false; double start = 0; int vel = 0; };

struct Channel {
    int program = 0, vol = -1, pan = 64;
    bool pedal = false;
    Open open[128];
    std::vector<Note> notes;
};

void put(QByteArray& b, uint32_t v, int bytes) { while (bytes--) b.append((char)(v >> (8 * bytes) & 255)); }
void putVar(QByteArray& b, uint32_t v) {
    char t[5]; int n = 0;
    do { t[n++] = (char)(v & 127); v >>= 7; } while (v);
    while (n--) b.append((char)(t[n] | (n ? 128 : 0)));
}
void chunk(QByteArray& out, const QByteArray& body) { out.append("MTrk"); put(out, (uint32_t)body.size(), 4); out.append(body); }
void meta(QByteArray& b, uint32_t delta, int type, const QByteArray& data) {
    putVar(b, delta); b.append((char)0xFF); b.append((char)type); putVar(b, (uint32_t)data.size()); b.append(data);
}
uint32_t ticks(double beat) { return (uint32_t)std::llround(std::min(1e6, std::max(0.0, beat)) * PPQ); }

const std::pair<const char*, int> PROGRAMS[] = {
    {"Grand Piano", 0}, {"Bright Piano", 1}, {"Felt Piano", 0}, {"Vintage Electric Piano", 4}, {"Bell Keys", 8}, {"Jazz Organ", 17},
    {"Rock Organ", 18}, {"Cathedral Organ", 19}, {"Nylon Guitar", 24}, {"Steel Acoustic", 25}, {"Clean Electric", 27},
    {"Overdriven Guitar", 29}, {"Finger Bass", 33}, {"Picked Bass", 34}, {"Deep Synth Bass", 38}, {"Sub Bass", 39},
    {"Pizzicato Strings", 45}, {"Harp", 46}, {"String Ensemble", 48}, {"Slow Strings", 49}, {"Brass Stack", 61}, {"Square Lead", 80},
    {"Classic Saw Lead", 81}, {"Super Saw", 81}, {"Acid Line", 87}, {"Pluck Synth", 84}, {"Warm Pad", 89}, {"Glass Pad", 92}};
}  // namespace

const char* patchForProgram(int p) {
    if (p < 0 || p > 127) return "Grand Piano";
    if (p < 8) return p == 1 ? "Bright Piano" : (p == 4 || p == 5 ? "Vintage Electric Piano" : (p >= 6 ? "Pluck Synth" : "Grand Piano"));
    if (p < 16) return "Bell Keys";
    if (p < 24) return p == 18 ? "Rock Organ" : (p == 19 ? "Cathedral Organ" : "Jazz Organ");
    if (p < 32) return p == 24 ? "Nylon Guitar" : (p == 25 ? "Steel Acoustic" : (p < 29 ? "Clean Electric" : "Overdriven Guitar"));
    if (p < 40) return p == 34 || p == 36 || p == 37 ? "Picked Bass" : (p == 38 ? "Deep Synth Bass" : (p == 39 ? "Sub Bass" : "Finger Bass"));
    if (p < 48) return p == 45 || p == 47 ? "Pizzicato Strings" : (p == 46 ? "Harp" : "String Ensemble");
    if (p < 56) return p == 49 ? "Slow Strings" : (p < 52 ? "String Ensemble" : "Warm Pad");
    if (p < 64) return "Brass Stack";
    if (p < 88) return p == 84 ? "Pluck Synth" : (p == 87 ? "Acid Line" : (p <= 80 ? "Square Lead" : "Classic Saw Lead"));
    if (p < 104) return p < 92 ? "Warm Pad" : "Glass Pad";
    return p < 112 ? "Nylon Guitar" : "Bell Keys";
}

bool readMidi(const QByteArray& data, MidiSong& song, QString* err) {
    auto fail = [&](const char* m) { if (err) *err = m; return false; };
    Reader r{(const uint8_t*)data.constData(), (const uint8_t*)data.constData() + data.size()};
    if (data.startsWith("RIFF") && data.size() > 20) r.p += 20;  // .rmi: a MIDI file inside a RIFF wrapper
    if (r.num(4) != 0x4D546864) return fail("This is not a MIDI file.");
    uint32_t hlen = r.num(4);
    r.num(2); int tracks = (int)r.num(2), div = (int)r.num(2);
    if (r.bad || hlen < 6 || hlen - 6 > r.left() || !div) return fail("The MIDI file is damaged.");
    r.p += hlen - 6;
    double perBeat = div;
    // Files timed in film frames have no beats: at 120 BPM two beats last one second.
    if (div & 0x8000) { int fps = 256 - (div >> 8), sub = div & 255; if (!sub) return fail("The MIDI file is damaged."); perBeat = (fps == 29 ? 29.97 : fps) * sub / 2; }

    struct Sig { double beat; int num, den; };
    std::vector<Sig> sigs;
    double tempoAt = 1e18; int tempos = 0;
    size_t total = 0;
    song = MidiSong();
    for (int t = 0; t < tracks && r.left() >= 8 && song.parts.size() < 256; ) {
        uint32_t id = r.num(4), len = r.num(4);
        len = (uint32_t)std::min<size_t>(len, r.left());  // only now is it known how much is left
        Reader e{r.p, r.p + len};
        r.p += len;
        if (id != 0x4D54726B) continue;  // unknown chunks are skipped
        t++;
        std::string name;
        std::map<int, Channel> chans;
        double tick = 0;
        int status = 0;
        auto close = [&](Channel& c, int pitch, double at) {
            Open& o = c.open[pitch];
            if (!o.on) return;
            o.on = o.held = false;
            Note n; n.start = o.start / perBeat; n.len = std::max(1.0 / 64, (at - o.start) / perBeat); n.pitch = pitch; n.vel = o.vel / 127.f;
            if (n.start < 1e5 && total < 1000000) { c.notes.push_back(n); total++; }
        };
        while (e.left() && !e.bad) {
            tick += e.var();
            int b = e.u8();
            if (b < 0x80) { if (status < 0x80) break; e.p--; } // running status: the previous command goes on
            else if (b < 0xF0) status = b;
            if (b >= 0xF0) {
                int type = b == 0xFF ? e.u8() : -1;
                uint32_t n = e.var();
                if (e.bad || n > e.left()) break;
                const uint8_t* d = e.p;
                e.p += n;
                if (type == 0x2F) break;
                if (type == 0x03 && name.empty()) name.assign((const char*)d, std::min<uint32_t>(n, 80));
                if (type == 0x06 && n && song.markers.size() < 1000) {
                    std::string s((const char*)d, std::min<uint32_t>(n, 200));
                    song.markers.push_back({tick / perBeat, QString::fromUtf8(s.c_str()).trimmed().toStdString()});
                }
                if (type == 0x51 && n >= 3) {
                    uint32_t us = (uint32_t)d[0] << 16 | (uint32_t)d[1] << 8 | d[2];
                    if (us) { tempos++; if (tick < tempoAt) { tempoAt = tick; song.tempo = std::min(300.0, std::max(30.0, 6e7 / us)); } }
                }
                if (type == 0x58 && n >= 2 && d[0] && d[0] <= 32 && d[1] <= 5) sigs.push_back({tick / perBeat, d[0], 1 << d[1]});
                continue;
            }
            Channel& c = chans[status & 15];
            int kind = status >> 4, x = e.u8() & 127, y = kind == 12 || kind == 13 ? 0 : e.u8() & 127;
            if (e.bad) break;
            if (kind == 9 && y) { close(c, x, tick); c.open[x].on = true; c.open[x].held = false; c.open[x].start = tick; c.open[x].vel = y; }
            else if (kind == 8 || kind == 9) { if (c.pedal) c.open[x].held = true; else close(c, x, tick); }
            else if (kind == 12) { if (c.notes.empty()) c.program = x; }
            else if (kind == 11 && x == 7) { if (c.vol < 0) c.vol = y; }
            else if (kind == 11 && x == 10) { if (c.notes.empty()) c.pan = y; }
            else if (kind == 11 && x == 64) {
                c.pedal = y >= 64;
                if (!c.pedal) for (int i = 0; i < 128; i++) if (c.open[i].held) close(c, i, tick);
            }
        }
        for (auto& [ch, c] : chans) {
            for (int i = 0; i < 128; i++) close(c, i, tick);
            if (c.notes.empty()) continue;
            MidiPart p;
            p.name = QString::fromUtf8(name.c_str(), (qsizetype)name.size()).trimmed().toStdString();
            p.channel = ch; p.program = c.program; p.vol = c.vol < 0 ? -1.f : c.vol / 127.f; p.pan = std::max(-1.f, (c.pan - 64) / 63.f);
            std::stable_sort(c.notes.begin(), c.notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
            p.notes = std::move(c.notes);
            song.parts.push_back(std::move(p));
        }
    }
    song.tempoChanges = tempos > 1;
    std::stable_sort(sigs.begin(), sigs.end(), [](const Sig& a, const Sig& b) { return a.beat < b.beat; });
    Project m;
    for (const Sig& s : sigs) if (s.beat < 1e5 && m.sigs.size() < 1000) m.setSig(m.barAt(s.beat + 0.01), s.num, s.den);
    song.sigs = m.sigs;
    std::stable_sort(song.markers.begin(), song.markers.end(), [](const Marker& a, const Marker& b) { return a.beat < b.beat; });
    if (song.parts.empty()) return fail("The MIDI file contains no notes.");
    return true;
}

QByteArray writeMidi(const Project& pr) {
    QByteArray body, head;
    int tracks = 1;
    uint32_t us = (uint32_t)std::llround(6e7 / pr.tempo), at = 0;
    QByteArray tempo; put(tempo, us, 3);
    meta(head, 0, 0x51, tempo);
    size_t mark = 0;
    auto marks = [&](double before) {
        for (; mark < pr.markers.size() && pr.markers[mark].beat < before; mark++) {
            uint32_t t = std::max(at, ticks(pr.markers[mark].beat));
            meta(head, t - at, 0x06, QByteArray::fromStdString(pr.markers[mark].name));
            at = t;
        }
    };
    for (size_t i = 0; i < pr.sigs.size(); i++) {
        marks(pr.sigStart((int)i));
        int pow = 0; while ((1 << pow) < pr.sigs[i].den) pow++;
        uint32_t t = ticks(pr.sigStart((int)i));
        QByteArray d; d.append((char)pr.sigs[i].num); d.append((char)pow); d.append((char)24); d.append((char)8);
        meta(head, t - at, 0x58, d);
        at = t;
    }
    marks(1e18);
    meta(head, 0, 0x2F, QByteArray());
    int next = 0;
    for (auto& tp : pr.tracks) {
        const Track& t = *tp;
        if (t.type != Track::Midi) continue;
        struct Ev { uint32_t at; bool on; int pitch, vel; };
        std::vector<Ev> evs;
        for (const Clip& c : t.clips) {
            double cl = std::max(0.25, c.contentLen);
            for (int k = 0; k * cl < c.len - 1e-9; k++)
                for (const Note& n : c.notes) {
                    double s = k * cl + n.start;
                    if (n.start < 0 || n.start >= cl || s >= c.len) continue;
                    uint32_t a = ticks(c.start + s), b = std::max(a + 1, ticks(c.start + std::min(s + n.len, c.len)));
                    evs.push_back({a, true, n.pitch, std::max(1, std::min(127, (int)std::lround(n.vel * 127)))});
                    evs.push_back({b, false, n.pitch, 0});
                }
        }
        if (evs.empty()) continue;
        std::stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.at != b.at ? a.at < b.at : a.on < b.on; });
        bool drums = t.inst && t.inst->type == "drums";
        int ch = drums ? 9 : next;
        if (!drums) { next = (next + 1) % 16; if (next == 9) next = 10; }
        QByteArray b;
        meta(b, 0, 0x03, QByteArray::fromStdString(t.name));
        int program = 0;
        for (auto& p : PROGRAMS) if (t.patch == p.first) program = p.second;
        auto cmd = [&](uint32_t delta, int status, int x, int y) { putVar(b, delta); b.append((char)(status | ch)); b.append((char)x); if (y >= 0) b.append((char)y); };
        if (!drums) cmd(0, 0xC0, program, -1);
        cmd(0, 0xB0, 7, std::min(127, (int)std::lround(t.vol * 127)));
        cmd(0, 0xB0, 10, std::max(0, std::min(127, 64 + (int)std::lround(t.pan * 63))));
        uint32_t last = 0;
        for (const Ev& e : evs) { cmd(e.at - last, e.on ? 0x90 : 0x80, e.pitch, e.vel); last = e.at; }
        meta(b, 0, 0x2F, QByteArray());
        chunk(body, b);
        tracks++;
    }
    QByteArray out("MThd");
    put(out, 6, 4); put(out, 1, 2); put(out, (uint32_t)tracks, 2); put(out, PPQ, 2);
    chunk(out, head);
    return out + body;
}
