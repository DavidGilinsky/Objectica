// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          data_sets.cpp
// Purpose:       The registry of outside data files, their state on disk, the
//                record of what was fetched (manifest.json in the data folder),
//                fetching with a size and content check before anything is
//                replaced, and the leap second table from fetched files. See
//                data_sets.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "data_sets.hpp"

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "eop_file.hpp"
#include "http.hpp"
#include "json.hpp"
#include "orbit_file.hpp"
#include "sha256.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// The whole file. Throws std::runtime_error when it cannot be opened.
std::string
read_text(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error(path + ": cannot be read");
    }
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// Bytes on disk, -1 when the file is not there.
long long
size_on_disk(const std::string &path)
{
    struct stat st;
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    return static_cast<long long>(st.st_size);
}

// The time in UTC as "2026-12-11T08:30:00Z".
std::string
utc_text(std::time_t when)
{
    std::tm parts{};
    gmtime_r(&when, &parts);
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &parts);
    return text;
}

// The file's modification time as utc_text prints it, or "" when the file is
// not there.
std::string
modified_text(const std::string &path)
{
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) {
        return "";
    }
    return utc_text(st.st_mtime);
}

// Where the folder's manifest.json is.
std::string
manifest_path(const std::string &dir)
{
    return data_path(dir, "manifest.json");
}

// The record of what was fetched. A record that cannot be read is treated
// as empty: the files are then shown as unrecorded, which is true.
Json
load_manifest(const std::string &dir)
{
    std::ifstream in(manifest_path(dir));
    if (!in) {
        return Json::object();
    }
    try {
        Json root = Json::parse(in);
        if (root.is_object()) {
            return root;
        }
    } catch (const Json::exception &) {
    }
    return Json::object();
}

// Writes the record to manifest.json through a .part file renamed into place.
// Throws std::runtime_error when the part cannot be written, and
// std::filesystem::filesystem_error when the rename fails.
void
save_manifest(const std::string &dir, const Json &root)
{
    const std::string path = manifest_path(dir);
    const std::string part = path + ".part";
    {
        std::ofstream out(part, std::ios::trunc);
        out << root.dump(2) << '\n';
        if (!out) {
            throw std::runtime_error(part + ": cannot be written");
        }
    }
    std::filesystem::rename(part, path);
}

// True when the text ends with that tail.
bool
ends_with(const std::string &text, const std::string &tail)
{
    return text.size() >= tail.size() &&
        text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

// The host of an address: what lies between "://" and the next slash.
std::string
host_of(const std::string &url)
{
    const std::size_t start = url.find("://");
    if (start == std::string::npos) {
        return "";
    }
    const std::size_t end = url.find('/', start + 3);
    return url.substr(start + 3,
        end == std::string::npos ? std::string::npos : end - start - 3);
}

// 1 to 12 for a month's English name in full with a capital first letter; 0 for
// anything else.
int
month_number(const std::string &name)
{
    static const char *k_names[] = {"January", "February", "March", "April",
        "May", "June", "July", "August", "September", "October", "November",
        "December"};
    for (int i = 0; i < 12; ++i) {
        if (name == k_names[i]) {
            return i + 1;
        }
    }
    return 0;
}

}  // namespace

// The JPL contact when one is set and the address's host is jpl.nasa.gov or
// ends in .jpl.nasa.gov; "" otherwise.
std::string
contact_note_for(const std::string &url, const Fetch_options &options)
{
    const std::string host = host_of(url);
    if (!options.jpl_contact.empty() &&
        (host == "jpl.nasa.gov" || ends_with(host, ".jpl.nasa.gov"))) {
        return options.jpl_contact;
    }
    return "";
}

