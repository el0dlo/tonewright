// CLAP plugins.
#include "host.h"
#include <QSocketNotifier>
#include <QTimer>
#include <clap/clap.h>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <map>
#include <thread>
#include <unordered_map>

namespace {
const std::thread::id mainThread = std::this_thread::get_id();
thread_local bool inAudio = false;  // this thread is acting as the plugin's audio thread
struct AudioScope { bool was = inAudio; AudioScope() { inAudio = true; } ~AudioScope() { inAudio = was; } };

// A .clap file, shared by all plugins that come from it.
struct ClapFile {
    void* lib = nullptr;
    const clap_plugin_entry_t* entry = nullptr;
    const clap_plugin_factory_t* factory = nullptr;
    ~ClapFile() { if (factory) entry->deinit(); if (lib) dlclose(lib); }
    static std::shared_ptr<ClapFile> open(const std::string& path, std::string* err) {
        static std::map<std::string, std::weak_ptr<ClapFile>> files;
        if (auto f = files[path].lock()) return f;
        auto f = std::make_shared<ClapFile>();
        f->lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!f->lib) { if (err) *err = dlerror(); return nullptr; }
        f->entry = (const clap_plugin_entry_t*)dlsym(f->lib, "clap_entry");
        if (!f->entry || !clap_version_is_compatible(f->entry->clap_version) || !f->entry->init(path.c_str())) { if (err) *err = "this is not a CLAP plugin that can be used here"; return nullptr; }
        f->factory = (const clap_plugin_factory_t*)f->entry->get_factory(CLAP_PLUGIN_FACTORY_ID);
        if (!f->factory) { f->entry->deinit(); if (err) *err = "no plugins inside"; return nullptr; }
        files[path] = f;
        return f;
    }
};

bool has(const char* const* features, const char* what) {
    for (; features && *features; features++) if (!strcmp(*features, what)) return true;
    return false;
}

class ClapHost : public Hosted {
public:
    ClapHost(std::shared_ptr<ClapFile> f) : file(std::move(f)) {
        host.clap_version = CLAP_VERSION; host.host_data = this;
        host.name = "Tonewright Studio"; host.vendor = "Tonewright"; host.url = "https://github.com/el0dlo/tonewright"; host.version = "1";
        host.get_extension = [](const clap_host_t*, const char* id) { return extension(id); };
        host.request_restart = [](const clap_host_t* h) { self(h).wantRestart = true; };
        host.request_process = [](const clap_host_t*) {};
        host.request_callback = [](const clap_host_t* h) { self(h).wantCallback = true; };
    }

    ~ClapHost() override {
        closeEditor();
        if (!p) return;
        deactivate();
        p->destroy(p);
        for (auto& t : timers) delete t.second;
        for (auto& n : fds) dropFd(n.second);
    }

