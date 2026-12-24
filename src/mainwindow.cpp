#include "ui.h"
#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QCheckBox>
#include <QDir>
#include <QUrl>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QClipboard>
#include <QInputDialog>
#include <QListWidget>
#include <QPushButton>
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
    MeterWidget() { setFixedSize(90, 16); }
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
// A menu entry with a shortcut. (QMenu::addAction can do this only from Qt 6.3 on.)
template <class Receiver, class Slot> QAction* addShortcut(QMenu* m, const QString& text, const QKeySequence& key, Receiver* r, Slot slot) {
    QAction* a = m->addAction(text);
    a->setShortcut(key);
    QObject::connect(a, &QAction::triggered, r, slot);
    return a;
}
}  // namespace

MainWindow::MainWindow(Studio* s) : st(s) {
    setAcceptDrops(true);
    resize(1480, 900);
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
    mixer = new MixerPanel(st);
    tabs->addTab(mixer, "Mixer");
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
    auto* bar = new QWidget; bar->setFixedHeight(52); bar->setObjectName("transport"); bar->setStyleSheet("QWidget#transport{background:#1f2229;} QWidget#transport QToolButton{padding:5px 2px;}");  // must fit a 1366 pixel wide screen
    auto* h = new QHBoxLayout(bar); h->setContentsMargins(10, 6, 12, 6); h->setSpacing(6);
    auto mk = [&](const QString& ic, const QString& tip, bool checkable) {
        auto* b = new QToolButton; b->setIcon(theme::icon(ic)); b->setIconSize(QSize(20, 20)); b->setFixedSize(34, 36);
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
    auto* logo = new QToolButton; logo->setIcon(QApplication::windowIcon()); logo->setIconSize(QSize(32, 32)); logo->setFixedSize(38, 38);
    logo->setFocusPolicy(Qt::NoFocus); logo->setToolTip("About Tonewright Studio"); logo->setStyleSheet("QToolButton{border:none;background:transparent;padding:0;}");
    connect(logo, &QToolButton::clicked, this, &MainWindow::about);
    h->addWidget(logo); h->addWidget(libBtn); h->addWidget(keyBtn); h->addWidget(midiBtn); h->addStretch(1);

    auto* rew = mk("rewind", "Go to start (Return)", false);
    playBtn = mk("play", "Play / Stop (Space)", true);
    recBtn = mk("record", "Record onto the selected track (R)", true); recBtn->setObjectName("rec");
    recBtn->setIcon(theme::icon("record", theme::record));
    loopBtn = mk("loop", "Cycle the loop region (C). Drag in the top strip of the ruler to set it.", true);
    metroBtn = mk("metro", "Metronome (M). Right-click for its speed, sound and practice mode.", true);
    metroBtn->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(metroBtn, &QToolButton::customContextMenuRequested, this, &MainWindow::showMetronome);
    connect(rew, &QToolButton::clicked, this, [this] { st->eng.seek(0); });
    connect(playBtn, &QToolButton::clicked, this, [this] { st->togglePlay(); });
    connect(recBtn, &QToolButton::clicked, this, [this] { st->toggleRecord(); });
    connect(loopBtn, &QToolButton::clicked, this, [this](bool on) { { auto lk = st->lock(); st->eng.proj.loopOn = on; } arrange->viewport()->update(); });
    connect(metroBtn, &QToolButton::clicked, this, [this](bool on) { st->eng.proj.metronome = on; });
    writeBtn = new QToolButton; writeBtn->setText("W"); writeBtn->setCheckable(true); writeBtn->setFixedSize(34, 36); writeBtn->setFocusPolicy(Qt::NoFocus);
    writeBtn->setToolTip("Write automation: while the song plays, every knob or fader you move is remembered");
    connect(writeBtn, &QToolButton::toggled, this, [this](bool on) { st->autoWrite = on; if (on) statusBar()->showMessage("Press play and move any knob or fader: the movement is written as automation.", 8000); });
    h->addWidget(rew); h->addWidget(playBtn); h->addWidget(recBtn); h->addWidget(loopBtn); h->addWidget(writeBtn);
    h->addSpacing(10);
    posLbl = new QLabel("001 . 1 . 00   0:00.0"); posLbl->setObjectName("lcd"); posLbl->setMinimumWidth(250); posLbl->setAlignment(Qt::AlignCenter);
    h->addWidget(posLbl);
    tempoBox = new TempoBox; tempoBox->setFixedHeight(34); tempoBox->setButtonSymbols(QAbstractSpinBox::NoButtons);
    tempoBox->setToolTip("Tempo: type a number or turn the mouse wheel");
    connect(tempoBox, &QDoubleSpinBox::valueChanged, this, [this](double bpm) { st->eng.setTempo(bpm); st->commit(); tempoBox->clearFocus(); });
    h->addWidget(tempoBox);
    auto* tapBtn = new QToolButton; tapBtn->setText("Tap"); tapBtn->setFixedHeight(34); tapBtn->setFocusPolicy(Qt::NoFocus);
    tapBtn->setToolTip("Click in time with the music to set the tempo (/)");
    connect(tapBtn, &QToolButton::pressed, st, &Studio::tapTempo);
    h->addWidget(tapBtn);
    sigBtn = new QToolButton; sigBtn->setText("4/4"); sigBtn->setFixedHeight(34); sigBtn->setFocusPolicy(Qt::NoFocus);
    sigBtn->setToolTip("Time signature. Right-click the ruler to change it in the middle of the song.");
    connect(sigBtn, &QToolButton::clicked, this, [this] { showTimeSigMenu(sigBtn); });
    countBtn = new QToolButton; countBtn->setText("1 2 3 4"); countBtn->setCheckable(true); countBtn->setFixedHeight(34); countBtn->setFocusPolicy(Qt::NoFocus);
    countBtn->setToolTip("Count in before recording (more under Transport)");
    connect(countBtn, &QToolButton::clicked, this, [this](bool on) { { auto lk = st->lock(); st->eng.proj.countIn = on ? 1 : 0; } syncTransport(); });
    h->addWidget(sigBtn); h->addWidget(metroBtn); h->addWidget(countBtn);
    h->addStretch(1);
    masterSlider = new QSlider(Qt::Horizontal); masterSlider->setRange(0, 100); masterSlider->setFixedWidth(80); masterSlider->setToolTip("Master volume"); masterSlider->setFocusPolicy(Qt::NoFocus);
    connect(masterSlider, &QSlider::valueChanged, this, [this](int x) { st->eng.proj.masterVol = x / 100.f; });
    connect(masterSlider, &QSlider::sliderReleased, this, [this] { st->commit(); });
    masterMeter = new MeterWidget;
    h->addWidget(masterSlider); h->addWidget(masterMeter);
    for (QToolButton* b : {libBtn, keyBtn, midiBtn, tapBtn, sigBtn, countBtn}) {
        b->ensurePolished();
        b->setFixedWidth(b->fontMetrics().horizontalAdvance(b == sigBtn ? "12/16" : b->text()) + 20);
    }
    return bar;
}

void MainWindow::buildMenus() {
    QMenu* f = menuBar()->addMenu("&File");
    addShortcut(f, "New Project", QKeySequence::New, this, [this] { if (maybeSave()) st->newProject(); });
    f->addAction("New from Demo Song", this, [this] { if (maybeSave()) st->newProject(true); });
    addShortcut(f, "Open…", QKeySequence::Open, this, [this] {
        if (!maybeSave()) return;
        QString p = QFileDialog::getOpenFileName(this, "Open Project", QStandardPaths::writableLocation(QStandardPaths::MusicLocation), "Projects and MIDI files (*.twproj *.mid *.midi);;Tonewright projects (*.twproj)");
        if (!p.isEmpty()) { st->hosts.disabled = false; openPath(p); }
    });
    f->addSeparator();
    addShortcut(f, "Save", QKeySequence::Save, this, [this] { saveProject(false); });
    addShortcut(f, "Save As…", QKeySequence::SaveAs, this, [this] { saveProject(true); });
    f->addSeparator();
    addShortcut(f, "Import Audio File…", QKeySequence("Ctrl+I"), this, &MainWindow::importAudio);
    addShortcut(f, "Import MIDI File…", QKeySequence("Ctrl+Shift+I"), this, [this] {
        QString p = QFileDialog::getOpenFileName(this, "Import MIDI File", QStandardPaths::writableLocation(QStandardPaths::MusicLocation), "MIDI files (*.mid *.midi *.rmi *.kar)");
        if (!p.isEmpty()) importMidiFile(p);
    });
    f->addSeparator();
    addShortcut(f, "Export Song to Audio File…", QKeySequence("Ctrl+E"), this, &MainWindow::exportMix);
    addShortcut(f, "Export Each Track as Its Own File…", QKeySequence("Ctrl+Shift+E"), this, &MainWindow::exportTracks);
    f->addAction("Export MIDI File…", this, [this] {
        QString base = st->filePath.isEmpty() ? "Untitled" : QFileInfo(st->filePath).completeBaseName(), err;
        QString p = QFileDialog::getSaveFileName(this, "Export MIDI File", QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/" + base + ".mid", "MIDI files (*.mid)");
        if (p.isEmpty()) return;
        if (QFileInfo(p).suffix().isEmpty()) p += ".mid";
        if (st->exportMidi(p, &err)) statusBar()->showMessage("Exported " + p, 8000);
        else QMessageBox::warning(this, "Export MIDI File", err);
    });
    f->addSeparator();
    addShortcut(f, "Quit", QKeySequence::Quit, this, &QWidget::close);

    QMenu* e = menuBar()->addMenu("&Edit");
    undoAct = addShortcut(e, "Undo", QKeySequence::Undo, this, [this] { st->undo(); });
    redoAct = addShortcut(e, "Redo", QKeySequence("Ctrl+Shift+Z"), this, [this] { st->redo(); });
    e->addSeparator();
    auto notes = [this] { return editor->roll->hasFocus(); };
    addShortcut(e, "Cut", QKeySequence::Cut, this, [this, notes] {
        if (notes()) { if (editor->roll->hasSelection()) { editor->roll->copyNotes(); editor->roll->deleteSelected(); } }
        else if (st->copyRegion()) arrange->deleteSelected();
    });
    addShortcut(e, "Copy", QKeySequence::Copy, this, [this, notes] { if (notes()) editor->roll->copyNotes(); else st->copyRegion(); });
    addShortcut(e, "Paste at Playhead", QKeySequence::Paste, this, [this, notes] {
        if (notes() && !st->copiedNotes.empty()) { editor->roll->pasteNotes(); return; }
        double at = st->eng.posBeats();
        if (st->eng.playing.load()) at = std::round(at / arrange->snapBeats()) * arrange->snapBeats();
        st->pasteRegion(at);
    });
    auto del = [this] { if (editor->roll->hasFocus() && editor->roll->hasSelection()) editor->roll->deleteSelected(); else arrange->deleteSelected(); };
    QAction* delAct = e->addAction("Delete", this, del);
    delAct->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    addShortcut(e, "Duplicate Region", QKeySequence("Ctrl+D"), this, [this] { arrange->duplicateSelected(); });
    addShortcut(e, "Split Region at Playhead", QKeySequence("Ctrl+T"), this, [this] { arrange->splitSelected(); });
    addShortcut(e, "Reverse Region", QKeySequence("Ctrl+Shift+R"), this, [this] { st->reverseRegion(); });
    addShortcut(e, "Region Gain and Fades…", QKeySequence("Ctrl+G"), this, [this] { arrange->gainDialog(); });
    addShortcut(e, "Crossfade Region with Neighbours", QKeySequence("Ctrl+Shift+F"), this, [this] { arrange->crossfadeSelected(); });
    addShortcut(e, "Select All Notes", QKeySequence::SelectAll, this, [this] { tabs->setCurrentWidget(editor); editor->roll->setFocus(); editor->roll->selectAll(); });
    addShortcut(e, "Quantize Notes", QKeySequence("Q"), this, [this] { editor->roll->quantize(); });

    QMenu* t = menuBar()->addMenu("&Track");
    addShortcut(t, "New Software Instrument Track", QKeySequence("Ctrl+Alt+S"), this, [this] { addTrackKind(0); });
    addShortcut(t, "New Drum Kit Track", QKeySequence("Ctrl+Alt+D"), this, [this] { addTrackKind(1); });
    addShortcut(t, "New Audio Track", QKeySequence("Ctrl+Alt+A"), this, [this] { addTrackKind(2); });
    addShortcut(t, "New Shared Effect", QKeySequence("Ctrl+Alt+E"), this, [this] { addTrackKind(3); });
    t->addSeparator();
    addShortcut(t, "Duplicate Selected Track", QKeySequence("Ctrl+Shift+D"), this, [this] { st->duplicateTrack(st->selTrack()); });
    addShortcut(t, "Delete Selected Track", QKeySequence("Ctrl+Backspace"), this, [this] { st->deleteTrack(st->selTrack()); });

    QMenu* tr = menuBar()->addMenu("T&ransport");
    addShortcut(tr, "Play / Stop", QKeySequence(Qt::Key_Space), this, [this] { st->togglePlay(); });
    addShortcut(tr, "Record", QKeySequence("R"), this, [this] { st->toggleRecord(); });
    addShortcut(tr, "Go to Start", QKeySequence(Qt::Key_Return), this, [this] { st->eng.seek(0); });
    addShortcut(tr, "Cycle On/Off", QKeySequence("C"), this, [this] { { auto lk = st->lock(); st->eng.proj.loopOn = !st->eng.proj.loopOn; } syncTransport(); arrange->viewport()->update(); });
    addShortcut(tr, "Metronome On/Off", QKeySequence("M"), this, [this] { st->eng.proj.metronome = !st->eng.proj.metronome; syncTransport(); });
    addShortcut(tr, "Metronome Settings…", QKeySequence("Ctrl+Shift+M"), this, &MainWindow::showMetronome);
    practiceAct = tr->addAction("Practice Click Without the Song");
    practiceAct->setCheckable(true);
    connect(practiceAct, &QAction::triggered, this, [this](bool on) { st->eng.setPractice(on); emit st->transportChanged(); });
    addShortcut(tr, "Tap Tempo", QKeySequence("/"), st, [this] { st->tapTempo(); })->setAutoRepeat(false);
    tr->addSeparator();
    auto choices = [&](const QString& title, const QStringList& names, QList<QAction*>& acts, auto set) {
        QMenu* m = tr->addMenu(title);
        auto* g = new QActionGroup(m);
        for (int i = 0; i < names.size(); i++) {
            QAction* a = m->addAction(names[i], this, [this, set, i] { { auto lk = st->lock(); set(st->eng.proj, i); } syncTransport(); });
            a->setCheckable(true); g->addAction(a); acts << a;
        }
    };
    choices("Count-in Before Recording", {"Off", "1 bar", "2 bars"}, countActs, [](Project& p, int i) { p.countIn = i; });
    choices("Recording in a Cycle", {"New take each time round (drums: add to the pattern)", "New take each time round, drums too", "Always add to what is there"},
            takeActs, [](Project& p, int i) { p.cycleTakes = i; });

    punchAct = addShortcut(tr, "Punch: Record Only Inside the Cycle Range", QKeySequence("Ctrl+Shift+P"), this, [this] {
        { auto lk = st->lock(); st->eng.proj.punch = !st->eng.proj.punch; }
        st->commit(); syncTransport(); arrange->viewport()->update();
        if (st->eng.proj.punch) statusBar()->showMessage("Drag in the top strip of the ruler to choose the part to record again. The song starts a little earlier.", 9000);
    });
    punchAct->setCheckable(true);
    tr->addSeparator();
    addShortcut(tr, "Add Marker at Playhead", QKeySequence("Shift+M"), this, [this] { st->addMarker(st->eng.posBeats(), QString()); });
    addShortcut(tr, "Go to Next Marker", QKeySequence("."), this, [this] { st->toMarker(1); });
    addShortcut(tr, "Go to Previous Marker", QKeySequence(","), this, [this] { st->toMarker(-1); });

    QMenu* vw = menuBar()->addMenu("&View");
    addShortcut(vw, "Controls", QKeySequence("B"), this, [this] { tabs->setCurrentWidget(plugins); });
    addShortcut(vw, "Editor", QKeySequence("N"), this, [this] { tabs->setCurrentWidget(editor); });
    addShortcut(vw, "Loops", QKeySequence("V"), this, [this] { tabs->setCurrentWidget(loopBrowser); });
    addShortcut(vw, "Mixer", QKeySequence("Ctrl+Alt+M"), this, [this] { tabs->setCurrentWidget(mixer); });
    addShortcut(vw, "MIDI Controller…", QKeySequence("Ctrl+M"), this, &MainWindow::showController);
    QMenu* in = vw->addMenu("MIDI Inputs");
    auto fill = [this, in] {
        in->clear();
        auto sources = st->eng.midiSources();
        for (const Engine::MidiSource& s : sources) {
            QString name = QString::fromStdString(s.name);
            QAction* a = in->addAction(QString(name).replace("&", "&&") + (s.keyboard ? "" : "  (software)"));
            a->setCheckable(true); a->setChecked(s.on);
            connect(a, &QAction::toggled, this, [this, name](bool on) { st->setMidiSource(name, on); });
        }
        if (sources.empty()) in->addAction("Nothing that sends MIDI is connected")->setEnabled(false);
    };
    connect(in, &QMenu::aboutToShow, this, fill);
    fill();
    QMenu* tm = vw->addMenu("Keyboard Touch");
    auto* tg = new QActionGroup(tm);
    const QStringList touches{"Light (soft playing is louder)", "As Played", "Always Full Loudness"};  // in the order of Engine::Touch
    for (int i = 0; i < touches.size(); i++) {
        QAction* a = tm->addAction(touches[i], this, [this, i] { st->setKeyTouch(i); });
        a->setCheckable(true); a->setChecked(i == st->eng.keyTouch.load()); tg->addAction(a);
    }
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
            "<b>Share</b>: File → Export Song to Audio File writes WAV, FLAC or OGG. You can also export each track as its own file, or a MIDI file.<br><br>"
            "<b>Safe</b>: unsaved work is kept every few seconds. After a crash the app offers to bring it back.");
    });
    hp->addAction("Let an AI Assistant Review Your Songs…", this, &MainWindow::reviewDialog);
    hp->addAction("About", this, &MainWindow::about);
}

