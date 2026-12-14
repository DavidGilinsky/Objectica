// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/selection.cpp
// Purpose:       Implementation of the calibration store, suggestions and
//                resolution.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "selection.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "json.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// The master kind as the store writes it: "dark", "flat" or "bias"; "unknown"
// for any other type.
const char *
kind_text(Frame_type kind)
{
    switch (kind) {
    case Frame_type::MasterDark:
        return "dark";
    case Frame_type::MasterFlat:
        return "flat";
    case Frame_type::MasterBias:
        return "bias";
    default:
        return "unknown";
    }
}

// The master kind of the store's word for it. Throws std::runtime_error for a
// word other than dark, flat or bias.
Frame_type
kind_from_text(const std::string &text)
{
    if (text == "dark") {
        return Frame_type::MasterDark;
    }
    if (text == "flat") {
        return Frame_type::MasterFlat;
    }
    if (text == "bias") {
        return Frame_type::MasterBias;
    }
    throw std::runtime_error("master kind '" + text +
        "' must be dark, flat or bias");
}

// Sets obj[key] to the number when there is one; otherwise leaves the key out.
void
put(Json &obj, const char *key, const std::optional<double> &v)
{
    if (v) {
        obj[key] = *v;
    }
}

// Sets obj[key] to the text when there is one; otherwise leaves the key out.
void
put(Json &obj, const char *key, const std::optional<std::string> &v)
{
    if (v) {
        obj[key] = *v;
    }
}

// The number under `key`; nothing when the key is absent or not a number.
std::optional<double>
get_number(const Json &obj, const char *key)
{
    if (obj.contains(key) && obj.at(key).is_number()) {
        return obj.at(key).get<double>();
    }
    return std::nullopt;
}

// The text under `key`; nothing when the key is absent or not a string.
std::optional<std::string>
get_text(const Json &obj, const char *key)
{
    if (obj.contains(key) && obj.at(key).is_string()) {
        return obj.at(key).get<std::string>();
    }
    return std::nullopt;
}

// A sequence key as a JSON object, 1 entry per member.
Json
key_json(const Sequence_key &k)
{
    return Json{{"rig", k.rig}, {"night", k.night}, {"field", k.field},
        {"filter", k.filter}, {"width", k.width}, {"height", k.height},
        {"exposure_s", k.exposure_s}, {"gain", k.gain},
        {"offset", k.offset}, {"binning", k.binning}};
}

// Reads a sequence key written by key_json. Every entry is required; a missing
// or mistyped one throws a JSON exception.
Sequence_key
key_from_json(const Json &j)
{
    Sequence_key k;
    k.rig = j.at("rig").get<std::string>();
    k.night = j.at("night").get<std::string>();
    k.field = j.at("field").get<std::string>();
    k.filter = j.at("filter").get<std::string>();
    k.width = j.at("width").get<long>();
    k.height = j.at("height").get<long>();
    k.exposure_s = j.at("exposure_s").get<double>();
    k.gain = j.at("gain").get<double>();
    k.offset = j.at("offset").get<double>();
    k.binning = j.at("binning").get<double>();
    return k;
}

// The number as short text (printf's %g).
std::string
num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// The instant a sequence is taken to be at, for "days from": its first
// frame's time, if any frame has one.
std::optional<Utc_time>
sequence_time(const Sequence &sequence)
{
    for (const Sequence_frame &f : sequence.frames) {
        if (f.timing.mid_exposure) {
            return f.timing.mid_exposure;
        }
        if (f.meta.date_obs) {
            return f.meta.date_obs;
        }
    }
    return std::nullopt;
}

// Compares a fact the sequence has with the master's. Returns false when
// both state it and they differ by more than `tolerance`. Otherwise adds a
// reason; an unstated fact adds `unverified_cost` to the score.
bool
must_agree(const char *name, double wanted, const std::optional<double> &has,
    double tolerance, double unverified_cost, Suggestion &s)
{
    if (!has) {
        s.reasons.push_back(std::string(name) +
            " is not stated in the master, so it is unverified");
        s.score += unverified_cost;
        return true;
    }
    if (std::fabs(*has - wanted) > tolerance) {
        return false;
    }
    s.reasons.push_back(std::string(name) + " " + num(*has) + " matches");
    return true;
}

