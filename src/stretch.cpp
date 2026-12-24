// Time-stretch and pitch change for audio regions. The original file is never modified: a processed copy is made in the
// background and played instead.
#include "studio.h"
#include "signalsmith-stretch.h"
#include <QThreadPool>
#include <QTimer>
#include <algorithm>
#include <list>

// Reads `in` at `step` frames per output frame, so the pitch changes by that factor. Windowed sinc, 100 dB or better.
static std::vector<float> resample(const std::vector<float>& in, double step, size_t n) {
    constexpr int HALF = 32, FINE = 512;                      // zero crossings on each side, table steps between them
    double cut = std::min(1.0, 1 / step) * 0.95, reach = HALF / cut;  // reading faster needs a lower cutoff
    auto bessel = [](double x) { double sum = 1, t = 1; for (int k = 1; k < 40; k++) { t *= (x / 2 / k) * (x / 2 / k); sum += t; } return sum; };
    std::vector<float> table((size_t)HALF * FINE + 2);
    for (size_t i = 0; i < table.size(); i++) {
        double x = (double)i / FINE, w = 1 - (x / HALF) * (x / HALF);
        table[i] = w <= 0 ? 0.f : (float)((x == 0 ? 1 : std::sin(M_PI * x) / (M_PI * x)) * bessel(10 * std::sqrt(w)) / bessel(10) * cut);
    }
    std::vector<float> out(n);
    for (size_t i = 0; i < n; i++) {
        double at = i * step;
        long a = std::max(0L, (long)std::ceil(at - reach)), b = std::min((long)in.size() - 1, (long)std::floor(at + reach));
        float sum = 0;
        for (long k = a; k <= b; k++) {
            float x = (float)(std::fabs(at - k) * cut * FINE);
            size_t t = std::min(table.size() - 2, (size_t)x);
            sum += in[(size_t)k] * (table[t] + (table[t + 1] - table[t]) * (x - t));
        }
        out[i] = sum;
    }
    return out;
}

std::shared_ptr<AudioData> shapeAudio(const AudioData& in, double stretch, float semitones, int sr, bool reversed) {
    auto out = std::make_shared<AudioData>();
    out->path = in.path; out->reversed = reversed; out->stretch = stretch; out->pitch = semitones;
    // The pitch is changed by playing faster or slower, after stretching by the opposite amount. The library can shift the
    // pitch by itself, but then a steady tone ends up as much as 8 cents off; this way it is exact.
    double ratio = std::pow(2.0, semitones / 12.0), longer = stretch * ratio;
    size_t n = std::max<size_t>(1, (size_t)std::llround(in.frames() * stretch));
    if (std::fabs(longer - 1) < 1e-9) { out->L = in.L; out->R = in.R; }
    else {
        signalsmith::stretch::SignalsmithStretch<float> s(1);  // fixed seed: the same settings always give the same sound
        double block = 0.12 * std::min(1.5, std::max(0.7, ratio));   // about the same length once the pitch is changed
        s.configure(2, (int)(sr * block), (int)(sr * block / 6));  // plenty of overlap: with less, strongly stretched tones get quieter
        // The algorithm needs some sound to look ahead; short files are padded with silence, which is cut off again.
        size_t least = (size_t)std::ceil(s.outputSeekLength((float)(1 / longer))) + 64, frames = std::max(in.frames(), least);
        size_t full = std::max<size_t>(1, (size_t)std::llround(frames * longer));
        std::vector<float> l = in.L, r = in.R;
        l.resize(frames, 0.f); r.resize(frames, 0.f);
        const float* src[2] = {l.data(), r.data()};
        out->L.assign(full, 0.f); out->R.assign(full, 0.f);
        float* dst[2] = {out->L.data(), out->R.data()};
        s.exact(src, (int)frames, dst, (int)full);
    }
    if (semitones != 0) { out->L = resample(out->L, ratio, n); out->R = resample(out->R, ratio, n); }
    out->L.resize(n); out->R.resize(n);
    if (reversed) { std::reverse(out->L.begin(), out->L.end()); std::reverse(out->R.begin(), out->R.end()); }
    out->buildPeaks();
    return out;
}

