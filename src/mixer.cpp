// Mixer tab: one strip per track and shared effect, plus the master with its loudness meter.
#include "ui.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace {
constexpr float UNITY = 0.8165f;  // fader position of 0 dB

QString dbText(float fader) {
    float g = fader * fader * 1.5f;
    return g < 1e-4f ? "-∞ dB" : QString::number(20 * std::log10(g), 'f', 1) + " dB";
}

// Vertical fader with the level meter behind it.
class Fader : public QWidget {
public:
    std::function<float()> get;
    std::function<void(float)> set;
    std::function<void()> done;
    float l = 0, r = 0;
    Fader() { setMinimumHeight(96); setFixedWidth(46); setCursor(Qt::SizeVerCursor); setToolTip("Volume (double-click for 0 dB)"); }
    void level(float pl, float pr) { l = std::max(pl, l * 0.82f); r = std::max(pr, r * 0.82f); update(); }
protected:
    int yOf(float v) const { return height() - 10 - (int)(v * (height() - 20)); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        auto bar = [&](int x, float v) {
            double db = 20 * std::log10(std::max(1e-4f, v)), h = std::min(1.0, std::max(0.0, (db + 48) / 48)) * (height() - 20);
            p.fillRect(QRectF(x, 10, 6, height() - 20), QColor("#0d0f13"));
            p.fillRect(QRectF(x, height() - 10 - h, 6, h), v > 0.9f ? theme::record : (db > -9 ? theme::accent : QColor("#3ecf8e")));
        };
        bar(30, l); bar(38, r);
        p.fillRect(12, 10, 4, height() - 20, theme::line);
        p.setPen(theme::dim); p.drawLine(4, yOf(UNITY), 24, yOf(UNITY));
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(theme::bg, 1)); p.setBrush(theme::text);
        p.drawRoundedRect(QRectF(3, yOf(get()) - 7, 22, 14), 3, 3);
        p.setPen(QPen(theme::accent, 2)); p.drawLine(QPointF(6, yOf(get())), QPointF(22, yOf(get())));
    }
    void mousePressEvent(QMouseEvent* e) override { from = get(); y = e->pos().y(); }
    void mouseMoveEvent(QMouseEvent* e) override {
        float k = e->modifiers() & Qt::ShiftModifier ? 0.2f : 1;
        set(std::min(1.f, std::max(0.f, from + k * (y - e->pos().y()) / (height() - 20)))); update();
    }
    void mouseReleaseEvent(QMouseEvent*) override { if (get() != from) done(); }
    void mouseDoubleClickEvent(QMouseEvent*) override { set(UNITY); update(); done(); from = get(); }
    void wheelEvent(QWheelEvent* e) override { set(std::min(1.f, std::max(0.f, get() + (e->angleDelta().y() > 0 ? 0.02f : -0.02f)))); update(); done(); e->accept(); }
private:
    float from = 0; int y = 0;
};

QLabel* small(const QString& t, const char* name = "dim") {
    auto* l = new QLabel(t); l->setObjectName(name); l->setAlignment(Qt::AlignCenter);
    QFont f = l->font(); f.setPointSizeF(8); l->setFont(f);
    return l;
}
}  // namespace

struct MixerPanel::Strip {
    int track;
    QFrame* box;
    Fader* fader;
    QLabel* db;
    QToolButton *mute, *solo;
};

MixerPanel::~MixerPanel() { qDeleteAll(strips); }

