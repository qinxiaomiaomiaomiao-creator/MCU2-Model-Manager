#include "car.h"

#include "util.h"

#include "common/log.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <elf.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

namespace models {

namespace {
constexpr const char* kTag = "car";

std::vector<std::string> with(std::vector<std::string> a, const std::vector<std::string>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
std::string word_after(const std::string& log, const std::string& key) {
    const size_t p = log.rfind(key);
    if (p == std::string::npos) return "";
    size_t b = p + key.size();
    while (b < log.size() && log[b] == ' ') ++b;
    size_t e = b;
    while (e < log.size() && (std::isalnum(static_cast<unsigned char>(log[e])) || log[e] == '_')) ++e;
    return log.substr(b, e - b);
}

double frame_rate(const std::string& line, size_t from) {
    constexpr char label[] = "avg frame rate:";
    const size_t pos = line.find(label, from);
    if (pos == std::string::npos) return 0;
    const size_t start = line.find_first_not_of(" \t", pos + sizeof(label) - 1);
    if (start == std::string::npos) return 0;
    const size_t end = line.find_first_of(" \t\r,;]", start);
    const std::string value = line.substr(start, end - start);
    if (value.empty() || value.find_first_not_of("0123456789.") != std::string::npos || value.back() == '.') return 0;
    char* tail;
    const double sample = std::strtod(value.c_str(), &tail);
    return !*tail && sample > 0 && std::isfinite(sample) ? sample : 0;
}
} // namespace

Gear parse_gear(const std::string& text) {
    std::string t;
    for (const char c : text) if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') t += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        else if (!t.empty() && t.back() != ' ') t += ' ';
    while (!t.empty() && t.back() == ' ') t.pop_back();
    const size_t sp = t.rfind(' ');
    if (sp != std::string::npos) t.erase(0, sp + 1); // the value is the last word
    const size_t us = t.rfind('_');
    if (us != std::string::npos) t.erase(0, us + 1);
    if (t == "P" || t == "PARK") return Gear::Park;
    if (t == "R" || t == "N" || t == "D" || t == "REVERSE" || t == "NEUTRAL" || t == "DRIVE") return Gear::Other;
    return Gear::Unknown;
}

bool parse_cluster_fullscreen(const std::string& text) {
    std::string t;
    for (const char c : text) if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') t += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        else if (!t.empty() && t.back() != ' ') t += ' ';
    while (!t.empty() && t.back() == ' ') t.pop_back();
    const size_t sp = t.rfind(' ');
    if (sp != std::string::npos) t.erase(0, sp + 1);
    return t == "EXPANDED";
}

void read_vehicle(const std::string& log, Vehicle& v) {
    const std::string c = word_after(log, "load_ego:"), w = word_after(log, "set_wheel_type_by_gtw_name:");
    if (!c.empty()) v.car = c;
    if (!w.empty()) v.wheel = w;
}

void StartCheck::add(const std::string& text) {
    rest_ += text;
    for (size_t e; (e = rest_.find('\n')) != std::string::npos; rest_.erase(0, e + 1)) line(rest_.substr(0, e));
}

void StartCheck::line(const std::string& l) {
    const size_t load = l.rfind("Loading ego model");
    if (load != std::string::npos) {
        loaded_ = true;
        fps_ = 0;
    }
    if (loaded_ && l.find("drawn frames") != std::string::npos) frames_ = true;
    if (loaded_) {
        const double sample = frame_rate(l, load == std::string::npos ? 0 : load);
        if (sample) fps_ = sample;
    }
    if (!trouble_.empty()) return;
    std::string low = l;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (low.find("error") == std::string::npos && low.find("fail") == std::string::npos && low.find("can't") == std::string::npos &&
        low.find("cannot") == std::string::npos && low.find("no loader") == std::string::npos) return;
    for (const auto& f : ours_) if (l.find(f) != std::string::npos) { trouble_ = l; return; }
}

std::string Car::factory() const { return cfg_.factory_dir + cfg_.package.substr(cfg_.package.rfind('/')); }

bool Car::prepare() {
    // A plain bind mount of the folder does not take along what is mounted on files inside it.
    if (exists(factory())) return true;
    make_dirs(cfg_.factory_dir);
    const std::string dir = cfg_.package.substr(0, cfg_.package.rfind('/'));
    if (run(with(cfg_.mount, {"--bind", dir, cfg_.factory_dir}), "", nullptr, 10000) == 0 && exists(factory())) return true;
    LOGE(kTag, "the car's own package cannot be reached");
    return false;
}

bool Car::covered() const { return exists(factory()) && !same_file(cfg_.package, factory()); }
bool Car::shows(const std::string& pack) const { return same_file(cfg_.package, pack); }

Gear Car::gear() const {
    std::string out;
    if (cfg_.gear.empty() || run(cfg_.gear, "", &out, 2000) != 0) return Gear::Unknown;
    return parse_gear(out);
}

bool Car::fullscreen() const {
    std::string out;
    if (cfg_.cluster_state.empty() || run(cfg_.cluster_state, "", &out, 2000) != 0) return false;
    return parse_cluster_fullscreen(out);
}

bool Car::set_fullscreen(bool on) const {
    if (cfg_.cluster_request.empty()) return false;
    std::string out;
    const int rc = run(with(cfg_.cluster_request, {on ? "Expanded" : "Collapsed"}), "", &out, 2000);
    if (rc != 0) LOGW(kTag, "set fullscreen(%d) failed (%d): %s", on ? 1 : 0, rc, out.c_str());
    return rc == 0;
}

namespace {
// The parts of a 64-bit library file that are needed here. Every read is checked against the file's size.
class Library {
public:
    Library(const uint8_t* base, size_t size) : base_(base), size_(size) {
        const auto* eh = at<Elf64_Ehdr>(0);
        if (!eh || std::memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS64 || eh->e_machine != EM_X86_64) return;
        ph_ = at<Elf64_Phdr>(eh->e_phoff, eh->e_phnum);
        sh_ = at<Elf64_Shdr>(eh->e_shoff, eh->e_shnum);
        if (!ph_ || !sh_) return;
        phnum_ = eh->e_phnum;
        shnum_ = eh->e_shnum;
        for (size_t i = 0; i < shnum_; ++i) {
            if (sh_[i].sh_type != SHT_DYNSYM || sh_[i].sh_link >= shnum_) continue;
            const Elf64_Shdr& str = sh_[sh_[i].sh_link];
            sym_count_ = sh_[i].sh_size / sizeof(Elf64_Sym);
            sym_ = at<Elf64_Sym>(sh_[i].sh_offset, sym_count_);
            str_ = at<char>(str.sh_offset, str.sh_size);
            str_size_ = str.sh_size;
            break;
        }
    }
    bool ok() const { return sym_ && str_; }

