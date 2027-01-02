#pragma once

#include "ui/canvas.h"

#include <condition_variable>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace models {

struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    bool ok() const { return w > 0; }
};
// A JPEG, no larger than needed to fill w x h. Not ok() if it is damaged or much too large.
Picture load_jpeg(const std::string& path, int w, int h);

// Puts it into the rectangle, whole and centred; rounds the rectangle's corners.
void draw_picture(carplay::Canvas& c, const Picture& p, const carplay::RectF& to, float radius, const carplay::RectF& clip);

class PictureCache {
public:
    // Unpacked and at most this size. Only for the page's thread.
    const Picture& get(const std::string& path, int w, int h);
private:
    struct Item { std::string key; Picture picture; };
    std::list<Item> items_; // last used first
};

// The pictures all around a car. A thread unpacks those next to the one that is shown, so that turning never waits.
class Spinner {
public:
    ~Spinner();
    // `index` is wanted now. Returns it, or the nearest one that is ready, or nothing yet.
    std::shared_ptr<const Picture> get(const std::vector<std::string>& paths, int index, bool* exact);
    void clear();
private:
    void work();
    std::mutex mu_;
    std::condition_variable wake_;
    std::vector<std::string> paths_;
    int index_ = 0;
    std::map<std::string, std::shared_ptr<const Picture>> ready_; // by path; one that is damaged is there, too
    bool stop_ = false;
    std::thread thread_;
};

} // namespace models
