// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/wbpp_log.cpp
// Purpose:       Implementation of the WBPP log reader and its index.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "wbpp_log.hpp"

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace objectica {

namespace {

// True when `s` begins with `prefix`.
bool
starts_with(const std::string &s, const std::string &prefix)
{
    return s.compare(0, prefix.size(), prefix) == 0;
}

// The text without the spaces and tabs at either end, or a carriage return at
// its end.
std::string
trim(const std::string &s)
{
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t')) {
        ++b;
    }
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' ||
        s[e - 1] == '\r')) {
        --e;
    }
    return s.substr(b, e - b);
}

// Splits "[2026-11-11 15:56:07] text" into the time and the text. A line
// without the stamp comes back whole, with an empty time.
void
split_stamp(const std::string &line, std::string &time, std::string &body)
{
    time.clear();
    if (line.size() >= 22 && line[0] == '[' && line[20] == ']' &&
        line[21] == ' ') {
        time = line.substr(1, 19);
        body = line.substr(22);
    } else {
        body = line;
    }
}

// "Master dark: /path" or "* Master dark: /path" or "Master bias: none".
// Returns true when the line is such a line for `kind`, setting `path`
// (empty for none).
bool
master_line(const std::string &body, const char *kind, std::string &path)
{
    std::string text = body;
    if (starts_with(text, "* ")) {
        text = text.substr(2);
    }
    const std::string prefix = std::string("Master ") + kind + ": ";
    if (!starts_with(text, prefix)) {
        return false;
    }
    path = trim(text.substr(prefix.size()));
    if (path == "none") {
        path.clear();
    }
    return true;
}

}  // namespace

// Reads the log line by line: each "Begin calibration of Light frames" block
// gives a group with the masters first stated in it and the light paths of its
// numbered target list.
std::vector<Wbpp_group>
parse_wbpp_log(const std::string &path)
{
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error(path + ": cannot open WBPP log");
    }
    std::vector<Wbpp_group> groups;
    bool in_light_block = false;
    bool in_targets = false;
    std::string line, time, body;
    while (std::getline(in, line)) {
        split_stamp(line, time, body);
        body = trim(body);
        if (starts_with(body, "* Begin calibration of ")) {
            in_light_block = starts_with(body,
                "* Begin calibration of Light frames");
            in_targets = false;
            if (in_light_block) {
                Wbpp_group group;
                group.log_path = path;
                group.run_time = time;
                groups.push_back(group);
            }
            continue;
        }
        if (!in_light_block) {
            continue;
        }
        if (starts_with(body, "* End calibration") ||
            starts_with(body, "* Begin ")) {
            in_light_block = false;
            continue;
        }
        Wbpp_group &group = groups.back();
        // The masters are stated before the target list, and stated again
        // later as script variables; only the first statement is read.
        if (!in_targets) {
            std::string master;
            if (group.master_dark.empty() &&
                master_line(body, "dark", master)) {
                group.master_dark = master;
                continue;
            }
            if (group.master_flat.empty() &&
                master_line(body, "flat", master)) {
                group.master_flat = master;
                continue;
            }
            if (group.master_bias.empty() &&
                master_line(body, "bias", master)) {
                group.master_bias = master;
                continue;
            }
            if (starts_with(body, "* Calibration of ") &&
                body.find("target frames") != std::string::npos) {
                in_targets = true;
            }
            continue;
        }
        // "[000] /path/to/light.fits"
        if (body.size() > 2 && body[0] == '[') {
            const std::size_t close = body.find("] ");
            if (close != std::string::npos && close + 2 < body.size() &&
                body[close + 2] == '/') {
                bool digits = close > 1;
                for (std::size_t i = 1; i < close; ++i) {
                    digits = digits && body[i] >= '0' && body[i] <= '9';
                }
                if (digits) {
                    group.lights.push_back(body.substr(close + 2));
                }
            }
        }
    }
    return groups;
}

// Records the group's masters for each of its lights. For a light already
// known, the run count rises, a differing set of masters is flagged, and the
// group with the later time stamp supplies the choice.
void
Wbpp_index::add_group(const Wbpp_group &group)
{
    for (const std::string &light : group.lights) {
        const auto it = lights_.find(light);
        if (it == lights_.end()) {
            Master_choice choice;
            choice.master_dark = group.master_dark;
            choice.master_flat = group.master_flat;
            choice.master_bias = group.master_bias;
            choice.log_path = group.log_path;
            choice.run_time = group.run_time;
            choice.runs = 1;
            lights_[light] = choice;
            continue;
        }
        Master_choice &known = it->second;
        ++known.runs;
        const bool same = known.master_dark == group.master_dark &&
            known.master_flat == group.master_flat &&
            known.master_bias == group.master_bias;
        if (!same) {
            known.earlier_runs_differ = true;
        }
        // The stamp sorts as text, so the later run is the greater string.
        if (group.run_time > known.run_time) {
            known.master_dark = group.master_dark;
            known.master_flat = group.master_flat;
            known.master_bias = group.master_bias;
            known.log_path = group.log_path;
            known.run_time = group.run_time;
        }
    }
}

// Walks `root`, reads every ".log" file that sits directly in a folder named
// "logs" and adds its groups. Throws std::runtime_error if `root` itself
// cannot be listed.
int
Wbpp_index::add_directory(const std::string &root,
    std::vector<std::string> &unreadable)
{
    namespace fs = std::filesystem;
    int logs = 0;
    std::error_code ec;
    fs::recursive_directory_iterator it(root,
        fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        throw std::runtime_error(root + ": " + ec.message());
    }
    for (const fs::recursive_directory_iterator end; it != end;
        it.increment(ec)) {
        if (ec) {
            break;
        }
        const fs::path &p = it->path();
        // Work folders hold very many image files; only a directory named
        // "logs" is worth listing, and nothing below one is.
        if (it->is_directory(ec)) {
            if (it.depth() > 0 && p.parent_path().filename() == "logs") {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (p.extension() != ".log" ||
            p.parent_path().filename() != "logs") {
            continue;
        }
        try {
            for (const Wbpp_group &group : parse_wbpp_log(p.string())) {
                add_group(group);
            }
            ++logs;
        } catch (const std::runtime_error &) {
            unreadable.push_back(p.string());
        }
    }
    return logs;
}

// The choice recorded for this light path, or nothing.
std::optional<Master_choice>
Wbpp_index::find(const std::string &light_path) const
{
    const auto it = lights_.find(light_path);
    if (it == lights_.end()) {
        return std::nullopt;
    }
    return it->second;
}

// How many distinct light frames the index holds.
std::size_t
Wbpp_index::light_count() const
{
    return lights_.size();
}

}  // namespace objectica
