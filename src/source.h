#pragma once

#include "util.h"

#include <string>
#include <vector>

namespace models {

// A subscribed repository, public, on GitHub or any GitLab.
struct Repo {
    enum class Host { GitHub, GitLab };
    Host host = Host::GitHub;
    std::string base; // https://github.com/owner/repo
    std::string ref;  // branch or tag, "" = the default branch

    // Takes what people copy: with or without https://, .git, /tree/<branch>, @<ref>. A GitLab under another
    // name needs "gitlab+" in front. False with a text for the user if it is not usable.
    static bool parse(const std::string& link, Repo& out, std::string& error);
    std::string link() const;  // in one form; parse() takes it again
    std::string title() const; // owner/repo
    std::string id() const;    // short name for files

    // Several addresses for the same thing: some of GitHub's names are often out of reach.
    // An address may be followed by " " and a header.
    std::vector<std::string> commit_urls() const;                                                      // see find_commit()
    std::vector<std::string> manifest_urls(const std::string& commit, const std::string& path) const;   // only from the host itself
    std::vector<std::string> file_urls(const std::string& commit, const std::string& path) const;       // also from a mirror: check the SHA-256
    std::vector<std::string> archive_urls(const std::string& commit) const;
};

// The commit of `ref` in the answer of one of commit_urls(), "" if it is not there.
std::string find_commit(const std::string& answer, const std::string& ref);

struct ModelFile { std::string path, sha256; int64_t size = 0; };
struct Shot { std::string title; ModelFile file; };

struct Model {
    std::string id, name, version, author, text, news;
    std::vector<std::string> cars, wheels;        // what it is made for; empty = any
    std::vector<std::string> bases;               // the car's own packages it was tested with
    std::vector<std::string> needs;               // files of the car's own package it uses
    std::string root;                             // folder in the repository the files are in
    std::vector<ModelFile> files;
    std::vector<ModelFile> spin;                  // pictures all around the car
    std::vector<Shot> shots;
    std::vector<ModelFile> tire;                  // day and night: its car in the tire pressure card; or none
    bool scripts = false;                         // brings program code
    int64_t size = 0, download = 0;               // unpacked; and about what has to be loaded

    std::string content() const; // changes whenever a file does that goes to the car
    std::string pictures_id() const;
    Json json() const;
    static bool parse(const Json& j, Model& out, std::string& error);
};

// The repository's apviz.json.
bool parse_manifest(const std::string& text, std::vector<Model>& out, std::string& error);

// Downloads with curl.
class Fetch {
public:
    struct Item { std::vector<std::string> urls; std::string to; int64_t max = 0; int64_t size = -1; /* if known */ };
    enum class Result { Ok, Offline, NotFound, Failed, Cancelled, Broken };
    explicit Fetch(std::vector<std::string> curl) : curl_(std::move(curl)) {}
    // All of them, or an error. `progress` gets the bytes that have arrived.
    Result get(const std::vector<Item>& items, const std::atomic<bool>& cancel, const std::function<void(int64_t)>& progress = {}) const;
    // Asks all the addresses at once and takes what comes first; `winner` gets its number.
    Result first(const std::vector<std::string>& urls, const std::string& to, int64_t max, const std::atomic<bool>& cancel, size_t* winner = nullptr) const;

private:
    std::vector<std::string> request(const std::string& url, const std::string& to, int64_t max, size_t number) const;
    std::vector<std::string> curl_;
};

} // namespace models
