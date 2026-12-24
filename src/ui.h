// All UI classes.
#pragma once
#include "studio.h"
#include <QStringList>
#include <QToolButton>
#include <QDoubleSpinBox>
#include <QAbstractScrollArea>
#include <QColor>
#include <QDialog>
#include <QFrame>
#include <QIcon>
#include <QMainWindow>
#include <QSet>
#include <QWidget>

class QLineEdit; class QLabel; class QSlider; class QToolButton; class QScrollArea; class QVBoxLayout; class QHBoxLayout;
class QFrame; class QFormLayout; class QCheckBox; class QPushButton; class QTreeWidget; class QListWidget; class QComboBox; class QDoubleSpinBox; class QTabWidget; class QMimeData; class QTimer;

namespace theme {
const QColor bg("#16181d"), panel("#1f2229"), panel2("#272b34"), line("#343946"), text("#e6e8ee"),
    dim("#8b93a5"), accent("#f5a524"), record("#ef4444"), lane("#1b1e25"), laneAlt("#1e2129");
QColor trackColor(int i);
QIcon icon(const QString& kind, const QColor& c = text, int size = 22);
QString styleSheet();
}

// Rotary control bound to a plugin parameter (or a plain float).
class Knob : public QWidget {
    Q_OBJECT
public:
    Knob(Param* p, QWidget* parent = nullptr);
    Knob(const QString& label, float* value, float mn, float mx, float def, QWidget* parent = nullptr);
    QSize sizeHint() const override { return compact ? QSize(30, 30) : QSize(70, 84); }
    bool compact = false;
signals:
    void automate();  // chosen from the right-click menu
    void changed();
    void released();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
private:
    Param* param = nullptr;
    QString label; float* val = nullptr; float mn = 0, mx = 1, def = 0;
    bool isLog = false, isInt = false;
    QString unit;
    QPoint last; bool dragging = false;
    float norm() const;
    void setNorm(float t);
    QString valueText() const;
};

class TrackHeader : public QWidget {
    Q_OBJECT
public:
    TrackHeader(Studio* st, int index, QWidget* parent = nullptr);
    void refreshState();
    void updateMeter();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
private:
    Studio* st; int idx;
    void automationMenu();
    QLabel* nameLbl; QLabel* subLbl; QToolButton* muteBtn; QToolButton* soloBtn; QToolButton* autoBtn; QSlider* vol; Knob* pan;
    float mL = 0, mR = 0;
    void rename();
};

class HeaderColumn : public QWidget {
    Q_OBJECT
public:
    HeaderColumn(Studio* st, QWidget* parent = nullptr);
    void rebuild();
    void refreshStates();
    void setScroll(int y);
    void updateMeters();
    void refreshSelection();
signals:
    void addTrackRequested(int kind);  // 0 instrument, 1 drums, 2 audio, 3 shared effect
private:
    Studio* st; QScrollArea* area; QWidget* inner; QVBoxLayout* lay;
    QList<TrackHeader*> headers;
};

QStringList droppedAudio(const QMimeData* md);  // audio and MIDI files among what is being dragged
class ArrangeView : public QAbstractScrollArea {
    Q_OBJECT
public:
    static constexpr int RULER = 44, TRACKH = 72;
    int beatToX(double b) const;
    explicit ArrangeView(Studio* st, QWidget* parent = nullptr);
    void refresh();
    void setPlayhead(double beats);
    double snapBeats() const;
    void deleteSelected();
    void duplicateSelected();
    void splitSelected();
    void gainDialog();
    void crossfadeSelected();
    double timelineEnd() const;  // beats; 64 bars at first, then 10 seconds more whenever the song reaches the end
signals:
    void openEditor();
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dragMoveEvent(QDragMoveEvent*) override;
    void dragLeaveEvent(QDragLeaveEvent*) override;
    void dropEvent(QDropEvent*) override;
private:
    // files being dragged over the timeline
    struct Incoming { QString name; double seconds; bool midi; };
    std::vector<Incoming> incoming;
    QPoint dragAt; QTimer* edgeTimer = nullptr;
    double hover = 0, shownEnd = 0;  // beats: where the files would end; how long the timeline is drawn
    double dropBeat() const;
    void hoverChanged();
    void endHover();
    void paintIncoming(QPainter& p);

