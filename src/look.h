#pragma once

#include <functional>
#include <string>
#include <vector>

namespace models {

struct LookConfig {
    std::string work;  // folder for the changed copies, in memory; "" = the car's own screens are left alone
    std::string renders = "/home/godot/.Tesla/data/AssetGen"; // the car's pictures of itself: <configuration>/{day,night}/TrackMode.png
    std::string mounts = "/proc/mounts";
    std::vector<std::string> mount = {"mount"}, umount = {"umount"};
    std::vector<std::string> restart = {"sv", "restart", "/service/qtcar"};
    std::vector<std::string> pid = {"pidof", "QtCar"};
    int start_ms = 60000, settle_ms = 8000; // it has to come up within this time, and to stay up this long
};

bool tire_picture(const std::string& file); // is it a PNG like the car's own: 600 x 500 with transparency?

// The car's picture of itself in the tire pressure card. As with the models, changed copies are mounted over
// files that stay as they are, so that a reboot brings the car's own ones back. Tire pressures and warnings
// are not touched: only a picture is.
class Look {
public:
    explicit Look(LookConfig cfg) : cfg_(std::move(cfg)) {}
    bool pictures_supported() const { return !targets("day").empty(); }
    // "" = the car's own ones. `changed`: what the car finds there is not what it was.
    bool set_pictures(const std::string& day, const std::string& night, bool* changed = nullptr) const;
    // Restarts the centre display's program: the screen is black meanwhile. False = it did not come back and stay.
    bool restart_ui(const std::function<bool()>& stop, const std::function<bool()>& allowed) const;

private:
    LookConfig cfg_;
    bool mounted(const std::string& path) const;
    bool cover(const std::string& path, const std::string& with) const;
    bool uncover(const std::string& path) const;
    std::vector<std::string> targets(const char* light) const;
};

} // namespace models
