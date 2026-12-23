// Piano roll note editor for the selected MIDI region.
#include "ui.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

static bool blackKey(int n) { int k = n % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }

PianoRoll::PianoRoll(Studio* s, QWidget* parent) : QAbstractScrollArea(parent), st(s) {
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::ClickFocus);
    viewport()->setMouseTracking(true);
    connect(st, &Studio::contentChanged, this, [this] { updateBars(); viewport()->update(); });
    connect(st, &Studio::selectionChanged, this, &PianoRoll::clipChanged);
    connect(st, &Studio::structureChanged, this, &PianoRoll::clipChanged);
}

Clip* PianoRoll::clip() {
    Clip* c = st->curClip();
    return c && !c->isAudio() ? c : nullptr;
}
bool PianoRoll::isDrums() {
    Track* t = st->track(st->selClipTrack);
    return t && t->inst && t->inst->type == "drums";
}
double PianoRoll::xToBeat(int x) const { return (x - KEYW + horizontalScrollBar()->value()) / ppb; }
int PianoRoll::beatToX(double b) const { return KEYW + (int)std::lround(b * ppb) - horizontalScrollBar()->value(); }
int PianoRoll::yToPitch(int y) const { return 127 - (y - TOPH + verticalScrollBar()->value()) / ROWH; }
int PianoRoll::pitchToY(int p) const { return TOPH + (127 - p) * ROWH - verticalScrollBar()->value(); }

