#include "engine.h"
#include "dsp.h"
#include <alsa/asoundlib.h>
#include <cmath>
#include <cstring>
#include <ctime>
#include <map>
#include <portaudio.h>
#include <sndfile.h>
#include <unistd.h>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif

// ---------------------------------------------------------------------------------------
// Audio files
// ---------------------------------------------------------------------------------------
void AudioData::buildPeaks() {
    size_t nb = (frames() + PEAK - 1) / PEAK;
    pmin.assign(nb, 0.f); pmax.assign(nb, 0.f);
    for (size_t b = 0; b < nb; b++) {
        float mn = 0, mx = 0;
        size_t e = std::min(frames(), (b + 1) * PEAK);
        for (size_t i = b * PEAK; i < e; i++) {
            float s = (L[i] + R[i]) * 0.5f;
            mn = std::min(mn, s); mx = std::max(mx, s);
        }
        pmin[b] = mn; pmax[b] = mx;
    }
}

std::shared_ptr<AudioData> loadAudio(const std::string& path, int sr, std::string* err) {
    static std::map<std::string, std::weak_ptr<AudioData>> cache;
    static std::mutex cm;
    {
        std::lock_guard<std::mutex> lk(cm);
        auto it = cache.find(path);
        if (it != cache.end()) if (auto sp = it->second.lock()) return sp;
    }
    SF_INFO info; std::memset(&info, 0, sizeof(info));
    SNDFILE* f = sf_open(path.c_str(), SFM_READ, &info);
    if (!f) { if (err) *err = sf_strerror(nullptr); return nullptr; }
    if (info.frames <= 0 || info.channels <= 0 || info.frames > (sf_count_t)info.samplerate * 3600) {
        sf_close(f); if (err) *err = "Unsupported or empty audio file"; return nullptr;
    }
    std::vector<float> raw((size_t)info.frames * info.channels);
    sf_count_t got = sf_readf_float(f, raw.data(), info.frames);
    sf_close(f);
#ifdef TONEWRIGHT_RUST
    if (useRustMedia()) {
        auto d = convertAudio(raw, (size_t)got, info.channels, info.samplerate, sr);
        d->path = path;
        std::lock_guard<std::mutex> lk(cm);
        cache[path] = d;
        return d;
    }
#endif
    int ch = info.channels;
    std::vector<float> l((size_t)got), r((size_t)got);
    for (sf_count_t i = 0; i < got; i++) { l[i] = raw[i * ch]; r[i] = ch > 1 ? raw[i * ch + 1] : raw[i * ch]; }
    auto d = std::make_shared<AudioData>();
    d->path = path;
    if (info.samplerate == sr) { d->L = std::move(l); d->R = std::move(r); }
    else {  // cubic resample to the engine rate
        double ratio = (double)info.samplerate / sr;
        size_t n = (size_t)(got / ratio);
        d->L.resize(n); d->R.resize(n);
        auto at = [&](const std::vector<float>& v, long i) { return i < 0 || i >= (long)v.size() ? 0.f : v[i]; };
        for (size_t i = 0; i < n; i++) {
            double x = i * ratio; long i0 = (long)x; float t = (float)(x - i0);
            for (int c = 0; c < 2; c++) {
                const std::vector<float>& v = c ? r : l;
                float a = at(v, i0 - 1), b = at(v, i0), cc = at(v, i0 + 1), dd = at(v, i0 + 2);
                float y = b + 0.5f * t * (cc - a + t * (2 * a - 5 * b + 4 * cc - dd + t * (3 * (b - cc) + dd - a)));
                (c ? d->R : d->L)[i] = y;
            }
        }
    }
    d->buildPeaks();
    std::lock_guard<std::mutex> lk(cm);
    cache[path] = d;
    return d;
}

bool useRustMedia() {
#ifdef TONEWRIGHT_RUST
    const char* v = getenv("TONEWRIGHT_MEDIA");
    return !(v && !strcmp(v, "cpp"));
#else
    return false;
#endif
}

SNDFILE* openAudioFile(const std::string& path, int sr, std::string* err) {
    SF_INFO info; std::memset(&info, 0, sizeof(info));
    info.samplerate = sr; info.channels = 2;
    auto ends = [&](const char* e) { size_t n = strlen(e); return path.size() >= n && strcasecmp(path.c_str() + path.size() - n, e) == 0; };
    if (ends(".flac")) info.format = SF_FORMAT_FLAC | SF_FORMAT_PCM_24;
    else if (ends(".ogg")) info.format = SF_FORMAT_OGG | SF_FORMAT_VORBIS;
    else info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_24;
    SNDFILE* f = sf_open(path.c_str(), SFM_WRITE, &info);
    if (!f && err) *err = sf_strerror(nullptr);
    return f;
}

bool writeAudio(const std::string& path, const std::vector<float>& L, const std::vector<float>& R, int sr, std::string* err) {
    SNDFILE* f = openAudioFile(path, sr, err);
    if (!f) return false;
    std::vector<float> il(L.size() * 2);
    for (size_t i = 0; i < L.size(); i++) { il[i * 2] = L[i]; il[i * 2 + 1] = R[i]; }
    sf_count_t w = sf_writef_float(f, il.data(), (sf_count_t)L.size());
    sf_close(f);
    if (w != (sf_count_t)L.size()) { if (err) *err = "Short write"; return false; }
    return true;
}

// ---------------------------------------------------------------------------------------
// Project model
// ---------------------------------------------------------------------------------------
void Clip::fades(double& in, double& out) const {
    in = std::max(0.0, fadeIn); out = std::max(0.0, fadeOut);
    if (in + out > len) { double k = len / (in + out); in *= k; out *= k; }
}

bool Track::split(size_t i, double at, double spb) {
    if (i >= clips.size()) return false;
    Clip& c = clips[i];
    double cut = at - c.start;
    if (cut < 0.01 || cut > c.len - 0.01) return false;
    Clip right = c;
    if (c.isAudio()) {
        right.audioOffset += cut * spb;
        for (Take& k : right.takes) k.audioOffset += cut * spb;
        right.fadeIn = c.fadeOut = 0;
        c.fadeIn = std::min(c.fadeIn, cut); right.fadeOut = std::min(right.fadeOut, c.len - cut);
    } else {
        // flatten any looping so both halves keep exactly what was heard
        double cl = std::max(0.25, c.contentLen);
        int reps = (int)std::ceil(c.len / cl - 1e-9);
        auto divide = [&](std::vector<Note>& left, std::vector<Note>& rest) {
            std::vector<Note> l, r;
            for (int k = 0; k < reps; k++)
                for (Note n : left) {
                    if (n.start >= cl || (n.start += k * cl) >= c.len) continue;
                    n.sel = false;
                    if (n.start < cut) { n.len = std::min(n.len, cut - n.start); l.push_back(n); }
                    else { n.start -= cut; r.push_back(n); }
                }
            left = std::move(l); rest = std::move(r);
        };
        divide(c.notes, right.notes);
        for (size_t k = 0; k < c.takes.size(); k++) divide(c.takes[k].notes, right.takes[k].notes);
    }
    right.start = at; right.len = right.contentLen = c.len - cut;
    c.len = c.contentLen = cut;
    clips.push_back(std::move(right));
    return true;
}

void Track::clear(double from, double to, double spb) {
    for (size_t i = 0; i < clips.size(); i++) {
        if (clips[i].start >= to || clips[i].start + clips[i].len <= from) continue;
        split(i, from, spb) || split(i, to, spb);  // the new halves are looked at later in this loop
    }
    for (size_t i = clips.size(); i-- > 0;) {
        double a = clips[i].start, b = a + clips[i].len;
        if (a > from - 0.011 && b < to + 0.011) clips.erase(clips.begin() + (long)i);
    }
}

// Two regions that play one recording without a break, as after a split.
static bool continues(const Clip& a, const Clip& b, double spb) {
    return a.audio && a.audio == b.audio && a.stretch == b.stretch && a.pitch == b.pitch && a.reversed == b.reversed && a.gain == b.gain && std::fabs(a.start + a.len - b.start) < 1e-6 &&
           std::fabs(a.audioOffset + a.len * spb - b.audioOffset) < 1e-5;
}

void Track::findJoins(double spb) {
    if (type != Audio) return;
    for (Clip& c : clips) c.joinL = c.joinR = false;
    for (Clip& a : clips) for (Clip& b : clips) if (&a != &b && a.fadeOut <= 0 && b.fadeIn <= 0 && continues(a, b, spb)) a.joinR = b.joinL = true;
}

