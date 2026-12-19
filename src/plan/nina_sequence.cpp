// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/plan/nina_sequence.cpp
// Purpose:       A night's sequence for N.I.N.A. from the site's template:
//                reading and checking the template, copying its target
//                block once a target, and checking the result.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "nina_sequence.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <utility>

#include "json.hpp"

namespace objectica {

namespace {

// Keeps each object's fields in the order of the file, which N.I.N.A.'s
// reader of the smaller objects depends on.
using Json = nlohmann::ordered_json;

// The 7 fields of N.I.N.A.'s InputCoordinates, in its order.
const char *const k_coordinate_fields[] = {"RAHours", "RAMinutes",
    "RASeconds", "NegativeDec", "DecDegrees", "DecMinutes", "DecSeconds"};

// The fields of a time instruction that hold its clock time.
const char *const k_time_fields[] = {"Hours", "Minutes", "MinutesOffset",
    "Seconds"};

// At most this many problems are listed; the rest are counted.
constexpr std::size_t k_most_problems = 20;

// True when `j` is an object whose "$type" names the class `name` (the
// last part of its full name), as ".TimeCondition," in
// "NINA.Sequencer.Conditions.TimeCondition, NINA.Sequencer".
bool
has_type(const Json &j, const std::string &name)
{
    if (!j.is_object()) {
        return false;
    }
    const auto it = j.find("$type");
    if (it == j.end() || !it->is_string()) {
        return false;
    }
    return it->get_ref<const std::string &>().find("." + name + ",") !=
        std::string::npos;
}

// True for an object N.I.N.A. does not make when it reads a sequence but
// takes from its own list, 1 object a class: the time sources of "Wait
// for time" and "Loop until time"
// (SequenceDateTimeProviderCreationConverter.Create returns the first of
// the factory's DateTimeProviders of that class). So a file may hold each
// such class once, and every later mention must be a "$ref" to it. A
// second "$id" for the same object makes N.I.N.A. read the step as
// Unknown (seen in N.I.N.A. 3.2.0 on 2026-12-18).
bool
is_shared(const Json &j)
{
    if (!j.is_object()) {
        return false;
    }
    const auto it = j.find("$type");
    return it != j.end() && it->is_string() &&
        it->get_ref<const std::string &>().rfind(
        "NINA.Sequencer.Utility.DateTimeProvider.", 0) == 0;
}

// Calls `f` on every object in `j`, `j` first, in the order of the file.
template <typename J, typename F>
void
each_object(J &j, F &&f)
{
    if (j.is_object()) {
        f(j);
        for (auto &item : j.items()) {
            each_object(item.value(), f);
        }
    } else if (j.is_array()) {
        for (auto &item : j) {
            each_object(item, f);
        }
    }
}

// The number of objects of class `name` in `j`.
std::size_t
count_typed(const Json &j, const std::string &name)
{
    std::size_t n = 0;
    each_object(j, [&](const Json &o) {
        n += has_type(o, name) ? 1 : 0;
    });
    return n;
}

// The "$values" of the collection held in `key` of `j`. Throws Nina_error
// naming `what` when there is none.
template <typename J>
auto &
values_of(J &j, const char *key, const char *what)
{
    if (!j.is_object() || !j.contains(key) || !j.at(key).is_object() ||
        !j.at(key).contains("$values") ||
        !j.at(key).at("$values").is_array()) {
        throw Nina_error(std::string(what) + " has no " + key);
    }
    return j.at(key).at("$values");
}

// The file's text as JSON, with any byte order mark dropped. Throws
// Nina_error when it is not JSON.
Json
parse_text(const std::string &text)
{
    std::string body = text;
    if (body.size() >= 3 && body.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        body.erase(0, 3);
    }
    try {
        return Json::parse(body);
    } catch (const nlohmann::json::exception &e) {
        throw Nina_error(std::string("not JSON: ") + e.what());
    }
}

// The sequence's target area. Throws Nina_error unless the root is a
// sequence with exactly 1 target area.
template <typename J>
J &
target_area(J &root)
{
    if (!has_type(root, "SequenceRootContainer")) {
        throw Nina_error("not a N.I.N.A. sequence: its root is not a "
            "SequenceRootContainer");
    }
    J *area = nullptr;
    int areas = 0;
    for (auto &item : values_of(root, "Items", "the sequence")) {
        if (has_type(item, "TargetAreaContainer")) {
            area = &item;
            ++areas;
        }
    }
    if (areas != 1) {
        throw Nina_error("the sequence has " + std::to_string(areas) +
            " target areas, not 1");
    }
    return *area;
}

// The index of the block's imaging part: the part with a "Loop until
// time" among its own conditions. Throws Nina_error unless exactly 1 part
// has one.
std::size_t
imaging_part(const Json &block)
{
    const Json &parts = values_of(block, "Items", "the target block");
    std::size_t found = parts.size();
    int n = 0;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (!parts[i].contains("Conditions")) {
            continue;
        }
        for (const Json &c : values_of(parts[i], "Conditions", "a part")) {
            if (has_type(c, "TimeCondition")) {
                found = i;
                ++n;
            }
        }
    }
    if (n != 1) {
        throw Nina_error("the target block has " + std::to_string(n) +
            " parts with a \"Loop until time\" among their conditions, "
            "not 1");
    }
    return found;
}

// The shared objects of `j` that carry an "$id", as id to class.
std::map<std::string, std::string>
shared_ids(const Json &j)
{
    std::map<std::string, std::string> found;
    each_object(j, [&](const Json &o) {
        if (is_shared(o) && o.contains("$id") && o.at("$id").is_string()) {
            found[o.at("$id").get<std::string>()] =
                o.at("$type").get<std::string>();
        }
    });
    return found;
}

// For each class of shared object, the "$id" of its first in the file.
std::map<std::string, std::string>
first_shared(const Json &j)
{
    std::map<std::string, std::string> first;
    each_object(j, [&](const Json &o) {
        if (is_shared(o) && o.contains("$id") && o.at("$id").is_string()) {
            first.emplace(o.at("$type").get<std::string>(),
                o.at("$id").get<std::string>());
        }
    });
    return first;
}

// Leaves the first shared object of each class where it is and makes every
// later one a "$ref" to it, redirecting references to the ones replaced
// and to `vanished` (ids of the template's block, gone from the copies).
void
share_once(Json &root, const std::map<std::string, std::string> &vanished)
{
    std::map<std::string, std::string> first;
    std::map<std::string, std::string> alias;
    each_object(root, [&](Json &o) {
        if (is_shared(o) && o.contains("$id")) {
            const std::string type = o.at("$type").get<std::string>();
            const std::string id = o.at("$id").get<std::string>();
            const auto it = first.find(type);
            if (it == first.end()) {
                first[type] = id;
            } else {
                alias[id] = it->second;
                o = Json::object({{"$ref", it->second}});
            }
        }
    });
    for (const auto &v : vanished) {
        const auto it = first.find(v.second);
        if (it != first.end()) {
            alias.emplace(v.first, it->second);
        }
    }
    each_object(root, [&](Json &o) {
        if (o.contains("$ref")) {
            const auto it = alias.find(o.at("$ref").get<std::string>());
            if (it != alias.end()) {
                o["$ref"] = it->second;
            }
        }
    });
}

// The "$id" values in `j`.
std::set<std::string>
ids_in(const Json &j)
{
    std::set<std::string> ids;
    each_object(j, [&](const Json &o) {
        if (o.contains("$id") && o.at("$id").is_string()) {
            ids.insert(o.at("$id").get<std::string>());
        }
    });
    return ids;
}

// Problems with the file's references: an "$id" twice, a "$ref" naming
// no "$id", or one naming an "$id" that comes after it.
std::vector<std::string>
reference_problems(const Json &root)
{
    std::vector<std::string> problems;
    std::set<std::string> seen;
    each_object(root, [&](const Json &o) {
        if (o.contains("$id")) {
            const std::string id = o.at("$id").is_string() ?
                o.at("$id").get<std::string>() : std::string();
            if (id.empty()) {
                problems.push_back("an \"$id\" is not a word");
            } else if (!seen.insert(id).second) {
                problems.push_back("\"$id\" " + id + " is used twice");
            }
        }
        if (o.contains("$ref")) {
            const std::string ref = o.at("$ref").is_string() ?
                o.at("$ref").get<std::string>() : std::string();
            if (seen.count(ref) == 0) {
                problems.push_back("\"$ref\" " + ref + " does not follow "
                    "an \"$id\" of that number");
            }
        }
    });
    return problems;
}

// The largest "$id" of the file, read as a number; 0 when none is.
long
largest_id(const Json &root)
{
    long most = 0;
    for (const std::string &id : ids_in(root)) {
        char *end = nullptr;
        const long n = std::strtol(id.c_str(), &end, 10);
        if (end != id.c_str() && *end == '\0') {
            most = std::max(most, n);
        }
    }
    return most;
}

// Numbers every "$id" 1, 2, ... in the order of the file and changes every
// "$ref" to match. Throws Nina_error for a "$ref" to no "$id".
void
renumber(Json &root)
{
    std::map<std::string, std::string> to;
    long next = 1;
    each_object(root, [&](Json &o) {
        if (o.contains("$id")) {
            const std::string now = std::to_string(next++);
            to[o.at("$id").get<std::string>()] = now;
            o["$id"] = now;
        }
    });
    each_object(root, [&](Json &o) {
        if (o.contains("$ref")) {
            const auto it = to.find(o.at("$ref").get<std::string>());
            if (it == to.end()) {
                throw Nina_error("a \"$ref\" names no \"$id\"");
            }
            o["$ref"] = it->second;
        }
    });
}

// True when the InputCoordinates `c` hold the same 7 values as `like`.
bool
same_coordinates(const Json &c, const Json &like)
{
    for (const char *f : k_coordinate_fields) {
        if (!c.contains(f) || !like.contains(f) || c.at(f) != like.at(f)) {
            return false;
        }
    }
    return true;
}

// The target block's own InputCoordinates, which a template must have.
const Json &
block_coordinates(const Json &block)
{
    if (!block.contains("Target") || !block.at("Target").is_object() ||
        !block.at("Target").contains("InputCoordinates")) {
        throw Nina_error("the target block has no target coordinates");
    }
    const Json &c = block.at("Target").at("InputCoordinates");
    for (const char *f : k_coordinate_fields) {
        if (!c.contains(f)) {
            throw Nina_error(std::string("the target's coordinates have "
                "no ") + f);
        }
    }
    return c;
}

// Checks the block's time instructions have their clock fields.
void
check_time_fields(const Json &block)
{
    each_object(block, [&](const Json &o) {
        if (has_type(o, "WaitForTime") || has_type(o, "TimeCondition")) {
            for (const char *f : k_time_fields) {
                if (!o.contains(f) || !o.at(f).is_number_integer()) {
                    throw Nina_error(std::string("a time instruction has "
                        "no whole number ") + f);
                }
            }
        }
    });
}

// The TakeExposure objects of the imaging part.
std::vector<const Json *>
exposures_in(const Json &imaging)
{
    std::vector<const Json *> found;
    each_object(imaging, [&](const Json &o) {
        if (has_type(o, "TakeExposure")) {
            found.push_back(&o);
        }
    });
    return found;
}

// Reads a whole number field.
int
int_field(const Json &o, const char *key)
{
    if (!o.contains(key) || !o.at(key).is_number()) {
        throw Nina_error(std::string("a field ") + key + " is missing");
    }
    return o.at(key).get<int>();
}

// Reads a number field.
double
number_field(const Json &o, const char *key)
{
    if (!o.contains(key) || !o.at(key).is_number()) {
        throw Nina_error(std::string("a field ") + key + " is missing");
    }
    return o.at(key).get<double>();
}

// The clock time of a time instruction, its offset in minutes added.
Clock_time
clock_of(const Json &o)
{
    long s = 3600L * int_field(o, "Hours") + 60L * int_field(o, "Minutes") +
        int_field(o, "Seconds") + 60L * int_field(o, "MinutesOffset");
    s = ((s % 86400) + 86400) % 86400;
    Clock_time t;
    t.hours = static_cast<int>(s / 3600);
    t.minutes = static_cast<int>(s / 60 % 60);
    t.seconds = static_cast<int>(s % 60);
    return t;
}

// Writes a clock time into a time instruction.
void
set_clock(Json &o, const Clock_time &t)
{
    o["Hours"] = t.hours;
    o["Minutes"] = t.minutes;
    o["MinutesOffset"] = 0;
    o["Seconds"] = t.seconds;
}

// True for a clock time with every field in range.
bool
valid_clock(const Clock_time &t)
{
    return t.hours >= 0 && t.hours <= 23 && t.minutes >= 0 &&
        t.minutes <= 59 && t.seconds >= 0 && t.seconds <= 59;
}

// "hh:mm:ss".
std::string
clock_text(const Clock_time &t)
{
    char text[16];
    std::snprintf(text, sizeof text, "%02d:%02d:%02d", t.hours, t.minutes,
        t.seconds);
    return text;
}

// The exposure a block gets: rounded down to a whole second, and never
// longer than `longest`.
double
exposure_for(double asked, double longest)
{
    return std::min(std::floor(asked), longest);
}

// Compares 2 trees field by field and in order, recording problems. An
// "$id" of `got` is matched to the "$id" of `want` in the same place, and
// a "$ref" of `got` must name the object matched to the one `want`'s
// names. `skip(parent, key)`, given an object of `want`, says a field may
// differ.
struct Comparer {
    std::map<std::string, std::string> ids;     // got's to want's
    // Shared objects (is_shared): the first of each class in `got`, and
    // the class of each in `want`. One of `want` may be a "$ref" to the
    // first of its class in `got`, and a reference to one must be.
    std::map<std::string, std::string> got_first;
    std::map<std::string, std::string> want_shared;
    std::vector<std::string> problems;
    std::size_t dropped = 0;