void PianoRoll::updateBars() {
    Clip* c = clip();
    double len = c ? std::max(c->contentLen, 4.0) + 4 : 16;
    horizontalScrollBar()->setRange(0, std::max(0, (int)(len * ppb) + KEYW - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    verticalScrollBar()->setRange(0, std::max(0, 128 * ROWH + TOPH - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setSingleStep(ROWH * 2);
}

void PianoRoll::resizeEvent(QResizeEvent*) { updateBars(); }

void PianoRoll::clipChanged() {
    Clip* c = clip();
    updateBars();
    if (c && (c != lastClip)) {
        // center the view on the notes (or a sensible default register)
        int lo = 127, hi = 0;
        for (const Note& n : c->notes) { lo = std::min(lo, n.pitch); hi = std::max(hi, n.pitch); }
        int mid = c->notes.empty() ? (isDrums() ? 42 : 62) : (lo + hi) / 2;
        verticalScrollBar()->setValue((127 - mid) * ROWH - viewport()->height() / 2 + TOPH);
        horizontalScrollBar()->setValue(0);
    }
    lastClip = c;
    viewport()->update();
    emitInfo();
}

void PianoRoll::setPlayhead(double beats) {
    Clip* c = clip();
    double rel = -1;
    if (c && beats >= c->start && beats < c->start + c->len) rel = std::fmod(beats - c->start, std::max(0.25, c->contentLen));
    if (std::fabs(rel - playhead) < 1e-6) return;
    int ox = beatToX(playhead), nx = beatToX(rel);
    playhead = rel;
    viewport()->update(ox - 2, 0, 4, viewport()->height());
    viewport()->update(nx - 2, 0, 4, viewport()->height());
}

void PianoRoll::paintEvent(QPaintEvent* ev) {
    QPainter p(viewport());
    int W = viewport()->width(), H = viewport()->height();
    p.fillRect(ev->rect(), theme::bg);
    Clip* c = clip();
    if (!c) {
        p.setPen(theme::dim);
        p.drawText(rect(), Qt::AlignCenter, st->curClip() ? "Audio regions are edited in the timeline (move, trim, split)."
                                                          : "Double-click a region — or an empty spot on an instrument track — to edit notes here.");
        return;
    }
    Track* tr = st->track(st->selClipTrack);
    QColor col = theme::trackColor(tr ? tr->color : 0);
    bool drums = isDrums();
    // rows
    for (int pch = yToPitch(H); pch <= std::min(127, yToPitch(TOPH)); pch++) {
        if (pch < 0) continue;
        int y = pitchToY(pch);
        bool named = drums && drumName(pch);
        QColor rc = drums ? (named ? QColor("#20232b") : QColor("#181a20")) : (blackKey(pch) ? QColor("#191b21") : QColor("#20232b"));
        p.fillRect(KEYW, y, W - KEYW, ROWH, rc);
        p.setPen(pch % 12 == 0 ? QColor("#3a4050") : QColor("#262a33"));
        p.drawLine(KEYW, y + ROWH - 1, W, y + ROWH - 1);
    }
    // grid
    double cl = c->contentLen;
    double step = snap;
    while (step * ppb < 9) step *= 2;
    double b0 = std::max(0.0, std::floor(xToBeat(KEYW) / step) * step);
    for (double b = b0; beatToX(b) < W; b += step) {
        int x = beatToX(b);
        const Project& pr = st->eng.proj;
        double inBar = c->start + b - pr.barFloor(c->start + b + 1e-6), unit = 4.0 / pr.sigAt(c->start + b).den;
        bool bar = std::fabs(inBar) < 1e-5, beat = std::fabs(inBar - std::round(inBar / unit) * unit) < 1e-5;
        p.setPen(bar ? QColor("#4a5163") : (beat ? QColor("#333847") : QColor("#272b35")));
        p.drawLine(x, TOPH, x, H);
    }
    // area past the region's content
    int endX = beatToX(cl);
    if (endX < W) p.fillRect(std::max(KEYW, endX), TOPH, W - endX, H - TOPH, QColor(0, 0, 0, 110));
    // notes
    p.setClipRect(KEYW, TOPH, W - KEYW, H - TOPH);
    for (const Note& n : c->notes) {
        QRect r(beatToX(n.start), pitchToY(n.pitch) + 1, std::max(3, (int)(n.len * ppb) - 1), ROWH - 2);
        if (!r.intersects(ev->rect())) continue;
        QColor nc = col.lighter(80 + (int)(n.vel * 60));
        p.fillRect(r, n.sel ? QColor("#ffffff") : nc);
        p.setPen(n.sel ? col.darker(150) : nc.darker(170));
        p.drawRect(r.adjusted(0, 0, -1, -1));
        p.fillRect(QRect(r.x() + 2, r.y() + 3, std::max(1, (int)((r.width() - 4) * n.vel)), 2), n.sel ? col.darker(130) : nc.darker(140));
    }
    if (drag == Band) { p.setPen(theme::accent); p.setBrush(QColor(245, 165, 36, 40)); p.drawRect(band.normalized()); }
    if (playhead >= 0) { p.setPen(QColor("#f2f4f8")); int x = beatToX(playhead); p.drawLine(x, TOPH, x, H); }
    p.setClipping(false);

    // top ruler
    p.fillRect(0, 0, W, TOPH, theme::panel);
    QFont f = font(); f.setPointSizeF(8); p.setFont(f);
    const Project& pr = st->eng.proj;
    double tick = std::min(1.0, 4.0 / pr.sigAt(c->start).den);
    for (double b = std::floor(std::max(0.0, xToBeat(KEYW))); beatToX(b) < W; b += tick) {
        int x = beatToX(b);
        if (x < KEYW) continue;
        int number = pr.barAt(c->start + b + 1e-6);
        bool bar = std::fabs(pr.barStart(number) - c->start - b) < 1e-6;
        p.setPen(bar ? theme::dim : theme::line);
        p.drawLine(x, bar ? 4 : 13, x, TOPH);
        if (bar && ppb * 4 > 40) p.drawText(x + 4, 14, QString::number(number + 1));
    }
    // keys
    p.fillRect(0, 0, KEYW, H, theme::panel);
    for (int pch = std::max(0, yToPitch(H)); pch <= std::min(127, yToPitch(TOPH)); pch++) {
        int y = pitchToY(pch);
        if (y + ROWH <= TOPH) continue;
        if (drums) {
            const char* nm = drumName(pch);
            p.fillRect(0, y, KEYW - 1, ROWH - 1, pch == soundingPitch ? theme::accent : (nm ? QColor("#2c313c") : QColor("#1b1e25")));
            if (nm) { p.setPen(pch == soundingPitch ? QColor("#10131a") : theme::text); p.drawText(QRect(4, y, KEYW - 6, ROWH - 1), Qt::AlignVCenter | Qt::AlignLeft, nm); }
        } else {
            bool bk = blackKey(pch);
            p.fillRect(0, y, bk ? KEYW - 22 : KEYW - 1, ROWH - 1, pch == soundingPitch ? theme::accent : (bk ? QColor("#14161a") : QColor("#dfe2e8")));
            if (bk) p.fillRect(KEYW - 22, y, 21, ROWH - 1, QColor("#dfe2e8"));
            if (pch % 12 == 0) { p.setPen(QColor("#3b4252")); p.drawText(QRect(0, y, KEYW - 5, ROWH - 1), Qt::AlignVCenter | Qt::AlignRight, QString("C%1").arg(pch / 12 - 1)); }
        }
    }
    p.fillRect(0, 0, KEYW, TOPH, theme::panel);
    p.setPen(theme::line); p.drawLine(KEYW - 1, 0, KEYW - 1, H); p.drawLine(0, TOPH - 1, W, TOPH - 1);
}

int PianoRoll::noteAt(const QPoint& pos, bool* edge) {
    Clip* c = clip();
    if (!c) return -1;
    for (int i = (int)c->notes.size() - 1; i >= 0; i--) {
        const Note& n = c->notes[i];
        QRect r(beatToX(n.start), pitchToY(n.pitch), std::max(3, (int)(n.len * ppb)), ROWH);
        if (r.contains(pos)) {
            if (edge) *edge = pos.x() > r.right() - 6 && r.width() > 9;
            return i;
        }
    }
    return -1;
}

void PianoRoll::preview(int pitch) {
    if (pitch == soundingPitch) return;
    stopPreview();
    if (pitch < 0 || pitch > 127) return;
    st->eng.selTrack.store(st->selClipTrack >= 0 ? st->selClipTrack : st->selTrack());
    st->eng.liveNote(pitch, newVel, true);
    soundingPitch = pitch;
    viewport()->update(0, 0, KEYW, viewport()->height());
}

void PianoRoll::stopPreview() {
    if (soundingPitch < 0) return;
    st->eng.liveNote(soundingPitch, 0, false);
    soundingPitch = -1;
    viewport()->update(0, 0, KEYW, viewport()->height());
}

void PianoRoll::emitInfo() {
    Clip* c = clip();
    int cnt = 0; float v = newVel;
    if (c) for (const Note& n : c->notes) if (n.sel) { cnt++; v = n.vel; }
    emit selectionInfo(cnt, v);
}

void PianoRoll::mousePressEvent(QMouseEvent* e) {
    Clip* c = clip();
    if (!c) return;
    QPoint pos = e->pos();
    pressPos = pos; moved = false;
    if (pos.y() < TOPH) return;
    if (pos.x() < KEYW) { drag = Keys; preview(yToPitch(pos.y())); return; }
    bool edge = false;
    int ni = noteAt(pos, &edge);
    if (e->button() == Qt::RightButton) {
        drag = Erase;
        if (ni >= 0) { auto lk = st->lock(); c->notes.erase(c->notes.begin() + ni); moved = true; }
        viewport()->update();
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    bool shift = e->modifiers() & Qt::ShiftModifier;
    pressBeat = xToBeat(pos.x()); pressPitch = yToPitch(pos.y());
    if (ni >= 0) {
        {
            auto lk = st->lock();
            if (shift) c->notes[ni].sel = !c->notes[ni].sel;
            else if (!c->notes[ni].sel) { for (Note& n : c->notes) n.sel = false; c->notes[ni].sel = true; }
        }
        drag = edge ? Resize : Move;
        orig = c->notes;
        lastLen = c->notes[ni].len;
        if (!edge) preview(c->notes[ni].pitch);
    } else if (shift) {
        drag = Band; band = QRect(pos, pos);
    } else {
        double start = std::floor(pressBeat / snap + 1e-9) * snap;
        if (start < 0 || pressPitch < 0 || pressPitch > 127) return;
        Note n; n.start = start; n.len = lastLen; n.pitch = pressPitch; n.vel = newVel; n.sel = true;
        {
            auto lk = st->lock();
            for (Note& o : c->notes) o.sel = false;
            c->notes.push_back(n);
            if (start + n.len > c->contentLen) {  // grow the region to fit, in whole bars
                double grown = st->eng.proj.barCeil(c->start + start + n.len) - c->start;
                if (c->len <= c->contentLen + 1e-9) c->len = grown;
                c->contentLen = grown;
            }
        }
        drag = Move; moved = true;
        orig = c->notes;
        pressBeat = start + 0.0001;
        preview(n.pitch);
    }
    emitInfo();
    viewport()->update();
}

void PianoRoll::mouseMoveEvent(QMouseEvent* e) {
    Clip* c = clip();
    QPoint pos = e->pos();
    if (!c) return;
    if (drag == None) {
        bool edge = false;
        int ni = pos.x() >= KEYW && pos.y() >= TOPH ? noteAt(pos, &edge) : -1;
        viewport()->setCursor(ni >= 0 && edge ? Qt::SizeHorCursor : Qt::ArrowCursor);
        return;
    }
    if (drag == Keys) { preview(yToPitch(pos.y())); return; }
    if (drag == Erase) {
        int ni = noteAt(pos);
        if (ni >= 0) { { auto lk = st->lock(); c->notes.erase(c->notes.begin() + ni); } moved = true; viewport()->update(); }
        return;
    }
    if (drag == Band) {
        band.setBottomRight(pos);
        QRect b = band.normalized();
        auto lk = st->lock();
        for (Note& n : c->notes) {
            QRect r(beatToX(n.start), pitchToY(n.pitch), std::max(3, (int)(n.len * ppb)), ROWH);
            n.sel = b.intersects(r);
        }
        lk.unlock();
        viewport()->update();
        return;
    }
    if (orig.size() != c->notes.size()) return;
    bool fine = e->modifiers() & Qt::AltModifier;
    double db = xToBeat(pos.x()) - pressBeat;
    if (!fine) db = std::round(db / snap) * snap;
    int dp = yToPitch(pos.y()) - pressPitch;
    if (drag == Move) {
        double minStart = 1e9; int lo = 127, hi = 0;
        for (const Note& n : orig) if (n.sel) { minStart = std::min(minStart, n.start); lo = std::min(lo, n.pitch); hi = std::max(hi, n.pitch); }
        db = std::max(db, -minStart);
        dp = std::max(-lo, std::min(127 - hi, dp));
        int soundP = -1;
        {
            auto lk = st->lock();
            for (size_t i = 0; i < orig.size(); i++) if (orig[i].sel) {
                c->notes[i].start = orig[i].start + db; c->notes[i].pitch = orig[i].pitch + dp;
                soundP = c->notes[i].pitch;
            }
        }
        if (db != 0 || dp != 0) moved = true;
        int cnt = 0; for (const Note& n : orig) cnt += n.sel;
        if (cnt == 1 && dp != 0) preview(soundP);
    } else if (drag == Resize) {
        auto lk = st->lock();
        for (size_t i = 0; i < orig.size(); i++) if (orig[i].sel) {
            c->notes[i].len = std::max(fine ? 0.03 : snap, orig[i].len + db);
            lastLen = c->notes[i].len;
        }
        if (db != 0) moved = true;
    }
    viewport()->update();
}

void PianoRoll::mouseReleaseEvent(QMouseEvent*) {
    Drag d = drag;
    drag = None;
    stopPreview();
    Clip* c = clip();
    if (d == Band) { viewport()->update(); emitInfo(); return; }
    if (c && (d == Move || d == Resize || d == Erase) && moved) {
        // keep the region long enough for moved notes
        double end = 0;
        for (const Note& n : c->notes) end = std::max(end, n.start + n.len);
        if (end > c->contentLen + 1e-9) {
            auto lk = st->lock();
            double grown = st->eng.proj.barCeil(c->start + end) - c->start;
            if (c->len <= c->contentLen + 1e-9) c->len = grown;
            c->contentLen = grown;
        }
        st->commit();
    }
    emitInfo();
}

void PianoRoll::wheelEvent(QWheelEvent* e) {
    if (e->modifiers() & Qt::ControlModifier) {
        double anchor = xToBeat((int)e->position().x());
        ppb = std::min(400.0, std::max(12.0, ppb * (e->angleDelta().y() > 0 ? 1.2 : 1 / 1.2)));
        updateBars();
        horizontalScrollBar()->setValue((int)(anchor * ppb + KEYW - e->position().x()));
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

bool PianoRoll::hasSelection() {
    Clip* c = clip();
    if (c) for (const Note& n : c->notes) if (n.sel) return true;
    return false;
}

void PianoRoll::deleteSelected() {
    Clip* c = clip();
    if (!c || !hasSelection()) return;
    {
        auto lk = st->lock();
        c->notes.erase(std::remove_if(c->notes.begin(), c->notes.end(), [](const Note& n) { return n.sel; }), c->notes.end());
    }
    st->commit();
    emitInfo();
}

void PianoRoll::selectAll() {
    Clip* c = clip();
    if (!c) return;
    { auto lk = st->lock(); for (Note& n : c->notes) n.sel = true; }
    viewport()->update();
    emitInfo();
}

void PianoRoll::quantize() {
    Clip* c = clip();
    if (!c) return;
    bool any = hasSelection();
    {
        auto lk = st->lock();
        for (Note& n : c->notes) if (!any || n.sel) n.start = std::max(0.0, std::round(n.start / snap) * snap);
    }
    st->commit();
}

void PianoRoll::setSelectedVelocity(float v) {
    newVel = v;
    Clip* c = clip();
    if (!c) return;
    auto lk = st->lock();
    for (Note& n : c->notes) if (n.sel) n.vel = v;
    lk.unlock();
    viewport()->update();
}

void PianoRoll::keyPressEvent(QKeyEvent* e) {
    Clip* c = clip();
    int dp = 0; double db = 0;
    bool shift = e->modifiers() & Qt::ShiftModifier;
    switch (e->key()) {
    case Qt::Key_Up: dp = shift ? 12 : 1; break;
    case Qt::Key_Down: dp = shift ? -12 : -1; break;
    case Qt::Key_Left: db = -snap; break;
    case Qt::Key_Right: db = snap; break;
    default: QAbstractScrollArea::keyPressEvent(e); return;
    }
    if (!c || !hasSelection()) return;
    {
        auto lk = st->lock();
        for (const Note& n : c->notes) if (n.sel && (n.pitch + dp < 0 || n.pitch + dp > 127 || n.start + db < 0)) return;
        for (Note& n : c->notes) if (n.sel) { n.pitch += dp; n.start += db; }
    }
    st->commit();
    e->accept();
}

// ---------------------------------------------------------------------------------------
EditorPanel::EditorPanel(Studio* s, QWidget* parent) : QWidget(parent), st(s) {
    auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0);
    auto* bar = new QWidget; bar->setObjectName("edbar"); bar->setStyleSheet("QWidget#edbar{background:#1f2229;}");
    auto* h = new QHBoxLayout(bar); h->setContentsMargins(10, 5, 10, 5); h->setSpacing(8);
    title = new QLabel; title->setObjectName("title");
    snapBox = new QComboBox; snapBox->setFocusPolicy(Qt::NoFocus);
    const QList<QPair<QString, double>> snaps{{"1/4", 1.0}, {"1/8", 0.5}, {"1/8 triplet", 1.0 / 3}, {"1/16", 0.25}, {"1/16 triplet", 1.0 / 6}, {"1/32", 0.125}};
    for (auto& sp : snaps) snapBox->addItem(sp.first, sp.second);
    snapBox->setCurrentIndex(3);
    auto* q = new QPushButton("Quantize"); q->setFocusPolicy(Qt::NoFocus); q->setToolTip("Snap note starts to the grid (selected notes, or all)");
    velSlider = new QSlider(Qt::Horizontal); velSlider->setRange(1, 127); velSlider->setValue(102); velSlider->setFixedWidth(120); velSlider->setFocusPolicy(Qt::NoFocus);
    hint = new QLabel("Click: add note · Drag: move · Right edge: length · Right-click: delete · Shift-drag: select · Ctrl+wheel: zoom");
    hint->setObjectName("dim");
    auto* l1 = new QLabel("Grid"); l1->setObjectName("dim");
    auto* l2 = new QLabel("Velocity"); l2->setObjectName("dim");
    h->addWidget(title); h->addSpacing(12); h->addWidget(l1); h->addWidget(snapBox); h->addWidget(q); h->addSpacing(8);
    h->addWidget(l2); h->addWidget(velSlider); h->addSpacing(12); h->addWidget(hint, 1);
    v->addWidget(bar);
    roll = new PianoRoll(st);
    v->addWidget(roll, 1);
    connect(snapBox, &QComboBox::currentIndexChanged, this, [this] { roll->snap = snapBox->currentData().toDouble(); roll->viewport()->update(); });
    connect(q, &QPushButton::clicked, roll, &PianoRoll::quantize);
    connect(velSlider, &QSlider::valueChanged, this, [this](int x) { roll->setSelectedVelocity(x / 127.f); });
    connect(velSlider, &QSlider::sliderReleased, this, [this] { if (roll->hasSelection()) st->commit(); });
    connect(roll, &PianoRoll::selectionInfo, this, [this](int n, float vel) {
        if (n > 0) { QSignalBlocker b(velSlider); velSlider->setValue((int)std::lround(vel * 127)); roll->newVel = vel; }
    });
    connect(st, &Studio::selectionChanged, this, &EditorPanel::refresh);
    connect(st, &Studio::structureChanged, this, &EditorPanel::refresh);
    refresh();
}

void EditorPanel::refresh() {
    Clip* c = st->curClip();
    Track* t = st->track(st->selClipTrack);
    title->setText(c && t ? QString::fromStdString(c->name) + "  ·  " + QString::fromStdString(t->name) : "Editor");
}