// The registry: every data set with its files and their addresses.
const std::vector<Data_set> &
data_sets()
{
    static const std::vector<Data_set> k_sets = {
        {"orbits", "orbits of the minor planets", "Minor Planet Center",
            "daily at most; the MPC replaces it daily", true,
            {{"MPCORB.DAT.gz",
            "https://minorplanetcenter.net/iau/MPCORB/MPCORB.DAT.gz", "", ""}}},
        {"jpl", "positions of the planets and 16 massive asteroids", "JPL",
            "never; the files are dated 2020 and 2021", false,
            {{"de440.bsp",
            "https://ssd.jpl.nasa.gov/ftp/eph/planets/bsp/de440.bsp", "", ""},
            {"sb441-n16.bsp", "https://ssd.jpl.nasa.gov/ftp/eph/"
            "small_bodies/asteroids_de441/sb441-n16.bsp", "", ""}}},
        {"earth", "the Earth's measured rotation: UT1 - UTC and the pole",
            "IERS, through the U.S. Naval Observatory",
            "weekly, when wanted; it holds 90 days back and 90 ahead", true,
            {{"finals2000A.daily",
            "https://maia.usno.navy.mil/ser7/finals2000A.daily", "", ""}}},
        {"leap", "leap seconds, and the bulletin that vouches for them",
            "U.S. Naval Observatory and IERS",
            "twice a year; the bulletin comes each January and July", true,
            {{"tai-utc.dat", "https://maia.usno.navy.mil/ser7/tai-utc.dat", "", ""},
            {"bulletinC.txt",
            "https://datacenter.iers.org/data/latestVersion/bulletinC.txt", "", ""}}},
        {"ades", "the schema the MPC checks every report against",
            "IAU ADES working group, on GitHub",
            "when the MPC changes the format; rarely", true,
            {{"submit.xsd", "https://raw.githubusercontent.com/IAU-ADES/"
            "ADES-Master/master/xsd/submit.xsd", "", ""}}},
        {"lists", "the MPC's lists of bands, star catalogs and observatory "
            "codes", "Minor Planet Center, through its API",
            "before a report, if they are months old", true,
            {{"mag-band.json",
            "https://data.minorplanetcenter.net/api/mag-band", "GET",
            "{\"band\": \"all\"}"},
            {"catalog-codes.json",
            "https://data.minorplanetcenter.net/api/catalog-codes", "POST",
            "{}"},
            {"obscodes.json",
            "https://data.minorplanetcenter.net/api/obscodes", "GET",
            "{}"}}},
    };
    return k_sets;
}

// The set with that id, or null.
const Data_set *
find_data_set(const std::string &id)
{
    for (const Data_set &set : data_sets()) {
        if (set.id == id) {
            return &set;
        }
    }
    return nullptr;
}

// The first of these that is not empty: the option, $OBJECTICA_DATA, the
// setting, $XDG_DATA_HOME/objectica, then .local/share/objectica under $HOME
// (under "." when HOME is not set).
std::string
find_data_dir(const std::string &from_option,
    const std::string &from_settings)
{
    if (!from_option.empty()) {
        return from_option;
    }
    if (const char *env = std::getenv("OBJECTICA_DATA")) {
        if (*env != '\0') {
            return env;
        }
    }
    if (!from_settings.empty()) {
        return from_settings;
    }
    if (const char *xdg = std::getenv("XDG_DATA_HOME")) {
        if (*xdg != '\0') {
            return std::string(xdg) + "/objectica";
        }
    }
    const char *home = std::getenv("HOME");
    return std::string(home != nullptr ? home : ".") +
        "/.local/share/objectica";
}

// The folder and the name joined by a slash.
std::string
data_path(const std::string &dir, const std::string &name)
{
    return dir + "/" + name;
}

