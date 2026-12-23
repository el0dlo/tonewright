// LV2 plugins, found and described by the lilv library.
#include "host.h"
#ifndef TONEWRIGHT_LV2
std::shared_ptr<Hosted> loadLv2(const PluginInfo&, std::string* err) { if (err) *err = "this version was built without LV2"; return nullptr; }
std::vector<PluginInfo> scanLv2() { return {}; }
#else
#include <QTimer>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <dlfcn.h>
#include <lilv/lilv.h>
#include <lv2/atom/forge.h>
#include <lv2/atom/util.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/instance-access/instance-access.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/port-props/port-props.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/ui/ui.h>
#include <lv2/units/units.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>
#include <thread>
#include <unordered_map>

namespace {
// Numbers for the names used by LV2, shared by all plugins.
struct Names {
    std::mutex m; std::unordered_map<std::string, LV2_URID> ids; std::vector<std::unique_ptr<std::string>> list;
    LV2_URID map(const char* s) { std::lock_guard<std::mutex> lk(m); auto i = ids.find(s); if (i != ids.end()) return i->second; list.push_back(std::make_unique<std::string>(s)); return ids[s] = (LV2_URID)list.size(); }
    const char* unmap(LV2_URID u) { std::lock_guard<std::mutex> lk(m); return u > 0 && u <= list.size() ? list[u - 1]->c_str() : nullptr; }
    LV2_URID_Map mapper{this, [](LV2_URID_Map_Handle h, const char* s) { return ((Names*)h)->map(s); }};
    LV2_URID_Unmap unmapper{this, [](LV2_URID_Unmap_Handle h, LV2_URID u) { return ((Names*)h)->unmap(u); }};
};
Names& names() { static Names n; return n; }

struct World {
    LilvWorld* w = lilv_world_new();
    World() { lilv_world_load_all(w); }
    const LilvPlugins* all() { return lilv_world_get_all_plugins(w); }
};
World& world() { static World w; return w; }

struct Node {  // a name or value of the lilv library
    LilvNode* n;
    Node(const char* uri) : n(lilv_new_uri(world().w, uri)) {}
    ~Node() { lilv_node_free(n); }
    operator const LilvNode*() const { return n; }
};

bool usable(const LilvPlugin* p) {
    static const char* const known[] = {LV2_URID__map, LV2_URID__unmap, LV2_OPTIONS__options, LV2_BUF_SIZE__boundedBlockLength, LV2_WORKER__schedule, LV2_STATE__loadDefaultState, LV2_CORE__isLive, LV2_CORE__inPlaceBroken,
                                        LV2_CORE__hardRTCapable, LV2_STATE__threadSafeRestore};
    LilvNodes* need = lilv_plugin_get_required_features(p);
    bool ok = true;
    LILV_FOREACH(nodes, i, need) { bool have = false; for (const char* k : known) have |= !strcmp(k, lilv_node_as_uri(lilv_nodes_get(need, i))); ok &= have; }
    lilv_nodes_free(need);
    return ok;
}

constexpr size_t ATOMS = 65536;

class Lv2Host : public Hosted {
public:
    ~Lv2Host() override {
        closeEditor();
        { std::lock_guard<std::mutex> lk(workMtx); quit = true; }
        workReady.notify_all();
        if (worker.joinable()) worker.join();
        if (inst) { if (on) lilv_instance_deactivate(inst); lilv_instance_free(inst); }
    }

