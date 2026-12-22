// Plugin model: every built-in instrument and effect exposes a flat parameter list
// that the UI renders generically and the project file stores by id.
#pragma once
#include <memory>
#include <string>
#include <vector>

struct Param {
    std::string id, name;
    float min = 0, max = 1, def = 0, v = 0;
    std::string unit;
    bool log = false, integer = false;
    std::vector<std::string> choices;
};

class Plugin {
public:
    virtual ~Plugin() {}
    std::string type, name;
    std::vector<Param> params;
    double sr = 48000, tempo = 120;

    virtual void prepare(double sampleRate) { sr = sampleRate; reset(); }
    virtual void reset() {}

    int find(const std::string& id) const {
        for (size_t i = 0; i < params.size(); i++) if (params[i].id == id) return (int)i;
        return -1;
    }
    void set(const std::string& id, float v) {
        int i = find(id);
        if (i >= 0) params[i].v = v < params[i].min ? params[i].min : (v > params[i].max ? params[i].max : v);
    }

protected:
    int add(const char* id, const char* nm, float mn, float mx, float df, const char* unit = "", bool lg = false) {
        Param p; p.id = id; p.name = nm; p.min = mn; p.max = mx; p.def = p.v = df; p.unit = unit; p.log = lg;
        params.push_back(p);
        return (int)params.size() - 1;
    }
    int addInt(const char* id, const char* nm, int mn, int mx, int df) {
        int i = add(id, nm, (float)mn, (float)mx, (float)df);
        params[i].integer = true;
        return i;
    }
    int addChoice(const char* id, const char* nm, std::vector<std::string> ch, int df) {
        int i = add(id, nm, 0, (float)ch.size() - 1, (float)df);
        params[i].integer = true;
        params[i].choices = std::move(ch);
        return i;
    }
    float p(int i) const { return params[i].v; }
    int pi(int i) const { return (int)(params[i].v + 0.5f); }
};

struct AudioData;

class Instrument : public Plugin {
public:
    float bend = 0;  // pitch bend in semitones, set by the engine
    std::shared_ptr<AudioData> sample;  // used by sample-based instruments; swap it under the engine lock
    virtual void noteOn(int note, float vel) = 0;
    virtual void noteOff(int note) = 0;
    virtual void allOff() = 0;
    virtual void render(float* L, float* R, int n) = 0;  // adds into L/R
};

class Effect : public Plugin {
public:
    bool bypass = false;
    virtual void process(float* L, float* R, int n) = 0;  // in place
};

struct TypeInfo { std::string type, name; };
const std::vector<TypeInfo>& instrumentTypes();
const std::vector<TypeInfo>& effectTypes();
std::unique_ptr<Instrument> makeInstrument(const std::string& type);
std::unique_ptr<Effect> makeEffect(const std::string& type);
const char* drumName(int note);  // nullptr when the note has no drum mapped
