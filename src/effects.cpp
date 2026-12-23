// Built-in effect plugins.
#include "dsp.h"
#include "plugin.h"

using namespace dsp;

namespace {

class EQ : public Effect {
    enum { LOWCUT, LOW, MID, MIDF, HIGH };
    Biquad hp[2], lo[2], mid[2], hi[2];
public:
    EQ() {
        type = "eq"; name = "Channel EQ";
        add("lowcut", "Low Cut", 20, 600, 20, "Hz", true);
        add("low", "Bass", -15, 15, 0, "dB");
        add("mid", "Mid", -15, 15, 0, "dB");
        add("midf", "Mid Freq", 200, 6000, 1000, "Hz", true);
        add("high", "Treble", -15, 15, 0, "dB");
    }
    void reset() override { for (int c = 0; c < 2; c++) { hp[c].reset(); lo[c].reset(); mid[c].reset(); hi[c].reset(); } }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr;
        for (int c = 0; c < 2; c++) {
            hp[c].highpass(p(LOWCUT), 0.707f, fsr);
            lo[c].lowShelf(110, p(LOW), fsr);
            mid[c].peak(p(MIDF), 0.9f, p(MID), fsr);
            hi[c].highShelf(7000, p(HIGH), fsr);
            float* b = c ? R : L;
            for (int i = 0; i < n; i++) b[i] = hi[c].tick(mid[c].tick(lo[c].tick(hp[c].tick(b[i]))));
        }
    }
};

class Compressor : public Effect {
    enum { THR, RATIO, ATT, REL, MAKEUP };
    float gr = 0;
public:
    Compressor() {
        type = "comp"; name = "Compressor"; canKey = true;
        add("thr", "Threshold", -50, 0, -18, "dB");
        add("ratio", "Ratio", 1, 20, 4, ":1", true);
        add("att", "Attack", 0.1f, 100, 8, "ms", true);
        add("rel", "Release", 10, 1000, 120, "ms", true);
        add("makeup", "Make-up", 0, 24, 4, "dB");
    }
    void reset() override { gr = 0; }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr;
        float aC = std::exp(-1.f / (p(ATT) * 0.001f * fsr)), rC = std::exp(-1.f / (p(REL) * 0.001f * fsr));
        float slope = 1.f - 1.f / p(RATIO), thr = p(THR), mk = p(MAKEUP);
        for (int i = 0; i < n; i++) {
            float lvl = keyL ? std::max(std::fabs(keyL[i]), std::fabs(keyR[i])) : std::max(std::fabs(L[i]), std::fabs(R[i]));
            float db = 20.f * std::log10(lvl + 1e-9f);
            float target = db > thr ? (db - thr) * slope : 0.f;
            float c = target > gr ? aC : rC;
            gr = target + (gr - target) * c;
            float g = dbToLin(mk - gr);
            L[i] *= g; R[i] *= g;
        }
    }
};