    bool init(const std::string& id, std::string* err) {
        auto fail = [&](const char* why) { if (err) *err = why; return false; };
        plugin = lilv_plugins_get_by_uri(world().all(), Node(id.c_str()));
        if (!plugin) return fail("it is not installed");
        if (!usable(plugin)) return fail("it needs something this program does not offer");
        uri = id;
        Node input(LV2_CORE__InputPort), output(LV2_CORE__OutputPort), audioPort(LV2_CORE__AudioPort), control(LV2_CORE__ControlPort), cv(LV2_CORE__CVPort), atom(LV2_ATOM__AtomPort),
            midiEvent(LV2_MIDI__MidiEvent), position(LV2_TIME__Position), integer(LV2_CORE__integer), toggled(LV2_CORE__toggled), enumeration(LV2_CORE__enumeration), logarithmic(LV2_PORT_PROPS__logarithmic),
            bySampleRate(LV2_CORE__sampleRate), notOnGui(LV2_PORT_PROPS__notOnGUI), optional(LV2_CORE__connectionOptional), sidechain("http://lv2plug.in/ns/lv2core#isSideChain"), enabled("http://lv2plug.in/ns/lv2core#enabled"), designation(LV2_CORE__designation);
        uint32_t n = lilv_plugin_get_num_ports(plugin);
        std::vector<float> lo(n), hi(n), def(n);
        lilv_plugin_get_port_ranges_float(plugin, lo.data(), hi.data(), def.data());
        ports.resize(n);
        latencyPort = lilv_plugin_has_latency(plugin) ? (int)lilv_plugin_get_latency_port_index(plugin) : -1;
        for (uint32_t i = 0; i < n; i++) {
            const LilvPort* p = lilv_plugin_get_port_by_index(plugin, i);
            Port& q = ports[i];
            q.input = lilv_port_is_a(plugin, p, input);
            auto is = [&](const LilvNode* what) { return lilv_port_has_property(plugin, p, what); };
            if (lilv_port_is_a(plugin, p, control)) {
                q.kind = Port::Control;
                q.v = std::isfinite(def[i]) ? def[i] : (std::isfinite(lo[i]) ? lo[i] : 0);
                symbols[lilv_node_as_string(lilv_port_get_symbol(plugin, p))] = (int)i;
                if (!q.input) continue;
                LilvNode* d = lilv_port_get(plugin, p, designation);
                bool master = d && lilv_node_equals(d, enabled);
                lilv_node_free(d);
                if (master) { q.v = 1; continue; }
                q.perRate = is(bySampleRate);
                Param r;
                r.id = lilv_node_as_string(lilv_port_get_symbol(plugin, p));
                LilvNode* name = lilv_port_get_name(plugin, p); r.name = name ? lilv_node_as_string(name) : r.id; lilv_node_free(name);
                r.min = std::isfinite(lo[i]) ? lo[i] : 0; r.max = std::isfinite(hi[i]) && hi[i] > r.min ? hi[i] : r.min + 1;
                if (is(toggled)) { r.min = 0; r.max = 1; }
                r.def = r.v = q.v;
                r.integer = is(integer) || is(toggled) || is(enumeration);
                r.log = is(logarithmic) && r.min > 0;
                std::vector<std::pair<float, std::string>> pts;
                LilvScalePoints* sp = lilv_port_get_scale_points(plugin, p);
                if (sp) LILV_FOREACH(scale_points, k, sp) { const LilvScalePoint* x = lilv_scale_points_get(sp, k); pts.push_back({lilv_node_as_float(lilv_scale_point_get_value(x)), lilv_node_as_string(lilv_scale_point_get_label(x))}); }
                lilv_scale_points_free(sp);
                if (is(notOnGui)) continue;
                std::string unit;
                if (LilvNode* k = lilv_port_get(plugin, p, Node(LV2_UNITS__unit))) {
                    LilvNode* sym = lilv_world_get(world().w, k, Node(LV2_UNITS__symbol), nullptr);
                    if (sym) unit = lilv_node_as_string(sym);
                    else if (lilv_node_is_uri(k)) {
                        static const std::pair<const char*, const char*> usual[] = {{LV2_UNITS__db, "dB"}, {LV2_UNITS__hz, "Hz"}, {LV2_UNITS__khz, "kHz"}, {LV2_UNITS__ms, "ms"}, {LV2_UNITS__s, "s"}, {LV2_UNITS__pc, "%"}, {LV2_UNITS__semitone12TET, "st"}, {LV2_UNITS__cent, "ct"}, {LV2_UNITS__bpm, "BPM"}, {LV2_UNITS__degree, "°"}, {LV2_UNITS__m, "m"}, {LV2_UNITS__oct, "oct"}};
                        for (auto& x : usual) if (!strcmp(lilv_node_as_uri(k), x.first)) unit = x.second;
                    }
                    lilv_node_free(sym); lilv_node_free(k);
                }
                units.push_back(unit);
                q.param = (int)params.size();
                paramPort.push_back((int)i); points.push_back(std::move(pts)); toggles.push_back(is(toggled));
                params.push_back(std::move(r));
            } else if (lilv_port_is_a(plugin, p, audioPort) || lilv_port_is_a(plugin, p, cv)) {
                q.kind = Port::Audio;
                q.buf.assign(BLOCK, 0.f);
                if (!lilv_port_is_a(plugin, p, audioPort)) continue;
                LilvNode* g = lilv_port_get(plugin, p, Node("http://lv2plug.in/ns/ext/port-groups#group"));
                bool side = is(sidechain);
                if (g) { LilvNode* s = lilv_world_get(world().w, g, Node("http://lv2plug.in/ns/ext/port-groups#sideChainOf"), nullptr); side |= s != nullptr; lilv_node_free(s); }
                lilv_node_free(g);
                (q.input ? (side || (int)audioIn.size() >= 2 ? keyIn : audioIn) : audioOut).push_back((int)i);
            } else if (lilv_port_is_a(plugin, p, atom)) {
                q.kind = Port::Atom;
                q.atoms.assign(ATOMS / 8, 0);
                if (q.input && lilv_port_supports_event(plugin, p, midiEvent) && midiPort < 0) midiPort = (int)i;
                if (q.input && lilv_port_supports_event(plugin, p, position) && timePort < 0) timePort = (int)i;
                if (q.input && firstAtom < 0) firstAtom = (int)i;
            } else if (!is(optional)) return fail("it has a kind of connection this program does not know");
        }
        if (audioOut.empty()) return fail("the plugin makes no sound");
        keyed = !keyIn.empty();
        auto u = [](const char* s) { return names().map(s); };
        uMidi = u(LV2_MIDI__MidiEvent); uSequence = u(LV2_ATOM__Sequence); uChunk = u(LV2_ATOM__Chunk); uTransfer = u(LV2_ATOM__eventTransfer); uFloat = u(LV2_ATOM__Float);
        lv2_atom_forge_init(&forge, &names().mapper);
        toUi.reserve(1 << 18); fromUi.reserve(1 << 18); responses.reserve(1 << 18); work.reserve(1 << 18); playing.reserve(1 << 18);
        return true;
    }

