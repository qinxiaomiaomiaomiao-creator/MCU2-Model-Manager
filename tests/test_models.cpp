// Offline: curl, mount, umount, sv and lv are scripts in a temporary folder.
#include "manager.h"
#include "page.h"
#include "zip.h"

#include "common/log.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <elf.h>
#include <fstream>
#include <functional>
#include <map>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

using namespace models;
using State = ModelView::State;

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "[FAIL] line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)

namespace {
struct Temp {
    std::string dir;
    Temp() { char d[] = "/tmp/apviz_models_XXXXXX"; CHECK(::mkdtemp(d)); dir = d; }
    ~Temp() { remove_tree(dir); }
};
void script(const std::string& path, const std::string& text) { CHECK(write_file(path, "#!/bin/sh\n" + text)); ::chmod(path.c_str(), 0700); }
uint32_t crc(const std::string& s) { return static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(s.data()), static_cast<uInt>(s.size()))); }

// A zip as other programs write them; every other member deflated.
void make_zip(const std::string& path, const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out, dir;
    const auto p = [](std::string& s, uint64_t v, int n) { while (n--) { s += static_cast<char>(v); v >>= 8; } };
    int i = 0;
    for (const auto& file : files) {
        const auto& name = file.first;
        const auto& data = file.second;
        std::string body = data;
        const bool deflated = i++ % 2;
        if (deflated) {
            z_stream z{};
            CHECK(deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
            body.assign(deflateBound(&z, data.size()) + 16, 0);
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
            z.avail_in = static_cast<uInt>(data.size());
            z.next_out = reinterpret_cast<Bytef*>(&body[0]);
            z.avail_out = static_cast<uInt>(body.size());
            CHECK(deflate(&z, Z_FINISH) == Z_STREAM_END);
            body.resize(z.total_out);
            deflateEnd(&z);
        }
        const auto fields = [&](std::string& s) { p(s, 20, 2); p(s, 0, 2); p(s, deflated ? 8 : 0, 2); p(s, 0x5a21, 4); p(s, crc(data), 4); p(s, body.size(), 4); p(s, data.size(), 4); p(s, name.size(), 2); };
        p(dir, 0x02014b50, 4); p(dir, 20, 2); fields(dir); p(dir, 9, 2); p(dir, 0, 10); p(dir, out.size(), 4); dir += name + std::string("UU\x05\0hello", 9);
        p(out, 0x04034b50, 4); fields(out); p(out, 5, 2); out += name + "extra" + body;
    }
    const size_t at = out.size();
    out += dir;
    p(out, 0x06054b50, 4); p(out, 0, 4); p(out, files.size(), 2); p(out, files.size(), 2); p(out, dir.size(), 4); p(out, at, 4); p(out, 7, 2);
    out += "comment"; // git hosts put the commit here
    CHECK(write_file(path, out));
}
std::string text_of(const Zip& z, const std::string& name) {
    std::string s;
    const auto* e = z.find(name);
    return e && z.unpack(*e, s) ? s : "<none>";
}

void test_parts() {
    CHECK(sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    for (const char* good : {"Ego/3/Model_3.tscn", ".import/a.png-1.s3tc.stex"}) CHECK(safe_path(good));
    for (const char* bad : {"", "/a", "a/", "a//b", "../a", "a/../b", "a/./b", "a b", "a\\b", "a\nb", "a\"b"}) CHECK(!safe_path(bad));

    Json j;
    CHECK(Json::parse(" {\"a\":[1,-2.5e1,true,null,\"\\u4f60\\ud83d\\ude97\\n\"],\"b\":{}} ", j));
    CHECK(j["a"].items().size() == 5 && j["a"].items()[1].num() == -25 && j["a"].items()[4].str() == "你🚗\n" && j["x"]["y"].is(Json::Type::Null));
    Json k;
    CHECK(Json::parse(j.dump(), k) && k.dump() == j.dump());
    for (const char* bad : {"", "{", "[1,]", "{\"a\"}", "\"a", "[1] x", "tru", "{\"a\":1,}", "[\"\\x\"]", "-"}) CHECK(!Json::parse(bad, j));
    CHECK(!Json::parse(std::string(100000, '['), j));

    Repo r;
    std::string e;
    const auto link = [&](const std::string& s) { r = {}; e.clear(); return Repo::parse(s, r, e) ? r.link() : "!" + e; };
    CHECK(link("https://github.com/DooperJ/tesla-apviz-models") == "https://github.com/DooperJ/tesla-apviz-models" && r.host == Repo::Host::GitHub && r.title() == "DooperJ/tesla-apviz-models");
    CHECK(link(" github.com/a/b.git/ ") == "https://github.com/a/b");
    CHECK(link("https://github.com/a/b/tree/feature/x") == "https://github.com/a/b@feature/x");
    CHECK(link("https://github.com/a/b@v1.2") == "https://github.com/a/b@v1.2" && r.ref == "v1.2");
    CHECK(link("https://gitlab.com/g/sub/p/-/tree/dev") == "https://gitlab.com/g/sub/p@dev" && r.host == Repo::Host::GitLab);
    CHECK(link("gitlab+https://git.example.com:8443/g/p@main") == "gitlab+https://git.example.com:8443/g/p@main" && link(r.link()) == r.link());
    for (const char* bad : {"", "https://github.com/a", "https://github.com/a/b/c", "http://github.com/a/b", "git@github.com:a/b.git", "https://example.com/a/b",
                            "https://github.com/a/b\"c", "https://github.com/a/..", "https://github.com/a/b@x\ny", "https://gitlab.com/a", "github+https://x.com/a/b"}) CHECK(link(bad)[0] == '!' && e.size() > 6);
    CHECK(Repo::parse("https://github.com/a/b@v1", r, e) && r.commit_urls()[1] == "https://api.github.com/repos/a/b/commits/v1 Accept: application/vnd.github.sha");
    CHECK(r.file_urls("c0", "p/q.jpg")[1] == "https://cdn.jsdelivr.net/gh/a/b@c0/p/q.jpg" && r.manifest_urls("c0", "x").size() == 3);
    for (const auto& u : r.manifest_urls("c0", "x")) CHECK(u.find("jsdelivr") == std::string::npos);
    const std::string c(40, 'a'), d(40, 'b'), t(40, 'c'), u(40, 'd');
    const auto line = [](std::string s) { char n[5]; std::snprintf(n, 5, "%04zx", s.size() + 4); return n + s; };
    std::string refs = line("# service=git-upload-pack\n") + "0000" + line(c + " HEAD" + std::string(1, '\0') + "symref=HEAD:refs/heads/main\n") + line(c + " refs/heads/main\n") +
                       line(d + " refs/heads/dev\n") + line(t + " refs/tags/v1\n") + line(u + " refs/tags/v1^{}\n") + line(t + " refs/tags/v2\n") + "0000";
    CHECK(find_commit(refs, "") == c && find_commit(refs, "dev") == d && find_commit(refs, "v1") == u && find_commit(refs, "v2") == t && find_commit(refs, "no").empty() && find_commit(d, "dev") == d);
    CHECK(find_commit("<html>", "").empty() && find_commit("", "").empty() && find_commit("ffff" + c, "").empty());

    CHECK(parse_gear("P\n") == Gear::Park && parse_gear("VAPI_shiftState = \"D\"") == Gear::Other && parse_gear("GEAR_PARK") == Gear::Park && parse_gear("SNA") == Gear::Unknown && parse_gear("") == Gear::Unknown);
    CHECK(parse_cluster_fullscreen("Expanded\n") && parse_cluster_fullscreen("GUI_clusterState = \"Expanded\"") && !parse_cluster_fullscreen("Normal") && !parse_cluster_fullscreen("<invalid>") && !parse_cluster_fullscreen(""));
    Vehicle v;
    read_vehicle("x load_ego:MODEL_Y\nload_ego:MODEL_3\nset_wheel_type_by_gtw_name: PINWHEEL_18\n", v);
    CHECK(v.car == "MODEL_3" && v.wheel == "PINWHEEL_18");
    StartCheck a({"Ego/F1/F1_Body.mesh"});
    a.add("drawn frames: 500, avg frame rate: 50\n");
    CHECK(a.fps() == 0);
    a.add("drawn frames: 1\nfailed to find ego/model\nERROR: load_interactive: res://Ego/3/x\nLoading ego mo");
    CHECK(!a.shown());
    a.add("del:res://Ego/3/Model_3.tscn\ndrawn frames: 600, avg frame rate: 59\n");
    CHECK(a.shown() && a.trouble().empty() && a.fps() == 59);
    a.add("drawn frames: 250, avg frame ra");
    a.add("te: 25.5\r\n");
    for (const char* bad : {"-1", "0", "nan", "inf", "5.4.3", "21x", ""}) {
        a.add(std::string("avg frame rate: ") + bad + "\n");
        CHECK(a.fps() == 25.5);
    }
    a.add("Loading ego model:res://Ego/3/Model_3.tscn\n");
    CHECK(a.fps() == 0);
    a.add("ERROR: Failed loading resource: res://Ego/F1/F1_Body.mesh.\n");
    CHECK(!a.trouble().empty());

    std::string out;
    CHECK(run({"cat"}, std::string(300000, 'x'), &out, 5000) == 0 && out.size() == 300000);
    CHECK(run({"sh", "-c", "exit 3"}, "", nullptr, 5000) == 3 && run({"/nowhere"}, "", nullptr, 5000) == 127 && run({"sleep", "9"}, "", nullptr, 200) == -1);
}

void test_zip() {
    Temp t;
    const std::string big(300000, 'q');
    make_zip(t.dir + "/base", {{"project.binary", "p"}, {"Ego/3/Model_3.tscn", "old"}, {"Ego/3/b", big}, {"z", "zz"}});
    make_zip(t.dir + "/over", {{"Ego/3/Model_3.tscn", "new"}, {"Ego/F1/new.mesh", big + "1"}});
    const std::string sha = overlay_zip(t.dir + "/base", t.dir + "/over", t.dir + "/out");
    CHECK(sha.size() == 64 && sha == sha256_file(t.dir + "/out") && overlay_zip(t.dir + "/base", t.dir + "/over", t.dir + "/out2") == sha);
    Zip z;
    CHECK(z.open(t.dir + "/out") && z.entries().size() == 5);
    CHECK(text_of(z, "Ego/3/Model_3.tscn") == "new" && text_of(z, "Ego/F1/new.mesh") == big + "1" && text_of(z, "Ego/3/b") == big && text_of(z, "z") == "zz" && text_of(z, "no") == "<none>");
    CHECK(std::system(("python3 -c \"import zipfile,sys; z=zipfile.ZipFile('" + t.dir + "/out'); sys.exit(z.testzip() is not None or len(z.namelist()) != 5)\"").c_str()) == 0);
    std::string raw = read_file(t.dir + "/over");
    for (const size_t cut : {size_t(10), raw.size() / 2, raw.size() - 30}) { write_file(t.dir + "/cut", raw.substr(0, cut)); Zip c; CHECK(!c.open(t.dir + "/cut")); }
    raw[54] ^= 1; // in the first member
    write_file(t.dir + "/bad", raw);
    Zip b;
    CHECK(b.open(t.dir + "/bad") && b.sha256(b.entries()[0]).empty() && !b.sha256(b.entries()[1]).empty());
    make_zip(t.dir + "/twice", {{"a", "1"}, {"a", "2"}});
    CHECK(!b.open(t.dir + "/twice"));
}

// A car and the internet.
struct World {
    Temp t;
    ManagerConfig cfg;
    std::string car, web;
    World() {
        car = t.dir + "/car";
        web = t.dir + "/web";
        for (const char* d : {"/car/assets", "/car/log", "/web"}) make_dirs(t.dir + d);
        make_zip(car + "/assets/ap.zip", {{"project.binary", "p"}, {"Ego/3/Model_3.tscn", "own"}, {"Ego/3/b", "b"}});
        write_file(car + "/log/current", "load_ego:MODEL_3\nset_wheel_type_by_gtw_name: PINWHEEL_18\n");
        // "Mounted" is a hard link in the file's place; own.zip is what lies under it.
        CHECK(::link((car + "/assets/ap.zip").c_str(), (car + "/own.zip").c_str()) == 0);
        script(t.dir + "/mount", "echo \"$@\" >> " + car + "/mounts\n[ ! -e " + car + "/no-mount ] || exit 1\nif [ -d \"$2\" ]; then ln " + car + "/own.zip \"$3/ap.zip\"; else ln -f \"$2\" \"$3\"; fi\n");
        script(t.dir + "/umount", "ln -f " + car + "/own.zip \"$2\"\n");
        script(t.dir + "/sv", "echo x >> " + car + "/restarts\nL=" + car + "/log/current\n[ ! -e " + car + "/dead ] || exit 0\n"
               "if grep -q BROKEN " + car + "/assets/ap.zip; then echo 'ERROR: Failed loading resource: res://Ego/F1/new.mesh' >> $L; fi\n"
               "echo 'Loading ego model:res://Ego/3/Model_3.tscn' >> $L; echo 'drawn frames: 60 avg frame rate: 60' >> $L\n");
        script(t.dir + "/lv", "cat " + car + "/gear\n");
        write_file(car + "/gear", "P\n");
        // curl: each address is a file in web/, / written as %
        script(t.dir + "/curl", "[ \"$1\" = -q ] || exit 2\nfor a; do case \"$a\" in -K) exit 2;; --url|--output) k=${a#--};; *) [ -z \"$k\" ] || echo \"$k = $a\"; k=;; esac; done > " + t.dir + "/cfg.$$\nI=0\n[ ! -e " + web + "/offline ] || { grep -c '^url' " + t.dir + "/cfg.$$ | while read n; do while [ $n -gt 0 ]; do n=$((n-1)); echo @$n 000 >&2; done; done; rm " + t.dir + "/cfg.$$; exit 6; }\n"
               "R=0\nwhile read -r k e v; do case $k in url) u=$(echo \"$v\" | tr -d '\"' | sed 's#^https://##; s#/#%#g');; output) o=$(echo \"$v\" | tr -d '\"')\n"
               "echo \"$u\" >> " + web + "/asked\n[ ! -e \"" + web + "/slow\" ] || sleep 5\nif [ -e \"" + web + "/$u\" ]; then cp \"" + web + "/$u\" \"$o\"; echo @$I 200 >&2; R=0; else echo @$I 404 >&2; R=22; fi; I=$((I+1));; esac; done < " + t.dir + "/cfg.$$\nrm " + t.dir + "/cfg.$$\nexit $R\n");
        cfg.home = t.dir + "/home";
        cfg.builtin = "https://github.com/me/cars";
        cfg.curl = {t.dir + "/curl"};
        cfg.car.package = car + "/assets/ap.zip";
        cfg.car.factory_dir = t.dir + "/run/factory";
        cfg.car.log_dir = car + "/log";
        cfg.car.mount = {t.dir + "/mount"};
        cfg.car.umount = {t.dir + "/umount"};
        cfg.car.restart = {t.dir + "/sv"};
        cfg.car.gear = {t.dir + "/lv"};
        cfg.car.status = {"cat", car + "/status"};
        write_file(car + "/status", "run: apviz");
        cfg.car.start_ms = 800;
        cfg.car.settle_ms = 200;
    }
    std::string base() const { return sha256_file(car + "/own.zip"); }
    static Json entry(const std::string& path, const std::string& data) { Json j = Json::object(); j.set("path", path).set("size", static_cast<int64_t>(data.size())).set("sha256", sha256(data)); return j; }
    struct Offer { std::string version = "1.0", scene = "f1", mesh = "mesh", wheel = "PINWHEEL_18", base = "", path = "Ego/F1/new.mesh", needs = "", scene_path = "Ego/3/Model_3.tscn"; };
    // Puts a commit of host/repo online.
    void publish(const std::string& where, char commit, const Offer& o, bool gitlab = false) {
        const std::string c(40, commit), pic = "jpeg " + o.scene;
        Json files = Json::array(), m = Json::object(), req = Json::object(), all = Json::object(), list = Json::array(), prev = Json::object(), spin = Json::array(), w = Json::array(), b = Json::array();
        files.push(entry(o.scene_path, o.scene));
        files.push(entry(o.path, o.mesh));
        spin.push(entry("preview/spin_00.jpg", pic));
        spin.push(entry("preview/spin_01.jpg", pic + "2"));
        w.push(o.wheel);
        b.push(o.base.empty() ? base() : o.base);
        req.set("wheels", w).set("base_sha256", b);
        prev.set("spin", spin);
        m.set("id", "f1").set("name", "F1").set("version", o.version).set("root", "res").set("requires", req).set("preview", prev).set("files", files);
        if (!o.needs.empty()) { Json n = Json::array(); n.push("Ego/3/Model_3.tscn"); n.push(o.needs); m.set("needs", n); }
        list.push(m);
        all.set("format", int64_t(1)).set("models", list);
        std::string flat = where;
        std::replace(flat.begin(), flat.end(), '/', '%');
        const std::string raw = gitlab ? flat + "%-%raw%" + c + "%" : "raw.githubusercontent.com" + flat.substr(10) + "%" + c + "%";
        write_file(web + "/" + flat + ".git%info%refs?service=git-upload-pack", "0032" + c + " HEAD\n0000");
        write_file(web + "/" + raw + "apviz.json", all.dump());
        for (const auto& f : files.items()) {
            std::string name = f["path"].str();
            std::replace(name.begin(), name.end(), '/', '%');
            write_file(web + "/" + raw + "res%" + name, f["path"].str() == o.scene_path ? o.scene : o.mesh);
        }
        write_file(web + "/" + raw + "preview%spin_00.jpg", pic);
        write_file(web + "/" + raw + "preview%spin_01.jpg", pic + "2");
        make_zip(web + "/" + (gitlab ? flat + "%-%archive%" + c + "%model.zip" : "codeload.github.com" + flat.substr(10) + "%zip%" + c),
                 {{"cars-" + c + "/", ""}, {"cars-" + c + "/res/" + o.scene_path, o.scene}, {"cars-" + c + "/res/" + o.path, o.mesh}, {"cars-" + c + "/preview/spin_01.jpg", pic + "2"}});
    }
    int count(const std::string& f) const { const std::string s = read_file(f); return static_cast<int>(std::count(s.begin(), s.end(), '\n')); }
    std::string scene() const { Zip z; return z.open(car + "/assets/ap.zip") ? text_of(z, "Ego/3/Model_3.tscn") : "<broken>"; }
};
bool settled(const Manager& m) {
    for (const uint64_t end = carplay::now_ms() + 15000; carplay::now_ms() < end; ::usleep(5000)) if (m.idle()) return true;
    return false;
}
const ModelView* find(const Snapshot& s, const std::string& key) {
    for (const auto& m : s.models) if (m.key == key) return &m;
    return nullptr;
}

void test_manager() {
    World w;
    Repo r;
    std::string e;
    CHECK(Repo::parse(w.cfg.builtin, r, e));
    const std::string key = r.id() + "/f1";
    w.publish("github.com/me/cars", 'a', {});
    {
        Manager m(w.cfg);
        m.start();
        CHECK(settled(m) && m.snapshot().models.empty() && m.snapshot().factory_active && m.snapshot().vehicle.wheel == "PINWHEEL_18");
        m.check(false);
        CHECK(settled(m));
        Snapshot s = m.snapshot();
        CHECK(s.models.size() == 1 && s.models[0].key == key && s.models[0].state == State::Available && s.models[0].unfit.empty() && s.models[0].spin.size() == 2 && s.models[0].spin[0] == s.models[0].spin[1] && !s.models[0].pictures);
        CHECK(s.models[0].download == 6 && s.models[0].have == 1);
        CHECK(read_file(w.web + "/asked").find("spin_01.jpg") == std::string::npos);
        const int asked = w.count(w.web + "/asked");
        m.check(false); // not again so soon
        CHECK(settled(m) && w.count(w.web + "/asked") == asked);
        m.pictures(key);
        CHECK(settled(m) && m.snapshot().models[0].pictures);
        // Not while driving.
        m.download(key);
        CHECK(settled(m) && find(m.snapshot(), key)->state == State::Downloaded && w.scene() == "own" && w.count(w.car + "/restarts") == 0);
        const auto requests = read_file(w.web + "/asked");
        CHECK(requests.find("res%Ego%F1%new.mesh") != std::string::npos);
        CHECK(requests.find("codeload") == std::string::npos && requests.find("%archive%") == std::string::npos);
        write_file(w.car + "/gear", "D\n");
        m.use(key);
        CHECK(settled(m) && m.snapshot().factory_active && m.snapshot().message_bad && w.count(w.car + "/restarts") == 0);
        write_file(w.car + "/gear", "P\n");
        m.use(key);
        CHECK(settled(m));
        s = m.snapshot();
        CHECK(!s.factory_active && find(s, key)->active && !s.message_bad && w.scene() == "f1" && w.count(w.car + "/restarts") == 1);
        CHECK(find(s, key)->startup_fps == 60);
        CHECK(sha256_file(w.car + "/own.zip") == w.base()); // never written to
        m.remove(key); // is in use
        CHECK(find(m.snapshot(), key)->state == State::Downloaded);
        // A new version is offered, taken, and used when the user says so.
        w.publish("github.com/me/cars", 'b', {"1.1", "f1-new", "mesh2"});
        m.check(true);
        CHECK(settled(m) && find(m.snapshot(), key)->state == State::Update && find(m.snapshot(), key)->new_version == "1.1" && w.scene() == "f1");
        // A same-size corrupt response must never fall back to the intact repository ZIP.
        const std::string mesh = w.web + "/raw.githubusercontent.com%me%cars%" + std::string(40, 'b') + "%res%Ego%F1%new.mesh";
        CHECK(write_file(mesh, "wrong"));
        m.download(key);
        CHECK(settled(m) && m.snapshot().message_bad && find(m.snapshot(), key)->version == "1.0");
        CHECK(list_dir(w.cfg.home + "/tmp").empty() && w.scene() == "f1");
        CHECK(write_file(mesh, "mesh2"));
        m.download(key);
        CHECK(settled(m) && find(m.snapshot(), key)->stale && find(m.snapshot(), key)->active && w.scene() == "f1");
        m.use(key);
        CHECK(settled(m) && !find(m.snapshot(), key)->stale && w.scene() == "f1-new");
        CHECK(list_dir(w.cfg.home + "/packs").size() == 4); // two, with their sums
    }
    // The app is started again: nothing happens to the picture.
    {
        Manager m(w.cfg);
        m.start();
        CHECK(settled(m) && find(m.snapshot(), key)->active && w.count(w.car + "/restarts") == 2);
    }
    // The car is started again: its own is there, ours comes back, but not while driving.
    CHECK(std::system((w.t.dir + "/umount -l " + w.car + "/assets/ap.zip").c_str()) == 0 && w.scene() == "own");
    write_file(w.car + "/gear", "D\n");
    {
        Manager m(w.cfg);
        m.start();
        ::usleep(1500000);
        CHECK(w.scene() == "own" && !m.idle());
        write_file(w.car + "/gear", "<invalid>\n");
        const int before = w.count(w.web + "/asked");
        m.check(true);
        ::usleep(1500000);
        CHECK(w.count(w.web + "/asked") > before && w.scene() == "own" && !m.idle());
        CHECK(w.count(w.car + "/restarts") == 2);
        write_file(w.car + "/gear", "P\n");
        CHECK(settled(m) && w.scene() == "f1-new" && find(m.snapshot(), key)->active);
        m.use_factory();
        CHECK(settled(m) && w.scene() == "own" && m.snapshot().factory_active);
        m.remove(key);
        CHECK(find(m.snapshot(), key)->state == State::Available && list_dir(w.cfg.home + "/models").empty());
    }
    // One the renderer cannot load, one that never shows up, and a mount that fails: the car's own comes back.
    w.publish("github.com/me/cars", 'c', {"1.2", "x", "BROKEN"});
    {
        Manager m(w.cfg);
        m.start();
        m.check(true);
        CHECK(settled(m));
        m.download(key);
        m.use(key);
        CHECK(settled(m) && w.scene() == "own" && m.snapshot().factory_active && m.snapshot().message_bad);
        w.publish("github.com/me/cars", 'd', {"1.3", "ok", "fine"});
        m.check(true);
        CHECK(settled(m));
        m.download(key);
        write_file(w.car + "/dead", "");
        m.use(key);
        CHECK(settled(m) && w.scene() == "own" && m.snapshot().message_bad);
        // The screen goes off right after the switch: it waits, however long that is.
        write_file(w.car + "/status", "run: apviz: (pid 1) 9s, normally down, paused");
        m.use(key);
        ::usleep(2800000);
        CHECK(!m.idle() && m.snapshot().job.text.find("屏幕") != std::string::npos);
        ::unlink((w.car + "/dead").c_str());
        write_file(w.car + "/status", "run: apviz");
        CHECK(std::system((w.t.dir + "/sv").c_str()) == 0);
        CHECK(settled(m) && w.scene() == "ok" && !m.snapshot().message_bad);
        m.use_factory();
        CHECK(settled(m) && w.scene() == "own");
        write_file(w.car + "/no-mount", "");
        m.use(key);
        CHECK(settled(m) && w.scene() == "own" && m.snapshot().message_bad && m.snapshot().factory_active);
        ::unlink((w.car + "/no-mount").c_str());
        m.use(key);
        CHECK(settled(m) && w.scene() == "ok");
    }
    // It was killed in the middle of a switch: do not try that one again.
    std::string state = read_file(w.cfg.home + "/state/state.json");
    state.replace(state.find("\"pending\":\"\""), 12, "\"pending\":\"" + key + "\"");
    write_file(w.cfg.home + "/state/state.json", state);
    {
        const int before = w.count(w.car + "/restarts");
        write_file(w.car + "/gear", "R\n");
        Manager m(w.cfg);
        m.start();
        ::usleep(700000);
        CHECK(!m.idle() && w.scene() == "ok" && w.count(w.car + "/restarts") == before);
        write_file(w.car + "/gear", "<invalid>\n");
        ::usleep(1300000);
        CHECK(!m.idle() && w.scene() == "ok" && w.count(w.car + "/restarts") == before);
        write_file(w.car + "/gear", "P\n");
        CHECK(settled(m) && w.scene() == "own" && m.snapshot().factory_active);
        CHECK(w.count(w.car + "/restarts") == before + 1);
        m.use(key);
        CHECK(settled(m) && w.scene() == "ok");
    }
    // A new software version of the car: its package is another one, ours does not fit.
    ::unlink((w.car + "/own.zip").c_str());
    ::unlink((w.car + "/assets/ap.zip").c_str());
    remove_tree(w.t.dir + "/run");
    make_zip(w.car + "/assets/ap.zip", {{"project.binary", "p2"}, {"Ego/3/Model_3.tscn", "own2"}, {"scripts/skin.gdc", "s"}, {"Ego/3/Glass.png.import", "i"}});
    CHECK(::link((w.car + "/assets/ap.zip").c_str(), (w.car + "/own.zip").c_str()) == 0);
    {
        Manager m(w.cfg);
        m.start();
        // It is not put back by itself, but the user can try it.
        CHECK(settled(m) && w.scene() == "own2" && m.snapshot().factory_active && m.snapshot().message_bad);
        CHECK(find(m.snapshot(), key)->unfit.empty() && find(m.snapshot(), key)->untested);
        m.use(key);
        CHECK(settled(m) && w.scene() == "ok" && find(m.snapshot(), key)->active);
    }
    // The car is restarted: this time the user has agreed to it.
    ::unlink((w.car + "/assets/ap.zip").c_str());
    CHECK(::link((w.car + "/own.zip").c_str(), (w.car + "/assets/ap.zip").c_str()) == 0);
    remove_tree(w.t.dir + "/run");
    {
        Manager m(w.cfg);
        m.start();
        CHECK(settled(m) && w.scene() == "ok" && !m.snapshot().message_bad);
        // Looked at is what is in the car's package, not which one it is.
        const auto offer = [&](char commit, const World::Offer& o) {
            w.publish("github.com/me/cars", commit, o);
            m.check(true);
            CHECK(settled(m));
            m.download(key);
            CHECK(settled(m));
            return *find(m.snapshot(), key);
        };
        World::Offer o{"1.4", "x"};
        o.base = std::string(64, '0');
        o.needs = "project.binary";
        CHECK(offer('5', o).unfit.empty() && find(m.snapshot(), key)->untested);
        o.needs = "scripts/skin.gd"; // packed as .gdc, see below
        CHECK(offer('6', o).unfit.empty());
        o.needs = "Ego/3/Glass.png"; // packed as .import
        CHECK(offer('7', o).unfit.empty());
        o.needs = "Ego/3/Gone.material";
        CHECK(!offer('8', o).unfit.empty() && !find(m.snapshot(), key)->untested);
        m.use(key);
        CHECK(settled(m) && w.scene() == "ok" && m.snapshot().message_bad);
        o.needs.clear();
        o.scene_path = "Ego/3/Model_3_New.tscn"; // would never be shown
        CHECK(!offer('9', o).unfit.empty());
        o = {"1.5", "tested"};
        CHECK(offer('a', o).unfit.empty() && !find(m.snapshot(), key)->untested);
    }
}

void test_reuse() {
    World w;
    Repo source;
    std::string error;
    CHECK(Repo::parse(w.cfg.builtin, source, error));
    const auto red = source.id() + "/red", blue = source.id() + "/blue";
    const auto home = w.cfg.home + "/models/" + source.id() + ".";
    const auto asked = w.web + "/asked";
    Manager m(w.cfg);
    m.start();
    CHECK(settled(m));

    // The custom archive has identical mesh data. It is not a donor for the built-in source.
    w.publish("gitlab.com/other/cars", 'd', {}, true);
    CHECK(m.add_source("https://gitlab.com/other/cars", error) && settled(m));
    CHECK(m.snapshot().models.size() == 1);
    m.download(m.snapshot().models[0].key);
    CHECK(settled(m) && m.snapshot().models[0].state == State::Downloaded);
    CHECK(read_file(asked).find("%archive%") != std::string::npos);

    const auto offer = [&](char rev, const std::string& paint) {
        World::Offer o;
        o.scene = "body";
        o.path = "Ego/" + paint + "/wheel.mesh";
        w.publish("github.com/me/cars", rev, o);
        const auto base = w.web + "/raw.githubusercontent.com%me%cars%" + std::string(40, rev) + "%";
        Json manifest;
        CHECK(Json::parse(read_file(base + "apviz.json"), manifest));
        Json model = manifest["models"].items().front(), files = model["files"], models = Json::array();
        files.push(World::entry("Ego/" + paint + "/studio.stex", "stex"));
        files.push(World::entry("Ego/" + paint + "/paint.shader", "code"));
        models.push(model.set("id", paint).set("files", files));
        CHECK(write_file(base + "apviz.json", manifest.set("models", models).dump()));
        CHECK(write_file(base + "res%Ego%" + paint + "%studio.stex", "stex"));
        CHECK(write_file(base + "res%Ego%" + paint + "%paint.shader", "code"));
        m.check(true);
        CHECK(settled(m) && find(m.snapshot(), source.id() + "/" + paint));
        CHECK(write_file(asked, ""));
    };
    offer('a', "red");
    m.download(red);
    CHECK(settled(m) && find(m.snapshot(), red)->state == State::Downloaded);
    CHECK(read_file(asked).find("red%wheel.mesh") != std::string::npos);
    const auto donor = home + "red/files.zip", original = sha256_file(donor);
    offer('b', "blue");

    // Half of the bytes are local. Cancel the remaining network batch, then retry.
    CHECK(write_file(w.web + "/slow", ""));
    m.download(blue);
    for (int i = 0; i < 500 && !w.count(asked); ++i) ::usleep(10000);
    const auto job = m.snapshot().job;
    CHECK(w.count(asked) && job.kind == Job::Kind::Download && job.key == blue && job.progress == 0.5);
    m.cancel();
    CHECK(settled(m) && !m.snapshot().message_bad && find(m.snapshot(), blue)->state == State::Available);
    CHECK(list_dir(w.cfg.home + "/tmp").empty() && sha256_file(donor) == original);
    CHECK(::unlink((w.web + "/slow").c_str()) == 0 && write_file(asked, ""));

    m.download(blue);
    CHECK(settled(m) && find(m.snapshot(), blue)->state == State::Downloaded);
    const auto requests = read_file(asked);
    CHECK(w.count(asked) == 2 && requests.find("blue%paint.shader") != std::string::npos &&
          requests.find("Model_3.tscn") != std::string::npos);
    const auto verify = [&] {
        Zip z;
        CHECK(z.open(home + "blue/files.zip") && z.entries().size() == 4);
        CHECK(text_of(z, "Ego/blue/wheel.mesh") == "mesh" && text_of(z, "Ego/blue/studio.stex") == "stex");
        CHECK(list_dir(w.cfg.home + "/tmp").empty() && w.scene() == "own");
    };
    verify();

    // A valid ZIP with a same-size wrong mesh and a truncated texture must fall back per file.
    m.remove(blue);
    make_zip(donor, {{"Ego/red/wheel.mesh", "oops"}, {"Ego/red/studio.stex", "s"}});
    CHECK(write_file(asked, ""));
    m.download(blue);
    CHECK(settled(m) && find(m.snapshot(), blue)->state == State::Downloaded);
    CHECK(w.count(asked) == 4 && read_file(asked).find("blue%wheel.mesh") != std::string::npos &&
          read_file(asked).find("blue%studio.stex") != std::string::npos);
    verify();
}

void test_recovery() {
    World w;
    Repo repo;
    std::string error;
    CHECK(Repo::parse(w.cfg.builtin, repo, error));
    const auto key = repo.id() + "/f1";
    const auto gear = w.car + "/gear";
    const auto restarts = [&] { return w.count(w.car + "/restarts"); };
    const auto until = [](const auto& done) {
        for (int i = 0; i < 500; ++i) {
            if (done()) return true;
            ::usleep(20000);
        }
        return false;
    };
    w.publish("github.com/me/cars", '1', {});
    {
        Manager m(w.cfg);
        m.start();
        m.check(true);
        CHECK(settled(m) && find(m.snapshot(), key));
        m.download(key);
        m.use(key);
        CHECK(settled(m) && w.scene() == "f1" && restarts() == 1);
    }
    // The car rebooted and hasn't reported a gear yet. A newly downloaded revision
    // does not inherit the user's earlier choice just because it has the same key.
    CHECK(std::system((w.t.dir + "/umount -l " + w.car + "/assets/ap.zip").c_str()) == 0);
    write_file(gear, "<invalid>\n");
    w.publish("github.com/me/cars", '2', {"2.0", "updated"});
    {
        Manager m(w.cfg);
        m.start();
        m.check(true);
        CHECK(until([&] {
            const auto s = m.snapshot();
            return find(s, key) && find(s, key)->state == State::Update;
        }));
        m.download(key);
        CHECK(until([&] {
            const auto s = m.snapshot();
            return find(s, key) && find(s, key)->version == "2.0";
        }));
        write_file(gear, "P\n");
        CHECK(settled(m) && w.scene() == "own" && restarts() == 1);
        script(w.t.dir + "/sv", "echo x >> " + w.car + "/restarts\n"
               "echo 'Loading ego model' >> " + w.car + "/log/current\n"
               "echo 'drawn frames: 120, avg frame rate: 24.5' >> " + w.car + "/log/current\n");
        m.use(key);
        CHECK(settled(m) && w.scene() == "updated" && restarts() == 2);
        CHECK(find(m.snapshot(), key)->startup_fps == 24.5 && m.snapshot().message.find("30 FPS") != std::string::npos);
        // Gear changed between unmount and restart, then the manager was stopped.
        script(w.t.dir + "/umount", "ln -f " + w.car + "/own.zip \"$2\"\necho D > " + gear + "\n");
        m.use_factory();
        CHECK(until([&] { return w.scene() == "own" && read_file(gear) == "D\n"; }));
        m.stop();
        CHECK(restarts() == 2);
    }
    {
        Manager m(w.cfg);
        m.start();
        CHECK(until([&] { return m.snapshot().message_bad; }) && restarts() == 2);
        write_file(gear, "P\n");
        CHECK(settled(m) && w.scene() == "own" && restarts() == 3 && m.snapshot().factory_active);
    }
}

void test_sources() {
    // Drop the retired built-in alias without disturbing other branches or saved preferences.
    {
        World previous;
        previous.cfg.builtin = "https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models";
        const auto home = previous.cfg.home + "/state";
        CHECK(make_dirs(home));
        const auto entry = [&](const std::string& suffix, bool enabled) {
            return Json::object().set("link", previous.cfg.builtin + suffix).set("enabled", enabled);
        };
        Json sources = Json::array();
        sources.push(entry("@feat/mission-s", false));
        sources.push(entry("@custom", true));
        const auto read = [&] {
            CHECK(write_file(home + "/sources.json", Json::object().set("sources", sources).dump()));
            return Manager(previous.cfg).snapshot().sources;
        };
        const auto migrated = read();
        CHECK(migrated.size() == 2 && migrated[0].builtin && !migrated[0].enabled && migrated[0].link == previous.cfg.builtin);
        CHECK(migrated[1].enabled && migrated[1].link == previous.cfg.builtin + "@custom");
        sources.push(entry("", true));
        sources.push(entry("@feat/mission-s", false));
        CHECK(read().front().enabled);
    }
    World w;
    Manager m(w.cfg);
    m.start();
    m.check(true); // nothing is there
    CHECK(settled(m) && m.snapshot().sources.size() == 1 && m.snapshot().sources[0].trouble && m.snapshot().sources[0].builtin);
    std::string e;
    CHECK(!m.add_source("https://github.com/me/cars", e) && !m.add_source("nonsense", e));
    w.publish("gitlab.com/g/sub/p", 'e', {"2.0", "lab"}, true);
    CHECK(m.add_source("https://gitlab.com/g/sub/p", e) && settled(m));
    Snapshot s = m.snapshot();
    CHECK(s.sources.size() == 2 && !s.sources[1].trouble && s.models.size() == 1);
    const std::string key = s.models[0].key, id = s.sources[1].id;
    m.download(key);
    CHECK(settled(m) && m.snapshot().models[0].state == State::Downloaded);
    // A curl that is of no use is not taken for a missing network.
    {
        World v;
        script(v.t.dir + "/curl", "exit 2\n");
        Manager b(v.cfg);
        b.start();
        b.check(true);
        CHECK(settled(b) && b.snapshot().sources[0].status.find("下载工具") != std::string::npos);
    }
    // github.com and the raw files cannot be reached: the API and the mirror do as well.
    {
        World v;
        v.publish("github.com/me/cars", '5', {});
        const std::string c(40, '5'), web = v.web + "/";
        CHECK(::rename((web + "raw.githubusercontent.com%me%cars%" + c + "%apviz.json").c_str(), (web + "api.github.com%repos%me%cars%contents%apviz.json?ref=" + c).c_str()) == 0);
        for (const char* n : {"0", "1"}) CHECK(::rename((web + "raw.githubusercontent.com%me%cars%" + c + "%preview%spin_0" + n + ".jpg").c_str(), (web + "cdn.jsdelivr.net%gh%me%cars@" + c + "%preview%spin_0" + n + ".jpg").c_str()) == 0);
        ::unlink((web + "github.com%me%cars.git%info%refs?service=git-upload-pack").c_str());
        write_file(web + "api.github.com%repos%me%cars%commits%HEAD", c);
        Manager b(v.cfg);
        b.start();
        b.check(true);
        CHECK(settled(b) && b.snapshot().models.size() == 1 && !b.snapshot().sources[0].trouble);
        b.pictures(b.snapshot().models[0].key);
        CHECK(settled(b) && b.snapshot().models[0].pictures);
    }
    // Offline: what was known stays.
    write_file(w.web + "/offline", "");
    m.check(true);
    CHECK(settled(m) && m.snapshot().sources[1].trouble && m.snapshot().sources[1].count == 1);
    ::unlink((w.web + "/offline").c_str());
    // Files that are not as announced, or not for the car's model, are not taken.
    w.publish("gitlab.com/g/sub/p", 'f', {"2.1", "lab2"}, true);
    m.check(true);
    CHECK(settled(m));
    make_zip(w.web + "/gitlab.com%g%sub%p%-%archive%" + std::string(40, 'f') + "%model.zip", {{"x/res/Ego/3/Model_3.tscn", "evil"}, {"x/res/Ego/F1/new.mesh", "mesh"}});
    m.download(key);
    CHECK(settled(m) && m.snapshot().message_bad && m.snapshot().models[0].state == State::Update && m.snapshot().models[0].version == "2.0");
    World::Offer bad;
    bad.path = "project.binary";
    w.publish("gitlab.com/g/sub/p", '1', bad, true);
    m.check(true);
    CHECK(settled(m) && m.snapshot().sources[1].trouble && m.snapshot().sources[1].count == 0);
    World::Offer other;
    other.wheel = "SPORT_19";
    w.publish("github.com/me/cars", '2', other);
    m.check(true);
    CHECK(settled(m));
    s = m.snapshot();
    CHECK(s.models.size() == 2 && !s.models[1].unfit.empty());
    // A download can be given up.
    other.wheel = "PINWHEEL_18";
    w.publish("github.com/me/cars", '3', other);
    m.check(true);
    CHECK(settled(m));
    write_file(w.web + "/slow", "");
    m.download(m.snapshot().models[1].key);
    while (m.snapshot().job.kind != Job::Kind::Download || w.count(w.web + "/asked") == 0) ::usleep(1000);
    ::usleep(200000);
    const uint64_t t0 = carplay::now_ms();
    m.cancel();
    CHECK(settled(m) && carplay::now_ms() - t0 < 1500 && m.snapshot().models[1].state == State::Available && !m.snapshot().message_bad);
    ::unlink((w.web + "/slow").c_str());
    // Loading pictures does not hold up a download, and what waits is shown at once.
    {
        World v;
        v.publish("github.com/me/cars", '4', {});
        Manager b(v.cfg);
        b.start();
        b.check(true);
        CHECK(settled(b));
        const std::string k = b.snapshot().models[0].key;
        write_file(v.web + "/slow", "");
        b.pictures(k);
        while (b.snapshot().job.kind != Job::Kind::Pictures) ::usleep(1000);
        ::usleep(300000);
        const uint64_t t1 = carplay::now_ms();
        b.download(k);
        CHECK(b.snapshot().job.kind == Job::Kind::Download && b.snapshot().job.key == k);
        ::unlink((v.web + "/slow").c_str());
        while (find(b.snapshot(), k)->state != State::Downloaded && carplay::now_ms() - t1 < 4000) ::usleep(5000);
        CHECK(find(b.snapshot(), k)->state == State::Downloaded);
        CHECK(settled(b) && b.snapshot().models[0].pictures);
    }
    m.enable_source(id, false);
    CHECK(settled(m) && !m.snapshot().sources[1].enabled && m.snapshot().models.size() == 2); // the downloaded one stays
    m.remove_source(id);
    m.remove_source(m.snapshot().sources[0].id); // the built-in one cannot go
    CHECK(m.snapshot().sources.size() == 1);
    // Added from outside.
    write_file(w.cfg.home + "/state/sources.json", "{\"sources\":[{\"link\":\"https://gitlab.com/g/sub/p\"},{\"link\":\"bad\"}]}");
    m.reload();
    CHECK(settled(m) && m.snapshot().sources.size() == 2 && m.snapshot().sources[1].enabled);
    m.stop();
    Manager again(w.cfg);
    CHECK(again.snapshot().sources.size() == 2);
}

void save(const std::string& dir, const std::string& name, const carplay::Canvas& c) {
    if (dir.empty()) return;
    std::ofstream o(dir + "/" + name + ".ppm", std::ios::binary);
    o << "P6\n" << c.width() << " " << c.height() << "\n255\n";
    for (int i = 0; i < c.width() * c.height(); ++i) o.write(reinterpret_cast<const char*>(c.data()) + i * 4, 3);
}

void test_page(const std::string& pics, const std::string& shots) {
    std::vector<std::string> own, f1;
    std::vector<std::pair<std::string, std::string>> own_shots, f1_shots;
    const std::map<std::string, std::string> names = {{"lights", "大灯"}, {"brake", "刹车"}, {"turn", "转向"}, {"reverse", "倒车"}, {"doors", "车门"}, {"flaps", "前后翼"}};
    const auto load = [&](const std::string& d, auto& spin, auto& sh) {
        for (const auto& f : list_dir(d)) (void)(f.rfind("spin", 0) == 0 ? (spin.push_back(d + "/" + f), 0) : (sh.emplace_back(names.at(f.substr(5, f.size() - 9)), d + "/" + f), 0));
    };
    if (!pics.empty()) { load(pics + "/factory", own, own_shots); load(pics + "/rb22", f1, f1_shots); }
    std::string last;
    Page::Actions a;
    a.opened = [] {};
    a.check = [&] { last = "check"; };
    a.factory = [&] { last = "factory"; };
    a.cancel = [&] { last = "cancel"; };
    a.dismiss = [&] { last = "dismiss"; };
    a.download = [&](const std::string& k) { last = "download " + k; };
    a.use = [&](const std::string& k) { last = "use " + k; };
    a.remove = [&](const std::string& k) { last = "remove " + k; };
    a.pictures = [&](const std::string& k) { last = "pictures " + k; };
    a.remove_source = [&](const std::string& k) { last = "unsubscribe " + k; };
    a.enable_source = [&](const std::string& k, bool on) { last = (on ? "on " : "off ") + k; };
    a.add_source = [&](const std::string& l, std::string&) { last = "add " + l; return true; };
    a.refresh_fullscreen = [&] { last = "refresh_fs"; };
    a.set_fullscreen = [&](bool on) { last = on ? "fs on" : "fs off"; };
    for (const auto& size : {std::pair{1180, 1040}, {1920, 1040}, {1180, 980}, {700, 600}}) {
        Page p(a, own, own_shots);
        CHECK(p.load_font(""));
        const std::string at = std::to_string(size.first) + "x" + std::to_string(size.second) + "-";
        Snapshot s;
        s.version = 1;
        const auto model = [&](const std::string& key, const std::string& name, State st) {
            ModelView m;
            m.key = key; m.name = name; m.version = "1.1"; m.author = "DooperJ"; m.state = st; m.download = 6500000; m.source = "DooperJ/tesla-apviz-models"; m.spin = f1; m.shots = f1_shots; m.pictures = true;
            m.text = "1:1 比例的 2026 规则 F1 赛车。灯光、转向、刹车与实车同步，开门时车轮向外拔出，开前后备箱时前后翼会动作，充电时显示充电线。";
            if (!f1.empty()) m.cover = f1[0];
            return m;
        };
        s.models = {model("a/1", "F1 RB22", State::Downloaded), model("a/2", "另一辆名字特别特别特别长的赛车模型", State::Available), model("b/3", "旧轮毂的车", State::Available), model("b/4", "Racer", State::Update)};
        s.models[0].active = true;
        s.models[0].startup_fps = 52.3;
        s.models[0].untested = true;
        s.models[2].unfit = "不适用于当前的轮毂（PINWHEEL_18）";
        s.models[3].new_version = "1.2";
        s.models[3].news = "修复行车时影子错位。";
        s.factory_active = false;
        s.sources = {{"a", "https://github.com/DooperJ/tesla-apviz-models", "DooperJ/tesla-apviz-models", "2 个模型", true, true, false, 2},
                     {"b", "https://gitlab.com/group/sub/cars", "group/sub/cars", "不是可用的模型仓库（没有 apviz.json）", false, true, true, 0},
                     {"c", "https://github.com/x/y", "x/y @dev", "已停用", false, false, false, 0}};
        const auto shot = [&](const char* name) {
            for (int i = 0; i < 300 && (p.draw(size.first, size.second, s), p.moving()); ++i) ::usleep(5000);
            CHECK(!p.draw(size.first, size.second, s)); // nothing new
            for (const auto& b : p.boxes()) CHECK(b.rect.x >= 0 && b.rect.y >= 0 && b.rect.right() <= size.first + 1 && b.rect.bottom() <= size.second + 1 + (b.id == Page::Hit::Card ? 1000 : 0));
            carplay::Canvas all = p.canvas();
            carplay::RectF to;
            if (const auto pic = p.overlay(to)) draw_picture(all, *pic, to, 0, to);
            save(shots, at + name, all);
        };
        const auto tap = [&](Page::Hit id, const std::string& arg = "") {
            p.draw(size.first, size.second, s);
            for (const auto& b : p.boxes()) {
                if (b.id != id || b.arg != arg) continue;
                const float x = b.rect.cx(), y = std::min(b.rect.cy(), size.second - 5.0f);
                p.touch(x, y, true);
                p.touch(x + 1, y, true);
                p.touch(x + 1, y, false);
                p.draw(size.first, size.second, s);
                return true;
            }
            return false;
        };
        using H = Page::Hit;
        shot("models");
        // Dragging scrolls and does not open anything.
        const float cx = size.first / 2.0f;
        p.touch(cx, 400, true);
        for (int i = 1; i < 60; ++i) p.touch(cx, 400 - i * 30.0f, true);
        ::usleep(100000);
        p.touch(cx, -1000, false);
        CHECK(p.screen() == Page::Screen::Models && !p.moving());
        shot("models-end");
        CHECK(tap(H::Card, "b/4") && p.screen() == Page::Screen::Detail);
        shot("update");
        CHECK(tap(H::Download, "b/4") && last == "download b/4" && tap(H::Use, "b/4") && last == "download b/4");
        shot("ask");
        CHECK(tap(H::DialogNo) && last == "download b/4" && tap(H::Use, "b/4") && tap(H::DialogOk) && last == "use b/4");
        CHECK(tap(H::Remove, "b/4") && tap(H::DialogOk) && last == "remove b/4" && p.screen() == Page::Screen::Models);
        CHECK(tap(H::Card, "a/1"));
        shot("active");
        if (!f1.empty()) { // a finger turns the car, and it goes on for a moment
            const float y = size.second * 0.3f;
            p.touch(cx, y, true);
            for (int i = 1; i < 12; ++i) { ::usleep(4000); p.touch(cx + i * 14.0f, y, true); }
            CHECK(!p.draw(size.first, size.second, s)); // only the picture on top changes
            for (int i = 12; i < 18; ++i) { ::usleep(4000); p.touch(cx + i * 14.0f, y, true); }
            p.touch(cx + 17 * 14, y, false);
            CHECK(p.moving());
            int n = 0;
            for (; p.moving() && n < 1000; ++n) { p.draw(size.first, size.second, s); ::usleep(8000); }
            CHECK(n > 5 && n < 1000);
            // Turning: right pictures, the right way round, and never waiting for one.
            carplay::RectF to;
            const auto shown = [&] {
                for (int i = 0; i < 300 && (p.draw(size.first, size.second, s), p.moving()); ++i) ::usleep(5000);
                const auto pic = p.overlay(to);
                CHECK(pic && pic->ok() && to.w > 100);
                for (size_t i = 0; i < f1.size(); ++i) if (load_jpeg(f1[i], 4096, 4096).rgb == pic->rgb) return static_cast<int>(i);
                return -1;
            };
            const int from = shown(), count = static_cast<int>(f1.size());
            uint64_t worst = 0;
            const float px = 52 * std::clamp(std::min(size.first / 1180.0f, size.second / 1040.0f), 0.5f, 1.25f); // 10 degrees
            p.touch(cx, y, true);
            p.touch(cx + 20, y, true);
            for (int i = 1; i <= 9; ++i) {
                p.touch(cx + 20 + px * i, y, true);
                const uint64_t t0 = carplay::now_us();
                p.draw(size.first, size.second, s);
                worst = std::max(worst, carplay::now_us() - t0);
                ::usleep(15000);
            }
            ::usleep(100000);
            p.touch(cx + 20 + px * 9, y, false);
            const int moved = (from - shown() + count) % count; // to the right: back through the pictures
            CHECK(std::abs(moved * 360 / count - 92) <= 8);
            std::printf("%s 90 degrees = %.0f pixels, longest wait %.1f ms\n", at.c_str(), px * 9, static_cast<double>(worst) / 1000);
            p.cancel();
            CHECK(tap(H::Shot, "0"));
            shot("shot");
            s.models[0].pictures = false; s.models[0].have = 23; s.models[0].total = 78; ++s.version;
            CHECK(tap(H::Shot, "-1"));
            shot("loading");
            s.models[0].pictures = true; ++s.version;
        }
        s.job = {Job::Kind::Switch, "a/1", "正在生成模型包", 0.4};
        ++s.version;
        shot("busy");
        CHECK(!tap(H::Factory));
        s.job = {Job::Kind::Download, "a/2", "正在下载　3.2 MB / 9.5 MB", 0.34};
        ++s.version;
        shot("busy-switched");
        s.job = {};
        ++s.version;
        CHECK(tap(H::Factory) && tap(H::DialogOk) && last == "factory" && tap(H::Back));
        s.message = "F1 RB22 没能正常显示，已换回原厂模型";
        s.message_bad = true;
        s.message_id = 1;
        ++s.version;
        CHECK(tap(H::Card, "b/3"));
        shot("unfit");
        s.models[0].untested = true; s.models[0].active = false; ++s.version;
        CHECK(tap(H::Back) && tap(H::Card, "a/1") && tap(H::Use, "a/1"));
        shot("try");
        CHECK(tap(H::DialogNo));
        shot("untested");
        CHECK(tap(H::Back) && tap(H::Card, "b/3"));
        CHECK(!tap(H::Download, "b/3") && tap(H::Toast) && last == "dismiss" && tap(H::Back) && tap(H::Card, ""));
        s.message.clear();
        ++s.version;
        shot("own");
        CHECK(tap(H::Back) && tap(H::TabSources));
        shot("sources");
        CHECK(tap(H::Toggle, "c") && last == "on c" && tap(H::RemoveSource, "b") && tap(H::DialogOk) && last == "unsubscribe b" && tap(H::Check) && last == "check" && !tap(H::RemoveSource, "a"));
        CHECK(tap(H::Add) && p.typed() == "https://github.com/");
        for (const char c : std::string("ab/c")) CHECK(tap(H::Key, std::string(1, c)));
        CHECK(tap(H::Shift) && tap(H::Key, "D") && tap(H::Key, "d") && tap(H::Erase) && p.typed() == "https://github.com/ab/cD");
        shot("add");
        last.clear();
        CHECK(tap(H::Submit) && last.empty()); // asks first
        shot("trust");
        CHECK(tap(H::DialogOk) && last == "add https://github.com/ab/cD" && p.screen() == Page::Screen::Sources);
        CHECK(tap(H::Add) && tap(H::Submit) && !tap(H::DialogOk)); // no repository in it
        shot("add-bad");
        CHECK(tap(H::Back) && tap(H::TabSettings) && p.screen() == Page::Screen::Settings && last == "refresh_fs");
        shot("settings");
        CHECK(tap(H::Fullscreen) && last == "fs on");
        s.fullscreen = true; ++s.version;
        shot("settings-on");
        CHECK(tap(H::Fullscreen) && last == "fs off");
        s.fullscreen_kind = Fullscreen::ByHand; ++s.version;
        shot("settings-by-hand");
        CHECK(tap(H::Fullscreen) && last == "fs off");
        s.fullscreen_kind = Fullscreen::Unsupported; ++s.version;
        shot("settings-unsupported");
        last.clear();
        CHECK(!tap(H::Fullscreen) && last.empty());
        s.fullscreen_kind = Fullscreen::Opens; ++s.version;
        shot("settings-on");
        s.models.clear(); // its repository was removed while the page is open
        CHECK(tap(H::TabModels));
    }
}

// A library with just what is looked at: the two functions as one of the car's versions has them.
struct FakeLibrary {
    static constexpr uint64_t kFn[2] = {0x400, 0x500}, kPlt = 0x600, kData = 0x10000, kGot = kData + 0x800;
    std::vector<uint8_t> b = std::vector<uint8_t>(0x1000);
    template <class T> void put(uint64_t at, const T& v) { std::memcpy(b.data() + at, &v, sizeof(v)); }
    void code(uint64_t at, std::initializer_list<int> c) { for (const int x : c) b[at++] = static_cast<uint8_t>(x); }
    void rel(uint64_t at, uint64_t next, uint64_t to) { put(at, static_cast<int32_t>(static_cast<int64_t>(to - next))); }

    explicit FakeLibrary(bool newer, const std::string& called = "_ZN15ConfigBoolValue5valueEv") {
        Elf64_Ehdr eh{};
        std::memcpy(eh.e_ident, ELFMAG, SELFMAG);
        eh.e_ident[EI_CLASS] = ELFCLASS64;
        eh.e_machine = EM_X86_64;
        eh.e_phoff = 0x40; eh.e_phnum = 2;
        eh.e_shoff = 0x100; eh.e_shnum = 4;
        put(0, eh);
        Elf64_Phdr ph{};
        ph.p_type = PT_LOAD; ph.p_flags = PF_R | PF_X; ph.p_filesz = ph.p_memsz = b.size();
        put(0x40, ph);
        ph.p_flags = PF_R | PF_W; ph.p_vaddr = kData; ph.p_filesz = 0; ph.p_memsz = 0x1000;
        put(0x40 + sizeof(ph), ph);
        std::string str(1, '\0');
        const auto name = [&](const std::string& n) { const auto at = str.size(); str += n + '\0'; return static_cast<uint32_t>(at); };
        Elf64_Sym sym[4]{};
        sym[1].st_name = name("_ZN12VehicleUtils28supportsExtendedAutopilotVizEv"); sym[1].st_value = kFn[0]; sym[1].st_size = 0x80;
        sym[2].st_name = name("_ZN12VehicleUtils45allowExtendedAutopilotVizForCurrentShiftStateEv"); sym[2].st_value = kFn[1]; sym[2].st_size = 0x80;
        sym[3].st_name = name(called);
        put(0x700, sym);
        std::memcpy(b.data() + 0x800, str.data(), str.size());
        put(0xa00, Elf64_Rela{kGot, ELF64_R_INFO(3, 7), 0});
        Elf64_Shdr sh{};
        sh.sh_type = SHT_DYNSYM; sh.sh_offset = 0x700; sh.sh_size = sizeof(sym); sh.sh_link = 2;
        put(0x100 + 1 * sizeof(sh), sh);
        sh = {}; sh.sh_type = SHT_STRTAB; sh.sh_offset = 0x800; sh.sh_size = str.size();
        put(0x100 + 2 * sizeof(sh), sh);
        sh = {}; sh.sh_type = SHT_RELA; sh.sh_offset = 0xa00; sh.sh_size = sizeof(Elf64_Rela); sh.sh_link = 1;
        put(0x100 + 3 * sizeof(sh), sh);
        code(kPlt, {0xff, 0x25});
        rel(kPlt + 2, kPlt + 6, kGot);
        for (int i = 0; i < 2; ++i) {
            const uint64_t f = kFn[i] + 0x10 + static_cast<uint64_t>(i) * 7, set = kData + 0x100 + static_cast<uint64_t>(i) * 0x40;
            if (newer) {
                code(f, {0x80, 0x3d, 0, 0, 0, 0, 0, 0x74, 0x20, 0x0f, 0xb6, 0x05, 0, 0, 0, 0, 0x84, 0xc0});
                rel(f + 2, f + 7, set + 0x29);
                rel(f + 12, f + 16, set + 0x38);
            } else {
                code(f, {0x48, 0x8d, 0x3d, 0, 0, 0, 0, 0xe8, 0, 0, 0, 0, 0x84, 0xc0});
                rel(f + 3, f + 7, set);
                rel(f + 8, f + 12, kPlt);
            }
        }
    }
    FullscreenSwitches find() const { return find_fullscreen_switches(b.data(), b.size()); }
};

void test_fullscreen_versions() {
    const FakeLibrary newer(true), older(false);
    const uint64_t set = FakeLibrary::kData + 0x100;
    FullscreenSwitches n = newer.find(), o = older.find();
    CHECK(n.kind == Fullscreen::Opens && n.slots[0].init == set + 0x29 && n.slots[0].value == set + 0x38 && n.slots[1].init == set + 0x69 && n.slots[1].value == set + 0x78);
    CHECK(o.kind == Fullscreen::ByHand && o.slots[0].value == set && o.slots[1].value == set + 0x40);

    // Anything else is left alone.
    CHECK(FakeLibrary(false, "_ZN14ConfigIntValue5valueEv").find().kind == Fullscreen::Unsupported);
    FakeLibrary x(false);
    x.b[FakeLibrary::kFn[1] + 0x17] ^= 1; // only one of the two is as known
    CHECK(x.find().kind == Fullscreen::Unsupported);
    x = FakeLibrary(false);
    std::memcpy(x.b.data() + FakeLibrary::kFn[0] + 0x40, x.b.data() + FakeLibrary::kFn[0] + 0x10, 14);
    x.rel(FakeLibrary::kFn[0] + 0x43, FakeLibrary::kFn[0] + 0x47, set + 0x80);
    x.rel(FakeLibrary::kFn[0] + 0x48, FakeLibrary::kFn[0] + 0x4c, FakeLibrary::kPlt);
    CHECK(x.find().kind == Fullscreen::Unsupported); // which of the two settings would it be?
    x = FakeLibrary(false);
    x.rel(FakeLibrary::kFn[0] + 0x13, FakeLibrary::kFn[0] + 0x17, 0x10); // not in memory that can be written
    CHECK(x.find().kind == Fullscreen::Unsupported);
    CHECK(find_fullscreen_switches(nullptr, 0).kind == Fullscreen::Unsupported);
    for (const auto* lib : {&newer, &older}) for (size_t len = 0; len < lib->b.size(); len += 37) { // cut off anywhere
        const std::vector<uint8_t> part(lib->b.begin(), lib->b.begin() + static_cast<long>(len));
        find_fullscreen_switches(part.data(), part.size());
    }

    // Writing, in this very process.
    alignas(8) static uint8_t mem[0x80];
    const uint64_t base = reinterpret_cast<uint64_t>(mem);
    const auto settings = [&] {
        std::memset(mem, 0, sizeof(mem));
        for (const int at : {0, 0x40}) mem[at + 0x08] = mem[at + 0x18] = 1;
    };
    o.slots[0].value = 0; o.slots[1].value = 0x40;
    settings();
    uint8_t before[sizeof(mem)];
    std::memcpy(before, mem, sizeof(mem));
    CHECK(write_fullscreen_switches(::getpid(), base, o, true) && mem[0] == 1 && mem[0x40] == 1);
    mem[0] = mem[0x40] = 0;
    CHECK(std::memcmp(before, mem, sizeof(mem)) == 0); // and nothing else
    mem[0] = mem[0x40] = 1;
    CHECK(write_fullscreen_switches(::getpid(), base, o, false) && std::memcmp(before, mem, sizeof(mem)) == 0);
    for (const int at : {0x00, 0x48, 0x58, 0x64}) { // not such a setting, or looked up elsewhere: neither is written
        settings();
        mem[at] = 4;
        std::memcpy(before, mem, sizeof(mem));
        CHECK(!write_fullscreen_switches(::getpid(), base, o, true) && std::memcmp(before, mem, sizeof(mem)) == 0);
    }
    n.slots[0] = {0x29, 0x38}; n.slots[1] = {0x69, 0x78};
    std::memset(mem, 0, sizeof(mem));
    CHECK(write_fullscreen_switches(::getpid(), base, n, true) && mem[0x29] && mem[0x38] && mem[0x69] && mem[0x78]);
    CHECK(write_fullscreen_switches(::getpid(), base, n, false) && mem[0x29] && !mem[0x38] && mem[0x69] && !mem[0x78]);
    CHECK(!write_fullscreen_switches(::getpid(), base, {}, true));
}

void test_fullscreen() {
    Temp t;
    const std::string dir = t.dir;
    const std::string state_f = dir + "/cluster_state", log_f = dir + "/req.log";
    CHECK(write_file(state_f, "Normal\n") && write_file(log_f, ""));
    const std::string req_sh = dir + "/sdv.sh";
    CHECK(write_file(req_sh,
        "#!/bin/sh\n"
        "echo \"$1\" >> \"" + log_f + "\"\n"
        "if [ \"$1\" = \"Expanded\" ]; then echo Expanded > \"" + state_f + "\"; else echo Normal > \"" + state_f + "\"; fi\n"));
    CHECK(::chmod(req_sh.c_str(), 0755) == 0);

    std::atomic<int> unlocked{-1};
    auto make_cfg = [&] {
        ManagerConfig cfg;
        cfg.home = dir + "/home";
        cfg.car.package = dir + "/ap.zip";
        cfg.car.factory_dir = dir + "/factory";
        cfg.car.log_dir = dir + "/log";
        cfg.car.cluster_state = {"cat", state_f};
        cfg.car.cluster_request = {req_sh};
        cfg.car.unlock_hook = [&](bool on) { unlocked = on ? 1 : 0; return true; };
        return cfg;
    };
    const auto wait_for = [](auto fn) {
        for (int i = 0; i < 60; ++i) { if (fn()) return true; ::usleep(25000); }
        return false;
    };

    {
        Manager m(make_cfg());
        m.start();
        CHECK(!m.snapshot().fullscreen);
        CHECK(wait_for([&] { return unlocked.load() == 0; }));

        // Toggle on -> unlocks QtCar cache and sends Expanded.
        m.set_fullscreen(true);
        CHECK(m.snapshot().fullscreen);
        CHECK(wait_for([&] { return unlocked.load() == 1 && read_file(log_f) == "Expanded\n"; }));
        m.stop();
    }

    // Persists across restarts and re-applies unlock on startup.
    unlocked = -1;
    {
        Manager m(make_cfg());
        CHECK(m.snapshot().fullscreen);
        m.start();
        CHECK(wait_for([&] { return unlocked.load() == 1; }));

        // Toggle off -> sends Collapsed and restores QtCar cache.
        m.set_fullscreen(false);
        CHECK(!m.snapshot().fullscreen);
        CHECK(wait_for([&] { return unlocked.load() == 0 && read_file(log_f) == "Expanded\nCollapsed\n"; }));
        m.stop();
    }
    {
        Manager m(make_cfg());
        CHECK(!m.snapshot().fullscreen);
    }

    // The older version: allowed in the same way, but never asked to open or close.
    write_file(log_f, "");
    unlocked = -1;
    {
        ManagerConfig cfg = make_cfg();
        cfg.car.hook_kind = Fullscreen::ByHand;
        Manager m(cfg);
        m.start();
        CHECK(wait_for([&] { return unlocked.load() == 0 && m.snapshot().fullscreen_kind == Fullscreen::ByHand; }));
        m.set_fullscreen(true);
        CHECK(wait_for([&] { return unlocked.load() == 1; }) && m.snapshot().fullscreen);
        m.set_fullscreen(false);
        CHECK(wait_for([&] { return unlocked.load() == 0; }) && !m.snapshot().fullscreen);
        m.stop();
        CHECK(read_file(log_f).empty());
    }
    // It did not work: the switch does not claim that it did.
    {
        ManagerConfig cfg = make_cfg();
        cfg.car.unlock_hook = [](bool on) { return !on; };
        Manager m(cfg);
        m.start();
        m.set_fullscreen(true);
        CHECK(wait_for([&] { return m.snapshot().message_bad && !m.snapshot().fullscreen; }));
        m.stop();
        CHECK(read_file(log_f).empty());
    }
    // Neither version.
    unlocked = -1;
    {
        ManagerConfig cfg = make_cfg();
        cfg.car.hook_kind = Fullscreen::Unsupported;
        Manager m(cfg);
        m.start();
        CHECK(wait_for([&] { return m.snapshot().fullscreen_kind == Fullscreen::Unsupported; }));
        m.set_fullscreen(true);
        ::usleep(100000);
        CHECK(!m.snapshot().fullscreen && unlocked.load() == -1);
        m.stop();
    }
}
} // namespace

// --- The car's picture in the tire pressure card ---

std::string png(const std::string& tail) { return std::string("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\x02\x58\0\0\x01\xf4\x08\x06\0\0\0", 29) + "crc!" + tail; }
Json record(const std::string& path) { Json j; Json::parse(read_file(path), j); return j; }

void test_look() {
    using Tire = Snapshot::Tire;
    World w;
    const std::string ui = w.t.dir + "/ui", renders = w.t.dir + "/gen", day = renders + "/a,0.7--0/day/TrackMode.png", night = renders + "/a,0.7--0/night/TrackMode.png";
    const std::string state = w.cfg.home + "/state/look.json";
    for (const auto& d : {ui, renders + "/a,0.7--0/day", renders + "/a,0.7--0/night"}) make_dirs(d);
    write_file(day, "own day");
    write_file(night, "own night");
    write_file(ui + "/mounts", "");
    write_file(ui + "/pid", "100\n");
    // "Mounted" = the file's place has the other one and the list names it; what lies under it is kept aside.
    script(ui + "/mount", "[ \"$1\" = --bind ] || exit 2\n[ ! -e " + ui + "/no-mount ] || exit 1\nmv \"$3\" \"$3.own\"\ncp \"$2\" \"$3\"\necho \"none $3 x\" >> " + ui + "/mounts\n");
    script(ui + "/umount", "[ \"$1\" = -l ] || exit 2\nmv \"$2.own\" \"$2\"\ngrep -vF \" $2 \" " + ui + "/mounts > " + ui + "/m2\nmv " + ui + "/m2 " + ui + "/mounts\n");
    // With "picky", the program does not survive another picture.
    script(ui + "/sv", "echo x >> " + ui + "/restarts\ncp " + state + " " + ui + "/at-restart\nif [ -e " + ui + "/picky ] && grep -q crc! '" + day + "'; then : > " + ui + "/pid; else echo $(( $(cat " + ui + "/restarts | wc -l) + 200 )) > " + ui + "/pid; fi\n");
    script(ui + "/pidof", "[ -s " + ui + "/pid ] && cat " + ui + "/pid\n");
    w.cfg.look.work = w.t.dir + "/run/look";
    w.cfg.look.renders = renders;
    w.cfg.look.mounts = ui + "/mounts";
    w.cfg.look.mount = {ui + "/mount"};
    w.cfg.look.umount = {ui + "/umount"};
    w.cfg.look.restart = {ui + "/sv"};
    w.cfg.look.pid = {ui + "/pidof"};
    w.cfg.look.start_ms = 1500;
    w.cfg.look.settle_ms = 300;
    const auto restarts = [&] { return w.count(ui + "/restarts"); };

    // The model brings its picture.
    Repo r;
    std::string e;
    CHECK(Repo::parse(w.cfg.builtin, r, e));
    const std::string key = r.id() + "/f1", a = png("day"), b = png("night");
    const auto offer = [&](char commit, const std::string& d, const std::string& n) {
        w.publish("github.com/me/cars", commit, {});
        const std::string raw = w.web + "/raw.githubusercontent.com%me%cars%" + std::string(40, commit) + "%";
        Json j = record(raw + "apviz.json"), m = j["models"].items()[0], prev = m["preview"], list = Json::array();
        prev.set("tire", Json::object().set("day", World::entry("preview/tire_day.png", d)).set("night", World::entry("preview/tire_night.png", n)));
        m.set("preview", prev);
        list.push(m);
        j.set("models", list);
        write_file(raw + "apviz.json", j.dump());
        write_file(raw + "preview%tire_day.png", d);
        write_file(raw + "preview%tire_night.png", n);
    };
    offer('a', a, b);
    {
        Manager m(w.cfg);
        m.start();
        CHECK(settled(m) && m.snapshot().tire_ok && m.snapshot().tire && m.snapshot().tire_state == Tire::Own && restarts() == 0);
        m.check(true);
        CHECK(settled(m));
        m.download(key);
        CHECK(settled(m));
        m.pictures(key);
        CHECK(settled(m) && m.snapshot().models[0].pictures && read_file(day) == "own day");
        m.use(key);
        CHECK(settled(m) && w.scene() == "f1" && read_file(day) == a && read_file(night) == b && restarts() == 0 && m.snapshot().tire_state == Tire::Placed);
        CHECK(read_file(day + ".own") == "own day"); // only covered
        // The centre display may still show the one it had: once more with a restart, if the user wants that.
        m.set_tire(true);
        CHECK(settled(m) && !m.snapshot().message_bad && m.snapshot().tire_state == Tire::Shown && read_file(day) == a && restarts() == 1);
        CHECK(record(ui + "/at-restart")["pending"].flag() && !record(state)["pending"].flag(true));
        // Not while driving: the centre display is not restarted.
        write_file(w.car + "/gear", "D\n");
        m.set_tire(false);
        CHECK(settled(m) && m.snapshot().message_bad && m.snapshot().tire && read_file(day) == a && restarts() == 1);
        write_file(w.car + "/gear", "P\n");
        // The car's own picture by choice, and the model's again.
        m.set_tire(false);
        CHECK(settled(m) && !m.snapshot().tire && m.snapshot().tire_state == Tire::Own && read_file(day) == "own day" && read_file(night) == "own night" && restarts() == 2);
        m.set_tire(true);
        CHECK(settled(m) && m.snapshot().tire && m.snapshot().tire_state == Tire::Shown && read_file(day) == a && restarts() == 3);
        m.set_tire(false);
        CHECK(settled(m) && restarts() == 4);
        // The program does not come up with it: the car's own picture, and not tried again.
        write_file(ui + "/picky", "");
        m.set_tire(true);
        CHECK(settled(m) && m.snapshot().message_bad && !m.snapshot().tire && read_file(day) == "own day" && !record(state)["pending"].flag(true) && !record(state)["tire"].flag(true) && file_size(ui + "/pid") > 0);
        ::unlink((ui + "/picky").c_str());
        // It cannot be mounted.
        write_file(ui + "/no-mount", "");
        m.set_tire(true);
        CHECK(settled(m) && m.snapshot().message_bad && !m.snapshot().tire && read_file(day) == "own day");
        ::unlink((ui + "/no-mount").c_str());
        m.set_tire(true);
        CHECK(settled(m) && m.snapshot().tire && read_file(day) == a);
        m.stop();
    }
    // The app alone starts again: all is as it was, no black screen.
    {
        const int n = restarts();
        Manager m(w.cfg);
        m.start();
        CHECK(settled(m) && m.snapshot().tire && read_file(day) == a && restarts() == n);
        m.use_factory(); // another car on screen, another picture
        CHECK(settled(m) && m.snapshot().factory_active && read_file(day) == "own day" && read_file(night) == "own night");
        m.use(key);
        CHECK(settled(m) && read_file(day) == a);
        m.stop();
    }
    // The repository has another picture of the same car now: it is fetched and put in place, the model itself is not loaded again.
    {
        const std::string c = png("day 2");
        offer('b', c, c);
        const auto model = sha256_file(w.cfg.home + "/models/" + r.id() + ".f1/files.zip");
        const int n = restarts();
        Manager m(w.cfg);
        m.start();
        m.check(true);
        CHECK(settled(m) && read_file(day) == c && read_file(night) == c && restarts() == n && sha256_file(w.cfg.home + "/models/" + r.id() + ".f1/files.zip") == model);
        // A same-size corrupt cached tire image is replaced even when the commit is unchanged.
        const auto cache = w.cfg.home + "/pictures";
        const auto cached = cache + "/" + list_dir(cache).at(0) + "/" + sha256(c).substr(0, 20) + ".jpg";
        CHECK(read_file(cached) == c && write_file(cached, std::string(c.size(), 'x')));
        m.check(true);
        CHECK(settled(m) && read_file(cached) == c && restarts() == n);
        offer('c', a, b);
        m.check(true);
        CHECK(settled(m));
        m.stop();
    }
    // After a reboot the picture comes back by itself, without a black screen.
    for (const auto& f : {day, night}) if (exists(f + ".own")) CHECK(std::system((ui + "/umount -l '" + f + "'").c_str()) == 0);
    CHECK(read_file(day) == "own day");
    {
        const int n = restarts();
        Manager m(w.cfg);
        m.start();
        CHECK(settled(m) && read_file(day) == a && restarts() == n && m.snapshot().tire_state == Tire::Placed);
        m.stop();
    }
    // It ended in the middle of a change: the car's own picture once it is parked, and off.
    {
        write_file(state, Json::object().set("tire", true).set("pending", true).dump());
        const int n = restarts();
        write_file(w.car + "/gear", "D\n");
        Manager m(w.cfg);
        m.start();
        ::usleep(700000);
        CHECK(restarts() == n && record(state)["pending"].flag());
        write_file(w.car + "/gear", "<invalid>\n");
        ::usleep(1300000);
        CHECK(restarts() == n && record(state)["pending"].flag() && !m.idle());
        write_file(w.car + "/gear", "P\n");
        CHECK(settled(m) && restarts() == n + 1 && read_file(day) == "own day" && !record(state)["tire"].flag(true) && !record(state)["pending"].flag(true));
        m.stop();
    }
}

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "library" && argc > 2) { // test_models library <a car's libQtCarGUI.so>: what would the app make of it?
        const std::string f = read_file(argv[2], 512u << 20);
        const FullscreenSwitches t = find_fullscreen_switches(reinterpret_cast<const uint8_t*>(f.data()), f.size());
        std::printf("%s", t.kind == Fullscreen::Opens ? "opens by itself" : t.kind == Fullscreen::ByHand ? "by hand" : "unsupported");
        for (const auto& sl : t.slots) std::printf(" 0x%llx/0x%llx", static_cast<unsigned long long>(sl.init), static_cast<unsigned long long>(sl.value));
        std::printf("\n");
        return t.kind == Fullscreen::Unsupported;
    }
    if (what.empty() || what == "parts") test_parts();
    if (what.empty() || what == "zip") test_zip();
    if (what.empty() || what == "manager" || what == "catalog" || what == "reuse") test_reuse();
    if (what.empty() || what == "manager" || what == "catalog") { test_manager(); test_recovery(); test_sources(); test_look(); }
    if (what.empty() || what == "manager") { test_fullscreen_versions(); test_fullscreen(); }
    if (what.empty() || what == "page") test_page(argc > 2 ? argv[2] : "", argc > 3 ? argv[3] : "");
    std::printf("PASSED %s\n", what.c_str());
}
