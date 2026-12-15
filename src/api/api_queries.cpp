// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/api_queries.cpp
// Purpose:       What the review pages ask of the database, answered as
//                JSON text.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "api_queries.hpp"

#include <cstdlib>
#include <set>

#include "json.hpp"
#include "night_store.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// A field as a JSON value: null for NULL, a number when the column is one
// of `numbers` and the text reads as one, a string otherwise. Text that is
// all digits with an optional sign stays a whole number.
Json
field_json(const Db_value &value, bool numeric)
{
    if (!value) {
        return nullptr;
    }
    if (!numeric || value->empty()) {
        return *value;
    }
    const bool whole = value->find_first_not_of("+-0123456789") ==
        std::string::npos;
    char *rest = nullptr;
    if (whole) {
        const long long n = std::strtoll(value->c_str(), &rest, 10);
        if (*rest == '\0') {
            return n;
        }
    }
    const double x = std::strtod(value->c_str(), &rest);
    if (*rest != '\0') {
        return *value;
    }
    return x;
}

// Rows as a JSON array of objects keyed by column name.
Json
rows_json(const Db_rows &rows, const std::set<std::string> &numbers)
{
    Json out = Json::array();
    for (const auto &row : rows.rows) {
        Json object = Json::object();
        for (std::size_t c = 0; c < rows.columns.size(); ++c) {
            object[rows.columns[c]] = field_json(row.at(c),
                numbers.count(rows.columns[c]) != 0);
        }
        out.push_back(std::move(object));
    }
    return out;
}

// The numeric columns of the frame_set table.
const std::set<std::string> k_set_numbers = {"id", "exposure_s", "frames",
    "solved", "objects", "positions", "scatter_ratio", "clock_s",
    "clock_sigma_s"};

// The columns of frame_set that every answer about a night gives.
const char *const k_set_columns =
    "id, label, field, rig, night, filter, exposure_s, frames, solved,"
    " objects, positions, scatter_ratio, clock_s, clock_sigma_s,"
    " recorded_at, program";

// The numeric columns of the track table.
const std::set<std::string> k_track_numbers = {"id", "frame_set_id",
    "predicted", "found", "kept", "judged", "pred_v", "rate", "mean_along",
    "mean_across", "rms_along", "rms_across", "neo", "numbered"};

// The decision in force about a track, who made it and their note: the
// latest row of the review table for it.
const char *const k_track_decision =
    "(SELECT r.decision FROM review r WHERE r.track_id = t.id"
    " ORDER BY r.id DESC LIMIT 1) AS decision,"
    " (SELECT r.user_name FROM review r WHERE r.track_id = t.id"
    " ORDER BY r.id DESC LIMIT 1) AS decided_by,"
    " (SELECT r.note FROM review r WHERE r.track_id = t.id"
    " ORDER BY r.id DESC LIMIT 1) AS decision_note";

// The same about a position.
const char *const k_position_decision =
    "(SELECT r.decision FROM review r WHERE r.known_position_id = k.id"
    " ORDER BY r.id DESC LIMIT 1) AS decision,"
    " (SELECT r.user_name FROM review r WHERE r.known_position_id = k.id"
    " ORDER BY r.id DESC LIMIT 1) AS decided_by,"
    " (SELECT r.note FROM review r WHERE r.known_position_id = k.id"
    " ORDER BY r.id DESC LIMIT 1) AS decision_note";

// Rows in which a decision that was taken back ("clear") reads as no
// decision at all.
Json
cleared(Json rows)
{
    for (Json &row : rows) {
        if (row.contains("decision") && row["decision"] == "clear") {
            row["decision"] = nullptr;
            row["decided_by"] = nullptr;
            row["decision_note"] = nullptr;
        }
    }
    return rows;
}

}  // namespace

// Every frame set, newest night first.
std::string
nights_json(Database &db)
{
    const Db_rows rows = db.query(std::string("SELECT ") + k_set_columns +
        " FROM frame_set ORDER BY night DESC, label");
    Json out;
    out["nights"] = rows_json(rows, k_set_numbers);
    return out.dump();
}

