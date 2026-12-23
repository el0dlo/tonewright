#include "host.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unistd.h>

// ---------------------------------------------------------------------------------------
// A running plugin
// ---------------------------------------------------------------------------------------
bool Hosted::start(double sr) {
    std::lock_guard<std::mutex> lk(running);
    int before = delay.load();
    rate = activate(sr) ? sr : 0;
    if (delay.load() != before) latencyChanged = true;
    return rate > 0;
}

bool Hosted::run(const float* inL, const float* inR, const float* keyL, const float* keyR, float* outL, float* outR, int n,
                 const std::vector<HostEvent>& events, const SongPos& pos, double tempo) {
    std::unique_lock<std::mutex> lk(running, std::try_to_lock);
    if (!lk.owns_lock() || rate <= 0) return false;
    static const float quiet[BLOCK] = {0};
    const float *in[2] = {inL ? inL : quiet, inR ? inR : quiet}, *key[2] = {keyL ? keyL : quiet, keyR ? keyR : quiet};
    float* out[2] = {outL, outR};
    process(in, key, out, n, events, pos, tempo);
    // a plugin that goes wrong must not reach the speakers or spoil everything after it
    for (float* o : out) for (int i = 0; i < n; i++) if (!(std::fabs(o[i]) < 64.f)) o[i] = 0;
    return true;
}

QByteArray Hosted::state() {
    if (stateChanged.exchange(false) || stateText.isEmpty()) stateText = save().toBase64();
    return stateText;
}

bool Hosted::setState(const QByteArray& text) {
    if (!stateChanged.load() && text == stateText) return true;
    QByteArray data = QByteArray::fromBase64(text);
    if (data.isEmpty()) return false;
    std::lock_guard<std::mutex> lk(running);
    { std::lock_guard<std::mutex> e(editMtx); edits.clear(); }
    if (!load(data)) return false;
    stateText = text; stateChanged = false;
    return true;
}

void Hosted::report(int i, float v) {
    if (i < 0 || i >= (int)params.size()) return;
    if (i < (int)sent.size() && sent[(size_t)i] == v) return;  // only repeats what it was told
    std::lock_guard<std::mutex> lk(editMtx);
    for (auto& e : edits) if (e.first == i) { e.second = v; edited = true; return; }
    edits.push_back({i, v});
    edited = true;
}

bool Hosted::takeEdits(std::vector<std::pair<int, float>>& out) {
    out.clear();
    if (!edited.exchange(false)) return false;
    std::lock_guard<std::mutex> lk(editMtx);
    out.swap(edits);
    return !out.empty();
}

std::shared_ptr<Hosted> loadHosted(const PluginInfo& i, std::string* err) {
    std::shared_ptr<Hosted> h;
    if (i.format == "clap") h = loadClap(i, err);
    else if (i.format == "lv2") h = loadLv2(i, err);
    else if (i.format == "vst3") h = loadVst3(i, err);
    else if (err) *err = "Unknown plugin format " + i.format;
    if (h) {
        h->info = i;
        h->sent.resize(h->params.size());
        for (size_t k = 0; k < h->params.size(); k++) h->sent[k] = h->params[k].v;
    }
    return h;
}

// ---------------------------------------------------------------------------------------
// Instrument and effect wrappers
// ---------------------------------------------------------------------------------------
HostedPart* hostedPart(Plugin* p) { return dynamic_cast<HostedPart*>(p); }

QJsonObject HostedPart::toJson(const Plugin& p) const {
    if (!host) return lost;
    QJsonObject o = Hosts::json(host->info), changed;
    o["instance"] = instance;
    o["state"] = QString::fromLatin1(host->state());
    // settings the plugin has not heard of yet, or that automation is moving at the moment
    for (size_t i = 0; i < p.params.size(); i++) if (p.params[i].v != host->sent[i]) changed[QString::fromStdString(p.params[i].id)] = p.params[i].v;
    if (!changed.isEmpty()) o["params"] = changed;
    return o;
}

// "7600.000000" -> "7600", "60.000004 %" -> "60 %"
static std::string tidy(const std::string& s) {
    size_t dot = s.find('.'), from = dot, end = dot;
    if (dot == std::string::npos) return s;
    while (from > 0 && isdigit((unsigned char)s[from - 1])) from--;
    for (end = dot + 1; end < s.size() && isdigit((unsigned char)s[end]);) end++;
    size_t whole = dot - from, digits = end - dot - 1;
    if (!whole || digits < 3 || (end < s.size() && (s[end] == '.' || isalpha((unsigned char)s[end])))) return s;
    size_t keep = whole >= 3 ? 0 : whole == 2 ? 1 : 2;
    std::string n = QByteArray::number(QByteArray::fromStdString(s.substr(from, end - from)).toDouble(), 'f', (int)keep).toStdString();
    if (keep) { while (n.back() == '0') n.pop_back(); if (n.back() == '.') n.pop_back(); }
    return s.substr(0, from) + n + s.substr(end);
}

