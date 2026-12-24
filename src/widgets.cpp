// Theme, knobs, track headers, plugin panel, library, loop browser, on-screen keyboard.
#include "ui.h"
#include <QHideEvent>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QStandardPaths>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

// ---------------------------------------------------------------------------------------
// Theme
// ---------------------------------------------------------------------------------------
QColor theme::trackColor(int i) {
    static const QColor c[] = {QColor("#4f9cf5"), QColor("#3ecf8e"), QColor("#f5a524"), QColor("#e5637a"),
                               QColor("#a47cf3"), QColor("#35c4c9"), QColor("#e88a4a"), QColor("#9bbf3b")};
    return c[((i % 8) + 8) % 8];
}

QIcon theme::icon(const QString& kind, const QColor& col, int size) {
    QPixmap pm(size * 2, size * 2);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen); p.setBrush(col);
    double s = size, m = s * 0.22;
    if (kind == "play") { QPolygonF t; t << QPointF(m + 1, m) << QPointF(s - m + 1, s / 2) << QPointF(m + 1, s - m); p.drawPolygon(t); }
    else if (kind == "stop") p.drawRoundedRect(QRectF(m, m, s - 2 * m, s - 2 * m), 2, 2);
    else if (kind == "record") p.drawEllipse(QRectF(m, m, s - 2 * m, s - 2 * m));
    else if (kind == "rewind") {
        p.drawRect(QRectF(m, m, 2.5, s - 2 * m));
        QPolygonF t; t << QPointF(s - m, m) << QPointF(m + 3, s / 2) << QPointF(s - m, s - m); p.drawPolygon(t);
    } else if (kind == "loop") {
        p.setBrush(Qt::NoBrush); p.setPen(QPen(col, 2));
        p.drawRoundedRect(QRectF(m - 1, m + 2, s - 2 * m + 2, s - 2 * m - 4), 5, 5);
        p.setPen(Qt::NoPen); p.setBrush(col);
        QPolygonF t; t << QPointF(s / 2 - 1, m - 2) << QPointF(s / 2 + 5, m + 2) << QPointF(s / 2 - 1, m + 6); p.drawPolygon(t);
    } else if (kind == "metro") {
        QPolygonF t; t << QPointF(s / 2 - 3, m - 1) << QPointF(s / 2 + 3, m - 1) << QPointF(s - m, s - m) << QPointF(m, s - m);
        p.setBrush(Qt::NoBrush); p.setPen(QPen(col, 1.8)); p.drawPolygon(t);
        p.drawLine(QPointF(s / 2, s - m - 2), QPointF(s - m - 1, m + 1));
    } else if (kind == "plus") {
        p.drawRect(QRectF(s / 2 - 1, m, 2, s - 2 * m)); p.drawRect(QRectF(m, s / 2 - 1, s - 2 * m, 2));
    }
    return QIcon(pm);
}