class Reverb : public Effect {
    enum { SIZE, DAMP, PRE, MIX, ONLY };
    struct Comb { std::vector<float> b; int i = 0; float st = 0;
        float tick(float x, float fb, float damp) {
            float y = b[i]; st = y * (1.f - damp) + st * damp; b[i] = x + st * fb; if (++i >= (int)b.size()) i = 0; return y; } };
    struct AP { std::vector<float> b; int i = 0;
        float tick(float x) { float y = b[i]; float o = y - x; b[i] = x + y * 0.5f; if (++i >= (int)b.size()) i = 0; return o; } };
    Comb comb[2][8]; AP ap[2][4]; DelayLine pre;
public:
    Reverb() {
        type = "reverb"; name = "Room Reverb";
        add("size", "Size", 0, 1, 0.6f, "%");
        add("damp", "Damping", 0, 1, 0.4f, "%");
        add("pre", "Pre-delay", 0, 120, 12, "ms");
        add("mix", "Mix", 0, 1, 0.22f, "%");
        addChoice("only", "Output", {"Normal", "Wet only"}, 0);
    }
    void prepare(double s) override {
        sr = s;
        static const int ct[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617}, at[4] = {556, 441, 341, 225};
        double k = sr / 44100.0;
        for (int c = 0; c < 2; c++) {
            for (int j = 0; j < 8; j++) { comb[c][j].b.assign((size_t)((ct[j] + c * 23) * k), 0.f); comb[c][j].i = 0; comb[c][j].st = 0; }
            for (int j = 0; j < 4; j++) { ap[c][j].b.assign((size_t)((at[j] + c * 23) * k), 0.f); ap[c][j].i = 0; }
        }
        pre.resize((int)(sr * 0.13) + 8);
    }
    void reset() override { prepare(sr); }
    void process(float* L, float* R, int n) override {
        float fb = 0.7f + p(SIZE) * 0.28f, damp = p(DAMP) * 0.45f + 0.05f, mix = p(MIX), dry = pi(ONLY) ? 0.f : 1.f - mix * 0.5f;
        float preS = std::max(1.f, p(PRE) * 0.001f * (float)sr);
        for (int i = 0; i < n; i++) {
            pre.write((L[i] + R[i]) * 0.015f);
            float in = pre.read(preS), l = 0, r = 0;
            for (int j = 0; j < 8; j++) { l += comb[0][j].tick(in, fb, damp); r += comb[1][j].tick(in, fb, damp); }
            for (int j = 0; j < 4; j++) { l = ap[0][j].tick(l); r = ap[1][j].tick(r); }
            L[i] = L[i] * dry + l * mix * 2.f;
            R[i] = R[i] * dry + r * mix * 2.f;
        }
    }
};

class Delay : public Effect {
    enum { TIME, FB, TONE, PING, MIX, ONLY };
    DelayLine dl, dr; float lpL = 0, lpR = 0, cur = 0;
public:
    Delay() {
        type = "delay"; name = "Tempo Delay";
        addChoice("time", "Time", {"1/16", "1/8", "1/8 dot", "1/4", "1/4 dot", "1/2"}, 2);
        add("fb", "Feedback", 0, 0.92f, 0.4f, "%");
        add("tone", "Tone", 500, 16000, 6000, "Hz", true);
        addChoice("ping", "Ping-Pong", {"Off", "On"}, 1);
        add("mix", "Mix", 0, 1, 0.25f, "%");
        addChoice("only", "Output", {"Normal", "Wet only"}, 0);
    }
    void prepare(double s) override { sr = s; dl.resize((int)(sr * 4.1)); dr.resize((int)(sr * 4.1)); reset(); }
    void reset() override { dl.clear(); dr.clear(); lpL = lpR = 0; cur = 0; }
    void process(float* L, float* R, int n) override {
        static const float beats[6] = {0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f};
        float target = clampf(beats[pi(TIME)] * 60.f / (float)tempo * (float)sr, 16.f, (float)sr * 4.f);
        if (cur <= 0) cur = target;
        float fb = p(FB), mix = p(MIX), c = clampf(TAU * p(TONE) / (float)sr, 0.01f, 1.f);
        bool ping = pi(PING) == 1, only = pi(ONLY) == 1;
        for (int i = 0; i < n; i++) {
            cur += (target - cur) * 0.0005f;
            float l = dl.read(cur), r = dr.read(cur);
            lpL += (l - lpL) * c; lpR += (r - lpR) * c;
            if (ping) { dl.write((L[i] + R[i]) * 0.5f + lpR * fb); dr.write(lpL * fb); }
            else { dl.write(L[i] + lpL * fb); dr.write(R[i] + lpR * fb); }
            if (only) L[i] = R[i] = 0;
            L[i] += l * mix; R[i] += r * mix;
        }
    }
};

