#include "picture.h"

#include "util.h"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <jpeglib.h>

namespace models {

namespace {
struct Errors {
    jpeg_error_mgr base;
    std::jmp_buf back;
};
constexpr size_t kKept = 24;

bool decode(const std::string& data, int w, int h, Picture& out) { // nothing with a destructor in here: longjmp
    jpeg_decompress_struct j;
    Errors e;
    j.err = jpeg_std_error(&e.base);
    e.base.error_exit = [](j_common_ptr c) { std::longjmp(reinterpret_cast<Errors*>(c->err)->back, 1); };
    e.base.output_message = [](j_common_ptr) {};
    if (setjmp(e.back)) {
        jpeg_destroy_decompress(&j);
        return false;
    }
    jpeg_create_decompress(&j);
    jpeg_mem_src(&j, reinterpret_cast<const unsigned char*>(data.data()), data.size());
    jpeg_read_header(&j, TRUE);
    if (j.image_width > 2048 || j.image_height > 2048) {
        jpeg_destroy_decompress(&j);
        return false;
    }
    j.scale_denom = 8;
    j.scale_num = 8;
    while (j.scale_num > 1 && static_cast<int>(j.image_width * (j.scale_num - 1) / 8) >= w && static_cast<int>(j.image_height * (j.scale_num - 1) / 8) >= h) --j.scale_num;
    j.out_color_space = JCS_RGB;
    jpeg_start_decompress(&j);
    out.w = static_cast<int>(j.output_width);
    out.h = static_cast<int>(j.output_height);
    out.rgb.resize(static_cast<size_t>(out.w) * out.h * 3);
    while (j.output_scanline < j.output_height) {
        JSAMPROW row = &out.rgb[static_cast<size_t>(j.output_scanline) * out.w * 3];
        jpeg_read_scanlines(&j, &row, 1);
    }
    jpeg_finish_decompress(&j);
    jpeg_destroy_decompress(&j);
    return true;
}
} // namespace

Picture load_jpeg(const std::string& path, int w, int h) {
    Picture p;
    const std::string data = read_file(path, 2 << 20);
    if (data.empty() || !decode(data, w, h, p)) return {};
    return p;
}

void draw_picture(carplay::Canvas& c, const Picture& p, const carplay::RectF& to, float radius, const carplay::RectF& clip) {
    if (!p.ok() || to.w < 2 || to.h < 2) return;
    // Canvas has no pictures of its own; its pixels are plain RGBA, rows top to bottom.
    uint8_t* px = const_cast<uint8_t*>(c.data());
    const float k = std::min(to.w / p.w, to.h / p.h), ox = to.cx() - p.w * k / 2, oy = to.cy() - p.h * k / 2;
    const int x0 = std::max({0, static_cast<int>(std::ceil(ox)), static_cast<int>(clip.x)}), x1 = std::min({c.width(), static_cast<int>(ox + p.w * k), static_cast<int>(clip.right())});
    const int y0 = std::max({0, static_cast<int>(std::ceil(oy)), static_cast<int>(clip.y)}), y1 = std::min({c.height(), static_cast<int>(oy + p.h * k), static_cast<int>(clip.bottom())});
    if (x1 <= x0) return;
    struct Col { int a, b, f; };
    std::vector<Col> cols(static_cast<size_t>(x1 - x0));
    for (int x = x0; x < x1; ++x) {
        const float s = std::clamp((x + 0.5f - ox) / k - 0.5f, 0.0f, static_cast<float>(p.w - 1));
        const int i = static_cast<int>(s);
        cols[static_cast<size_t>(x - x0)] = {i * 3, std::min(i + 1, p.w - 1) * 3, static_cast<int>((s - i) * 256)};
    }
    for (int y = y0; y < y1; ++y) {
        const float s = std::clamp((y + 0.5f - oy) / k - 0.5f, 0.0f, static_cast<float>(p.h - 1));
        const int i = static_cast<int>(s), f = static_cast<int>((s - i) * 256);
        const uint8_t* r0 = &p.rgb[static_cast<size_t>(i) * p.w * 3];
        const uint8_t* r1 = &p.rgb[static_cast<size_t>(std::min(i + 1, p.h - 1)) * p.w * 3];
        // How much of this row the round corners take.
        float cut = 0;
        const float dy = std::max(to.y + radius - (y + 0.5f), (y + 0.5f) - (to.bottom() - radius));
        if (dy > 0) cut = radius - std::sqrt(std::max(0.0f, radius * radius - dy * dy));
        const int a = std::max(x0, static_cast<int>(std::ceil(to.x + cut))), b = std::min(x1, static_cast<int>(to.right() - cut));
        uint8_t* o = px + (static_cast<size_t>(y) * c.width() + a) * 4;
        for (int x = a; x < b; ++x, o += 4) {
            const Col& q = cols[static_cast<size_t>(x - x0)];
            for (int ch = 0; ch < 3; ++ch) {
                const int top = r0[q.a + ch] * (256 - q.f) + r0[q.b + ch] * q.f, low = r1[q.a + ch] * (256 - q.f) + r1[q.b + ch] * q.f;
                o[ch] = static_cast<uint8_t>((top * (256 - f) + low * f) >> 16);
            }
            o[3] = 255;
        }
    }
}

const Picture& PictureCache::get(const std::string& path, int w, int h) {
    const std::string key = path + "|" + std::to_string(w) + "x" + std::to_string(h);
    for (auto i = items_.begin(); i != items_.end(); ++i) {
        if (i->key != key) continue;
        items_.splice(items_.begin(), items_, i);
        return items_.front().picture;
    }
    items_.push_front({key, load_jpeg(path, w, h)});
    if (items_.size() > kKept) items_.pop_back();
    return items_.front().picture;
}

namespace {
constexpr int kAhead = 11; // on both sides
int apart(int a, int b, int n) {
    const int d = std::abs(a - b);
    return std::min(d, n - d);
}
} // namespace

Spinner::~Spinner() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Spinner::clear() {
    std::lock_guard<std::mutex> lk(mu_);
    paths_.clear();
    ready_.clear();
}

std::shared_ptr<const Picture> Spinner::get(const std::vector<std::string>& paths, int index, bool* exact) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!thread_.joinable()) thread_ = std::thread([this] { work(); });
    if (paths != paths_ || index != index_) {
        paths_ = paths;
        index_ = index;
        wake_.notify_all();
    }
    const int n = static_cast<int>(paths_.size());
    std::shared_ptr<const Picture> best;
    *exact = ready_.count(paths_[static_cast<size_t>(index)]) != 0; // also if it is damaged: nothing better will come
    for (int i = 0, far = n; i < n; ++i) {
        const auto at = ready_.find(paths_[static_cast<size_t>(i)]);
        if (at == ready_.end() || !at->second->ok() || apart(i, index, n) >= far) continue;
        far = apart(i, index, n);
        best = at->second;
    }
    return best;
}

