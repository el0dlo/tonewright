// A tiny CLAP plugin file for the self-test: "Test Gain" (effect with sidechain, latency and a saved text) and "Test Tone"
// (instrument). With TONEWRIGHT_TEST_CRASH set it crashes while being scanned.
#include <clap/clap.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char* const fxFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, nullptr};
static const char* const instFeatures[] = {CLAP_PLUGIN_FEATURE_INSTRUMENT, nullptr};
static const clap_plugin_descriptor_t descs[2] = {
    {CLAP_VERSION, "test.gain", "Test Gain", "Tonewright", "", "", "", "1", "", fxFeatures},
    {CLAP_VERSION, "test.tone", "Test Tone", "Tonewright", "", "", "", "1", "", instFeatures}};

struct Plug {
    clap_plugin_t p; const clap_host_t* host; bool inst;
    double gain = 1, mode = 0;         // parameters 7 and 9
    float dl[2][100] = {{0}}; int w = 0;
    int key = -1; double ph = 0, vel = 0, tune = 0, sr = 48000;
    int loads = 0;
};
static Plug& self(const clap_plugin_t* p) { return *(Plug*)p->plugin_data; }

static void events(Plug& s, const clap_input_events_t* in, const clap_output_events_t* out) {
    for (uint32_t i = 0; i < in->size(in); i++) {
        auto* h = in->get(in, i);
        if (h->space_id) continue;
        if (h->type == CLAP_EVENT_PARAM_VALUE) {
            auto* v = (const clap_event_param_value_t*)h;
            if (v->param_id == 7) s.gain = v->value;
            if (v->param_id == 9) {  // like choosing a preset: another parameter moves with it
                s.mode = v->value;
                if (s.mode == 2) { s.gain = 0.25; clap_event_param_value_t e{}; e.header = {sizeof(e), 0, 0, CLAP_EVENT_PARAM_VALUE, 0}; e.param_id = 7; e.note_id = e.port_index = e.channel = e.key = -1; e.value = s.gain; out->try_push(out, &e.header); }
            }
        }
        if (h->type == CLAP_EVENT_NOTE_ON) { auto* n = (const clap_event_note_t*)h; s.key = n->key; s.vel = n->velocity; }
        if (h->type == CLAP_EVENT_NOTE_OFF && ((const clap_event_note_t*)h)->key == s.key) s.key = -1;
        if (h->type == CLAP_EVENT_NOTE_EXPRESSION) s.tune = ((const clap_event_note_expression_t*)h)->value;
    }
}

static clap_process_status process(const clap_plugin_t* p, const clap_process_t* c) {
    Plug& s = self(p);
    events(s, c->in_events, c->out_events);
    for (uint32_t i = 0; i < c->frames_count; i++) {
        if (s.inst) {
            float x = s.key < 0 ? 0.f : (float)(0.2 * s.vel * s.gain * std::sin(s.ph));
            s.ph += 2 * M_PI * 440 * std::pow(2.0, (s.key + s.tune - 69) / 12) / s.sr;
            c->audio_outputs[0].data32[0][i] = c->audio_outputs[0].data32[1][i] = x;
            continue;
        }
        float key = c->audio_inputs[1].data32[0][i];
        for (int k = 0; k < 2; k++) {
            float x = c->audio_inputs[0].data32[k][i] * (float)s.gain * (std::fabs(key) > 0.01f ? 0.f : 1.f);  // silent while the other track plays
            c->audio_outputs[0].data32[k][i] = s.dl[k][s.w]; s.dl[k][s.w] = x;
        }
        s.w = (s.w + 1) % 100;
    }
    return CLAP_PROCESS_CONTINUE;
}