    // Records a problem, up to the limit.
    void
    add(const std::string &problem)
    {
        if (problems.size() < k_most_problems) {
            problems.push_back(problem);
        } else {
            ++dropped;
        }
    }

    // Compares `got` with `want` at `path`.
    template <typename Skip>
    void
    run(const Json &got, const Json &want, const std::string &path,
        const Skip &skip)
    {
        if (want.is_object()) {
            if (!got.is_object()) {
                add(path + " is not an object as in the template");
                return;
            }
            const auto shared_type = [&]() -> std::string {
                if (is_shared(want) && want.contains("$id")) {
                    return want.at("$type").get<std::string>();
                }
                if (want.contains("$ref") && want.at("$ref").is_string()) {
                    const auto it =
                        want_shared.find(want.at("$ref").get<std::string>());
                    return it != want_shared.end() ? it->second : "";
                }
                return "";
            }();
            if (!shared_type.empty() && got.size() == 1 &&
                got.contains("$ref")) {
                const auto f = got_first.find(shared_type);
                if (f == got_first.end() || got.at("$ref") != f->second) {
                    add(path + ": a time source refers elsewhere than to "
                        "the file's first of its kind");
                }
                return;
            }
            if (!shared_type.empty() && want.contains("$ref")) {
                add(path + ": a reference to a time source is not a "
                    "reference to the file's first of its kind");
                return;
            }
            std::vector<std::string> got_keys;
            std::vector<std::string> want_keys;
            for (const auto &item : got.items()) {
                got_keys.push_back(item.key());
            }
            for (const auto &item : want.items()) {
                want_keys.push_back(item.key());
            }
            if (got_keys != want_keys) {
                add(path + ": its fields or their order are not the "
                    "template's");
                return;
            }
            if (want.contains("$id") && got.at("$id").is_string() &&
                want.at("$id").is_string()) {
                ids[got.at("$id").get<std::string>()] =
                    want.at("$id").get<std::string>();
            }
            if (want.contains("$ref")) {
                const auto it = got.at("$ref").is_string() ?
                    ids.find(got.at("$ref").get<std::string>()) : ids.end();
                if (it == ids.end() || want.at("$ref") != it->second) {
                    add(path + ": a reference points elsewhere than the "
                        "template's");
                }
                return;
            }
            for (const auto &item : want.items()) {
                if (item.key() == "$id" || skip(want, item.key())) {
                    continue;
                }
                const std::string name = want.contains("Name") &&
                    want.at("Name").is_string() ?
                    "/" + want.at("Name").get<std::string>() : "";
                run(got.at(item.key()), item.value(),
                    path + name + "/" + item.key(), skip);
            }
        } else if (want.is_array()) {
            if (!got.is_array() || got.size() != want.size()) {
                add(path + ": not the template's number of entries");
                return;
            }
            for (std::size_t i = 0; i < want.size(); ++i) {
                run(got[i], want[i], path + "[" + std::to_string(i) + "]",
                    skip);
            }
        } else if (got != want) {
            add(path + " is " + got.dump() + " where the template has " +
                want.dump());
        }
    }
};

// The template's target block, the closure part removed when `closure` is
// false: what a block of the sequence is compared with.
Json
expected_block(const Json &template_block, bool closure)
{
    Json block = template_block;
    if (!closure) {
        const std::size_t imaging = imaging_part(block);
        Json &parts = values_of(block, "Items", "the target block");
        parts.erase(parts.begin() +
            static_cast<std::ptrdiff_t>(imaging) + 1, parts.end());
    }
    return block;
}

// read_nina_template, but for turning the JSON library's errors into
// Nina_error.
Nina_template
read_template(const std::string &text)
{
    const Json root = parse_text(text);
    const Json &area = target_area(root);
    const Json &items = values_of(area, "Items", "the target area");
    if (items.size() != 1 || !has_type(items[0], "DeepSkyObjectContainer")) {
        throw Nina_error("the target area must hold 1 target block and "
            "nothing else; it holds " + std::to_string(items.size()) +
            " items");
    }
    const Json &block = items[0];
    const std::vector<std::string> refs = reference_problems(root);
    if (!refs.empty()) {
        throw Nina_error("the template's references are broken: " +
            refs.front());
    }
    const std::size_t imaging = imaging_part(block);
    const Json &parts = values_of(block, "Items", "the target block");
    if (count_typed(block, "TimeCondition") != 1) {
        throw Nina_error("the target block must hold 1 \"Loop until "
            "time\"; it holds " +
            std::to_string(count_typed(block, "TimeCondition")));
    }
    std::size_t waits_before = 0;
    for (std::size_t i = 0; i < imaging; ++i) {
        waits_before += count_typed(parts[i], "WaitForTime");
    }
    if (waits_before != 1 || count_typed(block, "WaitForTime") != 1) {
        throw Nina_error("the target block must hold 1 \"Wait for time\", "
            "in a part before its imaging part; it holds " +
            std::to_string(count_typed(block, "WaitForTime")) + ", " +
            std::to_string(waits_before) + " of them before it");
    }
    check_time_fields(block);
    block_coordinates(block);
    const std::vector<const Json *> exposures =
        exposures_in(parts[imaging]);
    if (exposures.empty()) {
        throw Nina_error("the imaging part takes no exposure");
    }
    // References: from the block only to itself and its parent, into it
    // from nowhere outside, and into the closure part only from itself.
    // A shared object (is_shared) may be referred to from anywhere.
    const std::set<std::string> inside = ids_in(block);
    const std::map<std::string, std::string> shared = shared_ids(root);
    const std::string area_id = area.value("$id", std::string());
    each_object(block, [&](const Json &o) {
        if (o.contains("$ref") &&
            inside.count(o.at("$ref").get<std::string>()) == 0 &&
            shared.count(o.at("$ref").get<std::string>()) == 0 &&
            !(&o == &block.at("Parent") && o.at("$ref") == area_id)) {
            throw Nina_error("the target block refers to something "
                "outside it");
        }
    });
    bool into = false;
    std::function<void(const Json &)> outside = [&](const Json &j) {
        if (&j == &block) {
            return;
        }
        if (j.is_object()) {
            if (j.contains("$ref") &&
                inside.count(j.at("$ref").get<std::string>()) > 0 &&
                shared.count(j.at("$ref").get<std::string>()) == 0) {
                into = true;
            }
            for (const auto &item : j.items()) {
                outside(item.value());
            }
        } else if (j.is_array()) {
            for (const auto &item : j) {
                outside(item);
            }
        }
    };
    outside(root);
    if (into) {
        throw Nina_error("something outside the target block refers into "
            "it");
    }
    std::set<std::string> closure_ids;
    for (std::size_t i = imaging + 1; i < parts.size(); ++i) {
        const std::set<std::string> some = ids_in(parts[i]);
        closure_ids.insert(some.begin(), some.end());
    }
    for (std::size_t i = 0; i <= imaging; ++i) {
        each_object(parts[i], [&](const Json &o) {
            if (o.contains("$ref") &&
                closure_ids.count(o.at("$ref").get<std::string>()) > 0 &&
                shared.count(o.at("$ref").get<std::string>()) == 0) {
                throw Nina_error("a part before the closure refers into "
                    "it, so the closure cannot be left out");
            }
        });
    }
    Nina_template t;
    t.text = text;
    t.target_name = block.contains("Target") ?
        block.at("Target").value("TargetName", std::string()) : "";
    for (const Json *e : exposures) {
        t.exposure_s = std::max(t.exposure_s, number_field(*e,
            "ExposureTime"));
    }
    if (!(t.exposure_s >= 1.0)) {
        throw Nina_error("the template's exposure is under 1 second");
    }
    t.preparation_parts = static_cast<int>(imaging);
    t.closure_parts = static_cast<int>(parts.size() - imaging - 1);
    return t;
}

// read_nina_sequence, but for turning the JSON library's errors into
// Nina_error.
std::vector<Read_block> read_sequence(const std::string &text);

}  // namespace