int Track::crossfade(size_t i, double spb, double sr) {
    auto join = [&](Clip& a, Clip& b) {
        if (continues(a, b, spb)) return false;
        double over = a.start + a.len - b.start;
        if (over < 1e-6) {  // they only touch: let each run on for up to 20 ms, if there is sound left
            double want = 0.02 / spb, before = std::max(0.0, std::min({want, b.audioOffset / spb, b.start}));
            double after = std::max(0.0, std::min(want, ((double)a.audio->frames() * a.stretch / sr - a.audioOffset) / spb - a.len));
            b.start -= before; b.len = b.contentLen = b.len + before; b.audioOffset -= before * spb;
            for (Take& k : b.takes) k.audioOffset -= before * spb;
            a.len = a.contentLen = a.len + after;
            over = before + after;
        }
        if (over < 1e-4) return false;
        a.fadeOut = b.fadeIn = std::min({over, a.len, b.len});
        return true;
    };
    if (i >= clips.size() || !clips[i].isAudio()) return 0;
    Clip& c = clips[i];
    double start = c.start, end = c.start + c.len;
    Clip *left = nullptr, *right = nullptr;
    for (Clip& o : clips) {
        if (&o == &c || !o.isAudio()) continue;
        double s = o.start, e = o.start + o.len;
        if (s < start && e > start - 1e-6 && e < end && (!left || e > left->start + left->len)) left = &o;
        if (e > end && s < end + 1e-6 && s > start && (!right || s < right->start)) right = &o;
    }
    return (left && join(*left, c)) + (right && join(c, *right));
}

void Clip::useTake(int i) {
    if (i == take || i < 0 || i >= (int)takes.size()) return;
    Take &old = takes[take], &now = takes[i];
    old.notes = std::move(notes); old.audio = audio; old.audioOffset = audioOffset;
    if (now.audio != audio) shaped.reset();
    notes = std::move(now.notes); audio = std::move(now.audio); audioOffset = now.audioOffset;
    now.notes.clear(); now.audio.reset();
    take = i;
}

void Clip::dropTake(int i) {
    if (takes.size() < 2 || i < 0 || i >= (int)takes.size()) return;
    if (i == take) useTake(i > 0 ? i - 1 : 1);
    takes.erase(takes.begin() + i);
    if (take > i) take--;
    if (takes.size() == 1) { takes.clear(); take = 0; }
}

float AutoLane::at(double beat) const {
    if (pts.empty()) return 0;
    if (beat <= pts.front().beat) return pts.front().v;
    if (beat >= pts.back().beat) return pts.back().v;
    auto b = std::upper_bound(pts.begin(), pts.end(), beat, [](double x, const AutoPoint& p) { return x < p.beat; });
    auto a = b - 1;
    double span = b->beat - a->beat;
    return span < 1e-9 ? b->v : a->v + (b->v - a->v) * (float)((beat - a->beat) / span);
}

void Align::set(int d) {
    d = std::max(0, std::min(d, 1 << 17));
    if (d == delay) return;
    delay = d; w = 0;
    l.assign((size_t)d, 0.f); r.assign((size_t)d, 0.f);
}

void Align::run(float* L, float* R, int n) {
    if (!delay) return;
    for (int i = 0; i < n; i++) {
        std::swap(L[i], l[w]); std::swap(R[i], r[w]);
        if (++w >= delay) w = 0;
    }
}

void Track::addEffect(std::unique_ptr<Effect> f) {
    int most = 0;
    for (auto& o : fx) most = std::max(most, o->id);
    if (f->id <= 0 || effect(f->id)) f->id = most + 1;
    fx.push_back(std::move(f));
}

Effect* Track::effect(int eid) const {
    for (auto& f : fx) if (f->id == eid) return f.get();
    return nullptr;
}

AutoLane* Track::lane(const std::string& target) {
    for (AutoLane& l : lanes) if (l.target == target) return &l;
    return nullptr;
}

Param* Track::autoParam(AutoLane& l) {
    size_t colon = l.target.find(':');
    if (colon == std::string::npos) return nullptr;
    Plugin* p = nullptr;
    if (l.target.compare(0, colon, "inst") == 0) p = inst.get();
    else if (l.target.compare(0, 2, "fx") == 0) p = effect(atoi(l.target.c_str() + 2));
    if (!p) return nullptr;
    const char* name = l.target.c_str() + colon + 1;
    if (l.hint >= (int)p->params.size() || p->params[l.hint].id != name) l.hint = std::max(0, p->find(name));
    return l.hint < (int)p->params.size() && p->params[l.hint].id == name ? &p->params[l.hint] : nullptr;
}

int Track::latency() const {
    int n = inst ? inst->latency() : 0;
    for (auto& f : fx) if (!f->bypass) n += f->latency();
    return n;
}

int Project::sigIndex(double beat) const {
    int i = 0; double b = 0;
    while (i + 1 < (int)sigs.size()) {
        b += (sigs[i + 1].bar - sigs[i].bar) * sigs[i].beats();
        if (beat < b - 1e-9) break;
        i++;
    }
    return i;
}

double Project::sigStart(int index) const {
    double b = 0;
    for (int i = 0; i < index; i++) b += (sigs[i + 1].bar - sigs[i].bar) * sigs[i].beats();
    return b;
}

int Project::barAt(double beat) const {
    int i = sigIndex(beat);
    return sigs[i].bar + (int)std::floor((beat - sigStart(i)) / sigs[i].beats() + 1e-9);
}

double Project::barStart(int bar) const {
    int i = 0;
    while (i + 1 < (int)sigs.size() && sigs[i + 1].bar <= bar) i++;
    return sigStart(i) + (bar - sigs[i].bar) * sigs[i].beats();
}

void Project::setSig(int bar, int num, int den) {
    bar = std::max(0, bar);
    for (size_t i = 0; i < sigs.size();) if (sigs[i].bar == bar && (bar > 0 || num > 0)) sigs.erase(sigs.begin() + i); else i++;
    if (num > 0) {
        TimeSig s; s.bar = bar; s.num = std::min(32, num); s.den = 4;
        for (int d = 1; d <= 32; d *= 2) if (d == den) s.den = d;
        sigs.insert(std::upper_bound(sigs.begin(), sigs.end(), s, [](const TimeSig& a, const TimeSig& b) { return a.bar < b.bar; }), s);
    }
    for (size_t i = 1; i < sigs.size();) if (sigs[i].num == sigs[i - 1].num && sigs[i].den == sigs[i - 1].den) sigs.erase(sigs.begin() + i); else i++;
}

Track* Project::byId(int id) const {
    if (id) for (auto& t : tracks) if (t && t->id == id) return t.get();
    return nullptr;
}

int Project::newId() const {
    int n = 0;
    for (auto& t : tracks) if (t) n = std::max(n, t->id);
    return n + 1;
}

// ---------------------------------------------------------------------------------------
// Engine
// ---------------------------------------------------------------------------------------
Engine::Engine() {
    limiter = makeEffect("limiter");
    limiter->prepare(sr);
    for (double& d : recOpen) d = -1;
    for (auto& row : noteMapped) for (auto& b : row) b.store(false);
    for (float& v : early) v = -1;
    mixL.resize(64); mixR.resize(64); bufL.resize(64); bufR.resize(64);
    loudness.prepare(sr);
}

Engine::~Engine() { stopMidi(); stopAudio(); }

static int paCb(const void* in, void* out, unsigned long n, const PaStreamCallbackTimeInfo*, PaStreamCallbackFlags, void* ud) {
    ((Engine*)ud)->audioCallback((const float*)in, (float*)out, (int)n);
    return paContinue;
}

bool Engine::startAudio() {
    if (Pa_Initialize() != paNoError) { audioStatus = "PortAudio failed to start"; return false; }
    paInit = true;
    PaStreamParameters op{}, ip{};
    op.device = Pa_GetDefaultOutputDevice();
    if (op.device == paNoDevice) { audioStatus = "No audio output device"; return false; }
    const PaDeviceInfo* od = Pa_GetDeviceInfo(op.device);
    op.channelCount = 2; op.sampleFormat = paFloat32; op.suggestedLatency = od->defaultLowOutputLatency;
    ip.device = Pa_GetDefaultInputDevice();
    PaStream* s = nullptr;
    PaError e = paInternalError;
    if (ip.device != paNoDevice) {
        const PaDeviceInfo* id = Pa_GetDeviceInfo(ip.device);
        ip.channelCount = std::min(2, id->maxInputChannels); ip.sampleFormat = paFloat32;
        ip.suggestedLatency = id->defaultLowInputLatency;
        if (ip.channelCount > 0) e = Pa_OpenStream(&s, &ip, &op, sr, 256, paNoFlag, paCb, this);
        if (e == paNoError) { inCh = ip.channelCount; hasInput = true; }
    }
    if (e != paNoError) {
        inCh = 0; hasInput = false;
        e = Pa_OpenStream(&s, nullptr, &op, sr, 256, paNoFlag, paCb, this);
    }
    if (e != paNoError) { audioStatus = std::string("Audio error: ") + Pa_GetErrorText(e); return false; }
    const PaStreamInfo* si = Pa_GetStreamInfo(s);
    ioLatency = si ? si->inputLatency + si->outputLatency : 0;
    stream = s;
    if ((e = Pa_StartStream(s)) != paNoError) { audioStatus = std::string("Audio error: ") + Pa_GetErrorText(e); return false; }
    char buf[256];
    snprintf(buf, sizeof(buf), "%s · %d Hz · %.0f ms%s", od->name, sr, (si ? si->outputLatency : 0) * 1000.0,
             hasInput ? " · input ready" : " · no input");
    audioStatus = buf;
    return true;
}