    std::string text(int i, float v) override {
        for (auto& p : points[(size_t)i]) if (std::fabs(p.first - v) < 1e-4f) return p.second;
        if (toggles[(size_t)i]) return v > 0.5f ? "On" : "Off";
        const std::string& u = units[(size_t)i];
        return QString::number(v, 'f', params[(size_t)i].integer ? 0 : 3).toStdString() + (u.empty() ? "" : " " + u);
    }

    // ---- window ----
    bool hasEditor() const override {
        if (known >= 0) return known > 0;
        known = 0;
        LilvUIs* uis = lilv_plugin_get_uis(plugin);
        LILV_FOREACH(uis, i, uis) {
            const LilvUI* u = lilv_uis_get(uis, i);
            if (known || !lilv_ui_is_a(u, Node(LV2_UI__X11UI))) continue;
            char* b = lilv_file_uri_parse(lilv_node_as_uri(lilv_ui_get_binary_uri(u)), nullptr);
            char* d = lilv_file_uri_parse(lilv_node_as_uri(lilv_ui_get_bundle_uri(u)), nullptr);
            if (b && d) { uiUri = lilv_node_as_uri(lilv_ui_get_uri(u)); uiBinary = b; uiBundle = d; known = 1; }
            lilv_free(b); lilv_free(d);
        }
        lilv_uis_free(uis);
        return known > 0;
    }