QString theme::styleSheet() {
    return R"(
QWidget { background: #16181d; color: #e6e8ee; font-size: 12px; }
QMainWindow::separator { background: #343946; width: 1px; height: 1px; }
QMenuBar { background: #1f2229; } QMenuBar::item:selected { background: #343946; }
QMenu { background: #272b34; border: 1px solid #343946; padding: 4px; }
QMenu::item { padding: 5px 22px; border-radius: 4px; } QMenu::item:selected { background: #f5a524; color: #16181d; }
QMenu::item:disabled { color: #5d6474; } QMenu::separator { height: 1px; background: #343946; margin: 4px 8px; }
QToolButton, QPushButton { background: #272b34; border: 1px solid #343946; border-radius: 6px; padding: 4px 9px; }
QToolButton:hover, QPushButton:hover { background: #313642; }
QToolButton:checked { background: #f5a524; color: #16181d; border-color: #f5a524; }
QToolButton#rec:checked { background: #ef4444; border-color: #ef4444; }
QToolButton#mute:checked { background: #4f9cf5; border-color: #4f9cf5; color: #10131a; }
QToolButton#solo:checked { background: #f5d524; border-color: #f5d524; color: #10131a; }
QToolButton#mini { padding: 1px 4px; border-radius: 4px; font-weight: bold; font-size: 10px; }
QToolButton::menu-indicator { image: none; }
QLabel { background: transparent; }
QLabel#lcd { background: #0d0f13; border: 1px solid #343946; border-radius: 6px; padding: 4px 12px;
             font-family: monospace; font-size: 17px; color: #f5c46b; }
QLabel#dim { color: #8b93a5; } QLabel#title { font-weight: bold; font-size: 13px; }
QFrame#card { background: #1f2229; border: 1px solid #343946; border-radius: 10px; }
QFrame#card QWidget { background: transparent; }
QFrame#card QComboBox, QFrame#card QToolButton { background: #272b34; }
QFrame#card QToolButton:checked { background: #f5a524; color: #16181d; }
QSlider::groove:horizontal { height: 4px; background: #343946; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #8b93a5; border-radius: 2px; }
QSlider::handle:horizontal { width: 12px; margin: -5px 0; border-radius: 6px; background: #e6e8ee; }
QComboBox, QDoubleSpinBox, QSpinBox, QLineEdit { background: #272b34; border: 1px solid #343946; border-radius: 6px; padding: 3px 6px; }
QComboBox QAbstractItemView { background: #272b34; selection-background-color: #f5a524; selection-color: #16181d; }
QTreeWidget, QListWidget { background: #1b1e25; border: none; outline: none; }
QTreeWidget::item, QListWidget::item { padding: 4px 2px; }
QTreeWidget::item:selected, QListWidget::item:selected { background: #f5a524; color: #16181d; }
QTabWidget::pane { border-top: 1px solid #343946; }
QTabBar::tab { background: #1f2229; padding: 6px 16px; border: none; color: #8b93a5; }
QTabBar::tab:selected { color: #e6e8ee; border-bottom: 2px solid #f5a524; }
QScrollBar:horizontal { height: 11px; background: #16181d; } QScrollBar:vertical { width: 11px; background: #16181d; }
QScrollBar::handle { background: #3a404e; border-radius: 4px; min-width: 24px; min-height: 24px; margin: 2px; }
QScrollBar::add-line, QScrollBar::sub-line, QScrollBar::add-page, QScrollBar::sub-page { background: none; border: none; width: 0; height: 0; }
QSplitter::handle { background: #343946; }
QStatusBar { background: #1f2229; color: #8b93a5; }
QCheckBox { background: transparent; spacing: 7px; }
QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid #5d6474; border-radius: 3px; background: #1b1e25; }
QCheckBox::indicator:hover { border-color: #8b93a5; } QCheckBox::indicator:checked { background: #f5a524; border-color: #f5a524; }
QToolTip { background: #272b34; color: #e6e8ee; border: 1px solid #343946; }
)";
}

// ---------------------------------------------------------------------------------------
// Knob
// ---------------------------------------------------------------------------------------
Knob::Knob(Param* p, QWidget* parent) : QWidget(parent), param(p) {
    label = QString::fromStdString(p->name); setToolTip(label + "\nRight-click for automation"); val = &p->v; mn = p->min; mx = p->max; def = p->def;
    isLog = p->log && p->min > 0; isInt = p->integer; unit = QString::fromStdString(p->unit);
    setFixedSize(70, 84);
    setCursor(Qt::SizeVerCursor);
}

Knob::Knob(const QString& l, float* v, float a, float b, float d, QWidget* parent)
    : QWidget(parent), label(l), val(v), mn(a), mx(b), def(d) {
    compact = true;
    setFixedSize(30, 30);
    setCursor(Qt::SizeVerCursor);
}

float Knob::norm() const {
    float v = std::min(mx, std::max(mn, param && !dragging ? param->value() : *val));
    if (isLog) return std::log(v / mn) / std::log(mx / mn);
    return (v - mn) / (mx - mn);
}

void Knob::setNorm(float t) {
    t = std::min(1.f, std::max(0.f, t));
    float v = isLog ? mn * std::pow(mx / mn, t) : mn + (mx - mn) * t;
    if (isInt) v = std::round(v);
    if (v != *val) { *val = v; emit changed(); update(); }
}

QString Knob::valueText() const {
    float v = param && !dragging ? param->value() : *val;
    if (param && param->show) return QString::fromStdString(param->show(v));
    if (isInt) return QString::number((int)std::lround(v));
    if (unit == "%") return QString::number((int)std::lround(v * 100)) + "%";
    if (unit == "Hz" && v >= 1000) return QString::number(v / 1000.0, 'f', 1) + " kHz";
    int dec = std::fabs(v) >= 100 ? 0 : (std::fabs(v) >= 10 ? 1 : 2);
    return QString::number(v, 'f', dec) + (unit.isEmpty() ? "" : " " + unit);
}

void Knob::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    double d = compact ? 24 : 40;
    QRectF r((width() - d) / 2, compact ? 3 : 18, d, d);
    double t = norm();
    bool bipolar = mn < 0 && mx > 0 && !isLog;
    p.setPen(QPen(theme::line, compact ? 2.5 : 3.5, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(r, 225 * 16, -270 * 16);
    p.setPen(QPen(param && param->automated ? QColor("#4f9cf5") : theme::accent, compact ? 2.5 : 3.5, Qt::SolidLine, Qt::RoundCap));
    if (bipolar) p.drawArc(r, 90 * 16, (int)(-(t - 0.5) * 270 * 16));
    else p.drawArc(r, 225 * 16, (int)(-t * 270 * 16));
    double ang = (225 - t * 270) * M_PI / 180.0;
    QPointF c = r.center();
    p.setPen(Qt::NoPen); p.setBrush(theme::panel2);
    p.drawEllipse(c, d / 2 - 5, d / 2 - 5);
    p.setPen(QPen(theme::text, 2, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c + QPointF(std::cos(ang), -std::sin(ang)) * (d / 2 - 11) * (compact ? 0.3 : 1),
               c + QPointF(std::cos(ang), -std::sin(ang)) * (d / 2 - 6));
    if (compact) return;
    QFont f = font(); f.setPointSizeF(8); p.setFont(f);
    p.setPen(theme::dim);
    p.drawText(QRect(0, 0, width(), 16), Qt::AlignCenter, p.fontMetrics().elidedText(label, Qt::ElideRight, width() - 2));
    p.setPen(theme::text);
    p.drawText(QRect(0, 62, width(), 18), Qt::AlignCenter, valueText());
}

void Knob::mousePressEvent(QMouseEvent* e) { if (e->button() == Qt::LeftButton) { last = e->globalPosition().toPoint(); dragging = true; } }
void Knob::mouseMoveEvent(QMouseEvent* e) {
    if (!dragging) return;
    QPoint g = e->globalPosition().toPoint();
    double sens = (e->modifiers() & Qt::ShiftModifier) ? 800.0 : 170.0;
    float t = norm() + (float)((last.y() - g.y()) / sens);
    if (isInt) {  // integer params: only step when the drag has covered a whole unit
        float steps = std::max(1.f, mx - mn);
        if (std::fabs((last.y() - g.y()) / sens) < 0.6f / steps) return;
    }
    last = g;
    setNorm(t);
}
void Knob::mouseReleaseEvent(QMouseEvent*) { if (dragging) { dragging = false; emit released(); } }
void Knob::mouseDoubleClickEvent(QMouseEvent*) { *val = def; update(); emit changed(); emit released(); }
void Knob::contextMenuEvent(QContextMenuEvent* e) {
    if (!param) { e->ignore(); return; }
    QMenu m(this);
    QAction* a = m.addAction("Show Automation"); QAction* d = m.addAction("Reset to Default");
    QAction* got = m.exec(e->globalPos());
    if (got == a) emit automate();
    else if (got == d) { *val = def; update(); emit changed(); emit released(); }
}
void Knob::wheelEvent(QWheelEvent* e) {
    float step = isInt ? 1.f / std::max(1.f, mx - mn) : 0.03f;
    setNorm(norm() + (e->angleDelta().y() > 0 ? step : -step));
    emit released();
    e->accept();
}

// ---------------------------------------------------------------------------------------
// Track headers
// ---------------------------------------------------------------------------------------
static QString trackTag(const Track& t) {
    if (t.type == Track::Bus) return "BUS";
    if (t.type == Track::Audio) return "AUD";
    const PatchDef* pd = findPatch(t.patch);
    QString c = pd ? QString::fromStdString(pd->category) : "Synths";
    if (c == "Keyboards") return "KEY";
    if (c == "Drums") return "DRM";
    if (c == "Bass") return "BAS";
    if (c == "Guitars") return "GTR";
    if (c == "Strings") return "STR";
    return "SYN";
}

TrackHeader::TrackHeader(Studio* s, int index, QWidget* parent) : QWidget(parent), st(s), idx(index) {
    setFixedHeight(ArrangeView::TRACKH);
    Track* t = st->track(idx);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(58, 8, 18, 8); v->setSpacing(4);
    auto* top = new QHBoxLayout; top->setSpacing(6);
    nameLbl = new QLabel(QString::fromStdString(t->name)); nameLbl->setObjectName("title");
    nameLbl->setAttribute(Qt::WA_TransparentForMouseEvents);
    subLbl = new QLabel(t->type == Track::Bus ? "Shared effect" : t->type == Track::Audio ? "Audio" : QString::fromStdString(t->patch)); subLbl->setObjectName("dim");
    subLbl->setAttribute(Qt::WA_TransparentForMouseEvents);
    top->addWidget(nameLbl, 1);
    v->addLayout(top);
    auto* row = new QHBoxLayout; row->setSpacing(5);
    muteBtn = new QToolButton; muteBtn->setText("M"); muteBtn->setObjectName("mute"); muteBtn->setToolTip("Mute");
    soloBtn = new QToolButton; soloBtn->setText("S"); soloBtn->setObjectName("solo"); soloBtn->setToolTip("Solo");
    autoBtn = new QToolButton; autoBtn->setText("A"); autoBtn->setToolTip("Automation: let volume, pan or any control change over time");
    for (QToolButton* b : {muteBtn, soloBtn, autoBtn}) { b->setCheckable(true); b->setFixedSize(24, 22); b->setFocusPolicy(Qt::NoFocus); }
    muteBtn->setStyleSheet("padding:0;font-weight:bold;"); soloBtn->setStyleSheet("padding:0;font-weight:bold;"); autoBtn->setStyleSheet("padding:0;font-weight:bold;");
    connect(autoBtn, &QToolButton::clicked, this, &TrackHeader::automationMenu);
    vol = new QSlider(Qt::Horizontal); vol->setRange(0, 100); vol->setFocusPolicy(Qt::NoFocus); vol->setToolTip("Volume");
    pan = new Knob("Pan", &t->pan, -1, 1, 0); pan->setToolTip("Pan (double-click to center)");
    row->addWidget(muteBtn); row->addWidget(soloBtn); row->addWidget(autoBtn); row->addWidget(vol, 1); row->addWidget(pan);
    v->addLayout(row);
    refreshState();
    connect(muteBtn, &QToolButton::toggled, this, [this](bool on) { if (Track* t = st->track(idx)) { t->mute = on; st->commit(); } });
    connect(soloBtn, &QToolButton::toggled, this, [this](bool on) { if (Track* t = st->track(idx)) { t->solo = on; st->commit(); } });
    connect(vol, &QSlider::valueChanged, this, [this](int x) { if (Track* t = st->track(idx)) t->vol = x / 100.f; });
    connect(vol, &QSlider::sliderReleased, this, [this] { st->commit(); });
    connect(pan, &Knob::released, this, [this] { st->commit(); });
}

void TrackHeader::refreshState() {
    Track* t = st->track(idx);
    if (!t) return;
    QSignalBlocker b1(muteBtn), b2(soloBtn), b3(vol);
    muteBtn->setChecked(t->mute); soloBtn->setChecked(t->solo); vol->setValue((int)std::lround(t->vol * 100));
    bool any = false;
    for (const AutoLane& l : t->lanes) any |= l.active();
    autoBtn->setChecked(t->showLane >= 0 || any);
    update();
}

void TrackHeader::automationMenu() {
    Track* t = st->track(idx);
    if (!t) return;
    QMenu m(this);
    auto entry = [&](QMenu* to, const QString& name, const std::string& target) {
        QAction* a = to->addAction(name);
        AutoLane* l = t->lane(target);
        a->setCheckable(true); a->setChecked(l && !l->pts.empty());
        a->setData(QString::fromStdString(target));
    };
    entry(&m, "Volume", "vol"); entry(&m, "Pan", "pan");
    for (const Send& s : t->sends) if (Track* b = st->eng.proj.byId(s.bus)) entry(&m, "Send to " + QString::fromStdString(b->name), "send:" + std::to_string(s.bus));
    auto plugin = [&](const Plugin& p, const std::string& prefix) {
        QMenu* sub = m.addMenu(QString::fromStdString(p.name));
        QMenu* to = sub;
        for (size_t i = 0; i < p.params.size(); i++) {
            if (p.params.size() > 30 && i % 25 == 0) to = sub->addMenu(QString("%1 – %2").arg(i + 1).arg(std::min(p.params.size(), i + 25)));
            entry(to, QString::fromStdString(p.params[i].name), prefix + p.params[i].id);
        }
    };
    m.addSeparator();
    if (t->inst) plugin(*t->inst, "inst:");
    for (auto& f : t->fx) plugin(*f, "fx" + std::to_string(f->id) + ":");
    m.addSeparator();
    AutoLane* shown = t->showLane >= 0 && t->showLane < (int)t->lanes.size() ? &t->lanes[t->showLane] : nullptr;
    std::string current = shown ? shown->target : "";
    QAction* hide = shown ? m.addAction("Hide Automation") : nullptr;
    QAction* pause = shown && !shown->pts.empty() ? m.addAction(shown->on ? "Switch This Automation Off" : "Switch This Automation On") : nullptr;
    QAction* clear = shown && !shown->pts.empty() ? m.addAction("Delete This Automation") : nullptr;
    QAction* a = m.exec(autoBtn->mapToGlobal(QPoint(0, autoBtn->height())));
    refreshState();
    if (!a) return;
    if (a == hide) st->showAutomation(idx, "");
    else if (a == clear) st->removeAutomation(idx, current);
    else if (a == pause) { if (AutoLane* l = t->lane(current)) { { auto lk = st->lock(); l->on = !l->on; } st->commit(); } }
    else st->showAutomation(idx, a->data().toString().toStdString());
}

void TrackHeader::updateMeter() {
    Track* t = st->track(idx);
    if (!t) return;
    float l = t->showL = t->peakL.exchange(0), r = t->showR = t->peakR.exchange(0);
    AutoLane* lane = t->lane("vol");
    if (lane && lane->active() && !st->autoWrite && !vol->isSliderDown()) {  // the fader follows its automation
        QSignalBlocker b(vol);
        vol->setValue((int)std::lround(lane->at(st->eng.posBeats()) * 100));
    }
    float nl = std::max(l, mL * 0.82f), nr = std::max(r, mR * 0.82f);
    if (nl < 0.001f && nr < 0.001f && mL < 0.001f && mR < 0.001f) return;
    mL = nl; mR = nr;
    update(QRect(width() - 14, 0, 14, height()));
}

void TrackHeader::paintEvent(QPaintEvent*) {
    QPainter p(this);
    Track* t = st->track(idx);
    if (!t) return;
    bool sel = st->selTrack() == idx;
    p.fillRect(rect(), sel ? theme::panel2 : theme::panel);
    QColor c = theme::trackColor(t->color);
    p.fillRect(0, 0, 4, height(), c);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF ir(13, (height() - 36) / 2.0, 36, 36);
    p.setPen(Qt::NoPen); p.setBrush(sel ? c : c.darker(170));
    p.drawRoundedRect(ir, 9, 9);
    QFont f = font(); f.setBold(true); f.setPointSizeF(8); p.setFont(f);
    p.setPen(sel ? QColor("#10131a") : theme::text);
    p.drawText(ir, Qt::AlignCenter, trackTag(*t));
    // meter
    auto bar = [&](int x, float v) {
        double db = 20 * std::log10(std::max(1e-4f, v));
        double h = std::min(1.0, std::max(0.0, (db + 48) / 48)) * (height() - 16);
        p.fillRect(QRectF(x, 8, 3, height() - 16), theme::bg);
        p.fillRect(QRectF(x, height() - 8 - h, 3, h), v > 0.9f ? theme::record : QColor("#3ecf8e"));
    };
    bar(width() - 12, mL); bar(width() - 7, mR);
    p.setPen(theme::line);
    p.drawLine(0, height() - 1, width(), height() - 1);
}

void TrackHeader::mousePressEvent(QMouseEvent*) { st->selectTrack(idx); }
void TrackHeader::mouseDoubleClickEvent(QMouseEvent*) { rename(); }

void TrackHeader::rename() {
    Track* t = st->track(idx);
    if (!t) return;
    bool ok = false;
    QString n = QInputDialog::getText(window(), "Rename Track", "Track name:", QLineEdit::Normal, QString::fromStdString(t->name), &ok);
    if (ok && !n.trimmed().isEmpty()) { t->name = n.trimmed().toStdString(); st->commit(true); }
}

void TrackHeader::contextMenuEvent(QContextMenuEvent* e) {
    st->selectTrack(idx);
    QMenu m(this);
    QAction* ren = m.addAction("Rename…");
    QMenu* colors = m.addMenu("Color");
    for (int i = 0; i < 8; i++) {
        QPixmap pm(14, 14); pm.fill(theme::trackColor(i));
        colors->addAction(QIcon(pm), QString("Color %1").arg(i + 1))->setData(i);
    }
    m.addSeparator();
    QAction* dup = m.addAction("Duplicate Track");
    QAction* del = m.addAction("Delete Track");
    QAction* a = m.exec(e->globalPos());
    if (!a) return;
    Studio* s = st; int i = idx;
    if (a == ren) rename();
    else if (a == dup) QTimer::singleShot(0, s, [s, i] { s->duplicateTrack(i); });
    else if (a == del) QTimer::singleShot(0, s, [s, i] { s->deleteTrack(i); });
    else if (Track* t = st->track(idx)) { t->color = a->data().toInt(); QTimer::singleShot(0, s, [s] { s->commit(true); }); }
}

HeaderColumn::HeaderColumn(Studio* s, QWidget* parent) : QWidget(parent), st(s) {
    setFixedWidth(264);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0);
    auto* top = new QWidget; top->setFixedHeight(ArrangeView::RULER); top->setStyleSheet("background:#1f2229;");
    auto* th = new QHBoxLayout(top); th->setContentsMargins(8, 3, 8, 3);
    auto* add = new QToolButton; add->setIcon(theme::icon("plus", theme::text, 14)); add->setText(" Track");
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); add->setPopupMode(QToolButton::InstantPopup); add->setFocusPolicy(Qt::NoFocus);
    auto* menu = new QMenu(add);
    menu->addAction("Software Instrument", this, [this] { emit addTrackRequested(0); });
    menu->addAction("Drum Kit", this, [this] { emit addTrackRequested(1); });
    menu->addAction("Audio (microphone / line / file)", this, [this] { emit addTrackRequested(2); });
    menu->addAction("Shared Effect (reverb for several tracks)", this, [this] { emit addTrackRequested(3); });
    add->setMenu(menu);
    auto* lbl = new QLabel("TRACKS"); lbl->setObjectName("dim");
    th->addWidget(lbl); th->addStretch(); th->addWidget(add);
    v->addWidget(top);
    area = new QScrollArea; area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidgetResizable(true);
    inner = new QWidget; lay = new QVBoxLayout(inner); lay->setContentsMargins(0, 0, 0, 0); lay->setSpacing(0);
    area->setWidget(inner);
    v->addWidget(area, 1);
    connect(st, &Studio::structureChanged, this, &HeaderColumn::rebuild);
    connect(st, &Studio::selectionChanged, this, &HeaderColumn::refreshSelection);
    connect(st, &Studio::controlsChanged, this, &HeaderColumn::refreshStates);
    connect(st, &Studio::lanesChanged, this, &HeaderColumn::refreshStates);
}

void HeaderColumn::rebuild() {
    int scroll = area->verticalScrollBar()->value();
    for (TrackHeader* h : headers) { h->hide(); h->deleteLater(); }
    headers.clear();
    QLayoutItem* it;
    while ((it = lay->takeAt(0))) delete it;
    for (int i = 0; i < st->trackCount(); i++) { auto* h = new TrackHeader(st, i, inner); lay->addWidget(h); headers << h; }
    lay->addStretch();
    inner->setMinimumHeight(st->trackCount() * ArrangeView::TRACKH + 3000);
    area->verticalScrollBar()->setValue(scroll);
}

void HeaderColumn::refreshStates() { for (TrackHeader* h : headers) h->refreshState(); }
void HeaderColumn::setScroll(int y) { area->verticalScrollBar()->setValue(y); }
void HeaderColumn::updateMeters() { for (TrackHeader* h : headers) h->updateMeter(); }
void HeaderColumn::refreshSelection() { for (TrackHeader* h : headers) h->update(); }

// ---------------------------------------------------------------------------------------
// Plugin panel ("controls"): instrument and effect chain of the selected track
// ---------------------------------------------------------------------------------------
PluginPanel::PluginPanel(Studio* s, QWidget* parent) : QWidget(parent), st(s) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(10, 8, 10, 6); v->setSpacing(6);
    title = new QLabel; title->setObjectName("title");
    v->addWidget(title);
    area = new QScrollArea; area->setFrameShape(QFrame::NoFrame); area->setWidgetResizable(true);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    v->addWidget(area, 1);
    connect(st, &Studio::structureChanged, this, &PluginPanel::rebuild);
    connect(st, &Studio::selectionChanged, this, &PluginPanel::rebuild);
    connect(st, &Studio::controlsChanged, this, [this] { if (area->widget()) for (Knob* k : area->widget()->findChildren<Knob*>()) k->update(); });
}

QWidget* PluginPanel::makeCard(Plugin* pl, int fxIndex) {
    auto* card = new QFrame; card->setObjectName("card");
    auto* v = new QVBoxLayout(card); v->setContentsMargins(10, 8, 10, 8); v->setSpacing(4);
    auto* head = new QHBoxLayout;
    auto* name = new QLabel(QString::fromStdString(pl->name)); name->setObjectName("title");
    head->addWidget(name); head->addStretch();
    int ti = st->selTrack();
    Studio* s = st;
    if (fxIndex >= 0) {
        Effect* fx = static_cast<Effect*>(pl);
        auto* on = new QToolButton; on->setObjectName("mini"); on->setText("ON"); on->setCheckable(true); on->setChecked(!fx->bypass);
        on->setFocusPolicy(Qt::NoFocus); on->setToolTip("Bypass");
        connect(on, &QToolButton::toggled, card, [s, ti, fxIndex](bool c) {
            Track* t = s->track(ti);
            if (t && fxIndex < (int)t->fx.size()) { t->fx[fxIndex]->bypass = !c; s->commit(); }
        });
        auto* rm = new QToolButton; rm->setObjectName("mini"); rm->setText("✕"); rm->setFocusPolicy(Qt::NoFocus); rm->setToolTip("Remove effect");
        connect(rm, &QToolButton::clicked, card, [s, ti, fxIndex] {
            QTimer::singleShot(0, s, [s, ti, fxIndex] {
                Track* t = s->track(ti);
                if (!t || fxIndex >= (int)t->fx.size()) return;
                std::unique_ptr<Effect> dead;
                { auto lk = s->lock(); dead = std::move(t->fx[fxIndex]); t->fx.erase(t->fx.begin() + fxIndex);
                  std::string gone = "fx" + std::to_string(dead->id) + ":"; t->dropLanes([&](const std::string& x) { return !x.compare(0, gone.size(), gone); }); }
                s->commit(true);
            });
        });
        head->addWidget(on); head->addWidget(rm);
    }
    v->addLayout(head);
    HostedPart* outside = hostedPart(pl);
    if (outside) {
        auto* row = new QHBoxLayout;
        auto* open = new QToolButton; open->setText("Open Its Window"); open->setFocusPolicy(Qt::NoFocus);
        open->setEnabled(outside->host && outside->host->hasEditor());
        auto* l = new QLabel(outside->host ? QString::fromStdString(outside->host->info.format).toUpper() + (pl->params.size() > 16 ? QString("  ·  first 16 of %1 controls").arg(pl->params.size()) : QString()) : QString("Its settings are kept in the project"));
        l->setObjectName("dim");
        row->addWidget(open); row->addWidget(l, 1); v->addLayout(row);
        QWidget* win = window();
        connect(open, &QToolButton::clicked, card, [s, ti, fxIndex, win] {
            Track* t = s->track(ti);
            Plugin* p = !t ? nullptr : fxIndex < 0 ? (Plugin*)t->inst.get() : (fxIndex < (int)t->fx.size() ? t->fx[fxIndex].get() : nullptr);
            HostedPart* h = p ? hostedPart(p) : nullptr;
            std::string err;
            if (h && h->host && !h->host->openEditor(&err)) QMessageBox::information(win, "Plugin Window", QString::fromStdString(err));
        });
    }
    if (pl->type == "sampler" && fxIndex < 0) {  // sample chooser
        Instrument* inst = static_cast<Instrument*>(pl);
        auto* row = new QHBoxLayout;
        auto* load = new QToolButton; load->setText("Load Sample…"); load->setFocusPolicy(Qt::NoFocus);
        auto* fn = new QLabel(inst->sample ? QFileInfo(QString::fromStdString(inst->sample->path)).fileName()
                                           : "No sample loaded: pick any WAV, FLAC, OGG or MP3");
        fn->setObjectName("dim");
        row->addWidget(load); row->addWidget(fn, 1);
        v->addLayout(row);
        QWidget* win = window();
        connect(load, &QToolButton::clicked, card, [s, ti, win] {
            QString path = QFileDialog::getOpenFileName(win, "Load Sample", QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
                                                        "Audio files (*.wav *.flac *.ogg *.oga *.mp3 *.aiff *.aif *.opus)");
            if (path.isEmpty()) return;
            QTimer::singleShot(0, s, [s, ti, path, win] {
                QString err;
                if (!s->loadSample(ti, path, &err) && !err.isEmpty()) QMessageBox::warning(win, "Load Sample", "Could not load the sample:\n" + err);
            });
        });
    }
    if (fxIndex >= 0 && static_cast<Effect*>(pl)->canKey) {  // sidechain
        auto* row = new QHBoxLayout;
        auto* l = new QLabel("Reacts to"); l->setObjectName("dim");
        auto* cb = new QComboBox; cb->setFocusPolicy(Qt::NoFocus);
        cb->setToolTip("Sidechain: pick another track, for example the drums, and this track gets quieter whenever it plays");
        cb->addItem("This track", 0);
        for (int i = 0; i < s->trackCount(); i++) {
            Track* o = s->track(i);
            if (i == ti || o->type == Track::Bus) continue;
            cb->addItem(QString::fromStdString(o->name), o->id);
            if (o->id == static_cast<Effect*>(pl)->key) cb->setCurrentIndex(cb->count() - 1);
        }
        connect(cb, &QComboBox::activated, card, [s, ti, fxIndex, cb] {
            Track* t = s->track(ti);
            if (!t || fxIndex >= (int)t->fx.size()) return;
            { auto lk = s->lock(); t->fx[fxIndex]->key = cb->currentData().toInt(); }
            s->commit();
        });
        row->addWidget(l); row->addWidget(cb, 1);
        v->addLayout(row);
    }
    auto* grid = new QGridLayout; grid->setSpacing(2);
    int n = std::min((int)pl->params.size(), outside ? 16 : 1000), rows = n > 5 ? 2 : 1, cols = (n + rows - 1) / rows;
    for (int i = 0; i < n; i++) {
        Param* pr = &pl->params[i];
        std::string target = (fxIndex >= 0 ? "fx" + std::to_string(static_cast<Effect*>(pl)->id) : "inst") + ":" + pr->id;
        QWidget* w;
        if (!pr->choices.empty()) {
            auto* box = new QWidget; box->setFixedSize(92, 84);
            auto* bl = new QVBoxLayout(box); bl->setContentsMargins(2, 0, 2, 14); bl->setSpacing(6);
            auto* l = new QLabel(QString::fromStdString(pr->name)); l->setObjectName("dim"); l->setAlignment(Qt::AlignCenter);
            QFont f = l->font(); f.setPointSizeF(8); l->setFont(f);
            auto* cb = new QComboBox; cb->setFocusPolicy(Qt::NoFocus);
            for (auto& c : pr->choices) cb->addItem(QString::fromStdString(c));
            cb->setCurrentIndex((int)std::lround(pr->v));
            connect(cb, &QComboBox::activated, box, [s, pr](int idx) { pr->v = (float)idx; s->commit(); });
            box->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(box, &QWidget::customContextMenuRequested, box, [s, ti, target](const QPoint&) { s->showAutomation(ti, target); });
            bl->addWidget(l); bl->addStretch(); bl->addWidget(cb); bl->addStretch();
            w = box;
        } else {
            auto* k = new Knob(pr);
            connect(k, &Knob::released, s, [s] { s->commit(); });
            connect(k, &Knob::automate, s, [s, ti, target] { s->showAutomation(ti, target); });
            w = k;
        }
        grid->addWidget(w, i / cols, i % cols, Qt::AlignCenter);
    }
    v->addLayout(grid);
    v->addStretch();
    return card;
}

void PluginPanel::rebuild() {
    if (QWidget* old = area->takeWidget()) { old->hide(); old->deleteLater(); }
    auto* inner = new QWidget;
    auto* h = new QHBoxLayout(inner); h->setContentsMargins(0, 0, 0, 0); h->setSpacing(10);
    Track* t = st->curTrack();
    if (!t) { title->setText("No track selected"); area->setWidget(inner); return; }
    title->setText(QString::fromStdString(t->name) + (t->type == Track::Midi ? "  ·  " + QString::fromStdString(t->patch) : (t->type == Track::Bus ? "  ·  Shared effect" : "  ·  Audio track")));
    if (t->inst) h->addWidget(makeCard(t->inst.get(), -1));
    for (int i = 0; i < (int)t->fx.size(); i++) h->addWidget(makeCard(t->fx[i].get(), i));
    auto* add = new QToolButton; add->setIcon(theme::icon("plus", theme::text, 14)); add->setText(" Add Effect");
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); add->setPopupMode(QToolButton::InstantPopup); add->setFocusPolicy(Qt::NoFocus);
    auto* menu = new QMenu(add);
    Studio* s = st; int ti = st->selTrack();
    QWidget* win = window();
    menu->addAction("Outside Plugin…", s, [s, ti, win] {
        QTimer::singleShot(0, s, [s, ti, win] {
            Track* t = s->track(ti);
            if (!t || t->fx.size() >= 8) return;
            PluginDialog d(false, win);
            if (d.exec() != QDialog::Accepted || d.chosen().id.empty()) return;
            QString err;
            if (!s->addOutsideEffect(ti, d.chosen(), &err)) QMessageBox::warning(win, "Outside Plugin", "The plugin could not be used:\n" + err);
        });
    });
    menu->addSeparator();
    for (const TypeInfo& ti2 : effectTypes()) {
        std::string type = ti2.type;
        menu->addAction(QString::fromStdString(ti2.name), s, [s, ti, type] {
            QTimer::singleShot(0, s, [s, ti, type] {
                Track* t = s->track(ti);
                if (!t || t->fx.size() >= 8) return;
                auto fx = makeEffect(type);
                fx->prepare(s->eng.sr);
                { auto lk = s->lock(); t->addEffect(std::move(fx)); }
                s->commit(true);
            });
        });
    }
    add->setMenu(menu);
    h->addWidget(add, 0, Qt::AlignVCenter);
    h->addStretch();
    area->setWidget(inner);
}

// ---------------------------------------------------------------------------------------
// Sound library
// ---------------------------------------------------------------------------------------
LibraryPanel::LibraryPanel(Studio* s, QWidget* parent) : QWidget(parent), st(s) {
    setFixedWidth(210);
    auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0);
    auto* head = new QLabel("  SOUND LIBRARY"); head->setObjectName("dim"); head->setFixedHeight(ArrangeView::RULER);
    head->setStyleSheet("background:#1f2229;");
    v->addWidget(head);
    tree = new QTreeWidget; tree->setHeaderHidden(true); tree->setIndentation(14); tree->setFocusPolicy(Qt::NoFocus);
    QMap<QString, QTreeWidgetItem*> cats;
    for (const PatchDef& p : patches()) {
        QString c = QString::fromStdString(p.category);
        if (!cats.contains(c)) { cats[c] = new QTreeWidgetItem(tree, {c}); QFont f = font(); f.setBold(true); cats[c]->setFont(0, f); }
        new QTreeWidgetItem(cats[c], {QString::fromStdString(p.name)});
    }
    tree->expandAll();
    v->addWidget(tree, 1);
    auto* more = new QPushButton("Outside Instruments…"); more->setFocusPolicy(Qt::NoFocus); more->setToolTip("Instruments made by others in the CLAP, VST3 and LV2 formats");
    v->addWidget(more);
    connect(more, &QPushButton::clicked, this, [this] {
        PluginDialog d(true, window());
        if (d.exec() != QDialog::Accepted || d.chosen().id.empty()) return;
        Track* t = st->curTrack();
        if (!t || t->type != Track::Midi) st->selectTrack(st->addTrack(Track::Midi, "Grand Piano"));
        QString err;
        if (!st->useInstrument(st->selTrack(), d.chosen(), &err)) QMessageBox::warning(window(), "Outside Instruments", "The plugin could not be used:\n" + err);
        emit st->selectionChanged();
    });
    connect(tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) {
        if (!it->parent()) return;
        QString patch = it->text(0);
        Studio* s = st;
        QTimer::singleShot(0, s, [s, patch] {
            Track* t = s->curTrack();
            if (t && t->type == Track::Midi) s->setPatch(s->selTrack(), patch);
            else { s->addTrack(Track::Midi, patch); s->commit(true); emit s->selectionChanged(); }
        });
    });
    connect(st, &Studio::selectionChanged, this, &LibraryPanel::syncSelection);
    connect(st, &Studio::structureChanged, this, &LibraryPanel::syncSelection);
}

void LibraryPanel::syncSelection() {
    Track* t = st->curTrack();
    QSignalBlocker b(tree);
    tree->clearSelection();
    if (!t || t->type != Track::Midi) return;
    auto found = tree->findItems(QString::fromStdString(t->patch), Qt::MatchExactly | Qt::MatchRecursive);
    if (!found.isEmpty()) tree->setCurrentItem(found.first());
}

// ---------------------------------------------------------------------------------------
// Loop browser
// ---------------------------------------------------------------------------------------
LoopBrowser::LoopBrowser(Studio* s, QWidget* parent) : QWidget(parent), st(s) {
    auto* v = new QVBoxLayout(this); v->setContentsMargins(10, 8, 10, 8);
    auto* top = new QHBoxLayout;
    filter = new QComboBox; filter->addItems({"All", "Drums", "Bass", "Keys", "Synths", "Guitars", "Melodies"}); filter->setFocusPolicy(Qt::NoFocus);
    keyBox = new QComboBox; keyBox->setFocusPolicy(Qt::NoFocus); keyBox->setToolTip("Key for the loops (drums are not affected)");
    keyBox->addItems({"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"});
    previewBtn = new QPushButton("▶ Preview"); previewBtn->setCheckable(true); previewBtn->setFocusPolicy(Qt::NoFocus);
    previewBtn->setToolTip("Listen to the selected loop at the project tempo");
    auto* add = new QPushButton("Add at Playhead"); add->setFocusPolicy(Qt::NoFocus);
    auto* kl = new QLabel("Key"); kl->setObjectName("dim");
    auto* hint = new QLabel("Click a loop and preview it; double-click drops it at the playhead as editable notes."); hint->setObjectName("dim");
    top->addWidget(filter); top->addWidget(kl); top->addWidget(keyBox); top->addWidget(previewBtn); top->addWidget(add); top->addWidget(hint, 1);
    v->addLayout(top);
    list = new QListWidget; list->setFocusPolicy(Qt::NoFocus);
    list->setFlow(QListView::TopToBottom); list->setWrapping(true); list->setResizeMode(QListView::Adjust);
    list->setUniformItemSizes(true); list->setGridSize(QSize(330, 26));
    v->addWidget(list, 1);
    fill();
    connect(filter, &QComboBox::currentIndexChanged, this, [this] { fill(); });
    connect(add, &QPushButton::clicked, this, [this] { addCurrent(); });
    connect(list, &QListWidget::itemDoubleClicked, this, [this] { addCurrent(); });
    connect(previewBtn, &QPushButton::clicked, this, [this](bool on) { preview(on); });
    connect(list, &QListWidget::currentItemChanged, this, [this] { if (previewBtn->isChecked()) preview(true); });
    connect(keyBox, &QComboBox::currentIndexChanged, this, [this] { if (previewBtn->isChecked()) preview(true); });
    connect(st, &Studio::transportChanged, this, [this] {  // starting playback ends the preview
        if (st->eng.playing.load() && previewBtn->isChecked()) preview(false);
    });
}

int LoopBrowser::transpose() const { int k = keyBox->currentIndex(); return k > 6 ? k - 12 : k; }

// A preview must not go on where its Stop button cannot be seen.
void LoopBrowser::hideEvent(QHideEvent* e) {
    if (!e->spontaneous() && previewBtn->isChecked()) preview(false);
    QWidget::hideEvent(e);
}

void LoopBrowser::preview(bool on) {
    QListWidgetItem* it = list->currentItem();
    if (on && !it) on = false;
    st->previewLoop(on ? it->data(Qt::UserRole).toString() : QString(), transpose());
    QSignalBlocker b(previewBtn);
    previewBtn->setChecked(on);
    previewBtn->setText(on ? "■ Stop" : "▶ Preview");
}

void LoopBrowser::fill() {
    QSignalBlocker b(list);
    list->clear();
    QString f = filter->currentText();
    for (const LoopDef& l : loops()) {
        QString c = QString::fromStdString(l.category);
        if (f != "All" && f != c) continue;
        auto* it = new QListWidgetItem(QString("%1   ·  %2  ·  %3 bar%4").arg(QString::fromStdString(l.name), c).arg(l.bars).arg(l.bars > 1 ? "s" : ""));
        it->setData(Qt::UserRole, QString::fromStdString(l.name));
        it->setToolTip("Sound: " + QString::fromStdString(l.patch));
        list->addItem(it);
    }
}

void LoopBrowser::addCurrent() {
    QListWidgetItem* it = list->currentItem();
    if (!it) return;
    QString name = it->data(Qt::UserRole).toString();
    Studio* s = st;
    int tr = transpose();
    if (previewBtn->isChecked()) preview(false);
    QTimer::singleShot(0, s, [s, name, tr] {
        double beat = std::floor(s->eng.posBeats() / 4.0 + 0.01) * 4.0;
        s->addLoop(name, beat, tr);
    });
}

// ---------------------------------------------------------------------------------------
// On-screen keyboard + musical typing
// ---------------------------------------------------------------------------------------
KeyboardWidget::KeyboardWidget(Studio* s, QWidget* parent) : QWidget(parent), st(s) { setMinimumHeight(84); setMaximumHeight(100); }

static bool isBlack(int n) { int k = n % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }

QRect KeyboardWidget::keyRect(int note) const {
    int whites = 0;
    for (int n = LOW; n <= HIGH; n++) if (!isBlack(n)) whites++;
    double ww = (double)width() / whites;
    int wi = 0;
    for (int n = LOW; n < note; n++) if (!isBlack(n)) wi++;
    if (!isBlack(note)) return QRect((int)(wi * ww), 0, (int)((wi + 1) * ww) - (int)(wi * ww), height());
    return QRect((int)(wi * ww - ww * 0.3), 0, (int)(ww * 0.6), (int)(height() * 0.6));
}

int KeyboardWidget::noteAt(const QPoint& p) const {
    for (int n = LOW; n <= HIGH; n++) if (isBlack(n) && keyRect(n).contains(p)) return n;
    for (int n = LOW; n <= HIGH; n++) if (!isBlack(n) && keyRect(n).contains(p)) return n;
    return -1;
}

void KeyboardWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    static const char* keysW = "ASDFGHJKL;";
    static const int offW[] = {0, 2, 4, 5, 7, 9, 11, 12, 14, 16};
    QFont f = font(); f.setPointSizeF(7.5); p.setFont(f);
    int base = octave * 12 + 12;
    for (int n = LOW; n <= HIGH; n++) {
        if (isBlack(n)) continue;
        QRect r = keyRect(n);
        p.fillRect(r.adjusted(0, 0, -1, 0), down.contains(n) ? theme::accent : QColor("#e9ebf0"));
        p.setPen(QColor("#9aa1b0"));
        if (n % 12 == 0) p.drawText(r.adjusted(0, 0, 0, -3), Qt::AlignHCenter | Qt::AlignBottom, QString("C%1").arg(n / 12 - 1));
        for (int i = 0; i < 10; i++)
            if (base + offW[i] == n) { p.setPen(QColor("#3b4252")); p.drawText(r.adjusted(0, 0, 0, -16), Qt::AlignHCenter | Qt::AlignBottom, QString(QChar(keysW[i]))); }
    }
    static const char* keysB = "WETYUOP";
    static const int offB[] = {1, 3, 6, 8, 10, 13, 15};
    for (int n = LOW; n <= HIGH; n++) {
        if (!isBlack(n)) continue;
        QRect r = keyRect(n);
        p.fillRect(r, down.contains(n) ? theme::accent.darker(120) : QColor("#1b1e25"));
        for (int i = 0; i < 7; i++)
            if (base + offB[i] == n) { p.setPen(QColor("#aab1c0")); p.drawText(r.adjusted(0, 0, 0, -3), Qt::AlignHCenter | Qt::AlignBottom, QString(QChar(keysB[i]))); }
    }
}

void KeyboardWidget::play(int note, bool on) {
    if (note < 0 || note > 127) return;
    if (on) { if (down.contains(note)) return; down.insert(note); }
    else { if (!down.contains(note)) return; down.remove(note); }
    st->eng.liveNote(note, velocity, on);
    update();
}

void KeyboardWidget::releaseAll() {
    for (int n : QSet<int>(down)) play(n, false);
    keyNote.clear(); mouseNote = -1;
}

void KeyboardWidget::mousePressEvent(QMouseEvent* e) { mouseNote = noteAt(e->pos()); play(mouseNote, true); }
void KeyboardWidget::mouseMoveEvent(QMouseEvent* e) {
    int n = noteAt(e->pos());
    if (n != mouseNote) { play(mouseNote, false); mouseNote = n; play(n, true); }
}
void KeyboardWidget::mouseReleaseEvent(QMouseEvent*) { play(mouseNote, false); mouseNote = -1; }

// The place of a key on the keyboard, because its letter can change while it is held (Shift, another layout).
static int keyPlace(int key, quint32 scan) { return scan ? -(int)scan : key; }

bool KeyboardWidget::letGo(int key, quint32 scan) {
    int id = keyPlace(key, scan);
    if (!keyNote.contains(id)) return false;
    play(keyNote.take(id), false);
    return true;
}

bool KeyboardWidget::handleKey(int key, bool press, quint32 scan) {
    if (!press && letGo(key, scan)) return true;
    static const QHash<int, int> map{{Qt::Key_A, 0}, {Qt::Key_W, 1}, {Qt::Key_S, 2}, {Qt::Key_E, 3}, {Qt::Key_D, 4}, {Qt::Key_F, 5},
        {Qt::Key_T, 6}, {Qt::Key_G, 7}, {Qt::Key_Y, 8}, {Qt::Key_H, 9}, {Qt::Key_U, 10}, {Qt::Key_J, 11}, {Qt::Key_K, 12},
        {Qt::Key_O, 13}, {Qt::Key_L, 14}, {Qt::Key_P, 15}, {Qt::Key_Semicolon, 16}};
    if (key == Qt::Key_Z || key == Qt::Key_X) {
        if (press) { octave = std::min(7, std::max(1, octave + (key == Qt::Key_X ? 1 : -1))); update(); }
        return true;
    }
    if (!map.contains(key)) return false;
    int id = keyPlace(key, scan);
    if (press && !keyNote.contains(id)) play(keyNote[id] = octave * 12 + 12 + map[key], true);
    return true;
}
