// Outside plugins (CLAP, LV2 and VST3).
//
// Hosted is one running plugin, whatever its format. The engine only sees HostedInstrument and HostedEffect, thin wrappers
// around it. Undo replaces the wrappers but keeps the running plugin, so stepping back does not reload it.
#pragma once
#include "plugin.h"
#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

struct PluginInfo {
    std::string format;  // "clap", "lv2" or "vst3"
    std::string path;    // file or bundle; empty for LV2, which finds plugins by id
    std::string id, name, vendor, version;
    bool instrument = false;
};

struct HostEvent {
    enum Kind : uint8_t { NoteOn, NoteOff, Bend, Parameter } kind;
    int index;    // key or parameter
    float value;  // velocity, semitones or parameter value
};

class HostWindow;

class Hosted {
public:
    static constexpr int BLOCK = 64;  // the engine never asks for more frames at once
    virtual ~Hosted() {}
    PluginInfo info;
    std::vector<Param> params;     // what can be changed, with the values the plugin started with
    std::vector<float> sent;       // the value of each parameter the plugin has now
    bool keyed = false;            // has an input for another track (sidechain)
    double rate = 0;               // sample rate it is running at, 0 = not running

    // ---- main thread ----
    bool start(double sr);         // (re)starts it: also forgets echoes and ringing notes
    virtual std::string text(int i, float v) = 0;
    virtual bool hasEditor() const = 0;
    virtual bool openEditor(std::string* err) = 0;
    virtual void closeEditor() = 0;
    bool editorOpen() const { return (bool)window; }
    virtual void idle() = 0;       // about 30 times a second
    QByteArray state();            // everything it needs to sound the same again, as base64 text
    bool setState(const QByteArray& text);
    // Changes the plugin made by itself or in its own window since the last call.
    bool takeEdits(std::vector<std::pair<int, float>>& out);

    // ---- any thread ----
    // Plays the next frames. Without input the plugin gets silence. Returns false if it is busy with something else.
    bool run(const float* inL, const float* inR, const float* keyL, const float* keyR, float* outL, float* outR, int n,
             const std::vector<HostEvent>& events, const SongPos& pos, double tempo);
    int latency() const { return delay.load(); }
    std::atomic<bool> stateChanged{true}, latencyChanged{false}, edited{false};

protected:
    virtual bool activate(double sr) = 0;  // stop first if running; sets delay
    virtual void process(const float* const in[2], const float* const key[2], float* const out[2], int n, const std::vector<HostEvent>& ev, const SongPos& pos, double tempo) = 0;
    virtual QByteArray save() = 0;
    virtual bool load(const QByteArray& data) = 0;  // also refreshes `sent`
    void report(int i, float v);  // the plugin changed one of its parameters
    std::atomic<int> delay{0};
    std::mutex running;           // held while it plays, starts or loads
    std::unique_ptr<HostWindow> window;
private:
    QByteArray stateText;
    std::mutex editMtx;
    std::vector<std::pair<int, float>> edits;
};

// Starts a plugin. nullptr and a reason if that is not possible.
std::shared_ptr<Hosted> loadHosted(const PluginInfo& info, std::string* err);
std::shared_ptr<Hosted> loadClap(const PluginInfo& info, std::string* err);
std::shared_ptr<Hosted> loadLv2(const PluginInfo& info, std::string* err);
std::shared_ptr<Hosted> loadVst3(const PluginInfo& info, std::string* err);
// Lists the plugins in one file (LV2: all installed ones). Loads their code, so it runs in a process of its own.
// `err` gets the reason if the file cannot be used at all.
std::vector<PluginInfo> scanClap(const std::string& path, std::string* err);
std::vector<PluginInfo> scanLv2();
std::vector<PluginInfo> scanVst3(const std::string& path, std::string* err);
int scanMain(int argc, char** argv);  // tonewright --scan-plugin <format> <path> <result file>
bool hostSupports(const std::string& format);  // built in?

// What a track's instrument or effect needs to know when it is an outside plugin.
class HostedPart {
public:
    std::shared_ptr<Hosted> host;  // empty when the plugin could not be found; the settings are kept in `lost`
    QJsonObject lost;
    int instance = 0;              // number in the project, by which undo finds the running plugin
    QJsonObject toJson(const Plugin& p) const;
protected:
    bool keepRunning = false;      // taken over while playing: do not restart it
    std::vector<HostEvent> events;
    void setup(Plugin& p);
    void prepareHost(double sr);
    void collect(Plugin& p);       // queues changed parameters
    friend class Hosts;
};

class HostedInstrument : public Instrument, public HostedPart {
public:
    void prepare(double s) override { sr = s; prepareHost(s); }
    int latency() const override { return host ? host->latency() : 0; }
    void noteOn(int note, float vel) override;
    void noteOff(int note) override;
    void allOff() override;
    void render(float* L, float* R, int n) override;
private:
    bool held[128] = {false};
    float bent = 0;
};

class HostedEffect : public Effect, public HostedPart {
public:
    void prepare(double s) override { sr = s; prepareHost(s); }
    int latency() const override { return host ? host->latency() : 0; }
    void process(float* L, float* R, int n) override;
};

HostedPart* hostedPart(Plugin* p);  // nullptr for the built-in ones

// The running plugins of one project.
class Hosts {
public:
    bool disabled = false;  // open projects without their outside plugins
    double rate = 48000;    // sample rate to start them at
    std::unique_ptr<Instrument> instrument(const QJsonObject& o, std::string* err);
    std::unique_ptr<Effect> effect(const QJsonObject& o, std::string* err);
    static QJsonObject json(const PluginInfo& i);  // for a plugin that is added now
    void beginLoad() { taken.clear(); }            // before reading a project
private:
    std::vector<std::pair<int, std::weak_ptr<Hosted>>> known;
    std::vector<int> taken;
    int last = 0;
    void attach(Plugin& p, HostedPart& part, const QJsonObject& o, std::string* err);
};

// Installed plugins, found in the background and remembered between runs.
class PluginList : public QObject {
    Q_OBJECT
public:
    static PluginList& get();
    std::vector<PluginInfo> plugins;
    struct Broken { QString file, why; };
    std::vector<Broken> broken;       // files that crashed, hung or could not be read
    void scan(bool everything = false);  // only looks at new and changed files unless `everything`
    bool scanning() const { return active > 0 || !queue.empty(); }
signals:
    void changed();
private:
    struct Job { std::string format, path; };
    QList<Job> queue;
    int active = 0;
    QJsonObject cache;
    void next();
    void collect();
    static QString cacheFile();
};

// Top-level window for a plugin's own controls. Plugins on Linux draw with X11, also on a Wayland desktop.
class HostWindow {
public:
    static bool available(std::string* err);
    HostWindow(const std::string& title, int w, int h);
    ~HostWindow();
    unsigned long id() const;
    void* display() const;
    void setTitle(const std::string& t);
    void setResizable(bool on);
    void resize(int w, int h);
    void fitContent();  // takes the size of the plugin's own window inside, for plugins that do not tell theirs
    void show();
    std::function<void()> closed;             // the user closed it
    std::function<void(int, int)> resized;    // by the user
    struct Impl;
private:
    std::unique_ptr<Impl> d;
};