// Finds "leap second will be introduced at the end of <month> <year>"; "NO " in
// the 12 characters before it means none comes. Throws std::runtime_error when
// the sentence is absent or does not name a June or December of 1972 to 2200.
Bulletin_c
parse_bulletin_c(const std::string &text)
{
    // "NO leap second will be introduced at the end of December 2026." or
    // "A positive leap second will be introduced at the end of June 2015."
    const std::string phrase =
        "leap second will be introduced at the end of ";
    const std::size_t at = text.find(phrase);
    if (at == std::string::npos) {
        throw std::runtime_error("the bulletin does not say whether a leap "
            "second will be introduced; it should be IERS Bulletin C");
    }
    std::istringstream rest(text.substr(at + phrase.size(), 40));
    std::string month;
    std::string year_text;
    rest >> month >> year_text;
    Bulletin_c out;
    out.month = month_number(month);
    out.year = std::atoi(year_text.c_str());
    if ((out.month != 6 && out.month != 12) || out.year < 1972 ||
        out.year > 2200) {
        throw std::runtime_error("the bulletin names '" + month + " " +
            year_text + "', which is not the end of a June or a December");
    }
    // The words just before the phrase say which.
    const std::string before = text.substr(at >= 12 ? at - 12 : 0,
        at >= 12 ? 12 : at);
    out.leap_second = before.find("NO ") == std::string::npos;
    // Covered up to the next possible date, 6 months on: the end of the
    // following June after a December, of the same year's December after
    // a June.
    char until[32];
    if (out.month == 12) {
        std::snprintf(until, sizeof until, "%04d-07-01T00:00:00",
            out.year + 1);
    } else {
        std::snprintf(until, sizeof until, "%04d-01-01T00:00:00",
            out.year + 1);
    }
    out.covers_until = *parse_utc(until);
    return out;
}

// Reads the file at `path` as the kind of file `name` says it is and returns a
// few words about it. Throws std::runtime_error for content that is not that,
// or a name Objectica does not know.
std::string
describe_content(const std::string &name, const std::string &path)
{
    char text[200];
    if (name == "MPCORB.DAT.gz") {
        const Orbit_catalog catalog = read_orbit_file(path);
        if (catalog.records.empty()) {
            throw std::runtime_error(path + ": no orbit in the file");
        }
        // A few odd lines are the MPC's business; a file that is mostly
        // not records is not the orbit file.
        if (catalog.lines_skipped * 100 >
            static_cast<long>(catalog.records.size())) {
            throw std::runtime_error(path + ": " +
                std::to_string(catalog.lines_skipped) +
                " lines are not orbit records");
        }
        std::snprintf(text, sizeof text, "%zu orbits, %ld lines not "
            "understood", catalog.records.size(), catalog.lines_skipped);
        return text;
    }
    if (ends_with(name, ".bsp")) {
        // JPL's binary files open with the 8 characters "DAF/SPK ".
        std::ifstream in(path, std::ios::binary);
        char head[8] = {};
        in.read(head, sizeof head);
        if (!in || std::string(head, 8) != "DAF/SPK ") {
            throw std::runtime_error(path + ": does not open with "
                "DAF/SPK, as JPL's ephemeris files do");
        }
        return "a JPL ephemeris file (DAF/SPK)";
    }
    if (name == "finals2000A.daily") {
        const Eop_table table = Eop_table::from_finals(read_text(path));
        std::snprintf(text, sizeof text, "%zu days, MJD %.0f to %.0f, "
            "measured through MJD %.0f", table.rows().size(),
            table.rows().front().mjd_utc, table.rows().back().mjd_utc,
            table.last_measured_mjd());
        return text;
    }
    if (name == "tai-utc.dat") {
        // The date here only makes the table; what it vouches for comes
        // from the bulletin.
        const Leap_table table =
            Leap_table::from_tai_utc_dat(read_text(path), Utc_time());
        std::snprintf(text, sizeof text, "%zu values since 1972, the last "
            "TAI - UTC = %d s from %s", table.size(), table.last_value(),
            format_utc(table.last_change(), 0).substr(0, 10).c_str());
        return text;
    }
    if (name == "bulletinC.txt") {
        const Bulletin_c b = parse_bulletin_c(read_text(path));
        std::snprintf(text, sizeof text, "%s leap second at the end of "
            "%s %d; leap seconds known until %s",
            b.leap_second ? "a" : "no", b.month == 6 ? "June" : "December",
            b.year, format_utc(b.covers_until, 0).substr(0, 10).c_str());
        return text;
    }
    if (name == "mag-band.json" || name == "catalog-codes.json") {
        // {"request": ..., "response": [ {...}, ... ]} with the code under
        // "band" or "ades_code".
        const char *key = name == "mag-band.json" ? "band" : "ades_code";
        const Json root = Json::parse(read_text(path), nullptr, false);
        if (!root.is_object() || !root.contains("response") ||
            !root.at("response").is_array() || root.at("response").empty()) {
            throw std::runtime_error(path + ": not a list from the MPC's "
                "API");
        }
        for (const Json &item : root.at("response")) {
            if (!item.is_object() || !item.contains(key) ||
                !item.at(key).is_string() || !item.contains("deprecated")) {
                throw std::runtime_error(path + ": an entry without its "
                    "code");
            }
        }
        std::snprintf(text, sizeof text, "%zu %s", root.at("response").size(),
            name == "mag-band.json" ? "bands" : "catalogs");
        return text;
    }
    if (name == "obscodes.json") {
        // An object keyed by code, each entry repeating its code.
        const Json root = Json::parse(read_text(path), nullptr, false);
        if (!root.is_object() || root.size() < 100) {
            throw std::runtime_error(path + ": not the MPC's list of "
                "observatory codes");
        }
        for (const auto &item : root.items()) {
            if (!item.value().is_object() ||
                item.value().value("obscode", std::string()) != item.key()) {
                throw std::runtime_error(path + ": an entry that is not an "
                    "observatory");
            }
        }
        std::snprintf(text, sizeof text, "%zu observatory codes",
            root.size());
        return text;
    }
    if (name == "submit.xsd") {
        // The schema names the root element 'ades' and the versions it
        // takes; a page of some other kind has neither.
        const std::string schema = read_text(path);
        const std::string mark = "<xsd:enumeration value=\"";
        const std::size_t type = schema.find("name=\"VersionType\"");
        if (schema.find("<xsd:schema") == std::string::npos ||
            schema.find("<xsd:element name=\"ades\"") ==
            std::string::npos || type == std::string::npos) {
            throw std::runtime_error(path + ": not the ADES submission "
                "schema");
        }
        const std::size_t value = schema.find(mark, type);
        const std::size_t end = value == std::string::npos ? value :
            schema.find('"', value + mark.size());
        if (end == std::string::npos) {
            throw std::runtime_error(path + ": the schema names no ADES "
                "version");
        }
        return "the ADES submission schema, version " +
            schema.substr(value + mark.size(), end - value - mark.size());
    }
    throw std::runtime_error(name + ": not a file Objectica knows");
}

