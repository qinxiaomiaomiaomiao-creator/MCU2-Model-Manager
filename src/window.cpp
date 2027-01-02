#include "window.h"

#include "common/log.h"
#include "video/gl_program.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <poll.h>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace models {

using carplay::now_ms;

namespace {
constexpr const char* kTag = "window";
constexpr int kScreenW = 1920, kScreenH = 1200, kBottomBarY = 1100;
constexpr uint64_t kSlideMs = 700; // the car's animation; it needs fresh pictures all the way

// --- Touch ---

class Touch {
public:
    Touch(const std::string& dev, const WindowHooks& hooks) : hooks_(hooks) {
        fd_ = ::open(dev.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) {
            LOGE(kTag, "cannot open %s: %s", dev.c_str(), std::strerror(errno));
            return;
        }
        ::ioctl(fd_, EVIOCGABS(ABS_MT_POSITION_X), &ax_);
        ::ioctl(fd_, EVIOCGABS(ABS_MT_POSITION_Y), &ay_);
    }
    ~Touch() { if (fd_ >= 0) ::close(fd_); }
    int fd() const { return fd_; }

    void cancel() {
        if (ours_) hooks_.cancel();
        ours_ = false;
    }
    void read(const Geometry& g, int win_w, int win_h) {
        input_event ev[64];
        for (ssize_t n; fd_ >= 0 && (n = ::read(fd_, ev, sizeof(ev))) > 0;) {
            for (size_t i = 0; i < static_cast<size_t>(n) / sizeof(ev[0]); ++i) event(ev[i], g, win_w, win_h);
        }
    }

private:
    static int scale(int v, const input_absinfo& a, int size) {
        if (a.maximum <= a.minimum) return std::clamp(v, 0, size - 1);
        return std::clamp(static_cast<int>(static_cast<long long>(v - a.minimum) * (size - 1) / (a.maximum - a.minimum)), 0, size - 1);
    }
    void event(const input_event& e, const Geometry& g, int win_w, int win_h) {
        if (e.type == EV_ABS && e.code == ABS_MT_SLOT) slot_ = e.value;
        else if (e.type == EV_ABS && e.code == ABS_MT_TRACKING_ID) {
            fingers_ = std::max(0, fingers_ + (e.value >= 0 ? 1 : -1));
            if (slot_ == 0 || fingers_ > 1) dirty_ = true;
            if (e.value >= 0 && fingers_ == 1) { began_ = true; first_slot_ = slot_; }
            if (fingers_ > 1) cancel(); // not a tap
        } else if (e.type == EV_ABS && slot_ == first_slot_ && e.code == ABS_MT_POSITION_X) x_ = scale(e.value, ax_, kScreenW), dirty_ = true;
        else if (e.type == EV_ABS && slot_ == first_slot_ && e.code == ABS_MT_POSITION_Y) y_ = scale(e.value, ay_, kScreenH), dirty_ = true;
        else if (e.type == EV_SYN && e.code == SYN_REPORT) {
            const bool down = fingers_ > 0;
            if (began_) ours_ = g.contains(x_, y_);
            if (ours_ && (dirty_ || began_ || !down)) {
                hooks_.touch(static_cast<float>(x_ - g.area.x) * win_w / std::max(1, g.area.w),
                             static_cast<float>(y_ - g.area.y) * win_h / std::max(1, g.area.h), down);
            }
            if (!down) ours_ = false;
            began_ = dirty_ = false;
        }
    }