    bool openEditor(std::string* err) override {
        if (window) { window->show(); return true; }
        if (!HostWindow::available(err)) return false;
        auto fail = [&](const std::string& why) { ui = nullptr; uiDesc = nullptr; window.reset(); if (uiLib) dlclose(uiLib); uiLib = nullptr; if (err) *err = why; return false; };
        if (!hasEditor() || !inst) return fail("The plugin has no window of its own.");
        uiLib = dlopen(uiBinary.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!uiLib) return fail(dlerror());
        auto get = (LV2UI_DescriptorFunction)dlsym(uiLib, "lv2ui_descriptor");
        for (uint32_t i = 0; get; i++) { uiDesc = get(i); if (!uiDesc || uiUri == uiDesc->URI) break; }
        if (!uiDesc) return fail("The plugin's window could not be found.");
        window = std::make_unique<HostWindow>(info.name, 640, 480);
        LV2UI_Resize resize{this, [](LV2UI_Feature_Handle h, int w, int he) { auto& s = *(Lv2Host*)h; if (s.window) s.window->resize(w, he); return 0; }};
        uiResize = resize;
        LV2UI_Port_Map portMap{this, [](LV2UI_Feature_Handle h, const char* sym) { auto& s = *(Lv2Host*)h; auto i = s.symbols.find(sym); return i == s.symbols.end() ? LV2UI_INVALID_PORT_INDEX : (uint32_t)i->second; }};
        uiPortMap = portMap;
        LV2_Feature parent{LV2_UI__parent, (void*)(uintptr_t)window->id()}, res{LV2_UI__resize, &uiResize}, pm{LV2_UI__portMap, &uiPortMap}, idle{LV2_UI__idleInterface, nullptr},
            access{LV2_INSTANCE_ACCESS_URI, lilv_instance_get_handle(inst)};
        const LV2_Feature* f[] = {&parent, &res, &pm, &idle, &access, &fMap, &fUnmap, &fOptions, nullptr};
        LV2UI_Widget widget = nullptr;
        ui = uiDesc->instantiate(uiDesc, uri.c_str(), uiBundle.c_str(), [](LV2UI_Controller c, uint32_t port, uint32_t size, uint32_t protocol, const void* d) { ((Lv2Host*)c)->fromWindow(port, size, protocol, d); }, this, &widget, f);
        if (!ui) return fail("The plugin could not open its window.");
        uiIdle = uiDesc->extension_data ? (const LV2UI_Idle_Interface*)uiDesc->extension_data(LV2_UI__idleInterface) : nullptr;
        for (auto& p : ports) p.shown = NAN;  // tell it everything
        window->setResizable(false);
        window->closed = [this] { closeEditor(); };
        window->fitContent();
        showPorts();
        window->show();
        return true;
    }

    void closeEditor() override {
        if (!window) return;
        if (ui && uiDesc->cleanup) uiDesc->cleanup(ui);
        ui = nullptr; uiDesc = nullptr; uiIdle = nullptr;
        window.reset();
        dlclose(uiLib); uiLib = nullptr;
        stateChanged = true; edited = true;
    }

    void idle() override {
        if (!ui) return;
        showPorts();
        if (window) window->fitContent();
        std::vector<uint8_t> events;
        { std::lock_guard<std::mutex> lk(uiMtx); events = toUi; toUi.clear(); }
        for (size_t at = 0; uiDesc->port_event && at + 8 <= events.size();) {
            uint32_t head[2]; std::memcpy(head, &events[at], 8);
            std::vector<uint64_t> aligned((head[1] + 7) / 8); std::memcpy(aligned.data(), &events[at + 8], head[1]);
            uiDesc->port_event(ui, head[0], head[1], uTransfer, aligned.data());
            at += 8 + head[1];
        }
        if (uiIdle && uiIdle->idle(ui)) closeEditor();  // the plugin says its window was closed
    }

protected:
    bool activate(double sr) override {
        if (inst && instRate != sr) { if (on) lilv_instance_deactivate(inst); lilv_instance_free(inst); inst = nullptr; on = false; }
        if (on) { lilv_instance_deactivate(inst); on = false; }
        if (!inst) {
            instRate = sr; optRate = (float)sr;
            LV2_URID uInt = names().map(LV2_ATOM__Int);
            options[0] = {LV2_OPTIONS_INSTANCE, 0, names().map(LV2_BUF_SIZE__minBlockLength), sizeof(int32_t), uInt, &optMin};
            options[1] = {LV2_OPTIONS_INSTANCE, 0, names().map(LV2_BUF_SIZE__maxBlockLength), sizeof(int32_t), uInt, &optMax};
            options[2] = {LV2_OPTIONS_INSTANCE, 0, names().map(LV2_BUF_SIZE__nominalBlockLength), sizeof(int32_t), uInt, &optMax};
            options[3] = {LV2_OPTIONS_INSTANCE, 0, names().map(LV2_BUF_SIZE__sequenceSize), sizeof(int32_t), uInt, &optSeq};
            options[4] = {LV2_OPTIONS_INSTANCE, 0, names().map(LV2_CORE__sampleRate), sizeof(float), uFloat, &optRate};
            options[5] = {LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr};
            inst = lilv_plugin_instantiate(plugin, sr, features);
            if (!inst) return false;
            workApi = (const LV2_Worker_Interface*)lilv_instance_get_extension_data(inst, LV2_WORKER__interface);
            if (workApi && !worker.joinable()) worker = std::thread([this] { runWorker(); });
            for (size_t i = 0; i < ports.size(); i++) {
                Port& p = ports[i];
                lilv_instance_connect_port(inst, (uint32_t)i, p.kind == Port::Control ? (void*)&p.live : p.kind == Port::Audio ? (void*)p.buf.data() : p.kind == Port::Atom ? (void*)p.atoms.data() : nullptr);
            }
            if (!pendingState.isEmpty()) restore(pendingState);
        }
        for (Port& p : ports) p.live = p.perRate ? p.v * (float)sr : p.v;
        lilv_instance_activate(inst);
        on = true;
        if (latencyPort >= 0) {  // known only after it has run once; a short silent block does no harm
            for (Port& p : ports) if (p.kind == Port::Audio) std::fill(p.buf.begin(), p.buf.end(), 0.f);
            resetAtoms();
            lilv_instance_run(inst, BLOCK);
            delay = std::min(1 << 17, std::max(0, (int)std::lround(ports[(size_t)latencyPort].live)));
        }
        return true;
    }

