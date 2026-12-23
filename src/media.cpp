// Connects the engine to the Rust library in rust/: parallel song export and fast opening of audio files.
// Only built when Cargo is available; otherwise the plain C++ versions in engine.cpp are used.
#include "engine.h"
#include "dsp.h"
#include <cstring>
#include <sndfile.h>
#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

extern "C" {
struct TwExportJob {
    void* ctx;
    void (*render)(void*, uint32_t, uint32_t);
    void (*master)(void*, float*, float*, uint32_t);
    bool (*encode)(void*, const float*, uint64_t);
};
uint32_t tw_export_part();
bool tw_export(const TwExportJob* job, uint32_t groups, uint64_t frames, uint64_t tail);
void tw_convert(const float* raw, size_t frames, size_t channels, double ratio, float* l, float* r, size_t n);
void tw_peaks(const float* l, const float* r, size_t n, size_t bucket, float* lo, float* hi);
}

namespace {
// Fading sounds end in numbers so tiny that the CPU handles them many times slower; treat those as zero.
struct FlushTiny {
#if defined(__SSE2__)
    unsigned old = _mm_getcsr();
    FlushTiny() { _mm_setcsr(old | 0x8040); }
    ~FlushTiny() { _mm_setcsr(old); }
#elif defined(__aarch64__)
    uint64_t old;
    FlushTiny() { __asm__ volatile("mrs %0, fpcr" : "=r"(old)); __asm__ volatile("msr fpcr, %0" : : "r"(old | (1ull << 24))); }
    ~FlushTiny() { __asm__ volatile("msr fpcr, %0" : : "r"(old)); }
#endif
};
}  // namespace

std::shared_ptr<AudioData> convertAudio(const std::vector<float>& raw, size_t frames, int channels, int fileRate, int sr) {
    auto d = std::make_shared<AudioData>();
    double ratio = (double)fileRate / sr;
    size_t n = fileRate == sr ? frames : (size_t)(frames / ratio);
    d->L.resize(n); d->R.resize(n);
    tw_convert(raw.data(), frames, (size_t)channels, ratio, d->L.data(), d->R.data(), n);
    size_t buckets = (n + AudioData::PEAK - 1) / AudioData::PEAK;
    d->pmin.resize(buckets); d->pmax.resize(buckets);
    tw_peaks(d->L.data(), d->R.data(), n, AudioData::PEAK, d->pmin.data(), d->pmax.data());
    return d;
}

// Tracks render on several cores, each in an engine of its own; the main engine then runs the mixer over the results.
// Tracks that listen to each other (sidechain) share an engine.
struct Engine::FastExport {
    struct Lane {  // one track's sound for the current part
        size_t index;                    // its place in the project
        const Track* track;
        std::vector<float> l, r, kl, kr; // after the fader; kl and kr before it, only if a shared effect listens to it
        SNDFILE* file = nullptr;         // when exporting tracks to separate files
    };
    struct Group { std::unique_ptr<Engine> eng; std::vector<Lane*> lanes; int64_t done = 0; };
    explicit FastExport(Engine& e) : main(e) {}
    Engine& main;
    std::vector<Group> groups;
    std::vector<std::unique_ptr<Lane>> lanes;  // in project order
    std::vector<SNDFILE*> busFiles;
    SNDFILE* file = nullptr;
    int64_t skip = 0, mixed = 0, written = 0;  // the first `skip` frames are only effect latency
    float gain = 1;
    std::atomic<bool> ok{true};
    Loudness loud;

    // Writes one track or shared effect, at the level it has in the song.
    void writeStem(SNDFILE* f, const float* l, const float* r, int64_t at, uint32_t n) {
        std::vector<float> x;
        x.reserve(n * 2);
        for (uint32_t i = 0; i < n; i++) if (at + i >= skip) { x.push_back(l[i] * gain); x.push_back(r[i] * gain); }
        if (sf_writef_float(f, x.data(), (sf_count_t)x.size() / 2) != (sf_count_t)x.size() / 2) ok = false;
    }
    static void render(void* p, uint32_t i, uint32_t n) {
        FlushTiny f;
        FastExport& x = *(FastExport*)p;
        Group& g = x.groups[i];
        for (uint32_t done = 0; done < n;) {
            int k = (int)std::min<uint32_t>(64, n - done);
            g.eng->stemBlock(k);
            for (Lane* a : g.lanes) {
                std::memcpy(&a->l[done], a->track->outL, sizeof(float) * k); std::memcpy(&a->r[done], a->track->outR, sizeof(float) * k);
                if (!a->kl.empty()) { std::memcpy(&a->kl[done], a->track->tapL, sizeof(float) * k); std::memcpy(&a->kr[done], a->track->tapR, sizeof(float) * k); }
            }
            done += k;
        }
        for (Lane* a : g.lanes) if (a->file) x.writeStem(a->file, a->l.data(), a->r.data(), g.done, n);
        g.done += n;
    }
    static void master(void* p, float* l, float* r, uint32_t n) {
        FlushTiny f;
        FastExport& x = *(FastExport*)p;
        Engine& e = x.main;
        for (uint32_t done = 0; done < n;) {
            int k = (int)std::min<uint32_t>(64, n - done);
            e.mixIn.clear();
            for (auto& a : x.lanes)
                e.mixIn.push_back({a->track, &a->l[done], &a->r[done], a->kl.empty() ? nullptr : &a->kl[done], a->kr.empty() ? nullptr : &a->kr[done]});
            double b0 = x.mixed * e.bps();
            e.mixDown(e.mixIn, k, b0, b0 + k * e.bps());
            for (int i = 0; i < k; i++) { l[done + i] = e.mixL[i] * x.gain; r[done + i] = e.mixR[i] * x.gain; }
            e.limiter->process(l + done, r + done, k);
            for (size_t t = 0; t < x.busFiles.size(); t++)
                if (x.busFiles[t]) x.writeStem(x.busFiles[t], e.proj.tracks[t]->outL, e.proj.tracks[t]->outR, x.mixed, k);
            x.mixed += k; done += k;
        }
    }
    static bool encode(void* p, const float* s, uint64_t frames) {
        FastExport& x = *(FastExport*)p;
        if (!x.file) return x.ok;
        uint64_t drop = (uint64_t)std::min<int64_t>((int64_t)frames, std::max<int64_t>(0, x.skip - x.written));
        x.written += (int64_t)frames;
        s += drop * 2; frames -= drop;
        for (uint64_t i = 0; i < frames; i++) x.loud.process(s + i * 2, s + i * 2 + 1, 1);
        return sf_writef_float(x.file, s, (sf_count_t)frames) == (sf_count_t)frames;
    }
};

