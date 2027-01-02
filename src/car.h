#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <sys/types.h>
#include <vector>

namespace models {

// What the car's software can do with the fullscreen view. The view itself is the car's own in both versions.
enum class Fullscreen {
    Unknown,     // not looked at yet
    Opens,       // 2026.26: can also be told to open
    ByHand,      // 2025.45: allowed, but only the user can drag it open
    Unsupported, // neither of them
};

// Where the UI library keeps the two "force it" settings; addresses are relative to where it is loaded.
struct FullscreenSwitches {
    Fullscreen kind = Fullscreen::Unsupported;
    struct Slot { uint64_t init = 0, value = 0; } slots[2]; // supported at all, allowed in this gear; ByHand has no init
};
// lib = the library file. Goes by what the code does, not by a version number.
FullscreenSwitches find_fullscreen_switches(const uint8_t* lib, size_t size);
// In the running process. Looks before it writes: false = not what was expected, nothing written.
bool write_fullscreen_switches(pid_t pid, uint64_t base, const FullscreenSwitches& found, bool on);

struct CarConfig {
    std::string package = "/usr/tesla/UI/assets/ap_visualization.zip"; // what the car's renderer loads
    std::string factory_dir;                                           // where its own, uncovered one is made visible
    std::string log_dir = "/var/log/apviz";
    std::vector<std::string> mount = {"mount"}, umount = {"umount"};
    std::vector<std::string> restart = {"sv", "restart", "apviz"};
    std::vector<std::string> status = {"sv", "status", "apviz"}; // says "paused" while the car has frozen it (screen off)
    std::vector<std::string> gear = {"/usr/local/bin/lv", "VAPI_shiftState"};
    std::vector<std::string> cluster_state = {"/usr/local/bin/lv", "GUI_clusterState"};
    std::vector<std::string> cluster_request = {"/usr/local/bin/sdv", "GUI_clusterStateRequest"};
    std::string qtcar_lib = "/usr/tesla/UI/lib/libQtCarGUI.so";
    std::function<bool(bool)> unlock_hook; // for tests: instead of changing QtCar
    Fullscreen hook_kind = Fullscreen::Opens; // and the version it plays
    int start_ms = 60000; // the renderer has to show the model within this time
    int settle_ms = 4000; // and to stay quiet this long
};

enum class Gear { Unknown, Park, Other };
Gear parse_gear(const std::string& text);
bool parse_cluster_fullscreen(const std::string& text);

struct Vehicle { std::string car, wheel; }; // MODEL_3, PINWHEEL_18; "" = not known
void read_vehicle(const std::string& log, Vehicle& v); // the last ones named in it

// What the renderer wrote after it was started with a model.
class StartCheck {
public:
    explicit StartCheck(std::vector<std::string> ours) : ours_(std::move(ours)) {}
    void add(const std::string& text);
    bool shown() const { return loaded_ && frames_; }
    double fps() const { return fps_; } // last valid sample since the latest model load, or 0
    const std::string& trouble() const { return trouble_; } // a line about a file of the model that could not be used
private:
    void line(const std::string& l);
    std::vector<std::string> ours_;
    std::string rest_, trouble_;
    bool loaded_ = false, frames_ = false;
    double fps_ = 0;
};

// The car's package is on a read-only disk: a model's package is mounted over it. Nothing of the car is changed,
// and after a reboot the car's own one is there again.
class Car {
public:
    explicit Car(CarConfig cfg) : cfg_(std::move(cfg)) {}
    bool prepare();                       // makes the car's own package readable even while it is covered
    std::string factory() const;          // its path
    bool covered() const;                 // is something mounted over it?
    bool shows(const std::string& pack) const;
    Gear gear() const;
    bool fullscreen() const;
    bool set_fullscreen(bool on) const;
    Fullscreen fullscreen_kind(); // reads the library once; one thread only, as the next one
    bool set_fullscreen_unlock(bool on);
    Vehicle vehicle() const;
    bool cover(const std::string& pack);  // instead of whatever is there now
    bool uncover();
    // Restarts the renderer and waits until it shows the car; time while
    // the screen is off does not count. "" = fine, else what went wrong.
    // Optional startup sample only. 0 on failure or when the renderer gave no rate.
    std::string restart(const std::vector<std::string>& ours, const std::function<bool()>& stop = {},
                        const std::function<void()>& paused = {}, double* fps_out = nullptr) const;

private:
    CarConfig cfg_;
    FullscreenSwitches switches_{Fullscreen::Unknown, {}};
};

} // namespace models