class Chorus : public Effect {
    enum { RATE, DEPTH, MIX, ONLY };
    DelayLine dl, dr; float ph = 0;
public:
    Chorus() {
        type = "chorus"; name = "Chorus";
        add("rate", "Rate", 0.05f, 6, 0.8f, "Hz", true);
        add("depth", "Depth", 0, 1, 0.5f, "%");
        add("mix", "Mix", 0, 1, 0.5f, "%");
        addChoice("only", "Output", {"Normal", "Wet only"}, 0);
    }
    void prepare(double s) override { sr = s; dl.resize((int)(sr * 0.06)); dr.resize((int)(sr * 0.06)); reset(); }
    void reset() override { dl.clear(); dr.clear(); }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr, inc = TAU * p(RATE) / fsr, base = 0.012f * fsr, dep = p(DEPTH) * 0.007f * fsr, mix = p(MIX), dry = pi(ONLY) ? 0.f : 1.f - mix * 0.4f;
        for (int i = 0; i < n; i++) {
            dl.write(L[i]); dr.write(R[i]);
            float l = dl.read(base + dep * std::sin(ph)), r = dr.read(base + dep * std::cos(ph));
            L[i] = L[i] * dry + l * mix; R[i] = R[i] * dry + r * mix;
            ph += inc; if (ph > TAU) ph -= TAU;
        }
    }
};

class Drive : public Effect {
    enum { GAIN, TONE, CAB, LEVEL };
    Biquad pre[2], tone[2], cab1[2], cab2[2];
public:
    Drive() {
        type = "drive"; name = "Amp Drive";
        add("gain", "Drive", 0, 1, 0.5f, "%");
        add("tone", "Tone", 800, 12000, 4500, "Hz", true);
        addChoice("cab", "Cabinet", {"Off", "On"}, 1);
        add("level", "Level", 0, 1, 0.6f, "%");
    }
    void reset() override { for (int c = 0; c < 2; c++) { pre[c].reset(); tone[c].reset(); cab1[c].reset(); cab2[c].reset(); } }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr, g = 1.f + p(GAIN) * p(GAIN) * 60.f, lvl = p(LEVEL) * 1.2f / std::sqrt(g) * 1.6f;
        bool cab = pi(CAB) == 1;
        for (int c = 0; c < 2; c++) {
            pre[c].highpass(90, 0.707f, fsr); tone[c].lowpass(p(TONE), 0.707f, fsr);
            cab1[c].peak(2400, 1.2f, 5, fsr); cab2[c].lowpass(5200, 0.9f, fsr);
            float* b = c ? R : L;
            for (int i = 0; i < n; i++) {
                float x = pre[c].tick(b[i]) * g;
                x = std::tanh(x) + 0.15f * std::tanh(x * 0.3f + 0.2f) - 0.0296f;  // slight asymmetry
                x = tone[c].tick(x);
                if (cab) x = cab2[c].tick(cab1[c].tick(x));
                b[i] = x * lvl;
            }
        }
    }
};

class Phaser : public Effect {
    enum { RATE, DEPTH, FB, MIX };
    float z[2][4] = {{0}}, last[2] = {0}, ph = 0;
public:
    Phaser() {
        type = "phaser"; name = "Phaser";
        add("rate", "Rate", 0.05f, 8, 0.5f, "Hz", true);
        add("depth", "Depth", 0, 1, 0.7f, "%");
        add("fb", "Feedback", 0, 0.9f, 0.5f, "%");
        add("mix", "Mix", 0, 1, 0.5f, "%");
    }
    void reset() override { for (auto& c : z) for (float& s : c) s = 0; last[0] = last[1] = 0; }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr, inc = TAU * p(RATE) / fsr, mix = p(MIX), fb = p(FB);
        for (int i = 0; i < n; i++) {
            for (int c = 0; c < 2; c++) {
                float lfo = 0.5f + 0.5f * std::sin(ph + c * 1.2f);
                float fc = 250.f * std::pow(2.f, lfo * p(DEPTH) * 4.5f);
                float t = std::tan(PI * std::min(fc, fsr * 0.4f) / fsr), a = (t - 1.f) / (t + 1.f);
                float* b = c ? R : L;
                float x = b[i] + last[c] * fb;
                for (int k = 0; k < 4; k++) { float y = a * x + z[c][k]; z[c][k] = x - a * y; x = y; }
                last[c] = x;
                b[i] = b[i] * (1.f - mix * 0.5f) + x * mix * 0.5f;
            }
            ph += inc; if (ph > TAU) ph -= TAU;
        }
    }
};

