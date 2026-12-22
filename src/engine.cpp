#include "engine.h"
#include "dsp.h"
#include <alsa/asoundlib.h>
#include <cmath>
#include <cstring>
#include <ctime>
#include <map>
#include <portaudio.h>
#include <sndfile.h>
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
// Engine
// ---------------------------------------------------------------------------------------
Engine::Engine() {
    limiter = makeEffect("limiter");
    limiter->prepare(sr);
    for (double& d : recOpen) d = -1;
    for (auto& row : noteMapped) for (auto& b : row) b.store(false);
    mixL.resize(64); mixR.resize(64); bufL.resize(64); bufR.resize(64);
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
        renderBlock(in ? in + (size_t)done * inCh : nullptr, k);
        for (int i = 0; i < k; i++) { out[(done + i) * 2] = mixL[i]; out[(done + i) * 2 + 1] = mixR[i]; }
        done += k;
    }
}

void Engine::releaseAll() {
    for (auto& t : proj.tracks) { if (t->inst) t->inst->allOff(); t->active.clear(); }
    for (bool& b : sustained) b = false;
}

void Engine::renderBlock(const float* in, int n) {
    bool play = playing.load();
    bool rec = recording.load() && play;
    double bpsamp = bps();
    if (play && proj.loopOn && proj.loopEnd > proj.loopStart + 0.01 && !(rec && recAudio) && !offline.load()) {
        if (posFrame * bpsamp >= proj.loopEnd - 1e-9) {
            // close notes being recorded at the loop end
            for (int p = 0; p < 128; p++) if (recOpen[p] >= 0) {
                recNotes.push_back({recOpen[p], std::max(0.05, proj.loopEnd - recOpen[p]), p, recVel[p]});
                recOpen[p] = proj.loopStart;
            }
            posFrame = (int64_t)std::llround(proj.loopStart / bpsamp);
            releaseAll();
        }
    }
    double b0 = posFrame * bpsamp, b1 = b0 + n * bpsamp;
    int sel = selTrack.load();
    Track* selT = sel >= 0 && sel < (int)proj.tracks.size() ? proj.tracks[sel].get() : nullptr;

    auto recClose = [&](int pitch) {
        if (rec && !recAudio && recOpen[pitch] >= 0) {
            recNotes.push_back({recOpen[pitch], std::max(0.05, b0 - recOpen[pitch]), pitch, recVel[pitch]});
            recOpen[pitch] = -1;
        }
    };
    for (const LiveEv& ev : liveQ) {
        if (ev.kind == 2) { if (selT && selT->inst) selT->inst->bend = ev.vel; continue; }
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
        if (!ev.on && toSel && sustainDown) { sustained[ev.pitch] = true; continue; }  // pedal holds the note
        if (ev.on && toSel) {
            if (sustained[ev.pitch]) { sustained[ev.pitch] = false; if (tgt && tgt->inst) tgt->inst->noteOff(ev.pitch); recClose(ev.pitch); }
        }
        if (tgt && tgt->inst) { if (ev.on) tgt->inst->noteOn(ev.pitch, ev.vel); else tgt->inst->noteOff(ev.pitch); }
        if (rec && !recAudio && toSel) {
            if (ev.on) { recOpen[ev.pitch] = b0; recVel[ev.pitch] = ev.vel; }
            else recClose(ev.pitch);
        }
    }
    liveQ.clear();

    bool anySolo = false;
    for (auto& t : proj.tracks) anySolo |= t->solo;
    std::fill(mixL.begin(), mixL.begin() + n, 0.f); std::fill(mixR.begin(), mixR.begin() + n, 0.f);

    for (auto& tp : proj.tracks) {
        Track& t = *tp;
        float* L = bufL.data(); float* R = bufR.data();
        std::fill(L, L + n, 0.f); std::fill(R, R + n, 0.f);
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
            t.inst->tempo = proj.tempo;
            t.inst->render(L, R, n);
        } else if (t.type == Track::Audio) {
            if (play) {
                for (const Clip& c : t.clips) {
                    if (!c.audio || c.start >= b1 || c.start + c.len <= b0) continue;
                    int64_t clipStartF = (int64_t)std::llround(c.start / bpsamp);
                    int64_t clipEndF = (int64_t)std::llround((c.start + c.len) / bpsamp);
                    int64_t off = (int64_t)std::llround(c.audioOffset * sr);
                    int64_t total = (int64_t)c.audio->frames();
                    const float* al = c.audio->L.data(); const float* ar = c.audio->R.data();
                    for (int i = 0; i < n; i++) {
                        int64_t pf = posFrame + i;
                        if (pf < clipStartF || pf >= clipEndF) continue;
                        int64_t f = pf - clipStartF + off;
                        if (f < 0 || f >= total) continue;
                        float g = c.gain;
                        int64_t fromEdge = std::min(pf - clipStartF, clipEndF - 1 - pf);
                        if (fromEdge < 96) g *= fromEdge / 96.f;  // de-click clip edges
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
        for (auto& fx : t.fx) { fx->tempo = proj.tempo; if (!fx->bypass) fx->process(L, R, n); }
        bool audible = !t.mute && (!anySolo || t.solo);
        float g = audible ? t.vol * t.vol * 1.5f : 0.f;
        float gl = g * std::cos((t.pan + 1.f) * dsp::PI * 0.25f) * 1.414f, gr = g * std::sin((t.pan + 1.f) * dsp::PI * 0.25f) * 1.414f;
        float pl = 0, pr = 0;
        for (int i = 0; i < n; i++) {
            float l = L[i] * gl, r = R[i] * gr;
            if (!(std::fabs(l) < 100.f)) l = 0;  // guard against runaway/NaN from a plugin
            if (!(std::fabs(r) < 100.f)) r = 0;
            pl = std::max(pl, std::fabs(l)); pr = std::max(pr, std::fabs(r));
            mixL[i] += l; mixR[i] += r;
        }
        t.peakL.store(std::max(t.peakL.load(std::memory_order_relaxed), pl), std::memory_order_relaxed);
        t.peakR.store(std::max(t.peakR.load(std::memory_order_relaxed), pr), std::memory_order_relaxed);
    }

    if (stemOnly) { posFrame += n; return; }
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

    if (play && proj.metronome && !offline.load()) {
        double nb = std::ceil(b0 - 1e-9);
        if (nb < b1) {
            long beat = (long)std::llround(nb);
            clickEnv = 1; clickPh = 0; clickFreq = (beat % proj.beatsPerBar == 0) ? 1600.f : 1050.f;
        }
    }
    float mv = proj.masterVol * proj.masterVol * 1.5f;
    for (int i = 0; i < n; i++) {
        float ck = 0;
        if (clickEnv > 0.001f) {
            ck = std::sin(clickPh) * clickEnv * 0.35f;
            clickPh += dsp::TAU * clickFreq / sr; clickEnv *= 0.9985f;
        }
        mixL[i] = mixL[i] * mv + ck; mixR[i] = mixR[i] * mv + ck;
    }
    limiter->process(mixL.data(), mixR.data(), n);
    float pl = 0, pr = 0;
    for (int i = 0; i < n; i++) { pl = std::max(pl, std::fabs(mixL[i])); pr = std::max(pr, std::fabs(mixR[i])); }
    masterPeakL.store(std::max(masterPeakL.load(), pl)); masterPeakR.store(std::max(masterPeakR.load(), pr));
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
    releaseAll();
}

void Engine::setTempo(double bpm) {
    std::lock_guard<std::mutex> lk(mtx);
    bpm = std::min(300.0, std::max(30.0, bpm));
    double beats = posFrame * bps(), ratio = bpm / proj.tempo;
    for (auto& t : proj.tracks)
        for (Clip& c : t->clips) if (c.isAudio()) { c.len *= ratio; c.contentLen *= ratio; }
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
    recNotes.clear(); recL.clear(); recR.clear(); liveQ.clear();
    if (recAudio) { recL.reserve((size_t)sr * 120); recR.reserve((size_t)sr * 120); }
    for (double& d : recOpen) d = -1;
    recStart = posFrame * bps();
    recording.store(true);
    playing.store(true);
    return true;
}

bool Engine::finishRecording(const std::string& recDir) {
    if (!recording.load()) return false;
    playing.store(false);
    recording.store(false);
    std::lock_guard<std::mutex> lk(mtx);
    releaseAll();
    int sel = selTrack.load();
    if (sel < 0 || sel >= (int)proj.tracks.size()) return false;
    Track& t = *proj.tracks[sel];
    double now = posFrame * bps();
    if (!recAudio) {
        for (int p = 0; p < 128; p++) if (recOpen[p] >= 0) {
            recNotes.push_back({recOpen[p], std::max(0.05, now - recOpen[p]), p, recVel[p]});
            recOpen[p] = -1;
        }
        if (recNotes.empty() || t.type != Track::Midi) return false;
        double mn = 1e18, mx = 0;
        for (const Note& n : recNotes) { mn = std::min(mn, n.start); mx = std::max(mx, n.start + n.len); }
        int bpb = proj.beatsPerBar;
        Clip c;
        c.start = std::floor(mn / bpb) * bpb;
        c.len = c.contentLen = std::max((double)bpb, std::ceil((mx - c.start) / bpb) * bpb);
        c.name = t.name;
        for (Note n : recNotes) { n.start -= c.start; c.notes.push_back(n); }
        t.clips.push_back(std::move(c));
        recNotes.clear();
        return true;
    }
    if (recL.size() < (size_t)sr / 10 || t.type != Track::Audio) return false;
    auto d = std::make_shared<AudioData>();
    d->L = std::move(recL); d->R = std::move(recR);
    recL.clear(); recR.clear();
    char name[128]; time_t tt = time(nullptr); struct tm tmv; localtime_r(&tt, &tmv);
    strftime(name, sizeof(name), "take-%Y%m%d-%H%M%S.wav", &tmv);
    d->path = recDir + "/" + name;
    writeAudio(d->path, d->L, d->R, sr);
    d->buildPeaks();
    Clip c;
    c.audio = d;
    c.start = std::max(0.0, recStart - ioLatency * proj.tempo / 60.0);
    c.len = c.contentLen = d->frames() * bps();
    c.name = "Recording";
    t.clips.push_back(std::move(c));
    return true;
}

void Engine::renderOffline(std::vector<float>& L, std::vector<float>& R, double tailSec) {
    offline.store(true);
    std::lock_guard<std::mutex> lk(mtx);
    int64_t savedPos = posFrame;
    bool savedPlay = playing.load();
    for (auto& t : proj.tracks) prepareTrack(*t);
    limiter->reset();
    posFrame = 0;
    playing.store(true);
    int64_t total = (int64_t)(songEnd() / bps() + tailSec * sr);
    L.assign((size_t)total, 0.f); R.assign((size_t)total, 0.f);
    for (int64_t done = 0; done < total;) {
        int n = (int)std::min<int64_t>(64, total - done);
        renderBlock(nullptr, n);
        std::memcpy(&L[(size_t)done], mixL.data(), sizeof(float) * n);
        std::memcpy(&R[(size_t)done], mixR.data(), sizeof(float) * n);
        done += n;
    }
    playing.store(savedPlay && false);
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
    return writeAudio(path, L, R, sr, err);
}

// ---------------------------------------------------------------------------------------
// ALSA sequencer MIDI input: connects itself to every hardware MIDI source, hot-plug aware.
// ---------------------------------------------------------------------------------------
std::vector<std::string> Engine::midiDevices() {
    std::lock_guard<std::mutex> lk(midiMtx);
    std::vector<std::string> out;
    for (auto& d : midiSrc) out.push_back(d.second);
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

void Engine::startMidi() {
    snd_seq_t* s = nullptr;
    if (snd_seq_open(&s, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) { midiStatus = "MIDI unavailable"; return; }
    snd_seq_set_client_name(s, "Tonewright Studio");
    int port = snd_seq_create_simple_port(s, "MIDI In", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                          SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (port < 0) { snd_seq_close(s); midiStatus = "MIDI unavailable"; return; }
    int me = snd_seq_client_id(s);
    snd_seq_connect_from(s, port, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);
    // Connect one readable port of a client and remember the device name.
    auto hook = [this, s, port, me](int client, int cport) {
        if (client == me || client == SND_SEQ_CLIENT_SYSTEM) return;
        snd_seq_port_info_t* pinfo; snd_seq_port_info_alloca(&pinfo);
        if (snd_seq_get_any_port_info(s, client, cport, pinfo) < 0) return;
        unsigned cap = snd_seq_port_info_get_capability(pinfo);
        if (!(cap & SND_SEQ_PORT_CAP_READ) || !(cap & SND_SEQ_PORT_CAP_SUBS_READ) || (cap & SND_SEQ_PORT_CAP_NO_EXPORT)) return;
        snd_seq_connect_from(s, port, client, cport);
        snd_seq_client_info_t* ci; snd_seq_client_info_alloca(&ci);
        if (snd_seq_get_any_client_info(s, client, ci) < 0) return;
        std::string name = snd_seq_client_info_get_name(ci);
        if (name == "Midi Through") return;
        std::lock_guard<std::mutex> lk(midiMtx);
        for (auto& d : midiSrc) if (d.first == client) return;
        midiSrc.push_back({client, name});
    };
    snd_seq_client_info_t* ci; snd_seq_port_info_t* pinfo;
    snd_seq_client_info_alloca(&ci); snd_seq_port_info_alloca(&pinfo);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(s, ci) >= 0) {
        int c = snd_seq_client_info_get_client(ci);
        snd_seq_port_info_set_client(pinfo, c); snd_seq_port_info_set_port(pinfo, -1);
        while (snd_seq_query_next_port(s, pinfo) >= 0) hook(c, snd_seq_port_info_get_port(pinfo));
    }
    seq = s;
    midiOk = true;
    midiStatus = midiSummary();
    midiRun.store(true);
    midiThread = std::thread([this, hook] {
        snd_seq_t* s = (snd_seq_t*)seq;
        int nfds = snd_seq_poll_descriptors_count(s, POLLIN);
        std::vector<pollfd> fds(nfds);
        while (midiRun.load()) {
            snd_seq_poll_descriptors(s, fds.data(), nfds, POLLIN);
            if (poll(fds.data(), nfds, 200) <= 0) continue;
            snd_seq_event_t* ev = nullptr;
            while (snd_seq_event_input(s, &ev) >= 0 && ev) {
                switch (ev->type) {
                case SND_SEQ_EVENT_NOTEON:
                case SND_SEQ_EVENT_NOTEOFF: {
                    int ch = ev->data.note.channel & 15, note = ev->data.note.note & 127, vel = ev->data.note.velocity;
                    bool on = ev->type == SND_SEQ_EVENT_NOTEON && vel > 0;
                    // note-offs always pass so a note can never hang when a mapping changes mid-press
                    if (!noteMapped[ch][note].load() && (!on || !midiLearn.load())) liveNote(note, vel / 127.f, on);
                    if (onMidi) onMidi(on ? 0 : 1, ch, note, on ? vel : 0);
                    break;
                }
                case SND_SEQ_EVENT_PITCHBEND:
                    if (onMidi) onMidi(3, ev->data.control.channel & 15, 0, std::max(0, std::min(16383, ev->data.control.value + 8192)));
                    else liveControl(2, 2.f * ev->data.control.value / 8192.f);
                    break;
                case SND_SEQ_EVENT_CONTROLLER:
                    if ((ev->data.control.param & 127) == 64) liveControl(1, ev->data.control.value >= 64 ? 1.f : 0.f);
                    if (onMidi) onMidi(2, ev->data.control.channel & 15, ev->data.control.param & 127, ev->data.control.value & 127);
                    break;
                case SND_SEQ_EVENT_PORT_START:
                    hook(ev->data.addr.client, ev->data.addr.port);
                    break;
                case SND_SEQ_EVENT_CLIENT_EXIT: {
                    std::lock_guard<std::mutex> lk(midiMtx);
                    for (size_t i = 0; i < midiSrc.size();) if (midiSrc[i].first == ev->data.addr.client) midiSrc.erase(midiSrc.begin() + i); else i++;
                    break;
                }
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
}
