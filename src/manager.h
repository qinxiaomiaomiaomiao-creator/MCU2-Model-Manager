#pragma once

#include "car.h"
#include "look.h"
#include "source.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

namespace models {

struct ManagerConfig {
    std::string home;       // kept: settings, downloaded models, pictures
    std::string builtin;    // link of the repository that is always there
    std::vector<std::string> curl = {"curl"};
    CarConfig car;
    LookConfig look;           // the car's picture in the tire pressure card
    uint64_t check_every_ms = 6ull * 3600 * 1000;
};

struct ModelView {
    enum class State { Available, Downloaded, Update }; // Update = downloaded, and the repository has another one
    std::string key;           // source id / model id
    State state = State::Available;
    bool active = false;       // it is on the car's screen
    double startup_fps = 0;    // renderer's startup sample for the active model, 0 if unavailable
    bool stale = false;        // active, but a newer one has been downloaded
    std::string name, version, new_version, author, text, news, source, unfit; // unfit = why it cannot be used, "" if it can
    bool untested = false;     // it can be used, but nobody has tried it with this version of the car's software
    bool scripts = false;
    int64_t download = 0;      // about; 0 = not known
    std::string cover;         // picture, "" while there is none
    std::vector<std::string> spin; // one per angle; the nearest there is while they are being loaded
    std::vector<std::pair<std::string, std::string>> shots; // title, picture
    bool pictures = false;     // all of them are here
    int have = 0, total = 0;   // how many
};
struct SourceView {
    std::string id, link, title, status;
    bool builtin = false, enabled = true, trouble = false;
    int count = 0;
};
struct Job {
    enum class Kind { None, Check, Download, Pictures, Switch, Factory, Look };
    Kind kind = Kind::None;
    std::string key, text;
    double progress = -1; // 0..1, -1 = not known
};
struct Snapshot {
    uint64_t version = 0;
    std::vector<ModelView> models;
    std::vector<SourceView> sources;
    Job job;
    std::string message;     // about what ended last
    bool message_bad = false;
    uint64_t message_id = 0;
    bool factory_active = true, foreign = false; // foreign = something was mounted by hand
    bool fullscreen = false;
    Fullscreen fullscreen_kind = Fullscreen::Unknown;
    Vehicle vehicle;
    // The model's picture in the tire pressure card: wanted, possible. Missing = this model has none (yet);
    // Placed = it is there, but the centre display has not been restarted since.
    enum class Tire { Own, Missing, Placed, Shown };
    bool tire = false, tire_ok = false;
    Tire tire_state = Tire::Own;
};

// Repositories, downloaded models and what the car shows. One job after the other, on its own thread.
class Manager {
public:
    explicit Manager(ManagerConfig cfg);
    ~Manager();
    void start();
    void stop();
    Snapshot snapshot() const;
    uint64_t version() const { return version_; }

    void check(bool even_if_recent);
    void download(const std::string& key);
    void pictures(const std::string& key);
    void use(const std::string& key);
    void use_factory();
    void remove(const std::string& key);
    void cancel(); // the download that runs
    bool add_source(const std::string& link, std::string& error);
    void enable_source(const std::string& id, bool on);
    void remove_source(const std::string& id);
    void reload(); // the file with the repositories was changed from outside
    void dismiss_message();
    void set_fullscreen(bool on);
    void refresh_fullscreen();
    void set_tire(bool on);
    bool idle() const;

private:
    struct Source { Repo repo; bool enabled = true, builtin = false; std::string commit, error; std::vector<Model> models; bool known = false; };
    struct Installed { std::string key, source, content, commit; Model model; };
    struct Order { Job::Kind kind; std::string key; bool flag = false; };

    void work();
    void watch();
    void push(Order o);
    Job shown_job() const; // what runs, or what the user waits for
    void do_start();
    void do_check(const std::string& only);
    void do_download(const std::string& key);
    void do_pictures(const std::string& key);
    void do_switch(const std::string& key, bool automatic = false);
    void do_factory(const std::string& why = {});
    bool build(const Installed& m, std::string& pack, std::string& error);
    bool get_pictures(const Repo& r, const std::string& commit, const Model& m, bool all, bool tire_only = false);
    void start_look();
    void do_tire(bool on);
    void fetch_tire(); // for the model on screen, if its repository has it by now
    bool apply_tire(); // the picture of the model on screen, or the car's own
    bool save_look(bool pending) const;
    void clean_up();

    void load_sources();
    bool save_sources() const;
    void load_installed();
    bool save_state() const;
    std::string dir(const char* sub) const { return cfg_.home + "/" + sub; }
    std::string picture_dir(const Model& m) const { return dir("pictures/") + m.pictures_id(); }
    std::string unfit(const Model& m) const;
    bool tested(const Model& m) const; // with the package this car has
    Installed* installed(const std::string& key);
    const Model* offered(const std::string& key, const Source** src) const;
    enum class Recovery { None, Selected, Factory };
    bool confirm_parked(Recovery automatic = Recovery::None);
    void retry_recovery();
    void step(const std::string& text, double progress = -1);
    void say(const std::string& text, bool bad = false);
    void touch(); // builds the picture of all this for the page; mu_ is held

    ManagerConfig cfg_;
    Car car_;
    Look look_;
    mutable std::mutex mu_;
    std::condition_variable wake_;
    std::deque<Order> orders_;
    std::vector<Source> sources_;
    std::vector<Installed> installed_;
    Job job_;
    Snapshot shown_;
    std::string message_;
    bool message_bad_ = false;
    uint64_t message_id_ = 0;
    // what the car shows: the key and content of our model, "" = its own
    std::string active_key_, active_content_, pending_;
    double startup_fps_ = 0;
    // Worker only. Recheck when idle so an unavailable gear signal cannot block downloads.
    Recovery recovery_ = Recovery::None;
    bool recover_tire_ = false;
    std::string base_sha_;
    std::set<std::string> base_names_; // what is in it
    std::string active_base_;          // the one the user chose the active model with
    bool car_ready_ = false, covered_ = false;
    bool fullscreen_ = false;
    Fullscreen fullscreen_kind_ = Fullscreen::Unknown;
    Vehicle vehicle_;
    bool tire_ = true, tire_ok_ = false, look_pending_ = false;
    Snapshot::Tire tire_state_ = Snapshot::Tire::Own;
    uint64_t checked_at_ = 0;
    std::atomic<uint64_t> version_{0};
    std::atomic<bool> stop_{false}, cancel_{false}, busy_{false};
    std::thread thread_;

    std::mutex watch_mu_;
    std::condition_variable watch_wake_;
    int fullscreen_req_ = -1; // -1 none, 0 off, 1 on
    bool fullscreen_refresh_ = false;
    std::thread watch_thread_;
};

} // namespace models
