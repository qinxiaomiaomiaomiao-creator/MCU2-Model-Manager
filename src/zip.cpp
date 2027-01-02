#include "zip.h"

#include "util.h"

#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

namespace models {

namespace {
uint16_t u16(const char* p) { return static_cast<uint16_t>(static_cast<uint8_t>(p[0]) | static_cast<uint8_t>(p[1]) << 8); }
uint32_t u32(const char* p) { return u16(p) | static_cast<uint32_t>(u16(p + 2)) << 16; }
void put16(std::string& s, uint32_t v) { s += static_cast<char>(v); s += static_cast<char>(v >> 8); }
void put32(std::string& s, uint32_t v) { put16(s, v & 0xffff); put16(s, v >> 16); }

bool read_at(int fd, uint64_t at, char* p, size_t n) {
    while (n) {
        const ssize_t k = ::pread(fd, p, n, static_cast<off_t>(at));
        if (k <= 0) return false;
        p += k;
        at += static_cast<uint64_t>(k);
        n -= static_cast<size_t>(k);
    }
    return true;
}

constexpr uint32_t kDosDate = 0x21; // 1980-01-01: the same input gives the same file

void put_fields(std::string& s, const Zip::Entry& e, const std::string& name) {
    put16(s, 20);
    put16(s, 0x800);
    put16(s, e.method);
    put16(s, 0);
    put16(s, kDosDate);
    put32(s, e.crc);
    put32(s, e.packed);
    put32(s, e.size);
    put16(s, static_cast<uint32_t>(name.size()));
    put16(s, 0);
}

// Writes and hashes.
class Out {
public:
    explicit Out(const std::string& path) : fd_(::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)) {}
    ~Out() { if (fd_ >= 0) ::close(fd_); }
    bool ok() const { return fd_ >= 0 && good_; }
    uint64_t at() const { return at_; }
    void write(const char* p, size_t n) {
        hash_.add(p, n);
        at_ += n;
        while (n && ok()) {
            const ssize_t k = ::write(fd_, p, n);
            if (k <= 0) { good_ = false; return; }
            p += k;
            n -= static_cast<size_t>(k);
        }
    }
    void write(const std::string& s) { write(s.data(), s.size()); }
    std::string finish() {
        if (!ok() || at_ > 0xfffffffeull || ::fsync(fd_) != 0) return "";
        ::fchmod(fd_, 0644);
        const int r = ::close(fd_);
        fd_ = -1;
        return r == 0 ? hash_.hex() : "";
    }

private:
    int fd_;
    bool good_ = true;
    uint64_t at_ = 0;
    Sha256 hash_;
};

void put_member(Out& o, std::string& dir, const ZipMember& m, const std::string& raw) {
    std::string head, d;
    put32(head, 0x04034b50);
    put_fields(head, m.entry, m.name);
    head += m.name;
    put32(d, 0x02014b50);
    put16(d, 0x314); // unix
    put_fields(d, m.entry, m.name);
    put16(d, 0);
    put16(d, 0);
    put16(d, 0);
    put32(d, 0100644u << 16);
    put32(d, static_cast<uint32_t>(o.at()));
    d += m.name;
    dir += d;
    o.write(head);
    o.write(raw);
}

void put_end(Out& o, const std::string& dir, size_t count) {
    std::string e;
    const uint32_t at = static_cast<uint32_t>(o.at());
    put32(e, 0x06054b50);
    put32(e, 0);
    put16(e, static_cast<uint32_t>(count));
    put16(e, static_cast<uint32_t>(count));
    put32(e, static_cast<uint32_t>(dir.size()));
    put32(e, at);
    put16(e, 0);
    o.write(dir);
    o.write(e);
}
} // namespace

Zip::~Zip() { if (fd_ >= 0) ::close(fd_); }

bool Zip::open(const std::string& path) {
    if (fd_ >= 0) ::close(fd_);
    entries_.clear();
    names_.clear();
    fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st{};
    if (fd_ < 0 || ::fstat(fd_, &st) != 0 || st.st_size < 22 || st.st_size > 0xfffffffeLL) return false;
    size_ = static_cast<uint64_t>(st.st_size);
    std::string tail(static_cast<size_t>(std::min<uint64_t>(size_, 22 + 65535)), 0);
    if (!read_at(fd_, size_ - tail.size(), &tail[0], tail.size())) return false;
    size_t e = tail.size() - 22;
    while (u32(&tail[e]) != 0x06054b50) if (e-- == 0) return false;
    const size_t count = u16(&tail[e + 10]);
    const uint32_t len = u32(&tail[e + 12]);
    dir_ = u32(&tail[e + 16]);
    if (count == 0xffff || uint64_t(dir_) + len > size_ || len > (64u << 20)) return false;
    directory_.assign(len, 0);
    if (!read_at(fd_, dir_, &directory_[0], len)) return false;
    for (size_t p = 0, i = 0; i < count; ++i) {
        if (p + 46 > len || u32(&directory_[p]) != 0x02014b50) return false;
        const char* d = &directory_[p];
        const size_t n = u16(d + 28), all = 46 + n + u16(d + 30) + u16(d + 32);
        if (p + all > len) return false;
        Entry x;
        x.name.assign(d + 46, n);
        x.method = u16(d + 8) & 1 ? 0xffff : u16(d + 10); // encrypted: nothing we can read
        x.crc = u32(d + 16);
        x.packed = u32(d + 20);
        x.size = u32(d + 24);
        x.offset = u32(d + 42);
        if (!names_.emplace(x.name, entries_.size()).second) return false; // twice the same name
        entries_.push_back(std::move(x));
        p += all;
    }
    return true;
}