static const clap_plugin_params_t params{
    [](const clap_plugin_t*) -> uint32_t { return 3; },
    [](const clap_plugin_t*, uint32_t i, clap_param_info_t* o) {
        std::memset(o, 0, sizeof(*o));
        if (i == 0) { o->id = 7; std::strcpy(o->name, "Gain"); o->min_value = 0; o->max_value = 2; o->default_value = 1; o->flags = CLAP_PARAM_IS_AUTOMATABLE; }
        if (i == 1) { o->id = 8; std::strcpy(o->name, "Level Meter"); o->max_value = 1; o->flags = CLAP_PARAM_IS_READONLY; }
        if (i == 2) { o->id = 9; std::strcpy(o->name, "Mode"); o->max_value = 3; o->flags = CLAP_PARAM_IS_STEPPED; }
        return i < 3;
    },
    [](const clap_plugin_t* p, clap_id id, double* v) { *v = id == 7 ? self(p).gain : (id == 9 ? self(p).mode : 0); return true; },
    [](const clap_plugin_t*, clap_id id, double v, char* t, uint32_t n) { snprintf(t, n, id == 7 ? "%.0f %%" : "Mode %.0f", id == 7 ? v * 100 : v); return true; },
    [](const clap_plugin_t*, clap_id, const char*, double*) { return false; },
    [](const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out) { events(self(p), in, out); }};
static const clap_plugin_state_t state{
    [](const clap_plugin_t* p, const clap_ostream_t* o) { double d[2] = {self(p).gain, self(p).mode}; return o->write(o, d, sizeof(d)) == sizeof(d); },
    [](const clap_plugin_t* p, const clap_istream_t* i) { double d[2]; if (i->read(i, d, sizeof(d)) != sizeof(d)) return false; self(p).gain = d[0]; self(p).mode = d[1]; self(p).loads++; return true; }};
static const clap_plugin_latency_t latency{[](const clap_plugin_t* p) -> uint32_t { return self(p).inst ? 0 : 100; }};
static const clap_plugin_audio_ports_t audio{
    [](const clap_plugin_t* p, bool in) -> uint32_t { return in ? (self(p).inst ? 0 : 2) : 1; },
    [](const clap_plugin_t*, uint32_t i, bool, clap_audio_port_info_t* o) { std::memset(o, 0, sizeof(*o)); o->id = i; o->channel_count = 2; o->flags = i ? 0 : CLAP_AUDIO_PORT_IS_MAIN; o->port_type = CLAP_PORT_STEREO; o->in_place_pair = CLAP_INVALID_ID; return true; }};
static const clap_plugin_note_ports_t notes{
    [](const clap_plugin_t* p, bool in) -> uint32_t { return in && self(p).inst; },
    [](const clap_plugin_t*, uint32_t, bool, clap_note_port_info_t* o) { std::memset(o, 0, sizeof(*o)); o->supported_dialects = o->preferred_dialect = CLAP_NOTE_DIALECT_CLAP; return true; }};

static const clap_plugin_t* create(const clap_plugin_factory_t*, const clap_host_t* host, const char* id) {
    for (int i = 0; i < 2; i++) if (!std::strcmp(id, descs[i].id)) {
        auto* s = new Plug; s->host = host; s->inst = i == 1;
        s->p = {&descs[i], s, [](const clap_plugin_t*) { return true; }, [](const clap_plugin_t* p) { delete &self(p); },
                [](const clap_plugin_t* p, double sr, uint32_t, uint32_t) { self(p).sr = sr; return true; }, [](const clap_plugin_t*) {}, [](const clap_plugin_t*) { return true; }, [](const clap_plugin_t*) {},
                [](const clap_plugin_t* p) { Plug& s = self(p); std::memset(s.dl, 0, sizeof(s.dl)); s.w = 0; s.key = -1; s.ph = 0; }, process,
                [](const clap_plugin_t*, const char* x) -> const void* {
                    if (!std::strcmp(x, CLAP_EXT_PARAMS)) return &params;
                    if (!std::strcmp(x, CLAP_EXT_STATE)) return &state;
                    if (!std::strcmp(x, CLAP_EXT_LATENCY)) return &latency;
                    if (!std::strcmp(x, CLAP_EXT_AUDIO_PORTS)) return &audio;
                    if (!std::strcmp(x, CLAP_EXT_NOTE_PORTS)) return &notes;
                    return nullptr;
                }, [](const clap_plugin_t*) {}};
        return &s->p;
    }
    return nullptr;
}
static const clap_plugin_factory_t factory{[](const clap_plugin_factory_t*) -> uint32_t { return 2; }, [](const clap_plugin_factory_t*, uint32_t i) { return &descs[i]; }, create};
extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION, [](const char*) { if (getenv("TONEWRIGHT_TEST_CRASH")) abort(); return true; }, [] {}, [](const char* id) -> const void* { return std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? nullptr : &factory; }};
