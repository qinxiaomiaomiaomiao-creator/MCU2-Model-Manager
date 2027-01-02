#include "page.h"

#include "common/log.h"
#include "ui/theme.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace models {

using namespace carplay;
using namespace carplay::theme;
using State = ModelView::State;

namespace {
constexpr Color kScene = rgb(0x171A23); // what the preview pictures have around the car
constexpr float kPixelsPerDegree = 5.2f; // of the finger

std::string megabytes(int64_t n) {
    char b[32];
    std::snprintf(b, sizeof(b), n < 10 << 20 ? "%.1f MB" : "%.0f MB", static_cast<double>(n) / 1048576.0);
    return b;
}
int wrap(float v, int n) { return n > 0 ? ((static_cast<int>(std::floor(v)) % n) + n) % n : 0; }
} // namespace

Page::Page(Actions actions, std::vector<std::string> factory_spin, std::vector<std::pair<std::string, std::string>> factory_shots)
    : act_(std::move(actions)), factory_spin_(std::move(factory_spin)), factory_shots_(std::move(factory_shots)) {}

const ModelView* Page::model(const std::string& key) const {
    for (const auto& m : s_.models) if (m.key == key) return &m;
    return nullptr;
}

const Page::Box* Page::at(float x, float y) const { // what was drawn last lies on top
    for (auto b = boxes_.rbegin(); b != boxes_.rend(); ++b) if (b->rect.contains(x, y)) return &*b;
    return nullptr;
}

void Page::go(Screen s, const std::string& key) {
    screen_ = s;
    key_ = key;
    shot_ = -1;
    turn_ = scroll_ = speed_ = 0;
    spinner_.clear();
    big_.reset();
    big_path_.clear();
    waiting_ = false;
    error_.clear();
    ++rev_;
    if (s == Screen::Add) { text_ = "https://github.com/"; shift_ = false; }
    if (s == Screen::Detail) if (const ModelView* m = model(key); m && !m->pictures) act_.pictures(key);
    if (s == Screen::Settings && act_.refresh_fullscreen) act_.refresh_fullscreen();
}

// --- Fingers ---

void Page::touch(float x, float y, bool down) {
    const uint64_t now = now_ms();
    if (down && !touching_) {
        const Box* b = at(x, y);
        press_ = b ? *b : Box{{}, Hit::None, ""};
        touching_ = true;
        dragging_ = false;
        speed_ = 0;
        x0_ = last_x_ = x;
        y0_ = last_y_ = y;
        moved_at_ = now;
        if (press_.id != Hit::Preview) ++rev_; // it looks the same when pressed
        return;
    }
    const bool turning = press_.id == Hit::Preview;
    if (down) {
        if (!dragging_ && std::hypot(x - x0_, y - y0_) > 14 * k_) { dragging_ = true; if (!turning) ++rev_; }
        if (!dragging_) return;
        const float d = turning ? x - last_x_ : last_y_ - y;
        const float dt = static_cast<float>(std::max<uint64_t>(1, now - moved_at_));
        if (d != 0) speed_ = 0.6f * speed_ + 0.4f * d / dt;
        if (turning) {
            turn_ -= d / (kPixelsPerDegree * k_); // the side one touches goes with the finger
        } else if (dialog_.act == Hit::None) {
            const float to = std::clamp(scroll_ + d, 0.0f, scroll_max_);
            if (to != scroll_) { scroll_ = to; ++rev_; }
        }
        last_x_ = x;
        last_y_ = y;
        moved_at_ = now;
        return;
    }
    const bool tapped = touching_ && !dragging_;
    const Box b = press_;
    touching_ = dragging_ = false;
    if (now - moved_at_ > 80 || (!turning && dialog_.act != Hit::None) || tapped) speed_ = 0;
    if (speed_ == 0) press_ = {{}, Hit::None, ""};
    if (!turning) ++rev_;
    if (tapped && b.id != Hit::None && b.rect.contains(x, y)) tap(b);
}

void Page::cancel() {
    touching_ = dragging_ = false;
    speed_ = 0;
    press_ = {{}, Hit::None, ""};
    ++rev_;
}