    void process(const float* const in[2], const float* const key[2], float* const out[2], int n, const std::vector<HostEvent>& events, const SongPos& pos, double tempo) override {
        auto feed = [&](const std::vector<int>& to, const float* const src[2]) {
            for (size_t k = 0; k < to.size(); k++) {
                float* d = ports[(size_t)to[k]].buf.data();
                if (k > 1) std::memset(d, 0, sizeof(float) * (size_t)n);
                else if (to.size() == 1) for (int i = 0; i < n; i++) d[i] = 0.5f * (src[0][i] + src[1][i]);
                else std::memcpy(d, src[k], sizeof(float) * (size_t)n);
            }
        };
        feed(audioIn, in); feed(keyIn, key);
        resetAtoms();
        if (timePort >= 0) writeTime(pos, tempo);
        for (const HostEvent& e : events) {
            if (e.kind == HostEvent::Parameter) { Port& p = ports[(size_t)paramPort[(size_t)e.index]]; p.v = e.value; p.live = p.perRate ? e.value * (float)rate : e.value; continue; }
            if (midiPort < 0) continue;
            uint8_t m[3];
            if (e.kind == HostEvent::Bend) { int v = std::max(0, std::min(16383, (int)std::lround(8192 + e.value / 2 * 8192))); m[0] = 0xE0; m[1] = (uint8_t)(v & 127); m[2] = (uint8_t)(v >> 7); }
            else { bool down = e.kind == HostEvent::NoteOn; m[0] = down ? 0x90 : 0x80; m[1] = (uint8_t)e.index; m[2] = down ? (uint8_t)std::max(1, (int)std::lround(e.value * 127)) : 0; }
            append(midiPort, uMidi, 3, m);
        }
        if (uiMtx.try_lock()) { playing.swap(fromUi); uiMtx.unlock(); }
        for (size_t at = 0; at + 8 <= playing.size();) {
            uint32_t head[2]; std::memcpy(head, &playing[at], 8);
            LV2_Atom a; std::memcpy(&a, &playing[at + 8], sizeof(a));
            if (head[0] < ports.size() && ports[head[0]].kind == Port::Atom && ports[head[0]].input && a.size + sizeof(a) <= head[1]) append((int)head[0], a.type, a.size, &playing[at + 8 + sizeof(a)]);
            at += 8 + head[1];
        }
        playing.clear();
        lilv_instance_run(inst, (uint32_t)n);
        if (workApi) {
            if (workMtx.try_lock()) {
                for (size_t at = 0; at + 4 <= responses.size();) { uint32_t k; std::memcpy(&k, &responses[at], 4); workApi->work_response(lilv_instance_get_handle(inst), k, &responses[at + 4]); at += 4 + ((k + 7) & ~7u); }
                responses.clear();
                workMtx.unlock();
            }
            if (workApi->end_run) workApi->end_run(lilv_instance_get_handle(inst));
        }
        for (int k = 0; k < 2; k++) std::memcpy(out[k], ports[(size_t)audioOut[std::min((size_t)k, audioOut.size() - 1)]].buf.data(), sizeof(float) * (size_t)n);
        if (latencyPort >= 0) { int d = std::min(1 << 17, std::max(0, (int)std::lround(ports[(size_t)latencyPort].live))); if (d != delay.load()) { delay = d; latencyChanged = true; } }
        if (window && uiMtx.try_lock()) {  // what the plugin says to its window
            for (size_t i = 0; i < ports.size(); i++) {
                if (ports[i].kind != Port::Atom || ports[i].input) continue;
                auto* seq = (const LV2_Atom_Sequence*)ports[i].atoms.data();
                if (seq->atom.type != uSequence || seq->atom.size > ATOMS) continue;
                LV2_ATOM_SEQUENCE_FOREACH(seq, ev) {
                    uint32_t head[2] = {(uint32_t)i, (uint32_t)sizeof(LV2_Atom) + ev->body.size};
                    if (toUi.size() + 8 + head[1] > toUi.capacity()) break;
                    auto* h = (const uint8_t*)head; toUi.insert(toUi.end(), h, h + 8);
                    auto* b = (const uint8_t*)&ev->body; toUi.insert(toUi.end(), b, b + head[1]);
                }
            }
            uiMtx.unlock();
        }
    }

