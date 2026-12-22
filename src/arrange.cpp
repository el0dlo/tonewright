// Arrange view: timeline ruler, track lanes and clips.
#include "ui.h"
#include <QContextMenuEvent>
#include <QDragEnterEvent>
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

void ArrangeView::updateBars() {
    double end = std::max(64.0 * 4, st->eng.songEnd() + 32 * 4);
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
    int bpb = pr.beatsPerBar;

    // lanes
    for (int t = 0; t < st->trackCount(); t++) {
        int y = RULER + t * TRACKH - vs;
        if (y > H || y + TRACKH < RULER) continue;
        p.fillRect(0, y, W, TRACKH, t == st->selTrack() ? QColor("#232732") : (t % 2 ? theme::laneAlt : theme::lane));
        p.setPen(theme::line); p.drawLine(0, y + TRACKH - 1, W, y + TRACKH - 1);
    }
    // grid
    double b0 = std::floor(xToBeat(ev->rect().left())), b1 = xToBeat(ev->rect().right()) + 1;
    int barStep = 1;
    while (barStep * bpb * ppb < 46) barStep *= 2;
    for (double b = std::max(0.0, b0); b <= b1; b += 1) {
        long bi = (long)b;
        bool bar = bi % bpb == 0;
        if (!bar && ppb < 14) continue;
        if (bar && (bi / bpb) % barStep != 0 && ppb * bpb < 20) continue;
        p.setPen(bar ? QColor("#3a4050") : QColor("#272b35"));
        int x = beatToX(b);
        p.drawLine(x, RULER, x, H);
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
                double secPerPx = 60.0 / pr.tempo / ppb;
                int mid = body.center().y(); double hh = body.height() / 2.0;
                p.setPen(col.lighter(150));
                for (int x = vx0; x <= vx1; x++) {
                    double s0 = (x - r.x()) * secPerPx + c.audioOffset, s1 = s0 + secPerPx;
                    long i0 = (long)(s0 * st->eng.sr / AudioData::PEAK), i1 = (long)(s1 * st->eng.sr / AudioData::PEAK);
                    if (i0 < 0 || i0 >= (long)a.pmin.size()) continue;
                    i1 = std::min(std::max(i1, i0), (long)a.pmin.size() - 1);
                    float mn = 0, mx = 0;
                    for (long i = i0; i <= i1; i++) { mn = std::min(mn, a.pmin[i]); mx = std::max(mx, a.pmax[i]); }
                    mn = std::max(-1.f, mn * c.gain); mx = std::min(1.f, mx * c.gain);
                    p.drawLine(x, mid - (int)(mx * hh), x, mid - (int)(mn * hh));
                }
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
            p.setClipping(false);
        }
    }

    // recording preview
    if (st->eng.recording.load()) {
        int t = st->selTrack();
        int x0 = beatToX(st->eng.recStartBeat()), x1 = beatToX(playhead);
        if (x1 > x0) {
            QRect r(x0, RULER + t * TRACKH - vs + 3, x1 - x0, TRACKH - 7);
            QColor c = theme::record; c.setAlpha(110);
            p.fillRect(r, c);
            p.setPen(Qt::white); p.drawText(r.adjusted(6, 2, 0, 0), Qt::AlignLeft | Qt::AlignTop, "Recording…");
        }
    }

    // ruler
    p.fillRect(0, 0, W, RULER, theme::panel);
    if (pr.loopEnd > pr.loopStart) {
        QColor lc = pr.loopOn ? theme::accent : QColor("#4a5060");
        int x0 = beatToX(pr.loopStart), x1 = beatToX(pr.loopEnd);
        p.fillRect(x0, 1, x1 - x0, 10, lc);
        if (pr.loopOn) { QColor f = theme::accent; f.setAlpha(18); p.fillRect(x0, RULER, x1 - x0, H - RULER, f); }
    }
    QFont rf = font(); rf.setPointSizeF(8); p.setFont(rf);
    for (double b = std::max(0.0, std::floor(b0 / bpb) * bpb); b <= b1; b += bpb) {
        long bar = (long)(b / bpb);
        int x = beatToX(b);
        if (bar % barStep == 0) {
            p.setPen(theme::dim); p.drawLine(x, 14, x, RULER);
            p.drawText(x + 4, RULER - 5, QString::number(bar + 1));
        } else { p.setPen(theme::line); p.drawLine(x, 22, x, RULER); }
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

bool ArrangeView::hitClip(const QPoint& pos, int& t, int& c, int& zone) const {
    t = trackAt(pos.y());
    Track* tr = st->track(t);
    if (!tr) return false;
    for (int i = (int)tr->clips.size() - 1; i >= 0; i--) {
        QRect r = clipRect(t, tr->clips[i]);
        if (!r.contains(pos)) continue;
        c = i;
        zone = 0;
        if (pos.x() > r.right() - 8 && r.width() > 14) zone = (pos.y() < r.center().y() && !tr->clips[i].isAudio()) ? 2 : 1;
        return true;
    }
    return false;
}

void ArrangeView::mousePressEvent(QMouseEvent* e) {
    QPoint pos = e->pos();
    pressPos = pos; moved = false;
    double snap = snapBeats();
    if (e->button() != Qt::LeftButton) return;
    if (pos.y() < RULER) {
        pressBeat = std::max(0.0, std::round(xToBeat(pos.x()) / snap) * snap);
        if (pos.y() < 12 || (e->modifiers() & Qt::ShiftModifier)) drag = LoopRegion;
        else { drag = Seek; st->eng.seek(pressBeat); setPlayhead(pressBeat); }
        return;
    }
    int t, c, zone;
    if (hitClip(pos, t, c, zone)) {
        st->selectClip(t, c);
        const Clip& cl = st->track(t)->clips[c];
        origStart = cl.start; origLen = cl.len;
        pressBeat = xToBeat(pos.x());
        drag = zone == 0 ? Move : (zone == 1 ? Resize : LoopExt);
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
        if (pos.y() >= RULER && hitClip(pos, t, c, zone)) viewport()->setCursor(zone == 0 ? Qt::ArrowCursor : Qt::SizeHorCursor);
        else viewport()->setCursor(Qt::ArrowCursor);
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
    Clip* cl = st->curClip();
    if (!cl) { drag = None; return; }
    if ((pos - pressPos).manhattanLength() < 4 && !moved) return;
    moved = true;
    double delta = xToBeat(pos.x()) - pressBeat;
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
        if (cl->isAudio()) {
            double maxLen = (cl->audio->frames() / (double)st->eng.sr - cl->audioOffset) * st->eng.proj.tempo / 60.0;
            cl->len = cl->contentLen = std::min(nl, maxLen);
        } else if (drag == LoopExt) cl->len = nl;
        else { cl->len = nl; cl->contentLen = nl; }
    }
    st->touch();
}

void ArrangeView::mouseReleaseEvent(QMouseEvent*) {
    Drag d = drag;
    drag = None;
    if (d == LoopRegion) { if (moved) { st->commit(); emit st->transportChanged(); } return; }
    if ((d == Move || d == Resize || d == LoopExt) && moved) { st->commit(); emit st->selectionChanged(); }
}

void ArrangeView::mouseDoubleClickEvent(QMouseEvent* e) {
    QPoint pos = e->pos();
    if (pos.y() < RULER) return;
    int t, c, zone;
    if (hitClip(pos, t, c, zone)) { st->selectClip(t, c); emit openEditor(); return; }
    Track* tr = st->track(trackAt(pos.y()));
    if (!tr || tr->type != Track::Midi) return;
    int bpb = st->eng.proj.beatsPerBar;
    Clip nc;
    nc.start = std::floor(xToBeat(pos.x()) / bpb) * bpb;
    nc.len = nc.contentLen = 4.0 * bpb;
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
    Clip right = *c;
    double cut = at - c->start;
    {
        auto lk = st->lock();
        if (c->isAudio()) {
            right.audioOffset = c->audioOffset + cut * 60.0 / st->eng.proj.tempo;
            right.start = at; right.len = right.contentLen = c->len - cut;
            c->len = c->contentLen = cut;
        } else {
            // flatten any looping so both halves keep exactly what was heard
            double cl = std::max(0.25, c->contentLen);
            std::vector<Note> flat;
            int reps = (int)std::ceil(c->len / cl - 1e-9);
            for (int k = 0; k < reps; k++)
                for (const Note& n : c->notes) {
                    if (n.start >= cl) continue;
                    Note m = n; m.start += k * cl; m.sel = false;
                    if (m.start < c->len) flat.push_back(m);
                }
            std::vector<Note> l, r;
            for (Note n : flat) {
                if (n.start < cut) { n.len = std::min(n.len, cut - n.start); l.push_back(n); }
                else { n.start -= cut; r.push_back(n); }
            }
            right.notes = r; right.start = at; right.len = right.contentLen = c->len - cut;
            c->notes = l; c->len = c->contentLen = cut;
        }
        t->clips.push_back(std::move(right));
    }
    st->commit();
    emit st->selectionChanged();
}

void ArrangeView::contextMenuEvent(QContextMenuEvent* e) {
    QPoint pos = viewport()->mapFromGlobal(e->globalPos());
    int t, c, zone;
    if (pos.y() < RULER || !hitClip(pos, t, c, zone)) return;
    st->selectClip(t, c);
    QMenu m(this);
    QAction* edit = m.addAction("Open in Editor");
    QAction* ren = m.addAction("Rename…");
    m.addSeparator();
    QAction* split = m.addAction("Split at Playhead");
    QAction* dup = m.addAction("Duplicate");
    QAction* loop = nullptr;
    Clip* cl = st->curClip();
    if (cl && !cl->isAudio()) loop = m.addAction("Loop ×2");
    m.addSeparator();
    QAction* del = m.addAction("Delete");
    QAction* a = m.exec(e->globalPos());
    cl = st->curClip();
    if (!a || !cl) return;
    if (a == edit) emit openEditor();
    else if (a == ren) {
        bool ok = false;
        QString n = QInputDialog::getText(window(), "Rename Region", "Name:", QLineEdit::Normal, QString::fromStdString(cl->name), &ok);
        if (ok && (cl = st->curClip())) { cl->name = n.toStdString(); st->commit(); }
    } else if (a == split) splitSelected();
    else if (a == dup) duplicateSelected();
    else if (a == loop) { { auto lk = st->lock(); cl->len *= 2; } st->commit(); }
    else if (a == del) deleteSelected();
}

static QStringList audioUrls(const QMimeData* md) {
    QStringList out;
    static const QStringList exts{"wav", "flac", "ogg", "oga", "mp3", "aiff", "aif", "opus"};
    for (const QUrl& u : md->urls())
        if (u.isLocalFile() && exts.contains(QFileInfo(u.toLocalFile()).suffix().toLower())) out << u.toLocalFile();
    return out;
}

void ArrangeView::dragEnterEvent(QDragEnterEvent* e) { if (!audioUrls(e->mimeData()).isEmpty()) e->acceptProposedAction(); }
void ArrangeView::dragMoveEvent(QDragMoveEvent* e) { e->acceptProposedAction(); }
void ArrangeView::dropEvent(QDropEvent* e) {
    QStringList files = audioUrls(e->mimeData());
    QPoint pos = e->position().toPoint();
    double beat = std::max(0.0, std::round(xToBeat(pos.x())));
    int t = trackAt(pos.y());
    e->acceptProposedAction();
    Studio* s = st;
    QWidget* win = window();
    QTimer::singleShot(0, s, [s, files, beat, t, win] {
        int tt = t;
        for (const QString& f : files) {
            QString err;
            if (!s->importAudio(f, tt, beat, &err)) QMessageBox::warning(win, "Import Audio", "Could not import " + f + ":\n" + err);
            tt = -1;
        }
    });
}
