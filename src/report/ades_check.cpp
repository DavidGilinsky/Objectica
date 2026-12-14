// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/ades_check.cpp
// Purpose:       Schema validation of ADES with libxml2 and the MPC's rules
//                beyond the schema. See ades_check.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "ades_check.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <numeric>
#include <sstream>
#include <stdexcept>

#include <libxml/parser.h>
#include <libxml/xmlschemas.h>
#include "json.hpp"

#include "designation.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

constexpr double k_deg = 3.14159265358979323846 / 180.0;
constexpr double k_night_gap_s = 12.0 * 3600.0;
constexpr double k_duplicate_s = 5.0;
constexpr double k_duplicate_arcsec = 2.0;

// The list under that key of the JSON root as codes; "allowed" defaults to true
// and "deprecated" to false. Throws std::runtime_error when the list is empty,
// and the JSON library's exception when the key or an entry's "code" is
// missing.
std::vector<Ades_code>
code_list(const Json &root, const char *key)
{
    std::vector<Ades_code> out;
    for (const Json &item : root.at(key)) {
        Ades_code code;
        code.code = item.at("code").get<std::string>();
        code.allowed = item.value("allowed", true);
        code.deprecated = item.value("deprecated", false);
        out.push_back(code);
    }
    if (out.empty()) {
        throw std::runtime_error(std::string("the list '") + key +
            "' is empty");
    }
    return out;
}

// Reads the whole text as a number into `value`. False when the text is empty,
// has anything after the number, or the number is not finite.
bool
to_number(const std::string &text, double &value)
{
    if (text.empty()) {
        return false;
    }
    char *end = nullptr;
    value = std::strtod(text.c_str(), &end);
    return end != nullptr && *end == '\0' && std::isfinite(value);
}

// The messages libxml2 hands over, 1 a call, in printf form.
void
collect(void *where, const char *format, ...)
{
    char text[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    std::string line = text;
    while (!line.empty() && (line.back() == '\n' || line.back() == ' ')) {
        line.pop_back();
    }
    if (!line.empty()) {
        static_cast<std::vector<std::string> *>(where)->push_back(line);
    }
}

struct Placed {
    std::size_t row = 0;        // the record's place in its block
    double seconds = 0.0;
    double ra = 0.0;
    double dec = 0.0;
    bool has_place = false;
    std::string filter;
    bool has_track_name = false;
};

// The record's permID, provID, artSat or trkSub: the first of them it has, in
// that order. "" when it has none.
std::string
identity_of(const Ades_record &record)
{
    for (const char *key : {"permID", "provID", "artSat", "trkSub"}) {
        if (const std::string *value = record.find(key)) {
            return *value;
        }
    }
    return std::string();
}

}  // namespace

// The entry of the list with that code, or null.
const Ades_code *
find_code(const std::vector<Ades_code> &list, const std::string &code)
{
    for (const Ades_code &c : list) {
        if (c.code == code) {
            return &c;
        }
    }
    return nullptr;
}

// Reads the lists of modes, catalogs, bands and notes from JSON text, and the
// last entry of tables_generated as the date when there is one. The JSON
// library's errors are thrown again as std::runtime_error.
Ades_values
parse_ades_values(const std::string &json_text)
{
    Ades_values values;
    try {
        const Json root = Json::parse(json_text);
        if (root.contains("tables_generated") &&
            !root.at("tables_generated").empty()) {
            values.generated =
                root.at("tables_generated").back().get<std::string>();
        }
        values.modes = code_list(root, "modes");
        values.catalogs = code_list(root, "catalogs");
        values.bands = code_list(root, "bands");
        values.notes = code_list(root, "notes");
    } catch (const Json::exception &e) {
        throw std::runtime_error(std::string("ADES values: ") + e.what());
    }
    return values;
}