    QByteArray save() override {
        if (!inst) return pendingState;
        LilvState* s = lilv_state_new_from_instance(plugin, inst, &names().mapper, nullptr, nullptr, nullptr, nullptr, [](const char* sym, void* u, uint32_t* size, uint32_t* type) -> const void* {
            auto& h = *(Lv2Host*)u; auto i = h.symbols.find(sym);
            if (i == h.symbols.end() || !h.ports[(size_t)i->second].input) { *size = *type = 0; return nullptr; }
            *size = sizeof(float); *type = h.uFloat;
            return &h.ports[(size_t)i->second].v;
        }, this, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE, features);
        if (!s) return {};
        char* t = lilv_state_to_string(world().w, &names().mapper, &names().unmapper, s, "urn:tonewright:state", nullptr);
        QByteArray d(t ? t : "");
        lilv_free(t); lilv_state_free(s);
        return d;
    }

    bool load(const QByteArray& d) override {
        if (!inst) pendingState = d;  // what the plugin keeps besides its controls is given to it once it runs
        return restore(d);
    }

private:
    struct Port { enum Kind { None, Control, Audio, Atom } kind = None; bool input = false, perRate = false; int param = -1; float v = 0, live = 0, shown = 0; std::vector<float> buf; std::vector<uint64_t> atoms; };

    bool restore(const QByteArray& d) {
        LilvState* s = lilv_state_new_from_string(world().w, &names().mapper, d.constData());
        if (!s) return false;
        lilv_state_restore(s, inst, [](const char* sym, void* u, const void* v, uint32_t size, uint32_t type) {
            auto& h = *(Lv2Host*)u; auto i = h.symbols.find(sym);
            if (i == h.symbols.end() || size != sizeof(float) || type != h.uFloat) return;
            Port& p = h.ports[(size_t)i->second];
            if (!p.input) return;
            std::memcpy(&p.v, v, sizeof(float));
            p.live = p.perRate ? p.v * (float)h.instRate : p.v;
        }, this, 0, features);
        lilv_state_free(s);
        for (size_t i = 0; i < paramPort.size() && i < sent.size(); i++) sent[i] = ports[(size_t)paramPort[i]].v;
        return true;
    }

    void resetAtoms() {
        for (Port& p : ports) {
            if (p.kind != Port::Atom) continue;
            auto* s = (LV2_Atom_Sequence*)p.atoms.data();
            if (p.input) { s->atom.type = uSequence; s->atom.size = sizeof(LV2_Atom_Sequence_Body); s->body.unit = 0; s->body.pad = 0; }
            else { s->atom.type = uChunk; s->atom.size = (uint32_t)(ATOMS - sizeof(LV2_Atom)); }
        }
    }

    void append(int port, LV2_URID type, uint32_t size, const void* body) {
        auto* bytes = (uint8_t*)ports[(size_t)port].atoms.data();
        auto* s = (LV2_Atom_Sequence*)bytes;
        size_t at = sizeof(LV2_Atom) + s->atom.size, need = lv2_atom_pad_size((uint32_t)sizeof(LV2_Atom_Event) + size);
        if (size > ATOMS || at + need > ATOMS) return;
        LV2_Atom_Event e; e.time.frames = 0; e.body.type = type; e.body.size = size;
        std::memcpy(bytes + at, &e, sizeof(e)); std::memcpy(bytes + at + sizeof(e), body, size);
        s->atom.size += (uint32_t)need;
    }