void Page::tap(const Box& b) {
    const ModelView* m = model(b.arg);
    switch (b.id) {
        case Hit::TabModels: go(Screen::Models); break;
        case Hit::TabSources: go(Screen::Sources); break;
        case Hit::TabSettings: go(Screen::Settings); break;
        case Hit::Fullscreen: if (act_.set_fullscreen) act_.set_fullscreen(!s_.fullscreen); break;
        case Hit::Tire:
            if (s_.tire && s_.tire_state == Snapshot::Tire::Placed && b.arg == "show")
                ask({b.id, b.arg, "现在刷新胎压小图？", "小图已经放好。如果胎压卡还是旧图，刷新后就会显示。中控屏会黑屏十几秒，请保持在 P 挡。", "刷新"});
            else if (s_.tire) ask({b.id, "", "恢复原厂胎压小图？", "中控屏会黑屏十几秒，请保持在 P 挡。", "恢复原厂"});
            else ask({b.id, "", "胎压小图跟随车模？", "只换图片，胎压读数和告警不变。中控屏会黑屏十几秒，请保持在 P 挡。", "更换"});
            break;
        case Hit::Card: go(Screen::Detail, b.arg); break;
        case Hit::Back: go(screen_ == Screen::Add ? Screen::Sources : Screen::Models); break;
        case Hit::Shot: shot_ = std::atoi(b.arg.c_str()); break;
        case Hit::Check: act_.check(); break;
        case Hit::Download: act_.download(b.arg); break;
        case Hit::Cancel: act_.cancel(); break;
        case Hit::Use:
            if (m && m->untested) ask({b.id, b.arg, "试用 " + m->name + "？", "这个模型没有在车机当前的系统版本上测试过，灯光、开门等细节可能不对。请保持 P 挡。切换时画面会消失十几秒，如果没能正常显示，会自动换回原厂模型。", "试用"});
            else if (m) ask({b.id, b.arg, "换成 " + m->name + "？", "请保持 P 挡。中控屏上的车辆画面会消失十几秒，如果新模型显示不正常，会自动换回原厂模型。", "换上"});
            break;
        case Hit::Factory:
            ask({b.id, "", "换回原厂模型？", "请保持 P 挡。中控屏上的车辆画面会消失十几秒。", "换回原厂"});
            break;
        case Hit::Remove:
            if (m) ask({b.id, b.arg, "删除 " + m->name + "？", "只删除车机上的文件，以后可以重新下载。", "删除", true});
            break;
        case Hit::Add: go(Screen::Add); break;
        case Hit::Toggle:
            for (const auto& s : s_.sources) if (s.id == b.arg) act_.enable_source(s.id, !s.enabled);
            break;
        case Hit::RemoveSource:
            for (const auto& s : s_.sources) if (s.id == b.arg) ask({b.id, b.arg, "取消订阅？", s.title + "\n已经下载的模型会保留。", "取消订阅", true});
            break;
        case Hit::Key:
            if (text_.size() < 160) text_ += b.arg;
            shift_ = false;
            error_.clear();
            break;
        case Hit::Shift: shift_ = !shift_; break;
        case Hit::Erase: if (!text_.empty()) text_.pop_back(); error_.clear(); break;
        case Hit::Prefix: text_ = b.arg; error_.clear(); break;
        case Hit::Submit: {
            Repo r;
            if (Repo::parse(text_, r, error_)) {
                ask({b.id, r.link(), "信任这个仓库？", r.base.substr(8) + (r.ref.empty() ? "" : " @" + r.ref) + "\n模型里可能带有会在车机上运行的程序，请只添加您信任的作者。", "信任并添加"});
            }
            break;
        }
        case Hit::DialogOk: {
            const Dialog d = dialog_;
            dialog_ = {};
            if (d.act == Hit::Use) act_.use(d.arg);
            else if (d.act == Hit::Factory) act_.factory();
            else if (d.act == Hit::Tire && act_.set_tire) act_.set_tire(d.arg == "show" || !s_.tire);
            else if (d.act == Hit::Remove) { act_.remove(d.arg); go(Screen::Models); }
            else if (d.act == Hit::RemoveSource) act_.remove_source(d.arg);
            else if (d.act == Hit::Submit) { if (std::string e; act_.add_source(d.arg, e)) go(Screen::Sources); else error_ = e; }
            break;
        }
        case Hit::DialogNo: dialog_ = {}; break;
        case Hit::Toast: act_.dismiss(); toast_until_ = 0; break;
        case Hit::None: case Hit::Preview: case Hit::Blocked: break;
    }
    ++rev_;
}

// --- Drawing ---

bool Page::draw(int w, int h, const Snapshot& s) {
    if (w <= 0 || h <= 0) return false;
    const uint64_t now = now_ms();
    if (!touching_ && speed_ != 0) { // it rolls out
        const float dt = static_cast<float>(std::min<uint64_t>(now - moved_at_, 50));
        moved_at_ = now;
        if (press_.id == Hit::Preview) {
            turn_ -= speed_ * dt / (kPixelsPerDegree * k_);
        } else {
            const float to = std::clamp(scroll_ + speed_ * dt, 0.0f, scroll_max_);
            if (to == scroll_) speed_ = 0;
            scroll_ = to;
            ++rev_;
        }
        speed_ *= std::pow(press_.id == Hit::Preview ? 0.993f : 0.996f, dt);
        if (std::fabs(speed_) < 0.03f) speed_ = 0;
        if (speed_ == 0) press_ = {{}, Hit::None, ""};
    }
    if (s.version != drawn_version_) {
        s_ = s;
        if (s.message_id != toast_id_) {
            toast_id_ = s.message_id;
            toast_until_ = s.message.empty() ? 0 : s.message_bad ? ~0ull : now + 6000;
        }
        if (s.message.empty()) toast_until_ = 0;
        if (screen_ == Screen::Detail && !key_.empty() && !model(key_)) go(Screen::Models); // its repository is gone
    }
    if (toast_until_ && now >= toast_until_) { toast_until_ = 0; ++rev_; }
    if (screen_ == Screen::Detail) choose_picture();
    if (drawn_rev_ == rev_ && s.version == drawn_version_ && w == w_ && h == h_) return false;
    const bool resized = w != w_ || h != h_;
    w_ = w;
    h_ = h;
    k_ = std::clamp(std::min(static_cast<float>(w) / 1180.0f, static_cast<float>(h) / 1040.0f), 0.5f, 1.25f);
    drawn_version_ = s.version;
    boxes_.clear();
    if (resized) {
        back_.resize(w, h);
        back_.backdrop(kBackTop, kBackBottom, w / 2.0f, h * 0.34f, 640 * k_, kAccent.alpha(0.18f));
    }
    canvas_ = back_;
    switch (screen_) {
        case Screen::Models: draw_models(); break;
        case Screen::Detail: draw_detail(); break;
        case Screen::Sources: draw_sources(); break;
        case Screen::Settings: draw_settings(); break;
        case Screen::Add: draw_add(); break;
    }
    draw_toast();
    if (dialog_.act != Hit::None) draw_dialog();
    drawn_rev_ = rev_;
    return true;
}