    bool init(const std::string& id, std::string* err) {
        p = file->factory->create_plugin(file->factory, &host, id.c_str());
        if (!p) { if (err) *err = "the plugin could not be created"; return false; }
        if (!p->init(p)) { p->destroy(p); p = nullptr; if (err) *err = "the plugin did not start"; return false; }
        auto ext = [&](const char* name) { return p->get_extension(p, name); };
        xParams = (const clap_plugin_params_t*)ext(CLAP_EXT_PARAMS);
        xState = (const clap_plugin_state_t*)ext(CLAP_EXT_STATE);
        xLatency = (const clap_plugin_latency_t*)ext(CLAP_EXT_LATENCY);
        xGui = (const clap_plugin_gui_t*)ext(CLAP_EXT_GUI);
        xTimer = (const clap_plugin_timer_support_t*)ext(CLAP_EXT_TIMER_SUPPORT);
        xFd = (const clap_plugin_posix_fd_support_t*)ext(CLAP_EXT_POSIX_FD_SUPPORT);
        auto* ports = (const clap_plugin_audio_ports_t*)ext(CLAP_EXT_AUDIO_PORTS);
        for (bool in : {true, false}) {
            auto& list = in ? ins : outs;
            for (uint32_t i = 0; ports && i < ports->count(p, in); i++) {
                clap_audio_port_info_t a{};
                list.push_back(ports->get(p, i, in, &a) ? std::max(1u, a.channel_count) : 2);
            }
        }
        if (outs.empty()) { if (err) *err = "the plugin makes no sound"; return false; }
        keyed = ins.size() > 1;
        size_t channels = 0;
        for (uint32_t c : ins) channels += c;
        for (uint32_t c : outs) channels += c;
        audio.assign(channels * BLOCK, 0.f); chan.resize(channels);
        for (size_t i = 0; i < channels; i++) chan[i] = &audio[i * BLOCK];
        size_t at = 0;
        for (auto* l : {&ins, &outs}) for (uint32_t c : *l) { clap_audio_buffer_t b{}; b.data32 = &chan[at]; b.channel_count = c; (l == &ins ? inBuf : outBuf).push_back(b); at += c; }
        if (auto* notes = (const clap_plugin_note_ports_t*)ext(CLAP_EXT_NOTE_PORTS)) {
            clap_note_port_info_t n{};
            if (notes->count(p, true) && notes->get(p, 0, true, &n)) { takesNotes = true; plainMidi = !(n.supported_dialects & CLAP_NOTE_DIALECT_CLAP); }
        }
        for (uint32_t i = 0; xParams && i < xParams->count(p); i++) {
            clap_param_info_t c{};
            if (!xParams->get_info(p, i, &c) || (c.flags & (CLAP_PARAM_IS_READONLY | CLAP_PARAM_IS_HIDDEN)) || !(c.max_value > c.min_value)) continue;
            Param q;
            q.id = std::to_string(c.id);
            q.name = c.name;
            q.min = (float)c.min_value; q.max = (float)c.max_value; q.def = (float)c.default_value; q.integer = c.flags & CLAP_PARAM_IS_STEPPED;
            double v = c.default_value; xParams->get_value(p, c.id, &v); q.v = (float)v;
            index[c.id] = (int)params.size();
            ids.push_back(c.id); cookies.push_back(c.cookie);
            params.push_back(std::move(q));
        }
        evs.reserve(params.size() + 1100);
        return true;
    }

    std::string text(int i, float v) override {
        char s[256] = "";
        if (!xParams->value_to_text(p, ids[(size_t)i], v, s, sizeof(s))) snprintf(s, sizeof(s), "%.3g", v);
        return s;
    }

    // ---- window ----
    bool hasEditor() const override { return xGui && xGui->is_api_supported(p, CLAP_WINDOW_API_X11, false); }

    bool openEditor(std::string* err) override {
        if (window) { window->show(); return true; }
        if (!HostWindow::available(err)) return false;
        if (!hasEditor() || !xGui->create(p, CLAP_WINDOW_API_X11, false)) { if (err) *err = "The plugin has no window of its own."; return false; }
        xGui->set_scale(p, 1);
        uint32_t w = 640, h = 480;
        xGui->get_size(p, &w, &h);
        window = std::make_unique<HostWindow>(info.name, (int)w, (int)h);
        window->setResizable(xGui->can_resize(p));
        clap_window_t parent{}; parent.api = CLAP_WINDOW_API_X11; parent.x11 = window->id();
        if (!xGui->set_parent(p, &parent)) { xGui->destroy(p); window.reset(); if (err) *err = "The plugin could not open its window."; return false; }
        window->closed = [this] { closeEditor(); };
        window->resized = [this](int nw, int nh) {
            uint32_t a = (uint32_t)nw, b = (uint32_t)nh;
            if (xGui->can_resize(p) && xGui->adjust_size(p, &a, &b)) xGui->set_size(p, a, b);
        };
        window->show();
        xGui->show(p);
        return true;
    }

    void closeEditor() override {
        if (!window) return;
        xGui->hide(p); xGui->destroy(p);
        window.reset();
        stateChanged = true; edited = true;
    }