void HostedPart::setup(Plugin& p) {
    p.name = host->info.name;
    p.params = host->params;
    Hosted* h = host.get();
    for (size_t i = 0; i < p.params.size(); i++) {
        p.params[i].v = h->sent[i];
        p.params[i].show = [h, i](float v) { return tidy(h->text((int)i, v)); };
    }
    events.reserve(p.params.size() + 512);
}

void HostedPart::prepareHost(double sr) {
    if (!host) return;
    if (keepRunning && host->rate == sr) { keepRunning = false; return; }
    keepRunning = false;
    host->start(sr);
}

void HostedPart::collect(Plugin& p) {
    size_t n = std::min(p.params.size(), host->sent.size());
    for (size_t i = 0; i < n; i++) {
        float v = p.params[i].value();
        if (v == host->sent[i] || events.size() >= events.capacity()) continue;
        host->sent[i] = v; host->stateChanged = true;
        events.push_back({HostEvent::Parameter, (int)i, v});
    }
}

void HostedInstrument::noteOn(int note, float vel) {
    if (!host || note < 0 || note > 127 || events.size() >= events.capacity()) return;
    if (held[note]) events.push_back({HostEvent::NoteOff, note, 0});
    held[note] = true;
    events.push_back({HostEvent::NoteOn, note, vel});
}

void HostedInstrument::noteOff(int note) {
    if (!host || note < 0 || note > 127 || !held[note]) return;
    held[note] = false;
    events.push_back({HostEvent::NoteOff, note, 0});
}

void HostedInstrument::allOff() { for (int i = 0; i < 128; i++) noteOff(i); }

void HostedInstrument::render(float* L, float* R, int n) {
    if (!host) return;
    collect(*this);
    if (bend != bent) { bent = bend; events.push_back({HostEvent::Bend, 0, bend}); }
    float l[Hosted::BLOCK], r[Hosted::BLOCK];
    for (int at = 0; at < n; at += Hosted::BLOCK) {
        int k = std::min(n - at, Hosted::BLOCK);
        if (!host->run(nullptr, nullptr, nullptr, nullptr, l, r, k, events, pos, tempo)) return;  // the notes wait for the next block
        events.clear();
        for (int i = 0; i < k; i++) { L[at + i] += l[i]; R[at + i] += r[i]; }
    }
}

void HostedEffect::process(float* L, float* R, int n) {
    if (!host) return;
    collect(*this);
    float l[Hosted::BLOCK], r[Hosted::BLOCK];
    for (int at = 0; at < n; at += Hosted::BLOCK) {
        int k = std::min(n - at, Hosted::BLOCK);
        if (!host->run(L + at, R + at, keyL ? keyL + at : nullptr, keyR ? keyR + at : nullptr, l, r, k, events, pos, tempo)) return;
        events.clear();
        std::memcpy(L + at, l, sizeof(float) * (size_t)k); std::memcpy(R + at, r, sizeof(float) * (size_t)k);
    }
}

QJsonObject Hosts::json(const PluginInfo& i) {
    return {{"type", "outside"}, {"format", QString::fromStdString(i.format)}, {"path", QString::fromStdString(i.path)}, {"plugin", QString::fromStdString(i.id)},
            {"name", QString::fromStdString(i.name)}, {"vendor", QString::fromStdString(i.vendor)}, {"instrument", i.instrument}};
}