    const uint8_t* code(uint64_t va, uint64_t len) const {
        for (size_t i = 0; i < phnum_; ++i) {
            if (ph_[i].p_type == PT_LOAD && va >= ph_[i].p_vaddr && len <= ph_[i].p_filesz && va - ph_[i].p_vaddr <= ph_[i].p_filesz - len)
                return at<uint8_t>(ph_[i].p_offset + (va - ph_[i].p_vaddr), len);
        }
        return nullptr;
    }
    bool writable(uint64_t va, uint64_t len) const {
        for (size_t i = 0; i < phnum_; ++i) {
            if (ph_[i].p_type == PT_LOAD && (ph_[i].p_flags & PF_W) && va >= ph_[i].p_vaddr && len <= ph_[i].p_memsz && va - ph_[i].p_vaddr <= ph_[i].p_memsz - len) return true;
        }
        return false;
    }
    const Elf64_Sym* function(const char* name) const {
        for (size_t i = 0; i < sym_count_; ++i) if (sym_[i].st_value && named(sym_[i], name)) return &sym_[i];
        return nullptr;
    }
    // Does this address hold the jump to a function of another library?
    bool jumps_to(uint64_t va, const char* name) const {
        const uint8_t* p = code(va, 6);
        if (!p || p[0] != 0xff || p[1] != 0x25) return false; // jmp *slot(%rip)
        const uint64_t slot = relative(va + 6, p + 2);
        for (size_t i = 0; i < shnum_; ++i) {
            if (sh_[i].sh_type != SHT_RELA) continue;
            const size_t n = sh_[i].sh_size / sizeof(Elf64_Rela);
            const auto* r = at<Elf64_Rela>(sh_[i].sh_offset, n);
            for (size_t k = 0; r && k < n; ++k) {
                if (r[k].r_offset != slot) continue;
                const uint64_t sym = ELF64_R_SYM(r[k].r_info);
                return sym < sym_count_ && named(sym_[sym], name);
            }
        }
        return false;
    }
    static uint64_t relative(uint64_t next, const uint8_t* d32) {
        int32_t d = 0;
        std::memcpy(&d, d32, 4);
        return next + static_cast<uint64_t>(static_cast<int64_t>(d));
    }

private:
    template <class T> const T* at(uint64_t off, uint64_t count = 1) const {
        if (off > size_ || count > (size_ - off) / sizeof(T)) return nullptr;
        return reinterpret_cast<const T*>(base_ + off);
    }
    bool named(const Elf64_Sym& s, const char* name) const {
        const size_t n = std::strlen(name) + 1;
        return s.st_name < str_size_ && n <= str_size_ - s.st_name && std::memcmp(str_ + s.st_name, name, n) == 0;
    }