    void idle() override {
        if (wantCallback.exchange(false)) p->on_main_thread(p);
        if (wantRestart.exchange(false) && rate > 0) start(rate);
        if (wantRefresh.exchange(false)) refresh(true);
        if (guiClosed.exchange(false)) closeEditor();
        // without sound running nobody else collects what is changed in the plugin's window
        if (++quiet > 8 && xParams && xParams->flush && running.try_lock()) {
            { AudioScope a; evs.clear(); xParams->flush(p, &inList, &outList); }
            running.unlock();
        }
    }

protected:
    bool activate(double sr) override {
        deactivate();
        if (!p->activate(p, sr, 1, BLOCK)) return false;
        active = true;
        delay = xLatency ? (int)std::min(1u << 17, xLatency->get(p)) : 0;
        AudioScope a;
        p->reset(p);
        started = p->start_processing(p);
        return started;
    }

    void process(const float* const in[2], const float* const key[2], float* const out[2], int n, const std::vector<HostEvent>& events, const SongPos& pos, double tempo) override {
        AudioScope scope;
        quiet = 0;
        for (size_t b = 0; b < inBuf.size(); b++) {
            uint32_t c = inBuf[b].channel_count;
            const float* const* src = b == 0 ? in : key;
            for (uint32_t k = 0; k < c; k++) {
                float* d = inBuf[b].data32[k];
                if (b > 1 || k > 1) std::memset(d, 0, sizeof(float) * (size_t)n);
                else if (c == 1) for (int i = 0; i < n; i++) d[i] = 0.5f * (src[0][i] + src[1][i]);
                else std::memcpy(d, src[k], sizeof(float) * (size_t)n);
            }
        }
        for (auto& b : outBuf) for (uint32_t k = 0; k < b.channel_count; k++) std::memset(b.data32[k], 0, sizeof(float) * (size_t)n);
        evs.clear();
        for (const HostEvent& e : events) add(e);
        clap_event_transport_t t{};
        t.header = {sizeof(t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0};
        t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_SECONDS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE | (pos.playing ? CLAP_TRANSPORT_IS_PLAYING : 0);
        t.song_pos_beats = (clap_beattime)std::llround(pos.beat * CLAP_BEATTIME_FACTOR);
        t.song_pos_seconds = (clap_sectime)std::llround(pos.beat * 60 / tempo * CLAP_SECTIME_FACTOR);
        t.tempo = tempo; t.bar_start = (clap_beattime)std::llround(pos.barBeat * CLAP_BEATTIME_FACTOR); t.bar_number = pos.bar;
        t.tsig_num = (uint16_t)pos.num; t.tsig_denom = (uint16_t)pos.den;
        clap_process_t c{};
        c.steady_time = steady; c.frames_count = (uint32_t)n; c.transport = &t;
        c.audio_inputs = inBuf.data(); c.audio_outputs = outBuf.data();
        c.audio_inputs_count = (uint32_t)inBuf.size(); c.audio_outputs_count = (uint32_t)outBuf.size();
        c.in_events = &inList; c.out_events = &outList;
        clap_process_status s = p->process(p, &c);
        steady += n;
        const clap_audio_buffer_t& o = outBuf[0];
        for (int k = 0; k < 2; k++) {
            if (s == CLAP_PROCESS_ERROR) std::memset(out[k], 0, sizeof(float) * (size_t)n);
            else std::memcpy(out[k], o.data32[std::min<uint32_t>((uint32_t)k, o.channel_count - 1)], sizeof(float) * (size_t)n);
        }
    }

    QByteArray save() override {
        QByteArray d;
        clap_ostream_t s{&d, [](const clap_ostream_t* s, const void* b, uint64_t n) -> int64_t { ((QByteArray*)s->ctx)->append((const char*)b, (qsizetype)n); return (int64_t)n; }};
        if (xState && xState->save(p, &s)) return d;
        return {};
    }

    bool load(const QByteArray& d) override {
        struct Reader { const QByteArray& d; qsizetype at; } r{d, 0};
        clap_istream_t s{&r, [](const clap_istream_t* s, void* b, uint64_t n) -> int64_t {
            auto& r = *(Reader*)s->ctx;
            qsizetype k = std::min<qsizetype>((qsizetype)n, r.d.size() - r.at);
            std::memcpy(b, r.d.constData() + r.at, (size_t)k); r.at += k;
            return k;
        }};
        bool ok = xState && xState->load(p, &s);
        refresh(false);
        wantRefresh = false;
        return ok;
    }

private:
    static ClapHost& self(const clap_host_t* h) { return *(ClapHost*)h->host_data; }

    // Reads all values back from the plugin; as the user's edits when it changed them by itself (choosing a preset).
    void refresh(bool tell) {
        for (size_t i = 0; i < params.size(); i++) {
            double v = 0;
            if (!xParams->get_value(p, ids[i], &v)) continue;
            if (tell && (float)v != sent[i]) report((int)i, (float)v);
            else if (!tell && i < sent.size()) sent[i] = (float)v;
        }
        if (tell) { stateChanged = true; edited = true; }
    }

    void deactivate() {
        if (!active) return;
        if (started) { AudioScope a; p->stop_processing(p); }
        started = active = false;
        p->deactivate(p);
    }

    union Event { clap_event_header_t header; clap_event_note_t note; clap_event_note_expression_t bend; clap_event_param_value_t param; clap_event_midi_t midi; };

    void add(const HostEvent& e) {
        if (evs.size() >= evs.capacity()) return;
        Event x; std::memset(&x, 0, sizeof(x));
        auto header = [&](size_t size, int type) { x.header = {(uint32_t)size, 0, CLAP_CORE_EVENT_SPACE_ID, (uint16_t)type, CLAP_EVENT_IS_LIVE}; };
        if (e.kind == HostEvent::Parameter) {
            header(sizeof(x.param), CLAP_EVENT_PARAM_VALUE);
            x.param.param_id = ids[(size_t)e.index]; x.param.cookie = cookies[(size_t)e.index];
            x.param.note_id = -1; x.param.port_index = -1; x.param.channel = -1; x.param.key = -1; x.param.value = e.value;
        } else if (!takesNotes) return;
        else if (plainMidi) {
            header(sizeof(x.midi), CLAP_EVENT_MIDI);
            if (e.kind == HostEvent::Bend) {  // the usual range of two semitones
                int v = std::max(0, std::min(16383, (int)std::lround(8192 + e.value / 2 * 8192)));
                x.midi.data[0] = 0xE0; x.midi.data[1] = (uint8_t)(v & 127); x.midi.data[2] = (uint8_t)(v >> 7);
            } else { x.midi.data[0] = e.kind == HostEvent::NoteOn ? 0x90 : 0x80; x.midi.data[1] = (uint8_t)e.index; x.midi.data[2] = e.kind == HostEvent::NoteOn ? (uint8_t)std::max(1, (int)std::lround(e.value * 127)) : 0; }
        } else if (e.kind == HostEvent::Bend) {
            header(sizeof(x.bend), CLAP_EVENT_NOTE_EXPRESSION);
            x.bend.expression_id = CLAP_NOTE_EXPRESSION_TUNING; x.bend.note_id = -1; x.bend.port_index = 0; x.bend.channel = 0; x.bend.key = -1; x.bend.value = e.value;
        } else {
            header(sizeof(x.note), e.kind == HostEvent::NoteOn ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF);
            x.note.note_id = -1; x.note.key = (int16_t)e.index; x.note.velocity = e.value;
        }
        evs.push_back(x);
    }

    // ---- what plugins can ask the studio for ----
    static const void* extension(const char* id) {
        static const clap_host_log_t log{[](const clap_host_t*, clap_log_severity, const char*) {}};
        static const clap_host_thread_check_t threads{[](const clap_host_t*) { return std::this_thread::get_id() == mainThread && !inAudio; }, [](const clap_host_t*) { return inAudio; }};
        static const clap_host_params_t params{
            [](const clap_host_t* h, clap_param_rescan_flags) { self(h).wantRefresh = true; }, [](const clap_host_t*, clap_id, clap_param_clear_flags) {}, [](const clap_host_t*) {}};
        static const clap_host_state_t state{[](const clap_host_t* h) { self(h).stateChanged = true; self(h).edited = true; }};
        static const clap_host_latency_t latency{[](const clap_host_t* h) { ClapHost& c = self(h); if (c.xLatency) c.delay = (int)c.xLatency->get(c.p); c.latencyChanged = true; }};
        static const clap_host_gui_t gui{
            [](const clap_host_t* h) { ClapHost& c = self(h); if (c.window) c.window->setResizable(c.xGui->can_resize(c.p)); },
            [](const clap_host_t* h, uint32_t w, uint32_t he) { ClapHost& c = self(h); if (c.window) c.window->resize((int)w, (int)he); return (bool)c.window; },
            [](const clap_host_t* h) { ClapHost& c = self(h); if (c.window) c.window->show(); return (bool)c.window; },
            [](const clap_host_t*) { return false; },
            [](const clap_host_t* h, bool) { self(h).guiClosed = true; }};
        static const clap_host_timer_support_t timer{
            [](const clap_host_t* h, uint32_t ms, clap_id* id) {
                ClapHost& c = self(h);
                clap_id n = *id = ++c.lastTimer;
                auto* t = new QTimer; t->start((int)std::max(10u, ms)); c.timers[n] = t;
                QObject::connect(t, &QTimer::timeout, t, [&c, n] { if (c.xTimer) c.xTimer->on_timer(c.p, n); });
                return true;
            },
            [](const clap_host_t* h, clap_id id) { ClapHost& c = self(h); auto it = c.timers.find(id); if (it == c.timers.end()) return false; it->second->stop(); it->second->deleteLater(); c.timers.erase(it); return true; }};
        static const clap_host_posix_fd_support_t fd{
            [](const clap_host_t* h, int fd, clap_posix_fd_flags_t f) { ClapHost& c = self(h); if (c.fds.count(fd)) return false; c.watch(fd, f); return true; },
            [](const clap_host_t* h, int fd, clap_posix_fd_flags_t f) { ClapHost& c = self(h); auto it = c.fds.find(fd); if (it == c.fds.end()) return false; dropFd(it->second); c.watch(fd, f); return true; },
            [](const clap_host_t* h, int fd) { ClapHost& c = self(h); auto it = c.fds.find(fd); if (it == c.fds.end()) return false; dropFd(it->second); c.fds.erase(it); return true; }};
        static const clap_host_note_ports_t notes{[](const clap_host_t*) -> uint32_t { return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; }, [](const clap_host_t*, uint32_t) {}};
        static const clap_host_audio_ports_t ports{[](const clap_host_t*, uint32_t) { return false; }, [](const clap_host_t*, uint32_t) {}};
        static const std::pair<const char*, const void*> known[] = {
            {CLAP_EXT_LOG, &log}, {CLAP_EXT_THREAD_CHECK, &threads}, {CLAP_EXT_PARAMS, &params}, {CLAP_EXT_STATE, &state}, {CLAP_EXT_LATENCY, &latency}, {CLAP_EXT_GUI, &gui},
            {CLAP_EXT_TIMER_SUPPORT, &timer}, {CLAP_EXT_POSIX_FD_SUPPORT, &fd}, {CLAP_EXT_NOTE_PORTS, &notes}, {CLAP_EXT_AUDIO_PORTS, &ports}};
        for (auto& k : known) if (!strcmp(k.first, id)) return k.second;
        return nullptr;
    }

    using Watch = std::vector<QSocketNotifier*>;
    static void dropFd(Watch& w) { for (auto* n : w) { n->setEnabled(false); n->deleteLater(); } w.clear(); }
    void watch(int fd, clap_posix_fd_flags_t flags) {
        Watch w;
        for (auto [flag, type] : {std::pair(CLAP_POSIX_FD_READ, QSocketNotifier::Read), std::pair(CLAP_POSIX_FD_WRITE, QSocketNotifier::Write), std::pair(CLAP_POSIX_FD_ERROR, QSocketNotifier::Exception)}) {
            if (!(flags & (uint32_t)flag)) continue;
            auto* n = new QSocketNotifier(fd, type);
            QObject::connect(n, &QSocketNotifier::activated, n, [this, fd, f = (clap_posix_fd_flags_t)flag] { if (xFd) xFd->on_fd(p, fd, f); });
            w.push_back(n);
        }
        fds[fd] = w;
    }

    std::shared_ptr<ClapFile> file;
    clap_host_t host{};
    const clap_plugin_t* p = nullptr;
    const clap_plugin_params_t* xParams = nullptr; const clap_plugin_state_t* xState = nullptr; const clap_plugin_latency_t* xLatency = nullptr;
    const clap_plugin_gui_t* xGui = nullptr; const clap_plugin_timer_support_t* xTimer = nullptr; const clap_plugin_posix_fd_support_t* xFd = nullptr;
    std::vector<uint32_t> ins, outs;  // channels of every input and output
    std::vector<float> audio; std::vector<float*> chan;
    std::vector<clap_audio_buffer_t> inBuf, outBuf;
    std::vector<clap_id> ids; std::vector<void*> cookies; std::unordered_map<clap_id, int> index;
    std::vector<Event> evs;
    clap_input_events_t inList{this, [](const clap_input_events_t* l) { return (uint32_t)((ClapHost*)l->ctx)->evs.size(); }, [](const clap_input_events_t* l, uint32_t i) -> const clap_event_header_t* { return &((ClapHost*)l->ctx)->evs[i].header; }};
    clap_output_events_t outList{this, [](const clap_output_events_t* l, const clap_event_header_t* e) {
        auto& c = *(ClapHost*)l->ctx;
        if (e->space_id != CLAP_CORE_EVENT_SPACE_ID || e->type != CLAP_EVENT_PARAM_VALUE) return true;
        auto* v = (const clap_event_param_value_t*)e;
        auto it = c.index.find(v->param_id);
        if (it != c.index.end()) c.report(it->second, (float)v->value);
        return true;
    }};
    bool takesNotes = false, plainMidi = false, active = false, started = false;
    int64_t steady = 0;
    std::atomic<int> quiet{0};
    std::atomic<bool> wantRestart{false}, wantCallback{false}, wantRefresh{false}, guiClosed{false};
    clap_id lastTimer = 0;
    std::map<clap_id, QTimer*> timers;
    std::map<int, Watch> fds;
};
}  // namespace

