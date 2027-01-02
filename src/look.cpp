#include "look.h"
#include "util.h"
#include "common/log.h"

#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace models {
namespace {
constexpr const char* kTag = "look";

std::vector<std::string> with(std::vector<std::string> a, const std::vector<std::string>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
bool store(const std::string& path, const std::string& data) { // for the car's own programs to read
    return write_file(path, data) && ::chmod(path.c_str(), 0644) == 0;
}
} // namespace

bool tire_picture(const std::string& file) {
    const std::string d = read_file(file, 2 << 20);
    return d.size() > 33 && d.compare(0, 16, std::string("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16)) == 0 &&
           d.compare(16, 10, std::string("\0\0\x02\x58\0\0\x01\xf4\x08\x06", 10)) == 0;
}

bool Look::mounted(const std::string& path) const {
    std::istringstream in(read_file(cfg_.mounts));
    for (std::string line; std::getline(in, line);) {
        const size_t a = line.find(' '), b = line.find(' ', a + 1);
        if (a != std::string::npos && b != std::string::npos && line.compare(a + 1, b - a - 1, path) == 0) return true;
    }
    return false;
}

bool Look::uncover(const std::string& path) const {
    for (int i = 0; i < 8 && mounted(path); ++i) if (run(with(cfg_.umount, {"-l", path}), "", nullptr, 10000) != 0) break;
    return !mounted(path);
}

bool Look::cover(const std::string& path, const std::string& by) const {
    return uncover(path) && run(with(cfg_.mount, {"--bind", by, path}), "", nullptr, 10000) == 0 && mounted(path);
}

std::vector<std::string> Look::targets(const char* light) const {
    std::vector<std::string> out;
    if (cfg_.work.empty()) return out;
    for (const auto& d : list_dir(cfg_.renders)) {
        const std::string f = cfg_.renders + "/" + d + "/" + light + "/TrackMode.png";
        if (d.find_first_of(" \\\t\n") == std::string::npos && exists(f) && out.size() < 16) out.push_back(f);
    }
    return out;
}

bool Look::set_pictures(const std::string& day, const std::string& night, bool* changed) const {
    if (changed) *changed = false;
    if (!day.empty() && (!tire_picture(day) || !tire_picture(night) || !make_dirs(cfg_.work + "/tire"))) return false;
    bool good = true;
    int n = 0;
    for (const auto& [light, file] : {std::pair{"day", day}, {"night", night}}) for (const auto& t : targets(light)) {
        const std::string data = file.empty() ? "" : read_file(file, 2 << 20);
        if (file.empty() ? !mounted(t) : mounted(t) && read_file(t, 2 << 20) == data) { ++n; continue; } // it is there already
        if (changed) *changed = true;
        good = uncover(t) && good;
        // One copy each: should the car draw its picture again meanwhile, it writes into the copy.
        const std::string copy = cfg_.work + "/tire/" + std::to_string(n++) + ".png";
        if (!file.empty()) good = good && store(copy, data) && cover(t, copy);
    }
    if (day.empty() || (good && n)) return good;
    set_pictures("", "");
    return false;
}

bool Look::restart_ui(const std::function<bool()>& stop, const std::function<bool()>& allowed) const {
    using carplay::now_ms;
    const auto pid = [&] { std::string s; return run(cfg_.pid, "", &s, 2000) == 0 ? s : std::string(); };
    const std::string old = pid();
    if (!allowed() || stop()) return false; // checking the old pid can itself take two seconds
    if (run(cfg_.restart, "", nullptr, 30000) != 0) LOGW(kTag, "restart of the centre display"); // what runs then decides
    std::string now;
    const uint64_t begin = now_ms();
    for (uint64_t since = begin; now_ms() - begin < static_cast<uint64_t>(cfg_.start_ms); ::usleep(200000)) {
        if (stop && stop()) return false;
        const std::string p = pid();
        if (p != now || p.empty() || p == old) { now = p; since = now_ms(); }
        else if (now_ms() - since >= static_cast<uint64_t>(cfg_.settle_ms)) return true;
    }
    LOGE(kTag, "the centre display did not come back");
    return false;
}

} // namespace models
