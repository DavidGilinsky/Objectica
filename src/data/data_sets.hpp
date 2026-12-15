// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          data_sets.hpp
// Purpose:       The outside data files Objectica uses and where each comes
//                from: the Minor Planet Center's orbit file, JPL's planetary
//                and asteroid files, and the IERS and U.S. Naval Observatory
//                files of the Earth's rotation and of leap seconds. Says what
//                is installed, fetches a set a person asks for by name, and
//                checks what is on disk (requirements R-608 and R-609). Nothing
//                here runs unasked. Addresses and sizes were observed on
//                2026-12-11 and are saved under evidence/m3/data/.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "time_scales.hpp"

namespace objectica {

struct Data_file {
    std::string name;       // its name in the data folder
    std::string url;        // where it comes from
    // For an answer of the MPC's API, which is asked with a JSON body and
    // states no size beforehand: the method and the body. Empty for a
    // file that is downloaded.
    std::string method;
    std::string body;
};

struct Data_set {
    std::string id;         // what a person types: orbits, jpl, earth, leap, ades, lists
    std::string title;
    std::string source;     // who publishes it
    std::string refresh;    // how often a new copy is worth fetching
    // True when the publisher replaces the files from time to time, so a
    // fetch always takes a new copy; false for files that never change,
    // which are fetched once.
    bool changes = false;
    std::vector<Data_file> files;
};

// Every data set Objectica knows, with its files.
const std::vector<Data_set> &data_sets();

// Null when there is no set of that name.
const Data_set *find_data_set(const std::string &id);

// The data folder: the option, then $OBJECTICA_DATA, then the observatory
// file's setting, then $XDG_DATA_HOME/objectica, then
// ~/.local/share/objectica.
std::string find_data_dir(const std::string &from_option,
    const std::string &from_settings);

// Where a file of that name is, or would be, in the folder.
std::string data_path(const std::string &dir, const std::string &name);

// What a file holds, in a few words, after reading it as what its name
// says it is: the orbit file's records, a JPL file's opening bytes, the
// Earth orientation file's days, the leap second table's rows, the
// bulletin's statement. Throws std::runtime_error when the content is not
// that.
std::string describe_content(const std::string &name,
    const std::string &path);

// What IERS Bulletin C states: whether a leap second comes at the end of
// June or December of a year. Throws std::runtime_error when the text has
// no such statement.
struct Bulletin_c {
    int year = 0;
    int month = 0;              // 6 or 12
    bool leap_second = false;
    // The first instant the statement does not cover: the day after the
    // next possible date for a leap second, 6 months on.
    Utc_time covers_until;
};

// Reads the statement from the bulletin's text. Throws std::runtime_error when
// there is none, or it names a month other than June or December.
Bulletin_c parse_bulletin_c(const std::string &text);

// The leap second table from the data folder's tai-utc.dat, vouched for as
// far as its Bulletin C covers. Empty when either file is absent or
// unreadable, with the reason in `note`.
std::optional<Leap_table> leap_table_from_data(const std::string &dir,
    std::string &note);

// The better of the table compiled in and the data folder's: the one that
// vouches for more.
Leap_table best_leap_table(const std::string &dir);

enum class File_state {
    Missing,        // not in the folder
    Partial,        // only an unfinished download is there
    Installed,      // there, with the size recorded when it was fetched
    Changed,        // there, but not the size recorded
    Unrecorded      // there, put by something other than a fetch
};

struct File_status {
    File_state state = File_state::Missing;
    long long size = -1;            // bytes on disk; -1 when missing
    std::string modified;           // the file's own date, UTC
    std::string fetched;            // when a fetch installed it, UTC
    std::string sha256;             // recorded at that fetch
    long long part_size = -1;       // an unfinished download's bytes
};

// Cheap: sizes and the record only.
File_status file_status(const std::string &dir, const Data_file &file);

struct Check_result {
    bool ok = false;
    std::string detail;     // what the file holds, or what is wrong
};

// Thorough: the digest against the one recorded, then the content.
Check_result check_file(const std::string &dir, const Data_file &file);

struct Fetch_options {
    // Sent to JPL's servers only, in the User-Agent; empty sends none.
    std::string jpl_contact;
    // Other addresses by file name; see Data_config.
    std::vector<std::pair<std::string, std::string>> sources;
    // Called now and then with bytes on disk and bytes expected.
    std::function<void(long long, long long)> progress;
    // Asked now and then during a download; answering true gives the
    // fetch up, keeping what arrived so that fetching again continues it.
    std::function<bool()> stop;
};

// What is added to the User-Agent for an address: the JPL contact when
// the address is on JPL's servers (jpl.nasa.gov and its subdomains) and
// one was entered, and nothing for any other address.
std::string contact_note_for(const std::string &url,
    const Fetch_options &options);

// The address a file is fetched from under these options.
std::string url_of(const Data_file &file, const Fetch_options &options);

// The size the server states, -1 with the reason in `error`.
long long server_size(const Data_file &file, const Fetch_options &options,
    std::string &error);

struct Fetch_result {
    bool ok = false;
    bool already = false;       // installed and complete; nothing fetched
    bool resumed = false;       // an unfinished download was continued
    bool same_content = false;  // a new copy equal to the one it replaced
    long long bytes = 0;
    std::string detail;         // what the file holds, or what went wrong
};

// Fetches 1 file of a set into the folder. The download goes to
// <name>.part and replaces the installed file only after its size matches
// the server's and its content reads as what it should be; a file that
// fails either is left as it was. An unfinished download is continued
// when the server still states the size it had.
Fetch_result fetch_file(const std::string &dir, const Data_set &set,
    const Data_file &file, const Fetch_options &options);

}  // namespace objectica