    void writeTime(const SongPos& pos, double tempo) {
        uint64_t space[64];
        lv2_atom_forge_set_buffer(&forge, (uint8_t*)space, sizeof(space));
        static const LV2_URID uPos = names().map(LV2_TIME__Position), uSpeed = names().map(LV2_TIME__speed), uBar = names().map(LV2_TIME__bar), uBarBeat = names().map(LV2_TIME__barBeat), uUnit = names().map(LV2_TIME__beatUnit),
                              uPerBar = names().map(LV2_TIME__beatsPerBar), uBpm = names().map(LV2_TIME__beatsPerMinute), uFrame = names().map(LV2_TIME__frame);
        LV2_Atom_Forge_Frame f;
        lv2_atom_forge_object(&forge, &f, 0, uPos);
        lv2_atom_forge_key(&forge, uFrame); lv2_atom_forge_long(&forge, std::llround(pos.beat * 60 / tempo * rate));
        lv2_atom_forge_key(&forge, uSpeed); lv2_atom_forge_float(&forge, pos.playing ? 1.f : 0.f);
        lv2_atom_forge_key(&forge, uBar); lv2_atom_forge_long(&forge, pos.bar);
        lv2_atom_forge_key(&forge, uBarBeat); lv2_atom_forge_float(&forge, (float)((pos.beat - pos.barBeat) * pos.den / 4));
        lv2_atom_forge_key(&forge, uUnit); lv2_atom_forge_int(&forge, pos.den);
        lv2_atom_forge_key(&forge, uPerBar); lv2_atom_forge_float(&forge, (float)pos.num);
        lv2_atom_forge_key(&forge, uBpm); lv2_atom_forge_float(&forge, (float)tempo);
        lv2_atom_forge_pop(&forge, &f);
        auto* a = (const LV2_Atom*)space;
        append(timePort, a->type, a->size, a + 1);
    }

    void showPorts() {
        for (size_t i = 0; uiDesc->port_event && i < ports.size(); i++) {
            Port& p = ports[i];
            if (p.kind != Port::Control) continue;
            float v = p.input ? p.v : p.live;
            if (v == p.shown || (std::isnan(v) && std::isnan(p.shown) && p.input)) continue;
            p.shown = v;
            uiDesc->port_event(ui, (uint32_t)i, sizeof(float), 0, &v);
        }
    }

    void fromWindow(uint32_t port, uint32_t size, uint32_t protocol, const void* d) {
        if (port >= ports.size()) return;
        Port& p = ports[port];
        if (protocol == 0 && size == sizeof(float) && p.kind == Port::Control && p.input) {
            float v; std::memcpy(&v, d, sizeof(v));
            if (!std::isfinite(v)) return;
            p.v = p.shown = v; p.live = p.perRate ? v * (float)rate : v;
            stateChanged = true;
            if (p.param >= 0) report(p.param, v); else edited = true;
        } else if (protocol == uTransfer && p.kind == Port::Atom && size >= sizeof(LV2_Atom)) {
            std::lock_guard<std::mutex> lk(uiMtx);
            if (fromUi.size() + 8 + size > fromUi.capacity()) return;
            uint32_t head[2] = {port, size};
            auto* h = (const uint8_t*)head; fromUi.insert(fromUi.end(), h, h + 8);
            auto* b = (const uint8_t*)d; fromUi.insert(fromUi.end(), b, b + size);
            stateChanged = true; edited = true;
        }
    }