// Follows one kind's default: "match", "none", or a path.
void
apply_default(const char *kind_name, Frame_type kind,
    const std::string &setting, const Sequence &sequence,
    const Calibration_store &store, std::string &chosen,
    std::vector<std::string> &notes)
{
    if (setting.empty()) {
        return;
    }
    if (setting == "none") {
        notes.push_back(std::string(kind_name) +
            ": the rig's default is to use none");
        return;
    }
    if (setting == "match") {
        const std::vector<Suggestion> found =
            suggest(kind, sequence, store);
        if (found.empty()) {
            notes.push_back(std::string(kind_name) + ": the rig's default "
                "is the best match, but no registered master fits");
            return;
        }
        chosen = found.front().master->path;
        std::string why = std::string(kind_name) +
            ": best match by the rig's default";
        for (const std::string &r : found.front().reasons) {
            why += "; " + r;
        }
        notes.push_back(why);
        return;
    }
    chosen = setting;
    notes.push_back(std::string(kind_name) + ": the rig's default master");
}

}  // namespace

// Builds a master's record from its path, size and what its header states
// through the dialect table.
Master_record
describe_master(const std::string &path, const Header &header, long width,
    long height, const Dialect_table &table)
{
    const Frame_meta meta = resolve_frame_meta(header, table);
    Master_record r;
    r.path = path;
    r.kind = meta.frame_type;
    r.width = width;
    r.height = height;
    r.gain = meta.gain;
    r.offset = meta.offset;
    r.binning = meta.binning;
    r.exposure_s = meta.exposure_s;
    r.temp_c = meta.ccd_temp_c;
    r.filter = meta.filter;
    r.instrument = meta.instrument;
    r.taken = meta.date_obs;
    return r;
}

// Adds the record, or puts it in place of one with the same path.
void
Calibration_store::add_master(const Master_record &record)
{
    for (Master_record &m : masters) {
        if (m.path == record.path) {
            m = record;
            return;
        }
    }
    masters.push_back(record);
}

// Removes the master of this path. True when there was one.
bool
Calibration_store::remove_master(const std::string &path)
{
    const auto it = std::remove_if(masters.begin(), masters.end(),
        [&](const Master_record &m) { return m.path == path; });
    const bool found = it != masters.end();
    masters.erase(it, masters.end());
    return found;
}

// The master of this path, or null.
const Master_record *
Calibration_store::find_master(const std::string &path) const
{
    for (const Master_record &m : masters) {
        if (m.path == path) {
            return &m;
        }
    }
    return nullptr;
}

// Adds the selection, or puts it in place of one with the same key.
void
Calibration_store::set_selection(const Selection &selection)
{
    for (Selection &s : selections) {
        if (s.key == selection.key) {
            s = selection;
            return;
        }
    }
    selections.push_back(selection);
}

// The selection for this key, or null.
const Selection *
Calibration_store::find_selection(const Sequence_key &key) const
{
    for (const Selection &s : selections) {
        if (s.key == key) {
            return &s;
        }
    }
    return nullptr;
}

// Reads a store from JSON text; each of its 3 sections is optional. Throws
// std::runtime_error for text that is not JSON, a missing or mistyped entry,
// an unknown master kind or a bad `unselected` value.
Calibration_store
parse_calibration_store(const std::string &json_text)
{
    Json root;
    try {
        root = Json::parse(json_text);
    } catch (const Json::parse_error &e) {
        throw std::runtime_error(std::string("calibration store: ") +
            e.what());
    }
    Calibration_store store;
    try {
        if (root.contains("masters")) {
            for (const Json &j : root.at("masters")) {
                Master_record m;
                m.path = j.at("path").get<std::string>();
                m.kind = kind_from_text(j.at("kind").get<std::string>());
                m.width = j.at("width").get<long>();
                m.height = j.at("height").get<long>();
                m.gain = get_number(j, "gain");
                m.offset = get_number(j, "offset");
                m.binning = get_number(j, "binning");
                m.exposure_s = get_number(j, "exposure_s");
                m.temp_c = get_number(j, "temp_c");
                m.filter = get_text(j, "filter");
                m.instrument = get_text(j, "instrument");
                if (const auto t = get_text(j, "taken")) {
                    m.taken = parse_utc(*t);
                }
                store.masters.push_back(m);
            }
        }
        if (root.contains("rig_defaults")) {
            const Json &defaults = root.at("rig_defaults");
            for (auto it = defaults.begin(); it != defaults.end(); ++it) {
                Rig_default d;
                d.dark = it.value().value("dark", "");
                d.flat = it.value().value("flat", "");
                d.bias = it.value().value("bias", "");
                const std::string unselected =
                    it.value().value("unselected", "hold");
                if (unselected != "hold" && unselected != "uncalibrated") {
                    throw std::runtime_error("rig '" + it.key() +
                        "': unselected must be hold or uncalibrated");
                }
                d.process_uncalibrated = unselected == "uncalibrated";
                store.rig_defaults[it.key()] = d;
            }
        }
        if (root.contains("selections")) {
            for (const Json &j : root.at("selections")) {
                Selection s;
                s.key = key_from_json(j.at("sequence"));
                s.dark = j.value("dark", "");
                s.flat = j.value("flat", "");
                s.bias = j.value("bias", "");
                s.chosen_by = j.value("chosen_by", "");
                s.chosen_at = j.value("chosen_at", "");
                s.note = j.value("note", "");
                store.selections.push_back(s);
            }
        }
    } catch (const Json::exception &e) {
        throw std::runtime_error(std::string("calibration store: ") +
            e.what());
    }
    return store;
}