void Page::button(const RectF& r, const std::string& label, Hit id, const std::string& arg, int look, bool enabled) {
    const float radius = r.h / 2;
    const bool down = enabled && pressed(id, arg), strong = enabled && look != 0;
    if (!strong) {
        canvas_.round_rect(r, radius, down ? kRaised : kButton);
        canvas_.round_rect_stroke(r, radius, 1.5f * k_, kText.alpha(enabled ? 0.10f : 0.05f));
    } else if (look == 1) {
        canvas_.round_rect(r, radius, down ? kAccentTo : kAccentFrom, kAccentTo);
    } else {
        canvas_.round_rect(r, radius, down ? kRed.alpha(0.75f) : kRed);
    }
    const float size = std::min(29 * k_, r.h * 0.42f);
    canvas_.text(font_, font_.fit(label, size, r.w - 40 * k_, strong), r.cx(), r.cy() + size * 0.36f, size,
                 enabled ? kText : kTextOff, strong, Canvas::Align::Center);
    if (enabled) box(r, id, arg);
}

float Page::paragraph(const std::string& text, float x, float y, float width, float size, Color c, int max_lines) {
    std::string line;
    int lines = 0;
    const auto out = [&](const std::string& t) {
        canvas_.text(font_, t, x, y, size, c);
        y += size * 1.5f;
        ++lines;
    };
    for (size_t i = 0; i < text.size() && lines < max_lines;) {
        size_t n = 1;
        while (i + n < text.size() && (static_cast<unsigned char>(text[i + n]) & 0xC0) == 0x80) ++n;
        // Latin words stay whole if they are not very long.
        if (static_cast<unsigned char>(text[i]) > 0x20 && static_cast<unsigned char>(text[i]) < 0x7f) {
            while (i + n < text.size() && n < 24 && static_cast<unsigned char>(text[i + n]) > 0x20 && static_cast<unsigned char>(text[i + n]) < 0x7f) ++n;
        }
        const std::string part = text.substr(i, n);
        if (part == "\n") { out(line); line.clear(); i += n; continue; }
        if (!line.empty() && font_.measure(line + part, size) > width) {
            if (lines + 1 == max_lines) { out(font_.fit(line + text.substr(i), size, width)); return y; }
            out(line);
            line = part == " " ? "" : part;
        } else {
            line += part;
        }
        i += n;
    }
    if (!line.empty() && lines < max_lines) out(line);
    return y;
}

void Page::header(const std::string& title, bool back) {
    const float s = k_, m = 40 * s;
    float x = m;
    if (back) {
        const RectF b{m - 14 * s, 22 * s, 76 * s, 76 * s};
        canvas_.round_rect(b, b.h / 2, pressed(Hit::Back) ? kRaised : kButton);
        canvas_.round_rect_stroke(b, b.h / 2, 1.5f * s, kText.alpha(0.10f));
        canvas_.line(b.cx() + 8 * s, b.cy() - 15 * s, b.cx() - 8 * s, b.cy(), 5 * s, kText);
        canvas_.line(b.cx() - 8 * s, b.cy(), b.cx() + 8 * s, b.cy() + 15 * s, 5 * s, kText);
        box(b, Hit::Back);
        x = b.right() + 24 * s;
    }
    canvas_.text(font_, font_.fit(title, 38 * s, w_ - x - (back ? m : 510 * s), true), x, 74 * s, 38 * s, kText, true);
    if (back) return;
    const RectF seg{w_ - m - 450 * s, 24 * s, 450 * s, 72 * s};
    canvas_.round_rect(seg, 22 * s, kTile);
    const struct { const char* label; Hit id; bool on; } tabs[] = {
        {"模型", Hit::TabModels, screen_ == Screen::Models},
        {"订阅", Hit::TabSources, screen_ == Screen::Sources},
        {"设置", Hit::TabSettings, screen_ == Screen::Settings},
    };
    for (int i = 0; i < 3; ++i) {
        const RectF b{seg.x + i * seg.w / 3, seg.y, seg.w / 3, seg.h};
        if (tabs[i].on) canvas_.round_rect(b.inset(7 * s), 15 * s, kAccentFrom, kAccentTo);
        else if (pressed(tabs[i].id)) canvas_.round_rect(b.inset(7 * s), 15 * s, kTilePressed);
        canvas_.text(font_, tabs[i].label, b.cx(), b.cy() + 10 * s, 28 * s, tabs[i].on ? kText : kTextDim, tabs[i].on, Canvas::Align::Center);
        box(b, tabs[i].id);
    }
}