    const WindowHooks& hooks_;
    int fd_ = -1;
    input_absinfo ax_{}, ay_{};
    int slot_ = 0, first_slot_ = 0, fingers_ = 0, x_ = 0, y_ = 0;
    bool began_ = false, dirty_ = false, ours_ = false;
};

// --- Drawing ---

class Gl {
public:
    bool open(Display* d) {
        d_ = d;
        const Window root = DefaultRootWindow(d);
        dpy_ = eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(d));
        if (dpy_ == EGL_NO_DISPLAY || !eglInitialize(dpy_, nullptr, nullptr)) return fail("eglInitialize");
        eglBindAPI(EGL_OPENGL_ES_API);
        const EGLint want[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                               EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_NONE};
        EGLint n = 0, id = 0;
        if (!eglChooseConfig(dpy_, want, &cfg_, 1, &n) || n < 1) return fail("eglChooseConfig");
        eglGetConfigAttrib(dpy_, cfg_, EGL_NATIVE_VISUAL_ID, &id);
        XVisualInfo t{};
        t.visualid = static_cast<VisualID>(id);
        XVisualInfo* v = XGetVisualInfo(d, VisualIDMask, &t, &n);
        if (!v) return fail("XGetVisualInfo");
        visual = v->visual;
        depth = v->depth;
        XFree(v);
        colormap = XCreateColormap(d, root, visual, AllocNone);
        const EGLint one[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE}, es2[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        idle_ = eglCreatePbufferSurface(dpy_, cfg_, one);
        ctx_ = eglCreateContext(dpy_, cfg_, EGL_NO_CONTEXT, es2);
        if (!eglMakeCurrent(dpy_, idle_, idle_, ctx_)) return fail("eglMakeCurrent");
        prog_ = carplay::link_gl_program(
            "attribute vec2 a_pos; varying vec2 uv;\n"
            "void main() { uv = vec2(a_pos.x * 0.5 + 0.5, 0.5 - a_pos.y * 0.5); gl_Position = vec4(a_pos, 0.0, 1.0); }\n",
            "precision mediump float; uniform sampler2D tex; varying vec2 uv;\n"
            "void main() { gl_FragColor = vec4(texture2D(tex, uv).rgb, 1.0); }\n");
        for (GLuint* t : {&tex_, &over_tex_}) {
            glGenTextures(1, t);
            glBindTexture(GL_TEXTURE_2D, *t);
            for (const GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
            for (const GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
        }
        return prog_ != 0;
    }
    bool attach(Window w) {
        surf_ = eglCreateWindowSurface(dpy_, cfg_, static_cast<EGLNativeWindowType>(w), nullptr);
        if (surf_ == EGL_NO_SURFACE || !eglMakeCurrent(dpy_, surf_, surf_, ctx_)) return fail("eglCreateWindowSurface");
        eglSwapInterval(dpy_, 0); // the car's compositor cares for the display
        fresh_ = true;
        return true;
    }
    void detach() {
        if (surf_ == EGL_NO_SURFACE) return;
        eglMakeCurrent(dpy_, idle_, idle_, ctx_);
        eglDestroySurface(dpy_, surf_);
        surf_ = EGL_NO_SURFACE;
    }
    void draw(const carplay::Canvas& c, bool changed, int w, int h, const std::shared_ptr<const Picture>& over, const carplay::RectF& to) {
        if (surf_ == EGL_NO_SURFACE || c.width() <= 0) return;
        glBindTexture(GL_TEXTURE_2D, tex_);
        if (changed || fresh_) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, c.width(), c.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, c.data());
            fresh_ = false;
        }
        static const GLfloat quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
        glViewport(0, 0, w, h);
        glUseProgram(prog_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (over && over->ok()) {
            glBindTexture(GL_TEXTURE_2D, over_tex_);
            if (over != over_) {
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                if (over_ && over_->w == over->w && over_->h == over->h) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, over->w, over->h, GL_RGB, GL_UNSIGNED_BYTE, over->rgb.data());
                else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, over->w, over->h, 0, GL_RGB, GL_UNSIGNED_BYTE, over->rgb.data());
                over_ = over;
            }
            const float k = std::min(to.w / over->w, to.h / over->h); // whole, centred
            const int vw = static_cast<int>(over->w * k), vh = static_cast<int>(over->h * k);
            glViewport(static_cast<int>(to.cx() - vw / 2.0f), h - static_cast<int>(to.cy() + vh / 2.0f), vw, vh);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        eglSwapBuffers(dpy_, surf_);
    }
    void close() {
        if (dpy_ == EGL_NO_DISPLAY) return;
        detach();
        eglMakeCurrent(dpy_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglTerminate(dpy_);
        if (colormap) XFreeColormap(d_, colormap);
    }
    Visual* visual = nullptr;
    int depth = 0;
    Colormap colormap = 0;

private:
    static bool fail(const char* what) { LOGE(kTag, "%s failed", what); return false; }
    Display* d_ = nullptr;
    EGLDisplay dpy_ = EGL_NO_DISPLAY;
    EGLConfig cfg_ = nullptr;
    EGLSurface idle_ = EGL_NO_SURFACE, surf_ = EGL_NO_SURFACE;
    EGLContext ctx_ = EGL_NO_CONTEXT;
    GLuint prog_ = 0, tex_ = 0, over_tex_ = 0;
    std::shared_ptr<const Picture> over_; // is in over_tex_
    bool fresh_ = true;
};

int listen_on(const std::string& path) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof(a.sun_path)) return -1;
    std::memcpy(a.sun_path, path.c_str(), path.size());
    ::unlink(path.c_str());
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || ::listen(fd, 8) != 0) {
        LOGE(kTag, "cannot listen on %s: %s", path.c_str(), std::strerror(errno));
        ::close(fd);
        return -1;
    }
    ::chmod(path.c_str(), 0666); // the shell runs as another user
    return fd;
}
} // namespace

