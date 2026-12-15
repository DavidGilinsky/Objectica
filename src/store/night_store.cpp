// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/night_store.cpp
// Purpose:       A night's results in the database: read from the files
//                the pipeline writes, and recorded in 1 transaction.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "night_store.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <set>
#include <stdexcept>

#include "sha256.hpp"

namespace objectica {

namespace {

const double k_nan = std::numeric_limits<double>::quiet_NaN();

// A header number, or not-a-number when the header lacks it.
double
number_or_nan(const Header &header, const char *key)
{
    return header.number(key).value_or(k_nan);
}

// A number as text with every digit, or nothing (NULL) for not-a-number
// and the infinities.
Db_value
num(double value)
{
    if (!std::isfinite(value)) {
        return std::nullopt;
    }
    char text[40];
    std::snprintf(text, sizeof text, "%.17g", value);
    return std::string(text);
}

// A whole number as text.
Db_value
whole(long long value)
{
    return std::to_string(value);
}

// Text, or nothing (NULL) when it is empty.
Db_value
text_or_null(const std::string &value)
{
    if (value.empty()) {
        return std::nullopt;
    }
    return value;
}

// "1" or "0".
Db_value
flag(bool value)
{
    return std::string(value ? "1" : "0");
}

// A field of a row as a whole number; 0 when it is NULL.
long long
as_whole(const Db_value &value)
{
    return value ? std::atoll(value->c_str()) : 0;
}

// A field of a row as a number; not-a-number when it is NULL.
double
as_number(const Db_value &value)
{
    return value ? std::atof(value->c_str()) : k_nan;
}

// The upper-case FITS name of a recorded column.
std::string
fits_name(const std::string &column)
{
    std::string upper = column;
    for (char &c : upper) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return upper;
}

}  // namespace

// Reads what the header says of the solution; solved when it holds both a
// reference position and a pixel scale.
Solution_summary
solution_from_header(const Header &header)
{
    Solution_summary s;
    s.ra_deg = number_or_nan(header, "CRVAL1");
    s.dec_deg = number_or_nan(header, "CRVAL2");
    s.scale_arcsec = number_or_nan(header, "OBJSCALE");
    s.rotation_deg = number_or_nan(header, "OBJROT");
    s.rms_ra_arcsec = number_or_nan(header, "OBJRMSRA");
    s.rms_dec_arcsec = number_or_nan(header, "OBJRMSDE");
    s.distortion_order = number_or_nan(header, "OBJORDER");
    s.sources = number_or_nan(header, "OBJNSRC");
    s.stars_matched = number_or_nan(header, "OBJNMAT");
    s.stars_fitted = number_or_nan(header, "OBJNFIT");
    s.fwhm_px = number_or_nan(header, "OBJFWHM");
    s.catalog = header.text("OBJREFCA").value_or(std::string());
    s.zero_point = number_or_nan(header, "OBJZP");
    s.limiting_mag = number_or_nan(header, "OBJLIMAG");
    s.position_factor = number_or_nan(header, "OBJPSCAL");
    s.position_floor_arcsec = number_or_nan(header, "OBJPFLOR");
    s.solved = std::isfinite(s.ra_deg) && std::isfinite(s.dec_deg) &&
        std::isfinite(s.scale_arcsec);
    s.calibrated = header.has("OBJCALIB");
    return s;
}

// The KNOWN table's text columns that are recorded.
const std::vector<std::string> &
known_text_columns()
{
    static const std::vector<std::string> names = {
        "object", "name", "frame", "utc", "outcome", "rig", "catalog",
        "band", "orbit"};
    return names;
}

// The KNOWN table's numeric columns that are recorded.
const std::vector<std::string> &
known_number_columns()
{
    static const std::vector<std::string> names = {
        "mjd", "pred_ra", "pred_dec", "pred_x", "pred_y", "rate", "pa",
        "pred_v", "delta", "r", "phase", "inside", "row", "ra", "dec",
        "sigma_ra", "sigma_dec", "res_ra", "res_dec", "res_along",
        "res_across", "mag", "sigma_mag", "kept", "judged", "exptime",
        "rmsfit", "nstars", "neo", "numbered", "timesus", "trailed",
        "trail", "seeing"};
    return names;
}

// Every row of a KNOWN table, by column name.
std::vector<Known_row>
known_rows(const Fits_table &table)
{
    std::vector<const Table_column *> text_columns;
    std::vector<const Table_column *> number_columns;
    for (const std::string &name : known_text_columns()) {
        const Table_column *c = table.column(fits_name(name));
        if (c == nullptr || !c->is_text) {
            throw std::runtime_error("the KNOWN table has no text column " +
                fits_name(name) + "; measure the night again with this "
                "version");
        }
        text_columns.push_back(c);
    }
    for (const std::string &name : known_number_columns()) {
        const Table_column *c = table.column(fits_name(name));
        if (c == nullptr || c->is_text) {
            throw std::runtime_error("the KNOWN table has no numeric "
                "column " + fits_name(name) + "; measure the night again "
                "with this version");
        }
        number_columns.push_back(c);
    }
    const std::size_t count =
        text_columns.empty() ? 0 : text_columns.front()->rows();
    std::vector<Known_row> rows(count);
    for (std::size_t r = 0; r < count; ++r) {
        for (std::size_t c = 0; c < text_columns.size(); ++c) {
            rows[r].text[known_text_columns()[c]] =
                text_columns[c]->text.at(r);
        }
        for (std::size_t c = 0; c < number_columns.size(); ++c) {
            rows[r].number[known_number_columns()[c]] =
                number_columns[c]->values.at(r);
        }
    }
    return rows;
}

// The night's unique label, safe as a file or folder name.
std::string
night_label(const std::string &field, const std::string &night,
    const std::string &filter, const std::string &rig)
{
    std::string label = field + "_" + night + "_" + filter + "_" + rig;
    for (char &c : label) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u) && c != '-' && c != '+' && c != '.' &&
            c != '_') {
            c = '_';
        }
    }
    return label;
}