void Page::draw_models() {
    const float s = k_, m = 40 * s, gap = 28 * s, top = 120 * s;
    const float cw_all = w_ - 2 * m;
    const int cols = std::max(1, static_cast<int>((cw_all + gap) / (470 * s + gap)));
    const float cw = (cw_all - gap * (cols - 1)) / cols, edge = 12 * s, ph = (cw - 2 * edge) / 1.6f, ch = edge + ph + 104 * s;
    struct Card { std::string key, name, sub, badge, cover; Color color; bool active; };
    std::vector<Card> cards;
    cards.push_back({"", "原厂模型", "Tesla Model 3", s_.factory_active ? "使用中" : "", factory_spin_.empty() ? "" : factory_spin_[0], kAccent, s_.factory_active});
    for (const auto& v : s_.models) {
        Card c{v.key, v.name, v.version + (v.author.empty() ? "" : " · " + v.author), "", v.cover, kTextDim, v.active};
        const bool mine = s_.job.key == v.key;
        if (mine && s_.job.kind == Job::Kind::Download) { c.badge = s_.job.progress >= 0 ? "下载中 " + std::to_string(static_cast<int>(s_.job.progress * 100)) + "%" : "下载中"; c.color = kAccent; }
        else if (mine && s_.job.kind == Job::Kind::Switch) { c.badge = "切换中"; c.color = kAccent; }
        else if (v.state == State::Update || v.stale) { c.badge = v.active ? "使用中 · 有更新" : "有更新"; c.color = kGreen; }
        else if (v.active) { c.badge = "使用中"; c.color = kAccent; }
        else if (!v.unfit.empty()) { c.badge = "不适配"; c.color = kAmber; }
        else if (v.state == State::Available) c.badge = "可下载";
        else c.badge = "已下载";
        cards.push_back(c);
    }
    const int rows = (static_cast<int>(cards.size()) + cols - 1) / cols;
    const float bottom = h_ - 24 * s;
    scroll_max_ = std::max(0.0f, top + rows * (ch + gap) - gap - bottom);
    scroll_ = std::clamp(scroll_, 0.0f, scroll_max_);
    const RectF clip{0, top - 8 * s, static_cast<float>(w_), h_ - top + 8 * s};
    canvas_.set_clip(clip);
    for (size_t i = 0; i < cards.size(); ++i) {
        const Card& c = cards[i];
        const RectF r{m + static_cast<float>(i % cols) * (cw + gap), top + static_cast<float>(i / cols) * (ch + gap) - scroll_, cw, ch};
        if (r.bottom() < clip.y || r.y > h_) continue;
        const bool down = pressed(Hit::Card, c.key);
        canvas_.round_rect(r, 28 * s, down ? kTilePressed : kTile);
        if (c.active) chosen(canvas_, r, 28 * s, s);
        const RectF pic{r.x + edge, r.y + edge, cw - 2 * edge, ph};
        canvas_.round_rect(pic, 18 * s, kScene);
        if (!c.cover.empty()) draw_picture(canvas_, pictures_.get(c.cover, static_cast<int>(pic.w), static_cast<int>(ph)), pic, 18 * s, clip);
        else canvas_.text(font_, "暂无预览", pic.cx(), pic.cy(), 26 * s, kTextDim, false, Canvas::Align::Center);
        const float tx = r.x + 28 * s, ty = pic.bottom();
        float right = r.right() - 22 * s;
        if (!c.badge.empty()) {
            const float bw = font_.measure(c.badge, 22 * s, true) + 36 * s;
            const RectF b{right - bw, ty + 30 * s, bw, 44 * s};
            canvas_.round_rect(b, b.h / 2, c.active ? kText.alpha(0.16f) : c.color.alpha(0.20f));
            canvas_.text(font_, c.badge, b.cx(), b.cy() + 8 * s, 22 * s, c.active ? kText : c.color, true, Canvas::Align::Center);
            right = b.x - 16 * s;
        }
        canvas_.text(font_, font_.fit(c.name, 30 * s, right - tx, true), tx, ty + 46 * s, 30 * s, kText, true);
        canvas_.text(font_, font_.fit(c.sub, 22 * s, right - tx), tx, ty + 80 * s, 22 * s, c.active ? kText.alpha(0.75f) : kTextDim);
        const float y0 = std::max(r.y, clip.y);
        box({r.x, y0, r.w, r.bottom() - y0}, Hit::Card, c.key);
    }
    canvas_.reset_clip();
    if (scroll_max_ > 0) {
        const float all = bottom - top, len = all * all / (all + scroll_max_);
        canvas_.round_rect({w_ - 14 * s, top + (all - len) * scroll_ / scroll_max_, 6 * s, len}, 3 * s, kText.alpha(0.25f));
    }
    header("车辆模型", false);
}

// Which picture belongs there now; cheap enough to be asked for every time.
void Page::choose_picture() {
    const ModelView* m = model(key_);
    if (!key_.empty() && !m) return;
    const auto& spin = key_.empty() ? factory_spin_ : m->spin;
    const auto& shots = key_.empty() ? factory_shots_ : m->shots;
    if (shot_ >= 0 && shot_ < static_cast<int>(shots.size())) {
        const std::string& path = shots[static_cast<size_t>(shot_)].second;
        if (path != big_path_) big_ = std::make_shared<const Picture>(load_jpeg(path, 4096, 4096));
        big_path_ = path;
        waiting_ = false;
        return;
    }
    big_path_.clear();
    const int n = static_cast<int>(spin.size());
    if (n == 0) { big_.reset(); waiting_ = false; return; }
    bool there = false;
    const auto p = spinner_.get(spin, wrap(turn_ / 360 * static_cast<float>(n) + 0.5f, n), &there);
    if (!p != !big_) ++rev_;
    big_ = p;
    waiting_ = !there;
}

std::shared_ptr<const Picture> Page::overlay(RectF& to) const {
    to = picture_at_;
    return screen_ == Screen::Detail && dialog_.act == Hit::None ? big_ : nullptr;
}