// Replaces the bands, the catalogs and the station codes in `values` from the
// API's answers, each only when its text is not empty.
void
take_mpc_lists(Ades_values &values, const std::string &bands_json,
    const std::string &catalogs_json, const std::string &obscodes_json)
{
    try {
        if (!bands_json.empty()) {
            std::vector<Ades_code> bands;
            const Json root = Json::parse(bands_json);
            for (const Json &item : root.at("response")) {
                Ades_code code;
                code.code = item.at("band").get<std::string>();
                code.allowed = item.value("allowed", true);
                code.deprecated = item.at("deprecated").get<bool>();
                bands.push_back(code);
            }
            if (bands.empty()) {
                throw std::runtime_error("the list of bands is empty");
            }
            values.bands = bands;
        }
        if (!catalogs_json.empty()) {
            std::vector<Ades_code> catalogs;
            const Json root = Json::parse(catalogs_json);
            for (const Json &item : root.at("response")) {
                Ades_code code;
                code.code = item.at("ades_code").get<std::string>();
                code.deprecated = item.at("deprecated").get<bool>();
                catalogs.push_back(code);
            }
            if (catalogs.empty()) {
                throw std::runtime_error("the list of catalogs is empty");
            }
            values.catalogs = catalogs;
        }
        if (!obscodes_json.empty()) {
            std::vector<std::string> stations;
            const Json root = Json::parse(obscodes_json);
            for (const auto &item : root.items()) {
                stations.push_back(item.key());
            }
            if (stations.empty()) {
                throw std::runtime_error("the list of observatory codes "
                    "is empty");
            }
            values.stations = stations;
        }
    } catch (const Json::exception &e) {
        throw std::runtime_error(std::string("the MPC's lists: ") +
            e.what());
    }
}

// Reads the file and hands its text to parse_ades_values. Throws
// std::runtime_error, the path leading the message, when the file cannot be
// read or parsed.
Ades_values
load_ades_values(const std::string &path)
{
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error(path + ": cannot be read");
    }
    std::ostringstream text;
    text << in.rdbuf();
    try {
        return parse_ades_values(text.str());
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(path + ": " + e.what());
    }
}

// True for initials then surname. An initial is a part of 2 to 6 characters
// ending in a period. False for a digit anywhere, a blank at either end, 2
// blanks together, a period inside a surname part, or an initial after the
// surname has begun.
bool
is_mpc_name(const std::string &name)
{
    if (name.empty() || name.front() == ' ' || name.back() == ' ' ||
        name.find("  ") != std::string::npos) {
        return false;
    }
    std::vector<std::string> parts;
    std::istringstream in(name);
    std::string part;
    while (in >> part) {
        parts.push_back(part);
    }
    int initials = 0;
    int surname = 0;
    for (const std::string &p : parts) {
        for (const char c : p) {
            if (c >= '0' && c <= '9') {
                return false;
            }
        }
        if (p.back() == '.') {
            // An initial, and none after the surname has begun. "J.-P."
            // is 1 part; a whole given name is not an initial.
            if (surname > 0 || p.size() < 2 || p.size() > 6) {
                return false;
            }
            ++initials;
        } else {
            if (p.find('.') != std::string::npos) {
                return false;
            }
            ++surname;
        }
    }
    return initials >= 1 && surname >= 1;
}

// Sorts the times, starts a new tracklet at each gap over 12 hours, and gives
// each time its tracklet number in the order the times were given.
std::vector<int>
tracklets_of(const std::vector<double> &seconds)
{
    std::vector<std::size_t> order(seconds.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(),
        [&](std::size_t a, std::size_t b) {
            return seconds[a] < seconds[b];
        });
    std::vector<int> out(seconds.size(), 0);
    int tracklet = 0;
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (i > 0 && seconds[order[i]] - seconds[order[i - 1]] >
            k_night_gap_s) {
            ++tracklet;
        }
        out[order[i]] = tracklet;
    }
    return out;
}

