#pragma once

#include "picture.h"

#include "ui/canvas.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace models {

struct WindowConfig {
    std::string name;       // of the X window QtCar looks for
    std::string geometry;   // written by the car: where the window is on screen and what covers it
    std::string socket;     // the shell process asks here for the window
    std::string touch_dev = "/dev/input/event1";
};

struct WindowHooks {
    // The picture for a window of this size; `changed` = it is not the one of the last call.
    std::function<const carplay::Canvas&(int w, int h, bool& changed)> paint;
    // One finger, window pixels. `down` false = lifted; cancel = the gesture does not count.
    std::function<void(float x, float y, bool down)> touch;
    std::function<void()> cancel;
    // A picture on top of what paint() gave, drawn by the GPU: it can change without painting all the rest.
    std::function<std::shared_ptr<const Picture>(carplay::RectF& to)> overlay;
    std::function<bool()> moving; // the picture goes on changing by itself
};

// The window works like CarPlay's: the shell process that QtCar starts asks for it, this process draws
// into it with EGL, QtCar puts it on screen, and touches are read passively. Runs until `stop`.
bool run_window(const WindowConfig& cfg, const WindowHooks& hooks, const std::atomic<bool>& stop);

struct Rect { int x = 0, y = 0, w = 0, h = 0; };
struct Geometry {
    Rect area;
    std::vector<Rect> covers;
    bool visible = false;
    // Is this point of the screen ours?
    bool contains(int x, int y) const;
};
Geometry parse_geometry(const std::string& text);

} // namespace models