class Tremolo : public Effect {
    enum { RATE, DEPTH, STEREO };
    float ph = 0;
public:
    Tremolo() {
        type = "tremolo"; name = "Tremolo";
        add("rate", "Rate", 0.2f, 16, 5, "Hz", true);
        add("depth", "Depth", 0, 1, 0.6f, "%");
        addChoice("stereo", "Mode", {"Mono", "Auto-Pan"}, 0);
    }
    void process(float* L, float* R, int n) override {
        float inc = TAU * p(RATE) / (float)sr, d = p(DEPTH);
        bool pan = pi(STEREO) == 1;
        for (int i = 0; i < n; i++) {
            float l = 0.5f + 0.5f * std::sin(ph);
            L[i] *= 1.f - d * l; R[i] *= 1.f - d * (pan ? 1.f - l : l);
            ph += inc; if (ph > TAU) ph -= TAU;
        }
    }
};

class Gate : public Effect {
    enum { THR, RED, ATT, HOLD, REL };
    float env = 0, g = 1; int hold = 0; bool open = true;
public:
    Gate() {
        type = "gate"; name = "Noise Gate"; canKey = true;
        add("thr", "Threshold", -80, 0, -45, "dB");
        add("red", "Reduction", 0, 80, 60, "dB");
        add("att", "Attack", 0.1f, 50, 1, "ms", true);
        add("hold", "Hold", 1, 500, 60, "ms", true);
        add("rel", "Release", 5, 1000, 120, "ms", true);
    }
    void reset() override { env = 0; g = 1; hold = 0; open = true; }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr, on = dbToLin(p(THR)), off = on * 0.63f;  // closes 4 dB lower, so it does not flutter
        float shut = dbToLin(-p(RED)), aC = std::exp(-1.f / (p(ATT) * 0.001f * fsr)), rC = std::exp(-1.f / (p(REL) * 0.001f * fsr)), fall = std::exp(-1.f / (0.01f * fsr));
        int keep = (int)(p(HOLD) * 0.001f * fsr);
        for (int i = 0; i < n; i++) {
            float x = keyL ? std::max(std::fabs(keyL[i]), std::fabs(keyR[i])) : std::max(std::fabs(L[i]), std::fabs(R[i]));
            env = std::max(x, env * fall);
            if (env >= on) { open = true; hold = keep; }
            else if (env < off && open && --hold < 0) open = false;
            float to = open ? 1.f : shut;
            g = to + (g - to) * (to > g ? aC : rC);
            L[i] *= g; R[i] *= g;
        }
    }
};