    const uint8_t* base_;
    size_t size_;
    const Elf64_Phdr* ph_ = nullptr;
    const Elf64_Shdr* sh_ = nullptr;
    size_t phnum_ = 0, shnum_ = 0, sym_count_ = 0, str_size_ = 0;
    const Elf64_Sym* sym_ = nullptr;
    const char* str_ = nullptr;
};

// 2026.26: reading the setting is compiled into the function, which keeps "was read" and the result:
//   cmpb $0,init(%rip); je; movzbl value(%rip),%eax; test %al,%al
bool find_cached(const Library& lib, const Elf64_Sym& fn, FullscreenSwitches::Slot& slot) {
    const uint8_t* c = lib.code(fn.st_value, fn.st_size);
    for (uint64_t k = 0; c && k + 18 <= fn.st_size; ++k) {
        if (c[k] != 0x80 || c[k + 1] != 0x3d || c[k + 6] != 0x00 || c[k + 7] != 0x74 || c[k + 9] != 0x0f || c[k + 10] != 0xb6 ||
            c[k + 11] != 0x05 || c[k + 16] != 0x84 || c[k + 17] != 0xc0) continue;
        slot.init = Library::relative(fn.st_value + k + 7, c + k + 2);
        slot.value = Library::relative(fn.st_value + k + 16, c + k + 12);
        return lib.writable(slot.init, 1) && lib.writable(slot.value, 1);
    }
    return false;
}

// 2025.45: asks the setting itself each time, nothing is kept:
//   lea setting(%rip),%rdi; call ConfigBoolValue::value(); test %al,%al
constexpr uint64_t kSettingSize = 0x28; // as much of it as is looked at, see plain_setting()
bool find_setting(const Library& lib, const Elf64_Sym& fn, FullscreenSwitches::Slot& slot) {
    const uint8_t* c = lib.code(fn.st_value, fn.st_size);
    int found = 0;
    for (uint64_t k = 0; c && k + 14 <= fn.st_size; ++k) {
        if (c[k] != 0x48 || c[k + 1] != 0x8d || c[k + 2] != 0x3d || c[k + 7] != 0xe8 || c[k + 12] != 0x84 || c[k + 13] != 0xc0) continue;
        if (!lib.jumps_to(Library::relative(fn.st_value + k + 12, c + k + 8), "_ZN15ConfigBoolValue5valueEv")) continue;
        slot.value = Library::relative(fn.st_value + k + 7, c + k + 3);
        ++found;
    }
    return found == 1 && lib.writable(slot.value, kSettingSize);
}

// A setting starts with its value and its default, both QVariant (8 bytes of data, then the type; 1 = bool).
// At 0x24 is where else it may be looked up; 0 = nowhere, only then is the value here the one that counts.
bool plain_setting(const uint8_t* p) {
    uint32_t type = 0, fallback = 0, lookup = 0;
    std::memcpy(&type, p + 0x08, 4);
    std::memcpy(&fallback, p + 0x18, 4);
    std::memcpy(&lookup, p + 0x24, 4);
    return p[0] <= 1 && type == 1 && fallback == 1 && lookup == 0;
}

pid_t find_qtcar_pid() {
    DIR* d = ::opendir("/proc");
    if (!d) return -1;
    pid_t found = -1;
    while (const dirent* e = ::readdir(d)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        const std::string comm = read_file(std::string("/proc/") + e->d_name + "/comm", 64);
        if (comm == "QtCar\n" || comm == "QtCar") {
            found = static_cast<pid_t>(std::atoi(e->d_name));
            break;
        }
    }
    ::closedir(d);
    return found;
}

uint64_t find_lib_base(pid_t pid, const char* substr) {
    const std::string maps = read_file("/proc/" + std::to_string(pid) + "/maps", 2 << 20);
    size_t pos = 0;
    while (pos < maps.size()) {
        size_t end = maps.find('\n', pos);
        if (end == std::string::npos) end = maps.size();
        const std::string line = maps.substr(pos, end - pos);
        if (line.find(substr) != std::string::npos) return std::strtoull(line.c_str(), nullptr, 16);
        pos = end + 1;
    }
    return 0;
}

bool read_proc(pid_t pid, uint64_t addr, uint8_t* to, size_t n) {
    // Not process_vm_readv: the car's kernel is built without it.
    const int fd = ::open(("/proc/" + std::to_string(pid) + "/mem").c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const ssize_t got = ::pread(fd, to, n, static_cast<off_t>(addr));
    ::close(fd);
    return got == static_cast<ssize_t>(n);
}

bool write_proc_byte(pid_t pid, uint64_t addr, uint8_t val) {
    const std::string p = "/proc/" + std::to_string(pid) + "/mem";
    const int fd = ::open(p.c_str(), O_RDWR | O_CLOEXEC);
    if (fd >= 0) {
        const ssize_t n = ::pwrite(fd, &val, 1, static_cast<off_t>(addr));
        ::close(fd);
        if (n == 1) return true;
    }
    iovec local{&val, 1};
    iovec remote{reinterpret_cast<void*>(addr), 1};
    return ::process_vm_writev(pid, &local, 1, &remote, 1, 0) == 1;
}
} // namespace

FullscreenSwitches find_fullscreen_switches(const uint8_t* data, size_t size) {
    FullscreenSwitches out;
    const Library lib(data, size);
    if (!lib.ok()) return out;
    const Elf64_Sym* fn[2] = {lib.function("_ZN12VehicleUtils28supportsExtendedAutopilotVizEv"),
                              lib.function("_ZN12VehicleUtils45allowExtendedAutopilotVizForCurrentShiftStateEv")};
    if (!fn[0] || !fn[1]) return out;
    FullscreenSwitches t;
    if (find_cached(lib, *fn[0], t.slots[0]) && find_cached(lib, *fn[1], t.slots[1])) {
        t.kind = Fullscreen::Opens;
        return t;
    }
    t = {};
    if (find_setting(lib, *fn[0], t.slots[0]) && find_setting(lib, *fn[1], t.slots[1])) {
        t.kind = Fullscreen::ByHand;
        return t;
    }
    return out;
}

bool write_fullscreen_switches(pid_t pid, uint64_t base, const FullscreenSwitches& found, bool on) {
    if (found.kind == Fullscreen::ByHand) {
        for (const auto& sl : found.slots) {
            uint8_t now[kSettingSize];
            if (!read_proc(pid, base + sl.value, now, sizeof(now)) || !plain_setting(now)) return false;
        }
    } else if (found.kind != Fullscreen::Opens) {
        return false;
    }
    for (const auto& sl : found.slots) {
        if (found.kind == Fullscreen::Opens && !write_proc_byte(pid, base + sl.init, 1)) return false;
        if (!write_proc_byte(pid, base + sl.value, on ? 1 : 0)) return false;
    }
    return true;
}

Fullscreen Car::fullscreen_kind() {
    if (cfg_.unlock_hook) return cfg_.hook_kind;
    if (switches_.kind != Fullscreen::Unknown) return switches_.kind;
    const int fd = ::open(cfg_.qtcar_lib.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st{};
    void* map = MAP_FAILED;
    if (fd >= 0 && ::fstat(fd, &st) == 0 && st.st_size > 0) map = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    if (fd >= 0) ::close(fd);
    if (map == MAP_FAILED) {
        LOGW(kTag, "cannot read %s", cfg_.qtcar_lib.c_str());
        switches_.kind = Fullscreen::Unsupported;
        return switches_.kind;
    }
    switches_ = find_fullscreen_switches(static_cast<const uint8_t*>(map), static_cast<size_t>(st.st_size));
    ::munmap(map, static_cast<size_t>(st.st_size));
    const auto& sl = switches_.slots;
    if (switches_.kind == Fullscreen::Unsupported) LOGW(kTag, "fullscreen: this car's software is not one of the known ones");
    else LOGI(kTag, "fullscreen: %s, settings at 0x%llx and 0x%llx",
              switches_.kind == Fullscreen::Opens ? "opens by itself (as in 2026.26)" : "does not open by itself, the user has to drag it (as in 2025.45)",
              static_cast<unsigned long long>(sl[0].value), static_cast<unsigned long long>(sl[1].value));
    return switches_.kind;
}

bool Car::set_fullscreen_unlock(bool on) {
    if (cfg_.unlock_hook) return cfg_.unlock_hook(on);
    if (fullscreen_kind() == Fullscreen::Unsupported) return false;
    const pid_t pid = find_qtcar_pid();
    if (pid <= 0) { LOGW(kTag, "QtCar process not found"); return false; }
    const uint64_t base = find_lib_base(pid, "libQtCarGUI.so");
    if (!base) { LOGW(kTag, "libQtCarGUI.so not mapped in QtCar (%d)", static_cast<int>(pid)); return false; }
    if (!write_fullscreen_switches(pid, base, switches_, on)) {
        LOGW(kTag, "failed to update the fullscreen settings of QtCar (pid=%d)", static_cast<int>(pid));
        return false;
    }
    LOGI(kTag, "QtCar fullscreen unlock: %s (pid=%d)", on ? "on" : "off", static_cast<int>(pid));
    return true;
}

Vehicle Car::vehicle() const {
    Vehicle v;
    std::string all;
    for (const auto& f : list_dir(cfg_.log_dir)) if (f[0] == '@') all += read_file(cfg_.log_dir + "/" + f, 4 << 20); // older ones, in order
    read_vehicle(all, v);
    read_vehicle(read_file(cfg_.log_dir + "/current", 8 << 20), v);
    return v;
}

bool Car::uncover() {
    for (int i = 0; i < 8 && covered(); ++i) {
        // The renderer still has the old one open: it is taken away now and goes when it is closed.
        if (run(with(cfg_.umount, {"-l", cfg_.package}), "", nullptr, 10000) != 0) break;
    }
    return !covered();
}

bool Car::cover(const std::string& pack) {
    if (!uncover()) return false;
    return run(with(cfg_.mount, {"--bind", pack, cfg_.package}), "", nullptr, 10000) == 0 && shows(pack);
}

std::string Car::restart(const std::vector<std::string>& ours, const std::function<bool()>& stop,
                         const std::function<void()>& paused, double* fps_out) const {
    const std::string log = cfg_.log_dir + "/current";
    int fd = ::open(log.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) ::lseek(fd, 0, SEEK_END);
    std::string out;
    if (run(cfg_.restart, "", &out, 30000) != 0) LOGW(kTag, "restart of the renderer: %s", out.c_str()); // the log decides
    StartCheck check(ours);
    uint64_t begin = carplay::now_ms(), shown = 0, asked = 0, last = begin;
    bool frozen = false;
    std::string problem;
    for (;;) {
        char buf[16384];
        ssize_t n;
        while (fd >= 0 && (n = ::read(fd, buf, sizeof(buf))) > 0) check.add(std::string(buf, static_cast<size_t>(n)));
        struct stat a{}, b{};
        if (::stat(log.c_str(), &b) == 0 && (fd < 0 || (::fstat(fd, &a) == 0 && a.st_ino != b.st_ino))) { // a new log was begun
            if (fd >= 0) ::close(fd);
            fd = ::open(log.c_str(), O_RDONLY | O_CLOEXEC);
            continue;
        }
        const uint64_t now = carplay::now_ms();
        if (now - asked >= 1000) {
            asked = now;
            std::string s;
            const bool was = frozen;
            frozen = !cfg_.status.empty() && run(cfg_.status, "", &s, 2000) == 0 && s.find("paused") != std::string::npos;
            if (frozen && !was) {
                LOGI(kTag, "the renderer is paused, the screen is off");
                if (paused) paused();
            }
        }
        if (frozen) {
            begin += now - last;
            if (shown) shown += now - last;
        }
        last = now;
        if (!check.trouble().empty()) { problem = check.trouble(); break; }
        if (check.shown() && !shown) shown = now;
        if (shown && now - shown >= static_cast<uint64_t>(cfg_.settle_ms)) break;
        if (!shown && now - begin >= static_cast<uint64_t>(cfg_.start_ms)) { problem = "the renderer did not show the car"; break; }
        if (stop && stop()) { problem = "stopped"; break; }
        ::usleep(100000);
    }
    if (fd >= 0) ::close(fd);
    if (fps_out) *fps_out = problem.empty() ? check.fps() : 0;
    if (!problem.empty()) LOGE(kTag, "%s", problem.c_str());
    else LOGI(kTag, "the car is shown, %llu ms after the restart", static_cast<unsigned long long>(shown - begin));
    return problem;
}

} // namespace models