// One night with its frames, solutions and tracks.
std::optional<std::string>
night_json(Database &db, long long id)
{
    const Db_value key = std::to_string(id);
    const Db_rows set = db.query(std::string("SELECT ") + k_set_columns +
        ", known_path FROM frame_set WHERE id = ?", {key});
    if (set.rows.empty()) {
        return std::nullopt;
    }
    Json out;
    out["night"] = rows_json(set, k_set_numbers).at(0);
    const Db_rows frames = db.query(
        "SELECT f.id, f.name, f.path, f.mid_utc, f.exposure_s, f.time_rule,"
        " f.timing_suspect, f.calibrated, s.solved, s.reason, s.table_path,"
        " s.ra_deg, s.dec_deg, s.scale_arcsec, s.rotation_deg,"
        " s.rms_ra_arcsec, s.rms_dec_arcsec, s.distortion_order, s.sources,"
        " s.stars_matched, s.stars_fitted, s.fwhm_px, s.catalog,"
        " s.zero_point, s.limiting_mag, s.position_factor,"
        " s.position_floor_arcsec"
        " FROM frame f LEFT JOIN solution s ON s.frame_id = f.id"
        " WHERE f.frame_set_id = ? ORDER BY f.mid_utc, f.name", {key});
    out["frames"] = rows_json(frames, {"id", "exposure_s", "timing_suspect",
        "calibrated", "solved", "ra_deg", "dec_deg", "scale_arcsec",
        "rotation_deg", "rms_ra_arcsec", "rms_dec_arcsec",
        "distortion_order", "sources", "stars_matched", "stars_fitted",
        "fwhm_px", "zero_point", "limiting_mag", "position_factor",
        "position_floor_arcsec"});
    const Db_rows tracks = db.query(std::string(
        "SELECT id, frame_set_id, `object`, `name`, predicted, found, kept,"
        " judged, pred_v, rate, mean_along, mean_across, rms_along,"
        " rms_across, neo, numbered, ") + k_track_decision +
        " FROM track t WHERE frame_set_id = ?"
        " ORDER BY pred_v IS NULL, pred_v, `object`", {key});
    out["tracks"] = cleared(rows_json(tracks, k_track_numbers));
    return out.dump();
}

// One object's night: its summed row and its row in every frame.
std::optional<std::string>
track_json(Database &db, long long id)
{
    const Db_rows track = db.query(std::string(
        "SELECT id, frame_set_id, `object`, `name`, predicted, found, kept,"
        " judged, pred_v, rate, mean_along, mean_across, rms_along,"
        " rms_across, neo, numbered, ") + k_track_decision +
        " FROM track t WHERE id = ?", {std::to_string(id)});
    if (track.rows.empty()) {
        return std::nullopt;
    }
    Json out;
    out["track"] = cleared(rows_json(track, k_track_numbers)).at(0);
    const Db_value set_id = track.rows.at(0).at(1);
    const Db_value object = track.rows.at(0).at(2);
    const Db_rows set = db.query(std::string("SELECT ") + k_set_columns +
        " FROM frame_set WHERE id = ?", {set_id});
    out["night"] = set.rows.empty() ? Json(nullptr) :
        rows_json(set, k_set_numbers).at(0);

    std::string columns = "k.id, k.frame_id, f.name AS frame_name";
    std::set<std::string> numbers = {"id", "frame_id"};
    for (const std::string &name : known_text_columns()) {
        columns += ", k.`" + name + "`";
    }
    for (const std::string &name : known_number_columns()) {
        columns += ", k.`" + name + "`";
        numbers.insert(name);
    }
    const Db_rows positions = db.query("SELECT " + columns + ", " +
        k_position_decision +
        " FROM known_position k LEFT JOIN frame f ON f.id = k.frame_id"
        " WHERE k.frame_set_id = ? AND k.`object` = ?"
        " ORDER BY k.`mjd`, k.id", {set_id, object});
    out["positions"] = cleared(rows_json(positions, numbers));
    return out.dump();
}

}  // namespace objectica
