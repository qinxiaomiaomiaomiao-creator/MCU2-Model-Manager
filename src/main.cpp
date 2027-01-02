// The "车辆模型" app: other models for the car on the driving display, from repositories on GitHub and GitLab.
#include "manager.h"
#include "page.h"
#include "window.h"

#include "common/log.h"

#include <csignal>
#include <cstdio>
#include <unistd.h>

using namespace models;

namespace {
constexpr const char* kTag = "main";
std::atomic<bool> g_stop{false}, g_reload{false};
} // namespace

int main(int argc, char** argv) {
    std::string run = "/run/thirdparty/apviz-models", home = "/home/thirdparty/apviz-models";
    std::string builtin = "https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models";
    for (int i = 1; i < argc; i += 2) {
        const std::string a = argv[i], v = i + 1 < argc ? argv[i + 1] : "";
        if (a == "--run-dir" && !v.empty()) run = v;
        else if (a == "--home" && !v.empty()) home = v;
        else if (a == "--builtin" && !v.empty()) builtin = v;
        else { std::fprintf(stderr, "usage: %s [--home DIR] [--run-dir DIR] [--builtin LINK]\n", argv[0]); return 2; }
    }
    carplay::set_log_limit(512 * 1024);
    std::signal(SIGPIPE, SIG_IGN);
    for (const int s : {SIGTERM, SIGINT}) std::signal(s, [](int) { g_stop = true; });
    std::signal(SIGHUP, [](int) { g_reload = true; });

    ManagerConfig cfg;
    cfg.home = home + "/data";
    cfg.builtin = builtin;
    cfg.car.factory_dir = run + "/factory";
    cfg.look.work = run + "/look";
    Manager manager(cfg);
    manager.start();

    std::vector<std::string> spin;
    std::vector<std::pair<std::string, std::string>> shots;
    const std::string own = home + "/factory";
    for (const auto& f : list_dir(own)) if (f.rfind("spin_", 0) == 0) spin.push_back(own + "/" + f);
    for (const auto& [name, title] : {std::pair{"lights", "大灯"}, {"brake", "刹车"}, {"turn", "转向"}, {"reverse", "倒车"}, {"doors", "车门"}, {"flaps", "前后备箱"}}) {
        const std::string f = own + "/shot_" + name + ".jpg";
        if (exists(f)) shots.emplace_back(title, f);
    }
    Page::Actions act;
    act.opened = [&] { manager.check(false); manager.refresh_fullscreen(); };
    act.check = [&] { manager.check(true); };
    act.factory = [&] { manager.use_factory(); };
    act.cancel = [&] { manager.cancel(); };
    act.dismiss = [&] { manager.dismiss_message(); };
    act.refresh_fullscreen = [&] { manager.refresh_fullscreen(); };
    act.download = [&](const std::string& k) { manager.download(k); };
    act.use = [&](const std::string& k) { manager.use(k); };
    act.remove = [&](const std::string& k) { manager.remove(k); };
    act.pictures = [&](const std::string& k) { manager.pictures(k); };
    act.remove_source = [&](const std::string& id) { manager.remove_source(id); };
    act.enable_source = [&](const std::string& id, bool on) { manager.enable_source(id, on); };
    act.add_source = [&](const std::string& link, std::string& e) { return manager.add_source(link, e); };
    act.set_fullscreen = [&](bool on) { manager.set_fullscreen(on); };
    act.set_tire = [&](bool on) { manager.set_tire(on); };
    Page page(act, spin, shots);
    if (!page.load_font("/usr/share/fonts/noto/NotoSansCJKsc-Regular.otf")) LOGE(kTag, "no font");

    Snapshot shown;
    uint64_t drawn_at = 0;
    WindowHooks hooks;
    hooks.paint = [&](int w, int h, bool& changed) -> const carplay::Canvas& {
        const uint64_t now = carplay::now_ms();
        if (now - drawn_at > 3000) act.opened(); // it was off screen
        drawn_at = now;
        if (shown.version != manager.version()) shown = manager.snapshot();
        changed = page.draw(w, h, shown);
        return page.canvas();
    };
    hooks.touch = [&](float x, float y, bool down) { page.touch(x, y, down); };
    hooks.cancel = [&] { page.cancel(); };
    hooks.overlay = [&](carplay::RectF& to) { return page.overlay(to); };
    hooks.moving = [&] { return page.moving(); };

    std::thread reload([&] {
        while (!g_stop) {
            if (g_reload.exchange(false)) manager.reload();
            ::usleep(200000);
        }
    });
    WindowConfig wc;
    wc.name = "WebApp.tesla.apvizmodels";
    wc.geometry = "/opt/games/run/i2v/chromium.touch-WebApp.tesla.apvizmodels-cid.geometry";
    wc.socket = run + "/shell.sock";
    if (!run_window(wc, hooks, g_stop)) {
        LOGE(kTag, "no page; the chosen model stays");
        while (!g_stop) ::usleep(200000);
    }
    reload.join();
    manager.stop();
    LOGI(kTag, "ended");
    return 0;
}