void Engine::stopAudio() {
    if (stream) { Pa_StopStream((PaStream*)stream); Pa_CloseStream((PaStream*)stream); stream = nullptr; }
    if (paInit) { Pa_Terminate(); paInit = false; }
}

void Engine::audioCallback(const float* in, float* out, int n) {
#if defined(__SSE__)
    _mm_setcsr(_mm_getcsr() | 0x8040);  // flush denormals
#endif
    if (offline.load()) { std::memset(out, 0, sizeof(float) * 2 * n); return; }
    std::lock_guard<std::mutex> lk(mtx);
    renderLocked(in, out, n);
}

void Engine::renderLocked(const float* in, float* out, int n) {
    int done = 0;
    while (done < n) {
        int k = std::min(64, n - done);
        if (preRoll > 0) k = (int)std::min<int64_t>(k, preRoll);  // recording starts exactly on the beat
        renderBlock(in ? in + (size_t)done * inCh : nullptr, k);
        for (int i = 0; i < k; i++) { out[(done + i) * 2] = mixL[i]; out[(done + i) * 2 + 1] = mixR[i]; }
        done += k;
    }
}

void Engine::releaseAll() {
    for (auto& t : proj.tracks) { if (t->inst) t->inst->allOff(); t->active.clear(); }
    for (bool& b : sustained) b = false;
}

SongPos Engine::songPos(double beat, bool play) const {
    SongPos p;
    int i = proj.sigIndex(beat);
    p.beat = beat; p.playing = play; p.bar = proj.barAt(beat); p.barBeat = proj.barStart(p.bar);
    p.num = proj.sigs[i].num; p.den = proj.sigs[i].den;
    return p;
}

void Engine::applyLanes(Track& t, double beat) {
    for (AutoLane& l : t.lanes) if (l.active()) if (Param* p = t.autoParam(l)) { p->a = p->fromNorm(l.at(beat)); p->automated = true; }
}

void Engine::faderGain(const Track& t, double beat, float& gl, float& gr) const {
    float vol = t.vol, pan = t.pan;
    for (const AutoLane& l : t.lanes) if (l.active()) { if (l.target == "vol") vol = l.at(beat); else if (l.target == "pan") pan = l.at(beat) * 2 - 1; }
    float g = vol * vol * 1.5f;
    gl = g * std::cos((pan + 1.f) * dsp::PI * 0.25f) * 1.414f; gr = g * std::sin((pan + 1.f) * dsp::PI * 0.25f) * 1.414f;
}

void Engine::scanSolo() {
    anySolo = busSolo = false;
    for (auto& t : proj.tracks) if (t) (t->type == Track::Bus ? busSolo : anySolo) |= t->solo;
}

// Volume and pan, moving smoothly across the block when automated. Returns the peaks for the meters.
static void applyFader(const float* L, const float* R, float* oL, float* oR, int n, float l0, float r0, float l1, float r1, Track& t) {
    float pl = 0, pr = 0;
    bool moving = l0 != l1 || r0 != r1;
    for (int i = 0; i < n; i++) {
        float x = moving ? (float)i / n : 0.f;
        float l = L[i] * (l0 + (l1 - l0) * x), r = R[i] * (r0 + (r1 - r0) * x);
        if (!(std::fabs(l) < 100.f)) l = 0;  // guard against runaway/NaN from a plugin
        if (!(std::fabs(r) < 100.f)) r = 0;
        pl = std::max(pl, std::fabs(l)); pr = std::max(pr, std::fabs(r));
        oL[i] = l; oR[i] = r;
    }
    t.peakL.store(std::max(t.peakL.load(std::memory_order_relaxed), pl), std::memory_order_relaxed);
    t.peakR.store(std::max(t.peakR.load(std::memory_order_relaxed), pr), std::memory_order_relaxed);
}

static const float SILENCE[64] = {0};

void Engine::renderTrack(Track& t, const float* in, int n, bool play, bool rec, double b0, double b1, Track* selT) {
    double bpsamp = bps();
    float* L = bufL.data(); float* R = bufR.data();
    std::fill(L, L + n, 0.f); std::fill(R, R + n, 0.f);
    SongPos where = songPos(b0, play);
    applyLanes(t, b0);
    if (t.type == Track::Midi && t.inst) {
        if (play) {
            for (const Clip& c : t.clips) {
                double cEnd = c.start + c.len;
                if (c.start >= b1 || cEnd <= b0 || c.isAudio()) continue;
                double cl = std::max(0.25, c.contentLen);
                long k0 = (long)std::floor((b0 - c.start) / cl), k1 = (long)std::floor((b1 - c.start) / cl);
                for (long k = std::max(0L, k0); k <= k1; k++) {
                    double base = c.start + k * cl;
                    for (const Note& nt : c.notes) {
                        if (nt.start >= cl || nt.start < 0) continue;
                        double s = base + nt.start;
                        if (s < b0 || s >= b1 || s >= cEnd) continue;
                        for (size_t a = 0; a < t.active.size();)
                            if (t.active[a].pitch == nt.pitch) { t.inst->noteOff(nt.pitch); t.active.erase(t.active.begin() + a); } else a++;
                        t.inst->noteOn(nt.pitch, nt.vel);
                        t.active.push_back({nt.pitch, std::min(s + nt.len, cEnd)});
                    }
                }
            }
            for (size_t a = 0; a < t.active.size();)
                if (t.active[a].end < b1) { t.inst->noteOff(t.active[a].pitch); t.active.erase(t.active.begin() + a); } else a++;
        }
        t.inst->tempo = proj.tempo; t.inst->pos = where;
        t.inst->render(L, R, n);
    } else if (t.type == Track::Audio) {
        if (play) {
            for (const Clip& c : t.clips) {
                if (!c.audio || c.start >= b1 || c.start + c.len <= b0) continue;
                const AudioData& snd = c.sound();
                int64_t clipStartF = (int64_t)std::llround(c.start / bpsamp);
                int64_t clipEndF = (int64_t)std::llround((c.start + c.len) / bpsamp);
                // rounded once from the exact distance, so that both halves of a split region agree on every frame
                int64_t off = (int64_t)std::floor(c.audioOffset * sr - c.start / bpsamp + 0.5 + 1e-6);
                double fi, fo; c.fades(fi, fo); fi /= bpsamp; fo /= bpsamp;
                int64_t total = (int64_t)snd.frames();
                const float* al = snd.L.data(); const float* ar = snd.R.data();
                for (int i = 0; i < n; i++) {
                    int64_t pf = posFrame + i;
                    if (pf < clipStartF || pf >= clipEndF) continue;
                    int64_t f = pf + off;
                    if (f < 0 || f >= total) continue;
                    float g = c.gain;
                    int64_t a = pf - clipStartF, z = clipEndF - 1 - pf;
                    if (a < fi) g *= (float)std::sin(M_PI / 2 * a / fi);  // two of these crossing keep the loudness even
                    else if (a < 96 && !c.joinL) g *= a / 96.f;           // no click where a region starts or ends
                    if (z < fo) g *= (float)std::sin(M_PI / 2 * z / fo);
                    else if (z < 96 && !c.joinR) g *= z / 96.f;
                    L[i] += al[f] * g; R[i] += ar[f] * g;
                }
            }
        }
        if (rec && recAudio && &t == selT && in && inCh > 0 && recL.size() < (size_t)sr * 1800) {
            for (int i = 0; i < n; i++) {
                recL.push_back(in[i * inCh]);
                recR.push_back(inCh > 1 ? in[i * inCh + 1] : in[i * inCh]);
            }
        }
    }
    for (auto& fx : t.fx) {
        fx->tempo = proj.tempo; fx->pos = where;
        if (fx->key) { Track* k = proj.byId(fx->key); fx->keyL = k ? k->tapL : SILENCE; fx->keyR = k ? k->tapR : SILENCE; }
        else fx->keyL = fx->keyR = nullptr;
        if (!fx->bypass) fx->process(L, R, n);
    }
    t.align.run(L, R, n);
    std::memcpy(t.tapL, L, sizeof(float) * n); std::memcpy(t.tapR, R, sizeof(float) * n);
    float l0 = 0, r0 = 0, l1 = 0, r1 = 0;
    if (!t.mute && (!anySolo || t.solo)) { faderGain(t, b0, l0, r0); faderGain(t, b1, l1, r1); }
    applyFader(L, R, t.outL, t.outR, n, l0, r0, l1, r1, t);
}