const Zip::Entry* Zip::find(const std::string& name) const {
    const auto it = names_.find(name);
    return it == names_.end() ? nullptr : &entries_[it->second];
}

bool Zip::raw(const Entry& e, std::string& out) const {
    char h[30];
    if ((e.method != 0 && e.method != 8) || !read_at(fd_, e.offset, h, 30) || u32(h) != 0x04034b50) return false;
    const uint64_t at = uint64_t(e.offset) + 30 + u16(h + 26) + u16(h + 28);
    if (at + e.packed > size_ || (e.method == 0 && e.packed != e.size)) return false;
    out.assign(e.packed, 0);
    return read_at(fd_, at, &out[0], e.packed);
}

bool Zip::each_part(const Entry& e, const std::function<void(const char*, size_t)>& part) const {
    std::string in;
    if (!raw(e, in)) return false;
    uint64_t n = 0;
    uLong crc = crc32(0, nullptr, 0);
    const auto take = [&](const char* p, size_t k) {
        part(p, k);
        crc = crc32(crc, reinterpret_cast<const Bytef*>(p), static_cast<uInt>(k));
        n += k;
    };
    if (e.method == 0) {
        take(in.data(), in.size());
    } else {
        z_stream z{};
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return false;
        z.next_in = reinterpret_cast<Bytef*>(&in[0]);
        z.avail_in = static_cast<uInt>(in.size());
        std::vector<char> buf(1 << 16);
        int r = Z_OK;
        while (r == Z_OK && n <= e.size) {
            z.next_out = reinterpret_cast<Bytef*>(buf.data());
            z.avail_out = static_cast<uInt>(buf.size());
            r = inflate(&z, Z_NO_FLUSH);
            take(buf.data(), buf.size() - z.avail_out);
        }
        const bool clean = r == Z_STREAM_END && z.avail_in == 0;
        inflateEnd(&z);
        if (!clean) return false;
    }
    return n == e.size && crc == e.crc;
}

std::string Zip::sha256(const Entry& e) const {
    Sha256 hash;
    return each_part(e, [&](const char* p, size_t k) { hash.add(p, k); }) ? hash.hex() : "";
}

bool Zip::unpack(const Entry& e, std::string& out) const {
    out.clear();
    return each_part(e, [&](const char* p, size_t k) { out.append(p, k); });
}

bool write_zip(const std::string& path, const std::vector<ZipMember>& members) {
    Out o(path);
    std::string dir, raw;
    for (const auto& m : members) {
        if (!o.ok() || !m.from->raw(m.entry, raw)) return false;
        put_member(o, dir, m, raw);
    }
    put_end(o, dir, members.size());
    return !o.finish().empty();
}

bool write_stored_zip(const std::string& path, size_t count,
                      const std::function<bool(size_t, std::string&, std::string&)>& next) {
    if (!count || count >= 0xffff) return false;
    Out o(path);
    std::string dir, data;
    for (size_t i = 0; i < count; ++i) {
        Zip::Entry e;
        if (!o.ok() || !next(i, e.name, data) || !safe_path(e.name) || data.size() >= 0xffffffffu) return false;
        e.size = e.packed = static_cast<uint32_t>(data.size());
        e.crc = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data.data()), e.size));
        put_member(o, dir, {e.name, nullptr, e}, data);
    }
    put_end(o, dir, count);
    return !o.finish().empty();
}

std::string overlay_zip(const std::string& base, const std::string& over, const std::string& out,
                        const std::function<void(double)>& progress) {
    Zip b, v;
    if (!b.open(base) || !v.open(over) || b.entries_.size() + v.entries_.size() >= 0xffff) return "";
    Out o(out);
    std::vector<char> buf(1 << 20);
    for (uint64_t at = 0; at < b.dir_ && o.ok();) { // everything before the directory stays where it is
        const size_t n = static_cast<size_t>(std::min<uint64_t>(buf.size(), b.dir_ - at));
        if (!read_at(b.fd_, at, buf.data(), n)) return "";
        o.write(buf.data(), n);
        at += n;
        if (progress) progress(static_cast<double>(at) / b.dir_);
    }
    std::string dir;
    size_t count = 0, p = 0;
    for (const auto& e : b.entries_) {
        const char* d = &b.directory_[p];
        const size_t all = 46u + u16(d + 28) + u16(d + 30) + u16(d + 32);
        if (!v.find(e.name)) { dir.append(d, all); ++count; }
        p += all;
    }
    std::string raw;
    for (const auto& e : v.entries_) {
        if (!o.ok() || !v.raw(e, raw)) return "";
        put_member(o, dir, {e.name, &v, e}, raw);
        ++count;
    }
    put_end(o, dir, count);
    return o.finish();
}

} // namespace models
