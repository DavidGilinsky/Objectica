// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/data_page.hpp
// Purpose:       The data page of the review server: the outside data
//                sets and their state as JSON, the sizes a fetch would
//                bring, and 1 fetch at a time run beside the server.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Requirement R-608: a data page lists every outside data set with
// whether it is installed, its size and its date, and fetches each on
// request, the size shown before a download starts and progress while it
// runs. The registry, the state on disk and the fetch with its checks are
// src/data/data_sets.hpp; this file only puts them behind the server.
//
// Nothing is fetched unasked: a fetch starts when a signed-in person asks
// for 1 set by name. Asking for the sizes also reaches the servers, so it
// needs a session too. A contact address, if one is set, goes to JPL's
// servers only and is in none of the JSON made here; the JSON says only
// whether one would be sent.

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "data_sets.hpp"

namespace objectica {

// 1 outside service as the settings page shows it: read from the
// observatory file when the server starts, and changed there.
struct Service_fact {
    std::string name;       // the setting's name, as "catalog.online"
    std::string title;      // what it is, in words
    std::string state;      // "on", "off", "set", "not set", or a few words
    std::string where;      // where it is changed
};

// What the data page works with.
struct Data_context {
    std::string dir;                    // the data folder
    Fetch_options options;              // contact address and sources
    std::vector<Service_fact> services;
};

// The data sets and what is on disk of each, as JSON text:
// {"dir": ..., "sets": [{"id", "title", "source", "refresh", "changes",
// "files": [{"name", "state", "size", "modified", "fetched",
// "part_size"}]}]}. A size that does not apply is null. Reads the folder
// and nothing else.
std::string data_json(const Data_context &context);

// 1 file's entry of the answer below, from what the server stated:
// {"name", "url", "size", "error", "contact_sent"}. "contact_sent" says
// whether a fetch from `url` would carry the contact address of
// `options`; the address itself is not in the text. Asks nothing of
// anyone.
std::string data_size_entry_json(const std::string &name,
    const std::string &url, long long size, const std::string &error,
    const Fetch_options &options);

// What a fetch of `set` would bring, asked of the servers now:
// {"set": ..., "files": [{"name", "url", "size", "error",
// "contact_sent"}]}. A size the server does not state is null with the
// reason in "error".
std::string data_sizes_json(const Data_context &context,
    const Data_set &set);

// Runs 1 fetch at a time on a thread of its own and tells how it stands.
class Data_fetcher {
public:
    Data_fetcher();
    // Stops a fetch that is running, keeping what arrived, and waits for
    // it to end.
    ~Data_fetcher();
    Data_fetcher(const Data_fetcher &) = delete;
    Data_fetcher &operator=(const Data_fetcher &) = delete;

    // Starts fetching every file of `set` into the context's folder, for
    // `user`. Returns false, starting nothing, while another fetch runs.
    // `done`, if given, is called on the fetch's thread when it ends with
    // the set's id, whether every file was installed, and a line saying
    // what happened to each.
    bool start(const Data_context &context, const Data_set &set,
        const std::string &user,
        std::function<void(const std::string &, bool,
        const std::string &)> done);

    // How the last fetch stands, as JSON text: null if none was started,
    // otherwise {"running", "set", "by", "file", "now", "total",
    // "results": [{"file", "ok", "already", "detail"}]}.
    std::string state_json() const;

    // Whether a fetch is running now.
    bool running() const;

    // Asks a running fetch to give up and waits until it has.
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace objectica