void Page::draw_preview() {
    const float s = k_;
    const ModelView* m = model(key_);
    const bool loading = m && !m->pictures && m->total > 0;
    canvas_.round_rect(preview_, 28 * s, kScene);
    canvas_.round_rect_stroke(preview_, 28 * s, 1.5f * s, kText.alpha(0.10f));
    picture_at_ = {preview_.x, preview_.y + 3 * s, preview_.w, preview_.h - 55 * s}; // the outline stays free
    if (dialog_.act != Hit::None && big_) draw_picture(canvas_, *big_, picture_at_, 28 * s, preview_); // under the dialog
    if (!big_) canvas_.text(font_, loading || waiting_ ? "正在加载预览图…" : "暂无预览", preview_.cx(), preview_.cy() + 10 * s, 30 * s, kTextDim, false, Canvas::Align::Center);
    const float y = preview_.bottom() - 26 * s;
    if (loading) {
        const std::string t = "正在加载预览图 " + std::to_string(m->have) + " / " + std::to_string(m->total);
        const float tw = font_.measure(t, 24 * s), bw = 240 * s, x = preview_.cx() - (tw + 20 * s + bw) / 2;
        canvas_.text(font_, t, x, y + 4 * s, 24 * s, kText);
        const RectF bar{x + tw + 20 * s, y - 9 * s, bw, 8 * s};
        canvas_.round_rect(bar, 4 * s, kRaised);
        canvas_.round_rect({bar.x, bar.y, std::max(bar.h, bar.w * static_cast<float>(m->have) / static_cast<float>(m->total)), bar.h}, 4 * s, kAccentFrom, kAccentTo);
    } else if (shot_ < 0 && big_) {
        canvas_.text(font_, "左右拖动，旋转查看", preview_.cx(), y + 4 * s, 23 * s, kTextDim, false, Canvas::Align::Center);
    }
}

void Page::draw_detail() {
    const float s = k_, m = 40 * s, width = w_ - 2 * m;
    static const ModelView own = [] { ModelView v; v.name = "原厂模型"; v.text = "车机自带的 Model 3 模型。"; v.pictures = true; return v; }();
    const ModelView& v = key_.empty() ? own : *model(key_);
    const auto& shots = key_.empty() ? factory_shots_ : v.shots;
    const bool active = key_.empty() ? s_.factory_active : v.active;
    header(v.name, true);

    const float info = 356 * s; // below the picture
    preview_ = {m, 116 * s, width, h_ - 116 * s - info};
    draw_preview();
    box(preview_, Hit::Preview);

    float y = preview_.bottom() + 20 * s, x = m;
    const auto chip = [&](const std::string& label, int id) {
        const float cw = font_.measure(label, 25 * s, false) + 48 * s;
        if (x + cw > w_ - m) return;
        const RectF r{x, y, cw, 58 * s};
        const bool on = shot_ == id;
        canvas_.round_rect(r, r.h / 2, pressed(Hit::Shot, std::to_string(id)) ? kTilePressed : kTile);
        if (on) chosen(canvas_, r, r.h / 2, s);
        canvas_.text(font_, label, r.cx(), r.cy() + 9 * s, 25 * s, on ? kText : kTextDim, false, Canvas::Align::Center);
        box(r, Hit::Shot, std::to_string(id));
        x += cw + 14 * s;
    };
    if (!shots.empty()) {
        chip("环绕", -1);
        for (size_t i = 0; i < shots.size(); ++i) chip(shots[i].first, static_cast<int>(i));
    }
    y += 100 * s;

    std::string line = key_.empty() ? "" : v.version + (v.author.empty() ? "" : " · " + v.author) + " · " + v.source;
    if (v.state == State::Update) line += " · 新版 " + v.new_version;
    if (!line.empty()) {
        std::string note = v.untested ? "当前系统版本未测试" : "";
        if (v.active && v.startup_fps > 0) {
            char sample[64];
            std::snprintf(sample, sizeof(sample), "启动 %.1f FPS", v.startup_fps);
            note += (note.empty() ? "" : " · ") + std::string(sample);
        }
        const float room = width - (active ? 130 * s : 0) - (note.empty() ? 0 : font_.measure(note, 24 * s) + 24 * s);
        line = font_.fit(line, 24 * s, room);
        canvas_.text(font_, line, m, y, 24 * s, kTextDim);
        if (!note.empty()) canvas_.text(font_, note, m + font_.measure(line, 24 * s) + 24 * s, y, 24 * s,
                                        v.untested || v.startup_fps < 30 ? kAmber : kTextDim);
    }
    if (active) {
        const RectF b{w_ - m - 116 * s, y - 31 * s, 116 * s, 44 * s};
        canvas_.round_rect(b, b.h / 2, kAccent.alpha(0.20f));
        canvas_.text(font_, "使用中", b.cx(), b.cy() + 8 * s, 22 * s, kAccent, true, Canvas::Align::Center);
    }
    y += line.empty() ? 0 : 42 * s;
    if (!v.unfit.empty()) paragraph(v.unfit, m, y, width, 25 * s, kAmber, 2);
    else paragraph(v.state == State::Update && !v.news.empty() ? "新版：" + v.news : v.text, m, y, width, 25 * s, kText.alpha(0.82f), 2);

    // What can be done with it.
    const float bh = 84 * s;
    y = h_ - 28 * s - bh;
    const Job& j = s_.job;
    const bool switching = j.kind == Job::Kind::Switch || j.kind == Job::Kind::Factory;
    if ((switching && (j.key == key_ || key_.empty())) || (j.kind == Job::Kind::Download && j.key == key_)) {
        const bool can = j.kind == Job::Kind::Download;
        const float bw = can ? width - 220 * s : width;
        canvas_.text(font_, j.text.empty() ? "请稍等" : j.text, m, y + 32 * s, 26 * s, kText);
        const RectF bar{m, y + 56 * s, bw, 10 * s};
        canvas_.round_rect(bar, 5 * s, kRaised);
        if (j.progress >= 0) canvas_.round_rect({bar.x, bar.y, std::max(bar.h, bar.w * static_cast<float>(std::min(1.0, j.progress))), bar.h}, 5 * s, kAccentFrom, kAccentTo);
        else canvas_.round_rect({bar.x + bar.w * 0.3f, bar.y, bar.w * 0.4f, bar.h}, 5 * s, kAccent.alpha(0.55f));
        if (can) button({w_ - m - 190 * s, y, 190 * s, bh}, "取消", Hit::Cancel, "", 0);
        return;
    }
    std::vector<std::tuple<std::string, Hit, int, bool>> b;
    if (key_.empty()) {
        b.emplace_back(s_.factory_active ? "正在使用" : "换回原厂模型", Hit::Factory, 1, !s_.factory_active && !switching);
    } else {
        const bool fits = v.unfit.empty();
        if (v.state == State::Available) b.emplace_back(v.download ? "下载 " + megabytes(v.download) : "下载", Hit::Download, 1, fits);
        if (v.state == State::Update) b.emplace_back("更新到 " + v.new_version, Hit::Download, v.active || v.stale ? 1 : 0, true);
        if (v.state != State::Available && (!v.active || v.stale)) b.emplace_back(v.stale ? "换上新版" : "使用", Hit::Use, 1, fits && !switching);
        if (v.active) b.emplace_back("换回原厂模型", Hit::Factory, 0, !switching);
        else if (v.state != State::Available) b.emplace_back("删除", Hit::Remove, 0, !switching);
    }
    float bx = m;
    const float bw = std::min(360 * s, (width - 20 * s * static_cast<float>(b.size() - 1)) / static_cast<float>(b.size()));
    for (const auto& [label, id, look, on] : b) {
        button({bx, y, bw, bh}, label, id, id == Hit::Factory ? "" : key_, look, on);
        bx += bw + 20 * s;
    }
}