// Files dropped anywhere but on the timeline: projects open, samples go to the sampler or to a new track at the playhead.
static QString droppedProject(const QMimeData* md) {
    for (const QUrl& u : md->urls()) if (u.isLocalFile() && u.toLocalFile().endsWith(".twproj", Qt::CaseInsensitive)) return u.toLocalFile();
    return QString();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (!droppedProject(e->mimeData()).isEmpty() || !droppedAudio(e->mimeData()).isEmpty()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    QString project = droppedProject(e->mimeData());
    QStringList files = droppedAudio(e->mimeData());
    bool onControls = plugins->isVisible() && plugins->rect().contains(plugins->mapFrom(this, e->position().toPoint()));
    e->acceptProposedAction();
    QTimer::singleShot(0, this, [this, project, files, onControls] {
        if (!project.isEmpty()) { if (maybeSave()) openPath(project); return; }
        QString err;
        double beat = std::floor(st->eng.posBeats());
        for (const QString& f : files) {
            QString kind = QFileInfo(f).suffix().toLower();
            if (kind == "mid" || kind == "midi") { importMidiFile(f); continue; }
            bool ok;
            if (onControls) {  // play it from the keyboard
                Track* t = st->curTrack();
                if (!t || !t->inst || t->inst->type != "sampler" || files.size() > 1) st->selectTrack(st->addTrack(Track::Midi, "Sampler", QFileInfo(f).completeBaseName()));
                ok = st->loadSample(st->selTrack(), f, &err);
                if (ok) statusBar()->showMessage("Play “" + QFileInfo(f).completeBaseName() + "” with the keyboard.", 8000);
            } else ok = st->importAudio(f, -1, beat, &err);
            if (!ok) QMessageBox::warning(this, "Import Audio", "Could not import " + f + ":\n" + err);
        }
    });
}

void MainWindow::reviewDialog() {
    QString folder = st->filePath.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::MusicLocation) : QFileInfo(st->filePath).absolutePath();
    QString quoted = folder; quoted.replace("'", "'\\''");
    QString program = qEnvironmentVariable("APPIMAGE", QCoreApplication::applicationFilePath());
    if (program == "/usr/bin/tonewright") program = "tonewright";
    if (qEnvironmentVariableIsSet("FLATPAK_ID")) program = "flatpak run io.github.el0dlo.tonewright"; else if (program.contains(' ')) program = "'" + program + "'";
    QString command = program + " --mcp '" + quoted + "'";
    QDialog d(this);
    d.setWindowTitle("Let an AI Assistant Review Your Songs");
    auto* v = new QVBoxLayout(&d);
    auto* text = new QLabel("AI assistants that support MCP can read your songs and tell you about the arrangement, the notes and the mix.<br><br>"
        "They can <b>only read</b>: nothing in your songs can be changed. They see the saved songs in the folder below, and what they read is sent to the assistant's provider.<br><br>"
        "Add this command to your assistant as an MCP server:");
    text->setWordWrap(true);
    auto* line = new QLineEdit(command); line->setReadOnly(true); line->setMinimumWidth(520); line->setCursorPosition(0);
    auto* row = new QHBoxLayout; auto* copy = new QPushButton("Copy"); auto* close = new QPushButton("Close"); close->setDefault(true);
    row->addWidget(copy); row->addStretch(); row->addWidget(close);
    v->addWidget(text); v->addWidget(line); v->addLayout(row);
    connect(copy, &QPushButton::clicked, &d, [command, copy] { QApplication::clipboard()->setText(command); copy->setText("Copied"); });
    connect(close, &QPushButton::clicked, &d, &QDialog::accept);
    d.exec();
}