class Flanger : public Effect {
    enum { RATE, DEPTH, TIME, FB, MIX };
    DelayLine dl, dr; float ph = 0, bl = 0, br = 0;
public:
    Flanger() {
        type = "flanger"; name = "Flanger";
        add("rate", "Rate", 0.05f, 5, 0.25f, "Hz", true);
        add("depth", "Depth", 0, 1, 0.7f, "%");
        add("time", "Delay", 0.5f, 10, 2, "ms", true);
        add("fb", "Feedback", -0.9f, 0.9f, 0.5f, "%");
        add("mix", "Mix", 0, 1, 0.5f, "%");
    }
    void prepare(double s) override { sr = s; dl.resize((int)(sr * 0.025) + 8); dr.resize((int)(sr * 0.025) + 8); reset(); }
    void reset() override { dl.clear(); dr.clear(); ph = 0; bl = br = 0; }
    void process(float* L, float* R, int n) override {
        float inc = TAU * p(RATE) / (float)sr, base = p(TIME) * 0.001f * (float)sr, d = p(DEPTH) * base, fb = p(FB), mix = p(MIX);
        for (int i = 0; i < n; i++) {
            float l = dl.read(std::max(1.f, base + d * std::sin(ph))), r = dr.read(std::max(1.f, base + d * std::sin(ph + TAU / 4)));
            dl.write(L[i] + l * fb); dr.write(R[i] + r * fb);
            L[i] = L[i] * (1 - mix * 0.5f) + l * mix * 0.7f; R[i] = R[i] * (1 - mix * 0.5f) + r * mix * 0.7f;
            ph += inc; if (ph > TAU) ph -= TAU;
        }
    }
};

class DeEsser : public Effect {
    enum { FREQ, THR, AMOUNT, LISTEN };
    Biquad lo[2][2]; float gr = 0;
public:
    DeEsser() {
        type = "deess"; name = "De-Esser";
        add("freq", "From", 2000, 12000, 5500, "Hz", true);
        add("thr", "Threshold", -60, 0, -32, "dB");
        add("amount", "Most", 0, 24, 10, "dB");
        addChoice("listen", "Listen", {"Result", "S sounds"}, 0);
    }
    void reset() override { for (auto& c : lo) for (Biquad& b : c) b.reset(); gr = 0; }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr, aC = std::exp(-1.f / (0.0007f * fsr)), rC = std::exp(-1.f / (0.05f * fsr)), thr = p(THR), most = p(AMOUNT);
        for (auto& c : lo) for (Biquad& b : c) b.lowpass(p(FREQ), 0.707f, fsr);
        bool listen = pi(LISTEN) == 1;
        for (int i = 0; i < n; i++) {
            // the rest after taking the lows away: adding both again gives the exact original
            float l = lo[0][1].tick(lo[0][0].tick(L[i])), r = lo[1][1].tick(lo[1][0].tick(R[i])), hl = L[i] - l, hr = R[i] - r;
            float db = 20.f * std::log10(std::max(std::fabs(hl), std::fabs(hr)) + 1e-9f), to = clampf((db - thr) * 0.8f, 0.f, most);
            gr = to + (gr - to) * (to > gr ? aC : rC);
            float g = gr > 0.001f ? dbToLin(-gr) : 1.f;
            if (listen) { L[i] = hl * g; R[i] = hr * g; }
            else if (g != 1.f) { L[i] = l + hl * g; R[i] = r + hr * g; }
        }
    }
};

class StereoTool : public Effect {
    enum { WIDTH, MONO, GAIN, FLIP };
    Biquad hp[2];
public:
    StereoTool() {
        type = "stereo"; name = "Stereo Tool";
        add("width", "Width", 0, 2, 1, "%");
        add("mono", "Mono Below", 20, 500, 20, "Hz", true);
        add("gain", "Gain", -24, 24, 0, "dB");
        addChoice("flip", "Sides", {"Normal", "Swapped", "Invert left", "Invert right"}, 0);
    }
    void reset() override { hp[0].reset(); hp[1].reset(); }
    void process(float* L, float* R, int n) override {
        float w = p(WIDTH), g = dbToLin(p(GAIN)); int flip = pi(FLIP); bool low = p(MONO) > 20.5f;
        for (Biquad& b : hp) b.highpass(p(MONO), 0.707f, (float)sr);
        for (int i = 0; i < n; i++) {
            float l = L[i], r = R[i];
            if (flip == 1) std::swap(l, r); else if (flip == 2) l = -l; else if (flip == 3) r = -r;
            float m = (l + r) * 0.5f, s = (l - r) * 0.5f * w;
            if (low) s = hp[1].tick(hp[0].tick(s));  // nothing deep left at the sides
            L[i] = (m + s) * g; R[i] = (m - s) * g;
        }
    }
};