// Renders every instrument and audio track. A track that another one listens to (sidechain) goes first.
void Engine::renderTracks(const float* in, int n, bool play, bool rec, double b0, double b1, Track* selT) {
    order.clear();
    for (auto& t : proj.tracks) if (t) t->visited = false;
    struct Visit {
        Engine& e;
        void operator()(Track* t) {
            if (t->visited || t->type == Track::Bus) return;
            t->visited = true;
            for (auto& f : t->fx) if (f->key) if (Track* k = e.proj.byId(f->key)) (*this)(k);
            e.order.push_back(t);
        }
    } visit{*this};
    for (auto& t : proj.tracks) if (t) visit(t.get());
    for (Track* t : order) renderTrack(*t, in, n, play, rec, b0, b1, selT);
}

// Adds up the tracks, feeds the shared effects and leaves the song (before master volume) in mixL and mixR.
void Engine::mixDown(const std::vector<MixIn>& in, int n, double b0, double b1) {
    float* M[2] = {mixL.data(), mixR.data()};
    for (float* m : M) std::fill(m, m + n, 0.f);
    for (auto& t : proj.tracks) if (t && t->type == Track::Bus) { std::fill(t->outL, t->outL + n, 0.f); std::fill(t->outR, t->outR + n, 0.f); }
    for (const MixIn& m : in) {
        const Track& t = *m.t;
        Track* group = t.out ? proj.byId(t.out) : nullptr;
        if (group && group->type == Track::Bus) for (int i = 0; i < n; i++) { group->outL[i] += m.l[i]; group->outR[i] += m.r[i]; }
        else if (!busSolo || t.solo) for (int i = 0; i < n; i++) { M[0][i] += m.l[i]; M[1][i] += m.r[i]; }
        for (const Send& s : t.sends) {
            Track* bus = proj.byId(s.bus);
            if (!bus || bus->type != Track::Bus) continue;
            float v0 = s.level, v1 = s.level;
            for (const AutoLane& l : t.lanes)
                if (l.active() && !l.target.compare(0, 5, "send:") && atoi(l.target.c_str() + 5) == s.bus) { v0 = l.at(b0); v1 = l.at(b1); }
            if (v0 <= 0 && v1 <= 0) continue;
            v0 *= v0; v1 *= v1;
            for (int i = 0; i < n; i++) { float g = v0 + (v1 - v0) * i / n; bus->outL[i] += m.l[i] * g; bus->outR[i] += m.r[i] * g; }
        }
    }
    dry.run(M[0], M[1], n);
    for (auto& tp : proj.tracks) {
        if (!tp || tp->type != Track::Bus) continue;
        Track& t = *tp;
        float* L = bufL.data(); float* R = bufR.data();
        std::memcpy(L, t.outL, sizeof(float) * n); std::memcpy(R, t.outR, sizeof(float) * n);
        SongPos where = songPos(b0, playing.load());
        applyLanes(t, b0);
        for (auto& fx : t.fx) {
            fx->tempo = proj.tempo; fx->pos = where; fx->keyL = fx->keyR = nullptr;
            if (fx->key) {
                fx->keyL = fx->keyR = SILENCE;
                for (const MixIn& m : in) if (m.t->id == fx->key && m.kl) { fx->keyL = m.kl; fx->keyR = m.kr; }
            }
            if (!fx->bypass) fx->process(L, R, n);
        }
        t.align.run(L, R, n);
        float l0 = 0, r0 = 0, l1 = 0, r1 = 0;
        if (!t.mute && (!busSolo || t.solo)) { faderGain(t, b0, l0, r0); faderGain(t, b1, l1, r1); }
        applyFader(L, R, t.outL, t.outR, n, l0, r0, l1, r1, t);
        for (int i = 0; i < n; i++) { M[0][i] += t.outL[i]; M[1][i] += t.outR[i]; }
    }
}

void Engine::updateRouting() {
    int tracks = 0, buses = 0;
    for (auto& t : proj.tracks) if (t) { int& m = t->type == Track::Bus ? buses : tracks; m = std::max(m, t->latency()); }
    for (auto& t : proj.tracks) if (t) t->align.set((t->type == Track::Bus ? buses : tracks) - t->latency());
    dry.set(buses);
    songDelay = tracks + buses;
    for (auto& t : proj.tracks) if (t) {
        if (t->inst) for (Param& p : t->inst->params) p.automated = false;
        for (auto& f : t->fx) for (Param& p : f->params) p.automated = false;
        applyLanes(*t, posFrame * bps());
    }
    for (auto& t : proj.tracks) if (t) t->findJoins(60.0 / proj.tempo);
    order.reserve(proj.tracks.size() + 8); mixIn.reserve(proj.tracks.size() + 8);
}

// Metronome: a high click on the first beat of a bar. `from` is where the bars start counting.
void Engine::click(double from, double b0, double b1, const TimeSig& sig, int rate) {
    int sub = std::max(1, rate);
    double step = 4.0 / sig.den / sub, k = std::ceil((b0 - from) / step - 1e-9);
    if (from + k * step >= b1 - 1e-12) return;
    long tick = (long)(std::llround(k) % (sig.num * sub)), beat = tick / sub;
    if ((rate < 0 && tick) || (rate == 0 && beat % 2)) return;
    bool compound = sig.den >= 8 && sig.num % 3 == 0 && sig.num > 3;  // 6/8, 9/8, 12/8 are felt in groups of three
    const Metronome& m = proj.click;
    clickEnv = 1; clickPh = 0;
    clickFreq = !m.accent ? 1050.f : (beat == 0 ? 1600.f : (compound && beat % 3 == 0 ? 1300.f : 1050.f));
    if (tick % sub) { clickEnv = 0.5f; clickFreq = 850.f; }  // between the beats
    if (m.sound == 2) clickFreq *= 0.5f;
    clickDecay = m.sound == 1 ? 0.995f : 0.9985f;
}

void Engine::setPractice(bool on) {
    std::lock_guard<std::mutex> lk(mtx);
    practiceBeat = 0;
    practiceBpm.store(proj.click.tempo > 0 ? proj.click.tempo : proj.tempo);
    practice.store(on);
}

void Engine::stemBlock(int n) {
    double b0 = posFrame * bps();
    renderTracks(nullptr, n, true, false, b0, b0 + n * bps(), nullptr);
    posFrame += n;
}

bool Engine::copyRecording(size_t from, std::vector<float>& L, std::vector<float>& R) {
    std::lock_guard<std::mutex> lk(mtx);
    if (!recording.load() || !recAudio || from > recL.size()) return false;
    L.assign(recL.begin() + (long)from, recL.end()); R.assign(recR.begin() + (long)from, recR.end());
    return true;
}

std::vector<Note> Engine::copyRecordedNotes() {
    std::lock_guard<std::mutex> lk(mtx);
    std::vector<Note> out;
    if (!recording.load() || recAudio) return out;
    for (auto& p : recPasses) if (!p.empty()) out = p;  // the latest finished pass, unless this one has notes already
    if (!recNotes.empty()) out = recNotes;
    double now = posFrame * bps();
    for (int p = 0; p < 128; p++) if (recOpen[p] >= 0) out.push_back({recOpen[p], std::max(0.05, now - recOpen[p]), p, recVel[p]});
    return out;
}