bool Engine::exportFast(const std::string& path, std::string* err, const std::vector<std::string>* stems) {
    offline.store(true);  // the audio callback stays silent from here on
    std::lock_guard<std::mutex> lk(mtx);
    struct Restore { std::function<void()> f; ~Restore() { f(); } };
    FastExport x(*this);
    playing.store(false);
    updateRouting();
    x.skip = songDelay;
    x.gain = proj.masterVol * proj.masterVol * 1.5f;
    x.loud.prepare(sr);
    uint64_t frames = (uint64_t)(songEnd() / bps() + 3.0 * sr) + (uint64_t)songDelay;
    for (auto& t : proj.tracks) prepareTrack(*t);
    std::fill(dry.l.begin(), dry.l.end(), 0.f); std::fill(dry.r.begin(), dry.r.end(), 0.f);
    limiter->reset();
    Restore back{[&] {
        for (auto& g : x.groups) for (size_t i = 0; i < g.lanes.size(); i++) proj.tracks[g.lanes[i]->index] = std::move(g.eng->proj.tracks[i]);
        for (auto& a : x.lanes) if (a->file) sf_close(a->file);
        for (SNDFILE* f : x.busFiles) if (f) sf_close(f);
        releaseAll();
        for (auto& t : proj.tracks) prepareTrack(*t);
        limiter->reset();
        offline.store(false);
    }};
    scanSolo();
    playing.store(true);  // for plugins that ask whether the song is running
    struct Stopped { std::atomic<bool>& p; ~Stopped() { p.store(false); } } stopped{playing};

    size_t count = proj.tracks.size();
    std::vector<size_t> group(count);
    std::vector<bool> keyOfBus(count), keyOfTrack(count);
    for (size_t i = 0; i < count; i++) group[i] = i;
    auto root = [&](size_t i) { while (group[i] != i) i = group[i]; return i; };
    for (size_t i = 0; i < count; i++)
        for (auto& f : proj.tracks[i]->fx) if (f->key)
            for (size_t k = 0; k < count; k++) if (proj.tracks[k]->id == f->key && proj.tracks[k]->type != Track::Bus) {
                if (proj.tracks[i]->type == Track::Bus) keyOfBus[k] = true;
                else { keyOfTrack[k] = true; group[root(k)] = root(i); }
            }
    std::vector<size_t> where(count, SIZE_MAX);
    size_t part = tw_export_part();
    x.busFiles.assign(count, nullptr);
    for (size_t i = 0; i < count; i++) {
        Track& t = *proj.tracks[i];
        std::string name = stems ? (*stems)[i] : "";
        SNDFILE* f = nullptr;
        if (!name.empty() && !(f = openStemFile(name, sr, err))) return false;
        if (t.type == Track::Bus) { x.busFiles[i] = f; continue; }
        bool silent = t.mute || (anySolo && !t.solo);
        if (!f && (t.clips.empty() || (silent && !keyOfBus[i] && !keyOfTrack[i]))) continue;
        size_t g = root(i);
        if (where[g] == SIZE_MAX) {
            where[g] = x.groups.size();
            auto e = std::make_unique<Engine>();
            e->sr = sr; e->proj.tempo = proj.tempo; e->proj.sigs = proj.sigs;
            e->anySolo = anySolo; e->busSolo = busSolo;
            e->offline.store(true); e->playing.store(true);
            x.groups.push_back({std::move(e), {}});
        }
        auto a = std::make_unique<FastExport::Lane>();
        a->index = i; a->track = &t; a->file = f;
        a->l.resize(part); a->r.resize(part);
        if (keyOfBus[i]) { a->kl.resize(part); a->kr.resize(part); }
        FastExport::Group& to = x.groups[where[g]];
        to.lanes.push_back(a.get());
        to.eng->proj.tracks.push_back(std::move(proj.tracks[i]));
        x.lanes.push_back(std::move(a));
    }
    if (!stems && !(x.file = openAudioFile(path, sr, err))) return false;
    TwExportJob job{&x, FastExport::render, FastExport::master, FastExport::encode};
    bool ok = tw_export(&job, (uint32_t)x.groups.size(), frames, (uint64_t)sr / 4) && x.ok;
    if (x.file && sf_close(x.file) != 0) ok = false;
    for (auto& a : x.lanes) if (a->file) { ok &= sf_close(a->file) == 0; a->file = nullptr; }
    for (SNDFILE*& f : x.busFiles) if (f) { ok &= sf_close(f) == 0; f = nullptr; }
    exportLufs = x.loud.integrated; exportPeak = x.loud.truePeak;
    if (!ok && err) *err = stems ? "The files could not be written completely. Is the disk full?" : "The file could not be written completely. Is the disk full?";
    return ok;
}