MixerPanel::MixerPanel(Studio* s, QWidget* parent) : QWidget(parent), st(s) {
    auto* h = new QHBoxLayout(this); h->setContentsMargins(8, 6, 8, 6); h->setSpacing(8);
    area = new QScrollArea; area->setFrameShape(QFrame::NoFrame); area->setWidgetResizable(true);
    h->addWidget(area, 1);

    auto* box = new QFrame; box->setObjectName("card"); box->setFixedWidth(200);
    auto* v = new QVBoxLayout(box); v->setContentsMargins(10, 8, 10, 8); v->setSpacing(4);
    v->addWidget(small("Master", "title"));
    auto* row = new QHBoxLayout; row->setSpacing(10);
    auto* f = new Fader;
    f->get = [s] { return s->eng.proj.masterVol; };
    f->set = [s](float x) { s->eng.proj.masterVol = x; emit s->transportChanged(); };
    f->done = [s] { s->commit(); };
    master = f;
    auto* left = new QVBoxLayout; left->addWidget(f, 1, Qt::AlignHCenter); masterDb = small(""); left->addWidget(masterDb);
    row->addLayout(left);
    auto* meter = new QVBoxLayout; meter->setSpacing(1);
    auto value = [&](const QString& name, const QString& tip) {
        auto* a = small(name); auto* b = new QLabel("–"); b->setAlignment(Qt::AlignCenter); b->setObjectName("title");
        a->setToolTip(tip); b->setToolTip(tip);
        meter->addWidget(a); meter->addWidget(b);
        return b;
    };
    lufsI = value("Song so far", "Integrated loudness in LUFS since playback started (EBU R 128). Streaming services play music at about -14 LUFS.");
    lufsS = value("Last 3 seconds", "Short-term loudness in LUFS");
    lufsM = value("Right now", "Momentary loudness in LUFS (0.4 seconds)");
    peak = value("True peak", "Highest peak since playback started, in dBTP. Below -1 is safe for streaming.");
    auto* reset = new QToolButton; reset->setObjectName("mini"); reset->setText("Reset"); reset->setFocusPolicy(Qt::NoFocus);
    connect(reset, &QToolButton::clicked, this, [s] { auto lk = s->lock(); s->eng.loudness.reset(); });
    meter->addWidget(reset, 0, Qt::AlignHCenter);
    row->addLayout(meter, 1);
    v->addLayout(row, 1);
    h->addWidget(box);
    connect(st, &Studio::structureChanged, this, &MixerPanel::rebuild);
    rebuild();
}

