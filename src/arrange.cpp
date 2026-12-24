// Arrange view: timeline ruler, track lanes and clips.
#include "ui.h"
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QWheelEvent>
#include <cmath>

ArrangeView::ArrangeView(Studio* s, QWidget* parent) : QAbstractScrollArea(parent), st(s) {
    setFrameShape(QFrame::NoFrame);
    viewport()->setMouseTracking(true);
    viewport()->setAcceptDrops(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::ClickFocus);
    connect(st, &Studio::contentChanged, this, &ArrangeView::refresh);
    connect(st, &Studio::structureChanged, this, &ArrangeView::refresh);
    connect(st, &Studio::selectionChanged, this, [this] { viewport()->update(); });
    connect(st, &Studio::lanesChanged, this, [this] { viewport()->update(); });
    connect(st, &Studio::transportChanged, this, [this] { viewport()->update(); });
}

double ArrangeView::xToBeat(int x) const { return (x + horizontalScrollBar()->value()) / ppb; }
int ArrangeView::beatToX(double b) const { return (int)std::lround(b * ppb) - horizontalScrollBar()->value(); }
int ArrangeView::trackAt(int y) const {
    int t = (y - RULER + verticalScrollBar()->value()) / TRACKH;
    return y < RULER ? -1 : t;
}
double ArrangeView::snapBeats() const { return ppb >= 80 ? 0.25 : (ppb >= 40 ? 0.5 : (ppb >= 11 ? 1.0 : 4.0)); }

QRect ArrangeView::clipRect(int t, const Clip& c) const {
    int x0 = beatToX(c.start), x1 = beatToX(c.start + c.len);
    return QRect(x0, RULER + t * TRACKH - verticalScrollBar()->value() + 3, std::max(4, x1 - x0), TRACKH - 7);
}

double ArrangeView::timelineEnd() const {
    const Project& pr = st->eng.proj;
    double end = pr.barStart(64), step = 10 * pr.tempo / 60, reach = std::max(st->eng.songEnd(), hover);
    if (st->eng.playing.load()) reach = std::max(reach, playhead);  // recording goes on past the end
    if (reach >= end - 1e-6) end += (std::floor((reach - end + 1e-6) / step) + 1) * step;
    return end;
}