// The label all share, or an error listing the different ones.
std::string
one_sequence(const std::vector<std::string> &labels)
{
    std::map<std::string, int> counts;
    for (const std::string &label : labels) {
        ++counts[label];
    }
    if (counts.empty()) {
        return std::string();
    }
    if (counts.size() > 1) {
        std::string all;
        for (const auto &c : counts) {
            all += "\n  " + c.first + " (" + std::to_string(c.second) +
                (c.second == 1 ? " frame)" : " frames)");
        }
        throw std::runtime_error("the frames belong to " +
            std::to_string(counts.size()) +
            " sequences; record 1 at a time:" + all);
    }
    return counts.begin()->first;
}

// Records the night in 1 transaction, replacing an earlier record.
Night_recorded
record_night(Database &db, const Night &night, bool discard_reviews)
{
    if (night.label.empty()) {
        throw std::invalid_argument("a night to record needs a label");
    }
    if (night.frames.empty()) {
        throw std::invalid_argument("a night to record needs a frame");
    }
    Night_recorded out;
    Transaction tx(db);

    // The earlier record, if any, goes with everything that hangs on it.
    const Db_value earlier =
        db.one("SELECT id FROM frame_set WHERE label = ?", {night.label});
    if (earlier) {
        // The review table comes with a later step of the schema; a
        // database current at this program's step has it.
        const long decided = std::atol(db.one("SELECT COUNT(*) FROM review"
            " WHERE frame_set_id = ?", {*earlier}).value_or("0").c_str());
        if (decided > 0 && !discard_reviews) {
            throw std::runtime_error(std::to_string(decided) +
                (decided == 1 ? " review decision is" :
                " review decisions are") + " on record for " + night.label +
                " and would be lost with its earlier measurements; record "
                "it again only with --discard-reviews");
        }
        // A report built from these measurements keeps its own record of
        // them, but would no longer lead back to the rows it came from.
        const long reports = std::atol(db.one("SELECT COUNT(DISTINCT"
            " rp.report_id) FROM report_position rp JOIN known_position k"
            " ON k.id = rp.known_position_id WHERE k.frame_set_id = ?",
            {*earlier}).value_or("0").c_str());
        if (reports > 0 && !discard_reviews) {
            throw std::runtime_error(std::to_string(reports) +
                (reports == 1 ? " report was" : " reports were") +
                " built from the measurements of " + night.label +
                "; record it again only with --discard-reviews, after "
                "which those reports no longer lead back to their rows");
        }
        out.replaced = true;
        db.execute("DELETE FROM frame_set WHERE id = ?", {*earlier});
    }

    int solved = 0;
    for (const Night_frame &f : night.frames) {
        solved += f.solution.solved ? 1 : 0;
    }
    std::set<std::string> objects;
    for (const Known_row &row : night.known) {
        objects.insert(row.text.at("object"));
    }
    long long kept_positions = 0;
    for (const Known_row &row : night.known) {
        kept_positions += row.number.at("kept") > 0.0 ? 1 : 0;
    }
    const bool measured = !night.known_path.empty();
    db.execute("INSERT INTO frame_set (label, field, rig, night, filter,"
        " exposure_s, frames, solved, known_path, known_sha256, objects,"
        " positions, scatter_ratio, clock_s, clock_sigma_s, recorded_at,"
        " program) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?,"
        " UTC_TIMESTAMP(), ?)",
        {night.label, night.field, night.rig, night.night, night.filter,
        num(night.exposure_s), whole(static_cast<long long>(
        night.frames.size())), whole(solved),
        text_or_null(night.known_path), text_or_null(night.known_sha256),
        measured ? whole(static_cast<long long>(objects.size())) :
        Db_value(), measured ? whole(kept_positions) : Db_value(),
        num(night.scatter_ratio), num(night.clock_s),
        num(night.clock_sigma_s), night.program});
    out.frame_set_id = as_whole(db.one("SELECT LAST_INSERT_ID()"));
    const Db_value set_id = whole(out.frame_set_id);

    // The frames and their solutions. The KNOWN table names a frame by its
    // table's file name, so that is remembered for the rows below.
    std::map<std::string, long long> frame_of_table;
    for (const Night_frame &f : night.frames) {
        db.execute("INSERT INTO frame (frame_set_id, name, path, size_bytes,"
            " modified_at, mid_utc, exposure_s, time_rule, timing_suspect,"
            " calibrated) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
            {set_id, f.name, text_or_null(f.path),
            f.size_bytes >= 0 ? whole(f.size_bytes) : Db_value(),
            text_or_null(f.modified_at), text_or_null(f.mid_utc),
            num(f.exposure_s), text_or_null(f.time_rule),
            flag(f.timing_suspect), flag(f.solution.calibrated)});
        const long long frame_id = as_whole(db.one("SELECT LAST_INSERT_ID()"));
        if (!f.table_name.empty()) {
            frame_of_table[f.table_name] = frame_id;
        }
        const Solution_summary &s = f.solution;
        db.execute("INSERT INTO solution (frame_id, solved, reason,"
            " table_path, table_sha256, ra_deg, dec_deg, scale_arcsec,"
            " rotation_deg, rms_ra_arcsec, rms_dec_arcsec,"
            " distortion_order, sources, stars_matched, stars_fitted,"
            " fwhm_px, catalog, zero_point, limiting_mag, position_factor,"
            " position_floor_arcsec) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?,"
            " ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
            {whole(frame_id), flag(s.solved), text_or_null(f.reason),
            text_or_null(f.table_path), text_or_null(f.table_sha256),
            num(s.ra_deg), num(s.dec_deg), num(s.scale_arcsec),
            num(s.rotation_deg), num(s.rms_ra_arcsec),
            num(s.rms_dec_arcsec), num(s.distortion_order), num(s.sources),
            num(s.stars_matched), num(s.stars_fitted), num(s.fwhm_px),
            text_or_null(s.catalog), num(s.zero_point),
            num(s.limiting_mag), num(s.position_factor),
            num(s.position_floor_arcsec)});
        ++out.frames;
        out.solved += s.solved ? 1 : 0;
    }

    // The known objects' rows, as the KNOWN table holds them.
    std::string columns = "frame_set_id, frame_id";
    std::string marks = "?, ?";
    for (const std::string &name : known_text_columns()) {
        columns += ", `" + name + "`";
        marks += ", ?";
    }
    for (const std::string &name : known_number_columns()) {
        columns += ", `" + name + "`";
        marks += ", ?";
    }
    const std::string insert = "INSERT INTO known_position (" + columns +
        ") VALUES (" + marks + ")";
    struct Sum {
        std::string name;
        int predicted = 0;
        int found = 0;
        int kept = 0;
        bool judged = false;
        bool neo = false;
        bool numbered = false;
        double pred_v = 0.0;
        double rate = 0.0;
        int with_v = 0;
        double along = 0.0;
        double across = 0.0;
        double along2 = 0.0;
        double across2 = 0.0;
    };
    std::map<std::string, Sum> sums;
    for (const Known_row &row : night.known) {
        std::vector<Db_value> values;
        values.push_back(set_id);
        const auto at = frame_of_table.find(row.text.at("frame"));
        values.push_back(at == frame_of_table.end() ? Db_value() :
            whole(at->second));
        for (const std::string &name : known_text_columns()) {
            values.push_back(row.text.at(name));
        }
        for (const std::string &name : known_number_columns()) {
            values.push_back(num(row.number.at(name)));
        }
        db.execute(insert, values);
        ++out.positions;

        Sum &sum = sums[row.text.at("object")];
        sum.name = row.text.at("name");
        ++sum.predicted;
        sum.found += row.text.at("outcome") == "found" ? 1 : 0;
        sum.judged = sum.judged || row.number.at("judged") > 0.0;
        sum.neo = sum.neo || row.number.at("neo") > 0.0;
        sum.numbered = sum.numbered || row.number.at("numbered") > 0.0;
        if (std::isfinite(row.number.at("pred_v"))) {
            sum.pred_v += row.number.at("pred_v");
            sum.rate += row.number.at("rate");
            ++sum.with_v;
        }
        if (row.number.at("kept") > 0.0) {
            const double along = row.number.at("res_along");
            const double across = row.number.at("res_across");
            ++sum.kept;
            sum.along += along;
            sum.across += across;
            sum.along2 += along * along;
            sum.across2 += across * across;
        }
    }
    // 1 row per object: how often it was predicted, found and kept, and
    // the mean and scatter (about that mean) of its kept residuals.
    for (const auto &entry : sums) {
        const Sum &s = entry.second;
        double mean_along = k_nan;
        double mean_across = k_nan;
        double rms_along = k_nan;
        double rms_across = k_nan;
        if (s.kept > 0) {
            mean_along = s.along / s.kept;
            mean_across = s.across / s.kept;
        }
        if (s.kept > 1) {
            rms_along = std::sqrt(std::max(0.0, (s.along2 -
                s.kept * mean_along * mean_along) / (s.kept - 1)));
            rms_across = std::sqrt(std::max(0.0, (s.across2 -
                s.kept * mean_across * mean_across) / (s.kept - 1)));
        }
        db.execute("INSERT INTO track (frame_set_id, `object`, `name`,"
            " predicted, found, kept, judged, pred_v, rate, mean_along,"
            " mean_across, rms_along, rms_across, neo, numbered) VALUES"
            " (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
            {set_id, entry.first, text_or_null(s.name), whole(s.predicted),
            whole(s.found), whole(s.kept), flag(s.judged),
            num(s.with_v > 0 ? s.pred_v / s.with_v : k_nan),
            num(s.with_v > 0 ? s.rate / s.with_v : k_nan), num(mean_along),
            num(mean_across), num(rms_along), num(rms_across), flag(s.neo),
            flag(s.numbered)});
        ++out.tracks;
    }
    tx.commit();
    return out;
}