void Engine::renderBlock(const float* in, int n) {
    bool counting = preRoll > 0 && playing.load();
    bool play = playing.load() && !counting;
    bool rec = recording.load() && play;
    double bpsamp = bps();
    if (play && proj.loopOn && !(rec && punching) && proj.loopEnd > proj.loopStart + 0.01 && !offline.load()) {
        if (posFrame * bpsamp >= proj.loopEnd - 1e-9) {
            if (rec && recAudio) recWraps.push_back(recL.size());
            // close notes being recorded at the loop end
            for (int p = 0; p < 128; p++) if (recOpen[p] >= 0) {
                recNotes.push_back({recOpen[p], std::max(0.05, proj.loopEnd - recOpen[p]), p, recVel[p]});
                recOpen[p] = proj.loopStart;
            }
            if (rec && !recAudio && takesMode) { recPasses.push_back(std::move(recNotes)); recNotes.clear(); }
            posFrame = (int64_t)std::llround(proj.loopStart / bpsamp);
            releaseAll();
        }
    }
    double b0 = posFrame * bpsamp, b1 = b0 + n * bpsamp;
    int sel = selTrack.load();
    Track* selT = sel >= 0 && sel < (int)proj.tracks.size() ? proj.tracks[sel].get() : nullptr;

    auto recClose = [&](int pitch) {
        early[pitch] = -1;
        if (rec && !recAudio && recOpen[pitch] >= 0) {
            recNotes.push_back({recOpen[pitch], std::max(0.05, b0 - recOpen[pitch]), pitch, recVel[pitch]});
            recOpen[pitch] = -1;
        }
    };
    for (const LiveEv& ev : liveQ) {
        if (ev.kind == 2) { liveBend = ev.vel; continue; }
        if (ev.kind == 1) {
            sustainDown = ev.on;
            if (!sustainDown)
                for (int p = 0; p < 128; p++) if (sustained[p]) {
                    sustained[p] = false;
                    if (selT && selT->inst) selT->inst->noteOff(p);
                    recClose(p);
                }
            continue;
        }
        bool toSel = ev.track < 0 || ev.track == sel;
        Track* tgt = ev.track < 0 ? selT : (ev.track < (int)proj.tracks.size() ? proj.tracks[ev.track].get() : nullptr);
        if (ev.track >= 0 && tgt) {
            tgt->liveKeys = std::max(0, tgt->liveKeys + (ev.on ? 1 : -1));
            tgt->liveLeft = 2 * (int64_t)sr;
        }
        if (!ev.on && toSel && sustainDown) { sustained[ev.pitch] = true; continue; }  // pedal holds the note
        if (ev.on && toSel) {
            if (sustained[ev.pitch]) { sustained[ev.pitch] = false; if (tgt && tgt->inst) tgt->inst->noteOff(ev.pitch); recClose(ev.pitch); }
        }
        if (tgt && tgt->inst) { if (ev.on) tgt->inst->noteOn(ev.pitch, ev.vel); else tgt->inst->noteOff(ev.pitch); }
        // a key pressed just ahead of the first beat belongs to it
        if (counting && toSel) early[ev.pitch] = ev.on && preRoll * bpsamp < 0.3 ? ev.vel : -1;
        if (rec && !recAudio && toSel) {
            if (ev.on) { recOpen[ev.pitch] = b0; recVel[ev.pitch] = ev.vel; }
            else recClose(ev.pitch);
        }
    }
    liveQ.clear();
    // The joystick bends what is being played: the selected track and those played by pads, whatever their sound.
    // All others stay in tune, also a track that was left while the stick was pushed.
    for (auto& t : proj.tracks) if (t->inst) {
        bool live = t.get() == selT || t->liveKeys > 0 || t->liveLeft > 0;
        if (!t->liveKeys && t->liveLeft > 0 && liveBend == 0) t->liveLeft -= n;
        t->inst->bend = live && !offline.load() ? liveBend : 0;
    }

    scanSolo();
    renderTracks(in, n, play, rec, b0, b1, selT);
    mixIn.clear();
    for (auto& t : proj.tracks) if (t->type != Track::Bus) mixIn.push_back({t.get(), t->outL, t->outR, t->tapL, t->tapR});
    mixDown(mixIn, n, b0, b1);

    if (audTrack && audTrack->inst && !audTrack->clips.empty() && !offline.load()) {
        Track& t = *audTrack;
        const Clip& c = t.clips[0];
        float* L = bufL.data(); float* R = bufR.data();
        std::fill(L, L + n, 0.f); std::fill(R, R + n, 0.f);
        double a0 = audFrame * bpsamp, a1 = a0 + n * bpsamp, cl = std::max(0.25, c.contentLen);
        for (long k = (long)std::floor(a0 / cl); k <= (long)std::floor(a1 / cl); k++)
            for (const Note& nt : c.notes) {
                double s = k * cl + nt.start;
                if (nt.start >= cl || s < a0 || s >= a1) continue;
                for (size_t a = 0; a < t.active.size();)
                    if (t.active[a].pitch == nt.pitch) { t.inst->noteOff(nt.pitch); t.active.erase(t.active.begin() + a); } else a++;
                t.inst->noteOn(nt.pitch, nt.vel);
                t.active.push_back({nt.pitch, s + nt.len});
            }
        for (size_t a = 0; a < t.active.size();)
            if (t.active[a].end < a1) { t.inst->noteOff(t.active[a].pitch); t.active.erase(t.active.begin() + a); } else a++;
        t.inst->tempo = proj.tempo;
        t.inst->render(L, R, n);
        for (auto& fx : t.fx) { fx->tempo = proj.tempo; fx->process(L, R, n); }
        for (int i = 0; i < n; i++) { mixL[i] += L[i] * 0.9f; mixR[i] += R[i] * 0.9f; }
        audFrame += n;
    }

    if (counting) {
        const TimeSig& sig = proj.sigAt(recStart);
        double total = proj.countIn * sig.beats(), at = total - preRoll * bpsamp;
        click(0, at, at + n * bpsamp, sig, 1);
        countBeat.store((int)std::floor(at * sig.den / 4 + 1e-6) % sig.num + 1);
        preRoll -= n;
        if (preRoll <= 0) {
            countBeat.store(0);
            if (!recAudio) for (int p = 0; p < 128; p++) if (early[p] >= 0) { recOpen[p] = recStart; recVel[p] = early[p]; }
            for (float& v : early) v = -1;
        }
    } else if (play && proj.metronome && !offline.load()) {
        int si = proj.sigIndex(b0);
        double from = proj.sigStart(si), next = si + 1 < (int)proj.sigs.size() ? proj.sigStart(si + 1) : 1e18;
        click(from, b0, std::min(b1, next), proj.sigs[si], proj.click.rate);
        if (next < b1) click(next, next, b1, proj.sigs[si + 1], proj.click.rate);
    }
    if (practice.load() && !offline.load()) {
        const Metronome& m = proj.click;
        if (playing.load()) practiceBeat = 0;  // the song has its own click; practice starts over after it
        else {
            const TimeSig& sig = proj.sigAt(b0);
            double base = m.tempo > 0 ? m.tempo : proj.tempo, bars = std::floor(practiceBeat / sig.beats() + 1e-9);
            double bpm = std::min(400.0, base + m.rise * std::floor(bars / std::max(1, m.riseBars)));
            double to = practiceBeat + n * bpm / 60.0 / sr;
            click(0, practiceBeat, to, sig, m.rate);
            practiceBeat = to; practiceBpm.store(bpm);
        }
    }
    float mv = proj.masterVol * proj.masterVol * 1.5f;
    for (int i = 0; i < n; i++) {
        float ck = 0;
        if (clickEnv > 0.001f) {
            ck = std::sin(clickPh);
            if (proj.click.sound == 1) ck = ck * 0.8f + std::sin(clickPh * 2.7f) * 0.6f;
            ck *= clickEnv * 0.35f * proj.click.vol;
            clickPh += dsp::TAU * clickFreq / sr; clickEnv *= clickDecay;
        }
        mixL[i] = mixL[i] * mv + ck; mixR[i] = mixR[i] * mv + ck;
    }
    limiter->process(mixL.data(), mixR.data(), n);
    float pl = 0, pr = 0;
    for (int i = 0; i < n; i++) { pl = std::max(pl, std::fabs(mixL[i])); pr = std::max(pr, std::fabs(mixR[i])); }
    masterPeakL.store(std::max(masterPeakL.load(), pl)); masterPeakR.store(std::max(masterPeakR.load(), pr));
    if (!offline.load()) {
        if (play && !wasPlaying) loudness.reset();
        if (play) loudness.process(mixL.data(), mixR.data(), n);
        wasPlaying = play;
    }
    if (play) posFrame += n;
    posBeatsA.store(posFrame * bpsamp);
}

void Engine::setAudition(std::unique_ptr<Track> t) {
    {
        std::lock_guard<std::mutex> lk(mtx);
        audTrack.swap(t);
        audFrame = 0;
    }
    // the previous preview track (now in t) is destroyed here, outside the lock
}

void Engine::prepareTrack(Track& t) {
    if (t.inst) t.inst->prepare(sr);
    for (auto& f : t.fx) f->prepare(sr);
    std::fill(t.align.l.begin(), t.align.l.end(), 0.f); std::fill(t.align.r.begin(), t.align.r.end(), 0.f);
    t.active.clear();
}

void Engine::seek(double beats) {
    std::lock_guard<std::mutex> lk(mtx);
    posFrame = (int64_t)std::llround(std::max(0.0, beats) / bps());
    posBeatsA.store(posFrame * bps());
    releaseAll();
}

void Engine::play() { playing.store(true); }

void Engine::stop() {
    playing.store(false);
    std::lock_guard<std::mutex> lk(mtx);
    preRoll = 0; countBeat.store(0);
    releaseAll();
}