std::shared_ptr<Hosted> loadClap(const PluginInfo& i, std::string* err) {
    auto f = ClapFile::open(i.path, err);
    if (!f) return nullptr;
    auto h = std::make_shared<ClapHost>(f);
    return h->init(i.id, err) ? h : nullptr;
}

std::vector<PluginInfo> scanClap(const std::string& path, std::string* err) {
    std::vector<PluginInfo> out;
    auto f = ClapFile::open(path, err);
    if (!f) return out;
    static std::shared_ptr<ClapFile> keep; keep = f;
    for (uint32_t i = 0; i < f->factory->get_plugin_count(f->factory); i++) {
        const clap_plugin_descriptor_t* d = f->factory->get_plugin_descriptor(f->factory, i);
        if (!d || !d->id || !clap_version_is_compatible(d->clap_version)) continue;
        bool inst = has(d->features, CLAP_PLUGIN_FEATURE_INSTRUMENT);
        if (!inst && !has(d->features, CLAP_PLUGIN_FEATURE_AUDIO_EFFECT) && (has(d->features, CLAP_PLUGIN_FEATURE_NOTE_EFFECT) || has(d->features, CLAP_PLUGIN_FEATURE_ANALYZER))) continue;
        out.push_back({"clap", path, d->id, d->name ? d->name : d->id, d->vendor ? d->vendor : "", d->version ? d->version : "", inst});
    }
    return out;
}