    // Slow jobs of the plugin, such as loading a file, are done here instead of in the middle of the music.
    static void put(std::vector<uint8_t>& to, uint32_t size, const void* d) {
        size_t at = to.size();
        to.resize(at + 4 + ((size + 7) & ~7u));
        std::memcpy(&to[at], &size, 4); if (size) std::memcpy(&to[at + 4], d, size);
    }
    void runWorker() {
        std::unique_lock<std::mutex> lk(workMtx);
        while (!quit) {
            if (work.empty()) { workReady.wait(lk); continue; }
            std::vector<uint8_t> jobs = work; work.clear();
            lk.unlock();
            for (size_t at = 0; at + 4 <= jobs.size();) {
                uint32_t k; std::memcpy(&k, &jobs[at], 4);
                std::vector<uint64_t> aligned(k / 8 + 1); std::memcpy(aligned.data(), &jobs[at + 4], k);
                workApi->work(lilv_instance_get_handle(inst), [](LV2_Worker_Respond_Handle h, uint32_t size, const void* d) {
                    auto& s = *(Lv2Host*)h; std::lock_guard<std::mutex> g(s.workMtx);
                    if (s.responses.size() + size + 16 > s.responses.capacity()) return LV2_WORKER_ERR_NO_SPACE;
                    put(s.responses, size, d);
                    return LV2_WORKER_SUCCESS;
                }, this, k, aligned.data());
                at += 4 + ((k + 7) & ~7u);
            }
            lk.lock();
        }
    }
    LV2_Worker_Schedule schedule{this, [](LV2_Worker_Schedule_Handle h, uint32_t size, const void* d) {
        auto& s = *(Lv2Host*)h;
        { std::lock_guard<std::mutex> g(s.workMtx); if (s.work.size() + size + 16 > s.work.capacity()) return LV2_WORKER_ERR_NO_SPACE; put(s.work, size, d); }
        s.workReady.notify_one();
        return LV2_WORKER_SUCCESS;
    }};

    const LilvPlugin* plugin = nullptr; LilvInstance* inst = nullptr; std::string uri;
    bool on = false; double instRate = 0;
    std::vector<Port> ports; std::vector<int> audioIn, keyIn, audioOut, paramPort; std::vector<std::vector<std::pair<float, std::string>>> points; std::vector<bool> toggles; std::vector<std::string> units;
    std::unordered_map<std::string, int> symbols;
    int midiPort = -1, timePort = -1, firstAtom = -1, latencyPort = -1;
    LV2_URID uMidi = 0, uSequence = 0, uChunk = 0, uTransfer = 0, uFloat = 0;
    LV2_Atom_Forge forge;
    QByteArray pendingState;
    int32_t optMin = 1, optMax = BLOCK, optSeq = ATOMS; float optRate = 48000;
    LV2_Options_Option options[6];
    LV2_Feature fMap{LV2_URID__map, &names().mapper}, fUnmap{LV2_URID__unmap, &names().unmapper}, fOptions{LV2_OPTIONS__options, options}, fBounded{LV2_BUF_SIZE__boundedBlockLength, nullptr},
        fSchedule{LV2_WORKER__schedule, &schedule}, fDefault{LV2_STATE__loadDefaultState, nullptr};
    const LV2_Feature* features[7] = {&fMap, &fUnmap, &fOptions, &fBounded, &fSchedule, &fDefault, nullptr};
    const LV2_Worker_Interface* workApi = nullptr;
    std::thread worker; std::mutex workMtx; std::condition_variable workReady; std::vector<uint8_t> work, responses; bool quit = false;
    mutable int known = -1; mutable std::string uiUri, uiBinary, uiBundle;
    void* uiLib = nullptr; const LV2UI_Descriptor* uiDesc = nullptr; LV2UI_Handle ui = nullptr; const LV2UI_Idle_Interface* uiIdle = nullptr; LV2UI_Resize uiResize; LV2UI_Port_Map uiPortMap;
    std::mutex uiMtx; std::vector<uint8_t> toUi, fromUi, playing;
};
}  // namespace

std::shared_ptr<Hosted> loadLv2(const PluginInfo& i, std::string* err) {
    auto h = std::make_shared<Lv2Host>();
    return h->init(i.id, err) ? h : nullptr;
}

std::vector<PluginInfo> scanLv2() {
    std::vector<PluginInfo> out;
    Node audio(LV2_CORE__AudioPort), output(LV2_CORE__OutputPort), inst(LV2_CORE__InstrumentPlugin);
    const LilvPlugins* all = world().all();
    LILV_FOREACH(plugins, i, all) {
        const LilvPlugin* p = lilv_plugins_get(all, i);
        if (!usable(p) || !lilv_plugin_get_num_ports_of_class(p, audio, output.n, nullptr)) continue;
        LilvNode *name = lilv_plugin_get_name(p), *by = lilv_plugin_get_author_name(p);
        const LilvPluginClass* c = lilv_plugin_get_class(p);
        std::string id = lilv_node_as_uri(lilv_plugin_get_uri(p));
        out.push_back({"lv2", "", id, name ? lilv_node_as_string(name) : id, by ? lilv_node_as_string(by) : "", "", c && lilv_node_equals(lilv_plugin_class_get_uri(c), inst)});
        lilv_node_free(name); lilv_node_free(by);
    }
    return out;
}
#endif