namespace {
// Results stay in memory for a while so that undo, redo and copies of a region do not compute them again.
struct Cache {
    struct Item { std::shared_ptr<AudioData> src, out; };
    std::list<Item> items;  // most recent first
    std::shared_ptr<AudioData> find(const std::shared_ptr<AudioData>& src, double st, float pitch, bool reversed) {
        for (auto it = items.begin(); it != items.end(); ++it)
            if (it->src == src && it->out->stretch == st && it->out->pitch == pitch && it->out->reversed == reversed) { items.splice(items.begin(), items, it); return items.front().out; }
        return nullptr;
    }
    void add(const std::shared_ptr<AudioData>& src, const std::shared_ptr<AudioData>& out) {
        items.push_front({src, out});
        size_t bytes = 0, keep = 0;
        for (auto& i : items) { bytes += i.out->frames() * 8; if (keep && bytes > (size_t)400 << 20) break; keep++; }
        while (items.size() > keep) items.pop_back();
    }
};
Cache& cache() { static Cache c; return c; }
bool upToDate(const Clip& c) { return !c.isShaped() ? !c.shaped : (c.shaped && c.shaped->stretch == c.stretch && c.shaped->pitch == c.pitch && c.shaped->reversed == c.reversed); }
}  // namespace

void Studio::updateShapes() {
    auto lk = lock();
    std::vector<std::shared_ptr<AudioData>> old;  // freed after the lock is released
    for (auto& t : eng.proj.tracks) for (Clip& c : t->clips) {
        if (upToDate(c)) continue;
        std::shared_ptr<AudioData> ready;
        if (c.isShaped() && !(ready = cache().find(c.audio, c.stretch, c.pitch, c.reversed))) {
            bool running = false;
            for (auto& j : shaping) running |= j->src == c.audio && j->stretch == c.stretch && j->pitch == c.pitch && j->reversed == c.reversed;
            if (running) continue;
            auto j = std::make_shared<ShapeJob>();
            j->src = c.audio; j->stretch = c.stretch; j->pitch = c.pitch; j->reversed = c.reversed;
            j->result = j->done.get_future();
            int sr = eng.sr;
            shaping.push_back(j);
            QThreadPool::globalInstance()->start([j, sr] { j->done.set_value(shapeAudio(*j->src, j->stretch, j->pitch, sr, j->reversed)); });
            continue;
        }
        old.push_back(std::move(c.shaped));
        c.shaped = std::move(ready);
    }
    lk.unlock();
    if (!shaping.empty() && !shapeTimer) {
        shapeTimer = new QTimer(this);
        connect(shapeTimer, &QTimer::timeout, this, [this] { collectShapes(false); });
    }
    if (!shaping.empty()) shapeTimer->start(40);
}

void Studio::collectShapes(bool wait) {
    bool any = false;
    for (size_t i = 0; i < shaping.size();) {
        auto& j = shaping[i];
        if (!wait && j->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { i++; continue; }
        cache().add(j->src, j->result.get());
        shaping.erase(shaping.begin() + (long)i);
        any = true;
    }
    if (shaping.empty() && shapeTimer) shapeTimer->stop();
    if (any) { updateShapes(); emit contentChanged(); }
}

void Studio::finishShaping() {
    updateShapes();
    while (!shaping.empty()) collectShapes(true);
}

void Studio::reshape(Clip& c, double stretch, float pitch) {
    if (!c.audio) return;
    stretch = std::min(8.0, std::max(0.125, stretch));
    double k = stretch / c.stretch;
    c.stretch = stretch; c.pitch = std::min(36.f, std::max(-36.f, pitch));
    c.len *= k; c.contentLen *= k; c.audioOffset *= k; c.fadeIn *= k; c.fadeOut *= k;
    for (Take& t : c.takes) t.audioOffset *= k;
}