void Page::draw_sources() {
    const float s = k_, m = 40 * s, width = w_ - 2 * m, top = 120 * s, rh = 124 * s, gap = 18 * s, foot = 136 * s;
    const float bottom = h_ - foot;
    scroll_max_ = std::max(0.0f, top + static_cast<float>(s_.sources.size()) * (rh + gap) - gap - bottom);
    scroll_ = std::clamp(scroll_, 0.0f, scroll_max_);
    const RectF clip{0, top - 8 * s, static_cast<float>(w_), bottom - top + 8 * s};
    canvas_.set_clip(clip);
    const auto visible = [&](const RectF& r, Hit id, const std::string& arg) {
        const float a = std::max(r.y, clip.y), b = std::min(r.bottom(), clip.bottom());
        if (b > a) box({r.x, a, r.w, b - a}, id, arg);
    };
    for (size_t i = 0; i < s_.sources.size(); ++i) {
        const SourceView& v = s_.sources[i];
        const RectF r{m, top + static_cast<float>(i) * (rh + gap) - scroll_, width, rh};
        if (r.bottom() < clip.y || r.y > clip.bottom()) continue;
        canvas_.round_rect(r, 26 * s, kTile);
        const RectF sw{r.right() - 30 * s - 96 * s, r.cy() - 27 * s, 96 * s, 54 * s};
        toggle(canvas_, sw, v.enabled);
        visible({sw.x - 20 * s, r.y, r.right() - sw.x + 20 * s, r.h}, Hit::Toggle, v.id);
        float right = sw.x - 28 * s;
        if (!v.builtin) {
            const RectF d{right - 100 * s, r.cy() - 32 * s, 100 * s, 64 * s};
            canvas_.round_rect(d, d.h / 2, pressed(Hit::RemoveSource, v.id) ? kRaisedPressed : kRaised);
            canvas_.text(font_, "删除", d.cx(), d.cy() + 9 * s, 25 * s, kText, false, Canvas::Align::Center);
            visible(d, Hit::RemoveSource, v.id);
            right = d.x - 24 * s;
        }
        const float tx = r.x + 32 * s;
        float name = right - tx;
        if (v.builtin) name -= 90 * s;
        const std::string title = font_.fit(v.title, 29 * s, name, true);
        canvas_.text(font_, title, tx, r.y + 52 * s, 29 * s, kText, true);
        if (v.builtin) {
            const RectF t{tx + font_.measure(title, 29 * s, true) + 16 * s, r.y + 26 * s, 68 * s, 36 * s};
            canvas_.round_rect(t, t.h / 2, kRaised);
            canvas_.text(font_, "内置", t.cx(), t.cy() + 7 * s, 20 * s, kTextDim, false, Canvas::Align::Center);
        }
        const bool gitlab = v.link.find("github.com/") == std::string::npos;
        canvas_.text(font_, font_.fit(std::string(gitlab ? "GitLab" : "GitHub") + " · " + v.status, 23 * s, right - tx), tx, r.y + 92 * s, 23 * s, v.trouble ? kAmber : kTextDim);
    }
    canvas_.reset_clip();
    const bool busy = s_.job.kind == Job::Kind::Check;
    const float bw = std::min(360 * s, (width - 20 * s) / 2), y = h_ - 28 * s - 84 * s;
    button({m, y, bw, 84 * s}, "添加仓库", Hit::Add, "", 1);
    button({m + bw + 20 * s, y, bw, 84 * s}, busy ? "正在检查…" : "检查更新", Hit::Check, "", 0, !busy);
    header("车辆模型", false);
}

