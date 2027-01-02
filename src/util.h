#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace models {

std::string read_file(const std::string& path, size_t max = 64u << 20);      // "" if there is none
bool write_file(const std::string& path, const std::string& data);          // whole or not at all
bool make_dirs(const std::string& path);
void remove_tree(const std::string& path);
std::vector<std::string> list_dir(const std::string& path);                 // sorted names, no dot files
bool exists(const std::string& path);
int64_t file_size(const std::string& path);                                 // -1 if there is none
bool same_file(const std::string& a, const std::string& b);

class Sha256 {
public:
    Sha256();
    void add(const void* data, size_t n);
    std::string hex(); // once, at the end
private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
};
std::string sha256(const std::string& data);
std::string sha256_file(const std::string& path); // "" if it cannot be read

// Runs a program with `input` as its stdin. Returns its exit code, -1 if it could not run, was killed, took too
// long or `cancel` became true. `poll` is called while it runs.
int run(const std::vector<std::string>& args, const std::string& input, std::string* output, int timeout_ms,
        const std::atomic<bool>* cancel = nullptr, const std::function<void()>& poll = {}, bool with_errors = false); // with_errors: stderr goes to `output` too

// "a/b.c" below some folder: no "..", nothing absolute, nothing odd.
bool safe_path(const std::string& p);

// Just enough JSON.
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Json() = default;
    Json(bool b) : type_(Type::Bool), num_(b) {}
    Json(double n) : type_(Type::Number), num_(n) {}
    Json(int64_t n) : type_(Type::Number), num_(static_cast<double>(n)) {}
    Json(const std::string& s) : type_(Type::String), str_(s) {}
    Json(const char* s) : type_(Type::String), str_(s) {}
    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }
    static bool parse(const std::string& text, Json& out);
    std::string dump() const;

    bool is(Type t) const { return type_ == t; }
    std::string str(const std::string& other = "") const { return type_ == Type::String ? str_ : other; }
    double num(double other = 0) const { return type_ == Type::Number ? num_ : other; }
    bool flag(bool other = false) const { return type_ == Type::Bool ? num_ != 0 : other; }
    const std::vector<Json>& items() const { return items_; }
    const Json& operator[](const std::string& key) const; // Null if missing
    Json& set(const std::string& key, Json v);
    void push(Json v) { items_.push_back(std::move(v)); }

private:
    struct Parser;
    Type type_ = Type::Null;
    double num_ = 0;
    std::string str_;
    std::vector<Json> items_;
    std::vector<std::string> keys_; // of an object, one per item
};

} // namespace models
