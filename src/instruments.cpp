// Built-in software instruments. All sound is synthesized; there are no samples.
#include "dsp.h"
#include "engine.h"
#include "plugin.h"
#include <cstring>

using namespace dsp;

namespace {

float panL(float pan) { return std::cos((pan + 1.f) * PI * 0.25f); }
float panR(float pan) { return std::sin((pan + 1.f) * PI * 0.25f); }

// ---------------------------------------------------------------------------------------
// Analog-style subtractive synth
// ---------------------------------------------------------------------------------------
class Synth : public Instrument {
    enum { W1, W2, SEMI, DET, MIX, SUB, NOISE, UNI, SPREAD, CUT, RES, ENV, KEY,
           FA, FD, FS, FR, AA, AD, AS, AR, LRATE, VIB, LFILT, VOL };
    static constexpr int NV = 16, MAXU = 5;
    struct Voice {
        bool on = false, held = false;
        int note = -1;
        float vel = 0;
        uint64_t age = 0;
        float ph1[MAXU] = {0}, ph2 = 0, phs = 0;
        ADSR amp, fenv;
        SVF fl, fr;
    } v[NV];
    uint64_t counter = 0;
    Rng rng;
    float lfoPh = 0;

    static inline float osc(int w, float ph, float dt) {
        switch (w) {
        case 0: return 2.f * ph - 1.f - polyblep(ph, dt);
        case 1: {
            float x = ph < 0.5f ? 1.f : -1.f;
            x += polyblep(ph, dt);
            float p2 = ph + 0.5f; if (p2 >= 1.f) p2 -= 1.f;
            return x - polyblep(p2, dt);
        }
        case 2: return 4.f * std::fabs(ph - 0.5f) - 1.f;
        default: return std::sin(TAU * ph);
        }
    }

public:
    Synth() {
        type = "synth"; name = "Analog Synth";
        std::vector<std::string> waves{"Saw", "Square", "Triangle", "Sine"};
        addChoice("w1", "Osc 1", waves, 0);
        addChoice("w2", "Osc 2", waves, 0);
        addInt("semi", "Osc 2 Semi", -24, 24, 0);
        add("det", "Detune", 0, 50, 8, "ct");
        add("mix", "Osc Mix", 0, 1, 0.5f, "%");
        add("sub", "Sub", 0, 1, 0, "%");
        add("noise", "Noise", 0, 1, 0, "%");
        addInt("uni", "Unison", 1, MAXU, 1);
        add("spread", "Spread", 0, 1, 0.5f, "%");
        add("cut", "Cutoff", 40, 18000, 4000, "Hz", true);
        add("res", "Resonance", 0, 1, 0.2f, "%");
        add("env", "Filter Env", 0, 1, 0.4f, "%");
        add("key", "Key Track", 0, 1, 0.5f, "%");
        add("fa", "F Attack", 0.001f, 4, 0.005f, "s", true);
        add("fd", "F Decay", 0.01f, 6, 0.4f, "s", true);
        add("fs", "F Sustain", 0, 1, 0.3f, "%");
        add("fr", "F Release", 0.01f, 6, 0.3f, "s", true);
        add("a", "Attack", 0.001f, 4, 0.005f, "s", true);
        add("d", "Decay", 0.01f, 6, 0.3f, "s", true);
        add("s", "Sustain", 0, 1, 0.8f, "%");
        add("r", "Release", 0.01f, 6, 0.25f, "s", true);
        add("lrate", "LFO Rate", 0.1f, 12, 5, "Hz", true);
        add("vib", "Vibrato", 0, 1, 0, "%");
        add("lfilt", "LFO Filter", 0, 1, 0, "%");
        add("vol", "Volume", 0, 1, 0.7f, "%");
    }
    void reset() override { for (auto& x : v) { x.on = false; x.amp = ADSR(); x.fenv = ADSR(); x.fl.reset(); x.fr.reset(); } }
    void noteOn(int note, float vel) override {
        Voice* t = nullptr;
        for (auto& x : v) if (x.on && x.note == note) { t = &x; break; }
        if (!t) for (auto& x : v) if (!x.on) { t = &x; break; }
        if (!t) { t = &v[0]; for (auto& x : v) if (x.age < t->age) t = &x; }
        bool fresh = !t->on;
        t->on = true; t->held = true; t->note = note; t->vel = vel; t->age = ++counter;
        if (fresh) {
            for (float& ph : t->ph1) ph = rng.next() * 0.5f + 0.5f;
            t->ph2 = rng.next() * 0.5f + 0.5f; t->phs = 0;
            t->fl.reset(); t->fr.reset(); t->amp.v = 0; t->fenv.v = 0;
        }
        t->amp.on(); t->fenv.on();
    }
    void noteOff(int note) override {
        for (auto& x : v) if (x.on && x.held && x.note == note) { x.held = false; x.amp.off(); x.fenv.off(); }
    }
    void allOff() override { for (auto& x : v) if (x.on) { x.held = false; x.amp.off(); x.fenv.off(); } }
    void render(float* L, float* R, int n) override {
        float fsr = (float)sr;
        float lfo = std::sin(lfoPh);
        lfoPh += TAU * p(LRATE) * n / fsr; if (lfoPh > TAU) lfoPh -= TAU;
        int w1 = pi(W1), w2 = pi(W2), U = pi(UNI);
        float mix = p(MIX), sub = p(SUB), noise = p(NOISE), spread = p(SPREAD);
        float q = 0.6f + p(RES) * p(RES) * 14.f;
        float uniGain = 1.f / std::sqrt((float)U);
        float uPanL[MAXU], uPanR[MAXU], uDet[MAXU];
        for (int u = 0; u < U; u++) {
            float pos = U > 1 ? (2.f * u / (U - 1) - 1.f) : 0.f;
            uPanL[u] = panL(pos * spread); uPanR[u] = panR(pos * spread);
            uDet[u] = std::pow(2.f, pos * p(DET) / 1200.f);
        }
        float det2 = std::pow(2.f, (pi(SEMI) + p(DET) / 100.f) / 12.f);
        float vibMul = std::pow(2.f, (p(VIB) * lfo * 0.6f + bend) / 12.f);
        for (auto& x : v) {
            if (!x.on) continue;
            x.amp.set(p(AA), p(AD), p(AS), p(AR), fsr);
            x.fenv.set(p(FA), p(FD), p(FS), p(FR), fsr);
            float f = midiHz((float)x.note) * vibMul;
            float dt1[MAXU];
            for (int u = 0; u < U; u++) dt1[u] = std::min(0.45f, f * uDet[u] / fsr);
            float dt2 = std::min(0.45f, f * det2 / fsr), dts = f * 0.5f / fsr;
            float gain = 0.4f * p(VOL) * (0.35f + 0.65f * x.vel) * uniGain;
            float keyOct = p(KEY) * (x.note - 60) / 12.f;
            for (int i = 0; i < n; i++) {
                float fe = x.fenv.tick();
                if ((i & 15) == 0) {
                    float fc = p(CUT) * std::pow(2.f, p(ENV) * 7.f * fe + keyOct + p(LFILT) * 3.f * lfo);
                    x.fl.set(fc, q, fsr); x.fr.set(fc, q, fsr);
                }
                float o2 = osc(w2, x.ph2, dt2);
                x.ph2 += dt2; if (x.ph2 >= 1.f) x.ph2 -= 1.f;
                float os = std::sin(TAU * x.phs);
                x.phs += dts; if (x.phs >= 1.f) x.phs -= 1.f;
                float common = o2 * mix + os * sub + rng.next() * noise;
                float l = common * 0.707f, r = common * 0.707f;
                for (int u = 0; u < U; u++) {
                    float o1 = osc(w1, x.ph1[u], dt1[u]) * (1.f - mix);
                    x.ph1[u] += dt1[u]; if (x.ph1[u] >= 1.f) x.ph1[u] -= 1.f;
                    l += o1 * uPanL[u]; r += o1 * uPanR[u];
                }
                x.fl.tick(l); x.fr.tick(r);
                float a = x.amp.tick() * gain;
                L[i] += x.fl.lp * a; R[i] += x.fr.lp * a;
            }
            if (!x.amp.active()) x.on = false;
        }
    }
};

// ---------------------------------------------------------------------------------------
// FM electric piano
// ---------------------------------------------------------------------------------------
class EPiano : public Instrument {
    enum { BELL, BARK, DECAY, REL, TRATE, TDEPTH, VOL };
    static constexpr int NV = 16;
    struct Voice {
        bool on = false, held = false; int note = 0; float vel = 0; uint64_t age = 0;
        float pc = 0, pm = 0, pt = 0, envA = 0, envI = 0, envT = 0, att = 0;
    } v[NV];
    uint64_t counter = 0; float trPh = 0;
public:
    EPiano() {
        type = "epiano"; name = "Electric Piano";
        add("bell", "Bell", 0, 1, 0.45f, "%");
        add("bark", "Bark", 0, 1, 0.45f, "%");
        add("decay", "Decay", 0.3f, 8, 3.0f, "s", true);
        add("rel", "Release", 0.02f, 2, 0.18f, "s", true);
        add("trate", "Trem Rate", 0.2f, 10, 4.5f, "Hz", true);
        add("tdepth", "Tremolo", 0, 1, 0.25f, "%");
        add("vol", "Volume", 0, 1, 0.7f, "%");
    }
    void reset() override { for (auto& x : v) x.on = false; }
    void noteOn(int note, float vel) override {
        Voice* t = nullptr;
        for (auto& x : v) if (x.on && x.note == note) { t = &x; break; }
        if (!t) for (auto& x : v) if (!x.on) { t = &x; break; }
        if (!t) { t = &v[0]; for (auto& x : v) if (x.age < t->age) t = &x; }
        *t = Voice(); t->on = true; t->held = true; t->note = note; t->vel = vel; t->age = ++counter;
        t->envA = 1; t->envI = 1; t->envT = 1;
    }
    void noteOff(int note) override { for (auto& x : v) if (x.on && x.note == note) x.held = false; }
    void allOff() override { for (auto& x : v) x.held = false; }
    void render(float* L, float* R, int n) override {
        float fsr = (float)sr;
        float relC = std::exp(-6.9f / (p(REL) * fsr));
        for (auto& x : v) {
            if (!x.on) continue;
            float f = midiHz((float)x.note + bend);
            float keyScale = clampf(std::pow(2.f, -(x.note - 60) / 24.f), 0.3f, 2.5f);
            float dA = std::exp(-6.9f / (p(DECAY) * keyScale * fsr));
            float dI = std::exp(-6.9f / (p(DECAY) * 0.35f * keyScale * fsr));
            float dT = std::exp(-6.9f / (0.25f * keyScale * fsr));
            float idx = p(BARK) * (0.4f + 2.6f * x.vel * x.vel) * clampf(1.6f - (x.note - 36) / 40.f, 0.3f, 1.6f);
            float tineRatio = f * 14.f < 0.4f * fsr ? 14.f : (f * 7.f < 0.4f * fsr ? 7.f : 0.f);
            float tine = tineRatio > 0 ? p(BELL) * 0.35f * x.vel : 0.f;
            float gain = 0.45f * p(VOL) * (0.3f + 0.7f * x.vel);
            float inc = f / fsr;
            for (int i = 0; i < n; i++) {
                if (x.att < 1.f) x.att = std::min(1.f, x.att + 1.f / (0.002f * fsr));
                float m = std::sin(TAU * x.pm);
                float s = std::sin(TAU * x.pc + idx * (0.2f + 0.8f * x.envI) * m) * x.envA;
                s += std::sin(TAU * x.pt + 0.6f * m) * x.envT * tine;
                x.pc += inc; if (x.pc >= 1) x.pc -= 1;
                x.pm += inc; if (x.pm >= 1) x.pm -= 1;
                x.pt += inc * tineRatio; x.pt -= (int)x.pt;
                x.envA *= dA; x.envI *= dI; x.envT *= dT;
                if (!x.held) { x.envA *= relC; x.envT *= relC; }
                s *= gain * x.att;
                L[i] += s; R[i] += s;
            }
            if (x.envA < 1e-4f) x.on = false;
        }
        // stereo tremolo (auto-pan)
        float depth = p(TDEPTH) * 0.6f, inc = TAU * p(TRATE) / fsr;
        if (depth > 0.001f) {
            for (int i = 0; i < n; i++) {
                float l = std::sin(trPh + i * inc);
                L[i] *= 1.f - depth * (0.5f + 0.5f * l);
                R[i] *= 1.f - depth * (0.5f - 0.5f * l);
            }
        }
        trPh += inc * n; if (trPh > TAU) trPh -= TAU;
    }
};

// ---------------------------------------------------------------------------------------
// Additive acoustic piano model: inharmonic decaying partials in two detuned string sets.
// ---------------------------------------------------------------------------------------
class Piano : public Instrument {
    enum { BRIGHT, DECAY, REL, HAMMER, WIDTH, VOL };
    static constexpr int NV = 16, NP = 20;
    struct Voice {
        bool on = false, held = false; int note = 0; float vel = 0; uint64_t age = 0;
        int np = 0;
        Rot a[NP], b[NP];
        float ampA[NP], ampB[NP], dA[NP], dB[NP];
        float rel = 1, hammer = 0, hLp = 0, hCoef = 0.1f, pan = 0;
        float fk[NP], lastBend = 0;
    } v[NV];
    uint64_t counter = 0; Rng rng;
    static constexpr float kDetune = 1.00032f;  // about half a cent each way between the two string sets
public:
    Piano() {
        type = "piano"; name = "Acoustic Piano";
        add("bright", "Brightness", 0, 1, 0.55f, "%");
        add("decay", "Decay", 0, 1, 0.55f, "%");
        add("rel", "Release", 0.03f, 2, 0.22f, "s", true);
        add("hammer", "Hammer", 0, 1, 0.4f, "%");
        add("width", "Width", 0, 1, 0.7f, "%");
        add("vol", "Volume", 0, 1, 0.75f, "%");
    }
    void reset() override { for (auto& x : v) x.on = false; }
    void noteOn(int note, float vel) override {
        Voice* t = nullptr;
        for (auto& x : v) if (x.on && x.note == note) { t = &x; break; }
        if (!t) for (auto& x : v) if (!x.on) { t = &x; break; }
        if (!t) { t = &v[0]; for (auto& x : v) if (x.age < t->age) t = &x; }
        Voice& x = *t;
        float fsr = (float)sr;
        x.on = true; x.held = true; x.note = note; x.vel = vel; x.age = ++counter; x.rel = 1;
        float f = midiHz((float)note);
        float B = 0.00008f * std::pow(2.f, (note - 36) / 14.f);
        float bright = clampf(p(BRIGHT) * 0.75f + vel * 0.45f, 0, 1.2f);
        float t60 = (2.f + 10.f * p(DECAY)) * clampf(std::pow(2.f, -(note - 48) / 18.f), 0.12f, 2.2f);
        float stretch = 1.f / std::sqrt(1.f + B);  // keep the fundamental exactly on pitch
        float bendMul = std::pow(2.f, bend / 12.f);
        x.lastBend = bend;
        x.np = 0;
        for (int k = 1; k <= NP; k++) {
            float fk = f * k * std::sqrt(1.f + B * k * k) * stretch;
            if (fk > 0.42f * fsr) break;
            int i = x.np++;
            float amp = (1.f / k) * std::exp(-(k - 1) * (0.62f - 0.5f * bright)) * (0.2f + std::fabs(std::sin(k * PI / 7.6f)));
            float tk = t60 / (1.f + 0.28f * (k - 1));
            x.fk[i] = fk;
            x.a[i].setFreq(fk * bendMul / kDetune, fsr); x.a[i].restart();
            x.b[i].setFreq(fk * bendMul * kDetune, fsr); x.b[i].restart();
            x.ampA[i] = amp * 0.72f; x.ampB[i] = amp * 0.28f;
            x.dA[i] = std::exp(-6.9f / (tk * 0.38f * fsr));   // fast initial decay
            x.dB[i] = std::exp(-6.9f / (tk * 1.5f * fsr));    // slow aftersound
        }
        x.hammer = p(HAMMER) * vel * 0.5f;
        x.hLp = 0; x.hCoef = clampf((400.f + vel * 3500.f) * TAU / fsr, 0.01f, 0.9f);
        x.pan = clampf((note - 60) / 40.f, -1, 1) * p(WIDTH) * 0.7f;
    }
    void noteOff(int note) override { for (auto& x : v) if (x.on && x.note == note) x.held = false; }
    void allOff() override { for (auto& x : v) x.held = false; }
    void render(float* L, float* R, int n) override {
        float fsr = (float)sr;
        float relC = std::exp(-6.9f / (p(REL) * fsr));
        float hDecay = std::exp(-1.f / (0.004f * fsr));
        float w = p(WIDTH) * 0.35f;
        for (auto& x : v) {
            if (!x.on) continue;
            float gain = 0.62f * p(VOL) * (0.12f + 0.88f * x.vel * x.vel);
            float aL = panL(x.pan - w) * gain, aR = panR(x.pan - w) * gain;
            float bL = panL(x.pan + w) * gain, bR = panR(x.pan + w) * gain;
            float hL = panL(x.pan) * gain, hR = panR(x.pan) * gain;
            if (bend != x.lastBend) {
                float bm = std::pow(2.f, bend / 12.f);
                for (int k = 0; k < x.np; k++) { x.a[k].setFreq(x.fk[k] * bm / kDetune, fsr); x.b[k].setFreq(x.fk[k] * bm * kDetune, fsr); }
                x.lastBend = bend;
            }
            bool damped = !x.held && x.note < 90;  // top strings have no dampers
            for (int i = 0; i < n; i++) {
                float sa = 0, sb = 0;
                for (int k = 0; k < x.np; k++) {
                    sa += x.a[k].tick() * x.ampA[k]; x.ampA[k] *= x.dA[k];
                    sb += x.b[k].tick() * x.ampB[k]; x.ampB[k] *= x.dB[k];
                }
                x.hLp += (rng.next() * x.hammer - x.hLp) * x.hCoef;
                x.hammer *= hDecay;
                if (damped) x.rel *= relC;
                L[i] += (sa * aL + sb * bL + x.hLp * hL) * x.rel;
                R[i] += (sa * aR + sb * bR + x.hLp * hR) * x.rel;
            }
            float e = 0;
            for (int k = 0; k < x.np; k++) { x.a[k].renorm(); x.b[k].renorm(); e += x.ampA[k] + x.ampB[k]; }
            if (e * x.rel < 2e-4f) x.on = false;
        }
    }
};

// ---------------------------------------------------------------------------------------
// Drawbar organ with percussion and a simple rotary speaker
// ---------------------------------------------------------------------------------------
class Organ : public Instrument {
    enum { D0, D1, D2, D3, D4, D5, PERC, CLICK, ROTARY, DRIVE, VOL };
    static constexpr int NV = 32;
    struct Voice {
        bool on = false, held = false; int note = 0; uint64_t age = 0;
        Rot r[6]; bool use[6]; float env = 0, perc = 0, click = 0;
        float fk[6], lastBend = 0;
    } v[NV];
    uint64_t counter = 0; Rng rng;
    std::vector<float> tmp;
    DelayLine dl, dr; float rotPh = 0, rotSpeed = 0.8f;
public:
    Organ() {
        type = "organ"; name = "Drawbar Organ";
        add("d16", "16'", 0, 8, 8); add("d513", "5 1/3'", 0, 8, 6); add("d8", "8'", 0, 8, 8);
        add("d4", "4'", 0, 8, 4); add("d223", "2 2/3'", 0, 8, 0); add("d2", "2'", 0, 8, 2);
        add("perc", "Percussion", 0, 1, 0.3f, "%");
        add("click", "Key Click", 0, 1, 0.3f, "%");
        addChoice("rotary", "Rotary", {"Off", "Slow", "Fast"}, 1);
        add("drive", "Drive", 0, 1, 0.2f, "%");
        add("vol", "Volume", 0, 1, 0.7f, "%");
    }
    void prepare(double s) override { sr = s; dl.resize(2048); dr.resize(2048); reset(); }
    void reset() override { for (auto& x : v) x.on = false; dl.clear(); dr.clear(); }
    void noteOn(int note, float) override {
        static const float ratio[6] = {0.5f, 1.5f, 1.f, 2.f, 3.f, 4.f};
        Voice* t = nullptr;
        for (auto& x : v) if (x.on && x.note == note) { t = &x; break; }
        if (!t) for (auto& x : v) if (!x.on) { t = &x; break; }
        if (!t) { t = &v[0]; for (auto& x : v) if (x.age < t->age) t = &x; }
        bool fresh = !t->on;
        t->on = true; t->held = true; t->note = note; t->age = ++counter; t->perc = 1; t->click = 1;
        float f = midiHz((float)note);
        for (int k = 0; k < 6; k++) {
            float fk = f * ratio[k];
            while (fk > 0.4f * (float)sr) fk *= 0.5f;  // fold back like a real tonewheel organ
            t->use[k] = true;
            t->fk[k] = fk;
            t->r[k].setFreq(fk * std::pow(2.f, bend / 12.f), (float)sr);
            if (fresh) t->r[k].restart();
        }
        if (fresh) t->env = 0;
        t->lastBend = bend;
    }
    void noteOff(int note) override { for (auto& x : v) if (x.on && x.note == note) x.held = false; }
    void allOff() override { for (auto& x : v) x.held = false; }
    void render(float* L, float* R, int n) override {
        float fsr = (float)sr;
        for (auto& x : v) if (x.on && x.lastBend != bend) {
            float bm = std::pow(2.f, bend / 12.f);
            for (int k = 0; k < 6; k++) x.r[k].setFreq(x.fk[k] * bm, fsr);
            x.lastBend = bend;
        }
        if ((int)tmp.size() < n) tmp.resize(n);
        std::fill(tmp.begin(), tmp.begin() + n, 0.f);
        float bars[6]; for (int k = 0; k < 6; k++) bars[k] = p(D0 + k) / 8.f;
        float attInc = 1.f / (0.004f * fsr), relC = std::exp(-6.9f / (0.03f * fsr));
        float percD = std::exp(-6.9f / (0.25f * fsr)), clickD = std::exp(-6.9f / (0.006f * fsr));
        bool any = false;
        for (auto& x : v) {
            if (!x.on) continue;
            any = true;
            for (int i = 0; i < n; i++) {
                if (x.held) x.env = std::min(1.f, x.env + attInc); else x.env *= relC;
                float s = 0, s4 = 0;
                for (int k = 0; k < 6; k++) { float t = x.r[k].tick(); s += t * bars[k]; if (k == 3) s4 = t; }
                s += s4 * x.perc * p(PERC) * 1.5f + rng.next() * x.click * p(CLICK) * 0.6f;
                x.perc *= percD; x.click *= clickD;
                tmp[i] += s * x.env;
            }
            for (auto& r : x.r) r.renorm();
            if (!x.held && x.env < 1e-4f) x.on = false;
        }
        int rot = pi(ROTARY);
        float target = rot == 2 ? 6.6f : 0.8f;
        rotSpeed += (target - rotSpeed) * std::min(1.f, n / (0.9f * fsr));
        float drive = 1.f + p(DRIVE) * 6.f, gain = 0.16f * p(VOL);
        float norm = 1.f / std::tanh(drive * 0.5f);
        float inc = TAU * rotSpeed / fsr;
        if (!any && rot == 0) return;
        for (int i = 0; i < n; i++) {
            float s = std::tanh(tmp[i] * 0.25f * drive) * norm * 2.f * gain;
            if (rot == 0) { L[i] += s; R[i] += s; continue; }
            float m = std::sin(rotPh + i * inc);
            dl.write(s); dr.write(s);
            float l = dl.read(40.f + 28.f * m), r = dr.read(40.f - 28.f * m);
            L[i] += l * (0.75f + 0.25f * m);
            R[i] += r * (0.75f - 0.25f * m);
        }
        rotPh += inc * n; if (rotPh > TAU) rotPh -= TAU;
    }
};

// ---------------------------------------------------------------------------------------
// Plucked string (Karplus-Strong) for guitars, basses, harps and pizzicato
// ---------------------------------------------------------------------------------------
class Pluck : public Instrument {
    enum { BRIGHT, DAMP, SUSTAIN, PICK, BODY, REL, VOL };
    static constexpr int NV = 12, BUF = 4096;
    struct Voice {
        bool on = false, held = false; int note = 0; float vel = 0; uint64_t age = 0;
        float buf[BUF]; int w = 0; float delay = 100, lp = 0, g = 0.99f, gRel = 0.9f, pan = 0, d = 0.3f;
        float lastBend = 0;
    };
    // Loop length in samples (as the read offset) so the string sounds exactly at f: accounts for the
    // phase delay of the damping filter and of the linear-interpolated read at that frequency.
    static float tunedDelay(float f, float d, float fsr) {
        float w = TAU * f / fsr;
        float lpDelay = std::atan2(d * std::sin(w), 1.f - d * std::cos(w)) / w;
        float T = fsr / f - lpDelay;
        float M = std::ceil(T), want = M - T, lo = 0, hi = 1;
        for (int i = 0; i < 24; i++) {  // find the interpolation weight whose phase delay is `want`
            float a = 0.5f * (lo + hi);
            float g = std::atan2(a * std::sin(w), (1.f - a) + a * std::cos(w)) / w;
            if (g < want) lo = a; else hi = a;
        }
        return clampf(M - 0.5f * (lo + hi), 2.f, BUF - 4.f);
    }
    std::vector<Voice> v;
    uint64_t counter = 0; Rng rng;
    SVF bodyL[2], bodyR[2];
    std::vector<float> tl, tr;
public:
    Pluck() : v(NV) {
        type = "pluck"; name = "Plucked String";
        add("bright", "Brightness", 0, 1, 0.6f, "%");
        add("damp", "Damping", 0, 1, 0.35f, "%");
        add("sustain", "Sustain", 0.2f, 12, 4, "s", true);
        add("pick", "Pick Position", 0.05f, 0.5f, 0.18f);
        add("body", "Body", 0, 1, 0.4f, "%");
        add("rel", "Release", 0.02f, 2, 0.15f, "s", true);
        add("vol", "Volume", 0, 1, 0.75f, "%");
    }
    void reset() override { for (auto& x : v) x.on = false; for (int i = 0; i < 2; i++) { bodyL[i].reset(); bodyR[i].reset(); } }
    void noteOn(int note, float vel) override {
        Voice* t = nullptr;
        for (auto& x : v) if (x.on && x.note == note) { t = &x; break; }
        if (!t) for (auto& x : v) if (!x.on) { t = &x; break; }
        if (!t) { t = &v[0]; for (auto& x : v) if (x.age < t->age) t = &x; }
        Voice& x = *t;
        float fsr = (float)sr, f = std::min(midiHz((float)note + bend), fsr * 0.2f);
        // high strings are damped less, as on a real instrument, so the top keys still ring
        float d = (0.08f + p(DAMP) * 0.62f) * clampf(1.35f - note / 96.f, 0.25f, 1.f);
        float period = fsr / f;
        x.d = d;
        x.delay = tunedDelay(f, d, fsr);
        x.lastBend = bend;
        x.on = true; x.held = true; x.note = note; x.vel = vel; x.age = ++counter; x.lp = 0; x.w = 0;
        // make the fundamental itself decay over the Sustain time, whatever the damping filter removes
        float w0 = TAU * f / fsr;
        float mag = (1.f - d) / std::sqrt(1.f - 2.f * d * std::cos(w0) + d * d);
        x.g = std::min(0.9996f, std::pow(10.f, -3.f / (p(SUSTAIN) * f)) / mag);
        x.gRel = std::min(0.9996f, std::pow(10.f, -3.f / (p(REL) * f)) / mag);
        x.pan = clampf((note - 55) / 60.f, -0.5f, 0.5f);
        // excitation: one period of low-passed noise, combed by the pick position
        int N = std::min(BUF - 1, (int)std::ceil(period) + 2);
        std::memset(x.buf, 0, sizeof(x.buf));
        float c = clampf(0.08f + (p(BRIGHT) * 0.7f + vel * 0.3f) * 0.9f, 0.05f, 1.f), s = 0, peak = 1e-6f;
        int pk = std::max(1, (int)(period * p(PICK)));
        std::vector<float> ex(N);
        for (int i = 0; i < N; i++) { s += (rng.next() - s) * c; ex[i] = s; }
        float mean = 0;
        for (int i = 0; i < N; i++) { x.buf[i] = ex[i] - (i >= pk ? ex[i - pk] : 0.f); mean += x.buf[i]; }
        mean /= N;  // no DC in the string
        for (int i = 0; i < N; i++) { x.buf[i] -= mean; peak = std::max(peak, std::fabs(x.buf[i])); }
        for (int i = 0; i < N; i++) x.buf[i] /= peak;
        x.w = N;
    }
    void noteOff(int note) override { for (auto& x : v) if (x.on && x.note == note) x.held = false; }
    void allOff() override { for (auto& x : v) x.held = false; }
    void render(float* L, float* R, int n) override {
        float fsr = (float)sr;
        if ((int)tl.size() < n) { tl.resize(n); tr.resize(n); }
        std::fill(tl.begin(), tl.begin() + n, 0.f); std::fill(tr.begin(), tr.begin() + n, 0.f);
        bool any = false;
        for (auto& x : v) {
            if (!x.on) continue;
            any = true;
            float d = x.d;
            if (bend != x.lastBend) { x.delay = tunedDelay(std::min(midiHz((float)x.note + bend), fsr * 0.2f), d, fsr); x.lastBend = bend; }
            float gain = 0.5f * p(VOL) * (0.25f + 0.75f * x.vel), pl = panL(x.pan) * gain, pr = panR(x.pan) * gain;
            float g = x.held ? x.g : std::min(x.g, x.gRel), peak = 0;
            for (int i = 0; i < n; i++) {
                float rp = (float)x.w - x.delay; if (rp < 0) rp += BUF;
                int i0 = (int)rp; float fr = rp - i0; int i1 = (i0 + 1) & (BUF - 1); i0 &= (BUF - 1);
                float y = x.buf[i0] + (x.buf[i1] - x.buf[i0]) * fr;
                x.lp = y * (1.f - d) + x.lp * d;
                x.buf[x.w] = x.lp * g; x.w = (x.w + 1) & (BUF - 1);
                peak = std::max(peak, std::fabs(y));
                tl[i] += y * pl; tr[i] += y * pr;
            }
            if (peak < 2e-4f) x.on = false;
        }
        float body = p(BODY);
        if (!any && body < 0.001f) return;
        bodyL[0].set(105, 4, fsr); bodyR[0].set(105, 4, fsr); bodyL[1].set(210, 3, fsr); bodyR[1].set(210, 3, fsr);
        for (int i = 0; i < n; i++) {
            bodyL[0].tick(tl[i]); bodyL[1].tick(tl[i]); bodyR[0].tick(tr[i]); bodyR[1].tick(tr[i]);
            L[i] += tl[i] + (bodyL[0].bp + bodyL[1].bp * 0.7f) * body * 0.8f;
            R[i] += tr[i] + (bodyR[0].bp + bodyR[1].bp * 0.7f) * body * 0.8f;
        }
    }
};

// ---------------------------------------------------------------------------------------
// Synthesized drum kit, General MIDI note layout
// ---------------------------------------------------------------------------------------
enum DrumKind { KICK, SNARE, RIM, CLAP, CHH, PHH, OHH, TOM, CRASH, RIDE, COW, TAMB, SHAKER, NKINDS };
struct DrumMap { int note; DrumKind kind; float tune; float pan; const char* name; };
const DrumMap kDrums[] = {
    {35, KICK, 0.9f, 0, "Kick 2"},      {36, KICK, 1, 0, "Kick"},          {37, RIM, 1, -0.1f, "Side Stick"},
    {38, SNARE, 1, 0, "Snare"},         {39, CLAP, 1, 0.1f, "Clap"},       {40, SNARE, 1.12f, 0, "Snare 2"},
    {41, TOM, 0.55f, 0.5f, "Floor Tom"},{42, CHH, 1, 0.3f, "Closed Hat"},  {43, TOM, 0.68f, 0.35f, "Low Tom"},
    {44, PHH, 1, 0.3f, "Pedal Hat"},    {45, TOM, 0.82f, 0.1f, "Mid Tom"}, {46, OHH, 1, 0.3f, "Open Hat"},
    {47, TOM, 1.0f, -0.1f, "Hi-Mid Tom"},{48, TOM, 1.2f, -0.3f, "High Tom"},{49, CRASH, 1, -0.4f, "Crash"},
    {50, TOM, 1.4f, -0.45f, "Top Tom"}, {51, RIDE, 1, 0.45f, "Ride"},      {54, TAMB, 1, 0.25f, "Tambourine"},
    {56, COW, 1, -0.2f, "Cowbell"},     {57, CRASH, 1.15f, 0.4f, "Crash 2"},{70, SHAKER, 1, -0.3f, "Shaker"},
};
const int kNumDrums = sizeof(kDrums) / sizeof(kDrums[0]);

class Drums : public Instrument {
    enum { KTUNE, KDECAY, KPUNCH, STUNE, SSNAP, SDECAY, HDECAY, HTONE, TTUNE, CDECAY, DRIVE, VOL };
    struct Voice {
        bool on = false; DrumKind kind = KICK; float tune = 1, pan = 0, vel = 0;
        double t = 0; float ph = 0, ph2 = 0, mph[6] = {0};
        SVF f1, f2;
    } v[kNumDrums];
    Rng rng;
    std::vector<float> tmp;