// The store as indented JSON text ending in a newline. Facts a master does not
// state are left out; its date is written to the second.
std::string
format_calibration_store(const Calibration_store &store)
{
    Json root;
    root["_about"] = "Objectica calibration store: registered masters, "
        "defaults per rig, and the calibration chosen for each sequence. "
        "Written by objectica; edit with its commands.";
    root["masters"] = Json::array();
    for (const Master_record &m : store.masters) {
        Json j{{"path", m.path}, {"kind", kind_text(m.kind)},
            {"width", m.width}, {"height", m.height}};
        put(j, "gain", m.gain);
        put(j, "offset", m.offset);
        put(j, "binning", m.binning);
        put(j, "exposure_s", m.exposure_s);
        put(j, "temp_c", m.temp_c);
        put(j, "filter", m.filter);
        put(j, "instrument", m.instrument);
        if (m.taken) {
            j["taken"] = format_utc(*m.taken, 0);
        }
        root["masters"].push_back(j);
    }
    root["rig_defaults"] = Json::object();
    for (const auto &entry : store.rig_defaults) {
        const Rig_default &d = entry.second;
        root["rig_defaults"][entry.first] = Json{{"dark", d.dark},
            {"flat", d.flat}, {"bias", d.bias},
            {"unselected", d.process_uncalibrated ? "uncalibrated" :
            "hold"}};
    }
    root["selections"] = Json::array();
    for (const Selection &s : store.selections) {
        root["selections"].push_back(Json{{"sequence", key_json(s.key)},
            {"dark", s.dark}, {"flat", s.flat}, {"bias", s.bias},
            {"chosen_by", s.chosen_by}, {"chosen_at", s.chosen_at},
            {"note", s.note}});
    }
    return root.dump(2) + "\n";
}

// Reads the store at `path`; a file that does not exist gives an empty store.
// Throws std::runtime_error naming the path when the file exists but cannot be
// opened, or its text is refused.
Calibration_store
load_calibration_store(const std::string &path)
{
    std::ifstream in(path);
    if (!in) {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            return Calibration_store();
        }
        throw std::runtime_error(path + ": cannot open calibration store");
    }
    std::ostringstream text;
    text << in.rdbuf();
    try {
        return parse_calibration_store(text.str());
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(path + ": " + e.what());
    }
}

// Writes the store to `path` by way of `path`.tmp, creating the folder first.
// Throws std::runtime_error if the file cannot be written or moved into place.
void
save_calibration_store(const std::string &path,
    const Calibration_store &store)
{
    namespace fs = std::filesystem;
    const fs::path target(path);
    std::error_code ec;
    if (target.has_parent_path()) {
        fs::create_directories(target.parent_path(), ec);
    }
    // Written beside the target and moved into place, so a crash never
    // leaves half a file where the store was.
    const std::string temp = path + ".tmp";
    {
        std::ofstream out(temp, std::ios::trunc);
        out << format_calibration_store(store);
        if (!out) {
            throw std::runtime_error(temp + ": cannot write");
        }
    }
    fs::rename(temp, target, ec);
    if (ec) {
        throw std::runtime_error(path + ": " + ec.message());
    }
}

