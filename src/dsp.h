// Small DSP building blocks shared by instruments and effects.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace dsp {

constexpr float PI = 3.14159265358979f;
constexpr float TAU = 6.28318530717959f;

inline float midiHz(float n) { return 440.f * std::pow(2.f, (n - 69.f) / 12.f); }
inline float dbToLin(float db) { return std::pow(10.f, db / 20.f); }
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

struct Rng {
    uint32_t s = 0x1234567u;
    float next() {  // white noise in [-1, 1)
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return (float)(s * (1.0 / 2147483648.0)) - 1.f;
    }
};

inline float polyblep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1.f; }
    if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; }
    return 0.f;
}

// Linear attack, exponential decay/release envelope.
struct ADSR {
    enum Stage { Idle, A, D, S, R } st = Idle;
    float v = 0, aInc = 0.01f, dC = 0.999f, s = 0.7f, rC = 0.999f;
    void set(float a, float d, float sus, float r, float sr) {
        aInc = 1.f / std::max(1.f, a * sr);
        dC = std::exp(-4.6f / std::max(1.f, d * sr));
        s = sus;
        rC = std::exp(-6.9f / std::max(1.f, r * sr));
    }
    void on() { st = A; }
    void off() { if (st != Idle) st = R; }
    bool active() const { return st != Idle; }
    float tick() {
        switch (st) {
        case A: v += aInc; if (v >= 1.f) { v = 1.f; st = D; } break;
        case D: v = s + (v - s) * dC; if (v - s < 1e-4f) { v = s; st = S; } break;
        case S: v = s; break;
        case R: v *= rC; if (v < 1e-4f) { v = 0; st = Idle; } break;
        default: break;
        }
        return v;
    }
};

// Topology-preserving state variable filter.
struct SVF {
    float ic1 = 0, ic2 = 0, a1 = 0, a2 = 0, a3 = 0, k = 1;
    float lp = 0, bp = 0, hp = 0;
    void reset() { ic1 = ic2 = 0; }
    void set(float fc, float q, float sr) {
        fc = clampf(fc, 16.f, sr * 0.45f);
        float g = std::tan(PI * fc / sr);
        k = 1.f / std::max(0.05f, q);
        a1 = 1.f / (1.f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void tick(float x) {
        float v3 = x - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.f * v1 - ic1;
        ic2 = 2.f * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

// RBJ biquad, transposed direct form II.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void reset() { z1 = z2 = 0; }
    float tick(float x) {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void norm(float B0, float B1, float B2, float A0, float A1, float A2) {
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }
    void peak(float f, float q, float db, float sr) {
        float A = std::pow(10.f, db / 40.f), w = TAU * f / sr, al = std::sin(w) / (2 * q), c = std::cos(w);
        norm(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void lowShelf(float f, float db, float sr) {
        float A = std::pow(10.f, db / 40.f), w = TAU * f / sr, c = std::cos(w);
        float al = std::sin(w) / 2 * std::sqrt(2.f), sq = 2 * std::sqrt(A) * al;
        norm(A * ((A + 1) - (A - 1) * c + sq), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sq),
             (A + 1) + (A - 1) * c + sq, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sq);
    }
    void highShelf(float f, float db, float sr) {
        float A = std::pow(10.f, db / 40.f), w = TAU * f / sr, c = std::cos(w);
        float al = std::sin(w) / 2 * std::sqrt(2.f), sq = 2 * std::sqrt(A) * al;
        norm(A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
             (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
    }
    void lowpass(float f, float q, float sr) {
        float w = TAU * clampf(f, 20.f, sr * 0.45f) / sr, al = std::sin(w) / (2 * q), c = std::cos(w);
        norm((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void highpass(float f, float q, float sr) {
        float w = TAU * clampf(f, 10.f, sr * 0.45f) / sr, al = std::sin(w) / (2 * q), c = std::cos(w);
        norm((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
};

// Sine oscillator by complex rotation (cheap for additive synthesis).
struct Rot {
    float c = 1, s = 0, dc = 1, ds = 0;
    void setFreq(float f, float sr) { float w = TAU * f / sr; dc = std::cos(w); ds = std::sin(w); }
    void restart() { c = 1; s = 0; }
    float tick() {
        float nc = c * dc - s * ds;
        s = s * dc + c * ds;
        c = nc;
        return s;
    }
    void renorm() { float m = c * c + s * s; if (m > 0) { m = 1.f / std::sqrt(m); c *= m; s *= m; } }
};

struct DelayLine {
    std::vector<float> buf;
    int w = 0;
    void resize(int n) { buf.assign(std::max(4, n), 0.f); w = 0; }
    void clear() { std::fill(buf.begin(), buf.end(), 0.f); }
    void write(float x) { buf[w] = x; if (++w >= (int)buf.size()) w = 0; }
    float read(float delay) const {  // delay in samples behind the write head, linear interpolation
        int n = (int)buf.size();
        delay = clampf(delay, 1.f, (float)n - 2.f);
        float rp = (float)w - delay;
        if (rp < 0) rp += n;
        int i0 = (int)rp;
        float fr = rp - i0;
        if (i0 >= n) { i0 = 0; fr = 0; }  // a tiny negative rp + n can round up to exactly n
        int i1 = i0 + 1; if (i1 >= n) i1 = 0;
        return buf[i0] + (buf[i1] - buf[i0]) * fr;
    }
};

}  // namespace dsp