// Runs the rules of layer 2 over each block: the header, each observation, then
// each object's positions together. Findings come back in the order met, errors
// and warnings mixed.
std::vector<Ades_finding>
check_ades_rules(const Ades_file &file, const Ades_values &values)
{
    std::vector<Ades_finding> out;
    const auto error = [&](const std::string &text) {
        out.push_back({true, text});
    };
    const auto warning = [&](const std::string &text) {
        out.push_back({false, text});
    };
    const auto check_words = [&](const std::string &where,
        const std::string &value) {
        if (value.empty()) {
            error(where + " is empty");
        }
        if (value.find('|') != std::string::npos) {
            error(where + " holds '|', which no ADES value may");
        }
        if (value.find('@') != std::string::npos) {
            error(where + " holds '@'; the MPC asks that contact details "
                "stay out of a report");
        }
    };

    if (file.version != "2022") {
        error("the version is '" + file.version + "'; the MPC's schema "
            "takes 2022 only");
    }
    if (file.blocks.empty()) {
        error("the file holds no observations");
    }
    for (std::size_t b = 0; b < file.blocks.size(); ++b) {
        const Ades_block &block = file.blocks[b];
        const std::string here = file.blocks.size() > 1 ?
            "block " + std::to_string(b + 1) + ": " : std::string();

        // ---- The header ----
        std::string code;
        const Ades_group *observatory = block.group("observatory");
        if (observatory == nullptr || observatory->child("mpcCode") ==
            nullptr) {
            error(here + "the header has no observatory code");
        } else {
            code = *observatory->child("mpcCode");
            if (!values.stations.empty() && code != "XXX" &&
                std::find(values.stations.begin(), values.stations.end(),
                code) == values.stations.end()) {
                error(here + "the header's code '" + code + "' is not an "
                    "observatory code the MPC lists");
            }
        }
        const struct {
            const char *group;
            const char *child;
        } k_needed[] = {{"submitter", "name"}, {"measurers", "name"},
            {"telescope", "design"}, {"telescope", "aperture"},
            {"telescope", "detector"}};
        for (const auto &need : k_needed) {
            const Ades_group *group = block.group(need.group);
            if (group == nullptr || group->child(need.child) == nullptr) {
                error(here + "the header has no " + need.group + " " +
                    need.child);
            }
        }
        for (const Ades_group &group : block.context) {
            if (group.children.empty()) {
                check_words(here + "the header's " + group.name,
                    group.value);
            }
            for (const auto &child : group.children) {
                const std::string where = here + "the header's " +
                    group.name + " " + child.first;
                check_words(where, child.second);
                const bool person = child.first == "name" &&
                    (group.name == "submitter" ||
                    group.name == "observers" ||
                    group.name == "measurers" ||
                    group.name == "coinvestigators" ||
                    group.name == "collaborators");
                if (person && !is_mpc_name(child.second)) {
                    error(where + " is '" + child.second + "'; the MPC "
                        "wants initials then surname with a space between "
                        "each part, as 'E. X. Ample'");
                }
            }
        }
        if (block.records.empty()) {
            error(here + "no observations");
        }

        // ---- Each observation ----
        std::map<std::string, std::vector<Placed>> objects;
        for (std::size_t r = 0; r < block.records.size(); ++r) {
            const Ades_record &record = block.records[r];
            const std::string id = identity_of(record);
            const std::string where = here + "observation " +
                std::to_string(r + 1) + (id.empty() ? "" : " (" + id + ")");
            for (const auto &field : record.fields) {
                check_words(where + ": " + field.first, field.second);
            }
            if (id.empty()) {
                error(where + ": no permID, provID or trkSub");
            }
            if (block.kind != "optical") {
                continue;
            }
            if (!code.empty() && record.get("stn") != code) {
                error(where + ": stn is '" + record.get("stn") +
                    "' and the header's code is '" + code + "'");
            }
            if (find_code(values.modes, record.get("mode")) == nullptr) {
                error(where + ": mode '" + record.get("mode") +
                    "' is not in the MPC's list");
            }
            for (const char *key : {"astCat", "photCat"}) {
                const std::string *value = record.find(key);
                if (value == nullptr) {
                    continue;
                }
                const Ades_code *found = find_code(values.catalogs, *value);
                if (found == nullptr) {
                    error(where + ": " + key + " '" + *value +
                        "' is not in the MPC's list");
                } else if (found->deprecated) {
                    warning(where + ": " + key + " '" + *value +
                        "' is marked deprecated in the MPC's list");
                }
            }
            if (const std::string *band = record.find("band")) {
                const Ades_code *found = find_code(values.bands, *band);
                if (found == nullptr) {
                    error(where + ": band '" + *band +
                        "' is not in the MPC's list");
                } else if (!found->allowed) {
                    error(where + ": band '" + *band +
                        "' is not allowed in a submission");
                } else if (found->deprecated) {
                    error(where + ": band '" + *band + "' is deprecated; "
                        "the MPC takes it for historic data only");
                }
            }
            if (const std::string *notes = record.find("notes")) {
                for (const char c : *notes) {
                    const Ades_code *found =
                        find_code(values.notes, std::string(1, c));
                    if (found == nullptr) {
                        error(where + ": note '" + std::string(1, c) +
                            "' is not in the MPC's list");
                    } else if (found->deprecated) {
                        warning(where + ": note '" + std::string(1, c) +
                            "' is marked deprecated in the MPC's list");
                    }
                }
            }
            for (const char *key : {"sys", "ctr", "pos1", "pos2", "pos3"}) {
                if (record.find(key) != nullptr) {
                    error(where + ": " + key + " is for roving and space "
                        "observers; a fixed site gives no location");
                    break;
                }
            }
            if (const std::string *track = record.find("trkSub")) {
                // pack_designation takes a designation packed or
                // unpacked. The MPC also names the unpacked form with no
                // blank ("2023AB"), which is tried with the blank put
                // back after the year.
                std::string spaced = *track;
                if (spaced.size() > 4 && spaced.find(' ') ==
                    std::string::npos && spaced.find_first_not_of(
                    "0123456789") == 4) {
                    spaced.insert(4, " ");
                }
                if (pack_designation(*track).has_value() ||
                    pack_designation(spaced).has_value()) {
                    error(where + ": trkSub '" + *track + "' has the form "
                        "of an MPC designation");
                }
            }
            if (const std::string *prov = record.find("provID")) {
                if (!pack_provisional(*prov).has_value()) {
                    warning(where + ": provID '" + *prov + "' is not a "
                        "provisional designation of a minor planet that "
                        "Objectica can read");
                }
            }
            for (const char *key : {"rmsRA", "rmsDec", "rmsMag"}) {
                const std::string *value = record.find(key);
                if (value == nullptr) {
                    continue;
                }
                double number = 0.0;
                if (!to_number(*value, number) || !(number > 0.0)) {
                    error(where + ": " + key + " '" + *value +
                        "' is not a number above 0");
                } else if (significant_figures(*value) > 2) {
                    error(where + ": " + key + " '" + *value + "' shows "
                        "more than 2 significant figures");
                }
            }

            Placed placed;
            placed.row = r;
            placed.filter = record.get("fltr");
            placed.has_track_name = record.find("trkSub") != nullptr;
            std::string time = record.get("obsTime");
            if (!time.empty() && time.back() == 'Z') {
                time.pop_back();
            }
            const auto when = parse_utc(time);
            if (!when) {
                error(where + ": obsTime '" + record.get("obsTime") +
                    "' is not a time");
                continue;
            }
            placed.seconds = static_cast<double>(when->ns) * 1e-9;
            double ra = 0.0;
            double dec = 0.0;
            if (to_number(record.get("ra"), ra) &&
                to_number(record.get("dec"), dec)) {
                placed.ra = ra;
                placed.dec = dec;
                placed.has_place = true;
                // More decimals than the uncertainty supports.
                double sigma = 0.0;
                const double cosine = std::cos(dec * k_deg);
                if (to_number(record.get("rmsRA"), sigma) && sigma > 0.0 &&
                    cosine > 1e-6 && decimals_of(record.get("ra")) >
                    ades_decimals(sigma / 3600.0 / cosine, 9)) {
                    warning(where + ": ra has more decimals than an "
                        "uncertainty of " + record.get("rmsRA") +
                        " arcsecond supports");
                }
                if (to_number(record.get("rmsDec"), sigma) && sigma > 0.0 &&
                    decimals_of(record.get("dec")) >
                    ades_decimals(sigma / 3600.0, 9)) {
                    warning(where + ": dec has more decimals than an "
                        "uncertainty of " + record.get("rmsDec") +
                        " arcsecond supports");
                }
            } else {
                error(where + ": ra or dec is not a number");
            }
            if (!id.empty()) {
                objects[id].push_back(placed);
            }
        }

        // ---- Each object's positions together ----
        for (const auto &entry : objects) {
            const std::string &id = entry.first;
            const std::vector<Placed> &places = entry.second;
            std::vector<double> seconds;
            for (const Placed &p : places) {
                seconds.push_back(p.seconds);
            }
            const std::vector<int> tracklet = tracklets_of(seconds);
            const int count = places.empty() ? 0 :
                *std::max_element(tracklet.begin(), tracklet.end()) + 1;
            for (int t = 0; t < count; ++t) {
                const long n = std::count(tracklet.begin(), tracklet.end(),
                    t);
                if (n == 1) {
                    error(here + id + " has a single position on a night; "
                        "the MPC returns the whole batch for that");
                } else if (n == 2) {
                    warning(here + id + " has 2 positions on a night; the "
                        "MPC asks for at least 3 where possible");
                }
            }
            if (count > 1) {
                bool named = true;
                for (const Placed &p : places) {
                    named = named && p.has_track_name;
                }
                if (!named) {
                    warning(here + id + " is here on " +
                        std::to_string(count) + " nights with no trkSub "
                        "to tell the tracklets apart");
                }
            }
            for (std::size_t i = 0; i < places.size(); ++i) {
                for (std::size_t j = i + 1; j < places.size(); ++j) {
                    const double apart =
                        std::fabs(places[i].seconds - places[j].seconds);
                    const std::string pair = here + id + ": observations " +
                        std::to_string(places[i].row + 1) + " and " +
                        std::to_string(places[j].row + 1);
                    if (apart == 0.0) {
                        error(pair + " have the same time; the MPC takes 1 "
                            "position for each time");
                        continue;
                    }
                    if (apart > k_duplicate_s || !places[i].has_place ||
                        !places[j].has_place ||
                        places[i].filter != places[j].filter) {
                        continue;
                    }
                    double d_ra = places[i].ra - places[j].ra;
                    d_ra -= 360.0 * std::round(d_ra / 360.0);
                    const double east = 3600.0 * d_ra *
                        std::cos(places[i].dec * k_deg);
                    const double north = 3600.0 *
                        (places[i].dec - places[j].dec);
                    if (std::hypot(east, north) <= k_duplicate_arcsec) {
                        error(pair + " are within 5 seconds and 2 "
                            "arcseconds, which the MPC treats as "
                            "duplicates");
                    }
                }
            }
        }
    }
    return out;
}

