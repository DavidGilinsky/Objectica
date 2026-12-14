// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/wbpp_log.hpp
// Purpose:       Reading PixInsight WBPP logs to learn which master frames
//                the observer's own processing used for each light frame.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace objectica {

// One "calibration of Light frames" block from one log.
struct Wbpp_group {
    std::string log_path;
    std::string run_time;       // "2026-11-11 15:56:07", from the log
    std::string master_dark;    // empty when the log says none
    std::string master_flat;
    std::string master_bias;
    std::vector<std::string> lights;
};

// The light-frame groups of one log, in the order they appear. Groups of
// other frame kinds (flats being calibrated) are skipped. Throws
// std::runtime_error if the file cannot be read.
std::vector<Wbpp_group> parse_wbpp_log(const std::string &path);

// What was decided for one light frame.
struct Master_choice {
    std::string master_dark;
    std::string master_flat;
    std::string master_bias;
    std::string log_path;    // the run this comes from: the latest one
    std::string run_time;
    int runs = 0;            // how many runs included the frame
    // True when the runs that included the frame did not all use the same
    // dark, flat and bias. The latest run still wins; this says the choice
    // was not unanimous.
    bool earlier_runs_differ = false;
};

// Every light frame named in a set of logs, with the masters chosen for it.
class Wbpp_index {
public:
    // Adds one group's lights. A light seen in more than 1 group keeps the
    // masters of the group with the latest run time; `runs` counts the groups
    // and `earlier_runs_differ` records a disagreement among them.
    void add_group(const Wbpp_group &group);
    // Adds every log found under `root`: files ending ".log" inside a
    // directory named "logs". Returns how many logs were read. A log that
    // cannot be read is skipped and its path appended to `unreadable`.
    int add_directory(const std::string &root,
        std::vector<std::string> &unreadable);

    // Looks a light frame up by its path, exactly as the log wrote it.
    std::optional<Master_choice> find(const std::string &light_path) const;
    // How many distinct light frames the index holds.
    std::size_t light_count() const;

private:
    std::map<std::string, Master_choice> lights_;
};

}  // namespace objectica
