// The app without its page, to try things by hand: test_cli HOME [settings...] -- commands...
//   package=, factory=, log=, sv=, gear=, builtin=     check, add LINK, download ID, use ID, factory, list
#include "manager.h"

#include "common/log.h"

#include <cstdio>
#include <unistd.h>

using namespace models;

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    ManagerConfig c;
    c.home = argv[1];
    c.builtin = "https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models";
    int i = 2;
    for (; i < argc && std::string(argv[i]) != "--"; ++i) {
        const std::string a = argv[i], k = a.substr(0, a.find('=')), v = a.substr(a.find('=') + 1);
        if (k == "package") c.car.package = v;
        else if (k == "factory") c.car.factory_dir = v;
        else if (k == "log") c.car.log_dir = v;
        else if (k == "sv") { if (v != "real") c.car.restart = {v}, c.car.status = {}; }
        else if (k == "gear") c.car.gear = {"echo", v};
        else if (k == "builtin") c.builtin = v;
        else return 2;
    }
    Manager m(c);
    m.start();
    const auto wait = [&] { do ::usleep(20000); while (!m.idle()); };
    wait();
    for (++i; i < argc; ++i) {
        const std::string a = argv[i], v = i + 1 < argc ? argv[i + 1] : "";
        const uint64_t t = carplay::now_ms();
        const auto key = [&] { for (const auto& x : m.snapshot().models) if (x.key.substr(13) == v) return x.key; return std::string("?"); };
        std::string e;
        if (a == "check") m.check(true);
        else if (a == "add") { if (!m.add_source(v, e)) std::printf("add: %s\n", e.c_str()); ++i; }
        else if (a == "download") { m.download(key()); ++i; }
        else if (a == "pictures") { m.pictures(key()); ++i; }
        else if (a == "use") { m.use(key()); ++i; }
        else if (a == "factory") m.use_factory();
        wait();
        const Snapshot s = m.snapshot();
        std::printf("%s %s: %.1f s, %s\n", a.c_str(), v.c_str(), static_cast<double>(carplay::now_ms() - t) / 1000, s.message.c_str());
        for (const auto& x : s.sources) std::printf("  repository %s: %s\n", x.link.c_str(), x.status.c_str());
        for (const auto& x : s.models) std::printf("  model %s %s state %d active %d pictures %zu+%zu%s %s\n", x.name.c_str(), x.version.c_str(), static_cast<int>(x.state), x.active, x.spin.size(), x.shots.size(), x.pictures ? " (all)" : "", x.unfit.c_str());
        std::fflush(stdout);
    }
}