// Reads and checks a template sequence.
Nina_template
read_nina_template(const std::string &text)
{
    try {
        return read_template(text);
    } catch (const nlohmann::json::exception &e) {
        throw Nina_error(std::string("the template is not as expected: ") +
            e.what());
    }
}

// N.I.N.A.'s fields for a place.
Nina_coordinates
nina_coordinates(double ra_deg, double dec_deg)
{
    if (!(ra_deg >= 0.0 && ra_deg < 360.0) ||
        !(dec_deg >= -90.0 && dec_deg <= 90.0)) {
        throw Nina_error("a place outside 0 to 360 degrees of RA or -90 to "
            "90 of Dec");
    }
    Nina_coordinates c;
    long long ms = std::llround(ra_deg / 15.0 * 3600.0 * 1000.0);
    ms %= 86400000LL;
    c.ra_hours = static_cast<int>(ms / 3600000LL);
    c.ra_minutes = static_cast<int>(ms / 60000LL % 60LL);
    c.ra_seconds = static_cast<double>(ms % 60000LL) / 1000.0;
    const long long cs = std::llround(std::fabs(dec_deg) * 3600.0 * 100.0);
    c.negative_dec = dec_deg < 0.0 && cs > 0;
    // N.I.N.A. writes the degrees with their sign (the whole part of the
    // declination) and the flag beside them, and on reading works out
    // "degrees - minutes/60 - seconds/3600" when the flag is set
    // (InputCoordinates.cs): degrees written without the sign put a
    // southern target north of its place by twice its minutes and seconds.
    c.dec_degrees = static_cast<int>(cs / 360000LL) *
        (c.negative_dec ? -1 : 1);
    c.dec_minutes = static_cast<int>(cs / 6000LL % 60LL);
    c.dec_seconds = static_cast<double>(cs % 6000LL) / 100.0;
    return c;
}