// Validates the XML text against the schema file with libxml2 and returns its
// messages. Text that is not well-formed XML gives 1 message and no throw.
std::vector<std::string>
check_ades_schema(const std::string &xml_text,
    const std::string &schema_path)
{
    std::vector<std::string> schema_messages;
    if (!std::ifstream(schema_path)) {
        throw std::runtime_error(schema_path + ": cannot be read");
    }
    xmlSchemaParserCtxtPtr parser =
        xmlSchemaNewParserCtxt(schema_path.c_str());
    if (parser == nullptr) {
        throw std::runtime_error(schema_path + ": cannot be read");
    }
    xmlSchemaSetParserErrors(parser, collect, collect, &schema_messages);
    xmlSchemaPtr schema = xmlSchemaParse(parser);
    xmlSchemaFreeParserCtxt(parser);
    if (schema == nullptr) {
        throw std::runtime_error(schema_path + ": not a schema libxml2 "
            "can use" + (schema_messages.empty() ? std::string() :
            ": " + schema_messages.front()));
    }
    std::vector<std::string> out;
    xmlDocPtr doc = xmlReadMemory(xml_text.data(),
        static_cast<int>(xml_text.size()), "ades.xml", nullptr,
        XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
    if (doc == nullptr) {
        xmlSchemaFree(schema);
        out.push_back("not well-formed XML");
        return out;
    }
    xmlSchemaValidCtxtPtr valid = xmlSchemaNewValidCtxt(schema);
    xmlSchemaSetValidErrors(valid, collect, collect, &out);
    const int outcome = xmlSchemaValidateDoc(valid, doc);
    xmlSchemaFreeValidCtxt(valid);
    xmlFreeDoc(doc);
    xmlSchemaFree(schema);
    if (outcome != 0 && out.empty()) {
        out.push_back("the schema refuses the document (libxml2 gave no "
            "reason)");
    }
    return out;
}

}  // namespace objectica
