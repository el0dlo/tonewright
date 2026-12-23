// Tonewright Studio: a music studio for Linux.
#include "selftest.h"
#include "mcp.h"
#include "ui.h"
#include <QTemporaryDir>
#include <QApplication>
#include <QStyleFactory>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>
#include <cstring>
#include <alsa/asoundlib.h>

static void quietAlsa(const char*, int, const char*, int, const char*, ...) {}

int runSelfTest(MainWindow& win, Studio& st, const QString& audioFile);
int checkOnePlugin(const PluginInfo& p, double window);

static const char* const USAGE =
    "Tonewright Studio " TONEWRIGHT_VERSION "\n\n"
    "  tonewright [project.twproj | song.mid]                       open the studio\n"
    "  tonewright --demo                                            open the demo song\n"
    "  tonewright --without-plugins project.twproj                  open it without its outside plugins\n\n"
    "Without a window (\"demo\" can be used as the project):\n"
    "  tonewright --render project.twproj song.wav                  export the song (.wav, .flac or .ogg)\n"
    "  tonewright --export-tracks project.twproj folder [flac|ogg]  export each track as its own file\n"
    "  tonewright --export-midi project.twproj song.mid             export the notes\n"
    "  tonewright --check-plugin clap|vst3|lv2 file id              try an installed plugin\n"
    "  tonewright --mcp [folder]                                    let an AI assistant read the songs in a folder (MCP)\n"
    "  tonewright --selftest                                        check that everything works\n";