void Spinner::work() {
    std::unique_lock<std::mutex> lk(mu_);
    while (!stop_) {
        const int n = static_cast<int>(paths_.size());
        std::string next;
        for (int d = 0; n > 0 && d <= std::min(kAhead, n / 2) && next.empty(); ++d) {
            for (const int i : {index_ + d, index_ - d}) {
                const std::string& p = paths_[static_cast<size_t>(((i % n) + n) % n)];
                if (!ready_.count(p)) { next = p; break; }
            }
        }
        if (next.empty()) { wake_.wait(lk); continue; }
        lk.unlock();
        auto p = std::make_shared<const Picture>(load_jpeg(next, 4096, 4096)); // as it is: this is the fastest
        lk.lock();
        const int now = static_cast<int>(paths_.size());
        for (int i = 0; i < now; ++i) if (paths_[static_cast<size_t>(i)] == next) { ready_[next] = p; break; }
        // Not more than what is around the place, or 40 MB would become 130.
        for (auto it = ready_.begin(); it != ready_.end();) {
            bool near = false;
            for (int i = 0; i < now && !near; ++i) near = apart(i, index_, now) <= kAhead + 2 && paths_[static_cast<size_t>(i)] == it->first;
            it = near ? std::next(it) : ready_.erase(it);
        }
    }
}

} // namespace models