bool Geometry::contains(int x, int y) const {
    const auto in = [&](const Rect& r) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
    return visible && in(area) && std::none_of(covers.begin(), covers.end(), in);
}

// "<len> <crc> <seq> cid <regions> x y w h <4 paddings> [x y w h ...]": the window, then what covers it.
Geometry parse_geometry(const std::string& text) {
    Geometry g;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        std::istringstream in(line);
        long skip = 0;
        std::string name;
        int regions = 0, pad = 0;
        Rect a;
        if (!(in >> skip >> skip >> skip >> name >> regions) || name != "cid" || regions < 1) continue;
        if (!(in >> a.x >> a.y >> a.w >> a.h >> pad >> pad >> pad >> pad)) continue;
        a.h = std::min(a.h, kBottomBarY - a.y);
        g = {};
        g.area = a;
        g.visible = a.w >= 100 && a.h >= 100;
        Rect c;
        for (int i = 1; i < regions && in >> c.x >> c.y >> c.w >> c.h; ++i) {
            if (c.y >= kBottomBarY || c.w <= 0 || c.h <= 0) continue;
            g.covers.push_back(c);
            if (c.x <= a.x && c.y <= a.y && c.x + c.w >= a.x + a.w && c.y + c.h >= a.y + a.h) g.visible = false;
        }
    }
    return g;
}

