#include "ui.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QScrollBar>
#include <QSlider>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace {
class MeterWidget : public QWidget {
public:
    float l = 0, r = 0;
    MeterWidget() { setFixedSize(110, 16); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        auto bar = [&](int y, float v) {
            double db = 20 * std::log10(std::max(1e-4f, v));
            double w = std::min(1.0, std::max(0.0, (db + 48) / 48)) * width();
            p.fillRect(QRectF(0, y, width(), 5), QColor("#0d0f13"));
            p.fillRect(QRectF(0, y, w, 5), v > 0.93f ? theme::record : (db > -9 ? theme::accent : QColor("#3ecf8e")));
        };
        bar(2, l); bar(9, r);
    }
};
}  // namespace

MainWindow::MainWindow(Studio* s) : st(s) {
    resize(1480, 900);
    setWindowIcon(QIcon::fromTheme("tonewright"));
    auto* central = new QWidget;
    auto* v = new QVBoxLayout(central); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0);
    v->addWidget(buildTransport());

    auto* split = new QSplitter(Qt::Vertical);
    split->setHandleWidth(3);
    auto* top = new QWidget;
    auto* th = new QHBoxLayout(top); th->setContentsMargins(0, 0, 0, 0); th->setSpacing(1);
    library = new LibraryPanel(st);
    headers = new HeaderColumn(st);
    arrange = new ArrangeView(st);
    th->addWidget(library); th->addWidget(headers); th->addWidget(arrange, 1);
    split->addWidget(top);

    tabs = new QTabWidget; tabs->setDocumentMode(true); tabs->tabBar()->setFocusPolicy(Qt::NoFocus);
    editor = new EditorPanel(st);
    plugins = new PluginPanel(st);
    loopBrowser = new LoopBrowser(st);
    tabs->addTab(plugins, "Controls");
    tabs->addTab(editor, "Editor");
    tabs->addTab(loopBrowser, "Loops");
    split->addWidget(tabs);
    split->setStretchFactor(0, 3); split->setStretchFactor(1, 2);
    split->setSizes({440, 330});
    v->addWidget(split, 1);
    keyboard = new KeyboardWidget(st);
    v->addWidget(keyboard);
    setCentralWidget(central);

    statusLbl = new QLabel;
    statusBar()->addPermanentWidget(statusLbl);
    buildMenus();

    connect(arrange->verticalScrollBar(), &QScrollBar::valueChanged, headers, &HeaderColumn::setScroll);
    connect(arrange, &ArrangeView::openEditor, this, [this] { tabs->setCurrentWidget(editor); });
    connect(headers, &HeaderColumn::addTrackRequested, this, &MainWindow::addTrackKind);
    connect(st, &Studio::transportChanged, this, &MainWindow::syncTransport);
    connect(st, &Studio::contentChanged, this, [this] { updateTitle(); undoAct->setEnabled(st->canUndo()); redoAct->setEnabled(st->canRedo()); });
    connect(st, &Studio::structureChanged, this, &MainWindow::syncTransport);
    connect(st, &Studio::message, this, [this](const QString& m) { statusBar()->showMessage(m, 7000); });

    timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &MainWindow::tick);
    timer->start(33);
    qApp->installEventFilter(this);
    statusLbl->setText(QString::fromStdString(st->eng.audioStatus) + "   ·   " + QString::fromStdString(st->eng.midiStatus));
    syncTransport();
    updateTitle();
}