void Engine::retime(Clip& c, double ratio) {
    if (!c.isAudio()) return;
    if (c.followTempo) {  // keeps its place in the bars; Studio renders the new length
        c.stretch /= ratio; c.audioOffset /= ratio;
        for (Take& k : c.takes) k.audioOffset /= ratio;
    } else { c.len *= ratio; c.contentLen *= ratio; }
}

void Engine::setTempo(double bpm) {
    std::lock_guard<std::mutex> lk(mtx);
    bpm = std::min(300.0, std::max(30.0, bpm));
    double beats = posFrame * bps(), ratio = bpm / proj.tempo;
    for (auto& t : proj.tracks)
        for (Clip& c : t->clips) retime(c, ratio);
    proj.tempo = bpm;
    posFrame = (int64_t)std::llround(beats / bps());
}

double Engine::songEnd() {
    double e = 0;
    for (auto& t : proj.tracks) for (const Clip& c : t->clips) e = std::max(e, c.start + c.len);
    return e;
}

void Engine::liveNote(int pitch, float vel, bool on, int track) {
    if (pitch < 0 || pitch > 127) return;
    std::lock_guard<std::mutex> lk(mtx);
    if (liveQ.size() < 512) liveQ.push_back({pitch, vel, on, track, 0});
}

void Engine::liveControl(int kind, float value) {
    std::lock_guard<std::mutex> lk(mtx);
    if (liveQ.size() < 512) liveQ.push_back({0, value, value >= 0.5f, -1, kind});
}

bool Engine::startRecording() {
    std::lock_guard<std::mutex> lk(mtx);
    int sel = selTrack.load();
    if (sel < 0 || sel >= (int)proj.tracks.size()) return false;
    Track& t = *proj.tracks[sel];
    recAudio = t.type == Track::Audio;
    if (recAudio && !hasInput) return false;
    recNotes.clear(); recL.clear(); recR.clear(); liveQ.clear(); recPasses.clear(); recWraps.clear();
    for (float& v : early) v = -1;
    punching = proj.punch && proj.loopEnd > proj.loopStart + 0.01;
    bool cycle = !punching && proj.loopOn && proj.loopEnd > proj.loopStart + 0.01;
    takesMode = cycle && proj.cycleTakes != 2 && (proj.cycleTakes == 1 || !t.inst || t.inst->type != "drums");
    if (cycle) posFrame = (int64_t)std::llround(proj.loopStart / bps());
    bool lead = false;  // the song itself leads into the punch
    if (punching) {
        double from = proj.barStart(std::max(0, proj.barAt(proj.loopStart + 1e-6) - std::max(1, proj.countIn)));
        if (!playing.load() || posFrame * bps() >= proj.loopStart) { posFrame = (int64_t)std::llround(from / bps()); releaseAll(); }
        lead = posFrame * bps() < proj.loopStart - 1e-6;
    }
    if (recAudio) { recL.reserve((size_t)sr * 120); recR.reserve((size_t)sr * 120); }
    for (double& d : recOpen) d = -1;
    recStart = posFrame * bps();
    posBeatsA.store(recStart);
    preRoll = playing.load() || lead ? 0 : (int64_t)std::llround(proj.countIn * proj.sigAt(recStart).beats() / bps());
    countBeat.store(preRoll > 0 ? 1 : 0);
    recording.store(true);
    playing.store(true);
    return true;
}

int Engine::finishRecording(const std::string& recDir) {
    if (!recording.load()) return -1;
    playing.store(false);
    recording.store(false);
    std::lock_guard<std::mutex> lk(mtx);
    preRoll = 0; countBeat.store(0);
    releaseAll();
    int sel = selTrack.load();
    if (sel < 0 || sel >= (int)proj.tracks.size()) return -1;
    Track& t = *proj.tracks[sel];
    double now = posFrame * bps();
    auto takeName = [](size_t i) { return "Take " + std::to_string(i + 1); };
    if (!recAudio) {
        for (int p = 0; p < 128; p++) if (recOpen[p] >= 0) {
            recNotes.push_back({recOpen[p], std::max(0.05, now - recOpen[p]), p, recVel[p]});
            recOpen[p] = -1;
        }
        recPasses.push_back(std::move(recNotes));
        recNotes.clear();
        if (punching) {
            double in = proj.loopStart, out = std::min(proj.loopEnd, now);
            Clip c;
            for (Note n : recPasses.empty() ? std::vector<Note>() : recPasses.back()) {
                double end = std::min(out, n.start + n.len);
                if (n.start < in && n.start > in - 0.2 && end > in + 0.05) n.start = in;  // played a little early
                if (n.start < in || n.start >= out) continue;
                n.len = std::max(0.05, end - n.start); n.start -= in;
                c.notes.push_back(n);
            }
            recPasses.clear();
            if (c.notes.empty() || t.type != Track::Midi) return -1;
            c.name = t.name; c.start = in; c.len = c.contentLen = out - in;
            t.clear(in, out, 60.0 / proj.tempo);
            t.clips.push_back(std::move(c));
            return (int)t.clips.size() - 1;
        }
        std::vector<std::vector<Note>> passes;
        for (auto& p : recPasses) if (!p.empty()) passes.push_back(std::move(p));
        recPasses.clear();
        if (passes.empty() || t.type != Track::Midi) return -1;
        double mn = 1e18, mx = 0;
        for (auto& p : passes) for (const Note& n : p) { mn = std::min(mn, n.start); mx = std::max(mx, n.start + n.len); }
        Clip c;
        c.name = t.name;
        if (passes.size() > 1) { mn = proj.loopStart; mx = proj.loopEnd; }
        c.start = proj.barFloor(mn);
        c.len = c.contentLen = std::max(proj.sigAt(c.start).beats(), proj.barCeil(mx) - c.start);
        for (size_t i = 0; i < passes.size(); i++) {
            for (Note& n : passes[i]) n.start -= c.start;
            if (passes.size() > 1) { Take k; k.name = takeName(i); if (i + 1 < passes.size()) k.notes = std::move(passes[i]); c.takes.push_back(std::move(k)); }
        }
        c.notes = std::move(passes.back());
        c.take = std::max(0, (int)c.takes.size() - 1);
        t.clips.push_back(std::move(c));
        return (int)t.clips.size() - 1;
    }
    if (recL.size() < (size_t)sr / 10 || t.type != Track::Audio) return -1;
    if (punching && std::min(proj.loopEnd, now) - proj.loopStart < 0.05) { recL.clear(); recR.clear(); return -1; }  // stopped before it began
    auto d = std::make_shared<AudioData>();
    d->L = std::move(recL); d->R = std::move(recR);
    recL.clear(); recR.clear();
    char name[128]; time_t tt = time(nullptr); struct tm tmv; localtime_r(&tt, &tmv);
    strftime(name, sizeof(name), "take-%Y%m%d-%H%M%S", &tmv);
    for (int i = 1; i < 1000; i++) {  // never write over an earlier take
        d->path = recDir + "/" + name + (i > 1 ? "-" + std::to_string(i) : "") + ".wav";
        if (access(d->path.c_str(), F_OK) != 0) break;
    }
    writeAudio(d->path, d->L, d->R, sr);
    d->buildPeaks();
    if (punching) {
        double spb = 60.0 / proj.tempo;
        Clip c;
        c.audio = d; c.name = "Punch"; c.start = proj.loopStart;
        c.audioOffset = (proj.loopStart - recStart) * spb + ioLatency;
        c.len = c.contentLen = std::min(std::min(proj.loopEnd, now) - c.start, ((double)d->frames() / sr - c.audioOffset) / spb);
        if (c.len < 0.02) return -1;
        t.clear(c.start, c.start + c.len, spb);
        t.clips.push_back(std::move(c));
        t.crossfade(t.clips.size() - 1, spb, sr);
        return (int)t.clips.size() - 1;
    }
    double late = ioLatency * sr;  // what was played arrives this many frames after what was heard
    if (!recWraps.empty()) {
        std::vector<size_t> from{0};
        from.insert(from.end(), recWraps.begin(), recWraps.end());
        double pass = (proj.loopEnd - proj.loopStart) / bps(), last = d->frames() - (double)from.back() - late;
        if (last < pass * 0.25) from.pop_back();
        Clip c;
        c.name = "Recording"; c.start = proj.loopStart; c.len = c.contentLen = proj.loopEnd - proj.loopStart;
        c.audio = d;
        for (size_t i = 0; i < from.size(); i++) { Take k; k.name = takeName(i); k.audio = d; k.audioOffset = (from[i] + late) / sr; c.takes.push_back(std::move(k)); }
        c.take = (int)from.size() - 1;
        if (c.take > 0 && from.size() == recWraps.size() + 1 && last < pass * 0.98) c.take--;  // prefer the last complete pass
        c.audioOffset = c.takes[c.take].audioOffset; c.takes[c.take].audio.reset();
        if (c.takes.size() == 1) c.takes.clear();
        t.clips.push_back(std::move(c));
        return (int)t.clips.size() - 1;
    }
    double start = std::max(0.0, recStart - ioLatency * proj.tempo / 60.0);
    // Recording again from the same place adds a take to the earlier recording instead of a region on top of it.
    for (size_t i = 0; i < t.clips.size() && proj.cycleTakes != 2; i++) {
        Clip& c = t.clips[i];
        if (!c.audio || c.isShaped() || std::fabs(c.start - start) > 0.02 || c.audio->path.compare(0, recDir.size(), recDir) != 0) continue;
        if (c.takes.empty()) { Take k; k.name = takeName(0); c.takes.push_back(std::move(k)); c.take = 0; }
        Take k; k.name = takeName(c.takes.size()); k.audio = d;
        c.takes.push_back(std::move(k));
        c.useTake((int)c.takes.size() - 1);
        c.len = c.contentLen = std::max(c.len, d->frames() * bps());
        return (int)i;
    }
    Clip c;
    c.audio = d;
    c.start = start;
    c.len = c.contentLen = d->frames() * bps();
    c.name = "Recording";
    t.clips.push_back(std::move(c));
    return (int)t.clips.size() - 1;
}