// Every recorded night, newest first.
std::vector<Night_listed>
list_nights(Database &db)
{
    const Db_rows rows = db.query("SELECT id, label, night, field, rig,"
        " filter, frames, solved, objects, positions, scatter_ratio,"
        " recorded_at FROM frame_set ORDER BY night DESC, label");
    std::vector<Night_listed> out;
    for (const auto &row : rows.rows) {
        Night_listed n;
        n.id = as_whole(row.at(0));
        n.label = row.at(1).value_or(std::string());
        n.night = row.at(2).value_or(std::string());
        n.field = row.at(3).value_or(std::string());
        n.rig = row.at(4).value_or(std::string());
        n.filter = row.at(5).value_or(std::string());
        n.frames = static_cast<int>(as_whole(row.at(6)));
        n.solved = static_cast<int>(as_whole(row.at(7)));
        n.objects = row.at(8) ? static_cast<int>(as_whole(row.at(8))) : -1;
        n.positions = static_cast<int>(as_whole(row.at(9)));
        n.scatter_ratio = as_number(row.at(10));
        n.recorded_at = row.at(11).value_or(std::string());
        out.push_back(std::move(n));
    }
    return out;
}

// Deletes the frame set of that label; everything on it goes with it.
bool
forget_night(Database &db, const std::string &label)
{
    return db.execute("DELETE FROM frame_set WHERE label = ?", {label}) > 0;
}