QWidget* MainWindow::buildTransport() {
    auto* bar = new QWidget; bar->setFixedHeight(52); bar->setObjectName("transport"); bar->setStyleSheet("QWidget#transport{background:#1f2229;}");
    auto* h = new QHBoxLayout(bar); h->setContentsMargins(10, 6, 12, 6); h->setSpacing(6);
    auto mk = [&](const QString& ic, const QString& tip, bool checkable) {
        auto* b = new QToolButton; b->setIcon(theme::icon(ic)); b->setIconSize(QSize(20, 20)); b->setFixedSize(38, 36);
        b->setToolTip(tip); b->setCheckable(checkable); b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    auto* libBtn = new QToolButton; libBtn->setText("Library"); libBtn->setCheckable(true); libBtn->setChecked(true); libBtn->setFocusPolicy(Qt::NoFocus);
    connect(libBtn, &QToolButton::toggled, this, [this](bool on) { library->setVisible(on); });
    auto* keyBtn = new QToolButton; keyBtn->setText("Keyboard"); keyBtn->setCheckable(true); keyBtn->setChecked(true); keyBtn->setFocusPolicy(Qt::NoFocus);
    connect(keyBtn, &QToolButton::toggled, this, [this](bool on) { keyboard->setVisible(on); });
    auto* midiBtn = new QToolButton; midiBtn->setText("MIDI Controller"); midiBtn->setFocusPolicy(Qt::NoFocus);
    midiBtn->setToolTip("Assign the pads and knobs of your MIDI keyboard");
    connect(midiBtn, &QToolButton::clicked, this, &MainWindow::showController);
    h->addWidget(libBtn); h->addWidget(keyBtn); h->addWidget(midiBtn); h->addStretch(1);

    auto* rew = mk("rewind", "Go to start (Return)", false);
    playBtn = mk("play", "Play / Stop (Space)", true);
    recBtn = mk("record", "Record onto the selected track (R)", true); recBtn->setObjectName("rec");
    recBtn->setIcon(theme::icon("record", theme::record));
    loopBtn = mk("loop", "Cycle the loop region (C). Drag in the top strip of the ruler to set it.", true);
    metroBtn = mk("metro", "Metronome (M)", true);
    connect(rew, &QToolButton::clicked, this, [this] { st->eng.seek(0); });
    connect(playBtn, &QToolButton::clicked, this, [this] { st->togglePlay(); });
    connect(recBtn, &QToolButton::clicked, this, [this] { st->toggleRecord(); });
    connect(loopBtn, &QToolButton::clicked, this, [this](bool on) { { auto lk = st->lock(); st->eng.proj.loopOn = on; } arrange->viewport()->update(); });
    connect(metroBtn, &QToolButton::clicked, this, [this](bool on) { st->eng.proj.metronome = on; });
    h->addWidget(rew); h->addWidget(playBtn); h->addWidget(recBtn); h->addWidget(loopBtn);
    h->addSpacing(10);
    posLbl = new QLabel("001 . 1 . 00   0:00.0"); posLbl->setObjectName("lcd"); posLbl->setMinimumWidth(230); posLbl->setAlignment(Qt::AlignCenter);
    h->addWidget(posLbl);
    tempoBox = new QDoubleSpinBox; tempoBox->setRange(30, 300); tempoBox->setDecimals(0); tempoBox->setSuffix(" BPM"); tempoBox->setFixedHeight(34);
    tempoBox->setToolTip("Tempo"); tempoBox->setKeyboardTracking(false);
    connect(tempoBox, &QDoubleSpinBox::valueChanged, this, [this](double bpm) { st->eng.setTempo(bpm); st->commit(); tempoBox->clearFocus(); });
    h->addWidget(tempoBox);
    auto* sig = new QLabel("4/4"); sig->setObjectName("dim");
    h->addWidget(sig); h->addWidget(metroBtn);
    h->addStretch(1);
    auto* ml = new QLabel("Master"); ml->setObjectName("dim");
    masterSlider = new QSlider(Qt::Horizontal); masterSlider->setRange(0, 100); masterSlider->setFixedWidth(110); masterSlider->setFocusPolicy(Qt::NoFocus);
    connect(masterSlider, &QSlider::valueChanged, this, [this](int x) { st->eng.proj.masterVol = x / 100.f; });
    connect(masterSlider, &QSlider::sliderReleased, this, [this] { st->commit(); });
    masterMeter = new MeterWidget;
    h->addWidget(ml); h->addWidget(masterSlider); h->addWidget(masterMeter);
    return bar;
}

void MainWindow::buildMenus() {
    QMenu* f = menuBar()->addMenu("&File");
    f->addAction("New Project", QKeySequence::New, this, [this] { if (maybeSave()) st->newProject(); });
    f->addAction("New from Demo Song", this, [this] { if (maybeSave()) st->newProject(true); });
    f->addAction("Open…", QKeySequence::Open, this, [this] {
        if (!maybeSave()) return;
        QString p = QFileDialog::getOpenFileName(this, "Open Project", QStandardPaths::writableLocation(QStandardPaths::MusicLocation), "Tonewright projects (*.twproj)");
        if (!p.isEmpty()) openPath(p);
    });
    f->addSeparator();
    f->addAction("Save", QKeySequence::Save, this, [this] { saveProject(false); });
    f->addAction("Save As…", QKeySequence::SaveAs, this, [this] { saveProject(true); });
    f->addSeparator();
    f->addAction("Import Audio File…", QKeySequence("Ctrl+I"), this, &MainWindow::importAudio);
    f->addAction("Export Song to Audio File…", QKeySequence("Ctrl+E"), this, &MainWindow::exportMix);
    f->addSeparator();
    f->addAction("Quit", QKeySequence::Quit, this, &QWidget::close);

    QMenu* e = menuBar()->addMenu("&Edit");
    undoAct = e->addAction("Undo", QKeySequence::Undo, this, [this] { st->undo(); });
    redoAct = e->addAction("Redo", QKeySequence("Ctrl+Shift+Z"), this, [this] { st->redo(); });
    e->addSeparator();
    auto del = [this] { if (editor->roll->hasFocus() && editor->roll->hasSelection()) editor->roll->deleteSelected(); else arrange->deleteSelected(); };
    QAction* delAct = e->addAction("Delete", this, del);
    delAct->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    e->addAction("Duplicate Region", QKeySequence("Ctrl+D"), this, [this] { arrange->duplicateSelected(); });
    e->addAction("Split Region at Playhead", QKeySequence("Ctrl+T"), this, [this] { arrange->splitSelected(); });
    e->addAction("Select All Notes", QKeySequence::SelectAll, this, [this] { tabs->setCurrentWidget(editor); editor->roll->setFocus(); editor->roll->selectAll(); });
    e->addAction("Quantize Notes", QKeySequence("Q"), this, [this] { editor->roll->quantize(); });

    QMenu* t = menuBar()->addMenu("&Track");
    t->addAction("New Software Instrument Track", QKeySequence("Ctrl+Alt+S"), this, [this] { addTrackKind(0); });
    t->addAction("New Drum Kit Track", QKeySequence("Ctrl+Alt+D"), this, [this] { addTrackKind(1); });
    t->addAction("New Audio Track", QKeySequence("Ctrl+Alt+A"), this, [this] { addTrackKind(2); });
    t->addSeparator();
    t->addAction("Delete Selected Track", QKeySequence("Ctrl+Backspace"), this, [this] { st->deleteTrack(st->selTrack()); });

    QMenu* tr = menuBar()->addMenu("T&ransport");
    tr->addAction("Play / Stop", QKeySequence(Qt::Key_Space), this, [this] { st->togglePlay(); });
    tr->addAction("Record", QKeySequence("R"), this, [this] { st->toggleRecord(); });
    tr->addAction("Go to Start", QKeySequence(Qt::Key_Return), this, [this] { st->eng.seek(0); });
    tr->addAction("Cycle On/Off", QKeySequence("C"), this, [this] { { auto lk = st->lock(); st->eng.proj.loopOn = !st->eng.proj.loopOn; } syncTransport(); arrange->viewport()->update(); });
    tr->addAction("Metronome On/Off", QKeySequence("M"), this, [this] { st->eng.proj.metronome = !st->eng.proj.metronome; syncTransport(); });

    QMenu* vw = menuBar()->addMenu("&View");
    vw->addAction("Controls", QKeySequence("B"), this, [this] { tabs->setCurrentWidget(plugins); });
    vw->addAction("Editor", QKeySequence("N"), this, [this] { tabs->setCurrentWidget(editor); });
    vw->addAction("Loops", QKeySequence("V"), this, [this] { tabs->setCurrentWidget(loopBrowser); });
    vw->addAction("MIDI Controller…", QKeySequence("Ctrl+M"), this, &MainWindow::showController);
    vw->addSeparator();
    typingAct = vw->addAction("Musical Typing (play with the computer keyboard)");
    typingAct->setCheckable(true); typingAct->setChecked(true);

    QMenu* hp = menuBar()->addMenu("&Help");
    hp->addAction("Quick Guide", this, [this] {
        QMessageBox::information(this, "Quick Guide",
            "<b>Play</b>: computer keys A S D F G H J K L are white keys, W E T Y U O P black keys, Z / X change octave. "
            "USB/MIDI keyboards are connected automatically.<br><br>"
            "<b>Sounds</b>: pick a patch in the Sound Library to change the selected track's instrument. Tweak it under Controls and add effects there.<br><br>"
            "<b>Record</b>: select a track and press R. Instrument tracks record what you play; audio tracks record the system input.<br><br>"
            "<b>Arrange</b>: double-click an empty lane to create a region, drag to move, drag the lower-right edge to resize and the upper-right edge to loop. "
            "Drag audio files in from your file manager.<br><br>"
            "<b>Edit notes</b>: double-click a region. Click to add, drag to move, right-click to delete, Shift-drag to select, arrow keys to nudge.<br><br>"
            "<b>Loops</b>: the Loops tab has ready-made editable patterns.<br><br>"
            "<b>Share</b>: File → Export Song to Audio File writes WAV, FLAC or OGG.");
    });
    hp->addAction("About", this, [this] {
        QMessageBox::about(this, "About Tonewright Studio",
            "<b>Tonewright Studio 0.1</b><br>A music studio for Linux: software instruments, effects, MIDI and audio recording.<br><br>"
            "All instruments and effects are synthesized in real time; no samples are bundled.");
    });
}

void MainWindow::updateTitle() {
    QString name = st->filePath.isEmpty() ? "Untitled" : QFileInfo(st->filePath).completeBaseName();
    setWindowTitle(name + (st->dirty ? " •" : "") + " — Tonewright Studio");
}

void MainWindow::syncTransport() {
    const Project& pr = st->eng.proj;
    playBtn->setChecked(st->eng.playing.load());
    recBtn->setChecked(st->eng.recording.load());
    loopBtn->setChecked(pr.loopOn);
    metroBtn->setChecked(pr.metronome);
    { QSignalBlocker b(tempoBox); tempoBox->setValue(pr.tempo); }
    { QSignalBlocker b(masterSlider); masterSlider->setValue((int)std::lround(pr.masterVol * 100)); }
    undoAct->setEnabled(st->canUndo()); redoAct->setEnabled(st->canRedo());
    updateTitle();
}

void MainWindow::tick() {
    double b = st->eng.posBeats();
    const Project& pr = st->eng.proj;
    int bar = (int)(b / pr.beatsPerBar), beat = (int)b % pr.beatsPerBar, tk = (int)((b - std::floor(b)) * 100);
    double sec = b * 60.0 / pr.tempo;
    posLbl->setText(QString("%1 . %2 . %3   %4:%5")
        .arg(bar + 1, 3, 10, QChar('0')).arg(beat + 1).arg(tk, 2, 10, QChar('0'))
        .arg((int)sec / 60).arg(QString::number(std::fmod(sec, 60.0), 'f', 1).rightJustified(4, '0')));
    arrange->setPlayhead(b);
    editor->roll->setPlayhead(b);
    headers->updateMeters();
    auto* mm = static_cast<MeterWidget*>(masterMeter);
    float l = st->eng.masterPeakL.exchange(0), r = st->eng.masterPeakR.exchange(0);
    float nl = std::max(l, mm->l * 0.85f), nr = std::max(r, mm->r * 0.85f);
    if (nl > 0.0005f || mm->l > 0.0005f || nr > 0.0005f) { mm->l = nl; mm->r = nr; mm->update(); }
    if (playBtn->isChecked() != st->eng.playing.load()) syncTransport();
    if (++statusTick % 30 == 0)  // keyboards can be plugged in at any time
        statusLbl->setText(QString::fromStdString(st->eng.audioStatus) + "   ·   " + QString::fromStdString(st->eng.midiSummary()));
    // stop at the end of the song when not recording or cycling
    if (st->eng.playing.load() && !st->eng.recording.load() && !pr.loopOn) {
        double end = st->eng.songEnd();
        if (end > 0 && b > end + 8) { st->stop(); st->eng.seek(0); }
    }
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::WindowDeactivate && o == this) keyboard->releaseAll();
    if (e->type() != QEvent::KeyPress && e->type() != QEvent::KeyRelease) return false;
    auto* ke = static_cast<QKeyEvent*>(e);
    bool press = e->type() == QEvent::KeyPress;
    if (!typingAct->isChecked() || QApplication::activeModalWidget() || QApplication::activePopupWidget() || !isActiveWindow()) return false;
    if (ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    QWidget* fw = QApplication::focusWidget();
    if (qobject_cast<QLineEdit*>(fw) || qobject_cast<QAbstractSpinBox*>(fw) || (qobject_cast<QComboBox*>(fw) && static_cast<QComboBox*>(fw)->isEditable())) return false;
    if (ke->isAutoRepeat()) {
        static const QString keys = "AWSEDFTGYHUJKOLP;ZX";
        return ke->key() < 0x100 && keys.contains(QChar(ke->key()));
    }
    return keyboard->handleKey(ke->key(), press);
}

void MainWindow::addTrackKind(int kind) {
    if (kind == 2) st->addTrack(Track::Audio, QString());
    else st->addTrack(Track::Midi, kind == 1 ? "Studio Kit" : "Grand Piano");
    st->selClipTrack = st->selClip = -1;
    st->commit(true);
    emit st->selectionChanged();
    if (kind == 2 && !st->eng.hasInput) statusBar()->showMessage("No audio input device found: you can still drag audio files onto this track.", 8000);
}

bool MainWindow::openPath(const QString& path) {
    QString err;
    if (!st->load(path, &err)) { QMessageBox::warning(this, "Open Project", "Could not open " + path + ":\n" + err); return false; }
    return true;
}

bool MainWindow::saveProject(bool as) {
    QString path = st->filePath;
    if (as || path.isEmpty()) {
        path = QFileDialog::getSaveFileName(this, "Save Project", QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/Untitled.twproj",
                                            "Tonewright projects (*.twproj)");
        if (path.isEmpty()) return false;
        if (!path.endsWith(".twproj")) path += ".twproj";
    }
    QString err;
    if (!st->save(path, &err)) { QMessageBox::warning(this, "Save Project", "Could not save:\n" + err); return false; }
    updateTitle();
    statusBar()->showMessage("Saved " + path, 4000);
    return true;
}

bool MainWindow::maybeSave() {
    if (!st->dirty) return true;
    auto r = QMessageBox::question(this, "Unsaved Changes", "Save changes to this project first?",
                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel) return false;
    if (r == QMessageBox::Save) return saveProject(false);
    return true;
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (maybeSave()) { st->eng.stop(); e->accept(); } else e->ignore();
}

void MainWindow::exportMix() {
    if (st->eng.songEnd() <= 0) { QMessageBox::information(this, "Export", "There is nothing to export yet."); return; }
    QString base = st->filePath.isEmpty() ? "Untitled" : QFileInfo(st->filePath).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, "Export Song", QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/" + base + ".wav",
                                                "WAV (*.wav);;FLAC (*.flac);;Ogg Vorbis (*.ogg)");
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += ".wav";
    st->stop();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::string err;
    bool ok = st->eng.exportMix(path.toStdString(), &err);
    QApplication::restoreOverrideCursor();
    if (ok) statusBar()->showMessage("Exported " + path, 8000);
    else QMessageBox::warning(this, "Export", "Export failed:\n" + QString::fromStdString(err));
}

void MainWindow::showController() {
    if (!controllerDlg) controllerDlg = new ControllerDialog(st, this);
    controllerDlg->show();
    controllerDlg->raise();
    controllerDlg->activateWindow();
}

void MainWindow::importAudio() {
    QStringList files = QFileDialog::getOpenFileNames(this, "Import Audio", QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
                                                      "Audio files (*.wav *.flac *.ogg *.oga *.mp3 *.aiff *.aif *.opus)");
    for (const QString& f : files) {
        QString err;
        int ti = st->curTrack() && st->curTrack()->type == Track::Audio ? st->selTrack() : -1;
        if (!st->importAudio(f, ti, std::floor(st->eng.posBeats()), &err))
            QMessageBox::warning(this, "Import Audio", "Could not import " + f + ":\n" + err);
    }
}