void MixerPanel::rebuild() {
    qDeleteAll(strips); strips.clear();
    if (QWidget* old = area->takeWidget()) { old->hide(); old->deleteLater(); }
    auto* inner = new QWidget;
    auto* h = new QHBoxLayout(inner); h->setContentsMargins(0, 0, 0, 0); h->setSpacing(6);
    Studio* s = st;
    std::vector<int> buses, all;
    for (int i = 0; i < s->trackCount(); i++) (s->track(i)->type == Track::Bus ? buses : all).push_back(i);
    all.insert(all.end(), buses.begin(), buses.end());
    for (int i : all) {
        Track* t = s->track(i);
        int id = t->id;
        bool isBus = t->type == Track::Bus;
        auto* box = new QFrame; box->setObjectName("card"); box->setFixedWidth(104);
        auto* v = new QVBoxLayout(box); v->setContentsMargins(6, 6, 6, 6); v->setSpacing(3);
        auto* name = small(QString()); name->setToolTip(QString::fromStdString(t->name));
        name->setText(name->fontMetrics().elidedText(QString::fromStdString(t->name), Qt::ElideRight, 78));
        name->setStyleSheet("color:#10131a;border-radius:4px;padding:2px;background:" + theme::trackColor(t->color).name());
        v->addWidget(name);
        if (isBus) v->addWidget(small(t->fx.empty() ? "Group" : "Shared effect"));
        else {
            auto* out = new QComboBox; out->setFocusPolicy(Qt::NoFocus); out->setToolTip("Where this track plays: straight to the master, or into a group");
            out->addItem("Master", 0);
            for (int b : buses) { out->addItem(QString::fromStdString(s->track(b)->name), s->track(b)->id); if (s->track(b)->id == t->out) out->setCurrentIndex(out->count() - 1); }
            connect(out, &QComboBox::activated, box, [s, id, out] { if (Track* t = s->eng.proj.byId(id)) { { auto lk = s->lock(); t->out = out->currentData().toInt(); } s->commit(); } });
            v->addWidget(out);
            std::vector<int> effects;  // plain groups are chosen above and need no send
            for (int b : buses) {
                bool used = !s->track(b)->fx.empty();
                for (const Send& sd : t->sends) used |= sd.bus == s->track(b)->id && sd.level > 0;
                if (used) effects.push_back(b);
            }
            if (!effects.empty()) {
                auto* grid = new QGridLayout; grid->setSpacing(1);
                int n = 0;
                for (int b : effects) {
                    Track* bus = s->track(b);
                    int busId = bus->id;
                    level.push_back(std::make_unique<float>(0.f));
                    float* x = level.back().get();
                    for (const Send& sd : t->sends) if (sd.bus == busId) *x = sd.level;
                    auto* k = new Knob("Send", x, 0, 1, 0);
                    k->setToolTip("How much of this track goes to " + QString::fromStdString(bus->name));
                    connect(k, &Knob::changed, box, [s, id, busId, x] { for (int j = 0; j < s->trackCount(); j++) if (s->track(j)->id == id) s->setSend(j, busId, *x); });
                    connect(k, &Knob::released, box, [s] { s->commit(); });
                    auto* c = new QVBoxLayout; c->setSpacing(0); c->addWidget(k, 0, Qt::AlignHCenter);
                    auto* l = small(""); l->setText(l->fontMetrics().elidedText(QString::fromStdString(bus->name), Qt::ElideRight, 44)); c->addWidget(l);
                    grid->addLayout(c, n / 2, n % 2); n++;
                }
                v->addLayout(grid);
            }
        }
        auto* mid = new QHBoxLayout; mid->setSpacing(4);
        auto* f = new Fader;
        f->get = [s, id] {
            Track* t = s->eng.proj.byId(id);
            if (!t) return 0.f;
            AutoLane* l = t->lane("vol");
            return l && l->active() && !s->autoWrite ? l->at(s->eng.posBeats()) : t->vol;
        };
        f->set = [s, id](float x) { if (Track* t = s->eng.proj.byId(id)) t->vol = x; };
        f->done = [s] { s->commit(); emit s->controlsChanged(); };
        mid->addWidget(f);
        auto* side = new QVBoxLayout; side->setSpacing(4);
        auto* pan = new Knob("Pan", &t->pan, -1, 1, 0); pan->setToolTip("Pan (double-click to center)");
        connect(pan, &Knob::released, box, [s] { s->commit(); emit s->controlsChanged(); });
        auto btn = [&](const char* text, const char* obj, bool on, bool Track::*field) {
            auto* b = new QToolButton; b->setText(text); b->setObjectName(obj); b->setCheckable(true); b->setChecked(on); b->setFixedSize(26, 22);
            b->setFocusPolicy(Qt::NoFocus); b->setStyleSheet("padding:0;font-weight:bold;");
            connect(b, &QToolButton::clicked, box, [s, id, field](bool c) { if (Track* t = s->eng.proj.byId(id)) { t->*field = c; s->commit(); emit s->controlsChanged(); } });
            return b;
        };
        auto* m = btn("M", "mute", t->mute, &Track::mute); auto* so = btn("S", "solo", t->solo, &Track::solo);
        side->addWidget(pan); side->addWidget(m, 0, Qt::AlignHCenter); side->addWidget(so, 0, Qt::AlignHCenter); side->addStretch();
        mid->addLayout(side);
        v->addLayout(mid, 1);
        auto* db = small(""); v->addWidget(db);
        h->addWidget(box);
        strips.push_back(new Strip{i, box, f, db, m, so});
        box->installEventFilter(this);
    }
    auto* add = new QToolButton; add->setIcon(theme::icon("plus", theme::text, 14)); add->setText(" Shared Effect");
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); add->setPopupMode(QToolButton::InstantPopup); add->setFocusPolicy(Qt::NoFocus);
    add->setToolTip("One effect that several tracks can use. Turn up a track's send knob to feed it.");
    auto* menu = new QMenu(add);
    for (auto& k : std::vector<std::pair<QString, QString>>{{"Reverb", "reverb"}, {"Delay", "delay"}, {"Chorus", "chorus"}, {"Empty Group", ""}})
        menu->addAction(k.first, s, [s, kind = k.second] { QTimer::singleShot(0, s, [s, kind] { s->addBus(kind); }); });
    add->setMenu(menu);
    h->addWidget(add, 0, Qt::AlignVCenter);
    h->addStretch();
    area->setWidget(inner);
    while (level.size() > 4096) level.erase(level.begin());  // values of long gone knobs
}

bool MixerPanel::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::MouseButtonPress) for (Strip* s : strips) if (s->box == o) st->selectTrack(s->track);
    return false;
}

void MixerPanel::tick(float masterL, float masterR) {
    if (!isVisible()) return;
    for (Strip* s : strips) {
        Track* t = st->track(s->track);
        if (!t) continue;
        s->fader->level(t->showL, t->showR);
        QString d = dbText(s->fader->get());
        if (s->db->text() != d) s->db->setText(d);
        if (s->mute->isChecked() != t->mute) s->mute->setChecked(t->mute);
        if (s->solo->isChecked() != t->solo) s->solo->setChecked(t->solo);
    }
    static_cast<Fader*>(master)->level(masterL, masterR);
    masterDb->setText(dbText(st->eng.proj.masterVol));
    auto show = [](QLabel* l, float v, float warn) {
        QString t = v <= -100 ? "–" : QString::number(v, 'f', 1);
        if (l->text() == t) return;
        l->setText(t);
        l->setStyleSheet(v > warn ? "color:#ef4444;" : "");
    };
    const Loudness& m = st->eng.loudness;
    show(lufsI, m.integrated, 100); show(lufsS, m.shortTerm, 100); show(lufsM, m.momentary, 100); show(peak, m.truePeak, -0.1f);
}
