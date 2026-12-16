// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/report_store.cpp
// Purpose:       Reports built from what a person accepted: made, checked,
//                written to files, and kept on record.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "report_store.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "fits_file.hpp"
#include "json.hpp"
#include "report.hpp"
#include "report_builder.hpp"
#include "review_store.hpp"
#include "sha256.hpp"
#include "submission_store.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// The decision in force about a track, as SQL.
const char *const k_track_decision =
    "(SELECT r.decision FROM review r WHERE r.track_id = t.id"
    " ORDER BY r.id DESC LIMIT 1)";

// The decision in force about a position, as SQL.
const char *const k_position_decision =
    "(SELECT r.decision FROM review r WHERE r.known_position_id = k.id"
    " ORDER BY r.id DESC LIMIT 1)";

// Writes a file whole, by a temporary name and a rename. Throws
// std::runtime_error when it cannot.
void
write_whole(const std::string &path, const std::string &text)
{
    const std::string temporary = path + ".part";
    {
        std::ofstream out(temporary, std::ios::binary);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out) {
            throw std::runtime_error("cannot write " + path);
        }
    }
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        throw std::runtime_error("cannot write " + path);
    }
}

// A file's text when it is still the file of that checksum; nothing when
// it is gone or changed.
std::optional<std::string>
text_if_unchanged(const std::string &path, const std::string &sha256)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::stringstream text;
    text << in.rdbuf();
    if (sha256_of(text.str()) != sha256) {
        return std::nullopt;
    }
    return text.str();
}

// A number for JSON: null when it is not finite.
Json
number_json(double value)
{
    return std::isfinite(value) ? Json(value) : Json(nullptr);
}

// What the checks found, as the JSON kept with the report.
Json
checks_json(const Checked_report &report, const Ades_values &values,
    long rejected_left_out)
{
    Json out;
    out["schema_checked"] = report.schema_checked;
    out["schema_errors"] = report.schema_errors;
    Json findings = Json::array();
    for (const Ades_finding &f : report.findings) {
        findings.push_back({{"error", f.error}, {"text", f.text}});
    }
    out["findings"] = std::move(findings);
    out["notes"] = report.chosen.notes;
    out["nights"] = report.chosen.nights;
    out["suspect_dropped"] = report.chosen.suspect_dropped;
    out["star_fits_dropped"] = report.chosen.star_fits_dropped;
    out["rejected_left_out"] = rejected_left_out;
    out["lists_of"] = values.generated;
    Json progress = Json::array();
    for (const Application_object &o : report.progress) {
        progress.push_back({{"object", o.packed}, {"numbered", o.numbered},
            {"near_earth", o.near_earth},
            {"predicted_v", number_json(o.predicted_v)},
            {"positions", o.positions}, {"qualifies", o.qualifies},
            {"needs_a_night", o.needs_a_night}});
    }
    out["progress"] = std::move(progress);
    return out;
}

}  // namespace

