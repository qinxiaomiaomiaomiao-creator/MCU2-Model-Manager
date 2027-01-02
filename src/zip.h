#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace models {

// Reading zip files as git hosts and the car's own package have them (no zip64, stored or deflated members).
class Zip {
public:
    struct Entry { std::string name; uint16_t method = 0; uint32_t crc = 0, packed = 0, size = 0, offset = 0; };
    Zip() = default;
    ~Zip();
    Zip(const Zip&) = delete;
    Zip& operator=(const Zip&) = delete;
    bool open(const std::string& path);
    const std::vector<Entry>& entries() const { return entries_; }
    const Entry* find(const std::string& name) const;
    // The bytes as they lie in the file (still deflated).
    bool raw(const Entry& e, std::string& out) const;
    // SHA-256 of the unpacked member; "" if it is damaged (size and CRC are checked too).
    std::string sha256(const Entry& e) const;
    bool unpack(const Entry& e, std::string& out) const;

private:
    bool each_part(const Entry& e, const std::function<void(const char*, size_t)>& part) const;
    friend std::string overlay_zip(const std::string&, const std::string&, const std::string&, const std::function<void(double)>&);
    int fd_ = -1;
    uint64_t size_ = 0;
    uint32_t dir_ = 0; // where the directory starts
    std::string directory_;
    std::vector<Entry> entries_;
    std::map<std::string, size_t> names_;
};

struct ZipMember { std::string name; const Zip* from; Zip::Entry entry; };
// A new zip of members taken from others as they are.
bool write_zip(const std::string& path, const std::vector<ZipMember>& members);

// Create a stored ZIP one file at a time. The callback supplies the verified bytes and member name.
bool write_stored_zip(const std::string& path, size_t count,
                      const std::function<bool(size_t, std::string&, std::string&)>& next);

// `out` = all of `base`, with the members of `over` added or put in place of those of the same name. Returns the
// SHA-256 of the new file, "" if it failed. The same input always gives the same file.
std::string overlay_zip(const std::string& base, const std::string& over, const std::string& out,
                        const std::function<void(double)>& progress = {});

} // namespace models