void Page::draw_settings() {
    const float s = k_, m = 40 * s, width = w_ - 2 * m, top = 120 * s, rh = 124 * s;
    scroll_max_ = 0;
    scroll_ = 0;
    const bool by_hand = s_.fullscreen_kind == Fullscreen::ByHand, no = s_.fullscreen_kind == Fullscreen::Unsupported;
    const RectF r{m, top, width, by_hand ? rh + 40 * s : rh};
    canvas_.round_rect(r, 26 * s, pressed(Hit::Fullscreen) ? kTilePressed : kTile);
    const RectF sw{r.right() - 30 * s - 96 * s, r.cy() - 27 * s, 96 * s, 54 * s};
    toggle(canvas_, sw, s_.fullscreen && !no);
    const float tx = r.x + 32 * s, maxw = sw.x - 28 * s - tx;
    canvas_.text(font_, font_.fit("全屏 UI", 29 * s, maxw, true), tx, r.y + 52 * s, 29 * s, no ? kTextOff : kText, true);
    const char* what = no ? "还没有适配车机当前的系统版本" : by_hand ? "开启后可拖动左侧栏展开全屏" : "开启后可拖动左侧栏展开全屏，挂挡行驶时自动回到左侧";
    canvas_.text(font_, font_.fit(what, 23 * s, maxw), tx, r.y + 92 * s, 23 * s, no ? kAmber : kTextDim);
    if (by_hand) canvas_.text(font_, font_.fit("当前系统版本不会自动展开，需要手动拖动", 23 * s, maxw), tx, r.y + 130 * s, 23 * s, kAmber);
    if (!no) box(r, Hit::Fullscreen);

    // The car's picture in the tire pressure card.
    using Tire = Snapshot::Tire;
    const RectF own{m, r.bottom() + 24 * s, width, rh};
    canvas_.round_rect(own, 26 * s, press_.id == Hit::Tire && !dragging_ ? kTilePressed : kTile);
    const RectF knob{own.right() - 30 * s - 96 * s, own.cy() - 27 * s, 96 * s, 54 * s};
    const bool ok = s_.tire_ok && act_.set_tire;
    const bool changing = s_.job.kind == Job::Kind::Look || s_.job.kind == Job::Kind::Switch || s_.job.kind == Job::Kind::Factory;
    toggle(canvas_, knob, s_.tire && ok);
    const float tw = knob.x - 28 * s - tx;
    const std::string state = s_.job.kind == Job::Kind::Look && !s_.job.text.empty() ? s_.job.text : !ok ? "还没有适配车机当前的系统版本" :
                              !s_.tire ? "显示原厂图片" : s_.tire_state == Tire::Missing ? "当前模型包还没有小图，先显示原厂图片" :
                              s_.tire_state == Tire::Placed ? "小图已放好，没有显示的话点这里刷新" : s_.tire_state == Tire::Shown ? "已换成当前车模" : "换上车模后生效";
    canvas_.text(font_, font_.fit("胎压小图跟随车模", 29 * s, tw, true), tx, own.y + 52 * s, 29 * s, ok && !changing ? kText : kTextOff, true);
    canvas_.text(font_, font_.fit(state, 23 * s, tw), tx, own.y + 92 * s, 23 * s, !ok || (s_.tire && s_.tire_state == Tire::Missing) ? kAmber : kTextDim);
    if (ok && !changing) {
        box({own.x, own.y, knob.x - 20 * s - own.x, own.h}, Hit::Tire, s_.tire && s_.tire_state == Tire::Placed ? "show" : "");
        box({knob.x - 20 * s, own.y, own.right() - knob.x + 20 * s, own.h}, Hit::Tire, "switch");
    }
    header("车辆模型", false);
}