void Hosts::attach(Plugin& p, HostedPart& part, const QJsonObject& o, std::string* err) {
    p.type = "outside";
    PluginInfo i;
    auto str = [&](const char* k) { return o[k].toString().toStdString(); };
    i.format = str("format"); i.path = str("path"); i.id = str("plugin"); i.name = str("name"); i.vendor = str("vendor"); i.instrument = o["instrument"].toBool();
    part.instance = o["instance"].toInt();
    if (part.instance <= 0 || std::count(taken.begin(), taken.end(), part.instance)) part.instance = last + 1;
    last = std::max(last, part.instance);
    taken.push_back(part.instance);
    known.erase(std::remove_if(known.begin(), known.end(), [](auto& k) { return k.second.expired(); }), known.end());
    for (auto& k : known) if (k.first == part.instance)
        if (auto h = k.second.lock()) if (h->info.id == i.id && h->info.format == i.format) { part.host = h; part.keepRunning = true; }
    std::string why;
    if (!part.host) {
        if (disabled) why = "opened without outside plugins";
        else {
            part.host = loadHosted(i, &why);
            // the same plugin may have moved, for example after an update of the system
            if (!part.host) for (const PluginInfo& other : PluginList::get().plugins)
                if (other.id == i.id && other.format == i.format && other.path != i.path && (part.host = loadHosted(other, &why))) break;
        }
        // running before it gets its settings: some plugins cannot take them earlier
        if (part.host && !part.host->start(rate)) { part.host = nullptr; why = "it did not start"; }
        if (part.host) known.push_back({part.instance, part.host});
    }
    if (!part.host) {
        part.lost = o;
        p.name = i.name + " (not available)";
        if (err) *err = i.name + ": " + why;
        return;
    }
    if (o.contains("state")) part.host->setState(o["state"].toString().toLatin1());
    part.setup(p);
    QJsonObject changed = o["params"].toObject();
    for (auto it = changed.begin(); it != changed.end(); ++it) p.set(it.key().toStdString(), (float)it.value().toDouble());
}

std::unique_ptr<Instrument> Hosts::instrument(const QJsonObject& o, std::string* err) {
    auto p = std::make_unique<HostedInstrument>();
    attach(*p, *p, o, err);
    return p;
}

std::unique_ptr<Effect> Hosts::effect(const QJsonObject& o, std::string* err) {
    auto p = std::make_unique<HostedEffect>();
    attach(*p, *p, o, err);
    p->canKey = p->host && p->host->keyed;
    return p;
}

// ---------------------------------------------------------------------------------------
// Finding installed plugins
// ---------------------------------------------------------------------------------------
bool hostSupports(const std::string& f) {
#ifndef TONEWRIGHT_LV2
    if (f == "lv2") return false;
#endif
    return f == "clap" || f == "vst3" || f == "lv2";
}

int scanMain(int argc, char** argv) {
    if (argc < 5) return 2;
    std::string format = argv[2], path = argv[3], err;
    std::vector<PluginInfo> found;
    if (format == "clap") found = scanClap(path, &err);
    else if (format == "vst3") found = scanVst3(path, &err);
    else if (format == "lv2") found = scanLv2();
    QJsonArray a;
    for (const PluginInfo& i : found) { QJsonObject o = Hosts::json(i); o.remove("type"); o["version"] = QString::fromStdString(i.version); a.append(o); }
    QFile f(QString::fromLocal8Bit(argv[4]));  // not the standard output: plugins print there too
    if (!f.open(QIODevice::WriteOnly)) return 1;
    f.write((err.empty() ? QJsonDocument(a) : QJsonDocument(QJsonObject{{"error", QString::fromStdString(err)}})).toJson(QJsonDocument::Compact));
    f.close();
    _exit(0);  // some plugins crash while they are unloaded
}

static QStringList folders(const char* env, const char* home, const char* name) {
    QStringList out;
    for (const QString& p : qEnvironmentVariable(env).split(':', Qt::SkipEmptyParts)) out << p;
    out << QDir::homePath() + "/" + home;
    for (const char* base : {"/usr/local/lib/", "/usr/lib/", "/usr/lib64/", "/usr/lib/x86_64-linux-gnu/", "/usr/lib/aarch64-linux-gnu/"}) out << QString(base) + name;
    return out;
}

PluginList& PluginList::get() { static PluginList l; return l; }

