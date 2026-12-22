// Tonewright Studio: a music studio for Linux.
#include "ui.h"
#include <QApplication>
#include <QStyleFactory>
#include <QTabWidget>
#include <QTimer>
#include <cstdio>
#include <cstring>
#include <alsa/asoundlib.h>

static void quietAlsa(const char*, int, const char*, int, const char*, ...) {}

int runSelfTest(MainWindow& win, Studio& st, const QString& audioFile);

int main(int argc, char** argv) {
    // Headless render: tonewright --render <project.twproj|demo> <out.wav>
    if (argc >= 4 && !strcmp(argv[1], "--render")) {
        QCoreApplication app(argc, argv);
        Studio st;
        QString err;
        if (!strcmp(argv[2], "demo")) st.newProject(true);
        else if (!st.load(argv[2], &err)) { fprintf(stderr, "Cannot open %s: %s\n", argv[2], qPrintable(err)); return 1; }
        std::string e;
        if (!st.eng.exportMix(argv[3], &e)) { fprintf(stderr, "Export failed: %s\n", e.c_str()); return 1; }
        printf("Wrote %s\n", argv[3]);
        return 0;
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName("Tonewright Studio");
    QApplication::setDesktopFileName("tonewright");
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    app.setStyleSheet(theme::styleSheet());

    QStringList args = app.arguments();
    QString shot; int shotTab = 0; bool demo = false, selftest = false; QString file;
    for (int i = 1; i < args.size(); i++) {
        if (args[i] == "--screenshot" && i + 1 < args.size()) shot = args[++i];
        else if (args[i] == "--tab" && i + 1 < args.size()) shotTab = args[++i].toInt();
        else if (args[i] == "--demo") demo = true;
        else if (args[i] == "--selftest") selftest = true;
        else if (!args[i].startsWith("--")) file = args[i];
    }

    snd_lib_error_set_handler(quietAlsa);  // PortAudio probes every ALSA PCM; keep stderr clean
    Studio st;
    if (shot.isEmpty() && !selftest) { st.eng.startAudio(); st.eng.startMidi(); }
    if (qEnvironmentVariableIsSet("TONEWRIGHT_DEBUG")) fprintf(stderr, "audio: %s\nmidi: %s\n", st.eng.audioStatus.c_str(), st.eng.midiStatus.c_str());
    MainWindow win(&st);
    st.newProject(demo);
    if (!file.isEmpty() && !selftest) win.openPath(file);
    win.show();
    if (selftest) return runSelfTest(win, st, file);

    if (!shot.isEmpty()) {  // UI self-test: render the window to an image and quit
        QTimer::singleShot(400, &win, [&] {
            if (auto* tabs = win.findChild<QTabWidget*>()) tabs->setCurrentIndex(shotTab);
            if (st.trackCount() > 2) st.selectClip(shotTab == 1 ? 2 : 0, 0);
            QTimer::singleShot(300, &win, [&] {
                if (shotTab == 3) {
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