// Gathers the accepted positions night by night, builds and checks the
// report, writes its files and records it.
Report_built
build_report_from_store(Database &db, const Report_context &context,
    const Report_asked &asked)
{
    // The nights asked for that have an accepted object.
    std::set<long long> wanted(asked.nights.begin(), asked.nights.end());
    const Db_rows accepted = db.query(std::string(
        "SELECT t.frame_set_id, t.`object` FROM track t WHERE ") +
        k_track_decision + " = 'accept' ORDER BY t.frame_set_id");
    std::map<long long, std::set<std::string>> objects_of;
    for (const auto &row : accepted.rows) {
        const long long set = std::atoll(row.at(0).value_or("0").c_str());
        if (wanted.empty() || wanted.count(set) != 0) {
            objects_of[set].insert(row.at(1).value_or(std::string()));
        }
    }
    if (objects_of.empty()) {
        throw std::runtime_error(wanted.empty() ?
            "no object's night has been accepted, so there is nothing to "
            "report" : "none of the nights asked for has an accepted "
            "object");
    }

    // Each night's positions, from its KNOWN table, less what was
    // rejected. The row each came from is remembered by object and frame.
    struct Origin {
        std::string position_id;
        std::string night_label;
    };
    std::map<std::string, Origin> origin_of;
    std::vector<Report_position> positions;
    long rejected_left_out = 0;
    for (const auto &entry : objects_of) {
        const std::string set_id = std::to_string(entry.first);
        const Db_rows set = db.query("SELECT label, known_path,"
            " known_sha256 FROM frame_set WHERE id = ?", {set_id});
        if (set.rows.empty()) {
            continue;
        }
        const std::string label = set.rows[0].at(0).value_or(std::string());
        const std::string path = set.rows[0].at(1).value_or(std::string());
        const std::string sum = set.rows[0].at(2).value_or(std::string());
        std::error_code ec;
        if (path.empty() || !std::filesystem::is_regular_file(path, ec)) {
            throw std::runtime_error("the KNOWN table of " + label +
                " is not where it was recorded");
        }
        if (sha256_of_file(path) != sum) {
            throw std::runtime_error("the KNOWN table of " + label +
                " has changed since the night was recorded; record the "
                "night again and review it again");
        }
        std::map<std::string, std::pair<std::string, std::string>> rows;
        const Db_rows known = db.query(std::string(
            "SELECT k.id, k.`object`, k.`frame`, ") + k_position_decision +
            " FROM known_position k WHERE k.frame_set_id = ?", {set_id});
        for (const auto &row : known.rows) {
            rows[row.at(1).value_or("") + "|" + row.at(2).value_or("")] =
                {row.at(0).value_or(""), row.at(3).value_or("")};
        }
        Header header;
        const Fits_table table = read_fits_table(path, "KNOWN", header);
        for (const Report_position &p : positions_from_known(table, path)) {
            if (entry.second.count(p.packed) == 0) {
                continue;
            }
            const std::string key = p.packed + "|" + p.frame;
            const auto found = rows.find(key);
            if (found != rows.end() && found->second.second == "reject") {
                ++rejected_left_out;
                continue;
            }
            origin_of[key] = {found == rows.end() ? std::string() :
                found->second.first, label};
            positions.push_back(p);
        }
    }

    const Checked_report report = make_report(std::move(positions),
        context.observatory, Report_options(), asked.application,
        context.values, context.schema_path, context.software);

    std::error_code ec;
    std::filesystem::create_directories(context.folder, ec);
    const std::string psv_sum = sha256_of(report.psv);
    const std::string stem = context.folder + "/report_" +
        psv_sum.substr(0, 16);
    write_whole(stem + ".xml", report.xml);
    write_whole(stem + ".psv", report.psv);

    long warnings = 0;
    for (const Ades_finding &f : report.findings) {
        warnings += f.error ? 0 : 1;
    }
    std::set<std::string> objects;
    for (const Report_position &p : report.chosen.kept) {
        objects.insert(p.packed);
    }
    Report_built out;
    out.valid = report.valid();
    out.errors = report.errors();
    out.positions = static_cast<long>(report.chosen.kept.size());
    const std::string state = report.valid() ? "valid" :
        (report.errors() > 0 ? "not valid" : "not checked");

    Transaction tx(db);
    db.execute("INSERT INTO report (kind, state, errors, warnings, objects,"
        " positions, xml_path, xml_sha256, psv_path, psv_sha256, checks,"
        " built_by, built_at, program) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?,"
        " ?, ?, ?, UTC_TIMESTAMP(), ?)",
        {std::string(asked.application ? "application" : "ordinary"), state,
        std::to_string(report.errors()), std::to_string(warnings),
        std::to_string(objects.size()), std::to_string(out.positions),
        stem + ".xml", sha256_of(report.xml), stem + ".psv", psv_sum,
        checks_json(report, context.values, rejected_left_out).dump(),
        asked.user, context.software});
    out.id = std::atoll(db.one("SELECT LAST_INSERT_ID()")
        .value_or("0").c_str());
    for (const Report_position &p : report.chosen.kept) {
        const Origin &origin = origin_of[p.packed + "|" + p.frame];
        db.execute("INSERT INTO report_position (report_id,"
            " known_position_id, night_label, `object`, `frame`, `utc`)"
            " VALUES (?, ?, ?, ?, ?, ?)",
            {std::to_string(out.id), origin.position_id.empty() ?
            Db_value() : Db_value(origin.position_id), origin.night_label,
            p.packed, p.frame, format_utc(p.when, 3)});
    }
    audit(db, asked.user, "report built", "report " +
        std::to_string(out.id), state + ", " +
        std::to_string(out.positions) + " positions of " +
        std::to_string(objects.size()) + " objects" +
        (asked.application ? ", as a code application" : ""));
    tx.commit();
    return out;
}