// Compares each recorded file with the one on disk.
Files_checked
check_recorded_files(Database &db)
{
    Files_checked out;
    // What a recorded checksum says of a file: nothing when it agrees.
    const auto by_checksum = [](const std::string &path,
        const Db_value &recorded) -> std::string {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) {
            return "missing";
        }
        if (!recorded || recorded->empty()) {
            return "recorded with no checksum";
        }
        try {
            return sha256_of_file(path) == *recorded ? "" : "changed";
        } catch (const std::exception &) {
            return "cannot be read";
        }
    };
    const Db_rows tables = db.query("SELECT fs.label, s.table_path,"
        " s.table_sha256 FROM solution s JOIN frame f ON f.id = s.frame_id"
        " JOIN frame_set fs ON fs.id = f.frame_set_id"
        " WHERE s.table_path IS NOT NULL ORDER BY fs.label, f.name");
    for (const auto &row : tables.rows) {
        ++out.tables;
        const std::string problem = by_checksum(*row.at(1), row.at(2));
        if (!problem.empty()) {
            out.problems.push_back({*row.at(0), "table", *row.at(1),
                problem});
        }
    }
    const Db_rows known = db.query("SELECT label, known_path, known_sha256"
        " FROM frame_set WHERE known_path IS NOT NULL ORDER BY label");
    for (const auto &row : known.rows) {
        ++out.known;
        const std::string problem = by_checksum(*row.at(1), row.at(2));
        if (!problem.empty()) {
            out.problems.push_back({*row.at(0), "KNOWN table", *row.at(1),
                problem});
        }
    }
    const Db_rows frames = db.query("SELECT fs.label, f.path, f.size_bytes"
        " FROM frame f JOIN frame_set fs ON fs.id = f.frame_set_id"
        " WHERE f.path IS NOT NULL ORDER BY fs.label, f.name");
    for (const auto &row : frames.rows) {
        ++out.frames;
        std::error_code ec;
        const auto size = std::filesystem::file_size(*row.at(1), ec);
        std::string problem;
        if (ec) {
            problem = "missing";
        } else if (!row.at(2) ||
            static_cast<long long>(size) != as_whole(row.at(2))) {
            problem = "changed in size";
        }
        if (!problem.empty()) {
            out.problems.push_back({*row.at(0), "frame", *row.at(1),
                problem});
        }
    }
    return out;
}

}  // namespace objectica