class Transient : public Effect {
    enum { ATTACK, SUSTAIN, GAIN };
    float pk = 0, fast = 0, slow = 0, quick = 0, lng = 0, gain = 0; int hold = 0;
public:
    Transient() {
        type = "transient"; name = "Transient Shaper";
        add("attack", "Attack", -1, 1, 0.4f, "%");
        add("sustain", "Sustain", -1, 1, 0, "%");
        add("gain", "Gain", -24, 24, 0, "dB");
    }
    void reset() override { pk = fast = slow = quick = lng = 0; gain = 0; hold = 0; }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr;
        auto c = [&](float ms) { return std::exp(-1.f / (ms * 0.001f * fsr)); };
        float a1 = c(0.5f), a2 = c(25), r = c(60), q = c(40), l = c(400), sm = c(1), dec = c(10), at = p(ATTACK), su = p(SUSTAIN), out = p(GAIN);
        for (int i = 0; i < n; i++) {
            float x = std::max(std::fabs(L[i]), std::fabs(R[i]));
            // hold each peak until the next wave has come, so that an even tone has an even level
            if (x >= pk) { pk = x; hold = (int)(0.015f * fsr); } else if (--hold < 0) pk = std::max(x, pk * dec);
            x = pk;
            fast = x + (fast - x) * (x > fast ? a1 : r); slow = x + (slow - x) * (x > slow ? a2 : r);  // apart only while a sound begins
            quick = std::max(x, x + (quick - x) * q); lng = std::max(x, x + (lng - x) * l);            // apart only while it dies away
            float d1 = clampf(20.f * std::log10((fast + 1e-5f) / (slow + 1e-5f)), 0.f, 18.f), d2 = clampf(20.f * std::log10((lng + 1e-4f) / (quick + 1e-4f)), 0.f, 18.f);
            float to = clampf(at * d1 * 1.2f + su * d2, -30.f, 18.f);
            gain = to + (gain - to) * sm;
            float g = dbToLin(gain + out);
            L[i] *= g; R[i] *= g;
        }
    }
};

class Crusher : public Effect {
    enum { BITS, DOWN, MIX };
    float hl = 0, hr = 0; int cnt = 0;
public:
    Crusher() {
        type = "crush"; name = "Bitcrusher";
        add("bits", "Bits", 3, 16, 8);
        addInt("down", "Downsample", 1, 40, 4);
        add("mix", "Mix", 0, 1, 1, "%");
    }
    void process(float* L, float* R, int n) override {
        float q = std::pow(2.f, p(BITS) - 1.f), mix = p(MIX); int down = pi(DOWN);
        for (int i = 0; i < n; i++) {
            if (cnt-- <= 0) { cnt = down - 1; hl = std::round(L[i] * q) / q; hr = std::round(R[i] * q) / q; }
            L[i] += (hl - L[i]) * mix; R[i] += (hr - R[i]) * mix;
        }
    }
};

