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
    void (*render)(void*, uint32_t, float*, float*, uint32_t);
    void (*master)(void*, float*, float*, uint32_t);
    bool (*encode)(void*, const float*, uint64_t);
};
bool tw_export(const TwExportJob* job, uint32_t tracks, uint64_t frames, uint64_t tail);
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

struct Engine::FastExport {
    Engine& main;
    std::vector<std::unique_ptr<Engine>> stems;  // one audible track each
    std::vector<size_t> from;                    // where each track belongs in the project
    SNDFILE* file = nullptr;

    static void render(void* p, uint32_t i, float* l, float* r, uint32_t n) {
        FlushTiny f;
        Engine& e = *((FastExport*)p)->stems[i];
        for (uint32_t done = 0; done < n;) {
            int k = (int)std::min<uint32_t>(64, n - done);
            e.renderBlock(nullptr, k);
            std::memcpy(l + done, e.mixL.data(), sizeof(float) * k);
            std::memcpy(r + done, e.mixR.data(), sizeof(float) * k);
            done += k;
        }
    }
    static void master(void* p, float* l, float* r, uint32_t n) {
        FlushTiny f;
        Engine& e = ((FastExport*)p)->main;
        float g = e.proj.masterVol * e.proj.masterVol * 1.5f;
        for (uint32_t i = 0; i < n; i++) { l[i] *= g; r[i] *= g; }
        for (uint32_t done = 0; done < n; done += 64) e.limiter->process(l + done, r + done, (int)std::min<uint32_t>(64, n - done));
    }
    static bool encode(void* p, const float* x, uint64_t frames) {
        return sf_writef_float(((FastExport*)p)->file, x, (sf_count_t)frames) == (sf_count_t)frames;
    }
};

bool Engine::exportFast(const std::string& path, std::string* err) {
    offline.store(true);  // the audio callback stays silent from here on
    std::lock_guard<std::mutex> lk(mtx);
    struct Restore { std::function<void()> f; ~Restore() { f(); } };
    FastExport x{*this, {}, {}};
    uint64_t frames = (uint64_t)(songEnd() / bps() + 3.0 * sr);
    playing.store(false);
    for (auto& t : proj.tracks) prepareTrack(*t);
    limiter->reset();
    Restore back{[&] {
        for (size_t i = 0; i < x.stems.size(); i++)
            if (!x.stems[i]->proj.tracks.empty()) proj.tracks[x.from[i]] = std::move(x.stems[i]->proj.tracks[0]);
        releaseAll();
        for (auto& t : proj.tracks) prepareTrack(*t);
        limiter->reset();
        offline.store(false);
    }};
    bool anySolo = false;
    for (auto& t : proj.tracks) anySolo |= t->solo;
    // Each audible track moves into an engine of its own for the duration of the export.
    for (size_t i = 0; i < proj.tracks.size(); i++) {
        Track& t = *proj.tracks[i];
        if (t.mute || (anySolo && !t.solo) || t.clips.empty()) continue;
        auto e = std::make_unique<Engine>();
        e->sr = sr; e->proj.tempo = proj.tempo; e->stemOnly = true;
        e->offline.store(true); e->playing.store(true);
        x.from.push_back(i);
        x.stems.push_back(std::move(e));
        x.stems.back()->proj.tracks.push_back(std::move(proj.tracks[i]));
    }
    x.file = openAudioFile(path, sr, err);
    if (!x.file) return false;
    TwExportJob job{&x, FastExport::render, FastExport::master, FastExport::encode};
    bool ok = tw_export(&job, (uint32_t)x.stems.size(), frames, (uint64_t)sr / 4);
    if (sf_close(x.file) != 0) ok = false;
    if (!ok && err) *err = "The file could not be written completely. Is the disk full?";
    return ok;
}