bool run_window(const WindowConfig& cfg, const WindowHooks& hooks, const std::atomic<bool>& stop) {
    ::setenv("MESA_SHADER_CACHE_DISABLE", "true", 1);
    Display* d = nullptr;
    while (!stop && !(d = XOpenDisplay(nullptr))) ::usleep(500000);
    if (!d) return true;
    Gl gl;
    const int listener = listen_on(cfg.socket);
    if (listener < 0 || !gl.open(d)) {
        gl.close();
        XCloseDisplay(d);
        return false;
    }
    Touch touch(cfg.touch_dev, hooks);
    LOGI(kTag, "ready for %s", cfg.name.c_str());

    Window win = None;
    int win_w = 0, win_h = 0;
    int owner = -1; // connection of the shell the window belongs to
    struct Client { int fd; std::string text; uint64_t since; };
    std::vector<Client> clients;
    Geometry geo;
    uint64_t draw_until = 0, next_geo = 0;
    bool awake = false; // it may be on screen
    std::shared_ptr<const Picture> last_over;
    uint64_t asleep_at = 0;

    const auto close_window = [&] {
        gl.detach();
        if (win != None) {
            XDestroyWindow(d, win);
            XSync(d, False);
            LOGI(kTag, "window closed");
        }
        win = None;
        awake = false;
        touch.cancel();
    };
    const auto wake = [&](uint64_t ms) {
        awake = win != None;
        asleep_at = 0;
        draw_until = std::max(draw_until, now_ms() + ms);
    };
    const auto open_window = [&](int w, int h, unsigned long shell_pid) {
        close_window();
        win_w = std::clamp(w, 64, 4096);
        win_h = std::clamp(h, 64, 4096);
        XSetWindowAttributes at{};
        at.colormap = gl.colormap;
        at.background_pixel = 0x12141b;
        at.event_mask = StructureNotifyMask | ExposureMask;
        // Off screen: QtCar takes the picture from there.
        win = XCreateWindow(d, DefaultRootWindow(d), 10000, 0, win_w, win_h, 0, gl.depth, InputOutput, gl.visual,
                            CWColormap | CWBackPixel | CWBorderPixel | CWEventMask, &at);
        XStoreName(d, win, cfg.name.c_str());
        XChangeProperty(d, win, XInternAtom(d, "_NET_WM_NAME", False), XInternAtom(d, "UTF8_STRING", False), 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(cfg.name.c_str()), static_cast<int>(cfg.name.size()));
        XChangeProperty(d, win, XInternAtom(d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(&shell_pid), 1);
        XClassHint cls{const_cast<char*>("chromium-browser"), const_cast<char*>("Chromium-browser")};
        XSetClassHint(d, win, &cls);
        XSizeHints hints{};
        hints.flags = USPosition | USSize;
        hints.x = 10000;
        hints.width = win_w;
        hints.height = win_h;
        XSetWMNormalHints(d, win, &hints);
        if (!gl.attach(win)) {
            close_window();
            return false;
        }
        XMapWindow(d, win);
        XSync(d, False);
        LOGI(kTag, "window %dx%d", win_w, win_h);
        wake(kSlideMs);
        return true;
    };
    // True if the connection stays: it is the window's owner now.
    const auto command = [&](int fd, const std::string& line) {
        const auto reply = [&](const char* s) { (void)!::write(fd, s, std::strlen(s)); };
        if (line.rfind("OPEN ", 0) == 0) {
            std::istringstream in(line.substr(5));
            int w = 1180, h = 1040;
            unsigned long pid = 0;
            in >> w >> h >> pid;
            const bool ok = open_window(w, h, pid);
            reply(ok ? "OK\n" : "ERR\n");
            if (!ok) return false;
            if (owner >= 0) ::close(owner);
            owner = fd;
            return true;
        }
        if (line == "CLOSE") {
            close_window();
            reply("BYE\n");
        } else if (line == "WAKE") {
            wake(kSlideMs);
        } else if (line == "PAUSE" && !asleep_at) {
            asleep_at = now_ms() + kSlideMs;
        }
        return false;
    };

    while (!stop) {
        for (int fd; (fd = ::accept4(listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0;) clients.push_back({fd, {}, now_ms()});
        for (size_t i = 0; i < clients.size();) {
            Client& c = clients[i];
            char buf[128];
            const ssize_t n = ::read(c.fd, buf, sizeof(buf));
            if (n > 0) c.text.append(buf, static_cast<size_t>(n));
            const size_t nl = c.text.find('\n');
            const bool gone = n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR) || c.text.size() > 128 || now_ms() - c.since > 2000;
            if (nl == std::string::npos && !gone) { ++i; continue; }
            if (nl == std::string::npos || !command(c.fd, c.text.substr(0, nl))) ::close(c.fd);
            clients.erase(clients.begin() + static_cast<long>(i));
        }
        if (owner >= 0) {
            char buf[128];
            const ssize_t n = ::read(owner, buf, sizeof(buf) - 1);
            const bool gone = n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR);
            if (n > 0 && std::string(buf, static_cast<size_t>(n)).find("CLOSE") != std::string::npos) command(owner, "CLOSE");
            else if (gone) close_window();
            if (n > 0 || gone) {
                ::close(owner);
                owner = -1;
            }
        }
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (win == None || e.xany.window != win) continue;
            if (e.type == ConfigureNotify) {
                win_w = std::clamp(e.xconfigure.width, 64, 4096);
                win_h = std::clamp(e.xconfigure.height, 64, 4096);
                draw_until = std::max(draw_until, now_ms() + 400);
            } else if (e.type == Expose) {
                draw_until = std::max(draw_until, now_ms() + 150);
            }
        }

        const uint64_t now = now_ms();
        if (win != None && now >= next_geo) {
            next_geo = now + 30;
            std::ifstream in(cfg.geometry);
            std::ostringstream text;
            text << in.rdbuf();
            const bool was = geo.visible;
            geo = parse_geometry(text.str());
            if (geo.visible && !was) wake(400);
            if (!geo.visible && was) {
                touch.cancel();
                if (!asleep_at) asleep_at = now + kSlideMs;
            }
        } else if (win == None) {
            geo = {};
        }
        touch.read(geo, win_w, win_h);
        if (asleep_at && now >= asleep_at) {
            awake = false;
            asleep_at = 0;
        }
        bool moving = awake && now < draw_until;
        if (awake) {
            bool changed = false;
            const carplay::Canvas& c = hooks.paint(win_w, win_h, changed);
            carplay::RectF to;
            const auto over = hooks.overlay(to);
            if (changed || moving || over != last_over) gl.draw(c, changed, win_w, win_h, over, to);
            last_over = over;
            moving = moving || hooks.moving();
        }

        std::vector<pollfd> fds{{listener, POLLIN, 0}, {ConnectionNumber(d), POLLIN, 0}};
        if (win != None && touch.fd() >= 0) fds.push_back({touch.fd(), POLLIN, 0});
        if (owner >= 0) fds.push_back({owner, POLLIN, 0});
        for (const auto& c : clients) fds.push_back({c.fd, POLLIN, 0});
        ::poll(fds.data(), fds.size(), moving ? 16 : awake ? 100 : win != None ? 200 : 1000);
        if (win == None) touch.read(geo, 1, 1); // nothing old when the window opens
    }

    close_window();
    if (owner >= 0) ::close(owner);
    for (const auto& c : clients) ::close(c.fd);
    ::close(listener);
    ::unlink(cfg.socket.c_str());
    gl.close();
    XCloseDisplay(d);
    return true;
}

} // namespace models