namespace {

// write_nina_sequence; the JSON library's errors pass through.
std::string
write_sequence(const Nina_template &tmpl, const std::string &root_name,
    const std::vector<Sequence_block> &blocks)
{
    if (blocks.empty()) {
        throw Nina_error("a sequence needs at least 1 target");
    }
    for (const Sequence_block &b : blocks) {
        if (b.name.empty() || !valid_clock(b.start) || !valid_clock(b.end) ||
            !(exposure_for(b.exposure_s, tmpl.exposure_s) >= 1.0) ||
            b.count < 1) {
            throw Nina_error("target '" + b.name + "' needs a name, clock "
                "times in range, an exposure of 1 second or more and a "
                "count of 1 or more");
        }
        nina_coordinates(b.ra_deg, b.dec_deg);
    }
    Json root = parse_text(tmpl.text);
    Json &area = target_area(root);
    Json &items = values_of(area, "Items", "the target area");
    const Json model = items.at(0);
    const Json model_coordinates = block_coordinates(model);
    const std::size_t imaging = imaging_part(model);
    long next = largest_id(root) + 1;
    Json made = Json::array();
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const Sequence_block &b = blocks[i];
        Json block = model;
        // Its own ids, and its references to them.
        std::map<std::string, std::string> to;
        each_object(block, [&](Json &o) {
            if (o.contains("$id")) {
                const std::string now = std::to_string(next++);
                to[o.at("$id").get<std::string>()] = now;
                o["$id"] = now;
            }
        });
        each_object(block, [&](Json &o) {
            if (o.contains("$ref")) {
                const auto it = to.find(o.at("$ref").get<std::string>());
                if (it != to.end()) {
                    o["$ref"] = it->second;
                }
            }
        });
        block["Name"] = b.name;
        block["Target"]["TargetName"] = b.name;
        const Nina_coordinates c = nina_coordinates(b.ra_deg, b.dec_deg);
        each_object(block, [&](Json &o) {
            if (has_type(o, "InputCoordinates") &&
                same_coordinates(o, model_coordinates)) {
                o["RAHours"] = c.ra_hours;
                o["RAMinutes"] = c.ra_minutes;
                o["RASeconds"] = c.ra_seconds;
                o["NegativeDec"] = c.negative_dec;
                o["DecDegrees"] = c.dec_degrees;
                o["DecMinutes"] = c.dec_minutes;
                o["DecSeconds"] = c.dec_seconds;
            } else if (has_type(o, "WaitForTime")) {
                set_clock(o, b.start);
            } else if (has_type(o, "TimeCondition")) {
                set_clock(o, b.end);
            }
        });
        Json &parts = values_of(block, "Items", "the target block");
        each_object(parts[imaging], [&](Json &o) {
            if (has_type(o, "TakeExposure")) {
                o["ExposureTime"] = exposure_for(b.exposure_s,
                    number_field(o, "ExposureTime"));
                o["ExposureCount"] = b.count;
            }
        });
        if (block.contains("ExposureInfoList") &&
            block.at("ExposureInfoList").is_object() &&
            block.at("ExposureInfoList").contains("$values")) {
            block["ExposureInfoList"]["$values"] = Json::array();
        }
        if (i + 1 < blocks.size()) {
            parts.erase(parts.begin() +
                static_cast<std::ptrdiff_t>(imaging) + 1, parts.end());
        }
        made.push_back(std::move(block));
    }
    items = std::move(made);
    root["Name"] = root_name;
    share_once(root, shared_ids(model));
    renumber(root);
    std::string text;
    for (const char ch : root.dump(2)) {
        if (ch == '\n') {
            text += '\r';
        }
        text += ch;
    }
    const std::vector<std::string> problems =
        check_nina_sequence(tmpl, text, blocks);
    if (!problems.empty()) {
        std::string all = "the sequence fails its checks:";
        for (const std::string &p : problems) {
            all += "\n  " + p;
        }
        throw Nina_error(all);
    }
    return text;
}

}  // namespace