// Every report, newest first.
std::string
reports_json(Database &db)
{
    const Db_rows rows = db.query("SELECT id, kind, state, errors, warnings,"
        " objects, positions, psv_sha256, built_by, built_at, program"
        " FROM report ORDER BY id DESC");
    Json list = Json::array();
    for (const auto &row : rows.rows) {
        Json r;
        for (std::size_t c = 0; c < rows.columns.size(); ++c) {
            const std::string &name = rows.columns[c];
            const bool number = name == "id" || name == "errors" ||
                name == "warnings" || name == "objects" ||
                name == "positions";
            if (!row.at(c)) {
                r[name] = nullptr;
            } else if (number) {
                r[name] = std::atoll(row.at(c)->c_str());
            } else {
                r[name] = *row.at(c);
            }
        }
        list.push_back(std::move(r));
    }
    Json out;
    out["reports"] = std::move(list);
    return out.dump();
}

// 1 report with its checks, positions and text.
std::optional<std::string>
report_json(Database &db, long long id, const Send_roots &roots)
{
    const Db_rows rows = db.query("SELECT id, kind, state, errors, warnings,"
        " objects, positions, xml_path, xml_sha256, psv_path, psv_sha256,"
        " checks, built_by, built_at, program FROM report WHERE id = ?",
        {std::to_string(id)});
    if (rows.rows.empty()) {
        return std::nullopt;
    }
    const auto &row = rows.rows.front();
    const auto text = [&row](std::size_t c) {
        return row.at(c).value_or(std::string());
    };
    Json r;
    r["id"] = std::atoll(text(0).c_str());
    r["kind"] = text(1);
    r["state"] = text(2);
    r["errors"] = std::atoll(text(3).c_str());
    r["warnings"] = std::atoll(text(4).c_str());
    r["objects"] = std::atoll(text(5).c_str());
    r["positions"] = std::atoll(text(6).c_str());
    r["xml_sha256"] = text(8);
    r["psv_sha256"] = text(10);
    r["built_by"] = text(12);
    r["built_at"] = text(13);
    r["program"] = text(14);
    Json out;
    out["report"] = std::move(r);
    const Json checks = Json::parse(text(11), nullptr, false);
    out["checks"] = checks.is_discarded() ? Json(nullptr) : checks;
    const std::optional<std::string> xml = text_if_unchanged(text(7),
        text(8));
    const std::optional<std::string> psv = text_if_unchanged(text(9),
        text(10));
    out["xml"] = xml ? Json(*xml) : Json(nullptr);
    out["psv"] = psv ? Json(*psv) : Json(nullptr);
    const Db_rows positions = db.query("SELECT known_position_id,"
        " night_label, `object`, `frame`, `utc` FROM report_position"
        " WHERE report_id = ? ORDER BY `object`, `utc`",
        {std::to_string(id)});
    Json list = Json::array();
    for (const auto &p : positions.rows) {
        list.push_back({{"known_position_id", p.at(0) ?
            Json(std::atoll(p.at(0)->c_str())) : Json(nullptr)},
            {"night", p.at(1).value_or("")},
            {"object", p.at(2).value_or("")},
            {"frame", p.at(3).value_or("")}, {"utc", p.at(4).value_or("")}});
    }
    out["positions"] = std::move(list);
    // Who approved it, what was sent, and whether it may be sent now.
    out["sending"] = Json::parse(sending_json(db, id, roots));
    return out.dump();
}

}  // namespace objectica