    Studio* st;
    double ppb = 22, playhead = 0;
    enum Drag { None, Move, Resize, LoopExt, Seek, LoopRegion, Stretch, Point, FadeIn, FadeOut, Mark } drag = None;
    int laneTrack = -1, lanePoint = -1;  // automation point being dragged
    double origStretch = 1;
    AutoLane* laneShown(int t) const;
    QPointF lanePos(int t, const AutoPoint& p) const;
    float laneValue(int t, int y) const;
    int pointAt(int t, const QPoint& p) const;
    void paintLane(QPainter& p, int t);
    QRect takeBadge(int t, const Clip& c) const;
    void takeMenu(const QPoint& at);
    void stretchDialog();
    QRect fadeHandle(int t, const Clip& c, bool out) const;
    int markerAt(const QPoint& p) const;  // in the ruler, -1 = none
    int markDrag = -1;
    QPoint pressPos; double pressBeat = 0, origStart = 0, origLen = 0; bool moved = false;
    double xToBeat(int x) const;
    int trackAt(int y) const;
    bool hitClip(const QPoint& p, int& t, int& c, int& zone) const;
    void updateBars();
    void rulerMenu(const QPoint& at, double beat);
    QRect clipRect(int t, const Clip& c) const;
};

class PianoRoll : public QAbstractScrollArea {
    Q_OBJECT
public:
    static constexpr int KEYW = 68, ROWH = 14, TOPH = 20;
    explicit PianoRoll(Studio* st, QWidget* parent = nullptr);
    double snap = 0.25;
    float newVel = 0.8f;
    void setPlayhead(double beats);
    void clipChanged();
    void deleteSelected();
    void selectAll();
    void quantize();
    // These work on the selected notes, or all of them.
    void swing(double share);    // where the second of two grid steps starts, 0.5 = straight
    void humanize();
    void legato();
    void changeSpeed(double times);  // 2 = twice as fast
    void fitScale();
    void copyNotes();
    void pasteNotes();           // at the playhead
    static const QStringList& scales();
    static bool inScale(int pitch, int root, int scale);
    void setSelectedVelocity(float v);
    bool hasSelection();
signals:
    void selectionInfo(int count, float vel);
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
private:
    Studio* st;
    double ppb = 64, playhead = -1, lastLen = 0.5;
    enum Drag { None, Move, Resize, Band, Erase, Keys } drag = None;
    QPoint pressPos; QRect band; double pressBeat = 0; int pressPitch = 0, soundingPitch = -1;
    std::vector<Note> orig; bool moved = false;
    void fitRegion(Clip* c);  // makes it long enough for its notes; caller holds the lock
    template <class F> void change(F f);
    Clip* lastClip = nullptr;
    Clip* clip();
    bool isDrums();
    double xToBeat(int x) const;
    int beatToX(double b) const;
    int yToPitch(int y) const;
    int pitchToY(int p) const;
    int noteAt(const QPoint& p, bool* edge = nullptr);
    void updateBars();
    void preview(int pitch);
    void stopPreview();
    void emitInfo();
};

class EditorPanel : public QWidget {
    Q_OBJECT
public:
    EditorPanel(Studio* st, QWidget* parent = nullptr);
    PianoRoll* roll;
    void refresh();
private:
    Studio* st; QLabel* title; QComboBox* snapBox; QSlider* velSlider; QLabel* hint; QToolButton* scaleBtn;
    void showScale();
};

class PluginPanel : public QWidget {
    Q_OBJECT
public:
    PluginPanel(Studio* st, QWidget* parent = nullptr);
    void rebuild();
private:
    Studio* st; QScrollArea* area; QLabel* title;
    QWidget* makeCard(Plugin* p, int fxIndex);
};

class MixerPanel : public QWidget {
    Q_OBJECT
public:
    MixerPanel(Studio* st, QWidget* parent = nullptr);
    ~MixerPanel() override;
    void rebuild();
    void tick(float masterL, float masterR);
protected:
    bool eventFilter(QObject* o, QEvent* e) override;
private:
    struct Strip;
    Studio* st; QScrollArea* area; QWidget* master; QLabel *masterDb, *lufsI, *lufsS, *lufsM, *peak;
    std::vector<Strip*> strips;
    std::vector<std::unique_ptr<float>> level;  // what the send knobs show
};

class PluginDialog : public QDialog {
    Q_OBJECT
public:
    PluginDialog(bool instruments, QWidget* parent);
    PluginInfo chosen() const;
private:
    bool inst; QLineEdit* search; QTreeWidget* tree; QLabel* status; QPushButton* ok;
    void fill();
};

class LibraryPanel : public QWidget {
    Q_OBJECT
public:
    LibraryPanel(Studio* st, QWidget* parent = nullptr);
    void syncSelection();
private:
    Studio* st; QTreeWidget* tree;
};