int main(int argc, char** argv) {
    if (argc >= 2 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-v"))) { puts("Tonewright Studio " TONEWRIGHT_VERSION); return 0; }
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) { fputs(USAGE, stdout); return 0; }
    {   // a mistyped option must not just open a window
        static const char* const known[] = {"--render", "--scan-plugin", "--export-tracks", "--export-midi", "--check-plugin", "--screenshot", "--tab", "--demo", "--selftest", "--without-plugins", "--mcp"};
        bool ok = argc < 2 || strncmp(argv[1], "--", 2);
        for (const char* k : known) ok |= argc >= 2 && !strcmp(argv[1], k);
        if (!ok) { fprintf(stderr, "Unknown option %s\n\n%s", argv[1], USAGE); return 2; }
    }
    if (argc >= 2 && !strcmp(argv[1], "--mcp")) return mcpMain(argc, argv);
    // Headless render: tonewright --render <project.twproj|demo> <out.wav>
    if (argc >= 4 && !strcmp(argv[1], "--render")) {
        QCoreApplication app(argc, argv);
        Studio st;
        QString err;
        if (!strcmp(argv[2], "demo")) st.newProject(true);
        else if (!st.load(argv[2], &err)) { fprintf(stderr, "Cannot open %s: %s\n", argv[2], qPrintable(err)); return 1; }
        std::string e;
        st.finishShaping();
        if (!st.eng.exportMix(argv[3], &e)) { fprintf(stderr, "Export failed: %s\n", e.c_str()); return 1; }
        printf("Wrote %s\n", argv[3]);
        return 0;
    }

    if (argc >= 2 && !strcmp(argv[1], "--scan-plugin")) { QCoreApplication app(argc, argv); return scanMain(argc, argv); }

    // tonewright --export-tracks <project> <existing folder> [wav|flac|ogg]    tonewright --export-midi <project> <out.mid>
    if (argc >= 4 && (!strcmp(argv[1], "--export-tracks") || !strcmp(argv[1], "--export-midi"))) {
        QCoreApplication app(argc, argv);
        Studio st;
        QString err;
        std::string e;
        std::vector<std::string> files{argv[3]};
        if (!strcmp(argv[2], "demo")) st.newProject(true);
        else if (!st.load(QString::fromLocal8Bit(argv[2]), &err)) { fprintf(stderr, "Cannot open %s: %s\n", argv[2], qPrintable(err)); return 1; }
        bool midi = !strcmp(argv[1], "--export-midi"), ok;
        if (midi) ok = st.exportMidi(QString::fromLocal8Bit(argv[3]), &err);
        else {
            std::string kind = argc > 4 ? argv[4] : "wav";
            if (kind != "wav" && kind != "flac" && kind != "ogg") { fprintf(stderr, "Unknown format %s\n", kind.c_str()); return 1; }
            files.clear();
            st.finishShaping();
            ok = st.eng.exportStems(argv[3], kind, &files, &e);
            err = QString::fromStdString(e);
        }
        if (!ok) { fprintf(stderr, "Export failed: %s\n", qPrintable(err)); return 1; }
        for (auto& f : files) printf("Wrote %s\n", f.c_str());
        return 0;
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName("Tonewright Studio");
    QApplication::setDesktopFileName("tonewright");
    QIcon icon;  // built in, so that it is there without installing the app and in every icon theme
    for (int s : {16, 22, 24, 32, 48, 64, 128, 256}) icon.addFile(QString(":/icon/%1.png").arg(s), QSize(s, s));
    QApplication::setWindowIcon(icon);
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    app.setStyleSheet(theme::styleSheet());

    if (argc >= 5 && !strcmp(argv[1], "--check-plugin")) {
        for (const PluginInfo& p : !strcmp(argv[2], "clap") ? scanClap(argv[3], nullptr) : !strcmp(argv[2], "vst3") ? scanVst3(argv[3], nullptr) : scanLv2())
            if (p.id == argv[4]) return checkOnePlugin(p, argc > 5 ? atof(argv[5]) : 0);
        fprintf(stderr, "There is no such plugin.\n");
        return 2;
    }

    QStringList args = app.arguments();
    QString shot; int shotTab = 0; bool demo = false, selftest = false, plugins = true; QString file;
    for (int i = 1; i < args.size(); i++) {
        if (args[i] == "--screenshot" && i + 1 < args.size()) shot = args[++i];
        else if (args[i] == "--tab" && i + 1 < args.size()) shotTab = args[++i].toInt();
        else if (args[i] == "--demo") demo = true;
        else if (args[i] == "--selftest") selftest = true;
        else if (args[i] == "--without-plugins") plugins = false;
        else if (!args[i].startsWith("--")) file = args[i];
    }

    snd_lib_error_set_handler(quietAlsa);  // PortAudio probes every ALSA PCM; keep stderr clean
    std::unique_ptr<QTemporaryDir> own;
    if (selftest) own = selfTestFolders();
    Studio st;
    if (shot.isEmpty() && !selftest) { st.eng.startAudio(); st.eng.startMidi(); }
    if (qEnvironmentVariableIsSet("TONEWRIGHT_DEBUG")) fprintf(stderr, "audio: %s\nmidi: %s\n", st.eng.audioStatus.c_str(), st.eng.midiStatus.c_str());
    MainWindow win(&st);
    st.newProject(demo);
    st.hosts.disabled = !plugins;
    if (!file.isEmpty() && !selftest) win.openPath(file);
    win.show();
    if (selftest) return runSelfTest(win, st, file);
    if (shot.isEmpty()) {
        win.enableAutosave();
        QTimer::singleShot(200, &win, [&] { win.offerRecovery(); });
    }

    if (!shot.isEmpty()) {  // UI self-test: render the window to an image and quit
        QTimer::singleShot(400, &win, [&] {
            if (auto* tabs = win.findChild<QTabWidget*>()) tabs->setCurrentIndex(shotTab);
            if (st.trackCount() > 2) st.selectClip(shotTab == 1 ? 2 : 0, 0);
            QTimer::singleShot(300, &win, [&] {
                if (shotTab == 4) {
                    st.persistMap = false; st.resetMidiMap(); st.midiMapEdited(); st.selectTrack(2);
                    ControllerDialog dlg(&st); dlg.show(); QApplication::processEvents();
                    st.handleMidi(0, 9, 38, 100); st.handleMidi(2, 0, 71, 90); st.handleMidi(2, 0, 74, 40); st.handleMidi(0, 0, 60, 90);
                    st.handleMidi(3, 0, 0, 13000); st.handleMidi(2, 0, 1, 100);
                    QApplication::processEvents();
                    dlg.grab().save(shot);
                } else win.grab().save(shot);
                st.dirty = false;  // the test harness must not trigger the save prompt
                app.quit();
            });
        });
    }
    if (qEnvironmentVariableIsSet("TONEWRIGHT_SELFTEST")) {  // quiet real-time playback check
        st.eng.proj.masterVol = 0.04f;
        st.togglePlay();
        QTimer::singleShot(3000, &win, [&] {
            fprintf(stderr, "selftest: played %.2f beats in 3 s (expected %.2f)\n", st.eng.posBeats(), 3.0 * st.eng.proj.tempo / 60.0);
            st.dirty = false; app.quit();
        });
    }
    int rc = app.exec();
    st.eng.stopMidi();
    st.eng.stopAudio();
    return rc;
}