void Engine::renderOffline(std::vector<float>& L, std::vector<float>& R, double tailSec) {
    offline.store(true);
    std::lock_guard<std::mutex> lk(mtx);
    int64_t savedPos = posFrame;
    updateRouting();
    for (auto& t : proj.tracks) prepareTrack(*t);
    limiter->reset();
    posFrame = 0; preRoll = 0;
    playing.store(true);
    int64_t total = (int64_t)(songEnd() / bps() + tailSec * sr), skip = songDelay;
    L.assign((size_t)total, 0.f); R.assign((size_t)total, 0.f);
    for (int64_t done = -skip; done < total;) {
        int n = (int)std::min<int64_t>(64, total - done);
        renderBlock(nullptr, n);
        for (int i = (int)std::max<int64_t>(0, -done); i < n; i++) { L[(size_t)(done + i)] = mixL[i]; R[(size_t)(done + i)] = mixR[i]; }
        if (tap) tap(n);
        done += n;
    }
    playing.store(false);
    releaseAll();
    for (auto& t : proj.tracks) prepareTrack(*t);
    posFrame = savedPos;
    posBeatsA.store(posFrame * bps());
    offline.store(false);
}

bool Engine::exportMix(const std::string& path, std::string* err) {
#ifdef TONEWRIGHT_RUST
    if (useRustMedia()) return exportFast(path, err);
#endif
    std::vector<float> L, R;
    renderOffline(L, R, 3.0);
    if (L.empty()) { if (err) *err = "The project is empty"; return false; }
    // trim the silent part of the tail
    size_t end = L.size();
    while (end > 1 && std::fabs(L[end - 1]) < 1e-4f && std::fabs(R[end - 1]) < 1e-4f) end--;
    end = std::min(L.size(), end + (size_t)sr / 4);
    L.resize(end); R.resize(end);
    Loudness m; m.prepare(sr); m.process(L.data(), R.data(), (int)end);
    exportLufs = m.integrated; exportPeak = m.truePeak;
    return writeAudio(path, L, R, sr, err);
}

// One name per track: "03 Warm Pad". Empty for tracks that are not exported.
std::vector<std::string> Engine::stemNames() const {
    bool solo = false, bSolo = false;
    for (auto& t : proj.tracks) (t->type == Track::Bus ? bSolo : solo) |= t->solo;
    std::vector<std::string> out;
    for (size_t i = 0; i < proj.tracks.size(); i++) {
        const Track& t = *proj.tracks[i];
        bool bus = t.type == Track::Bus, used = !t.clips.empty(), group = false;
        if (bus) for (auto& o : proj.tracks) {
            group |= o->out == t.id;
            for (const Send& s : o->sends) used |= s.bus == t.id && s.level > 0;
        }
        out.push_back("");
        if (t.mute || !(used || group) || (bus ? bSolo && !t.solo : solo && !t.solo)) continue;
        std::string n;
        for (char ch : t.name) n += (unsigned char)ch < 32 || strchr("/\\:*?\"<>|", ch) ? '-' : ch;
        while (n.size() > 80 || (!n.empty() && (n.back() & 0xC0) == 0x80 && n.size() > 77)) n.pop_back();
        char num[16]; snprintf(num, sizeof(num), "%02d ", (int)i + 1);
        out.back() = num + (n.empty() ? "Track" : n) + (group ? " (group)" : "");
    }
    return out;
}

SNDFILE* openStemFile(const std::string& path, int sr, std::string* err) {
    SNDFILE* f = nullptr;
    if (path.size() > 4 && path.substr(path.size() - 4) == ".wav") {  // single tracks may be louder than 0 dB; floating point keeps that
        SF_INFO info{}; info.samplerate = sr; info.channels = 2; info.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
        f = sf_open(path.c_str(), SFM_WRITE, &info);
        if (!f && err) *err = sf_strerror(nullptr);
        if (f) sf_command(f, SFC_SET_ADD_PEAK_CHUNK, nullptr, SF_FALSE);  // it holds the time of day: the same song would never give the same file twice
    } else f = openAudioFile(path, sr, err);
    if (f) sf_command(f, SFC_SET_CLIPPING, nullptr, SF_TRUE);
    return f;
}

bool Engine::exportStems(const std::string& dir, const std::string& ext, std::vector<std::string>* files, std::string* err) {
    std::vector<std::string> names;
    { std::lock_guard<std::mutex> lk(mtx); names = stemNames(); }
    bool any = false;
    for (std::string& n : names) if (!n.empty()) { any = true; n = dir + "/" + n + "." + ext; if (files) files->push_back(n); }
    if (!any) { if (err) *err = "There is no track to export"; return false; }
#ifdef TONEWRIGHT_RUST
    if (useRustMedia()) return exportFast("", err, &names);
#endif
    std::vector<SNDFILE*> out;
    bool ok = true;
    for (const std::string& n : names) { out.push_back(n.empty() ? nullptr : openStemFile(n, sr, err)); ok &= n.empty() || out.back(); }
    if (ok) {
        int64_t done = 0;
        float g = proj.masterVol * proj.masterVol * 1.5f, x[128];
        tap = [&](int n) {
            for (size_t t = 0; t < out.size(); t++) if (out[t]) {
                int k = 0;
                for (int i = 0; i < n; i++) if (done + i >= songDelay) { x[k * 2] = proj.tracks[t]->outL[i] * g; x[k * 2 + 1] = proj.tracks[t]->outR[i] * g; k++; }
                if (k && sf_writef_float(out[t], x, k) != k) ok = false;
            }
            done += n;
        };
        std::vector<float> L, R;
        renderOffline(L, R, 3.0);
        tap = nullptr;
        if (!ok && err) *err = "The files could not be written completely. Is the disk full?";
    }
    for (SNDFILE* f : out) if (f && sf_close(f) != 0) ok = false;
    return ok;
}

// ---------------------------------------------------------------------------------------
// ALSA sequencer MIDI input. Keyboards connect when they are plugged in, other programs only when the user says so.
// ---------------------------------------------------------------------------------------
std::vector<Engine::MidiSource> Engine::midiSources() {
    std::lock_guard<std::mutex> lk(midiMtx);
    std::vector<MidiSource> out;
    for (const MidiPort& p : midiPorts) {  // one entry for all ports of a device
        auto same = std::find_if(out.begin(), out.end(), [&](const MidiSource& s) { return s.name == p.src.name; });
        if (same == out.end()) out.push_back(p.src);
        else { same->keyboard |= p.src.keyboard; same->on |= p.src.on; }
    }
    return out;
}

void Engine::useMidiSource(const std::string& name, bool on) {
    { std::lock_guard<std::mutex> lk(midiMtx); midiChoice[name] = on; }
    midiAsked.store(true);  // the MIDI thread connects or disconnects it
}

std::vector<std::string> Engine::midiDevices() {
    std::vector<std::string> out;
    for (const MidiSource& s : midiSources()) if (s.on) out.push_back(s.name);
    return out;
}

std::string Engine::midiSummary() {
    if (!midiOk) return "MIDI unavailable";
    auto d = midiDevices();
    if (d.empty()) return "No MIDI keyboard";
    std::string s = "MIDI: ";
    for (size_t i = 0; i < d.size(); i++) s += (i ? ", " : "") + d[i];
    return s;
}