QString PluginList::cacheFile() { return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/tonewright/plugins.json"; }

void PluginList::scan(bool everything) {
    if (scanning()) return;
    if (cache.isEmpty()) { QFile f(cacheFile()); if (f.open(QIODevice::ReadOnly)) cache = QJsonDocument::fromJson(f.readAll()).object(); }
    if (everything) cache = {};
    QJsonObject keep;
    auto consider = [&](const std::string& format, const QString& path, const QString& stamp) {
        QString key = QString::fromStdString(format) + ":" + path;
        if (keep.contains(key)) return;
        QJsonObject old = cache[key].toObject();
        if (old["stamp"].toString() == stamp) { keep[key] = old; return; }
        keep[key] = QJsonObject{{"stamp", stamp}, {"broken", true}};  // until its scan has ended well
        queue << Job{format, path.toStdString()};
    };
    QSet<QString> seen;
    auto files = [&](const char* format, const QStringList& dirs, const QString& ending) {
        for (const QString& d : dirs) {
            QDirIterator it(d, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
            for (int n = 0; it.hasNext() && n < 20000; n++) {
                QString p = it.next();
                if (!p.endsWith(ending) || p.mid(d.size()).section(ending, 0, 0).size() + d.size() + ending.size() != p.size()) continue;  // not something inside a bundle
                QString real = QFileInfo(p).canonicalFilePath();
                if (real.isEmpty() || seen.contains(real)) continue;
                seen.insert(real);
                consider(format, p, QString::number(QFileInfo(real).lastModified().toSecsSinceEpoch()));
            }
        }
    };
    files("clap", folders("CLAP_PATH", ".clap", "clap"), ".clap");
    files("vst3", folders("VST3_PATH", ".vst3", "vst3"), ".vst3");
    if (hostSupports("lv2")) {
        qint64 newest = 0; int count = 0;
        for (const QString& d : folders("LV2_PATH", ".lv2", "lv2"))
            for (const QFileInfo& i : QDir(d).entryInfoList({"*.lv2"}, QDir::Dirs)) { newest = std::max(newest, i.lastModified().toSecsSinceEpoch()); count++; }
        if (count) consider("lv2", "", QString("%1/%2").arg(newest).arg(count));
    }
    cache = keep;
    collect();
    for (int i = 0; i < 3; i++) next();
    if (queue.isEmpty() && !active) emit changed();
}

void PluginList::next() {
    if (queue.isEmpty()) return;
    Job j = queue.takeFirst();
    active++;
    auto* p = new QProcess(this);
    QString result = QDir::tempPath() + QString("/tonewright-scan-%1-%2.json").arg(getpid()).arg((quintptr)p, 0, 16);
    p->setStandardOutputFile(QProcess::nullDevice()); p->setStandardErrorFile(QProcess::nullDevice());
    auto done = [this, p, j, result](bool ok) {
        if (p->property("done").toBool()) return;
        p->setProperty("done", true);
        QFile f(result);
        QJsonDocument doc;
        if (ok && f.open(QIODevice::ReadOnly)) doc = QJsonDocument::fromJson(f.readAll());
        f.close(); f.remove();
        QString key = QString::fromStdString(j.format + ":" + j.path);
        QJsonObject o = cache[key].toObject();
        if (doc.isArray()) { o.remove("broken"); o["plugins"] = doc.array(); }
        else o["why"] = doc.isObject() ? doc["error"].toString() : QString("it crashed or did not answer");
        cache[key] = o;
        p->deleteLater();
        active--;
        collect();
        next();
        if (!scanning()) {
            QDir().mkpath(QFileInfo(cacheFile()).path());
            QSaveFile c(cacheFile());
            if (c.open(QIODevice::WriteOnly)) { c.write(QJsonDocument(cache).toJson(QJsonDocument::Compact)); c.commit(); }
        }
        emit changed();
    };
    connect(p, &QProcess::finished, this, [done](int code, QProcess::ExitStatus s) { done(code == 0 && s == QProcess::NormalExit); });
    connect(p, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) done(false); });
    QTimer::singleShot(30000, p, [p] { p->kill(); });
    p->start(QCoreApplication::applicationFilePath(), {"--scan-plugin", QString::fromStdString(j.format), QString::fromStdString(j.path), result});
}

void PluginList::collect() {
    plugins.clear(); broken.clear();
    for (auto it = cache.begin(); it != cache.end(); ++it) {
        QJsonObject o = it.value().toObject();
        if (o["broken"].toBool()) { bool waiting = false; for (const Job& j : queue) waiting |= it.key().toStdString() == j.format + ":" + j.path; if (!waiting) broken.push_back({it.key().section(':', 1), o["why"].toString()}); }
        for (const QJsonValue& v : o["plugins"].toArray()) {
            QJsonObject q = v.toObject();
            auto str = [&](const char* k) { return q[k].toString().toStdString(); };
            plugins.push_back({str("format"), str("path"), str("plugin"), str("name"), str("vendor"), str("version"), q["instrument"].toBool()});
        }
    }
    std::sort(plugins.begin(), plugins.end(), [](const PluginInfo& a, const PluginInfo& b) { int c = strcasecmp(a.name.c_str(), b.name.c_str()); return c ? c < 0 : a.format < b.format; });
}