class AutoFilter : public Effect {
    enum { MODE, CUT, RES, LRATE, LDEPTH };
    SVF f[2]; float ph = 0;
public:
    AutoFilter() {
        type = "filter"; name = "Auto Filter";
        addChoice("mode", "Type", {"Low-pass", "High-pass", "Band-pass"}, 0);
        add("cut", "Cutoff", 40, 16000, 1200, "Hz", true);
        add("res", "Resonance", 0, 1, 0.4f, "%");
        add("lrate", "LFO Rate", 0.05f, 12, 0.5f, "Hz", true);
        add("ldepth", "LFO Depth", 0, 1, 0.5f, "%");
    }
    void reset() override { f[0].reset(); f[1].reset(); }
    void process(float* L, float* R, int n) override {
        float fsr = (float)sr;
        float fc = p(CUT) * std::pow(2.f, std::sin(ph) * p(LDEPTH) * 3.f), q = 0.6f + p(RES) * p(RES) * 12.f;
        ph += TAU * p(LRATE) * n / fsr; if (ph > TAU) ph -= TAU;
        int mode = pi(MODE);
        for (int c = 0; c < 2; c++) {
            f[c].set(fc, q, fsr);
            float* b = c ? R : L;
            for (int i = 0; i < n; i++) { f[c].tick(b[i]); b[i] = mode == 0 ? f[c].lp : (mode == 1 ? f[c].hp : f[c].bp); }
        }
    }
};

class Limiter : public Effect {
    enum { CEIL, REL };
    float env = 1; DelayLine dl, dr;
    static constexpr int LOOK = 48;
public:
    Limiter() {
        type = "limiter"; name = "Limiter";
        add("ceil", "Ceiling", -12, 0, -0.5f, "dB");
        add("rel", "Release", 10, 500, 80, "ms", true);
    }
    void prepare(double s) override { sr = s; dl.resize(LOOK + 8); dr.resize(LOOK + 8); reset(); }
    void reset() override { env = 1; dl.clear(); dr.clear(); }
    void process(float* L, float* R, int n) override {
        float ceil = dbToLin(p(CEIL)), rC = 1.f - std::exp(-1.f / (p(REL) * 0.001f * (float)sr));
        for (int i = 0; i < n; i++) {
            float pk = std::max(std::fabs(L[i]), std::fabs(R[i]));
            float g = pk > ceil ? ceil / pk : 1.f;
            if (g < env) env += (g - env) * 0.12f; else env += (g - env) * rC;
            dl.write(L[i]); dr.write(R[i]);
            L[i] = clampf(dl.read(LOOK) * env, -ceil, ceil);
            R[i] = clampf(dr.read(LOOK) * env, -ceil, ceil);
        }
    }
};

}  // namespace

const std::vector<TypeInfo>& effectTypes() {
    static const std::vector<TypeInfo> t{
        {"eq", "Channel EQ"},   {"comp", "Compressor"}, {"reverb", "Room Reverb"}, {"delay", "Tempo Delay"},
        {"chorus", "Chorus"},   {"drive", "Amp Drive"}, {"phaser", "Phaser"},      {"tremolo", "Tremolo"},
        {"flanger", "Flanger"}, {"filter", "Auto Filter"}, {"crush", "Bitcrusher"},
        {"gate", "Noise Gate"}, {"deess", "De-Esser"},  {"transient", "Transient Shaper"}, {"stereo", "Stereo Tool"},
        {"limiter", "Limiter"}};
    return t;
}

std::unique_ptr<Effect> makeEffect(const std::string& type) {
    if (type == "eq") return std::make_unique<EQ>();
    if (type == "comp") return std::make_unique<Compressor>();
    if (type == "reverb") return std::make_unique<Reverb>();
    if (type == "delay") return std::make_unique<Delay>();
    if (type == "chorus") return std::make_unique<Chorus>();
    if (type == "drive") return std::make_unique<Drive>();
    if (type == "phaser") return std::make_unique<Phaser>();
    if (type == "tremolo") return std::make_unique<Tremolo>();
    if (type == "filter") return std::make_unique<AutoFilter>();
    if (type == "crush") return std::make_unique<Crusher>();
    if (type == "flanger") return std::make_unique<Flanger>();
    if (type == "gate") return std::make_unique<Gate>();
    if (type == "deess") return std::make_unique<DeEsser>();
    if (type == "transient") return std::make_unique<Transient>();
    if (type == "stereo") return std::make_unique<StereoTool>();
    if (type == "limiter") return std::make_unique<Limiter>();
    return nullptr;
}