// Builds the table from tai-utc.dat, vouched for until the bulletin's
// covers_until. When the bulletin announces a leap second, the table's last
// change must be the day after the date named; otherwise none is returned.
// Every failure puts its reason in `note`.
std::optional<Leap_table>
leap_table_from_data(const std::string &dir, std::string &note)
{
    const std::string table_path = data_path(dir, "tai-utc.dat");
    const std::string bulletin_path = data_path(dir, "bulletinC.txt");
    if (size_on_disk(table_path) < 0 || size_on_disk(bulletin_path) < 0) {
        note = "the leap second files are not in the data folder";
        return std::nullopt;
    }
    try {
        const Bulletin_c bulletin =
            parse_bulletin_c(read_text(bulletin_path));
        Leap_table table = Leap_table::from_tai_utc_dat(
            read_text(table_path), bulletin.covers_until);
        if (bulletin.leap_second) {
            // The table must already hold the second the bulletin
            // announces: a value beginning the day after the date named.
            char due[32];
            std::snprintf(due, sizeof due, bulletin.month == 6 ?
                "%04d-07-01T00:00:00" : "%04d-01-01T00:00:00",
                bulletin.month == 6 ? bulletin.year : bulletin.year + 1);
            if (!(table.last_change() == *parse_utc(due))) {
                note = "the bulletin announces a leap second the table "
                    "does not hold; fetch the leap set again";
                return std::nullopt;
            }
        }
        return table;
    } catch (const std::exception &e) {
        note = e.what();
        return std::nullopt;
    }
}

// The data folder's table when it is confirmed to a later instant than the
// built-in table; otherwise the built-in one.
Leap_table
best_leap_table(const std::string &dir)
{
    std::string note;
    const Leap_table built_in = Leap_table::built_in();
    const std::optional<Leap_table> fetched =
        leap_table_from_data(dir, note);
    if (fetched &&
        fetched->confirmed_until().ns > built_in.confirmed_until().ns) {
        return *fetched;
    }
    return built_in;
}

