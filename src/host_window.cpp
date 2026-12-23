#include "host.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <vector>
#include <QSocketNotifier>
#include <QTimer>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#undef None
#undef Bool
#undef Status

static Display* dpy = nullptr;
struct HostWindow::Impl { HostWindow* owner; ::Window win; int w, h; bool resizable = true; Atom del; };
static std::vector<HostWindow::Impl*>& all() { static std::vector<HostWindow::Impl*> v; return v; }

static void pumpEvents() {
    while (dpy && XPending(dpy)) {
        XEvent e;
        XNextEvent(dpy, &e);
        HostWindow::Impl* d = nullptr;
        for (auto* i : all()) if (i->win == e.xany.window) d = i;
        if (!d) continue;
        if (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == d->del) { auto f = d->owner->closed; if (f) f(); }  // may delete the window
        else if (e.type == ConfigureNotify && (e.xconfigure.width != d->w || e.xconfigure.height != d->h)) {
            d->w = e.xconfigure.width; d->h = e.xconfigure.height;
            if (d->owner->resized) d->owner->resized(d->w, d->h);
        }
    }
}

bool HostWindow::available(std::string* err) {
    if (dpy) return true;
    // Plugins talk to the X server too; an error in one of their requests must not end the program.
    XInitThreads();
    dpy = XOpenDisplay(nullptr);
    if (!dpy) { if (err) *err = "Plugin windows need an X server. On a Wayland desktop, install and enable XWayland."; return false; }
    XSetErrorHandler([](Display*, XErrorEvent*) { return 0; });
    auto* n = new QSocketNotifier(ConnectionNumber(dpy), QSocketNotifier::Read, qApp);
    QObject::connect(n, &QSocketNotifier::activated, qApp, [] { pumpEvents(); });
    auto* t = new QTimer(qApp);  // events that arrived while waiting for an answer
    QObject::connect(t, &QTimer::timeout, qApp, [] { pumpEvents(); });
    t->start(50);
    return true;
}

HostWindow::HostWindow(const std::string& title, int w, int h) : d(new Impl{this, 0, w, h, true, 0}) {
    d->win = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, (unsigned)w, (unsigned)h, 0, 0, BlackPixel(dpy, DefaultScreen(dpy)));
    XSelectInput(dpy, d->win, StructureNotifyMask);
    d->del = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, d->win, &d->del, 1);
    XClassHint c; char name[] = "tonewright", cls[] = "Tonewright Plugin"; c.res_name = name; c.res_class = cls;
    XSetClassHint(dpy, d->win, &c);
    Atom type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DIALOG", False);  // tiling window managers let it float
    XChangeProperty(dpy, d->win, XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32, PropModeReplace, (unsigned char*)&type, 1);
    std::vector<unsigned long> icon;  // the studio's, in the form X11 wants: width, height, pixels
    for (int s : {16, 32, 48}) {
        QImage i = QGuiApplication::windowIcon().pixmap(QSize(s, s), 1.0).toImage().convertToFormat(QImage::Format_ARGB32);
        if (i.isNull()) continue;
        icon.push_back((unsigned long)i.width()); icon.push_back((unsigned long)i.height());
        for (int y = 0; y < i.height(); y++) for (int x = 0; x < i.width(); x++) icon.push_back(i.pixel(x, y));
    }
    if (!icon.empty()) XChangeProperty(dpy, d->win, XInternAtom(dpy, "_NET_WM_ICON", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char*)icon.data(), (int)icon.size());
    all().push_back(d.get());
    setTitle(title);
    XSync(dpy, False);
}

HostWindow::~HostWindow() {
    auto& v = all();
    for (size_t i = 0; i < v.size(); i++) if (v[i] == d.get()) { v.erase(v.begin() + (long)i); break; }
    XDestroyWindow(dpy, d->win);
    XSync(dpy, False);
}

unsigned long HostWindow::id() const { return d->win; }
void* HostWindow::display() const { return dpy; }

void HostWindow::setTitle(const std::string& t) {
    XStoreName(dpy, d->win, t.c_str());
    XChangeProperty(dpy, d->win, XInternAtom(dpy, "_NET_WM_NAME", False), XInternAtom(dpy, "UTF8_STRING", False), 8, PropModeReplace, (const unsigned char*)t.data(), (int)t.size());
}

void HostWindow::setResizable(bool on) { d->resizable = on; resize(d->w, d->h); }

void HostWindow::resize(int w, int h) {
    w = std::max(1, std::min(8192, w)); h = std::max(1, std::min(8192, h));
    XSizeHints s{};
    if (!d->resizable) { s.flags = PMinSize | PMaxSize; s.min_width = s.max_width = w; s.min_height = s.max_height = h; }
    XSetWMNormalHints(dpy, d->win, &s);
    d->w = w; d->h = h;
    XResizeWindow(dpy, d->win, (unsigned)w, (unsigned)h);
    XSync(dpy, False);
}

void HostWindow::fitContent() {
    ::Window root, parent, *kids = nullptr; unsigned n = 0;
    if (!XQueryTree(dpy, d->win, &root, &parent, &kids, &n)) return;
    XWindowAttributes a;
    if (n && XGetWindowAttributes(dpy, kids[n - 1], &a) && a.width > 1 && a.height > 1 && (a.width != d->w || a.height != d->h)) resize(a.width, a.height);
    if (kids) XFree(kids);
}

void HostWindow::show() { XMapRaised(dpy, d->win); XSync(dpy, False); }
