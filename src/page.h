#pragma once

#include "manager.h"
#include "picture.h"

#include "ui/canvas.h"

#include <functional>
#include <string>
#include <vector>

namespace models {

// The app's screens: the models, one model, the repositories, and adding one. Everything on the window's thread.
class Page {
public:
    // What the user does; all of them return at once.
    struct Actions {
        std::function<void()> opened, check, factory, cancel, dismiss, refresh_fullscreen;
        std::function<void(const std::string&)> download, use, remove, pictures, remove_source;
        std::function<void(const std::string&, bool)> enable_source;
        std::function<bool(const std::string&, std::string&)> add_source;
        std::function<void(bool)> set_fullscreen, set_tire;
    };
    enum class Hit {
        None, TabModels, TabSources, TabSettings, Card, Back, Shot, Preview, Download, Use, Factory, Remove, Cancel, Check, Add, Toggle, RemoveSource,
        Fullscreen, Tire,
        Key, Shift, Erase, Prefix, Submit, DialogOk, DialogNo, Toast, Blocked
    };
    struct Box { carplay::RectF rect; Hit id; std::string arg; };
    enum class Screen { Models, Detail, Sources, Settings, Add };

    Page(Actions actions, std::vector<std::string> factory_spin, std::vector<std::pair<std::string, std::string>> factory_shots);
    bool load_font(const std::string& preferred) { return font_.load(preferred); }

    // Paints if something changed. True if it did.
    bool draw(int w, int h, const Snapshot& s);
    // The big picture of a model, to be drawn over the canvas; none while something else lies on top.
    std::shared_ptr<const Picture> overlay(carplay::RectF& to) const;
    bool moving() const { return speed_ != 0 || waiting_; } // draw again soon
    const carplay::Canvas& canvas() const { return canvas_; }

    void touch(float x, float y, bool down);
    void cancel();

    Screen screen() const { return screen_; }
    const std::vector<Box>& boxes() const { return boxes_; }
    const std::string& typed() const { return text_; }

private:
    struct Dialog { Hit act = Hit::None; std::string arg, title, text, ok; bool danger = false; };

    void tap(const Box& b);
    void go(Screen s, const std::string& key = "");
    void ask(Dialog d) { dialog_ = std::move(d); ++rev_; }
    const Box* at(float x, float y) const;
    const ModelView* model(const std::string& key) const;

    void header(const std::string& title, bool back);
    void draw_models();
    void draw_detail();
    void draw_preview();
    void draw_sources();
    void draw_settings();
    void draw_add();
    void draw_dialog();
    void draw_toast();
    void choose_picture();
    void button(const carplay::RectF& r, const std::string& label, Hit id, const std::string& arg, int look, bool enabled = true);
    float paragraph(const std::string& text, float x, float y, float width, float size, carplay::Color c, int max_lines);
    void box(const carplay::RectF& r, Hit id, const std::string& arg = "") { boxes_.push_back({r, id, arg}); }
    bool pressed(Hit id, const std::string& arg = "") const { return press_.id == id && press_.arg == arg && !dragging_; }

    Actions act_;
    std::vector<std::string> factory_spin_;
    std::vector<std::pair<std::string, std::string>> factory_shots_;
    carplay::Font font_;
    carplay::Canvas canvas_, back_; // back_: the background alone
    PictureCache pictures_;
    Snapshot s_;
    int w_ = 0, h_ = 0;
    float k_ = 1; // scale
    uint64_t rev_ = 1, drawn_rev_ = 0, drawn_version_ = ~0ull;
    std::vector<Box> boxes_;

    Screen screen_ = Screen::Models;
    std::string key_;          // model on the detail screen, "" = the car's own
    int shot_ = -1;            // -1 = the one that turns
    float turn_ = 0;           // degrees
    carplay::RectF preview_, picture_at_;
    Spinner spinner_;
    std::shared_ptr<const Picture> big_;
    std::string big_path_;     // of a single picture
    bool waiting_ = false;     // it is not the one yet that belongs here
    float scroll_ = 0, scroll_max_ = 0;
    std::string text_, error_;
    bool shift_ = false;
    Dialog dialog_;
    uint64_t toast_id_ = 0, toast_until_ = 0;
    std::string asked_pictures_;

    // the finger
    Box press_{{}, Hit::None, ""};
    bool touching_ = false, dragging_ = false;
    float x0_ = 0, y0_ = 0, last_x_ = 0, last_y_ = 0;
    float speed_ = 0;          // goes on after the finger has left, pixels per ms
    uint64_t moved_at_ = 0;
};

} // namespace models