// The sizes of the file and of its .part, the file's date, and what
// manifest.json records for it. The file's content is not read.
File_status
file_status(const std::string &dir, const Data_file &file)
{
    File_status out;
    const std::string path = data_path(dir, file.name);
    out.size = size_on_disk(path);
    out.part_size = size_on_disk(path + ".part");
    if (out.size < 0) {
        out.state = out.part_size >= 0 ? File_state::Partial :
            File_state::Missing;
        return out;
    }
    out.modified = modified_text(path);
    const Json manifest = load_manifest(dir);
    if (!manifest.contains("files") ||
        !manifest.at("files").contains(file.name)) {
        out.state = File_state::Unrecorded;
        return out;
    }
    const Json &record = manifest.at("files").at(file.name);
    out.fetched = record.value("fetched", std::string());
    out.sha256 = record.value("sha256", std::string());
    out.state = record.value("size", -1LL) == out.size ?
        File_state::Installed : File_state::Changed;
    return out;
}

// Holds the file to the recorded size and SHA-256, then reads it with
// describe_content. A failure of any of them comes back as ok false with the
// reason in detail.
Check_result
check_file(const std::string &dir, const Data_file &file)
{
    Check_result out;
    const std::string path = data_path(dir, file.name);
    const File_status status = file_status(dir, file);
    if (status.size < 0) {
        out.detail = "not installed";
        return out;
    }
    try {
        if (status.state == File_state::Changed) {
            out.detail = "its size is not the one recorded when it was "
                "fetched";
            return out;
        }
        if (!status.sha256.empty() &&
            sha256_of_file(path) != status.sha256) {
            out.detail = "its content is not what was fetched (the "
                "SHA-256 digest differs)";
            return out;
        }
        out.detail = describe_content(file.name, path);
        if (status.state == File_state::Unrecorded) {
            out.detail += "; not fetched by Objectica, so there is no "
                "digest to hold it to";
        }
        out.ok = true;
    } catch (const std::exception &e) {
        out.detail = e.what();
    }
    return out;
}

// The address options.sources gives for the file's name when there is one that
// is not empty; otherwise the file's own.
std::string
url_of(const Data_file &file, const Fetch_options &options)
{
    for (const auto &source : options.sources) {
        if (source.first == file.name && !source.second.empty()) {
            return source.second;
        }
    }
    return file.url;
}

// Asks the server for the size of the file at its address. For an answer of the
// API (a method is set and the address is not file://) nothing is asked and -1
// comes back.
long long
server_size(const Data_file &file, const Fetch_options &options,
    std::string &error)
{
    const std::string url = url_of(file, options);
    // An answer of the API has no size until it is asked for.
    if (!file.method.empty() && url.compare(0, 7, "file://") != 0) {
        error = "an answer of the MPC's API, sized only when it comes";
        return -1;
    }
    return remote_size(url, error, contact_note_for(url, options));
}