    float metal(Voice& x, float mul) {
        static const float fr[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.f, 800.f};
        float s = 0;
        for (int k = 0; k < 6; k++) {
            x.mph[k] += fr[k] * mul / (float)sr; if (x.mph[k] >= 1.f) x.mph[k] -= 1.f;
            s += x.mph[k] < 0.5f ? 1.f : -1.f;
        }
        return s * (1.f / 6.f);
    }

public:
    Drums() {
        type = "drums"; name = "Drum Kit";
        add("ktune", "Kick Tune", 35, 90, 52, "Hz");
        add("kdecay", "Kick Decay", 0, 1, 0.35f, "%");
        add("kpunch", "Kick Punch", 0, 1, 0.6f, "%");
        add("stune", "Snare Tune", 130, 280, 190, "Hz");
        add("ssnap", "Snare Snap", 0, 1, 0.65f, "%");
        add("sdecay", "Snare Decay", 0, 1, 0.35f, "%");
        add("hdecay", "Hat Decay", 0, 1, 0.35f, "%");
        add("htone", "Hat Tone", 0, 1, 0.5f, "%");
        add("ttune", "Tom Tune", 70, 220, 125, "Hz");
        add("cdecay", "Cymbal Decay", 0, 1, 0.5f, "%");
        add("drive", "Drive", 0, 1, 0.15f, "%");
        add("vol", "Volume", 0, 1, 0.8f, "%");
    }
    void reset() override { for (auto& x : v) x.on = false; }
    void noteOn(int note, float vel) override {
        int slot = -1;
        for (int i = 0; i < kNumDrums; i++) if (kDrums[i].note == note) slot = i;
        float retune = 1.f;
        if (slot < 0) {  // keys outside the kit layout repeat the kit, pitched by register, so every key sounds
            slot = ((note % kNumDrums) + kNumDrums) % kNumDrums;
            retune = clampf(std::pow(2.f, (note - 43) / 60.f), 0.6f, 1.8f);
        }
        for (int i = slot; i == slot; i++) {
            Voice& x = v[i];
            x = Voice();
            x.on = true; x.kind = kDrums[i].kind; x.tune = kDrums[i].tune * retune; x.pan = kDrums[i].pan; x.vel = vel;
            if (x.kind == CHH || x.kind == PHH)  // closing the hat chokes the open hat
                for (int j = 0; j < kNumDrums; j++) if (kDrums[j].kind == OHH) v[j].on = false;
            return;
        }
    }
    void noteOff(int) override {}
    void allOff() override {}
    void render(float* L, float* R, int n) override {
        float fsr = (float)sr, dt = 1.f / fsr;
        if ((int)tmp.size() < n) tmp.resize(n);
        float drive = 1.f + p(DRIVE) * 5.f, dnorm = 1.f / std::tanh(drive), vol = p(VOL) * 0.62f;
        float hatMul = 1.f + p(HTONE) * 1.2f;
        const float up = std::pow(2.f, bend / 12.f), pdt = dt * up;  // the joystick moves every sound of the kit
        auto tuned = [&](float hz) { return std::min(hz * up, fsr * 0.42f); };
        for (auto& x : v) {
            if (!x.on) continue;
            float env = 0, level = 0.8f;
            for (int i = 0; i < n; i++) {
                float t = (float)x.t, s = 0;
                switch (x.kind) {
                case KICK: {
                    float tau = 0.07f + p(KDECAY) * 0.55f;
                    float f = p(KTUNE) * x.tune + (90.f + p(KPUNCH) * 380.f) * std::exp(-t / 0.018f);
                    x.ph += f * pdt; if (x.ph >= 1) x.ph -= 1;
                    env = std::exp(-t / tau);
                    s = std::sin(TAU * x.ph) * env + rng.next() * std::exp(-t / 0.0025f) * p(KPUNCH) * 0.5f;
                    s = std::tanh(s * 1.6f); level = 1.0f;
                    break;
                }
                case SNARE: {
                    float f = p(STUNE) * x.tune * (1.f + 0.4f * std::exp(-t / 0.01f));
                    x.ph += f * pdt; if (x.ph >= 1) x.ph -= 1;
                    x.ph2 += f * 1.59f * pdt; if (x.ph2 >= 1) x.ph2 -= 1;
                    float tone = (std::sin(TAU * x.ph) + 0.5f * std::sin(TAU * x.ph2)) * std::exp(-t / 0.07f);
                    float ntau = 0.05f + p(SDECAY) * 0.28f;
                    if (i == 0) x.f1.set(tuned(1800.f), 0.7f, fsr);
                    x.f1.tick(rng.next());
                    env = std::exp(-t / ntau);
                    s = tone * (1.f - 0.5f * p(SSNAP)) * 0.7f + x.f1.hp * env * (0.35f + p(SSNAP) * 0.6f);
                    level = 0.85f;
                    break;
                }
                case RIM: {
                    x.ph += 1750.f * pdt; if (x.ph >= 1) x.ph -= 1;
                    x.ph2 += 480.f * pdt; if (x.ph2 >= 1) x.ph2 -= 1;
                    env = std::exp(-t / 0.012f);
                    s = (std::sin(TAU * x.ph) + (x.ph2 < 0.5f ? 0.5f : -0.5f)) * env; level = 0.6f;
                    break;
                }
                case CLAP: {
                    if (i == 0) x.f1.set(tuned(1150.f), 1.8f, fsr);
                    x.f1.tick(rng.next());
                    if (t < 0.03f) env = std::exp(-std::fmod(t, 0.01f) / 0.003f);
                    else env = std::exp(-(t - 0.03f) / (0.06f + p(SDECAY) * 0.15f));
                    s = x.f1.bp * env * 2.2f; level = 0.8f;
                    break;
                }
                case CHH: case PHH: case OHH: {
                    float tau = x.kind == OHH ? 0.18f + p(HDECAY) * 0.6f : (x.kind == CHH ? 0.025f + p(HDECAY) * 0.06f : 0.02f);
                    if (i == 0) x.f1.set(tuned(6500.f + p(HTONE) * 3000.f), 0.8f, fsr);
                    x.f1.tick(metal(x, (hatMul) * up) * 0.7f + rng.next() * 0.3f);
                    env = std::exp(-t / tau);
                    s = x.f1.hp * env * 1.5f; level = 0.5f;
                    break;
                }
                case TOM: {
                    float f = p(TTUNE) * x.tune * (1.f + 0.5f * std::exp(-t / 0.03f));
                    x.ph += f * pdt; if (x.ph >= 1) x.ph -= 1;
                    env = std::exp(-t / (0.16f + 0.1f / x.tune));
                    s = std::sin(TAU * x.ph) * env + rng.next() * std::exp(-t / 0.004f) * 0.25f; level = 0.85f;
                    break;
                }
                case CRASH: {
                    if (i == 0) x.f1.set(tuned(3800.f), 0.7f, fsr);
                    x.f1.tick(metal(x, (1.4f * x.tune) * up) * 0.5f + rng.next() * 0.5f);
                    env = std::exp(-t / (0.5f + p(CDECAY) * 1.6f));
                    s = x.f1.hp * env * 1.3f; level = 0.5f;
                    break;
                }
                case RIDE: {
                    if (i == 0) x.f1.set(tuned(5200.f), 1.5f, fsr);
                    x.f1.tick(metal(x, (1.9f) * up));
                    env = std::exp(-t / (0.4f + p(CDECAY) * 1.2f));
                    s = (x.f1.bp * 2.f + x.f1.hp * 0.4f) * (env * 0.7f + std::exp(-t / 0.03f) * 0.6f); level = 0.42f;
                    break;
                }
                case COW: {
                    x.ph += 540.f * pdt; if (x.ph >= 1) x.ph -= 1;
                    x.ph2 += 800.f * pdt; if (x.ph2 >= 1) x.ph2 -= 1;
                    if (i == 0) x.f1.set(tuned(800.f), 2.5f, fsr);
                    x.f1.tick((x.ph < 0.5f ? 1.f : -1.f) + (x.ph2 < 0.5f ? 1.f : -1.f));
                    env = 0.7f * std::exp(-t / 0.015f) + 0.3f * std::exp(-t / 0.12f);
                    s = x.f1.bp * env; level = 0.5f;
                    break;
                }
                case TAMB: case SHAKER: default: {
                    if (i == 0) x.f1.set(tuned(x.kind == TAMB ? 7500.f : 5500.f), 1.2f, fsr);
                    x.f1.tick(rng.next() + (x.kind == TAMB ? metal(x, (2.6f) * up) : 0.f));
                    float att = x.kind == SHAKER ? std::min(1.f, t / 0.012f) : 1.f;
                    env = att * std::exp(-t / (x.kind == TAMB ? 0.09f : 0.04f));
                    s = x.f1.hp * env; level = 0.4f;
                    break;
                }
                }
                tmp[i] = s * level;
                x.t += dt;
            }
            float g = vol * (0.25f + 0.75f * x.vel * x.vel), pl = panL(x.pan) * g * 1.4f, pr = panR(x.pan) * g * 1.4f;
            for (int i = 0; i < n; i++) {
                float s = std::tanh(tmp[i] * drive) * dnorm;
                L[i] += s * pl; R[i] += s * pr;
            }
            if (x.t > 0.02 && env < 3e-4f) x.on = false;
            if (x.t > 6.0) x.on = false;
        }
    }
};

// ---------------------------------------------------------------------------------------
// Sampler: plays one audio file across the keyboard
// ---------------------------------------------------------------------------------------
class Sampler : public Instrument {
    enum { ROOT, TUNE, START, ATT, REL, LOOP, VOL };
    static constexpr int NV = 16;
    struct Voice { bool on = false, held = false; int note = 0; float vel = 0, env = 0; double pos = 0, rate = 1; uint64_t age = 0; } v[NV];
    uint64_t counter = 0;
public:
    Sampler() {
        type = "sampler"; name = "Sampler";
        addInt("root", "Root Note", 24, 96, 60);
        add("tune", "Fine Tune", -100, 100, 0, "ct");
        add("start", "Start", 0, 0.95f, 0, "%");
        add("att", "Attack", 0.001f, 2, 0.002f, "s", true);
        add("rel", "Release", 0.01f, 5, 0.15f, "s", true);
        addChoice("loop", "Loop", {"Off", "On"}, 0);
        add("vol", "Volume", 0, 1, 0.8f, "%");
    }
    void reset() override { for (auto& x : v) x.on = false; }
    void noteOn(int note, float vel) override {
        if (!sample || sample->frames() < 2) return;
        Voice* t = nullptr;
        for (auto& x : v) if (!x.on) { t = &x; break; }
        if (!t) { t = &v[0]; for (auto& x : v) if (x.age < t->age) t = &x; }
        t->on = true; t->held = true; t->note = note; t->vel = vel; t->env = 0; t->age = ++counter;
        t->pos = p(START) * (double)sample->frames();
        t->rate = std::pow(2.0, (note - pi(ROOT)) / 12.0 + p(TUNE) / 1200.0);
    }
    void noteOff(int note) override { for (auto& x : v) if (x.on && x.note == note) x.held = false; }
    void allOff() override { for (auto& x : v) x.held = false; }
    void render(float* L, float* R, int n) override {
        std::shared_ptr<AudioData> d = sample;
        if (!d || d->frames() < 2) { for (auto& x : v) x.on = false; return; }
        float fsr = (float)sr;
        double frames = (double)d->frames(), startPos = p(START) * frames;
        float aInc = 1.f / (p(ATT) * fsr), rC = std::exp(-6.9f / (p(REL) * fsr));
        bool loop = pi(LOOP) == 1;
        double bendMul = std::pow(2.0, bend / 12.0);
        const float* sl = d->L.data(); const float* srr = d->R.data();
        for (auto& x : v) {
            if (!x.on) continue;
            float gain = p(VOL) * (0.3f + 0.7f * x.vel);
            for (int i = 0; i < n; i++) {
                if (x.pos >= frames - 1) {
                    if (loop) x.pos = startPos + std::fmod(x.pos - startPos, std::max(2.0, frames - 1 - startPos));
                    else { x.on = false; break; }
                }
                if (x.held) x.env = std::min(1.f, x.env + aInc);
                else { x.env *= rC; if (x.env < 1e-4f) { x.on = false; break; } }
                size_t i0 = (size_t)x.pos; float fr = (float)(x.pos - i0);
                float g = gain * x.env;
                L[i] += (sl[i0] + (sl[i0 + 1] - sl[i0]) * fr) * g;
                R[i] += (srr[i0] + (srr[i0 + 1] - srr[i0]) * fr) * g;
                x.pos += x.rate * bendMul;
            }
        }
    }
};

}  // namespace

const char* drumName(int note) {
    for (int i = 0; i < kNumDrums; i++) if (kDrums[i].note == note) return kDrums[i].name;
    return nullptr;
}

const std::vector<TypeInfo>& instrumentTypes() {
    static const std::vector<TypeInfo> t{
        {"piano", "Acoustic Piano"}, {"epiano", "Electric Piano"}, {"organ", "Drawbar Organ"},
        {"synth", "Analog Synth"},   {"pluck", "Plucked String"},  {"drums", "Drum Kit"}, {"sampler", "Sampler"}};
    return t;
}

std::unique_ptr<Instrument> makeInstrument(const std::string& type) {
    if (type == "piano") return std::make_unique<Piano>();
    if (type == "epiano") return std::make_unique<EPiano>();
    if (type == "organ") return std::make_unique<Organ>();
    if (type == "pluck") return std::make_unique<Pluck>();
    if (type == "drums") return std::make_unique<Drums>();
    if (type == "sampler") return std::make_unique<Sampler>();
    return std::make_unique<Synth>();
}