void Page::draw_add() {
    const float s = k_, m = 40 * s, width = std::min(w_ - 2 * m, 1240 * s), left = (w_ - width) / 2;
    header("添加仓库", true);
    float y = 128 * s;
    const RectF field{left, y, width, 92 * s};
    canvas_.round_rect(field, 22 * s, kTileInset);
    canvas_.round_rect_stroke(field, 22 * s, 2.5f * s, error_.empty() ? kAccent : kAmber);
    std::string shown = text_; // its end is what matters
    while (!shown.empty() && font_.measure(shown, 32 * s) > width - 64 * s) shown.erase(0, 1);
    canvas_.text(font_, shown, field.x + 28 * s, field.cy() + 11 * s, 32 * s, kText);
    const float cx = field.x + 32 * s + font_.measure(shown, 32 * s);
    canvas_.line(cx, field.cy() - 20 * s, cx, field.cy() + 20 * s, 3 * s, kAccent);
    y = field.bottom() + 42 * s;
    canvas_.text(font_, font_.fit(error_.empty() ? "公开的 GitHub 或 GitLab 仓库，末尾可以加 @分支 或 @标签" : error_, 24 * s, width), left + 6 * s, y, 24 * s, error_.empty() ? kTextDim : kAmber);
    y += 30 * s;
    const struct { const char* label; const char* text; } starts[] = {{"github.com", "https://github.com/"}, {"gitlab.com", "https://gitlab.com/"}, {"自建 GitLab", "gitlab+https://"}};
    float x = left;
    for (const auto& p : starts) {
        const RectF r{x, y, 220 * s, 62 * s};
        const bool on = text_.rfind(p.text, 0) == 0;
        canvas_.round_rect(r, r.h / 2, pressed(Hit::Prefix, p.text) ? kTilePressed : kTile);
        if (on) chosen(canvas_, r, r.h / 2, s);
        canvas_.text(font_, p.label, r.cx(), r.cy() + 9 * s, 25 * s, on ? kText : kTextDim, false, Canvas::Align::Center);
        box(r, Hit::Prefix, p.text);
        x += r.w + 16 * s;
    }
    y += 62 * s + 40 * s;
    const char* rows[] = {"1234567890", "qwertyuiop", "asdfghjkl-", "\1zxcvbnm_\2", "/.@:+"};
    const float gap = 12 * s, kw = (width - 9 * gap) / 10, kh = std::min(96 * s, (h_ - 30 * s - y - 4 * gap) / 5);
    for (int r = 0; r < 5; ++r) {
        x = left;
        for (const char* c = rows[r]; *c; ++c) {
            const RectF k{x, y, kw, kh};
            x += kw + gap;
            const char ch = shift_ && *c >= 'a' && *c <= 'z' ? static_cast<char>(*c - 32) : *c;
            const Hit id = *c == 1 ? Hit::Shift : *c == 2 ? Hit::Erase : Hit::Key;
            const std::string arg = id == Hit::Key ? std::string(1, ch) : "";
            const bool lit = pressed(id, arg);
            canvas_.round_rect(k, 16 * s, lit ? kRaisedPressed : id == Hit::Key ? kTile : kTileInset);
            if (id == Hit::Shift && shift_) chosen(canvas_, k, 16 * s, s);
            const Color ink = kText;
            if (id == Hit::Key) {
                canvas_.text(font_, arg, k.cx(), k.cy() + 12 * s, 34 * s, ink, false, Canvas::Align::Center);
            } else if (id == Hit::Shift) {
                canvas_.line(k.cx() - 14 * s, k.cy() + 2 * s, k.cx(), k.cy() - 13 * s, 4 * s, ink);
                canvas_.line(k.cx() + 14 * s, k.cy() + 2 * s, k.cx(), k.cy() - 13 * s, 4 * s, ink);
                canvas_.line(k.cx(), k.cy() - 11 * s, k.cx(), k.cy() + 14 * s, 4 * s, ink);
            } else {
                canvas_.line(k.cx() - 16 * s, k.cy(), k.cx() + 16 * s, k.cy(), 4 * s, ink);
                canvas_.line(k.cx() - 16 * s, k.cy(), k.cx() - 4 * s, k.cy() - 12 * s, 4 * s, ink);
                canvas_.line(k.cx() - 16 * s, k.cy(), k.cx() - 4 * s, k.cy() + 12 * s, 4 * s, ink);
            }
            box(k, id, arg);
        }
        if (r == 4) button({x, y, left + width - x, kh}, "添加", Hit::Submit, "", 1);
        y += kh + gap;
    }
}

void Page::draw_toast() {
    if (!toast_until_ || s_.message.empty()) return;
    const float s = k_, size = 26 * s, most = w_ - 160 * s;
    const std::string t = font_.fit(s_.message, size, most - 110 * s);
    const float tw = font_.measure(t, size) + 110 * s;
    const RectF r{(w_ - tw) / 2, (screen_ == Screen::Detail ? 22 : 132) * s, tw, 76 * s};
    const Color c = s_.message_bad ? kAmber : kGreen;
    canvas_.round_rect(r, r.h / 2, kRaised);
    canvas_.round_rect_stroke(r, r.h / 2, 2 * s, c.alpha(0.6f));
    canvas_.circle(r.x + 38 * s, r.cy(), 9 * s, c);
    canvas_.text(font_, t, r.x + 64 * s, r.cy() + 9 * s, size, kText);
    box(r, Hit::Toast);
}

void Page::draw_dialog() {
    const float s = k_, dw = std::min(760 * s, w_ - 60 * s), dh = 400 * s;
    canvas_.round_rect({-4, -4, w_ + 8.0f, h_ + 8.0f}, 0, rgb(0x000000, 0.62f));
    box({0, 0, static_cast<float>(w_), static_cast<float>(h_)}, Hit::Blocked);
    const RectF r{(w_ - dw) / 2, (h_ - dh) / 2, dw, dh};
    canvas_.round_rect(r, 34 * s, kPanel);
    canvas_.round_rect_stroke(r, 34 * s, 1.5f * s, kLine);
    const float x = r.x + 44 * s, width = dw - 88 * s;
    canvas_.text(font_, font_.fit(dialog_.title, 36 * s, width, true), x, r.y + 76 * s, 36 * s, kText, true);
    paragraph(dialog_.text, x, r.y + 134 * s, width, 27 * s, kText.alpha(0.82f), 4);
    const float bw = (width - 20 * s) / 2, y = r.bottom() - 40 * s - 84 * s;
    button({x, y, bw, 84 * s}, "取消", Hit::DialogNo, "", 0);
    button({x + bw + 20 * s, y, bw, 84 * s}, dialog_.ok, Hit::DialogOk, "", dialog_.danger ? 2 : 1);
}

} // namespace models