void ArrangeView::updateBars() {
    double end = shownEnd = timelineEnd();
    horizontalScrollBar()->setRange(0, std::max(0, (int)(end * ppb) - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    horizontalScrollBar()->setSingleStep(40);
    int total = st->trackCount() * TRACKH + RULER + TRACKH;
    verticalScrollBar()->setRange(0, std::max(0, total - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setSingleStep(24);
}

void ArrangeView::refresh() { updateBars(); viewport()->update(); }
void ArrangeView::resizeEvent(QResizeEvent*) { updateBars(); }

void ArrangeView::setPlayhead(double b) {
    if (std::fabs(b - playhead) < 1e-6) return;
    int oldX = beatToX(playhead);
    playhead = b;
    if (b >= shownEnd && st->eng.playing.load()) updateBars();
    int x = beatToX(b);
    if (st->eng.playing.load() && drag == None && (x > viewport()->width() - 30 || x < 0)) {
        horizontalScrollBar()->setValue((int)(b * ppb) - 60);
        viewport()->update();
        return;
    }
    if (st->eng.recording.load()) viewport()->update();
    else { viewport()->update(oldX - 8, 0, 16, viewport()->height()); viewport()->update(x - 8, 0, 16, viewport()->height()); }
}

void ArrangeView::paintEvent(QPaintEvent* ev) {
    QPainter p(viewport());
    int W = viewport()->width(), H = viewport()->height();
    int vs = verticalScrollBar()->value();
    p.fillRect(ev->rect(), theme::bg);
    const Project& pr = st->eng.proj;

    // lanes
    for (int t = 0; t < st->trackCount(); t++) {
        int y = RULER + t * TRACKH - vs;
        if (y > H || y + TRACKH < RULER) continue;
        p.fillRect(0, y, W, TRACKH, t == st->selTrack() ? QColor("#232732") : (t % 2 ? theme::laneAlt : theme::lane));
        p.setPen(theme::line); p.drawLine(0, y + TRACKH - 1, W, y + TRACKH - 1);
    }
    // grid
    double b0 = std::floor(xToBeat(ev->rect().left())), b1 = xToBeat(ev->rect().right()) + 1;
    int barStep = 1, firstBar = pr.barAt(std::max(0.0, b0));
    while (barStep * pr.sigAt(std::max(0.0, b0)).beats() * ppb < 46) barStep *= 2;
    for (int bar = firstBar; pr.barStart(bar) <= b1; bar++) {
        double s = pr.barStart(bar);
        const TimeSig& sig = pr.sigAt(s);
        for (int k = 0; k < sig.num; k++) {
            if (k && ppb * 4 / sig.den < 14) break;
            if (!k && bar % barStep != 0 && ppb * sig.beats() < 20) continue;
            p.setPen(k ? QColor("#272b35") : QColor("#3a4050"));
            int x = beatToX(s + k * 4.0 / sig.den);
            p.drawLine(x, RULER, x, H);
        }
    }

    // clips
    for (int t = 0; t < st->trackCount(); t++) {
        Track* tr = st->track(t);
        QColor col = theme::trackColor(tr->color);
        for (int ci = 0; ci < (int)tr->clips.size(); ci++) {
            const Clip& c = tr->clips[ci];
            QRect r = clipRect(t, c);
            if (!r.intersects(ev->rect()) || r.bottom() < RULER) continue;
            bool sel = t == st->selClipTrack && ci == st->selClip;
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(sel ? QPen(Qt::white, 1.6) : QPen(col.darker(140), 1));
            p.setBrush(sel ? col.darker(125) : col.darker(190));
            p.drawRoundedRect(r, 5, 5);
            p.setRenderHint(QPainter::Antialiasing, false);
            QRect head(r.x() + 1, r.y() + 1, r.width() - 2, 15);
            p.fillRect(head, sel ? col : col.darker(120));
            p.setClipRect(r.adjusted(1, 1, -1, -1).intersected(QRect(0, RULER, W, H)));
            p.setPen(QColor("#10131a"));
            QFont f = font(); f.setPointSizeF(8); f.setBold(true); p.setFont(f);
            p.drawText(head.adjusted(5, 0, -2, 0), Qt::AlignVCenter | Qt::AlignLeft, QString::fromStdString(c.name));
            QRect body = r.adjusted(2, 18, -2, -3);
            int vx0 = std::max(body.left(), ev->rect().left()), vx1 = std::min(body.right(), ev->rect().right());
            if (c.isAudio()) {
                const AudioData& a = *c.audio;
                double secPerPx = 60.0 / pr.tempo / ppb, fi, fo;
                c.fades(fi, fo); fi *= ppb; fo *= ppb;
                int mid = body.center().y(); double hh = body.height() / 2.0;
                p.setPen(col.lighter(150));
                for (int x = vx0; x <= vx1; x++) {
                    // drawn from the original file, so the picture is right even while a stretched copy is being made
                    double s0 = ((x - r.x()) * secPerPx + c.audioOffset) / c.stretch, s1 = s0 + secPerPx / c.stretch;
                    if (c.reversed) { double end = (double)a.frames() / st->eng.sr, t0 = s0; s0 = end - s1; s1 = end - t0; }
                    long i0 = (long)(s0 * st->eng.sr / AudioData::PEAK), i1 = (long)(s1 * st->eng.sr / AudioData::PEAK);
                    if (i0 < 0 || i0 >= (long)a.pmin.size()) continue;
                    i1 = std::min(std::max(i1, i0), (long)a.pmin.size() - 1);
                    float mn = 0, mx = 0;
                    for (long i = i0; i <= i1; i++) { mn = std::min(mn, a.pmin[i]); mx = std::max(mx, a.pmax[i]); }
                    float g = c.gain;
                    if (x - r.x() < fi) g *= (float)std::sin(M_PI / 2 * (x - r.x()) / fi);
                    if (r.right() - x < fo) g *= (float)std::sin(M_PI / 2 * std::max(0, r.right() - x) / fo);
                    mn = std::max(-1.f, mn * g); mx = std::min(1.f, mx * g);
                    p.drawLine(x, mid - (int)(mx * hh), x, mid - (int)(mn * hh));
                }
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setPen(QPen(theme::text, 1.2)); p.setBrush(Qt::NoBrush);
                auto curve = [&](double edge, double w) {  // w < 0: fades out towards the right edge
                    QPolygonF line;
                    for (int k = 0; k <= 16; k++) line << QPointF(edge + w * k / 16, r.bottom() - (r.height() - 17) * std::sin(M_PI / 2 * k / 16));
                    p.drawPolyline(line);
                };
                if (fi > 2) curve(r.x(), fi);
                if (fo > 2) curve(r.right(), -fo);
                if (sel) for (bool out : {false, true}) if (QRect h = fadeHandle(t, c, out); !h.isNull()) { p.setPen(QPen(theme::bg, 1)); p.setBrush(theme::text); p.drawEllipse(h.adjusted(1, 1, -1, -1)); }
                p.setRenderHint(QPainter::Antialiasing, false);
            } else if (!c.notes.empty()) {
                int lo = 127, hi = 0;
                for (const Note& n : c.notes) { lo = std::min(lo, n.pitch); hi = std::max(hi, n.pitch); }
                int span = std::max(8, hi - lo + 1);
                double nh = std::max(1.5, std::min(4.0, (double)body.height() / span));
                double cl = std::max(0.25, c.contentLen);
                int reps = (int)std::ceil(c.len / cl - 1e-9);
                QColor nc = col.lighter(sel ? 190 : 160);
                for (int k = 0; k < reps; k++) {
                    if (k > 0) { p.setPen(col.darker(110)); int lx = beatToX(c.start + k * cl); p.drawLine(lx, r.y() + 16, lx, r.bottom()); }
                    for (const Note& n : c.notes) {
                        if (n.start >= cl) continue;
                        double s = c.start + k * cl + n.start;
                        if (s >= c.start + c.len) continue;
                        int x = beatToX(s), w = std::max(2, (int)(std::min(n.len, c.start + c.len - s) * ppb) - 1);
                        if (x > vx1 || x + w < vx0) continue;
                        double y = body.bottom() - nh - (double)(n.pitch - lo) / span * (body.height() - nh);
                        p.fillRect(QRectF(x, y, w, nh), nc);
                    }
                }
            }
            if (c.takes.size() > 1) {
                QRect b = takeBadge(t, c);
                p.fillRect(b, QColor("#10131a"));
                p.setPen(theme::text); p.setFont(f);
                p.drawText(b, Qt::AlignCenter, QString("Take %1/%2 ▾").arg(c.take + 1).arg(c.takes.size()));
            } else if (c.isShaped()) {
                p.setPen(QColor("#10131a"));
                p.drawText(head.adjusted(0, 0, -5, 0), Qt::AlignVCenter | Qt::AlignRight,
                           (c.reversed ? QString("◀ ") : QString()) + (std::fabs(c.stretch - 1) > 1e-6 ? QString("%1% ").arg(c.stretch * 100, 0, 'f', 0) : QString()) + (c.pitch != 0 ? QString("%1%2 st").arg(c.pitch > 0 ? "+" : "").arg(c.pitch, 0, 'g', 3) : QString()));
            }
            p.setClipping(false);
        }
        if (laneShown(t)) paintLane(p, t);
    }

    // recording preview
    if (st->eng.recording.load()) {
        int t = st->selTrack();
        bool punch = pr.punch && pr.loopEnd > pr.loopStart;
        int x0 = beatToX(punch ? pr.loopStart : st->eng.recStartBeat()), x1 = beatToX(punch ? std::min(playhead, pr.loopEnd) : playhead);
        if (x1 > x0) {
            QRect r(x0, RULER + t * TRACKH - vs + 3, x1 - x0, TRACKH - 7);
            QColor c = theme::record; c.setAlpha(110);
            p.fillRect(r, c);
            p.setPen(Qt::white); p.drawText(r.adjusted(6, 2, 0, 0), Qt::AlignLeft | Qt::AlignTop, "Recording…");
        }
    }

    if (int x = beatToX(shownEnd); x < W) p.fillRect(QRect(std::max(0, x), RULER, W, H), QColor(0, 0, 0, 90));  // past the end
    if (!incoming.empty()) paintIncoming(p);

    // ruler
    p.fillRect(0, 0, W, RULER, theme::panel);
    if (pr.loopEnd > pr.loopStart) {
        QColor lc = pr.punch ? theme::record : pr.loopOn ? theme::accent : QColor("#4a5060");
        int x0 = beatToX(pr.loopStart), x1 = beatToX(pr.loopEnd);
        p.fillRect(x0, 1, x1 - x0, 10, lc);
        if (pr.loopOn || pr.punch) { QColor f = lc; f.setAlpha(18); p.fillRect(x0, RULER, x1 - x0, H - RULER, f); }
    }
    QFont rf = font(); rf.setPointSizeF(8); p.setFont(rf);
    for (int bar = firstBar; pr.barStart(bar) <= b1; bar++) {
        int x = beatToX(pr.barStart(bar));
        if (bar % barStep == 0) {
            p.setPen(theme::dim); p.drawLine(x, RULER - 16, x, RULER);
            p.drawText(x + 4, RULER - 5, QString::number(bar + 1));
        } else { p.setPen(theme::line); p.drawLine(x, RULER - 8, x, RULER); }
        for (const TimeSig& s : pr.sigs) if (s.bar == bar && bar > 0) {  // the time signature changes here
            p.setPen(theme::accent);
            p.drawText(x + (bar % barStep == 0 ? 26 : 4), RULER - 5, QString("%1/%2").arg(s.num).arg(s.den));
        }
    }
    if (pr.punch && pr.loopEnd > pr.loopStart) {
        QFont f = rf; f.setPointSizeF(6.5); f.setBold(true); p.setFont(f); p.setPen(Qt::white);
        p.drawText(QRect(beatToX(pr.loopStart) + 4, 1, beatToX(pr.loopEnd) - beatToX(pr.loopStart) - 6, 10), Qt::AlignVCenter | Qt::AlignLeft, "PUNCH");
        p.setFont(rf);
    }
    for (size_t i = 0; i < pr.markers.size(); i++) {
        int x = beatToX(pr.markers[i].beat);
        QString name = QString::fromStdString(pr.markers[i].name);
        int w = p.fontMetrics().horizontalAdvance(name) + 9, room = i + 1 < pr.markers.size() ? beatToX(pr.markers[i + 1].beat) - x - 1 : w;
        w = std::min(w, std::max(4, room));
        if (x + w < 0 || x > W) continue;
        QColor c("#8f7bea");
        p.fillRect(x, 13, w, 13, c);
        p.setPen(QColor("#10131a")); p.drawText(QRect(x + 4, 13, w - 5, 13), Qt::AlignVCenter | Qt::AlignLeft, name);
        p.setPen(c); p.drawLine(x, 13, x, RULER);
        c.setAlpha(70); p.setPen(c); p.drawLine(x, RULER, x, H);
    }
    p.setPen(theme::line); p.drawLine(0, RULER - 1, W, RULER - 1);

    // playhead
    int px = beatToX(playhead);
    p.setPen(QPen(QColor("#f2f4f8"), 1));
    p.drawLine(px, RULER - 8, px, H);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen); p.setBrush(QColor("#f2f4f8"));
    QPolygon tri; tri << QPoint(px - 6, RULER - 14) << QPoint(px + 6, RULER - 14) << QPoint(px, RULER - 4);
    p.drawPolygon(tri);

    if (st->trackCount() == 0) {
        p.setPen(theme::dim);
        p.drawText(QRect(0, RULER, W, H - RULER), Qt::AlignCenter, "Add a track to get started");
    }
}

// ---- automation lanes, drawn over the regions of their track ----
AutoLane* ArrangeView::laneShown(int t) const {
    Track* tr = st->track(t);
    return tr && tr->showLane >= 0 && tr->showLane < (int)tr->lanes.size() ? &tr->lanes[tr->showLane] : nullptr;
}

QPointF ArrangeView::lanePos(int t, const AutoPoint& p) const {
    return QPointF(p.beat * ppb - horizontalScrollBar()->value(), RULER + t * TRACKH - verticalScrollBar()->value() + 10 + (1 - p.v) * (TRACKH - 20));
}

float ArrangeView::laneValue(int t, int y) const {
    return std::min(1.f, std::max(0.f, 1 - (float)(y - (RULER + t * TRACKH - verticalScrollBar()->value() + 10)) / (TRACKH - 20)));
}

int ArrangeView::pointAt(int t, const QPoint& pos) const {
    AutoLane* l = laneShown(t);
    int best = -1; double near = 9;
    for (size_t i = 0; l && i < l->pts.size(); i++) {
        double d = QLineF(lanePos(t, l->pts[i]), pos).length();
        if (d < near) { near = d; best = (int)i; }
    }
    return best;
}

void ArrangeView::paintLane(QPainter& p, int t) {
    AutoLane* l = laneShown(t);
    Track* tr = st->track(t);
    int y = RULER + t * TRACKH - verticalScrollBar()->value(), W = viewport()->width();
    p.save();
    p.setClipRect(QRect(0, RULER, W, viewport()->height() - RULER).intersected(QRect(0, y, W, TRACKH - 1)));
    p.fillRect(0, y, W, TRACKH - 1, QColor(16, 19, 26, 150));
    p.setRenderHint(QPainter::Antialiasing);
    QColor c = l->on ? QColor("#4f9cf5") : theme::dim;
    QPolygonF line;
    if (l->pts.empty()) {
        float v = st->targetValue(*tr, *l);
        line << lanePos(t, {0, v}) << QPointF(W, lanePos(t, {0, v}).y());
        p.setPen(QPen(c, 1.5, Qt::DashLine));
    } else {
        line << QPointF(std::min(0.0, lanePos(t, l->pts.front()).x()), lanePos(t, l->pts.front()).y());
        for (const AutoPoint& a : l->pts) line << lanePos(t, a);
        line << QPointF(std::max((double)W, lanePos(t, l->pts.back()).x()), lanePos(t, l->pts.back()).y());
        p.setPen(QPen(c, 2));
    }
    p.drawPolyline(line);
    p.setPen(QPen(theme::bg, 1)); p.setBrush(theme::text);
    for (const AutoPoint& a : l->pts) { QPointF q = lanePos(t, a); if (q.x() > -8 && q.x() < W + 8) p.drawEllipse(q, 4, 4); }
    QFont f = font(); f.setPointSizeF(8); f.setBold(true); p.setFont(f);
    QString text = Studio::targetName(*tr, l->target) + (l->on ? "" : " (off)");
    if (!l->target.compare(0, 5, "send:")) if (Track* b = st->eng.proj.byId(atoi(l->target.c_str() + 5))) text = "Send to " + QString::fromStdString(b->name);
    if (l->pts.empty()) text += "   ·   click to add points, right-click removes them";
    if (drag == Point && laneTrack == t && lanePoint >= 0 && lanePoint < (int)l->pts.size()) {
        float v = l->pts[lanePoint].v;
        if (Param* pr = tr->autoParam(*l)) {
            float x = pr->fromNorm(v);
            text += "   " + (pr->show ? QString::fromStdString(pr->show(x)) : !pr->choices.empty() ? QString::fromStdString(pr->choices[(size_t)std::min((int)pr->choices.size() - 1, (int)std::lround(x))])
                             : pr->unit == "%" ? QString("%1%").arg(x * 100, 0, 'f', 0) : QString::number(x, 'g', 4) + " " + QString::fromStdString(pr->unit));
        } else if (l->target == "pan") text += QString("   %1").arg(std::lround((v * 2 - 1) * 100));
        else { float g = v * v * (l->target == "vol" ? 1.5f : 1.f); text += g < 1e-4f ? "   silent" : QString("   %1 dB").arg(20 * std::log10(g), 0, 'f', 1); }
    }
    QRect box = p.fontMetrics().boundingRect(text).adjusted(-5, -2, 5, 2);
    box.moveTopLeft(QPoint(6, y + 4));
    p.fillRect(box, QColor(16, 19, 26, 210)); p.setPen(c); p.drawText(box, Qt::AlignCenter, text);
    p.restore();
}

// ---- takes ----
QRect ArrangeView::takeBadge(int t, const Clip& c) const {
    QRect r = clipRect(t, c);
    int right = std::min(r.right(), viewport()->width() - 2);  // stays in sight when the region goes on
    int w = std::min(74, right - r.x() - 4);
    return QRect(right - w - 1, r.y() + 2, w, 13);
}

void ArrangeView::takeMenu(const QPoint& at) {
    Clip* c = st->curClip();
    if (!c || c->takes.size() < 2) return;
    QMenu m(this);
    for (size_t i = 0; i < c->takes.size(); i++) {
        QAction* a = m.addAction(QString::fromStdString(c->takes[i].name));
        a->setCheckable(true); a->setChecked((int)i == c->take); a->setData((int)i);
    }
    m.addSeparator();
    QAction* ren = m.addAction("Rename This Take…");
    QAction* del = m.addAction("Delete This Take");
    QAction* only = m.addAction("Keep Only This Take");
    m.addSeparator();
    QAction* tip = m.addAction("Tip: split the region to pick the best take for each part"); tip->setEnabled(false);
    QAction* a = m.exec(at);
    if (!a || !(c = st->curClip())) return;
    if (a == ren) {
        bool ok = false;
        QString n = QInputDialog::getText(window(), "Rename Take", "Name:", QLineEdit::Normal, QString::fromStdString(c->takes[c->take].name), &ok);
        if (!ok || n.trimmed().isEmpty() || !(c = st->curClip())) return;
        c->takes[c->take].name = n.trimmed().toStdString();
    } else {
        auto lk = st->lock();
        if (a == del) c->dropTake(c->take);
        else if (a == only) { c->takes.clear(); c->take = 0; }
        else c->useTake(a->data().toInt());
    }
    st->commit();
    emit st->selectionChanged();
}

// ---- fades, gain and markers ----
QRect ArrangeView::fadeHandle(int t, const Clip& c, bool out) const {
    QRect r = clipRect(t, c);
    if (!c.isAudio() || r.width() < 34) return QRect();
    double fi, fo; c.fades(fi, fo);
    int x = out ? r.right() - (int)std::lround(fo * ppb) : r.x() + (int)std::lround(fi * ppb);
    return QRect(std::min(r.right() - 11, std::max(r.x() + 1, x - 5)), r.y() + 17, 11, 11);
}

int ArrangeView::markerAt(const QPoint& pos) const {
    if (pos.y() < 12 || pos.y() > 27) return -1;
    QFont f = font(); f.setPointSizeF(8); QFontMetrics fm(f);
    auto& m = st->eng.proj.markers;
    for (int i = (int)m.size() - 1; i >= 0; i--) {
        int x = beatToX(m[(size_t)i].beat);
        if (pos.x() >= x - 2) return pos.x() <= x + fm.horizontalAdvance(QString::fromStdString(m[(size_t)i].name)) + 9 ? i : -1;
    }
    return -1;
}

void ArrangeView::crossfadeSelected() {
    if (!st->crossfade()) emit st->message("Select an audio region that touches or overlaps another one on the same track.");
}

void ArrangeView::gainDialog() {
    Clip* c = st->curClip();
    if (!c || !c->audio) return;
    double spb = 60.0 / st->eng.proj.tempo;
    QDialog d(window());
    d.setWindowTitle("Gain and Fades");
    auto* f = new QFormLayout(&d);
    auto* gain = new QDoubleSpinBox; gain->setRange(-60, 48); gain->setDecimals(1); gain->setSuffix(" dB"); gain->setValue(20 * std::log10(std::max(0.001f, c->gain)));
    auto* norm = new QPushButton("Normalise"); norm->setToolTip("Sets the gain so that the loudest moment of the region reaches -1 dB");
    auto* row1 = new QHBoxLayout; row1->addWidget(gain, 1); row1->addWidget(norm);
    auto fade = [&](double beats) { auto* s = new QDoubleSpinBox; s->setRange(0, c->len * spb); s->setDecimals(3); s->setSingleStep(0.1); s->setSuffix(" s"); s->setValue(beats * spb); return s; };
    auto *in = fade(c->fadeIn), *out = fade(c->fadeOut);
    f->addRow("Gain", row1); f->addRow("Fade in", in); f->addRow("Fade out", out);
    auto* row = new QHBoxLayout;
    auto* cancel = new QPushButton("Cancel"); auto* ok = new QPushButton("Apply"); ok->setDefault(true);
    row->addStretch(); row->addWidget(cancel); row->addWidget(ok); f->addRow(row);
    float peak = st->regionPeak(*c);
    norm->setEnabled(peak > 1e-5f);
    connect(norm, &QPushButton::clicked, &d, [=] { gain->setValue(-1 - 20 * std::log10(peak)); });
    connect(cancel, &QPushButton::clicked, &d, &QDialog::reject); connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
    double g0 = gain->value(), i0 = in->value(), o0 = out->value();
    if (d.exec() != QDialog::Accepted || !(c = st->curClip()) || !c->audio) return;
    {
        auto lk = st->lock();  // the boxes round: only take what was changed
        if (gain->value() != g0) c->gain = gain->value() <= -60 ? 0.f : (float)std::pow(10, gain->value() / 20);
        if (in->value() != i0) c->fadeIn = std::min(c->len, in->value() / spb);
        if (out->value() != o0) c->fadeOut = std::min(c->len, out->value() / spb);
    }
    st->commit();
}

// ---- time-stretch and pitch ----
void ArrangeView::stretchDialog() {
    Clip* c = st->curClip();
    if (!c || !c->audio) return;
    double song = st->eng.proj.tempo;
    QDialog d(window());
    d.setWindowTitle("Stretch and Pitch");
    auto* f = new QFormLayout(&d);
    auto* len = new QDoubleSpinBox; len->setRange(12.5, 800); len->setDecimals(2); len->setSuffix(" %"); len->setValue(c->stretch * 100);
    auto* bpm = new QDoubleSpinBox; bpm->setRange(20, 400); bpm->setDecimals(2); bpm->setSuffix(" BPM"); bpm->setValue(std::min(400.0, std::max(20.0, c->stretch * song)));
    auto* beats = new QDoubleSpinBox; beats->setRange(0.25, 100000); beats->setDecimals(3); beats->setSuffix(" beats"); beats->setValue(c->len);
    auto* semi = new QSpinBox; semi->setRange(-24, 24); semi->setSuffix(" semitones"); semi->setValue((int)std::lround(c->pitch));
    auto* cents = new QSpinBox; cents->setRange(-50, 50); cents->setSuffix(" cents"); cents->setValue((int)std::lround((c->pitch - std::lround(c->pitch)) * 100));
    auto* follow = new QCheckBox("Stretch along when the song tempo changes"); follow->setChecked(c->followTempo);
    double len0 = c->len / c->stretch;  // of the region without stretching
    // three ways to say the same thing
    connect(len, &QDoubleSpinBox::valueChanged, &d, [=](double x) { QSignalBlocker a(bpm), b(beats); bpm->setValue(x / 100 * song); beats->setValue(len0 * x / 100); });
    connect(bpm, &QDoubleSpinBox::valueChanged, &d, [=](double x) { QSignalBlocker a(len), b(beats); len->setValue(x / song * 100); beats->setValue(len0 * x / song); });
    connect(beats, &QDoubleSpinBox::valueChanged, &d, [=](double x) { QSignalBlocker a(len), b(bpm); len->setValue(x / len0 * 100); bpm->setValue(x / len0 * song); });
    f->addRow("Length", len);
    f->addRow("The recording's own tempo", bpm);
    f->addRow("Region should last", beats);
    f->addRow("Pitch", semi); f->addRow("Fine pitch", cents);
    f->addRow(follow);
    auto* row = new QHBoxLayout;
    auto* reset = new QPushButton("Original"); auto* cancel = new QPushButton("Cancel"); auto* ok = new QPushButton("Apply"); ok->setDefault(true);
    row->addWidget(reset); row->addStretch(); row->addWidget(cancel); row->addWidget(ok);
    f->addRow(row);
    connect(reset, &QPushButton::clicked, &d, [=] { len->setValue(100); semi->setValue(0); cents->setValue(0); follow->setChecked(false); });
    connect(cancel, &QPushButton::clicked, &d, &QDialog::reject); connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
    if (d.exec() != QDialog::Accepted || !(c = st->curClip()) || !c->audio) return;
    {
        auto lk = st->lock();
        // the spin boxes round; keep the exact ratio of whichever way it was entered
        double k = std::fabs(len->value() - 100) < 0.005 ? 1 : (std::fabs(beats->value() / len0 * 100 - len->value()) < 0.02 ? beats->value() / len0 : len->value() / 100);
        if (std::fabs(k - c->stretch) < 1e-4) k = c->stretch;
        Studio::reshape(*c, k, (float)(semi->value() + cents->value() / 100.0));
        c->followTempo = follow->isChecked();
    }
    st->commit();
    if (st->isShaping()) emit st->message("Preparing the sound…");
}

bool ArrangeView::hitClip(const QPoint& pos, int& t, int& c, int& zone) const {
    t = trackAt(pos.y());
    Track* tr = st->track(t);
    if (!tr) return false;
    for (int i = (int)tr->clips.size() - 1; i >= 0; i--) {
        QRect r = clipRect(t, tr->clips[i]);
        if (!r.contains(pos)) continue;
        c = i;
        zone = 0;
        if (tr->clips[i].takes.size() > 1 && takeBadge(t, tr->clips[i]).contains(pos)) { zone = 3; return true; }
        if (t == st->selClipTrack && i == st->selClip) for (bool out : {false, true}) if (fadeHandle(t, tr->clips[i], out).contains(pos)) { zone = out ? 5 : 4; return true; }
        if (pos.x() > r.right() - 8 && r.width() > 14) zone = (pos.y() < r.center().y() && !tr->clips[i].isAudio()) ? 2 : 1;
        return true;
    }
    return false;
}

void ArrangeView::mousePressEvent(QMouseEvent* e) {
    QPoint pos = e->pos();
    pressPos = pos; moved = false;
    double snap = snapBeats();
    if (pos.y() >= RULER && laneShown(trackAt(pos.y()))) {  // editing automation
        int t = trackAt(pos.y()), i = pointAt(t, pos);
        AutoLane* l = laneShown(t);
        st->selectTrack(t);
        if (e->button() == Qt::RightButton) {
            if (i >= 0) { { auto lk = st->lock(); l->pts.erase(l->pts.begin() + i); } st->commit(); emit st->lanesChanged(); }
            return;
        }
        if (e->button() != Qt::LeftButton) return;
        if (i < 0) {
            double b = xToBeat(pos.x());
            if (!(e->modifiers() & Qt::AltModifier)) b = std::round(b / snap) * snap;
            AutoPoint np{std::max(0.0, b), laneValue(t, pos.y())};
            auto lk = st->lock();
            auto at = std::upper_bound(l->pts.begin(), l->pts.end(), np, [](const AutoPoint& a, const AutoPoint& b) { return a.beat < b.beat; });
            i = (int)(l->pts.insert(at, np) - l->pts.begin());
            l->on = true;
            moved = true;
        }
        drag = Point; laneTrack = t; lanePoint = i;
        viewport()->update();
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    if (pos.y() < RULER) {
        pressBeat = std::max(0.0, std::round(xToBeat(pos.x()) / snap) * snap);
        if (int m = markerAt(pos); m >= 0 && !(e->modifiers() & Qt::ShiftModifier)) {
            drag = Mark; markDrag = m;
            st->eng.seek(st->eng.proj.markers[(size_t)m].beat); setPlayhead(st->eng.proj.markers[(size_t)m].beat);
            return;
        }
        if (pos.y() < 12 || (e->modifiers() & Qt::ShiftModifier)) drag = LoopRegion;
        else { drag = Seek; st->eng.seek(pressBeat); setPlayhead(pressBeat); }
        return;
    }
    int t, c, zone;
    if (hitClip(pos, t, c, zone)) {
        st->selectClip(t, c);
        const Clip& cl = st->track(t)->clips[c];
        origStart = cl.start; origLen = cl.len; origStretch = cl.stretch;
        if (zone >= 4) { drag = zone == 4 ? FadeIn : FadeOut; return; }
        pressBeat = xToBeat(pos.x());
        if (zone == 3) { takeMenu(e->globalPosition().toPoint()); return; }
        drag = zone == 0 ? Move : (zone == 1 ? Resize : LoopExt);
        if (drag == Resize && cl.isAudio() && (e->modifiers() & Qt::ControlModifier)) drag = Stretch;
    } else {
        int tt = trackAt(pos.y());
        if (st->track(tt)) { st->selectClip(-1, -1); st->selectTrack(tt); }
        else st->selectClip(-1, -1);
    }
}

void ArrangeView::mouseMoveEvent(QMouseEvent* e) {
    QPoint pos = e->pos();
    double snap = (e->modifiers() & Qt::AltModifier) ? 0.0 : snapBeats();
    auto sn = [&](double b) { return snap > 0 ? std::round(b / snap) * snap : b; };
    if (drag == None) {
        int t, c, zone;
        if (pos.y() >= RULER && laneShown(trackAt(pos.y()))) viewport()->setCursor(pointAt(trackAt(pos.y()), pos) >= 0 ? Qt::SizeAllCursor : Qt::CrossCursor);
        else if (pos.y() >= RULER && hitClip(pos, t, c, zone)) viewport()->setCursor(zone == 0 ? Qt::ArrowCursor : (zone >= 3 ? Qt::PointingHandCursor : Qt::SizeHorCursor));
        else viewport()->setCursor(pos.y() < RULER && markerAt(pos) >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        return;
    }
    if (drag == Mark) {
        auto& m = st->eng.proj.markers;
        if (markDrag < 0 || markDrag >= (int)m.size()) { drag = None; return; }
        if (std::abs(pos.x() - pressPos.x()) < 4 && !moved) return;
        moved = true;
        { auto lk = st->lock(); m[(size_t)markDrag].beat = std::max(0.0, sn(xToBeat(pos.x()))); }
        viewport()->update();
        return;
    }
    if (drag == Seek) { double b = std::max(0.0, sn(xToBeat(pos.x()))); st->eng.seek(b); setPlayhead(b); return; }
    if (drag == LoopRegion) {
        double b = std::max(0.0, sn(xToBeat(pos.x())));
        if (std::fabs(b - pressBeat) >= 0.25) {
            auto lk = st->lock();
            st->eng.proj.loopStart = std::min(b, pressBeat); st->eng.proj.loopEnd = std::max(b, pressBeat);
            st->eng.proj.loopOn = true;
            moved = true;
        }
        viewport()->update();
        return;
    }
    if (drag == Point) {
        AutoLane* l = laneShown(laneTrack);
        if (!l || lanePoint < 0 || lanePoint >= (int)l->pts.size()) { drag = None; return; }
        auto lk = st->lock();
        AutoPoint& p = l->pts[lanePoint];
        double lo = lanePoint > 0 ? l->pts[lanePoint - 1].beat : 0, hi = lanePoint + 1 < (int)l->pts.size() ? l->pts[lanePoint + 1].beat : 1e9;
        if (std::abs(pos.x() - pressPos.x()) > 3 || moved) p.beat = std::min(hi, std::max(lo, sn(xToBeat(pos.x()))));
        p.v = laneValue(laneTrack, pos.y());
        moved = true;
        lk.unlock();
        viewport()->update();
        return;
    }
    Clip* cl = st->curClip();
    if (!cl) { drag = None; return; }
    if ((pos - pressPos).manhattanLength() < 4 && !moved) return;
    moved = true;
    double delta = xToBeat(pos.x()) - pressBeat;
    if (drag == FadeIn || drag == FadeOut) {  // free of the grid: fades are set by ear
        double b = xToBeat(pos.x()) - cl->start;
        auto lk = st->lock();
        if (drag == FadeIn) cl->fadeIn = std::min(cl->len - std::min(cl->len, cl->fadeOut), std::max(0.0, b));
        else cl->fadeOut = std::min(cl->len - std::min(cl->len, cl->fadeIn), std::max(0.0, cl->len - b));
        if (cl->fadeIn * ppb < 4) cl->fadeIn = drag == FadeIn ? 0 : cl->fadeIn;
        if (cl->fadeOut * ppb < 4) cl->fadeOut = drag == FadeOut ? 0 : cl->fadeOut;
        lk.unlock();
        st->touch();
        return;
    }
    if (drag == Move) {
        double ns = std::max(0.0, sn(origStart + delta));
        int tt = trackAt(pos.y());
        Track* src = st->track(st->selClipTrack);
        Track* dst = st->track(tt);
        auto lk = st->lock();
        cl->start = ns;
        if (dst && dst != src && dst->type == src->type) {
            Clip moving = std::move(*cl);
            src->clips.erase(src->clips.begin() + st->selClip);
            dst->clips.push_back(std::move(moving));
            st->selClipTrack = tt; st->selClip = (int)dst->clips.size() - 1;
            st->eng.selTrack.store(tt);
        }
    } else {
        double minLen = snap > 0 ? snap : 0.25;
        double nl = std::max(minLen, sn(origStart + origLen + delta) - origStart);
        auto lk = st->lock();
        if (drag == Stretch) Studio::reshape(*cl, origStretch * nl / origLen, cl->pitch);
        else if (cl->isAudio()) {
            double maxLen = (cl->audio->frames() * cl->stretch / (double)st->eng.sr - cl->audioOffset) * st->eng.proj.tempo / 60.0;
            cl->len = cl->contentLen = std::min(nl, maxLen);
        } else if (drag == LoopExt) cl->len = nl;
        else { cl->len = nl; cl->contentLen = nl; }
    }
    st->touch();
}

void ArrangeView::mouseReleaseEvent(QMouseEvent*) {
    Drag d = drag;
    drag = None;
    if (d == Mark) { markDrag = -1; if (moved) { st->sortMarkers(); st->commit(); } return; }
    if (d == LoopRegion) { if (moved) { st->commit(); emit st->transportChanged(); } return; }
    if (d == Point) { lanePoint = -1; if (moved) { st->commit(); emit st->lanesChanged(); } viewport()->update(); return; }
    if ((d == Move || d == Resize || d == LoopExt || d == Stretch || d == FadeIn || d == FadeOut) && moved) { st->commit(); emit st->selectionChanged(); }
}

void ArrangeView::mouseDoubleClickEvent(QMouseEvent* e) {
    QPoint pos = e->pos();
    if (pos.y() < RULER) {
        if (pos.y() < 12 || pos.y() > 27) return;
        drag = None;
        int m = markerAt(pos);
        bool ok = false;
        QString old = m >= 0 ? QString::fromStdString(st->eng.proj.markers[(size_t)m].name) : QString();
        double at = std::max(0.0, std::round(xToBeat(pos.x()) / snapBeats()) * snapBeats());
        QString n = QInputDialog::getText(window(), m >= 0 ? "Rename Marker" : "New Marker", "Name:", QLineEdit::Normal, old, &ok);
        if (!ok) return;
        if (m < 0) st->addMarker(at, n);
        else if (!n.trimmed().isEmpty() && m < (int)st->eng.proj.markers.size()) { { auto lk = st->lock(); st->eng.proj.markers[(size_t)m].name = n.trimmed().left(200).toStdString(); } st->commit(); }
        return;
    }
    if (laneShown(trackAt(pos.y()))) { mousePressEvent(e); return; }
    int t, c, zone;
    if (hitClip(pos, t, c, zone)) { st->selectClip(t, c); if (zone != 3) emit openEditor(); return; }
    Track* tr = st->track(trackAt(pos.y()));
    if (!tr || tr->type != Track::Midi) return;
    const Project& pr = st->eng.proj;
    Clip nc;
    nc.start = pr.barFloor(std::max(0.0, xToBeat(pos.x())));
    nc.len = nc.contentLen = pr.barStart(pr.barAt(nc.start) + 4) - nc.start;
    nc.name = tr->name;
    int ti = trackAt(pos.y());
    { auto lk = st->lock(); tr->clips.push_back(std::move(nc)); }
    st->selClipTrack = ti; st->selClip = (int)tr->clips.size() - 1;
    st->eng.selTrack.store(ti);
    st->commit();
    emit st->selectionChanged();
    emit openEditor();
}

void ArrangeView::wheelEvent(QWheelEvent* e) {
    if (e->modifiers() & Qt::ControlModifier) {
        double anchor = xToBeat((int)e->position().x());
        ppb = std::min(240.0, std::max(3.0, ppb * (e->angleDelta().y() > 0 ? 1.2 : 1 / 1.2)));
        updateBars();
        horizontalScrollBar()->setValue((int)(anchor * ppb - e->position().x()));
        viewport()->update();
        e->accept();
        return;
    }
    if (e->modifiers() & Qt::ShiftModifier) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->angleDelta().y());
        e->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(e);
}

void ArrangeView::deleteSelected() {
    Track* t = st->track(st->selClipTrack);
    if (!t || !st->curClip()) return;
    { auto lk = st->lock(); t->clips.erase(t->clips.begin() + st->selClip); }
    st->selClipTrack = st->selClip = -1;
    st->commit();
    emit st->selectionChanged();
}

void ArrangeView::duplicateSelected() {
    Track* t = st->track(st->selClipTrack);
    Clip* c = st->curClip();
    if (!t || !c) return;
    Clip d = *c;
    d.start = c->start + c->len;
    { auto lk = st->lock(); t->clips.push_back(std::move(d)); }
    st->selClip = (int)t->clips.size() - 1;
    st->commit();
    emit st->selectionChanged();
}

void ArrangeView::splitSelected() {
    Track* t = st->track(st->selClipTrack);
    Clip* c = st->curClip();
    double at = st->eng.posBeats();
    if (!t || !c || at <= c->start + 0.01 || at >= c->start + c->len - 0.01) { emit st->message("Move the playhead inside the selected region to split it."); return; }
    { auto lk = st->lock(); t->split((size_t)st->selClip, at, 60.0 / st->eng.proj.tempo); }
    st->commit();
    emit st->selectionChanged();
}

void ArrangeView::contextMenuEvent(QContextMenuEvent* e) {
    QPoint pos = viewport()->mapFromGlobal(e->globalPos());
    int t, c, zone;
    if (pos.y() < RULER) { markDrag = markerAt(pos); rulerMenu(e->globalPos(), std::max(0.0, xToBeat(pos.x()))); return; }
    if (laneShown(trackAt(pos.y())) || !hitClip(pos, t, c, zone)) return;
    st->selectClip(t, c);
    QMenu m(this);
    QAction* edit = m.addAction("Open in Editor");
    QAction* ren = m.addAction("Rename…");
    m.addSeparator();
    QAction* cut = m.addAction("Cut");
    QAction* copy = m.addAction("Copy");
    QAction* split = m.addAction("Split at Playhead");
    QAction* dup = m.addAction("Duplicate");
    QAction* loop = nullptr;
    Clip* cl = st->curClip();
    if (cl && !cl->isAudio()) loop = m.addAction("Loop ×2");
    QAction* rev = m.addAction("Reverse");
    QAction* shape = cl && cl->isAudio() ? m.addAction("Stretch and Pitch…") : nullptr;
    QAction* gain = cl && cl->isAudio() ? m.addAction("Gain and Fades…") : nullptr;
    QAction* norm = cl && cl->isAudio() ? m.addAction("Normalise") : nullptr;
    QAction* cross = cl && cl->isAudio() ? m.addAction("Crossfade with Neighbours") : nullptr;
    QAction* takes = cl && cl->takes.size() > 1 ? m.addAction("Takes…") : nullptr;
    m.addSeparator();
    QAction* del = m.addAction("Delete");
    QAction* a = m.exec(e->globalPos());
    cl = st->curClip();
    if (!a || !cl) return;
    if (a == shape) stretchDialog();
    else if (a == copy) st->copyRegion();
    else if (a == cut) { if (st->copyRegion()) deleteSelected(); }
    else if (a == rev) st->reverseRegion();
    else if (a == gain) gainDialog();
    else if (a == norm) { float pk = st->regionPeak(*cl); if (pk > 1e-5f) { { auto lk = st->lock(); cl->gain = std::pow(10.f, -1 / 20.f) / pk; } st->commit(); } }
    else if (a == cross) crossfadeSelected();
    else if (a == takes) takeMenu(e->globalPos());
    else if (a == edit) emit openEditor();
    else if (a == ren) {
        bool ok = false;
        QString n = QInputDialog::getText(window(), "Rename Region", "Name:", QLineEdit::Normal, QString::fromStdString(cl->name), &ok);
        if (ok && (cl = st->curClip())) { cl->name = n.toStdString(); st->commit(); }
    } else if (a == split) splitSelected();
    else if (a == dup) duplicateSelected();
    else if (a == loop) { { auto lk = st->lock(); cl->len *= 2; } st->commit(); }
    else if (a == del) deleteSelected();
}

void ArrangeView::rulerMenu(const QPoint& at, double beat) {
    const Project& pr = st->eng.proj;
    int bar = pr.barAt(beat);
    bool change = false;
    for (const TimeSig& s : pr.sigs) change |= s.bar == bar && bar > 0;
    QMenu m(this);
    int mark = markDrag; markDrag = -1;
    double here = std::max(0.0, std::round(beat / snapBeats()) * snapBeats());
    QAction *ren = nullptr, *cyc = nullptr, *gone = nullptr, *add = nullptr;
    if (mark >= 0) { ren = m.addAction("Rename Marker…"); cyc = m.addAction("Cycle from This Marker to the Next"); gone = m.addAction("Delete Marker"); }
    else add = m.addAction("Add Marker Here…");
    m.addSeparator();
    QAction* punch = m.addAction("Punch: Record Only Inside the Cycle Range"); punch->setCheckable(true); punch->setChecked(pr.punch);
    QMenu* sig = m.addMenu(QString("Time Signature from Bar %1").arg(bar + 1));
    for (const char* t : {"4/4", "3/4", "2/4", "5/4", "7/4", "6/8", "7/8", "9/8", "12/8"}) sig->addAction(t);
    QAction* other = sig->addAction("Other…");
    QAction* rm = change ? m.addAction(QString("Remove the Change at Bar %1").arg(bar + 1)) : nullptr;
    QAction* a = m.exec(at);
    if (!a) return;
    if (a == add || (a == ren && mark < (int)pr.markers.size())) {
        bool ok = false;
        QString n = QInputDialog::getText(window(), add ? "New Marker" : "Rename Marker", "Name:", QLineEdit::Normal, add ? QString() : QString::fromStdString(pr.markers[(size_t)mark].name), &ok);
        if (!ok) return;
        if (add) st->addMarker(here, n);
        else if (!n.trimmed().isEmpty() && mark < (int)pr.markers.size()) { { auto lk = st->lock(); st->eng.proj.markers[(size_t)mark].name = n.trimmed().left(200).toStdString(); } st->commit(); }
        return;
    }
    if (a == gone || a == cyc) {
        if (mark >= (int)pr.markers.size()) return;
        {
            auto lk = st->lock();
            auto& mk = st->eng.proj.markers;
            if (a == gone) mk.erase(mk.begin() + mark);
            else {
                double from = mk[(size_t)mark].beat, to = -1;
                for (auto& k : mk) if (k.beat > from + 0.01) { to = k.beat; break; }
                st->eng.proj.loopStart = from; st->eng.proj.loopEnd = to > 0 ? to : std::max(from + 4, pr.barCeil(st->eng.songEnd())); st->eng.proj.loopOn = true;
            }
        }
        st->commit();
        emit st->transportChanged();
        return;
    }
    if (a == punch) { { auto lk = st->lock(); st->eng.proj.punch = punch->isChecked(); } st->commit(); emit st->transportChanged(); return; }
    if (a == rm) { st->setTimeSig(bar, 0, 4); return; }
    QString text = a->text();
    if (a == other) { bool ok = false; text = QInputDialog::getText(window(), "Time Signature", "Beats per bar / note value, for example 11/8:", QLineEdit::Normal, "4/4", &ok); if (!ok) return; }
    QSize s;
    if (Studio::parseTimeSig(text, s)) st->setTimeSig(bar, s.width(), s.height());
    else emit st->message("Enter 1 to 32 beats, then 1, 2, 4, 8, 16 or 32. For example 11/8.");
}

QStringList droppedAudio(const QMimeData* md) {
    QStringList out;
    static const QStringList exts{"wav", "flac", "ogg", "oga", "mp3", "aiff", "aif", "opus", "mid", "midi"};
    for (const QUrl& u : md->urls())
        if (u.isLocalFile() && exts.contains(QFileInfo(u.toLocalFile()).suffix().toLower())) out << u.toLocalFile();
    return out;
}

double ArrangeView::dropBeat() const {
    double snap = snapBeats();
    return std::max(0.0, std::round(xToBeat(dragAt.x()) / snap) * snap);
}

void ArrangeView::hoverChanged() {
    double longest = 0;
    for (const Incoming& i : incoming) longest = std::max(longest, i.seconds);
    hover = std::max(dropBeat() + longest * st->eng.proj.tempo / 60, xToBeat(viewport()->width()));
    updateBars();
    viewport()->update();
}

void ArrangeView::endHover() {
    if (edgeTimer) edgeTimer->stop();
    incoming.clear(); hover = 0;
    updateBars();
    viewport()->update();
}

void ArrangeView::paintIncoming(QPainter& p) {
    int t = trackAt(dragAt.y()), row = st->trackCount();
    Track* tr = st->track(t);
    p.save();
    QFont f = font(); f.setPointSizeF(8); f.setBold(true); p.setFont(f);
    for (size_t i = 0; i < incoming.size() && i < 32; i++) {
        int at = i == 0 && tr && tr->type == Track::Audio && !incoming[i].midi ? t : row++;  // the rest get tracks of their own
        int x = beatToX(incoming[i].midi ? 0 : dropBeat()), w = std::max(24, (int)(incoming[i].seconds * st->eng.proj.tempo / 60 * ppb));
        QRect r(x, RULER + at * TRACKH - verticalScrollBar()->value() + 3, w, TRACKH - 7);
        p.fillRect(r, QColor(245, 165, 36, 70));
        p.setPen(QPen(theme::accent, 1.5, Qt::DashLine)); p.setBrush(Qt::NoBrush); p.drawRect(r);
        p.setPen(theme::text);
        QString time = incoming[i].midi ? "MIDI" : QString("%1:%2").arg((int)incoming[i].seconds / 60).arg((int)incoming[i].seconds % 60, 2, 10, QChar('0'));
        p.drawText(r.adjusted(6, 3, -4, 0), Qt::AlignLeft | Qt::AlignTop, incoming[i].name + "   " + time);
    }
    p.restore();
}

void ArrangeView::dragEnterEvent(QDragEnterEvent* e) {
    QStringList files = droppedAudio(e->mimeData());
    if (files.isEmpty()) return;  // the window may know what to do with it
    e->acceptProposedAction();
    incoming.clear();
    for (const QString& f : files) {
        QFileInfo i(f);
        Incoming in{i.completeBaseName(), 0, i.suffix().toLower().startsWith("mid")};
        if (!in.midi && incoming.size() < 32) {
            SF_INFO info{};
            if (SNDFILE* s = sf_open(QFile::encodeName(f).constData(), SFM_READ, &info)) { if (info.samplerate > 0) in.seconds = info.frames / (double)info.samplerate; sf_close(s); }
        }
        incoming.push_back(in);
    }
    dragAt = e->position().toPoint();
    if (!edgeTimer) {
        edgeTimer = new QTimer(this);
        connect(edgeTimer, &QTimer::timeout, this, [this] {  // holding the files at the edge moves on, and makes the song longer
            int W = viewport()->width(), by = dragAt.x() > W - 48 ? 24 : (dragAt.x() < 32 ? -24 : 0);
            if (!by) return;
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() + by);
            hoverChanged();
        });
    }
    edgeTimer->start(40);
    hoverChanged();
}
void ArrangeView::dragMoveEvent(QDragMoveEvent* e) { e->acceptProposedAction(); dragAt = e->position().toPoint(); hoverChanged(); }
void ArrangeView::dragLeaveEvent(QDragLeaveEvent*) { endHover(); }
void ArrangeView::dropEvent(QDropEvent* e) {
    QStringList files = droppedAudio(e->mimeData());
    dragAt = e->position().toPoint();
    double beat = dropBeat();
    int t = trackAt(dragAt.y());
    e->acceptProposedAction();
    endHover();
    QTimer::singleShot(0, this, [this, files, beat, t] {  // not while the other program waits for its files to be taken
        int tt = t;
        double before = shownEnd;
        for (const QString& f : files) {
            QString err, ext = QFileInfo(f).suffix().toLower();
            if (ext == "mid" || ext == "midi") {
                if (!st->importMidi(f, &err)) QMessageBox::warning(window(), "Import MIDI File", "Could not import " + f + ":\n" + err);
                continue;
            }
            if (!st->importAudio(f, tt, beat, &err)) QMessageBox::warning(window(), "Import Audio", "Could not import " + f + ":\n" + err);
            else tt = -1;
        }
        if (shownEnd > before + 1e-6) {
            int s = (int)(shownEnd * 60 / st->eng.proj.tempo);
            emit st->message(QString("The timeline is now %1:%2 long.").arg(s / 60).arg(s % 60, 2, 10, QChar('0')));
        }
    });
}