class LoopBrowser : public QWidget {
    Q_OBJECT
public:
    LoopBrowser(Studio* st, QWidget* parent = nullptr);
protected:
    void hideEvent(QHideEvent* e) override;
private:
    Studio* st; QListWidget* list; QComboBox* filter; QComboBox* keyBox; QPushButton* previewBtn;
    void fill();
    void addCurrent();
    void preview(bool on);
    int transpose() const;
};

class KeyboardWidget : public QWidget {
    Q_OBJECT
public:
    KeyboardWidget(Studio* st, QWidget* parent = nullptr);
    int octave = 4;  // octave of the 'A' key
    float velocity = 0.8f;
    bool handleKey(int key, bool press, quint32 scan = 0);  // musical typing; returns true when consumed
    bool letGo(int key, quint32 scan);  // true if that key was sounding
    void releaseAll();
    QSize sizeHint() const override { return QSize(600, 92); }
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
private:
    Studio* st;
    static constexpr int LOW = 36, HIGH = 96;
    QSet<int> down; QHash<int, int> keyNote; int mouseNote = -1;
    int noteAt(const QPoint& p) const;
    QRect keyRect(int note) const;
    void play(int note, bool on);
};

class ControllerPanel : public QWidget {
    Q_OBJECT
public:
    ControllerPanel(Studio* st, QWidget* parent = nullptr);
    int selected = 0;
    int bank = 0;  // which pad bank is shown: 0 = A, 1 = B
signals:
    void slotSelected(int slot);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
private:
    Studio* st;
    float glow[Studio::NSLOTS]; int value[Studio::NSLOTS]; float phase = 0; bool touched[2] = {false, false};
    QSet<int> keysDown;
    QRectF slotRect(int i) const;
    int slotAt(const QPointF& p) const;
};

class ControllerDialog : public QDialog {
    Q_OBJECT
public:
    ControllerDialog(Studio* st, QWidget* parent = nullptr);
protected:
    void closeEvent(QCloseEvent*) override;
private:
    Studio* st; ControllerPanel* panel; QFormLayout* form;
    QLabel *device, *title, *signalLbl, *lastMsg; QPushButton* learnBtn;
    QComboBox *actionBox, *trackBox, *pitchBox, *rootBox, *chordBox, *indexBox, *paramBox, *modeBox;
    QSlider *loSlider, *hiSlider; QCheckBox* invertChk;
    bool loading = false;
    void load();
    void store();
    void refreshDevice();
};

class QSpinBox;
// A tempo with up to two decimals.
class TempoBox : public QDoubleSpinBox {
    Q_OBJECT
public:
    explicit TempoBox(QWidget* parent = nullptr);
protected:
    QString textFromValue(double v) const override;
};

class MetronomeDialog : public QDialog {
    Q_OBJECT
public:
    explicit MetronomeDialog(Studio* st, QWidget* parent = nullptr);
    void refresh();
private:
    Studio* st;
    TempoBox *song, *own; QComboBox *rate, *sound; QSlider* vol; QCheckBox *on, *accent, *ownOn; QSpinBox *rise, *riseBars; QPushButton* start;
};

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Studio* st);
    bool openPath(const QString& path);
    void offerRecovery();  // asks about work left behind by a crash
    void enableAutosave();
protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
private:
    void reviewDialog();  // how to connect an AI assistant
    Studio* st;
    HeaderColumn* headers; ArrangeView* arrange; EditorPanel* editor; PluginPanel* plugins; LibraryPanel* library;
    MixerPanel* mixer; QToolButton* writeBtn;
    LoopBrowser* loopBrowser; KeyboardWidget* keyboard; QTabWidget* tabs;
    QToolButton *sigBtn, *countBtn;
    QList<QAction*> countActs, takeActs;
    QLabel* posLbl; QDoubleSpinBox* tempoBox; QToolButton *playBtn, *recBtn, *loopBtn, *metroBtn;
    QSlider* masterSlider; QWidget* masterMeter; QLabel* statusLbl;
    QAction *undoAct, *redoAct, *typingAct, *punchAct, *practiceAct;
    QTimer* timer;
    float mPeakL = 0, mPeakR = 0;
    void buildMenus();
    QWidget* buildTransport();
    void tick();
    void syncTransport();
    void updateTitle();
    bool maybeSave();
    bool saveProject(bool as);
    void addTrackKind(int kind);
    void exportMix();
    void about();
    void exportTracks();
    void importMidiFile(const QString& path);
    void showTimeSigMenu(QWidget* at);
    void importAudio();
    void showController();
    ControllerDialog* controllerDlg = nullptr;
    MetronomeDialog* metroDlg = nullptr;
    void showMetronome();
    int statusTick = 0;
};
