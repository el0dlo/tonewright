// Loudness meter following ITU-R BS.1770-4 / EBU R 128: momentary (0.4 s), short-term (3 s) and integrated (gated)
// loudness in LUFS, and true peak in dBTP.
#pragma once
#include "dsp.h"
#include <atomic>
#include <cstring>
#include <vector>

class Loudness {
public:
    static constexpr float SILENT = -120.f;
    std::atomic<float> momentary{SILENT}, shortTerm{SILENT}, integrated{SILENT}, truePeak{SILENT};

    void prepare(double rate) {
        sr = rate; hop = (int)std::lround(rate * 0.1);
        double k = std::tan(M_PI * 1681.974450955533 / rate), q = 0.7071752369554196;  // head effect: high shelf
        double vh = std::pow(10.0, 3.999843853973347 / 20), vb = std::pow(vh, 0.4996667741545416), a0 = 1 + k / q + k * k;
        c1 = {(vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0};
        k = std::tan(M_PI * 38.13547087602444 / rate); q = 0.5003270373238773; a0 = 1 + k / q + k * k;  // low cut
        c2 = {1, -2, 1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0};
        for (int p = 0; p < 4; p++) {  // 4x oversampling to find peaks between the samples
            double sum = 0, tap[TAPS];
            for (int i = 0; i < TAPS; i++) {
                double x = i - (TAPS / 2 - 1) - p / 4.0, w = 0.5 + 0.5 * std::cos(M_PI * x / (TAPS / 2.0));
                tap[i] = (std::fabs(x) < 1e-9 ? 1 : std::sin(M_PI * x) / (M_PI * x)) * w;
                sum += tap[i];
            }
            for (int i = 0; i < TAPS; i++) fir[p][i] = (float)(tap[i] / sum);
        }
        reset();
    }
    void reset() {
        std::memset(z, 0, sizeof(z)); std::memset(hist, 0, sizeof(hist)); std::memset(ring, 0, sizeof(ring));
        std::memset(count, 0, sizeof(count)); std::memset(energy, 0, sizeof(energy));
        acc = 0; inHop = 0; hops = 0; peak = 0; at = 0;
        momentary = shortTerm = integrated = truePeak = SILENT;
    }
    void process(const float* L, const float* R, int n) {
        const float* in[2] = {L, R};
        for (int i = 0; i < n; i++) {
            for (int c = 0; c < 2; c++) {
                double x = in[c][i], y = run(c1, z[c][0], x);
                y = run(c2, z[c][1], y);
                acc += y * y;
                hist[c][at] = hist[c][at + TAPS] = (float)x;
                const float* h = &hist[c][at + 1];  // oldest first
                peak = std::max(peak, std::fabs((float)x));
                if (std::fabs(x) * 2 > peak)  // quieter passages cannot hold a new highest peak
                    for (int p = 1; p < 4; p++) {
                        float s = 0;
                        for (int j = 0; j < TAPS; j++) s += h[j] * fir[p][j];
                        peak = std::max(peak, std::fabs(s));
                    }
            }
            if (++at >= TAPS) at = 0;
            if (++inHop >= hop) endHop();
        }
    }
    static float lufs(double e) { return e > 1e-12 ? (float)(-0.691 + 10 * std::log10(e)) : SILENT; }

private:
    struct Coef { double b0, b1, b2, a1, a2; };
    static double run(const Coef& c, double* s, double x) {
        double y = c.b0 * x + s[0];
        s[0] = c.b1 * x - c.a1 * y + s[1];
        s[1] = c.b2 * x - c.a2 * y;
        return y;
    }
    void endHop() {
        ring[hops % 30] = acc / hop;
        hops++; acc = 0; inHop = 0;
        auto mean = [&](int k) { double e = 0; for (int i = 0; i < k; i++) e += ring[((hops - 1 - i) % 30 + 30) % 30]; return e / k; };
        double e4 = mean(4);
        momentary = lufs(e4);
        shortTerm = lufs(mean(30));
        truePeak = peak > 1e-6f ? 20 * std::log10(peak) : SILENT;
        if (hops < 4) return;
        float l = lufs(e4);
        if (l <= -70) return;
        int bin = std::min(BINS - 1, (int)((l + 70) * 10));
        count[bin]++; energy[bin] += e4;
        double sum = 0; int64_t n = 0;
        for (int b = 0; b < BINS; b++) { sum += energy[b]; n += count[b]; }
        int gate = std::max(0, (int)std::ceil((lufs(sum / n) - 10 + 70) * 10));  // ignore passages 10 LU below the average
        sum = 0; n = 0;
        for (int b = gate; b < BINS; b++) { sum += energy[b]; n += count[b]; }
        if (n) integrated = lufs(sum / n);
    }
    static constexpr int TAPS = 24, BINS = 900;
    double sr = 48000;
    Coef c1{}, c2{};
    double z[2][2][2];
    float fir[4][TAPS], hist[2][TAPS * 2 + 1];
    int at = 0, hop = 4800, inHop = 0, hops = 0;
    double acc = 0, ring[30], energy[BINS];
    int64_t count[BINS];
    float peak = 0;
};
