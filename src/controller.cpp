// MIDI controller window: a picture of the pads and knobs, live activity, and what each one does.
#include "ui.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

// Shows or hides a field together with its label. (QFormLayout::setRowVisible exists only from Qt 6.4 on.)
static void showRow(QFormLayout* form, QWidget* field, bool on) {
    if (QWidget* label = form->labelForField(field)) label->setVisible(on);
    field->setVisible(on);
}

// ---------------------------------------------------------------------------------------
ControllerPanel::ControllerPanel(Studio* s, QWidget* parent) : QWidget(parent), st(s) {
    setFixedSize(806, 318);
    setMouseTracking(true);
    for (float& g : glow) g = 0;
    for (int& v : value) v = 0;
    connect(st, &Studio::midiActivity, this, [this](int slot, int val, bool on) {
        if (slot < 0 || slot >= Studio::NSLOTS) return;
        value[slot] = val;
        if (slot == 16 || slot == 17) touched[slot - 16] = true;
        if (Studio::isPad(slot) && on) bank = slot >= 18 ? 1 : 0;  // follow the bank being played
        if (on || st->pads[slot].knob) glow[slot] = 1.f;
        update();
    });
    connect(st, &Studio::midiRaw, this, [this](int type, int ch, int num, int) {
        if (type == 2 || st->eng.noteMapped[ch & 15][num & 127].load()) return;  // pads have their own lights
        int shown = num;  // fold notes outside the drawn two octaves into it
        while (shown < 48) shown += 12;
        while (shown > 72) shown -= 12;
        if (type == 0) keysDown.insert(shown); else keysDown.remove(shown);
        update();
    });
    connect(st, &Studio::midiMapChanged, this, [this] { update(); });
    connect(st, &Studio::selectionChanged, this, [this] { update(); });
    connect(st, &Studio::structureChanged, this, [this] { update(); });
    auto* t = new QTimer(this);
    connect(t, &QTimer::timeout, this, [this] {
        bool any = st->learnSlot >= 0;
        for (float& g : glow) if (g > 0.01f) { g *= 0.86f; any = true; } else g = 0;
        phase += 0.2f;
        if (any) update();
    });
    t->start(33);
}

QRectF ControllerPanel::slotRect(int i) const {
    if (i == 16) return QRectF(18, 112, 100, 30);  // joystick left/right
    if (i == 17) return QRectF(18, 146, 100, 30);  // joystick up/down
    if (Studio::isPad(i)) {  // pads: 1-4 bottom row, 5-8 top row
        if ((i >= 18) != (bank == 1)) return QRectF();  // the other bank is not shown
        i = i % 18 % 8;
        int col = i % 4, row = i < 4 ? 1 : 0;
        return QRectF(134 + col * 78, 26 + row * 78, 70, 70);
    }
    int k = i - 8, col = k % 4, row = k / 4;
    return QRectF(478 + col * 78, 26 + row * 78, 70, 70);
}

int ControllerPanel::slotAt(const QPointF& p) const {
    for (int i = 0; i < Studio::NSLOTS; i++) if (slotRect(i).contains(p)) return i;
    return -1;
}

static QRectF bankRect(int b) { return QRectF(441, 30 + b * 76, 32, 66); }

void ControllerPanel::mousePressEvent(QMouseEvent* e) {
    for (int b = 0; b < 2; b++) if (bankRect(b).contains(e->position()) && b != bank) {
        bank = b;
        if (Studio::isPad(selected)) { selected = (selected % 18 % 8) + (b ? 18 : 0); emit slotSelected(selected); }
        update();
        return;
    }
    int i = slotAt(e->position());
    if (i >= 0) { selected = i; emit slotSelected(i); update(); }
}

void ControllerPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(theme::line, 1)); p.setBrush(QColor("#1b1e25"));
    p.drawRoundedRect(QRectF(0.5, 0.5, width() - 1, height() - 1), 18, 18);
    QFont small = font(); small.setPointSizeF(7.5);
    QFont bold = font(); bold.setPointSizeF(8.5); bold.setBold(true);
    for (int i = 0; i < Studio::NSLOTS; i++) {
        const MidiSlot& s = st->pads[i];
        QRectF r = slotRect(i);
        if (r.isEmpty()) continue;
        bool sel = i == selected, learning = i == st->learnSlot, bound = s.type >= 0;
        QColor edge = learning ? theme::record : (sel ? theme::accent : theme::line);
        double ew = sel || learning ? 2.2 : 1;
        if (learning) edge.setAlphaF(0.55 + 0.45 * std::sin(phase));
        QString summary = st->slotSummary(i);
        if (i == 16 || i == 17) {  // joystick axis chips
            p.setPen(QPen(edge, ew)); p.setBrush(glow[i] > 0.05f ? QColor("#343a48") : QColor("#232732"));
            p.drawRoundedRect(r, 8, 8);
            p.setFont(bold); p.setPen(bound ? theme::text : theme::dim);
            p.drawText(r.adjusted(8, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       p.fontMetrics().elidedText(QString(i == 16 ? "↔  " : "↕  ") + summary, Qt::ElideRight, (int)r.width() - 12));
            continue;
        }
        if (!s.knob) {
            QColor base("#2a2e38");
            int padNo = i % 18 % 8;
            QColor lit = theme::trackColor(padNo);
            float g = glow[i];
            QColor fill(base.red() + (lit.red() - base.red()) * g, base.green() + (lit.green() - base.green()) * g, base.blue() + (lit.blue() - base.blue()) * g);
            p.setPen(QPen(edge, ew)); p.setBrush(fill);
            p.drawRoundedRect(r, 10, 10);
            p.setFont(small); p.setPen(g > 0.5f ? QColor("#10131a") : theme::dim);
            p.drawText(r.adjusted(7, 5, -4, 0), Qt::AlignLeft | Qt::AlignTop, QString("PAD %1%2").arg(i >= 18 ? "B" : "A").arg(padNo + 1));
            p.setFont(bold); p.setPen(!bound ? theme::dim : (g > 0.5f ? QColor("#10131a") : theme::text));
            p.drawText(r.adjusted(4, 16, -4, -4), Qt::AlignCenter | Qt::TextWordWrap, summary);
        } else {
            if (sel || learning) { p.setPen(QPen(edge, ew)); p.setBrush(QColor("#232732")); p.drawRoundedRect(r, 10, 10); }
            QRectF d(r.center().x() - 19, r.y() + 6, 38, 38);
            double t = value[i] / 127.0;
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(theme::line, 3.5, Qt::SolidLine, Qt::RoundCap)); p.drawArc(d, 225 * 16, -270 * 16);
            QColor ac = theme::accent; if (!bound) ac = theme::dim;
            p.setPen(QPen(ac, 3.5, Qt::SolidLine, Qt::RoundCap)); p.drawArc(d, 225 * 16, (int)(-t * 270 * 16));
            p.setPen(Qt::NoPen); p.setBrush(glow[i] > 0.05f ? QColor("#3a404e") : QColor("#2a2e38"));
            p.drawEllipse(d.center(), 13, 13);
            double ang = (225 - t * 270) * M_PI / 180.0;
            p.setPen(QPen(theme::text, 2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(d.center() + QPointF(std::cos(ang), -std::sin(ang)) * 5, d.center() + QPointF(std::cos(ang), -std::sin(ang)) * 12);
            p.setFont(small); p.setPen(theme::dim);
            p.drawText(QRectF(r.x(), r.y() + 44, r.width(), 12), Qt::AlignCenter, QString("K%1").arg(i - 7));
            p.setFont(bold); p.setPen(bound ? theme::text : theme::dim);
            p.drawText(QRectF(r.x() - 3, r.y() + 55, r.width() + 6, 15), Qt::AlignCenter, p.fontMetrics().elidedText(summary, Qt::ElideRight, (int)r.width() + 6));
        }
    }
    // bank switch
    for (int b = 0; b < 2; b++) {
        QRectF br = bankRect(b);
        bool on = b == bank;
        p.setPen(QPen(on ? theme::accent : theme::line, on ? 1.8 : 1)); p.setBrush(on ? QColor("#3a2f17") : QColor("#232732"));
        p.drawRoundedRect(br, 8, 8);
        p.setFont(small); p.setPen(theme::dim);
        p.drawText(br.adjusted(0, 8, 0, 0), Qt::AlignHCenter | Qt::AlignTop, "BANK");
        p.setFont(bold); p.setPen(on ? theme::accent : theme::text);
        QFont big = bold; big.setPointSizeF(13); p.setFont(big);
        p.drawText(br.adjusted(0, 16, 0, 0), Qt::AlignCenter, b ? "B" : "A");
    }
    // joystick: the dot follows the stick
    {
        QPointF c(68, 62);
        p.setPen(QPen(theme::line, 1.5)); p.setBrush(QColor("#14161a"));
        p.drawEllipse(c, 40, 40);
        p.setPen(QPen(QColor("#2a2e38"), 1)); p.drawLine(c - QPointF(34, 0), c + QPointF(34, 0)); p.drawLine(c - QPointF(0, 34), c + QPointF(0, 34));
        double jx = (value[16] / 127.0 - 0.5) * 2, jy = (value[17] / 127.0 - 0.5) * 2;
        if (!touched[0]) jx = 0;
        if (!touched[1]) jy = 0;
        bool red = st->learnSlot == 16 || st->learnSlot == 17;
        p.setPen(Qt::NoPen); p.setBrush(red ? theme::record : theme::accent);
        p.drawEllipse(c + QPointF(jx * 26, -jy * 26), 11, 11);
    }
    // keys strip: lights up with whatever the keyboard plays
    QRectF kr(28, 200, width() - 56, 96);
    int lowNote = 48, whites = 15;
    double ww = kr.width() / whites;
    auto black = [](int n) { int k = n % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; };
    int wi = 0;
    for (int n = lowNote; wi < whites; n++) {
        if (black(n)) continue;
        bool on = keysDown.contains(n);
        p.setPen(QPen(QColor("#1b1e25"), 1)); p.setBrush(on ? theme::accent : QColor("#dfe2e8"));
        p.drawRoundedRect(QRectF(kr.x() + wi * ww, kr.y(), ww - 1, kr.height()), 3, 3);
        wi++;
    }
    wi = 0;
    for (int n = lowNote; wi < whites; n++) {
        if (!black(n)) { wi++; continue; }
        bool on = keysDown.contains(n);
        p.setPen(Qt::NoPen); p.setBrush(on ? theme::accent.darker(125) : QColor("#14161a"));
        p.drawRoundedRect(QRectF(kr.x() + wi * ww - ww * 0.3, kr.y(), ww * 0.6, kr.height() * 0.6), 2, 2);
    }
}

// ---------------------------------------------------------------------------------------
ControllerDialog::ControllerDialog(Studio* s, QWidget* parent) : QDialog(parent), st(s) {
    setWindowTitle("MIDI Controller");
    auto* v = new QVBoxLayout(this); v->setContentsMargins(16, 14, 16, 14); v->setSpacing(10);
    device = new QLabel; device->setObjectName("title");
    v->addWidget(device);
    auto* h = new QHBoxLayout; h->setSpacing(16);
    panel = new ControllerPanel(st);
    h->addWidget(panel, 0, Qt::AlignTop);

    auto* side = new QFrame; side->setObjectName("card"); side->setFixedWidth(400);
    form = new QFormLayout(side); form->setContentsMargins(14, 12, 14, 12); form->setVerticalSpacing(9);
    title = new QLabel; title->setObjectName("title");
    form->addRow(title);
    signalLbl = new QLabel;
    learnBtn = new QPushButton("Learn"); learnBtn->setCheckable(true);
    learnBtn->setToolTip("Click, then hit the pad or turn the knob on your keyboard");
    auto* sigRow = new QHBoxLayout; sigRow->addWidget(signalLbl, 1); sigRow->addWidget(learnBtn);
    form->addRow("Listens to", sigRow);
    actionBox = new QComboBox; form->addRow("Does", actionBox);
    trackBox = new QComboBox; form->addRow("On track", trackBox);
    pitchBox = new QComboBox; pitchBox->setMaxVisibleItems(16); form->addRow("Sound", pitchBox);
    rootBox = new QComboBox; rootBox->setMaxVisibleItems(16); form->addRow("Note", rootBox);
    chordBox = new QComboBox; chordBox->addItems(Studio::chordNames()); form->addRow("Plays as", chordBox);
    indexBox = new QComboBox; form->addRow("Control", indexBox);
    paramBox = new QComboBox; form->addRow("Parameter", paramBox);
    modeBox = new QComboBox; form->addRow("Acts as", modeBox);
    loSlider = new QSlider(Qt::Horizontal); loSlider->setRange(0, 100); form->addRow("Lowest", loSlider);
    hiSlider = new QSlider(Qt::Horizontal); hiSlider->setRange(0, 100); form->addRow("Highest", hiSlider);
    invertChk = new QCheckBox("Turn right to decrease"); form->addRow("", invertChk);
    h->addWidget(side, 0, Qt::AlignTop);
    v->addLayout(h);

    auto* bottom = new QHBoxLayout;
    lastMsg = new QLabel("Hit a pad or turn a knob to see it light up."); lastMsg->setObjectName("dim");
    auto* preset = new QComboBox;
    preset->addItems({"Load pad layout…", "Automatic: drums on drum kits, chords and notes on other instruments",
                      "Drums: always play the drum track", "Chords (bank A) and notes (bank B)", "Transport (bank A) and mute / solo (bank B)"});
    preset->setToolTip("Sets what all 16 pads do. Learned pad signals are kept.");
    connect(preset, &QComboBox::activated, this, [this, preset](int idx) {
        if (idx > 0) { st->setLearn(-1); st->applyPadPreset(idx - 1); st->midiMapEdited(); }
        preset->setCurrentIndex(0);
    });
    auto* reset = new QPushButton("Reset to Defaults");
    auto* close = new QPushButton("Close");
    bottom->addWidget(lastMsg, 1); bottom->addWidget(preset); bottom->addWidget(reset); bottom->addWidget(close);
    v->addLayout(bottom);

    connect(panel, &ControllerPanel::slotSelected, this, [this](int) { st->setLearn(-1); load(); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(reset, &QPushButton::clicked, this, [this] { st->setLearn(-1); st->resetMidiMap(); st->midiMapEdited(); load(); });
    connect(learnBtn, &QPushButton::toggled, this, [this](bool on) { if (!loading) st->setLearn(on ? panel->selected : -1); });
    auto changed = [this] { if (!loading) store(); };
    for (QComboBox* b : {actionBox, trackBox, pitchBox, rootBox, chordBox, indexBox, paramBox, modeBox}) connect(b, &QComboBox::activated, this, changed);
    connect(loSlider, &QSlider::valueChanged, this, changed);
    connect(hiSlider, &QSlider::valueChanged, this, changed);
    connect(invertChk, &QCheckBox::toggled, this, changed);
    connect(st, &Studio::midiMapChanged, this, [this] { load(); });
    connect(st, &Studio::structureChanged, this, [this] { load(); });
    connect(st, &Studio::selectionChanged, this, [this] { load(); });
    connect(st, &Studio::midiRaw, this, [this](int type, int ch, int num, int val) {
        if (type == 1) return;
        lastMsg->setText(QString("Last received: %1 %2 · channel %3 · value %4").arg(type == 0 ? "Note" : "CC").arg(num).arg(ch + 1).arg(val));
    });
    auto* t = new QTimer(this);
    connect(t, &QTimer::timeout, this, &ControllerDialog::refreshDevice);
    t->start(1000);
    refreshDevice();
    load();
}

void ControllerDialog::refreshDevice() {
    auto d = st->eng.midiDevices();
    if (d.empty()) { device->setText("○  No MIDI keyboard connected — plug one in, it is picked up automatically"); return; }
    QStringList names;
    for (auto& n : d) names << QString::fromStdString(n);
    device->setText("●  " + names.join(", ") + " connected");
}

void ControllerDialog::closeEvent(QCloseEvent*) { st->setLearn(-1); }

void ControllerDialog::load() {
    loading = true;
    int i = panel->selected;
    MidiSlot& s = st->pads[i];
    bool joy = i == 16 || i == 17;
    title->setText(joy ? (i == 16 ? "Joystick left / right" : "Joystick up / down") : s.knob ? QString("Knob %1").arg(i - 7)
                       : QString("Pad %1  ·  Bank %2").arg(i % 18 % 8 + 1).arg(i >= 18 ? "B" : "A"));
    bool learning = st->learnSlot == i;
    signalLbl->setText(learning ? (joy ? "push the stick fully now…" : s.knob ? "turn the knob now…" : "hit the pad now…") : st->slotSignal(i));
    learnBtn->setChecked(learning);
    learnBtn->setText(learning ? "Cancel" : "Learn");

    actionBox->clear();
    const QList<QPair<QString, QString>> padActs{{"Automatic (drum hit or chord)", "auto"}, {"Play a chord or note", "chord"}, {"Play a fixed sound", "note"}, {"Play / Stop", "play"}, {"Record", "record"}, {"Go to start", "rewind"},
        {"Cycle on/off", "loop"}, {"Metronome on/off", "metronome"}, {"Tap tempo", "tap"}, {"Undo", "undo"}, {"Redo", "redo"}, {"Select previous track", "prevTrack"},
        {"Select next track", "nextTrack"}, {"Mute track", "mute"}, {"Solo track", "solo"}, {"Nothing", "none"}};
    const QList<QPair<QString, QString>> knobActs{{"Smart control (follows instrument)", "smart"}, {"Instrument parameter", "instParam"},
        {"Track volume", "trackVol"}, {"Track pan", "trackPan"}, {"Master volume", "masterVol"}, {"Tempo (60–180 BPM)", "tempo"}, {"Nothing", "none"}};
    if (joy) {
        actionBox->addItem("Pitch bend", "bend");
        actionBox->addItem("Modulation (by instrument)", "mod");
    }
    for (auto& a : (s.knob ? knobActs : padActs)) actionBox->addItem(a.first, a.second);
    actionBox->setCurrentIndex(std::max(0, actionBox->findData(s.action)));
    const QString a = s.action;

    trackBox->clear();
    trackBox->addItem("Selected track", -1);
    if (a == "note") trackBox->addItem("Drum track (automatic)", -2);
    for (int t = 0; t < st->trackCount(); t++) trackBox->addItem(QString("%1 · %2").arg(t + 1).arg(QString::fromStdString(st->track(t)->name)), t);
    trackBox->setCurrentIndex(std::max(0, trackBox->findData(s.track)));

    pitchBox->clear();
    static const char* nn[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    Track* target = st->track(st->resolveTrack(s.track));
    bool drums = a == "auto" || (target && target->inst && target->inst->type == "drums");
    for (int n = 24; n <= 96; n++) {
        const char* dn = drums ? drumName(n) : nullptr;
        if (drums && !dn && n != s.pitch) continue;
        pitchBox->addItem(dn ? QString("%1  (note %2)").arg(dn).arg(n) : QString("%1%2  (note %3)").arg(nn[n % 12]).arg(n / 12 - 1).arg(n), n);
    }
    pitchBox->setCurrentIndex(std::max(0, pitchBox->findData(s.pitch)));
    form->labelForField(pitchBox)->setProperty("text", a == "auto" ? "On drum kits" : "Sound");
    rootBox->clear();
    for (int n = 24; n <= 96; n++) rootBox->addItem(QString("%1%2").arg(nn[n % 12]).arg(n / 12 - 1), n);
    rootBox->setCurrentIndex(std::max(0, rootBox->findData(s.altPitch)));
    form->labelForField(rootBox)->setProperty("text", a == "auto" ? "On other instr." : "Note");
    chordBox->setCurrentIndex(s.chord);

    indexBox->clear();
    if (a == "bend") for (int k = 0; k < 12; k++) indexBox->addItem(k == 11 ? "± 12 semitones (an octave)" : QString("± %1 semitone%2").arg(k + 1).arg(k ? "s" : ""), k);
    else for (int k = 0; k < 6; k++) {
        MidiSlot probe = s; probe.action = "smart"; probe.index = k;
        Param* pr = st->slotParam(probe);
        indexBox->addItem(QString("Smart %1%2").arg(k + 1).arg(pr ? "  ·  now: " + QString::fromStdString(pr->name) : ""), k);
    }
    indexBox->setCurrentIndex(std::min(s.index, indexBox->count() - 1));
    form->labelForField(indexBox)->setProperty("text", a == "bend" ? "Bend range" : "Control");

    paramBox->clear();
    if (Track* ct = st->curTrack()) if (ct->inst)
        for (const Param& pr : ct->inst->params) paramBox->addItem(QString::fromStdString(pr.name), QString::fromStdString(pr.id));
    if (!s.param.isEmpty() && paramBox->findData(s.param) < 0) paramBox->addItem(s.param + " (other instrument)", s.param);
    paramBox->setCurrentIndex(std::max(0, paramBox->findData(s.param)));

    modeBox->clear();
    if (a == "note" || a == "auto" || a == "chord") modeBox->addItems({"Velocity as played", "Always full velocity"});
    else modeBox->addItems({"Toggle on each hit", "Hold (on while pressed)"});
    modeBox->setCurrentIndex(std::min(1, std::max(0, s.mode)));
    loSlider->setValue((int)std::lround(s.lo * 100)); hiSlider->setValue((int)std::lround(s.hi * 100));
    invertChk->setChecked(s.invert);

    bool knobTarget = s.knob && a != "none" && a != "bend";
    showRow(form, trackBox, a == "note" || a == "chord" || a == "mute" || a == "solo" || a == "trackVol" || a == "trackPan");
    showRow(form, pitchBox, a == "note" || a == "auto");
    showRow(form, rootBox, a == "auto" || a == "chord");
    showRow(form, chordBox, a == "auto" || a == "chord");
    showRow(form, indexBox, a == "smart" || a == "bend");
    showRow(form, paramBox, a == "instParam");
    showRow(form, modeBox, a == "note" || a == "auto" || a == "chord" || a == "mute" || a == "solo");
    showRow(form, loSlider, knobTarget);
    showRow(form, hiSlider, knobTarget);
    showRow(form, invertChk, s.knob && a != "none");
    loading = false;
}

void ControllerDialog::store() {
    MidiSlot& s = st->pads[panel->selected];
    QString prev = s.action;
    s.action = actionBox->currentData().toString();
    if (trackBox->count()) s.track = trackBox->currentData().toInt();
    if (s.action != "note" && s.track == -2) s.track = -1;
    if (pitchBox->count()) s.pitch = pitchBox->currentData().toInt();
    if (rootBox->count()) s.altPitch = rootBox->currentData().toInt();
    s.chord = std::max(0, chordBox->currentIndex());
    s.index = std::max(0, indexBox->currentIndex());
    if (prev != s.action) s.index = s.action == "bend" ? 1 : std::min(5, s.index);  // sensible default when the action changes
    if (s.action == "instParam" && paramBox->count()) s.param = paramBox->currentData().toString();
    s.mode = std::max(0, modeBox->currentIndex());
    s.lo = loSlider->value() / 100.f; s.hi = hiSlider->value() / 100.f;
    s.invert = invertChk->isChecked();
    st->midiMapEdited();  // saves and refreshes (load() runs through midiMapChanged)
}