// The night's sequence from the template.
std::string
write_nina_sequence(const Nina_template &tmpl, const std::string &root_name,
    const std::vector<Sequence_block> &blocks)
{
    try {
        return write_sequence(tmpl, root_name, blocks);
    } catch (const nlohmann::json::exception &e) {
        throw Nina_error(std::string("the template is not as expected: ") +
            e.what());
    }
}

// The target blocks of a sequence.
std::vector<Read_block>
read_nina_sequence(const std::string &text)
{
    try {
        return read_sequence(text);
    } catch (const nlohmann::json::exception &e) {
        throw Nina_error(std::string("the sequence is not as expected: ") +
            e.what());
    }
}

namespace {

// The target blocks of a sequence; the JSON library's errors pass through.
std::vector<Read_block>
read_sequence(const std::string &text)
{
    const Json root = parse_text(text);
    const Json &area = target_area(root);
    std::vector<Read_block> out;
    for (const Json &block : values_of(area, "Items", "the target area")) {
        if (!has_type(block, "DeepSkyObjectContainer")) {
            throw Nina_error("the target area holds something other than "
                "target blocks");
        }
        Read_block r;
        r.block.name = block.at("Target").value("TargetName", std::string());
        const Json &c = block_coordinates(block);
        r.block.ra_deg = 15.0 * (int_field(c, "RAHours") +
            int_field(c, "RAMinutes") / 60.0 +
            number_field(c, "RASeconds") / 3600.0);
        r.block.dec_deg = (c.value("NegativeDec", false) ? -1.0 : 1.0) *
            (std::abs(int_field(c, "DecDegrees")) +
            int_field(c, "DecMinutes") / 60.0 +
            number_field(c, "DecSeconds") / 3600.0);
        const std::size_t imaging = imaging_part(block);
        const Json &parts = values_of(block, "Items", "a target block");
        bool start = false;
        bool end = false;
        each_object(block, [&](const Json &o) {
            if (has_type(o, "WaitForTime") && !start) {
                r.block.start = clock_of(o);
                start = true;
            } else if (has_type(o, "TimeCondition") && !end) {
                r.block.end = clock_of(o);
                end = true;
            }
        });
        const std::vector<const Json *> exposures =
            exposures_in(parts[imaging]);
        if (!start || !end || exposures.empty()) {
            throw Nina_error("target block '" + r.block.name + "' lacks a "
                "time window or an exposure");
        }
        r.block.exposure_s = number_field(*exposures.front(),
            "ExposureTime");
        r.block.count = int_field(*exposures.front(), "ExposureCount");
        r.closure = parts.size() > imaging + 1;
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace

namespace {

// check_nina_sequence; the JSON library's errors pass through.
std::vector<std::string>
check_sequence(const Nina_template &tmpl, const std::string &text,
    const std::vector<Sequence_block> &blocks)
{
    std::vector<std::string> problems;
    Json got;
    try {
        got = parse_text(text);
    } catch (const Nina_error &e) {
        return {e.what()};
    }
    for (const std::string &p : reference_problems(got)) {
        problems.push_back(p);
    }
    const Json want = parse_text(tmpl.text);
    const Json *got_area = nullptr;
    try {
        got_area = &target_area(got);
        values_of(*got_area, "Items", "the target area");
    } catch (const Nina_error &e) {
        problems.push_back(e.what());
        return problems;
    }
    const Json &want_area = target_area(want);
    // Outside the target blocks: the template's, but for the root's name.
    // N.I.N.A. holds 1 object of each class of time source, so the file
    // may hold each once.
    std::map<std::string, int> shared_count;
    each_object(got, [&](const Json &o) {
        if (is_shared(o) && o.contains("$id")) {
            ++shared_count[o.at("$type").get<std::string>()];
        }
    });
    for (const auto &c : shared_count) {
        if (c.second > 1) {
            problems.push_back(std::to_string(c.second) + " time sources of "
                "1 kind, where N.I.N.A. reads only the first and the rest "
                "must refer to it");
        }
    }
    Comparer compare;
    compare.got_first = first_shared(got);
    compare.want_shared = shared_ids(want);
    compare.run(got, want, "", [&](const Json &parent,
        const std::string &key) {
        return (&parent == &want && key == "Name") ||
            (&parent == &want_area && key == "Items");
    });
    // A block's references may name objects of its own or outside the
    // target area, never of another block: each block is matched afresh.
    const std::map<std::string, std::string> outside_ids = compare.ids;
    const Json &got_blocks = got_area->at("Items").at("$values");
    if (got_blocks.size() != blocks.size()) {
        compare.add("the target area holds " +
            std::to_string(got_blocks.size()) + " blocks where " +
            std::to_string(blocks.size()) + " were asked for");
    }
    const Json &model = want_area.at("Items").at("$values").at(0);
    const Json &model_coordinates = block_coordinates(model);
    const std::size_t n = std::min(got_blocks.size(), blocks.size());
    for (std::size_t i = 0; i < n; ++i) {
        const Json expect = expected_block(model, i + 1 == blocks.size());
        // The fields a block may change, as objects of `expect`.
        std::set<const Json *> coordinates;
        std::set<const Json *> times;
        std::set<const Json *> exposures;
        each_object(expect, [&](const Json &o) {
            if (has_type(o, "InputCoordinates") &&
                same_coordinates(o, model_coordinates)) {
                coordinates.insert(&o);
            } else if (has_type(o, "WaitForTime") ||
                has_type(o, "TimeCondition")) {
                times.insert(&o);
            }
        });
        const Json &expect_parts = values_of(expect, "Items", "the block");
        each_object(expect_parts.at(imaging_part(expect)),
            [&](const Json &o) {
                if (has_type(o, "TakeExposure")) {
                    exposures.insert(&o);
                }
            });
        const Json *target = &expect.at("Target");
        const Json *tally = expect.contains("ExposureInfoList") ?
            &expect.at("ExposureInfoList") : nullptr;
        const std::string where = "block " + std::to_string(i + 1);
        compare.ids = outside_ids;
        compare.run(got_blocks[i], expect, where, [&](const Json &parent,
            const std::string &key) {
            if (&parent == &expect) {
                return key == "Name";
            }
            if (&parent == target) {
                return key == "TargetName";
            }
            if (&parent == tally) {
                return key == "$values";
            }
            if (coordinates.count(&parent) > 0) {
                return std::find(std::begin(k_coordinate_fields),
                    std::end(k_coordinate_fields), key) !=
                    std::end(k_coordinate_fields);
            }
            if (times.count(&parent) > 0) {
                return std::find(std::begin(k_time_fields),
                    std::end(k_time_fields), key) != std::end(k_time_fields);
            }
            if (exposures.count(&parent) > 0) {
                return key == "ExposureTime" || key == "ExposureCount";
            }
            return false;
        });
        const Json &gb = got_blocks[i];
        if (gb.contains("ExposureInfoList") &&
            gb.at("ExposureInfoList").is_object() &&
            gb.at("ExposureInfoList").contains("$values") &&
            !gb.at("ExposureInfoList").at("$values").empty()) {
            compare.add(where + " keeps the template's tally of exposures "
                "taken");
        }
        // Every copy of the place, every clock time and every exposure in
        // the block holds what was asked for.
        try {
            const Nina_coordinates c =
                nina_coordinates(blocks[i].ra_deg, blocks[i].dec_deg);
            const Json *gn = gb.is_object() && gb.contains("Name") ?
                &gb.at("Name") : nullptr;
            if (gn == nullptr || *gn != blocks[i].name ||
                gb.at("Target").value("TargetName", std::string()) !=
                blocks[i].name) {
                compare.add(where + " is not named " + blocks[i].name);
            }
            std::size_t places = 0;
            std::size_t starts = 0;
            std::size_t ends = 0;
            each_object(gb, [&](const Json &o) {
                if (has_type(o, "InputCoordinates") &&
                    o.value("RAHours", -1) == c.ra_hours &&
                    o.value("RAMinutes", -1) == c.ra_minutes &&
                    std::fabs(o.value("RASeconds", -1.0) - c.ra_seconds) <
                    5e-4 && o.value("NegativeDec", !c.negative_dec) ==
                    c.negative_dec && o.value("DecDegrees", -1) ==
                    c.dec_degrees && o.value("DecMinutes", -1) ==
                    c.dec_minutes && std::fabs(o.value("DecSeconds", -1.0) -
                    c.dec_seconds) < 5e-3) {
                    ++places;
                } else if (has_type(o, "WaitForTime")) {
                    const Clock_time t = clock_of(o);
                    starts += clock_text(t) == clock_text(blocks[i].start) &&
                        o.value("MinutesOffset", -1) == 0 ? 1 : 0;
                } else if (has_type(o, "TimeCondition")) {
                    const Clock_time t = clock_of(o);
                    ends += clock_text(t) == clock_text(blocks[i].end) &&
                        o.value("MinutesOffset", -1) == 0 ? 1 : 0;
                }
            });
            if (places != coordinates.size()) {
                compare.add(where + ": " + std::to_string(places) + " of " +
                    std::to_string(coordinates.size()) + " copies of the "
                    "place hold the place asked for");
            }
            if (starts != 1 || ends != 1) {
                compare.add(where + " does not wait for " +
                    clock_text(blocks[i].start) + " and loop until " +
                    clock_text(blocks[i].end));
            }
            const std::size_t imaging = imaging_part(gb);
            const Json &got_parts = values_of(gb, "Items", "a block");
            const std::vector<const Json *> want_exposures =
                exposures_in(expect_parts.at(imaging_part(expect)));
            const std::vector<const Json *> got_exposures =
                exposures_in(got_parts.at(imaging));
            for (std::size_t k = 0; k < got_exposures.size() &&
                k < want_exposures.size(); ++k) {
                const double asked = exposure_for(blocks[i].exposure_s,
                    number_field(*want_exposures[k], "ExposureTime"));
                if (number_field(*got_exposures[k], "ExposureTime") !=
                    asked || int_field(*got_exposures[k],
                    "ExposureCount") != blocks[i].count) {
                    compare.add(where + " does not take " +
                        std::to_string(blocks[i].count) + " exposures of " +
                        std::to_string(static_cast<long>(asked)) + " s");
                }
            }
            const bool closure = got_parts.size() > imaging + 1;
            if (closure != (i + 1 == blocks.size())) {
                compare.add(where + (closure ? " keeps the closure part, "
                    "which only the last block may" : " lacks the closure "
                    "part, which the last block must keep"));
            }
        } catch (const std::exception &e) {
            compare.add(where + ": " + e.what());
        }
    }
    for (const std::string &p : compare.problems) {
        problems.push_back(p);
    }
    if (compare.dropped > 0) {
        problems.push_back("and " + std::to_string(compare.dropped) +
            " more");
    }
    return problems;
}

}  // namespace

// What is wrong with a sequence written from the template.
std::vector<std::string>
check_nina_sequence(const Nina_template &tmpl, const std::string &text,
    const std::vector<Sequence_block> &blocks)
{
    try {
        return check_sequence(tmpl, text, blocks);
    } catch (const nlohmann::json::exception &e) {
        return {std::string("the sequence is not as expected: ") + e.what()};
    }
}

}  // namespace objectica
