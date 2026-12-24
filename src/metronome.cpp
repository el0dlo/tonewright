// Metronome settings, with a click for practising that needs no song.
#include "ui.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>

TempoBox::TempoBox(QWidget* parent) : QDoubleSpinBox(parent) {
    setRange(30, 300); setDecimals(2); setSuffix(" BPM"); setKeyboardTracking(false); setAlignment(Qt::AlignCenter);
}
QString TempoBox::textFromValue(double v) const {  // 120 rather than 120.00
    QString t = locale().toString(v, 'f', 2);
    while (t.endsWith('0')) t.chop(1);
    if (!t.isEmpty() && !t.back().isDigit()) t.chop(1);
    return t;
}

MetronomeDialog::MetronomeDialog(Studio* s, QWidget* parent) : QDialog(parent), st(s) {
    setWindowTitle("Metronome");
    auto* v = new QVBoxLayout(this);
    auto* f = new QFormLayout; v->addLayout(f);
    auto withTap = [this](QWidget* w, QPushButton*& tap, const char* tip) {
        auto* h = new QHBoxLayout; tap = new QPushButton("Tap"); tap->setToolTip(tip); tap->setAutoDefault(false);
        h->addWidget(w, 1); h->addWidget(tap);
        return h;
    };
    QPushButton *tapSong, *tapOwn;
    on = new QCheckBox("Click while the song plays and records");
    song = new TempoBox;
    rate = new QComboBox;
    for (auto& r : {std::pair<const char*, int>{"Once per bar", -1}, {"Every other beat (half speed)", 0}, {"Every beat", 1}, {"2 per beat (double speed)", 2}, {"3 per beat (triplets)", 3}, {"4 per beat", 4}})
        rate->addItem(r.first, r.second);
    sound = new QComboBox; sound->addItems({"Beep", "Wood block", "Soft"});
    vol = new QSlider(Qt::Horizontal); vol->setRange(5, 150);
    accent = new QCheckBox("Higher click on the first beat of a bar");
    f->addRow(on);
    f->addRow("Song tempo", withTap(song, tapSong, "Click in time with the music to set the tempo of the song"));
    f->addRow("Click", rate); f->addRow("Sound", sound); f->addRow("Volume", vol); f->addRow(accent);

    auto* box = new QGroupBox("Practice without the song"); v->addWidget(box);
    auto* g = new QFormLayout(box);
    ownOn = new QCheckBox("Use its own tempo"); own = new TempoBox;
    rise = new QSpinBox; rise->setRange(0, 20); rise->setSuffix(" BPM"); rise->setSpecialValueText("Off"); rise->setKeyboardTracking(false);
    riseBars = new QSpinBox; riseBars->setRange(1, 32); riseBars->setPrefix("every "); riseBars->setSuffix(" bars"); riseBars->setKeyboardTracking(false);
    auto* faster = new QHBoxLayout; faster->addWidget(rise); faster->addWidget(riseBars);
    g->addRow(ownOn, withTap(own, tapOwn, "Click in time with the music to set the practice tempo"));
    g->addRow("Get faster by", faster);
    start = new QPushButton("Start Practice Click"); start->setCheckable(true); start->setAutoDefault(false);
    g->addRow(start);
    auto* close = new QPushButton("Close"); close->setAutoDefault(false);
    auto* row = new QHBoxLayout; row->addStretch(); row->addWidget(close); v->addLayout(row);

    auto change = [this](auto set) { { auto lk = st->lock(); set(st->eng.proj.click); } st->commit(); };
    connect(on, &QCheckBox::toggled, this, [this](bool x) { st->eng.proj.metronome = x; emit st->transportChanged(); });
    connect(song, &QDoubleSpinBox::valueChanged, this, [this](double x) { st->eng.setTempo(x); st->commit(); emit st->transportChanged(); });
    connect(tapSong, &QPushButton::pressed, st, &Studio::tapTempo);
    connect(rate, &QComboBox::currentIndexChanged, this, [this, change] { int r = rate->currentData().toInt(); change([r](Metronome& m) { m.rate = r; }); });
    connect(sound, &QComboBox::currentIndexChanged, this, [change](int i) { change([i](Metronome& m) { m.sound = i; }); });
    connect(accent, &QCheckBox::toggled, this, [change](bool x) { change([x](Metronome& m) { m.accent = x; }); });
    connect(vol, &QSlider::valueChanged, this, [this](int x) {  // heard at once; one undo step when let go
        { auto lk = st->lock(); st->eng.proj.click.vol = x / 100.f; }
        if (!vol->isSliderDown()) st->commit();
    });
    connect(vol, &QSlider::sliderReleased, this, [this] { st->commit(); });
    auto setOwn = [this, change] { double t = ownOn->isChecked() ? own->value() : 0; change([t](Metronome& m) { m.tempo = t; }); };
    connect(ownOn, &QCheckBox::toggled, this, setOwn);
    connect(own, &QDoubleSpinBox::valueChanged, this, [this, setOwn] { if (ownOn->isChecked()) setOwn(); });
    connect(tapOwn, &QPushButton::pressed, this, [this, setOwn] {
        double bpm = st->tapNow();
        if (bpm <= 0) return;
        { QSignalBlocker a(own), b(ownOn); own->setValue(bpm); ownOn->setChecked(true); }
        setOwn();
    });
    connect(rise, &QSpinBox::valueChanged, this, [change](int x) { change([x](Metronome& m) { m.rise = x; }); });
    connect(riseBars, &QSpinBox::valueChanged, this, [change](int x) { change([x](Metronome& m) { m.riseBars = x; }); });
    connect(start, &QPushButton::clicked, this, [this](bool x) { st->eng.setPractice(x); emit st->transportChanged(); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(st, &Studio::transportChanged, this, &MetronomeDialog::refresh);
    connect(st, &Studio::contentChanged, this, &MetronomeDialog::refresh);
    refresh();
}

void MetronomeDialog::refresh() {
    const Project& p = st->eng.proj;
    const Metronome& m = p.click;
    QSignalBlocker b[]{QSignalBlocker(on), QSignalBlocker(song), QSignalBlocker(rate), QSignalBlocker(sound), QSignalBlocker(vol),
                       QSignalBlocker(accent), QSignalBlocker(ownOn), QSignalBlocker(own), QSignalBlocker(rise), QSignalBlocker(riseBars), QSignalBlocker(start)};
    on->setChecked(p.metronome); song->setValue(p.tempo);
    rate->setCurrentIndex(std::max(0, rate->findData(m.rate)));
    sound->setCurrentIndex(m.sound); accent->setChecked(m.accent);
    if (!vol->isSliderDown()) vol->setValue((int)std::lround(m.vol * 100));
    ownOn->setChecked(m.tempo > 0);
    if (m.tempo > 0) own->setValue(m.tempo); else if (own->value() < 31) own->setValue(p.tempo);
    rise->setValue(m.rise); riseBars->setValue(m.riseBars); riseBars->setEnabled(m.rise > 0);
    start->setChecked(st->eng.practising());
    start->setText(st->eng.practising() ? "Stop Practice Click" : "Start Practice Click");
}