// Takes an API answer in 1 request, or downloads to <name>.part and holds it to
// the server's stated size. Either is read with describe_content, renamed into
// place, and recorded in manifest.json with its address, size, SHA-256 and the
// time. A fetch that fails returns ok false with the reason in detail.
Fetch_result
fetch_file(const std::string &dir, const Data_set &set,
    const Data_file &file, const Fetch_options &options)
{
    Fetch_result out;
    std::filesystem::create_directories(dir);
    const std::string path = data_path(dir, file.name);
    const std::string part = path + ".part";
    const std::string part_note = part + ".size";
    const std::string url = url_of(file, options);
    const std::string note = contact_note_for(url, options);

    if (!file.method.empty() && url.compare(0, 7, "file://") != 0) {
        // Asked of the API in 1 request. The answer is installed only if
        // it reads as the list it should be.
        const File_status before = file_status(dir, file);
        Curl_http http;
        const Http_response answer =
            http.send_json(file.method, url, file.body, 120.0);
        if (answer.status != 200) {
            out.detail = answer.status == 0 ? "the MPC's API did not "
                "answer: " + answer.error : "the MPC's API answered with "
                "status " + std::to_string(answer.status);
            out.detail += "; what was installed is left as it was";
            return out;
        }
        {
            std::ofstream part_out(part, std::ios::binary | std::ios::trunc);
            part_out << answer.body;
        }
        std::string digest;
        try {
            out.detail = describe_content(file.name, part);
            digest = sha256_of_file(part);
        } catch (const std::exception &e) {
            out.detail = std::string(e.what()) + "; the answer is "
                "discarded and what was installed is left as it was";
            std::filesystem::remove(part);
            return out;
        }
        out.bytes = static_cast<long long>(answer.body.size());
        out.same_content = !before.sha256.empty() &&
            before.sha256 == digest &&
            before.state == File_state::Installed;
        std::filesystem::rename(part, path);
        Json manifest = load_manifest(dir);
        manifest["files"][file.name] = {{"url", url}, {"size", out.bytes},
            {"sha256", digest}, {"fetched", utc_text(std::time(nullptr))}};
        save_manifest(dir, manifest);
        out.ok = true;
        return out;
    }

    std::string error;
    const long long stated = remote_size(url, error, note);
    if (stated < 0) {
        out.detail = "the server does not state the file's size, so a "
            "download could not be checked" +
            (error.empty() ? std::string() : " (" + error + ")");
        return out;
    }
    const File_status before = file_status(dir, file);
    // A file that never changes, installed whole, is not fetched again.
    if (!set.changes && before.size == stated &&
        before.state != File_state::Changed) {
        try {
            out.detail = describe_content(file.name, path);
            out.ok = true;
            out.already = true;
            out.bytes = before.size;
            if (before.state == File_state::Unrecorded) {
                // Take it into the record, so later checks have a digest.
                Json manifest = load_manifest(dir);
                manifest["files"][file.name] = {{"url", url},
                    {"size", before.size},
                    {"sha256", sha256_of_file(path)},
                    {"fetched", utc_text(std::time(nullptr))}};
                save_manifest(dir, manifest);
            }
            return out;
        } catch (const std::exception &) {
            // Not what it should be: fetch it anew, below.
        }
    }
    // An unfinished download is continued only while the server states
    // the size it stated then; otherwise the file has been replaced and
    // the old part belongs to another file.
    const long long part_size = size_on_disk(part);
    if (part_size >= 0) {
        long long noted = -1;
        std::ifstream in(part_note);
        in >> noted;
        if (noted != stated || part_size > stated) {
            std::filesystem::remove(part);
        }
    }
    {
        std::ofstream note_out(part_note, std::ios::trunc);
        note_out << stated << '\n';
    }
    const Download_result got =
        download_file(url, part, options.progress, note,
        options.stop);
    out.resumed = got.resumed;
    out.bytes = got.bytes;
    if (!got.ok) {
        out.detail = got.error + "; what arrived is kept, and fetching "
            "again continues it";
        return out;
    }
    if (got.bytes != stated) {
        out.detail = "the file is " + std::to_string(got.bytes) +
            " bytes and the server stated " + std::to_string(stated);
        std::filesystem::remove(part);
        std::filesystem::remove(part_note);
        return out;
    }
    std::string digest;
    try {
        out.detail = describe_content(file.name, part);
        digest = sha256_of_file(part);
    } catch (const std::exception &e) {
        out.detail = std::string(e.what()) + "; the download is discarded "
            "and what was installed is left as it was";
        std::filesystem::remove(part);
        std::filesystem::remove(part_note);
        return out;
    }
    out.same_content = !before.sha256.empty() && before.sha256 == digest &&
        before.state == File_state::Installed;
    std::filesystem::rename(part, path);
    std::filesystem::remove(part_note);
    Json manifest = load_manifest(dir);
    manifest["files"][file.name] = {{"url", url}, {"size", got.bytes},
        {"sha256", digest}, {"fetched", utc_text(std::time(nullptr))}};
    save_manifest(dir, manifest);
    out.ok = true;
    return out;
}

}  // namespace objectica