void MainWindow::about() {
    QMessageBox::about(this, "About Tonewright Studio",
        "<b>Tonewright Studio " TONEWRIGHT_VERSION "</b><br>A music studio for Linux: software instruments, effects, MIDI and audio recording.<br><br>"
        "The built-in instruments make their sound in real time; no samples are bundled. Plugins in the CLAP, VST3 and LV2 formats can be added.");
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
    metroBtn->setChecked(pr.metronome); practiceAct->setChecked(st->eng.practising());
    punchAct->setChecked(pr.punch);
    countBtn->setChecked(pr.countIn > 0);
    for (int i = 0; i < countActs.size(); i++) countActs[i]->setChecked(i == pr.countIn);
    for (int i = 0; i < takeActs.size(); i++) takeActs[i]->setChecked(i == pr.cycleTakes);
    { QSignalBlocker b(tempoBox); tempoBox->setValue(pr.tempo); }
    { QSignalBlocker b(masterSlider); masterSlider->setValue((int)std::lround(pr.masterVol * 100)); }
    undoAct->setEnabled(st->canUndo()); redoAct->setEnabled(st->canRedo());
    updateTitle();
}

void MainWindow::tick() {
    double b = st->eng.posBeats();
    const Project& pr = st->eng.proj;
    int bar = pr.barAt(b);
    double inBar = std::max(0.0, b - pr.barStart(bar)) * pr.sigAt(b).den / 4;
    int beat = (int)inBar, tk = (int)((inBar - beat) * 100);
    double sec = b * 60.0 / pr.tempo;
    const TimeSig& sig = pr.sigAt(b);
    QString meter = QString("%1/%2").arg(sig.num).arg(sig.den);
    if (sigBtn->text() != meter) sigBtn->setText(meter);
    if (int count = st->eng.countInBeat()) posLbl->setText(QString("Count-in   %1").arg(count));
    else if (st->eng.practising() && !st->eng.playing.load()) posLbl->setText(QString("Practice   %1 BPM").arg(st->eng.practiceTempo(), 0, 'g', 5));
    else posLbl->setText(QString("%1 . %2 . %3   %4:%5")
        .arg(bar + 1, 3, 10, QChar('0')).arg(beat + 1).arg(tk, 2, 10, QChar('0'))
        .arg((int)sec / 60).arg(QString::number(std::fmod(sec, 60.0), 'f', 1).rightJustified(4, '0')));
    arrange->setPlayhead(b);
    editor->roll->setPlayhead(b);
    st->idleHosts();
    st->writeAutomation();
    headers->updateMeters();
    auto* mm = static_cast<MeterWidget*>(masterMeter);
    float l = st->eng.masterPeakL.exchange(0), r = st->eng.masterPeakR.exchange(0);
    float nl = std::max(l, mm->l * 0.85f), nr = std::max(r, mm->r * 0.85f);
    mixer->tick(l, r);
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
    // letting go always counts, whatever else is held or has the focus by now; the note would never end otherwise
    if (!press && !ke->isAutoRepeat() && keyboard->letGo(ke->key(), ke->nativeScanCode())) return true;
    if (!typingAct->isChecked() || QApplication::activeModalWidget() || QApplication::activePopupWidget() || !isActiveWindow()) return false;
    if (ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    QWidget* fw = QApplication::focusWidget();
    if (qobject_cast<QLineEdit*>(fw) || qobject_cast<QAbstractSpinBox*>(fw) || (qobject_cast<QComboBox*>(fw) && static_cast<QComboBox*>(fw)->isEditable())) return false;
    if (ke->isAutoRepeat()) {
        static const QString keys = "AWSEDFTGYHUJKOLP;ZX";
        return ke->key() < 0x100 && keys.contains(QChar(ke->key()));
    }
    return keyboard->handleKey(ke->key(), press, ke->nativeScanCode());
}

void MainWindow::addTrackKind(int kind) {
    if (kind == 3) {
        int i = st->addBus("reverb");
        st->selClipTrack = st->selClip = -1;
        st->selectTrack(i);
        tabs->setCurrentWidget(mixer);
        statusBar()->showMessage("Turn up a track's send knob in the mixer to feed the shared effect.", 9000);
        return;
    }
    if (kind == 2) st->addTrack(Track::Audio, QString());
    else st->addTrack(Track::Midi, kind == 1 ? "Studio Kit" : "Grand Piano");
    st->selClipTrack = st->selClip = -1;
    st->commit(true);
    emit st->selectionChanged();
    if (kind == 2 && !st->eng.hasInput) statusBar()->showMessage("No audio input device found: you can still drag audio files onto this track.", 8000);
}

bool MainWindow::openPath(const QString& path) {
    QString kind = QFileInfo(path).suffix().toLower();
    if (kind == "mid" || kind == "midi" || kind == "rmi" || kind == "kar") {
        st->newProject();
        QString err;
        if (!st->importMidi(path, &err)) { QMessageBox::warning(this, "Open MIDI File", "Could not open " + path + ":\n" + err); return false; }
        return true;
    }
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
    st->endAutosave();  // discarded on purpose
    return true;
}

void MainWindow::enableAutosave() {
    auto* t = new QTimer(this);
    connect(t, &QTimer::timeout, st, &Studio::autosave);
    t->start(10000);
}

void MainWindow::offerRecovery() {
    QList<Studio::Recovery> found = Studio::recoverable();
    if (found.isEmpty()) return;
    QDialog d(this);
    d.setWindowTitle("Recover Unsaved Work");
    auto* v = new QVBoxLayout(&d);
    auto* l = new QLabel("Tonewright Studio did not close properly last time.\nThis unsaved work was kept:");
    auto* list = new QListWidget;
    for (const Studio::Recovery& r : found) list->addItem(r.name + "   ·   " + r.when.toString("ddd d MMM, hh:mm"));
    list->setCurrentRow(0); list->setMinimumSize(420, 120);
    auto* row = new QHBoxLayout;
    auto* del = new QPushButton("Delete"); auto* later = new QPushButton("Not Now"); auto* ok = new QPushButton("Recover");
    ok->setDefault(true);
    row->addWidget(del); row->addStretch(); row->addWidget(later); row->addWidget(ok);
    auto* plain = new QCheckBox("Open it without outside plugins (their settings are kept)");
    plain->setToolTip("Try this if a plugin caused the crash");
    v->addWidget(l); v->addWidget(list); v->addWidget(plain); v->addLayout(row);
    auto check = [&] { int i = list->currentRow(); QFile f(i >= 0 && i < found.size() ? found[i].file : QString()); plain->setVisible(f.open(QIODevice::ReadOnly) && f.readAll().contains("\"type\":\"outside\"")); };
    connect(list, &QListWidget::currentRowChanged, &d, check);
    check();
    connect(later, &QPushButton::clicked, &d, &QDialog::reject);
    connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
    connect(list, &QListWidget::itemDoubleClicked, &d, &QDialog::accept);
    connect(del, &QPushButton::clicked, &d, [&] {
        int i = list->currentRow();
        if (i < 0 || QMessageBox::question(&d, "Delete", "Delete the unsaved work on “" + found[i].name + "”? This cannot be undone.") != QMessageBox::Yes) return;
        Studio::discard(found[i]);
        found.removeAt(i); delete list->takeItem(i);
        if (found.isEmpty()) d.reject();
    });
    if (d.exec() != QDialog::Accepted || list->currentRow() < 0) return;
    if (!maybeSave()) return;
    QString err;
    st->hosts.disabled = !plain->isHidden() && plain->isChecked();
    if (!st->recover(found[list->currentRow()], &err)) { QMessageBox::warning(this, "Recover", "Could not recover the project:\n" + err); return; }
    statusBar()->showMessage(st->filePath.isEmpty() ? "Recovered. Save the project to keep it." : "Recovered. Saving will replace " + st->filePath, 12000);
}

void MainWindow::showMetronome() {
    if (!metroDlg) metroDlg = new MetronomeDialog(st, this);
    metroDlg->refresh(); metroDlg->show(); metroDlg->raise(); metroDlg->activateWindow();
}

void MainWindow::importMidiFile(const QString& path) {
    QString err;
    if (!st->importMidi(path, &err)) QMessageBox::warning(this, "Import MIDI File", "Could not import " + path + ":\n" + err);
}

void MainWindow::showTimeSigMenu(QWidget* at) {
    QMenu m(this);
    const TimeSig now = st->eng.proj.sigAt(0);
    static const int common[][2] = {{4, 4}, {3, 4}, {2, 4}, {5, 4}, {6, 4}, {7, 4}, {6, 8}, {7, 8}, {9, 8}, {12, 8}};
    for (auto& c : common) {
        QAction* a = m.addAction(QString("%1/%2").arg(c[0]).arg(c[1]));
        a->setCheckable(true); a->setChecked(c[0] == now.num && c[1] == now.den); a->setData(QSize(c[0], c[1]));
    }
    m.addSeparator();
    QAction* other = m.addAction("Other…");
    QAction* a = m.exec(at->mapToGlobal(QPoint(0, at->height())));
    if (!a) return;
    QSize s = a->data().toSize();
    if (a == other) {
        bool ok = false;
        QString t = QInputDialog::getText(this, "Time Signature", "Beats per bar / note value, for example 11/8:", QLineEdit::Normal, sigBtn->text(), &ok);
        if (!ok) return;
        if (!Studio::parseTimeSig(t, s)) { QMessageBox::information(this, "Time Signature", "Enter 1 to 32 beats, then 1, 2, 4, 8, 16 or 32. For example 11/8."); return; }
    }
    st->setTimeSig(0, s.width(), s.height());
}

void MainWindow::exportTracks() {
    if (st->eng.songEnd() <= 0) { QMessageBox::information(this, "Export Tracks", "There is nothing to export yet."); return; }
    QStringList kinds{"WAV (32-bit, best for other programs)", "FLAC (smaller, no loss)", "Ogg Vorbis (smallest)"};
    bool ok = false;
    QString kind = QInputDialog::getItem(this, "Export Each Track as Its Own File", "Every file starts at the beginning of the song, so they line up in any program.\nFormat:", kinds, 0, false, &ok);
    if (!ok) return;
    QString dir = QFileDialog::getExistingDirectory(this, "Choose Where to Put the Folder", QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
    if (dir.isEmpty()) return;
    QString base = dir + "/" + (st->filePath.isEmpty() ? "Untitled" : QFileInfo(st->filePath).completeBaseName()) + " tracks", folder = base;
    for (int i = 2; QFileInfo::exists(folder); i++) folder = base + QString(" %1").arg(i);  // never writes over an earlier export
    if (!QDir().mkpath(folder)) { QMessageBox::warning(this, "Export Tracks", "Could not create the folder " + folder); return; }
    st->stop();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::string err;
    std::vector<std::string> files;
    st->finishShaping();
    bool done = st->eng.exportStems(folder.toStdString(), kind.startsWith("WAV") ? "wav" : (kind.startsWith("FLAC") ? "flac" : "ogg"), &files, &err);
    QApplication::restoreOverrideCursor();
    if (done) statusBar()->showMessage(QString("Exported %1 files to %2").arg(files.size()).arg(folder), 10000);
    else QMessageBox::warning(this, "Export Tracks", "Export failed:\n" + QString::fromStdString(err));
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (maybeSave()) { st->eng.stop(); st->endAutosave(); e->accept(); } else e->ignore();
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
    st->finishShaping();
    bool ok = st->eng.exportMix(path.toStdString(), &err);
    QApplication::restoreOverrideCursor();
    if (ok) statusBar()->showMessage(QString("Exported %1   ·   loudness %2 LUFS, true peak %3 dB").arg(path).arg(st->eng.exportLufs, 0, 'f', 1).arg(st->eng.exportPeak, 0, 'f', 1), 15000);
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
