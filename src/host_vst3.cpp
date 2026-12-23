// VST3 plugins.
#include "host.h"
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include <QDataStream>
#include <QDir>
#include <QIODevice>
#include <QSocketNotifier>
#include <QTimer>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <map>
#include <unordered_map>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace Steinberg {
DEF_CLASS_IID(IPlugView)
DEF_CLASS_IID(IPlugFrame)
namespace Linux { DEF_CLASS_IID(IEventHandler) DEF_CLASS_IID(ITimerHandler) DEF_CLASS_IID(IRunLoop) }
namespace Vst {
DEF_CLASS_IID(IComponent) DEF_CLASS_IID(IAudioProcessor) DEF_CLASS_IID(IEditController) DEF_CLASS_IID(IHostApplication)
DEF_CLASS_IID(IComponentHandler) DEF_CLASS_IID(IComponentHandler2) DEF_CLASS_IID(IConnectionPoint) DEF_CLASS_IID(IMessage)
DEF_CLASS_IID(IAttributeList) DEF_CLASS_IID(IParameterChanges) DEF_CLASS_IID(IParamValueQueue) DEF_CLASS_IID(IEventList) DEF_CLASS_IID(IMidiMapping)
}
}  // namespace Steinberg

namespace {
std::string utf8(const TChar* s, int most = 128) {
    int n = 0;
    while (n < most && s[n]) n++;
    return QString::fromUtf16((const char16_t*)s, n).toStdString();
}

// Reference counting pointer for the plugin's objects.
template <class T> class Ref {
public:
    Ref() {}
    ~Ref() { reset(); }
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    void reset() { if (p) p->release(); p = nullptr; }
    template <class U> bool from(U* other) { reset(); return other && other->queryInterface(T::iid, (void**)&p) == kResultOk && p; }
    void take(T* x) { reset(); p = x; }
    T* operator->() const { return p; }
    T* get() const { return p; }
    void** put() { reset(); return (void**)&p; }
    explicit operator bool() const { return p; }
private:
    T* p = nullptr;
};

// Our own objects that live as long as the plugin: counting references to them is not needed.
#define OWNED uint32 PLUGIN_API addRef() override { return 100; } uint32 PLUGIN_API release() override { return 100; }

class Attributes : public IAttributeList {
public:
    virtual ~Attributes() {}
    OWNED
    tresult PLUGIN_API queryInterface(const TUID id, void** o) override {
        if (FUnknownPrivate::iidEqual(id, IAttributeList::iid) || FUnknownPrivate::iidEqual(id, FUnknown::iid)) { *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    tresult PLUGIN_API setInt(AttrID k, int64 v) override { ints[k] = v; return kResultOk; }
    tresult PLUGIN_API getInt(AttrID k, int64& v) override { auto i = ints.find(k); if (i == ints.end()) return kResultFalse; v = i->second; return kResultOk; }
    tresult PLUGIN_API setFloat(AttrID k, double v) override { floats[k] = v; return kResultOk; }
    tresult PLUGIN_API getFloat(AttrID k, double& v) override { auto i = floats.find(k); if (i == floats.end()) return kResultFalse; v = i->second; return kResultOk; }
    tresult PLUGIN_API setString(AttrID k, const TChar* s) override { std::vector<TChar> v; while (*s) v.push_back(*s++); v.push_back(0); strings[k] = v; return kResultOk; }
    tresult PLUGIN_API getString(AttrID k, TChar* s, uint32 bytes) override {
        auto i = strings.find(k);
        if (i == strings.end() || bytes < sizeof(TChar)) return kResultFalse;
        size_t n = std::min(i->second.size(), (size_t)bytes / sizeof(TChar));
        std::memcpy(s, i->second.data(), n * sizeof(TChar)); s[n - 1] = 0;
        return kResultOk;
    }
    tresult PLUGIN_API setBinary(AttrID k, const void* d, uint32 n) override { data[k].assign((const char*)d, (const char*)d + n); return kResultOk; }
    tresult PLUGIN_API getBinary(AttrID k, const void*& d, uint32& n) override { auto i = data.find(k); if (i == data.end()) return kResultFalse; d = i->second.data(); n = (uint32)i->second.size(); return kResultOk; }
private:
    std::map<std::string, int64> ints; std::map<std::string, double> floats; std::map<std::string, std::vector<TChar>> strings; std::map<std::string, std::vector<char>> data;
};

// Messages go back and forth between the two halves of a plugin and are freed by whoever lets go last.
class Message : public IMessage {
public:
    virtual ~Message() {}
    uint32 PLUGIN_API addRef() override { return (uint32)++refs; }
    uint32 PLUGIN_API release() override { int n = --refs; if (!n) delete this; return (uint32)n; }
    tresult PLUGIN_API queryInterface(const TUID id, void** o) override {
        if (FUnknownPrivate::iidEqual(id, IMessage::iid) || FUnknownPrivate::iidEqual(id, FUnknown::iid)) { addRef(); *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    FIDString PLUGIN_API getMessageID() override { return name.c_str(); }
    void PLUGIN_API setMessageID(FIDString s) override { name = s ? s : ""; }
    IAttributeList* PLUGIN_API getAttributes() override { return &attr; }
private:
    std::atomic<int> refs{1}; std::string name; Attributes attr;
};
class AttributeObject : public Attributes {  // the same, for lists a plugin creates by itself
public:
    uint32 PLUGIN_API addRef() override { return (uint32)++refs; }
    uint32 PLUGIN_API release() override { int n = --refs; if (!n) delete this; return (uint32)n; }
private:
    std::atomic<int> refs{1};
};

class HostApp : public IHostApplication {
public:
    OWNED
    tresult PLUGIN_API queryInterface(const TUID id, void** o) override {
        if (FUnknownPrivate::iidEqual(id, IHostApplication::iid) || FUnknownPrivate::iidEqual(id, FUnknown::iid)) { *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    tresult PLUGIN_API getName(String128 n) override { const char* s = "Tonewright Studio"; int i = 0; for (; s[i]; i++) n[i] = s[i]; n[i] = 0; return kResultOk; }
    tresult PLUGIN_API createInstance(TUID cid, TUID, void** o) override {
        if (FUnknownPrivate::iidEqual(cid, IMessage::iid)) { *o = static_cast<IMessage*>(new Message); return kResultOk; }
        if (FUnknownPrivate::iidEqual(cid, IAttributeList::iid)) { *o = static_cast<IAttributeList*>(new AttributeObject); return kResultOk; }
        *o = nullptr; return kResultFalse;
    }
};
HostApp& hostApp() { static HostApp a; return a; }

class Memory : public IBStream {
public:
    QByteArray d; int64 at = 0;
    Memory(const QByteArray& x = {}) : d(x) {}
    virtual ~Memory() {}
    OWNED
    tresult PLUGIN_API queryInterface(const TUID id, void** o) override {
        if (FUnknownPrivate::iidEqual(id, IBStream::iid) || FUnknownPrivate::iidEqual(id, FUnknown::iid)) { *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    tresult PLUGIN_API read(void* b, int32 n, int32* got) override {
        int64 k = std::max<int64>(0, std::min<int64>(n, d.size() - at));
        if (k) std::memcpy(b, d.constData() + at, (size_t)k);
        at += k; if (got) *got = (int32)k;
        return kResultOk;
    }
    tresult PLUGIN_API write(void* b, int32 n, int32* put) override {
        if (n < 0) return kInvalidArgument;
        if (at + n > d.size()) d.resize((qsizetype)(at + n));
        if (n) std::memcpy(d.data() + at, b, (size_t)n);
        at += n; if (put) *put = n;
        return kResultOk;
    }
    tresult PLUGIN_API seek(int64 p, int32 mode, int64* now) override {
        int64 t = p + (mode == kIBSeekCur ? at : (mode == kIBSeekEnd ? d.size() : 0));
        if (t < 0) return kInvalidArgument;
        at = t; if (now) *now = at;
        return kResultOk;
    }
    tresult PLUGIN_API tell(int64* p) override { if (p) *p = at; return kResultOk; }
};

class Queue : public IParamValueQueue {
public:
    ParamID id = 0; std::vector<std::pair<int32, double>> pts;
    OWNED
    tresult PLUGIN_API queryInterface(const TUID q, void** o) override {
        if (FUnknownPrivate::iidEqual(q, IParamValueQueue::iid) || FUnknownPrivate::iidEqual(q, FUnknown::iid)) { *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    ParamID PLUGIN_API getParameterId() override { return id; }
    int32 PLUGIN_API getPointCount() override { return (int32)pts.size(); }
    tresult PLUGIN_API getPoint(int32 i, int32& off, ParamValue& v) override { if (i < 0 || i >= (int32)pts.size()) return kResultFalse; off = pts[(size_t)i].first; v = pts[(size_t)i].second; return kResultOk; }
    tresult PLUGIN_API addPoint(int32 off, ParamValue v, int32& i) override { i = (int32)pts.size(); pts.push_back({off, v}); return kResultOk; }
};

class Changes : public IParameterChanges {
public:
    OWNED
    void clear() { used = 0; }
    void add(ParamID id, double v) { int32 i; IParamValueQueue* q = addParameterData(id, i); q->addPoint(0, v, i); }
    int32 count() const { return (int32)used; }
    Queue& at(int32 i) { return *list[(size_t)i]; }
    tresult PLUGIN_API queryInterface(const TUID q, void** o) override {
        if (FUnknownPrivate::iidEqual(q, IParameterChanges::iid) || FUnknownPrivate::iidEqual(q, FUnknown::iid)) { *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    int32 PLUGIN_API getParameterCount() override { return (int32)used; }
    IParamValueQueue* PLUGIN_API getParameterData(int32 i) override { return i >= 0 && i < (int32)used ? list[(size_t)i].get() : nullptr; }
    IParamValueQueue* PLUGIN_API addParameterData(const ParamID& id, int32& i) override {
        for (size_t k = 0; k < used; k++) if (list[k]->id == id) { i = (int32)k; return list[k].get(); }
        if (used == list.size()) list.push_back(std::make_unique<Queue>());  // only until the busiest block has been seen
        list[used]->id = id; list[used]->pts.clear();
        i = (int32)used;
        return list[used++].get();
    }
private:
    std::vector<std::unique_ptr<Queue>> list; size_t used = 0;
};

class Notes : public IEventList {
public:
    std::vector<Event> list;
    OWNED
    tresult PLUGIN_API queryInterface(const TUID q, void** o) override {
        if (FUnknownPrivate::iidEqual(q, IEventList::iid) || FUnknownPrivate::iidEqual(q, FUnknown::iid)) { *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    int32 PLUGIN_API getEventCount() override { return (int32)list.size(); }
    tresult PLUGIN_API getEvent(int32 i, Event& e) override { if (i < 0 || i >= (int32)list.size()) return kResultFalse; e = list[(size_t)i]; return kResultOk; }
    tresult PLUGIN_API addEvent(Event& e) override { if (list.size() < 4096) list.push_back(e); return kResultOk; }
};

// Lets plugin windows use the program's event loop.
class Loop : public Linux::IRunLoop {
public:
    ~Loop() { clear(); }
    void clear() { for (auto& f : fds) { f.second->setEnabled(false); f.second->deleteLater(); } fds.clear(); for (auto& t : timers) { t.second->stop(); t.second->deleteLater(); } timers.clear(); }
    OWNED
    tresult PLUGIN_API queryInterface(const TUID q, void** o) override {
        if (FUnknownPrivate::iidEqual(q, Linux::IRunLoop::iid) || FUnknownPrivate::iidEqual(q, FUnknown::iid)) { *o = this; return kResultOk; }
        *o = nullptr; return kNoInterface;
    }
    tresult PLUGIN_API registerEventHandler(Linux::IEventHandler* h, Linux::FileDescriptor fd) override {
        if (!h) return kInvalidArgument;
        auto* n = new QSocketNotifier(fd, QSocketNotifier::Read);
        QObject::connect(n, &QSocketNotifier::activated, n, [h, fd] { h->onFDIsSet(fd); });
        fds.insert({h, n});
        return kResultOk;
    }
    tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler* h) override {
        auto r = fds.equal_range(h);
        if (r.first == r.second) return kResultFalse;
        for (auto i = r.first; i != r.second; ++i) { i->second->setEnabled(false); i->second->deleteLater(); }
        fds.erase(h);
        return kResultOk;
    }
    tresult PLUGIN_API registerTimer(Linux::ITimerHandler* h, Linux::TimerInterval ms) override {
        if (!h) return kInvalidArgument;
        auto* t = new QTimer; t->start((int)std::min<uint64>(100000, std::max<uint64>(5, ms)));
        QObject::connect(t, &QTimer::timeout, t, [h] { h->onTimer(); });
        timers.insert({h, t});
        return kResultOk;
    }
    tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler* h) override {
        auto r = timers.equal_range(h);
        if (r.first == r.second) return kResultFalse;
        for (auto i = r.first; i != r.second; ++i) { i->second->stop(); i->second->deleteLater(); }
        timers.erase(h);
        return kResultOk;
    }
private:
    std::multimap<Linux::IEventHandler*, QSocketNotifier*> fds; std::multimap<Linux::ITimerHandler*, QTimer*> timers;
};

struct Vst3File {
    void* lib = nullptr; IPluginFactory* factory = nullptr; bool entered = false;
    ~Vst3File() {
        if (factory) factory->release();
        if (entered) if (auto f = (bool (*)())dlsym(lib, "ModuleExit")) f();
        if (lib) dlclose(lib);
    }
    static std::shared_ptr<Vst3File> open(const std::string& path, std::string* err) {
        static std::map<std::string, std::weak_ptr<Vst3File>> files;
        if (auto f = files[path].lock()) return f;
        QString p = QString::fromStdString(path), so = p;
        if (QFileInfo(p).isDir()) {
#if defined(__aarch64__)
            QDir d(p + "/Contents/aarch64-linux");
#else
            QDir d(p + "/Contents/x86_64-linux");
#endif
            QStringList all = d.entryList({"*.so"}, QDir::Files);
            if (all.isEmpty()) { if (err) *err = "the plugin is not made for this kind of computer"; return nullptr; }
            QString want = QFileInfo(p).completeBaseName() + ".so";
            so = d.filePath(all.contains(want) ? want : all.first());
        }
        auto f = std::make_shared<Vst3File>();
        f->lib = dlopen(so.toLocal8Bit().constData(), RTLD_NOW | RTLD_LOCAL);
        if (!f->lib) { if (err) *err = dlerror(); return nullptr; }
        auto enter = (bool (*)(void*))dlsym(f->lib, "ModuleEntry");
        auto get = (IPluginFactory* (*)())dlsym(f->lib, "GetPluginFactory");
        if (!enter || !get || !(f->entered = enter(f->lib)) || !(f->factory = get())) { if (err) *err = "this is not a VST3 plugin that can be used here"; return nullptr; }
        Ref<IPluginFactory3> f3;
        if (f3.from(f->factory)) f3->setHostContext(&hostApp());
        files[path] = f;
        return f;
    }
};

std::string cidText(const TUID id) { return QByteArray((const char*)id, 16).toHex().toStdString(); }

class Vst3Host : public Hosted, public IComponentHandler, public IComponentHandler2, public IPlugFrame {
public:
    Vst3Host(std::shared_ptr<Vst3File> f) : file(std::move(f)) {}

    ~Vst3Host() override {
        closeEditor();
        stopNow();
        if (link1 && link2) { link1->disconnect(link2.get()); link2->disconnect(link1.get()); }
        if (controller) controller->setComponentHandler(nullptr);
        link1.reset(); link2.reset(); processor.reset(); midi.reset();
        if (separate && controller) controller->terminate();
        controller.reset();
        if (component) component->terminate();
        component.reset();
    }

    OWNED
    tresult PLUGIN_API queryInterface(const TUID q, void** o) override {
        auto is = [&](const FUID& i) { return FUnknownPrivate::iidEqual(q, i); };
        if (is(IComponentHandler::iid) || is(FUnknown::iid)) *o = static_cast<IComponentHandler*>(this);
        else if (is(IComponentHandler2::iid)) *o = static_cast<IComponentHandler2*>(this);
        else if (is(IPlugFrame::iid)) *o = static_cast<IPlugFrame*>(this);
        else if (is(Linux::IRunLoop::iid)) *o = static_cast<Linux::IRunLoop*>(&loop);
        else { *o = nullptr; return kNoInterface; }
        return kResultOk;
    }

    bool init(const std::string& id, std::string* err) {
        auto fail = [&](const char* why) { if (err) *err = why; return false; };
        QByteArray cid = QByteArray::fromHex(QByteArray::fromStdString(id));
        if (cid.size() != 16 || file->factory->createInstance(cid.constData(), IComponent::iid, component.put()) != kResultOk || !component) return fail("the plugin could not be created");
        if (component->initialize(&hostApp()) != kResultOk) { component.reset(); return fail("the plugin did not start"); }
        if (!processor.from(component.get()) || processor->canProcessSampleSize(kSample32) != kResultOk) return fail("the plugin makes no sound");
        if (!controller.from(component.get())) {
            TUID c;
            if (component->getControllerClassId(c) == kResultOk && file->factory->createInstance(c, IEditController::iid, controller.put()) == kResultOk && controller) {
                separate = true;
                if (controller->initialize(&hostApp()) != kResultOk) return fail("the plugin's controls did not start");
            } else controller.reset();
        }
        if (!controller) return fail("the plugin has no controls");
        controller->setComponentHandler(static_cast<IComponentHandler*>(this));
        if (separate && link1.from(component.get()) && link2.from(controller.get())) { link1->connect(link2.get()); link2->connect(link1.get()); }
        Memory m;
        if (component->getState(&m) == kResultOk) { m.at = 0; controller->setComponentState(&m); }
        midi.from(controller.get());

        // stereo in and out, plus a stereo input for the other track where there is one
        int32 nIn = component->getBusCount(kAudio, kInput), nOut = component->getBusCount(kAudio, kOutput);
        if (!nOut) return fail("the plugin makes no sound");
        std::vector<SpeakerArrangement> a((size_t)nIn, SpeakerArr::kStereo), b((size_t)nOut, SpeakerArr::kStereo);
        processor->setBusArrangements(a.data(), nIn, b.data(), nOut);
        for (BusDirection dir : {kInput, kOutput}) for (int32 i = 0; i < (dir == kInput ? nIn : nOut); i++) {
            BusInfo info{};
            component->getBusInfo(kAudio, dir, i, info);
            SpeakerArrangement now;
            int ch = processor->getBusArrangement(dir, i, now) == kResultOk ? SpeakerArr::getChannelCount(now) : info.channelCount;
            (dir == kInput ? ins : outs).push_back(ch);
            if (dir == kInput && i == 1 && ch > 0) keyed = true;
            component->activateBus(kAudio, dir, i, i == 0 || (dir == kInput && i == 1));
        }
        if (outs[0] < 1) return fail("the plugin makes no sound");
        for (int32 i = 0; i < component->getBusCount(kEvent, kInput); i++) { component->activateBus(kEvent, kInput, i, i == 0); takesNotes = true; }
        // Some plugins divide by the sample rate while their settings are restored, which happens before they are started.
        ProcessSetup first{kRealtime, kSample32, BLOCK, 48000};
        processor->setupProcessing(first);
        size_t channels = 0;
        for (int c : ins) channels += (size_t)c;
        for (int c : outs) channels += (size_t)c;
        audio.assign(channels * BLOCK, 0.f); chan.resize(channels);
        for (size_t i = 0; i < channels; i++) chan[i] = &audio[i * BLOCK];
        size_t at = 0;
        for (auto* l : {&ins, &outs}) for (int c : *l) { AudioBusBuffers x; x.numChannels = c; x.silenceFlags = 0; x.channelBuffers32 = chan.data() + at; (l == &ins ? inBuf : outBuf).push_back(x); at += (size_t)c; }

        for (int32 i = 0; i < controller->getParameterCount(); i++) {
            ParameterInfo q{};
            if (controller->getParameterInfo(i, q) != kResultOk || (q.flags & (ParameterInfo::kIsReadOnly | ParameterInfo::kIsHidden)) || !(q.flags & (ParameterInfo::kCanAutomate | ParameterInfo::kIsProgramChange))) continue;
            if (index.count(q.id)) continue;
            Param r;
            r.id = std::to_string(q.id); r.name = utf8(q.title);
            if (r.name.empty()) r.name = "Control " + std::to_string(i + 1);
            if (q.stepCount > 0) { r.max = (float)q.stepCount; r.integer = true; }
            index[q.id] = (int)params.size(); ids.push_back(q.id); steps.push_back(std::max(0, q.stepCount)); units.push_back(utf8(q.units));
            r.def = mine((int)params.size(), q.defaultNormalizedValue); r.v = mine((int)params.size(), controller->getParamNormalized(q.id));
            params.push_back(std::move(r));
        }
        shown.resize(params.size());
        for (size_t i = 0; i < params.size(); i++) shown[i] = params[i].v;
        if (midi) { ParamID x; if (midi->getMidiControllerAssignment(0, 0, kPitchBend, x) == kResultOk) { bendParam = x; hasBend = true; } }
        notes.list.reserve(4096);
        return true;
    }

    std::string text(int i, float v) override {
        String128 s = {0};
        ParamID id = ids[(size_t)i];
        if (controller->getParamStringByValue(id, theirs(i, v), s) != kResultOk) return QString::number(v, 'f', 2).toStdString();
        std::string t = utf8(s);
        const std::string& u = units[(size_t)i];
        return u.empty() || t.empty() || t.find(u) != std::string::npos || !isdigit((unsigned char)t.back()) ? t : t + " " + u;
    }

    // ---- window ----
    bool hasEditor() const override {
        if (known < 0) {
            Ref<IPlugView> v; v.take(controller->createView(ViewType::kEditor));
            known = v && v->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID) == kResultTrue;
        }
        return known > 0;
    }

    bool openEditor(std::string* err) override {
        if (window) { window->show(); return true; }
        if (!HostWindow::available(err)) return false;
        view.take(controller->createView(ViewType::kEditor));
        if (!view || view->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID) != kResultTrue) { view.reset(); if (err) *err = "The plugin has no window of its own."; return false; }
        view->setFrame(this);
        ViewRect r{0, 0, 640, 480};
        view->getSize(&r);
        window = std::make_unique<HostWindow>(info.name, r.getWidth(), r.getHeight());
        window->setResizable(view->canResize() == kResultTrue);
        window->closed = [this] { closeEditor(); };
        window->resized = [this](int w, int h) {
            ViewRect n{0, 0, w, h};
            if (!view || view->canResize() != kResultTrue) return;
            view->checkSizeConstraint(&n);
            view->onSize(&n);
        };
        window->show();
        if (view->attached((void*)(uintptr_t)window->id(), kPlatformTypeX11EmbedWindowID) != kResultOk) {
            view->setFrame(nullptr); view.reset(); window.reset(); if (err) *err = "The plugin could not open its window."; return false;
        }
        return true;
    }

    void closeEditor() override {
        if (!window) return;
        view->removed(); view->setFrame(nullptr); view.reset();
        loop.clear();
        window.reset();
        stateChanged = true; edited = true;
    }

    void idle() override {
        // the plugin's window follows automation and our own knobs; first, so that nothing older is read back below
        for (size_t i = 0; i < ids.size(); i++) if (sent[i] != shown[i]) { shown[i] = sent[i]; controller->setParamNormalized(ids[i], theirs((int)i, sent[i])); }
        int32 f = restart.exchange(0);
        if (f & kParamValuesChanged) {
            for (size_t i = 0; i < ids.size(); i++) { double n = controller->getParamNormalized(ids[i]); float v = mine((int)i, n); if (v != sent[i]) { report((int)i, v); shown[i] = v; tell(ids[i], n); } }
            stateChanged = true; edited = true;
        }
        if ((f & (kReloadComponent | kIoChanged | kLatencyChanged)) && rate > 0) start(rate);
        std::vector<std::pair<ParamID, double>> out;
        { std::lock_guard<std::mutex> lk(outMtx); out.swap(fromProcessor); }
        for (auto& o : out) {
            controller->setParamNormalized(o.first, o.second);
            auto it = index.find(o.first);
            if (it != index.end()) { float v = mine(it->second, o.second); shown[(size_t)it->second] = v; report(it->second, v); }
        }
    }

    // ---- what the plugin tells us (main thread) ----
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue v) override {
        tell(id, v);
        auto it = index.find(id);
        if (it != index.end()) { float x = mine(it->second, v); shown[(size_t)it->second] = x; report(it->second, x); }
        stateChanged = true;
        return kResultOk;
    }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override { restart |= flags; return kResultOk; }
    tresult PLUGIN_API setDirty(TBool) override { stateChanged = true; edited = true; return kResultOk; }
    tresult PLUGIN_API requestOpenEditor(FIDString) override { return kResultFalse; }
    tresult PLUGIN_API startGroupEdit() override { return kResultOk; }
    tresult PLUGIN_API finishGroupEdit() override { return kResultOk; }
    tresult PLUGIN_API resizeView(IPlugView* v, ViewRect* r) override {
        if (!window || !r) return kResultFalse;
        window->resize(r->getWidth(), r->getHeight());
        v->onSize(r);
        return kResultOk;
    }

protected:
    bool activate(double sr) override {
        stopNow();
        ProcessSetup s{kRealtime, kSample32, BLOCK, sr};
        processor->setupProcessing(s);
        if (component->setActive(true) != kResultOk) return false;
        on = true;
        delay = (int)std::min(1u << 17, processor->getLatencySamples());
        processor->setProcessing(true);
        return true;
    }

    void process(const float* const in[2], const float* const key[2], float* const out[2], int n, const std::vector<HostEvent>& events, const SongPos& pos, double tempo) override {
        for (size_t b = 0; b < inBuf.size(); b++) {
            int c = inBuf[b].numChannels;
            const float* const* src = b == 0 ? in : key;
            for (int k = 0; k < c; k++) {
                float* d = inBuf[b].channelBuffers32[k];
                if (b > 1 || k > 1) std::memset(d, 0, sizeof(float) * (size_t)n);
                else if (c == 1) for (int i = 0; i < n; i++) d[i] = 0.5f * (src[0][i] + src[1][i]);
                else std::memcpy(d, src[k], sizeof(float) * (size_t)n);
            }
            inBuf[b].silenceFlags = 0;
        }
        for (auto& b : outBuf) { b.silenceFlags = 0; for (int k = 0; k < b.numChannels; k++) std::memset(b.channelBuffers32[k], 0, sizeof(float) * (size_t)n); }
        changes.clear(); changesOut.clear(); notes.list.clear(); notesOut.list.clear();
        if (toMtx.try_lock()) { for (auto& p : toProcessor) changes.add(p.first, p.second); toProcessor.clear(); toMtx.unlock(); }
        for (const HostEvent& e : events) {
            if (e.kind == HostEvent::Parameter) { changes.add(ids[(size_t)e.index], theirs(e.index, e.value)); continue; }
            if (e.kind == HostEvent::Bend) { if (hasBend) changes.add(bendParam, std::min(1.0, std::max(0.0, 0.5 + e.value / 4))); continue; }
            if (!takesNotes || notes.list.size() >= 4096) continue;
            Event x; std::memset(&x, 0, sizeof(x));
            x.flags = Event::kIsLive; x.ppqPosition = pos.beat;
            if (e.kind == HostEvent::NoteOn) { x.type = Event::kNoteOnEvent; x.noteOn.pitch = (int16)e.index; x.noteOn.velocity = e.value; x.noteOn.noteId = -1; }
            else { x.type = Event::kNoteOffEvent; x.noteOff.pitch = (int16)e.index; x.noteOff.noteId = -1; }
            notes.list.push_back(x);
        }
        ProcessContext c; std::memset(&c, 0, sizeof(c));
        c.state = ProcessContext::kProjectTimeMusicValid | ProcessContext::kBarPositionValid | ProcessContext::kTempoValid | ProcessContext::kTimeSigValid | ProcessContext::kContTimeValid | (pos.playing ? ProcessContext::kPlaying : 0);
        c.sampleRate = rate; c.projectTimeSamples = (TSamples)std::llround(pos.beat * 60 / tempo * rate); c.continousTimeSamples = steady;
        c.projectTimeMusic = pos.beat; c.barPositionMusic = pos.barBeat; c.tempo = tempo; c.timeSigNumerator = pos.num; c.timeSigDenominator = pos.den;
        ProcessData d;
        d.processMode = kRealtime; d.symbolicSampleSize = kSample32; d.numSamples = n;
        d.numInputs = (int32)inBuf.size(); d.numOutputs = (int32)outBuf.size(); d.inputs = inBuf.data(); d.outputs = outBuf.data();
        d.inputParameterChanges = &changes; d.outputParameterChanges = &changesOut; d.inputEvents = &notes; d.outputEvents = &notesOut; d.processContext = &c;
        bool ok = processor->process(d) == kResultOk;
        steady += n;
        for (int k = 0; k < 2; k++) {
            if (!ok) std::memset(out[k], 0, sizeof(float) * (size_t)n);
            else std::memcpy(out[k], outBuf[0].channelBuffers32[std::min(k, outBuf[0].numChannels - 1)], sizeof(float) * (size_t)n);
        }
        if (changesOut.count() && outMtx.try_lock()) {
            for (int32 i = 0; i < changesOut.count() && fromProcessor.size() < 4096; i++) if (!changesOut.at(i).pts.empty()) fromProcessor.push_back({changesOut.at(i).id, changesOut.at(i).pts.back().second});
            outMtx.unlock();
        }
    }

    QByteArray save() override {
        Memory a, b;
        component->getState(&a);
        controller->getState(&b);
        QByteArray d; QDataStream s(&d, QIODevice::WriteOnly); s.setVersion(QDataStream::Qt_6_0);
        s << a.d << b.d;
        return d;
    }

    bool load(const QByteArray& d) override {
        QDataStream s(d); s.setVersion(QDataStream::Qt_6_0);
        QByteArray a, b; s >> a >> b;
        if (s.status() != QDataStream::Ok) return false;
        Memory m(a);
        bool ok = component->setState(&m) == kResultOk;
        m.at = 0; controller->setComponentState(&m);
        if (!b.isEmpty()) { Memory c(b); controller->setState(&c); }
        { std::lock_guard<std::mutex> lk(toMtx); toProcessor.clear(); }
        for (size_t i = 0; i < ids.size(); i++) { float v = mine((int)i, controller->getParamNormalized(ids[i])); if (i < sent.size()) sent[i] = v; shown[i] = v; }
        return ok;
    }

private:
    // VST3 plugins see every control as 0 to 1; here those with steps count 0, 1, 2 …
    double theirs(int i, float v) const { int n = steps[(size_t)i]; return n ? v / n : v; }
    float mine(int i, double v) const { int n = steps[(size_t)i]; return n ? (float)std::min(n, (int)(v * (n + 1))) : (float)v; }
    void stopNow() { if (!on) return; processor->setProcessing(false); component->setActive(false); on = false; }
    void tell(ParamID id, double v) {  // hand a change to the processing half
        std::lock_guard<std::mutex> lk(toMtx);
        for (auto& p : toProcessor) if (p.first == id) { p.second = v; return; }
        toProcessor.push_back({id, v});
    }

    std::shared_ptr<Vst3File> file;
    Ref<IComponent> component; Ref<IAudioProcessor> processor; Ref<IEditController> controller; Ref<IConnectionPoint> link1, link2; Ref<IMidiMapping> midi; Ref<IPlugView> view;
    Loop loop;
    bool separate = false, on = false, takesNotes = false, hasBend = false; mutable int known = -1;
    ParamID bendParam = 0;
    std::vector<int> ins, outs; std::vector<float> audio; std::vector<Sample32*> chan; std::vector<AudioBusBuffers> inBuf, outBuf;
    std::vector<ParamID> ids; std::vector<int> steps; std::vector<std::string> units; std::vector<float> shown; std::unordered_map<ParamID, int> index;
    Changes changes, changesOut; Notes notes, notesOut;
    std::mutex toMtx, outMtx; std::vector<std::pair<ParamID, double>> toProcessor, fromProcessor;
    std::atomic<int32> restart{0};
    TSamples steady = 0;
};
}  // namespace

std::shared_ptr<Hosted> loadVst3(const PluginInfo& i, std::string* err) {
    auto f = Vst3File::open(i.path, err);
    if (!f) return nullptr;
    auto h = std::make_shared<Vst3Host>(f);
    return h->init(i.id, err) ? h : nullptr;
}

std::vector<PluginInfo> scanVst3(const std::string& path, std::string* err) {
    std::vector<PluginInfo> out;
    auto f = Vst3File::open(path, err);
    if (!f) return out;
    static std::shared_ptr<Vst3File> keep; keep = f;
    PFactoryInfo maker{}; f->factory->getFactoryInfo(&maker);
    Ref<IPluginFactory2> f2; f2.from(f->factory);
    for (int32 i = 0; i < f->factory->countClasses(); i++) {
        PClassInfo c{}; PClassInfo2 c2{};
        if (f->factory->getClassInfo(i, &c) != kResultOk || strcmp(c.category, kVstAudioEffectClass)) continue;
        bool more = f2 && f2->getClassInfo2(i, &c2) == kResultOk;
        out.push_back({"vst3", path, cidText(c.cid), c.name, more && c2.vendor[0] ? c2.vendor : maker.vendor, more ? c2.version : "", more && strstr(c2.subCategories, "Instrument")});
    }
    return out;
}
