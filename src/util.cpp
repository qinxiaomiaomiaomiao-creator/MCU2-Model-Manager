#include "util.h"

#include "common/log.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace models {

std::string read_file(const std::string& path, size_t max) {
    std::string out;
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return out;
    char buf[65536];
    for (ssize_t n; out.size() < max && (n = ::read(fd, buf, sizeof(buf))) > 0;) out.append(buf, static_cast<size_t>(n));
    ::close(fd);
    if (out.size() > max) out.resize(max);
    return out;
}

bool write_file(const std::string& path, const std::string& data) {
    const std::string tmp = path + ".new";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    size_t at = 0;
    while (at < data.size()) {
        const ssize_t n = ::write(fd, data.data() + at, data.size() - at);
        if (n <= 0) break;
        at += static_cast<size_t>(n);
    }
    const bool ok = at == data.size() && ::fsync(fd) == 0;
    ::close(fd);
    if (ok && ::rename(tmp.c_str(), path.c_str()) == 0) return true;
    ::unlink(tmp.c_str());
    return false;
}

bool make_dirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') ::mkdir(path.substr(0, i).c_str(), 0755);
    }
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

void remove_tree(const std::string& path) {
    struct stat st{};
    if (::lstat(path.c_str(), &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) { ::unlink(path.c_str()); return; }
    if (DIR* d = ::opendir(path.c_str())) {
        while (const dirent* e = ::readdir(d)) {
            const std::string n = e->d_name;
            if (n != "." && n != "..") remove_tree(path + "/" + n);
        }
        ::closedir(d);
    }
    ::rmdir(path.c_str());
}

std::vector<std::string> list_dir(const std::string& path) {
    std::vector<std::string> out;
    if (DIR* d = ::opendir(path.c_str())) {
        while (const dirent* e = ::readdir(d)) if (e->d_name[0] != '.') out.push_back(e->d_name);
        ::closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool exists(const std::string& path) { return ::access(path.c_str(), F_OK) == 0; }

int64_t file_size(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 ? static_cast<int64_t>(st.st_size) : -1;
}

bool same_file(const std::string& a, const std::string& b) {
    struct stat x{}, y{};
    return ::stat(a.c_str(), &x) == 0 && ::stat(b.c_str(), &y) == 0 && x.st_dev == y.st_dev && x.st_ino == y.st_ino;
}

// --- SHA-256 (FIPS 180-4) ---

namespace {
constexpr uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
uint32_t rot(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
} // namespace

Sha256::Sha256() : h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19} {}

void Sha256::block(const uint8_t* p) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (rot(a, 7) ^ rot(a, 18) ^ (a >> 3)) + w[i - 7] + (rot(b, 17) ^ rot(b, 19) ^ (b >> 10));
    }
    std::copy(h_, h_ + 8, v);
    for (int i = 0; i < 64; ++i) {
        const uint32_t t1 = v[7] + (rot(v[4], 6) ^ rot(v[4], 11) ^ rot(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + kK[i] + w[i];
        const uint32_t t2 = (rot(v[0], 2) ^ rot(v[0], 13) ^ rot(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        for (int k = 7; k > 0; --k) v[k] = v[k - 1];
        v[4] += t1;
        v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; ++i) h_[i] += v[i];
}

void Sha256::add(const void* data, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    total_ += n;
    if (used_) {
        const size_t k = std::min(n, sizeof(buf_) - used_);
        std::memcpy(buf_ + used_, p, k);
        used_ += k;
        p += k;
        n -= k;
        if (used_ < sizeof(buf_)) return;
        block(buf_);
        used_ = 0;
    }
    for (; n >= 64; p += 64, n -= 64) block(p);
    if (n) std::memcpy(buf_, p, n);
    used_ = n;
}

std::string Sha256::hex() {
    const uint64_t bits = total_ * 8;
    const uint8_t one = 0x80, zero = 0;
    add(&one, 1);
    while (used_ != 56) add(&zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; ++i) len[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
    add(len, 8);
    char out[65];
    for (int i = 0; i < 8; ++i) std::snprintf(out + i * 8, 9, "%08x", h_[i]);
    return out;
}

std::string sha256(const std::string& data) {
    Sha256 s;
    s.add(data.data(), data.size());
    return s.hex();
}

std::string sha256_file(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return "";
    Sha256 s;
    std::vector<char> buf(1 << 18);
    ssize_t n;
    while ((n = ::read(fd, buf.data(), buf.size())) > 0) s.add(buf.data(), static_cast<size_t>(n));
    ::close(fd);
    return n < 0 ? "" : s.hex();
}

// --- Programs ---

int run(const std::vector<std::string>& args, const std::string& input, std::string* output, int timeout_ms,
        const std::atomic<bool>* cancel, const std::function<void()>& poll, bool with_errors) {
    int in[2], out[2];
    if (::pipe2(in, O_CLOEXEC) != 0) return -1;
    if (::pipe2(out, O_CLOEXEC) != 0) { ::close(in[0]); ::close(in[1]); return -1; }
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    const pid_t parent = ::getpid();
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::setpgid(0, 0);
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (::getppid() != parent) ::_exit(127);
        ::signal(SIGPIPE, SIG_DFL);
        ::dup2(in[0], 0);
        ::dup2(out[1], 1);
        if (with_errors) ::dup2(out[1], 2);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    ::close(in[0]);
    ::close(out[1]);
    if (pid < 0) { ::close(in[1]); ::close(out[0]); return -1; }
    ::fcntl(in[1], F_SETFL, O_NONBLOCK);
    ::fcntl(out[0], F_SETFL, O_NONBLOCK);
    const uint64_t end = carplay::now_ms() + static_cast<uint64_t>(timeout_ms);
    size_t sent = 0;
    int status = 0, code = -1;
    bool writing = true, open = true;
    for (;;) {
        if (writing) {
            if (sent < input.size()) {
                const ssize_t n = ::write(in[1], input.data() + sent, input.size() - sent);
                if (n > 0) sent += static_cast<size_t>(n);
                else if (errno != EAGAIN && errno != EINTR) sent = input.size();
            }
            if (sent >= input.size()) { ::close(in[1]); writing = false; }
        }
        char buf[4096];
        ssize_t n = 0;
        while (open && (n = ::read(out[0], buf, sizeof(buf))) > 0) {
            if (output && output->size() < (1u << 20)) output->append(buf, static_cast<size_t>(n));
        }
        if (open && n == 0) open = false;
        const pid_t done = ::waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            while (open && (n = ::read(out[0], buf, sizeof(buf))) > 0) if (output) output->append(buf, static_cast<size_t>(n));
            code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            break;
        }
        if ((cancel && *cancel) || carplay::now_ms() >= end) {
            ::kill(-pid, SIGKILL);
            ::kill(pid, SIGKILL);
            ::waitpid(pid, &status, 0);
            break;
        }
        if (poll) poll();
        pollfd p{out[0], static_cast<short>(open ? POLLIN : 0), 0};
        ::poll(&p, open ? 1 : 0, 30);
    }
    if (writing) ::close(in[1]);
    ::close(out[0]);
    return code;
}

bool safe_path(const std::string& p) {
    if (p.empty() || p.size() > 240 || p[0] == '/' || p.back() == '/') return false;
    for (const char c : p) if (static_cast<unsigned char>(c) < 0x21 || static_cast<unsigned char>(c) > 0x7e || std::strchr("\\\"'`:*?<>|$", c)) return false;
    for (size_t i = 0; i < p.size();) {
        const size_t e = std::min(p.find('/', i), p.size());
        const std::string part = p.substr(i, e - i);
        if (part.empty() || part == "." || part == "..") return false;
        i = e + 1;
    }
    return true;
}

// --- JSON ---

struct Json::Parser {
    const std::string& s;
    size_t i = 0;
    int depth = 0;

    void space() { while (i < s.size() && std::strchr(" \t\r\n", s[i]) && s[i]) ++i; }
    bool word(const char* w) {
        const size_t n = std::strlen(w);
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    static void utf8(std::string& o, uint32_t c) {
        if (c < 0x80) o += static_cast<char>(c);
        else if (c < 0x800) { o += static_cast<char>(0xC0 | c >> 6); o += static_cast<char>(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += static_cast<char>(0xE0 | c >> 12); o += static_cast<char>(0x80 | (c >> 6 & 63)); o += static_cast<char>(0x80 | (c & 63)); }
        else { o += static_cast<char>(0xF0 | c >> 18); o += static_cast<char>(0x80 | (c >> 12 & 63)); o += static_cast<char>(0x80 | (c >> 6 & 63)); o += static_cast<char>(0x80 | (c & 63)); }
    }
    bool hex4(uint32_t& v) {
        if (i + 4 > s.size()) return false;
        v = 0;
        for (int k = 0; k < 4; ++k, ++i) {
            if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
            v = v * 16 + static_cast<uint32_t>(std::isdigit(static_cast<unsigned char>(s[i])) ? s[i] - '0' : (s[i] | 32) - 'a' + 10);
        }
        return true;
    }
    bool string(std::string& o) {
        if (i >= s.size() || s[i] != '"') return false;
        for (++i; i < s.size() && s[i] != '"';) {
            if (static_cast<unsigned char>(s[i]) < 0x20) return false;
            if (s[i] != '\\') { o += s[i++]; continue; }
            if (++i >= s.size()) return false;
            const char c = s[i++];
            const char* from = "\"\\/bfnrt";
            const char* at = std::strchr(from, c);
            if (c == 'u') {
                uint32_t v = 0, lo = 0;
                if (!hex4(v)) return false;
                if (v >= 0xD800 && v < 0xDC00 && word("\\u")) {
                    if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                    v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
                }
                utf8(o, v);
            } else if (c && at) {
                o += "\"\\/\b\f\n\r\t"[at - from];
            } else {
                return false;
            }
        }
        if (i >= s.size()) return false;
        ++i;
        return true;
    }
    bool value(Json& o) {
        space();
        if (i >= s.size() || ++depth > 32) return false;
        const char c = s[i];
        bool ok = true;
        if (c == '{' || c == '[') {
            const char end = c == '{' ? '}' : ']';
            o.type_ = c == '{' ? Type::Object : Type::Array;
            ++i;
            space();
            if (i < s.size() && s[i] == end) { ++i; --depth; return true; }
            for (;;) {
                if (c == '{') {
                    space();
                    std::string key;
                    if (!string(key)) return false;
                    space();
                    if (i >= s.size() || s[i++] != ':') return false;
                    o.keys_.push_back(key);
                }
                o.items_.emplace_back();
                if (!value(o.items_.back())) return false;
                space();
                if (i >= s.size()) return false;
                const char n = s[i++];
                if (n == end) break;
                if (n != ',') return false;
            }
        } else if (c == '"') {
            o.type_ = Type::String;
            ok = string(o.str_);
        } else if (word("true")) {
            o = Json(true);
        } else if (word("false")) {
            o = Json(false);
        } else if (word("null")) {
            o = Json();
        } else {
            if (c != '-' && !std::isdigit(static_cast<unsigned char>(c))) return false;
            size_t e = i;
            while (e < s.size() && s[e] && std::strchr("+-.eE0123456789", s[e])) ++e;
            char* stop = nullptr;
            const std::string t = s.substr(i, e - i);
            o = Json(std::strtod(t.c_str(), &stop));
            ok = *stop == 0;
            i = e;
        }
        --depth;
        return ok;
    }
};

bool Json::parse(const std::string& text, Json& out) {
    out = Json();
    Parser p{text};
    if (!p.value(out)) return false;
    p.space();
    return p.i == text.size();
}

const Json& Json::operator[](const std::string& key) const {
    static const Json none;
    for (size_t i = 0; i < keys_.size(); ++i) if (keys_[i] == key) return items_[i];
    return none;
}

Json& Json::set(const std::string& key, Json v) {
    for (size_t i = 0; i < keys_.size(); ++i) if (keys_[i] == key) { items_[i] = std::move(v); return *this; }
    keys_.push_back(key);
    items_.push_back(std::move(v));
    return *this;
}

std::string Json::dump() const {
    const auto quote = [](const std::string& s) {
        std::string o = "\"";
        for (const char c : s) {
            char b[8];
            if (c == '"' || c == '\\') { o += '\\'; o += c; }
            else if (static_cast<unsigned char>(c) < 0x20) { std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
            else o += c;
        }
        return o + "\"";
    };
    switch (type_) {
        case Type::Null: return "null";
        case Type::Bool: return num_ != 0 ? "true" : "false";
        case Type::String: return quote(str_);
        case Type::Number: {
            char b[40];
            std::snprintf(b, sizeof(b), num_ == std::floor(num_) && std::fabs(num_) < 1e15 ? "%.0f" : "%.17g", num_);
            return b;
        }
        default: break;
    }
    std::string o = type_ == Type::Array ? "[" : "{";
    for (size_t i = 0; i < items_.size(); ++i) {
        if (i) o += ",";
        if (type_ == Type::Object) o += quote(keys_[i]) + ":";
        o += items_[i].dump();
    }
    return o + (type_ == Type::Array ? "]" : "}");
}

} // namespace models
