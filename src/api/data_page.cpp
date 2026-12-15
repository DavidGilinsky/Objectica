// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/data_page.cpp
// Purpose:       The data page's JSON and the fetch that runs beside the
//                server. See data_page.hpp.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "data_page.hpp"

#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

#include "json.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// A file's state in the word the command line uses for it.
const char *
state_word(File_state state)
{
    switch (state) {
    case File_state::Missing:
        return "missing";
    case File_state::Partial:
        return "partial";
    case File_state::Installed:
        return "installed";
    case File_state::Changed:
        return "changed";
    case File_state::Unrecorded:
        return "unrecorded";
    }
    return "";
}

// A count of bytes as a JSON number, or null when it is negative, which
// is how "none" is told.
Json
bytes_json(long long bytes)
{
    return bytes < 0 ? Json(nullptr) : Json(bytes);
}

// A text as JSON, or null when it is empty.
Json
text_json(const std::string &text)
{
    return text.empty() ? Json(nullptr) : Json(text);
}

}  // namespace

// The registry with each file's state on disk.
std::string
data_json(const Data_context &context)
{
    Json sets = Json::array();
    for (const Data_set &set : data_sets()) {
        Json files = Json::array();
        for (const Data_file &file : set.files) {
            const File_status st = file_status(context.dir, file);
            files.push_back({{"name", file.name},
                {"state", state_word(st.state)},
                {"size", bytes_json(st.size)},
                {"modified", text_json(st.modified)},
                {"fetched", text_json(st.fetched)},
                {"part_size", bytes_json(st.part_size)}});
        }
        sets.push_back({{"id", set.id}, {"title", set.title},
            {"source", set.source}, {"refresh", set.refresh},
            {"changes", set.changes}, {"files", std::move(files)}});
    }
    Json out;
    out["dir"] = context.dir;
    out["sets"] = std::move(sets);
    return out.dump();
}

// 1 file of a size answer. The contact address is asked about and not
// written.
std::string
data_size_entry_json(const std::string &name, const std::string &url,
    long long size, const std::string &error, const Fetch_options &options)
{
    const Json entry = {{"name", name}, {"url", url},
        {"size", bytes_json(size)}, {"error", text_json(error)},
        {"contact_sent", !contact_note_for(url, options).empty()}};
    return entry.dump();
}

// Asks each file's server for its size; nothing is fetched.
std::string
data_sizes_json(const Data_context &context, const Data_set &set)
{
    Json files = Json::array();
    for (const Data_file &file : set.files) {
        const std::string url = url_of(file, context.options);
        std::string error;
        const long long size = server_size(file, context.options, error);
        files.push_back(Json::parse(data_size_entry_json(file.name, url,
            size, error, context.options)));
    }
    Json out;
    out["set"] = set.id;
    out["files"] = std::move(files);
    return out.dump();
}

struct Data_fetcher::Impl {
    mutable std::mutex guard;
    std::thread worker;
    std::atomic<bool> giving_up{false};
    bool started = false;       // a fetch was started at some time
    bool running = false;
    std::string set;
    std::string user;
    std::string file;
    long long now = 0;
    long long total = 0;
    Json results = Json::array();
};

// Nothing runs until start().
Data_fetcher::Data_fetcher() : impl_(std::make_unique<Impl>())
{
}

// Ends a running fetch before the state it writes to goes away.
Data_fetcher::~Data_fetcher()
{
    stop();
}

// Starts the thread that fetches the set's files one after another.
bool
Data_fetcher::start(const Data_context &context, const Data_set &set,
    const std::string &user,
    std::function<void(const std::string &, bool, const std::string &)> done)
{
    Impl *impl = impl_.get();
    {
        const std::lock_guard<std::mutex> lock(impl->guard);
        if (impl->running) {
            return false;
        }
    }
    // The thread of a fetch that ended earlier is done with.
    if (impl->worker.joinable()) {
        impl->worker.join();
    }
    {
        const std::lock_guard<std::mutex> lock(impl->guard);
        impl->started = true;
        impl->running = true;
        impl->set = set.id;
        impl->user = user;
        impl->file.clear();
        impl->now = 0;
        impl->total = 0;
        impl->results = Json::array();
    }
    impl->giving_up = false;
    impl->worker = std::thread([impl, context, set, done] {
        Fetch_options options = context.options;
        options.progress = [impl](long long now, long long total) {
            const std::lock_guard<std::mutex> lock(impl->guard);
            impl->now = now;
            impl->total = total;
        };
        options.stop = [impl] {
            return impl->giving_up.load();
        };
        bool all_ok = true;
        std::string told;
        for (const Data_file &file : set.files) {
            if (impl->giving_up) {
                all_ok = false;
                break;
            }
            {
                const std::lock_guard<std::mutex> lock(impl->guard);
                impl->file = file.name;
                impl->now = 0;
                impl->total = 0;
            }
            Fetch_result got;
            try {
                got = fetch_file(context.dir, set, file, options);
            } catch (const std::exception &e) {
                got.ok = false;
                got.detail = e.what();
            }
            all_ok = all_ok && got.ok;
            told += (told.empty() ? "" : "; ") + file.name + ": " +
                (got.ok ? (got.already ? "already installed" :
                "installed") : "failed, " + got.detail);
            const std::lock_guard<std::mutex> lock(impl->guard);
            impl->results.push_back({{"file", file.name}, {"ok", got.ok},
                {"already", got.already}, {"detail", got.detail}});
        }
        {
            const std::lock_guard<std::mutex> lock(impl->guard);
            impl->running = false;
            impl->file.clear();
        }
        if (done) {
            try {
                done(set.id, all_ok, told);
            } catch (const std::exception &) {
                // The record of the outcome could not be written; the
                // files are as the results say.
            }
        }
    });
    return true;
}

// The state under the lock, as JSON.
std::string
Data_fetcher::state_json() const
{
    const Impl *impl = impl_.get();
    const std::lock_guard<std::mutex> lock(impl->guard);
    if (!impl->started) {
        return "null";
    }
    Json out;
    out["running"] = impl->running;
    out["set"] = impl->set;
    out["by"] = impl->user;
    out["file"] = text_json(impl->file);
    out["now"] = impl->now;
    out["total"] = impl->total;
    out["results"] = impl->results;
    return out.dump();
}

// Whether the thread is still fetching.
bool
Data_fetcher::running() const
{
    const std::lock_guard<std::mutex> lock(impl_->guard);
    return impl_->running;
}

// Raises the flag the download asks about, and joins.
void
Data_fetcher::stop()
{
    impl_->giving_up = true;
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
}

}  // namespace objectica