// Brings the list of sources up to date and connects what should be. Connections made or cut by hand, for example in a
// patchbay, stay as they are unless the user has just `asked` for a change here.
void Engine::scanMidi(bool asked) {
    snd_seq_t* s = (snd_seq_t*)seq;
    std::vector<MidiPort> before, now;
    std::map<std::string, bool> choice;
    { std::lock_guard<std::mutex> lk(midiMtx); before = midiPorts; choice = midiChoice; }
    const int me = snd_seq_client_id(s);
    std::set<std::pair<int, int>> linked;
    snd_seq_query_subscribe_t* q; snd_seq_query_subscribe_alloca(&q);
    snd_seq_addr_t in{(unsigned char)me, (unsigned char)midiPort};
    snd_seq_query_subscribe_set_root(q, &in);
    snd_seq_query_subscribe_set_type(q, SND_SEQ_QUERY_SUBS_WRITE);
    for (int i = 0;; i++) {
        snd_seq_query_subscribe_set_index(q, i);
        if (snd_seq_query_port_subscribers(s, q) < 0) break;
        const snd_seq_addr_t* a = snd_seq_query_subscribe_get_addr(q);
        linked.insert({a->client, a->port});
    }
    snd_seq_client_info_t* ci; snd_seq_port_info_t* pi;
    snd_seq_client_info_alloca(&ci); snd_seq_port_info_alloca(&pi);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(s, ci) >= 0) {
        int c = snd_seq_client_info_get_client(ci);
        if (c == me || c == SND_SEQ_CLIENT_SYSTEM) continue;
        bool ours = snd_seq_client_info_get_pid(ci) == getpid();  // the self-test's private keyboard
        snd_seq_port_info_set_client(pi, c); snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(s, pi) >= 0) {
            unsigned cap = snd_seq_port_info_get_capability(pi);
            if (!(cap & SND_SEQ_PORT_CAP_READ) || !(cap & SND_SEQ_PORT_CAP_SUBS_READ) || ((cap & SND_SEQ_PORT_CAP_NO_EXPORT) && !ours)) continue;
            MidiPort p;
            p.client = c; p.port = snd_seq_port_info_get_port(pi);
            p.src.name = snd_seq_client_info_get_name(ci);
            p.src.keyboard = snd_seq_port_info_get_type(pi) & SND_SEQ_PORT_TYPE_HARDWARE;  // USB, MIDI sockets and Bluetooth
            bool seen = false, on = linked.count({p.client, p.port});
            for (const MidiPort& b : before) seen |= b.client == p.client && b.port == p.port;
            p.src.on = on;
            if (!seen || asked) {
                auto want = choice.find(p.src.name);
                p.src.on = want != choice.end() ? want->second : p.src.keyboard || on;
                if (p.src.on && !on) p.src.on = snd_seq_connect_from(s, midiPort, p.client, p.port) >= 0;
                else if (!p.src.on && on) snd_seq_disconnect_from(s, midiPort, p.client, p.port);
            }
            now.push_back(p);
        }
    }
    { std::lock_guard<std::mutex> lk(midiMtx); midiPorts = now; }
    for (const MidiPort& b : before) {
        bool still = !b.src.on;
        for (const MidiPort& p : now) still |= p.client == b.client && p.src.on;
        if (!still) releaseMidi(b.client);
    }
}

// One message from a source; type, num and val as for onMidi.
float Engine::touched(float vel, int touch) {
    if (vel <= 0 || touch == AsPlayed) return vel;
    if (touch == Full) return 1;
    return std::min(1.f, 0.5f + 0.5f * std::pow(vel, 0.6f));  // soft and loud still differ, but soft is never faint
}

void Engine::midiMessage(int client, int type, int ch, int num, int val) {
    Held& h = midiHeld[client];
    if (type == 0) h.notes.insert({ch, num});
    else if (type == 1) h.notes.erase({ch, num});
    else if (type == 2 && num == 64) { if (val >= 64) h.pedals.insert(ch); else h.pedals.erase(ch); }
    else if (type == 3) { if (val != 8192) h.bends.insert(ch); else h.bends.erase(ch); }
    // note-offs always pass so a note can never hang when a mapping changes mid-press
    if (type <= 1 && !noteMapped[ch][num].load() && (type == 1 || !midiLearn.load())) {
        bool keys = false;
        if (type == 0) { std::lock_guard<std::mutex> lk(midiMtx); for (const MidiPort& p : midiPorts) keys |= p.client == client && p.src.keyboard; }
        liveNote(num, keys ? touched(val / 127.f, keyTouch.load()) : val / 127.f, type == 0);
    }
    if (type == 2 && num == 64) liveControl(1, val >= 64 ? 1.f : 0.f);
    if (onMidi) onMidi(type, ch, num, val);
    else if (type == 3) liveControl(2, 2.f * (val - 8192) / 8192.f);
}

// Something was unplugged or switched off: lets go of the keys, pedal and pitch wheel it was holding.
void Engine::releaseMidi(int client) {
    auto it = midiHeld.find(client);
    if (it == midiHeld.end()) return;
    const Held h = it->second;
    for (auto& n : h.notes) midiMessage(client, 1, n.first, n.second, 0);
    for (int ch : h.pedals) midiMessage(client, 2, ch, 64, 0);
    for (int ch : h.bends) midiMessage(client, 3, ch, 0, 8192);
    midiHeld.erase(client);
}

void Engine::startMidi() {
    snd_seq_t* s = nullptr;
    if (snd_seq_open(&s, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) { midiStatus = "MIDI unavailable"; return; }
    snd_seq_set_client_name(s, "Tonewright Studio");
    midiPort = snd_seq_create_simple_port(s, "MIDI In", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                          SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (midiPort < 0) { snd_seq_close(s); midiStatus = "MIDI unavailable"; return; }
    snd_seq_connect_from(s, midiPort, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);  // tells what comes and goes
    seq = s;
    scanMidi(true);
    midiOk = true;
    midiStatus = midiSummary();
    midiRun.store(true);
    midiThread = std::thread([this] {
        snd_seq_t* s = (snd_seq_t*)seq;
        int nfds = snd_seq_poll_descriptors_count(s, POLLIN);
        std::vector<pollfd> fds(nfds);
        while (midiRun.load()) {
            if (midiAsked.exchange(false)) scanMidi(true);
            snd_seq_poll_descriptors(s, fds.data(), nfds, POLLIN);
            if (poll(fds.data(), nfds, 200) <= 0) continue;
            snd_seq_event_t* ev = nullptr;
            while (snd_seq_event_input(s, &ev) >= 0 && ev) {
                const int from = ev->source.client;
                switch (ev->type) {
                case SND_SEQ_EVENT_NOTEON:
                case SND_SEQ_EVENT_NOTEOFF: {
                    int vel = ev->type == SND_SEQ_EVENT_NOTEON ? ev->data.note.velocity & 127 : 0;
                    midiMessage(from, vel > 0 ? 0 : 1, ev->data.note.channel & 15, ev->data.note.note & 127, vel);
                    break;
                }
                case SND_SEQ_EVENT_PITCHBEND:
                    midiMessage(from, 3, ev->data.control.channel & 15, 0, std::max(0, std::min(16383, ev->data.control.value + 8192)));
                    break;
                case SND_SEQ_EVENT_CONTROLLER:
                    midiMessage(from, 2, ev->data.control.channel & 15, ev->data.control.param & 127, ev->data.control.value & 127);
                    break;
                case SND_SEQ_EVENT_PORT_EXIT:
                case SND_SEQ_EVENT_CLIENT_EXIT: {
                    const int gone = ev->data.addr.client, port = ev->type == SND_SEQ_EVENT_PORT_EXIT ? ev->data.addr.port : -1;
                    {
                        std::lock_guard<std::mutex> lk(midiMtx);
                        for (size_t i = 0; i < midiPorts.size();)
                            if (midiPorts[i].client == gone && (port < 0 || midiPorts[i].port == port)) midiPorts.erase(midiPorts.begin() + (long)i); else i++;
                    }
                    releaseMidi(gone);
                    break;
                }
                case SND_SEQ_EVENT_PORT_START:
                case SND_SEQ_EVENT_PORT_CHANGE:
                case SND_SEQ_EVENT_CLIENT_CHANGE:
                case SND_SEQ_EVENT_PORT_SUBSCRIBED:
                case SND_SEQ_EVENT_PORT_UNSUBSCRIBED:
                    scanMidi(false);
                    break;
                default: break;
                }
            }
        }
    });
}

void Engine::stopMidi() {
    midiRun.store(false);
    if (midiThread.joinable()) midiThread.join();
    if (seq) { snd_seq_close((snd_seq_t*)seq); seq = nullptr; }
    std::lock_guard<std::mutex> lk(midiMtx);
    midiPorts.clear(); midiHeld.clear();
}