// Lists the registered masters of `kind` that fit the sequence, each with a
// score and its reasons, lowest score first and equal scores in order of path.
std::vector<Suggestion>
suggest(Frame_type kind, const Sequence &sequence,
    const Calibration_store &store)
{
    const Sequence_key &key = sequence.key;
    const std::optional<Utc_time> when = sequence_time(sequence);
    std::optional<double> seq_temp;
    for (const Sequence_frame &f : sequence.frames) {
        if (f.meta.ccd_temp_c) {
            seq_temp = f.meta.ccd_temp_c;
            break;
        }
    }

    std::vector<Suggestion> out;
    for (const Master_record &m : store.masters) {
        if (m.kind != kind || m.width != key.width ||
            m.height != key.height) {
            continue;
        }
        if (m.binning && std::fabs(*m.binning - key.binning) > 1e-6) {
            continue;
        }
        Suggestion s;
        s.master = &m;
        bool fits = true;
        if (kind == Frame_type::MasterDark ||
            kind == Frame_type::MasterBias) {
            // A sequence whose header gave no gain or offset cannot be
            // checked against the master's either.
            if (key.gain >= 0.0) {
                fits = fits && must_agree("gain", key.gain, m.gain, 1e-6,
                    5.0, s);
            }
            if (key.offset >= 0.0) {
                fits = fits && must_agree("offset", key.offset, m.offset,
                    1e-6, 5.0, s);
            }
        }
        if (kind == Frame_type::MasterDark) {
            fits = fits && must_agree("exposure", key.exposure_s,
                m.exposure_s, 0.5, 50.0, s);
            if (fits && seq_temp && m.temp_c) {
                const double dt = std::fabs(*seq_temp - *m.temp_c);
                s.score += dt * 5.0;
                s.reasons.push_back("sensor temperature " + num(*m.temp_c) +
                    " C against the sequence's " + num(*seq_temp) + " C");
            } else if (fits && seq_temp) {
                s.score += 10.0;
                s.reasons.push_back("sensor temperature is not stated in "
                    "the master, so it is unverified");
            }
        }
        if (kind == Frame_type::MasterFlat && key.filter != "-") {
            if (!m.filter) {
                s.score += 20.0;
                s.reasons.push_back("filter is not stated in the master, "
                    "so it is unverified");
            } else if (*m.filter != key.filter) {
                fits = false;
            } else {
                s.reasons.push_back("filter " + *m.filter + " matches");
            }
        }
        if (!fits) {
            continue;
        }
        if (when && m.taken) {
            const double days =
                seconds_between(*m.taken, *when) / 86400.0;
            // A flat goes stale with every change to the optical train, so
            // days count for more there than for a dark or a bias.
            s.score += std::fabs(days) *
                (kind == Frame_type::MasterFlat ? 1.0 : 0.02);
            char buf[80];
            std::snprintf(buf, sizeof buf, "taken %.0f days %s the sequence",
                std::fabs(days), days >= 0.0 ? "before" : "after");
            s.reasons.push_back(buf);
        } else {
            s.score += 30.0;
            s.reasons.push_back("the master's date is not known");
        }
        out.push_back(s);
    }
    std::stable_sort(out.begin(), out.end(),
        [](const Suggestion &a, const Suggestion &b) {
            if (a.score != b.score) {
                return a.score < b.score;
            }
            return a.master->path < b.master->path;
        });
    return out;
}

// Gives the sequence's own selection if the store has one, otherwise what the
// rig's defaults yield, otherwise uncalibrated or held as the rig says, with
// notes on how each master was arrived at.
Resolved_calibration
resolve_calibration(const Sequence &sequence, const Calibration_store &store)
{
    Resolved_calibration out;
    if (const Selection *s = store.find_selection(sequence.key)) {
        out.status = Resolved_calibration::Status::Selected;
        out.dark = s->dark;
        out.flat = s->flat;
        out.bias = s->bias;
        out.chosen_by = s->chosen_by.empty() ? "observer" : s->chosen_by;
        out.notes.push_back("selected for this sequence" +
            (s->chosen_at.empty() ? std::string() : " at " + s->chosen_at));
        if (!s->note.empty()) {
            out.notes.push_back("note: " + s->note);
        }
        return out;
    }
    const auto it = store.rig_defaults.find(sequence.key.rig);
    if (it != store.rig_defaults.end()) {
        const Rig_default &d = it->second;
        apply_default("dark", Frame_type::MasterDark, d.dark, sequence,
            store, out.dark, out.notes);
        apply_default("flat", Frame_type::MasterFlat, d.flat, sequence,
            store, out.flat, out.notes);
        apply_default("bias", Frame_type::MasterBias, d.bias, sequence,
            store, out.bias, out.notes);
        if (!out.dark.empty() || !out.flat.empty() || !out.bias.empty()) {
            out.status = Resolved_calibration::Status::RigDefault;
            out.chosen_by = "rig default";
            return out;
        }
        if (d.process_uncalibrated) {
            out.status = Resolved_calibration::Status::Uncalibrated;
            out.chosen_by = "rig default";
            out.notes.push_back("no master applies; the rig is set to "
                "process such sequences uncalibrated");
            return out;
        }
    }
    out.status = Resolved_calibration::Status::Held;
    out.notes.push_back("no selection and no rig default gives a master; "
        "held for a person");
    return out;
}

// The status in words for display: "selected", "rig default", "uncalibrated"
// or "held".
const char *
calibration_status_name(Resolved_calibration::Status status)
{
    switch (status) {
    case Resolved_calibration::Status::Selected:
        return "selected";
    case Resolved_calibration::Status::RigDefault:
        return "rig default";
    case Resolved_calibration::Status::Uncalibrated:
        return "uncalibrated";
    case Resolved_calibration::Status::Held:
        break;
    }
    return "held";
}

}  // namespace objectica
