// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/night_store_test.cpp
// Purpose:       Tests of recording a night: reading the summary of a
//                plate solution and the KNOWN table's rows, and what the
//                database holds afterward.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The tests that need a server run only when OBJ_TEST_DB names a database
// whose name ends in "_test"; they empty it. Every value is invented.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

#include "database.hpp"
#include "migrations.hpp"
#include "night_store.hpp"
#include "sha256.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// True when calling `f` throws an exception of type E.
template <typename E, typename F>
bool
throws(F f)
{
    try {
        f();
    } catch (const E &) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

// A header card with a number or a word as its value.
Card
card(const std::string &key, const std::string &value, bool is_string = false)
{
    Card c;
    c.key = key;
    c.value = value;
    c.is_string = is_string;
    return c;
}

// The header of a solved table, with invented values.
Header
solved_header()
{
    Header h;
    h.add(card("CRVAL1", "189.5"));
    h.add(card("CRVAL2", "-11.25"));
    h.add(card("OBJSCALE", "0.597"));
    h.add(card("OBJROT", "-90.1"));
    h.add(card("OBJRMSRA", "0.31"));
    h.add(card("OBJRMSDE", "0.32"));
    h.add(card("OBJORDER", "3"));
    h.add(card("OBJNSRC", "1806"));
    h.add(card("OBJNMAT", "1262"));
    h.add(card("OBJNFIT", "1124"));
    h.add(card("OBJFWHM", "6.3"));
    h.add(card("OBJREFCA", "Gaia3E", true));
    h.add(card("OBJZP", "27.77"));
    h.add(card("OBJLIMAG", "17.1"));
    h.add(card("OBJPSCAL", "1.0"));
    h.add(card("OBJPFLOR", "0.035"));
    return h;
}

// The summary is read card by card; a header with no reference position
// or no scale is not a solution.
void
test_solution()
{
    Header h = solved_header();
    Solution_summary s = solution_from_header(h);
    test::check(s.solved, "solution: solved");
    test::check_eq(s.ra_deg, 189.5, "solution: RA");
    test::check_eq(s.dec_deg, -11.25, "solution: Dec");
    test::check_eq(s.scale_arcsec, 0.597, "solution: scale");
    test::check_eq(s.rotation_deg, -90.1, "solution: rotation");
    test::check_eq(s.rms_ra_arcsec, 0.31, "solution: scatter in RA");
    test::check_eq(s.rms_dec_arcsec, 0.32, "solution: scatter in Dec");
    test::check_eq(s.distortion_order, 3.0, "solution: order");
    test::check_eq(s.sources, 1806.0, "solution: sources");
    test::check_eq(s.stars_matched, 1262.0, "solution: matched");
    test::check_eq(s.stars_fitted, 1124.0, "solution: fitted");
    test::check_eq(s.fwhm_px, 6.3, "solution: star width");
    test::check_eq(s.catalog, std::string("Gaia3E"), "solution: catalog");
    test::check_eq(s.zero_point, 27.77, "solution: zero point");
    test::check_eq(s.limiting_mag, 17.1, "solution: limiting magnitude");
    test::check_eq(s.position_factor, 1.0, "solution: factor");
    test::check_eq(s.position_floor_arcsec, 0.035, "solution: floor");
    test::check(!s.calibrated, "solution: not calibrated without the card");
    h.add(card("OBJCALIB", "T"));
    test::check(solution_from_header(h).calibrated,
        "solution: calibrated with the card");

    Header bare;
    bare.add(card("OBJNSRC", "40"));
    s = solution_from_header(bare);
    test::check(!s.solved, "solution: no reference position, not solved");
    test::check(std::isnan(s.scale_arcsec) && std::isnan(s.zero_point),
        "solution: what is not given is not-a-number");
    test::check_eq(s.sources, 40.0, "solution: what is given is still read");
    Header no_scale;
    no_scale.add(card("CRVAL1", "10"));
    no_scale.add(card("CRVAL2", "20"));
    test::check(!solution_from_header(no_scale).solved,
        "solution: no scale, not solved");
}

// A KNOWN table of `rows` rows for 2 objects, every recorded column
// present. Row r belongs to object "00001" when r is even and "K24A01B"
// when odd; numeric column c of row r holds r + c / 100.
Fits_table
known_table(int rows)
{
    Fits_table t;
    t.name = "KNOWN";
    for (const std::string &name : known_text_columns()) {
        Table_column c;
        c.is_text = true;
        for (char &ch : c.name = name) {
            ch = static_cast<char>(std::toupper(ch));
        }
        for (int r = 0; r < rows; ++r) {
            if (name == "object") {
                c.text.push_back(r % 2 == 0 ? "00001" : "K24A01B");
            } else if (name == "name") {
                c.text.push_back(r % 2 == 0 ? "(1)" : "2024 AB1");
            } else if (name == "frame") {
                c.text.push_back("f" + std::to_string(r / 2) + ".sky.fits");
            } else if (name == "outcome") {
                c.text.push_back(r == 3 ? "not found" : "found");
            } else {
                c.text.push_back(name + std::to_string(r));
            }
        }
        t.columns.push_back(c);
    }
    int index = 0;
    for (const std::string &name : known_number_columns()) {
        Table_column c;
        for (char &ch : c.name = name) {
            ch = static_cast<char>(std::toupper(ch));
        }
        for (int r = 0; r < rows; ++r) {
            double v = r + index / 100.0;
            if (name == "kept") {
                v = r == 3 ? 0.0 : 1.0;
            } else if (name == "judged") {
                v = 1.0;
            } else if (name == "neo") {
                v = r % 2 == 0 ? 0.0 : 1.0;
            } else if (name == "numbered") {
                v = r % 2 == 0 ? 1.0 : 0.0;
            } else if (name == "res_along") {
                v = r == 3 ? std::nan("") : 0.1 * (r + 1);
            } else if (name == "res_across") {
                v = r == 3 ? std::nan("") : -0.05 * (r + 1);
            } else if (name == "pred_v") {
                v = r % 2 == 0 ? 15.0 : 18.0;
            } else if (name == "rate") {
                v = r % 2 == 0 ? 0.5 : 2.0;
            }
            c.values.push_back(v);
        }
        t.columns.push_back(c);
        ++index;
    }
    return t;
}

// Every recorded column is read by name, and a table lacking one is
// refused with the column named.
void
test_known_rows()
{
    Fits_table t = known_table(6);
    const std::vector<Known_row> rows = known_rows(t);
    test::check_eq(rows.size(), std::size_t(6), "known: 6 rows");
    test::check_eq(rows[1].text.at("object"), std::string("K24A01B"),
        "known: text by column name");
    test::check_eq(rows[2].text.at("frame"), std::string("f1.sky.fits"),
        "known: the frame's table name");
    test::check_eq(rows[4].number.at("mjd"), 4.0, "known: first number");
    test::check_eq(rows[4].number.at("pred_ra"), 4.01, "known: second");
    test::check(std::isnan(rows[3].number.at("res_along")),
        "known: not-a-number stays so");
    test::check_eq(rows[0].text.size(), known_text_columns().size(),
        "known: every text column");
    test::check_eq(rows[0].number.size(), known_number_columns().size(),
        "known: every numeric column");

    for (const char *gone : {"TRAILED", "OBJECT", "SEEING"}) {
        Fits_table cut = t;
        for (std::size_t i = 0; i < cut.columns.size(); ++i) {
            if (cut.columns[i].name == gone) {
                cut.columns.erase(cut.columns.begin() +
                    static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        std::string said;
        try {
            known_rows(cut);
        } catch (const std::runtime_error &e) {
            said = e.what();
        }
        test::check(said.find(gone) != std::string::npos,
            std::string("known: a table without ") + gone + " is refused");
    }
    test::check(known_rows(known_table(0)).empty(), "known: no rows is fine");
}

// The label is the 4 parts joined, with anything unsafe in a file name
// turned to '_'.
void
test_label()
{
    test::check_eq(night_label("NGC 4594", "2026-04-07", "CLEAR",
        "Askar-185/ASI6200"),
        std::string("NGC_4594_2026-04-07_CLEAR_Askar-185_ASI6200"),
        "label: blanks and slashes become '_'");
    test::check_eq(night_label("M1", "2025-12-15", "-", "r+1.5"),
        std::string("M1_2025-12-15_-_r+1.5"), "label: '-', '+', '.' kept");
}

// Labels that agree give that label; labels that differ are refused, each
// named with its count.
void
test_one_sequence()
{
    test::check_eq(one_sequence({"a", "a", "a"}), std::string("a"),
        "sequence: 1 label shared");
    test::check_eq(one_sequence({}), std::string(), "sequence: none");
    std::string said;
    try {
        one_sequence({"m1_x", "m104_y", "m1_x"});
    } catch (const std::runtime_error &e) {
        said = e.what();
    }
    test::check(said.find("2 sequences") != std::string::npos,
        "sequence: 2 different labels are refused");
    test::check(said.find("m1_x (2 frames)") != std::string::npos &&
        said.find("m104_y (1 frame)") != std::string::npos,
        "sequence: each is named with its count");
}

// A night of 3 frames (the third unsolved) and the 6-row KNOWN table.
Night
invented_night()
{
    Night n;
    n.field = "Test field";
    n.rig = "rig-a";
    n.night = "2026-04-07";
    n.filter = "CLEAR";
    n.label = night_label(n.field, n.night, n.filter, n.rig);
    n.exposure_s = 300.0;
    n.program = "objectica test";
    for (int i = 0; i < 3; ++i) {
        Night_frame f;
        f.name = "f" + std::to_string(i) + ".fits";
        f.path = "/invented/f" + std::to_string(i) + ".fits";
        f.size_bytes = 1000 + i;
        f.modified_at = "2026-04-08 03:40:00";
        f.mid_utc = "2026-04-08T03:36:3" + std::to_string(i) + ".000";
        f.exposure_s = 300.0;
        f.time_rule = "start plus half the exposure";
        f.timing_suspect = i == 1;
        if (i < 2) {
            f.table_name = "f" + std::to_string(i) + ".sky.fits";
            f.table_path = "/invented/" + f.table_name;
            f.table_sha256 = std::string(64, static_cast<char>('a' + i));
            f.solution = solution_from_header(solved_header());
        } else {
            f.reason = "the stars are doubled";
        }
        n.frames.push_back(f);
    }
    n.known = known_rows(known_table(6));
    n.known_path = "/invented/known.fits";
    n.known_sha256 = std::string(64, 'k');
    n.scatter_ratio = 1.17;
    n.clock_s = -0.6;
    n.clock_sigma_s = 2.7;
    return n;
}

// Drops every table of the test database.
void
empty_database(Database &db)
{
    db.execute("SET FOREIGN_KEY_CHECKS = 0");
    const Db_rows tables = db.query(
        "SELECT table_name FROM information_schema.tables"
        " WHERE table_schema = DATABASE()");
    for (const auto &row : tables.rows) {
        db.execute("DROP TABLE `" + *row.at(0) + "`");
    }
    db.execute("SET FOREIGN_KEY_CHECKS = 1");
}

// The count a statement gives, as a number.
long
count(Database &db, const std::string &statement)
{
    return std::atol(db.one(statement).value_or("-1").c_str());
}

// A recorded night is all there: the sequence, frames, solutions, rows
// tied to their frames, and 1 summed row per object.
void
test_record(Database &db)
{
    Night night = invented_night();
    // A position on the sky needs every digit a double holds: 0.001
    // arcsecond is 3e-7 degree.
    night.known[4].number["ra"] = 189.12345678901234;
    const Night_recorded did = record_night(db, night);
    test::check_eq(std::atof(db.one("SELECT `ra` FROM known_position"
        " WHERE `mjd` = 4")->c_str()), 189.12345678901234,
        "record: a number keeps every digit");
    test::check(!did.replaced, "record: a first record replaces nothing");
    test::check_eq(did.frames, 3, "record: 3 frames");
    test::check_eq(did.solved, 2, "record: 2 solved");
    test::check_eq(did.positions, 6, "record: 6 rows");
    test::check_eq(did.tracks, 2, "record: 2 objects");
    test::check_eq(count(db, "SELECT COUNT(*) FROM frame_set"), 1L,
        "record: 1 frame set");
    const Db_rows set = db.query("SELECT label, field, rig, night, filter,"
        " exposure_s, frames, solved, objects, positions, scatter_ratio,"
        " clock_s, clock_sigma_s, known_sha256, program FROM frame_set");
    const auto &s = set.rows.at(0);
    test::check_eq(*s[0], night.label, "record: label");
    test::check_eq(*s[1], std::string("Test field"), "record: field");
    test::check_eq(*s[2], std::string("rig-a"), "record: rig");
    test::check_eq(*s[3], std::string("2026-04-07"), "record: night");
    test::check_eq(*s[4], std::string("CLEAR"), "record: filter");
    test::check_eq(std::atof(s[5]->c_str()), 300.0, "record: exposure");
    test::check_eq(*s[6], std::string("3"), "record: frame count");
    test::check_eq(*s[7], std::string("2"), "record: solved count");
    test::check_eq(*s[8], std::string("2"), "record: objects");
    test::check_eq(*s[9], std::string("5"), "record: kept positions");
    test::check_eq(std::atof(s[10]->c_str()), 1.17, "record: ratio");
    test::check_eq(std::atof(s[11]->c_str()), -0.6, "record: clock");
    test::check_eq(std::atof(s[12]->c_str()), 2.7, "record: clock sigma");
    test::check_eq(*s[13], std::string(64, 'k'), "record: KNOWN checksum");
    test::check_eq(*s[14], std::string("objectica test"), "record: program");

    test::check_eq(count(db, "SELECT COUNT(*) FROM frame"), 3L,
        "record: 3 frame rows");
    test::check_eq(count(db,
        "SELECT COUNT(*) FROM frame WHERE timing_suspect = 1"), 1L,
        "record: 1 frame with suspect timing");
    test::check_eq(*db.one("SELECT size_bytes FROM frame WHERE name ="
        " 'f2.fits'"), std::string("1002"), "record: a frame's size");
    test::check_eq(count(db, "SELECT COUNT(*) FROM solution WHERE solved = 1"),
        2L, "record: 2 solutions");
    const Db_rows refused = db.query("SELECT s.reason, s.table_path,"
        " s.scale_arcsec FROM solution s JOIN frame f ON f.id = s.frame_id"
        " WHERE f.name = 'f2.fits'");
    test::check_eq(*refused.rows.at(0)[0],
        std::string("the stars are doubled"), "record: the refusal's reason");
    test::check(!refused.rows.at(0)[1].has_value() &&
        !refused.rows.at(0)[2].has_value(),
        "record: an unsolved frame has no table and no scale");
    test::check_eq(std::atof(db.one("SELECT s.scale_arcsec FROM solution s"
        " JOIN frame f ON f.id = s.frame_id WHERE f.name = 'f0.fits'")
        ->c_str()), 0.597, "record: a solution's scale");
    test::check_eq(*db.one("SELECT s.table_sha256 FROM solution s"
        " JOIN frame f ON f.id = s.frame_id WHERE f.name = 'f1.fits'"),
        std::string(64, 'b'), "record: a table's checksum");

    // Rows 0 to 3 name the tables of frames 0 and 1; rows 4 and 5 name a
    // table no frame of the night has.
    test::check_eq(count(db, "SELECT COUNT(*) FROM known_position k"
        " JOIN frame f ON f.id = k.frame_id"
        " WHERE f.name = CONCAT(SUBSTRING_INDEX(k.frame, '.', 1), '.fits')"),
        4L, "record: rows tied to the frame their table belongs to");
    test::check_eq(count(db,
        "SELECT COUNT(*) FROM known_position WHERE frame_id IS NULL"), 2L,
        "record: rows of an unknown table tied to no frame");
    test::check_eq(std::atof(db.one("SELECT `pred_ra` FROM known_position"
        " WHERE `mjd` = 4")->c_str()), 4.01, "record: a number as it was");
    test::check_eq(count(db, "SELECT COUNT(*) FROM known_position"
        " WHERE `res_along` IS NULL"), 1L,
        "record: not-a-number becomes NULL");
    test::check_eq(*db.one("SELECT `outcome` FROM known_position"
        " WHERE `mjd` = 3"), std::string("not found"), "record: a word");

    // Object 00001 has rows 0, 2, 4, all kept: residuals along 0.1, 0.3,
    // 0.5 (mean 0.3, scatter 0.2) and across -0.05, -0.15, -0.25.
    const Db_rows one = db.query("SELECT predicted, found, kept, judged,"
        " pred_v, rate, mean_along, rms_along, mean_across, rms_across,"
        " neo, numbered, `name` FROM track WHERE `object` = '00001'");
    const auto &a = one.rows.at(0);
    test::check_eq(*a[0], std::string("3"), "track: predicted");
    test::check_eq(*a[1], std::string("3"), "track: found");
    test::check_eq(*a[2], std::string("3"), "track: kept");
    test::check_eq(*a[3], std::string("1"), "track: judged");
    test::check_eq(std::atof(a[4]->c_str()), 15.0, "track: V");
    test::check_eq(std::atof(a[5]->c_str()), 0.5, "track: rate");
    test::check(std::fabs(std::atof(a[6]->c_str()) - 0.3) < 1e-12,
        "track: mean along");
    test::check(std::fabs(std::atof(a[7]->c_str()) - 0.2) < 1e-12,
        "track: scatter along, about the mean");
    test::check(std::fabs(std::atof(a[8]->c_str()) + 0.15) < 1e-12,
        "track: mean across");
    test::check(std::fabs(std::atof(a[9]->c_str()) - 0.1) < 1e-12,
        "track: scatter across");
    test::check_eq(*a[10], std::string("0"), "track: not near-Earth");
    test::check_eq(*a[11], std::string("1"), "track: numbered");
    test::check_eq(*a[12], std::string("(1)"), "track: name");
    // Object K24A01B has rows 1, 3, 5; row 3 was not found and not kept.
    const Db_rows two = db.query("SELECT predicted, found, kept, mean_along,"
        " neo, numbered FROM track WHERE `object` = 'K24A01B'");
    const auto &b = two.rows.at(0);
    test::check_eq(*b[0], std::string("3"), "track 2: predicted");
    test::check_eq(*b[1], std::string("2"), "track 2: found");
    test::check_eq(*b[2], std::string("2"), "track 2: kept");
    test::check(std::fabs(std::atof(b[3]->c_str()) - 0.4) < 1e-12,
        "track 2: mean along of the kept rows only");
    test::check_eq(*b[4], std::string("1"), "track 2: near-Earth");
    test::check_eq(*b[5], std::string("0"), "track 2: not numbered");
}

// Recording again replaces; a failure leaves the earlier record whole; a
// second night stands beside the first; the list is newest first.
void
test_replace_and_list(Database &db)
{
    Night night = invented_night();
    night.frames.pop_back();
    night.known.resize(2);
    const Night_recorded did = record_night(db, night);
    test::check(did.replaced, "replace: the night was on record");
    test::check_eq(count(db, "SELECT COUNT(*) FROM frame_set"), 1L,
        "replace: still 1 frame set");
    test::check_eq(count(db, "SELECT COUNT(*) FROM frame"), 2L,
        "replace: the old frames are gone");
    test::check_eq(count(db, "SELECT COUNT(*) FROM solution"), 2L,
        "replace: and their solutions");
    test::check_eq(count(db, "SELECT COUNT(*) FROM known_position"), 2L,
        "replace: and the old rows");
    test::check_eq(count(db, "SELECT COUNT(*) FROM track"), 2L,
        "replace: 2 objects of 1 row each");
    test::check(!db.one("SELECT rms_along FROM track WHERE `object` ="
        " '00001'").has_value(), "replace: 1 position has no scatter");

    // A row the table cannot hold makes the whole record fail, and what
    // was there before stays.
    Night bad = invented_night();
    bad.known[5].text["object"] = std::string(40, 'x');
    test::check(throws<Db_error>([&] {
        record_night(db, bad);
    }), "failure: a row that does not fit throws");
    test::check_eq(count(db, "SELECT COUNT(*) FROM frame"), 2L,
        "failure: the earlier frames are still there");
    test::check_eq(count(db, "SELECT COUNT(*) FROM known_position"), 2L,
        "failure: and the earlier rows");
    test::check_eq(*db.one("SELECT 1"), std::string("1"),
        "failure: the connection is usable afterward");

    Night empty = invented_night();
    empty.frames.clear();
    test::check(throws<std::invalid_argument>([&] {
        record_night(db, empty);
    }), "a night with no frame is refused");
    empty = invented_night();
    empty.label.clear();
    test::check(throws<std::invalid_argument>([&] {
        record_night(db, empty);
    }), "a night with no label is refused");

    // A later night with no known objects measured.
    Night later = invented_night();
    later.night = "2026-04-09";
    later.label = night_label(later.field, later.night, later.filter,
        later.rig);
    later.known.clear();
    later.known_path.clear();
    later.known_sha256.clear();
    later.scatter_ratio = k_not_a_number;
    test::check(!record_night(db, later).replaced, "a second night is new");
    const std::vector<Night_listed> nights = list_nights(db);
    test::check_eq(nights.size(), std::size_t(2), "list: 2 nights");
    test::check_eq(nights[0].night, std::string("2026-04-09"),
        "list: newest first");
    test::check_eq(nights[0].objects, -1,
        "list: -1 objects when none were measured");
    test::check(std::isnan(nights[0].scatter_ratio),
        "list: no ratio when none was measured");
    test::check_eq(nights[0].frames, 3, "list: frames");
    test::check_eq(nights[0].solved, 2, "list: solved");
    test::check_eq(nights[1].objects, 2, "list: objects");
    test::check_eq(nights[1].positions, 2, "list: kept positions");
    test::check_eq(nights[1].scatter_ratio, 1.17, "list: ratio");
    test::check_eq(nights[1].field, std::string("Test field"), "list: field");
    test::check_eq(nights[1].rig, std::string("rig-a"), "list: rig");
    test::check(!nights[1].recorded_at.empty(), "list: when recorded");

    // Forgetting a night takes everything that hangs on it and leaves the
    // other night alone.
    test::check(!forget_night(db, "no_such_label"),
        "forget: an unknown label is reported");
    test::check(forget_night(db, later.label), "forget: a known label");
    test::check_eq(count(db, "SELECT COUNT(*) FROM frame_set"), 1L,
        "forget: the other night stays");
    test::check_eq(count(db, "SELECT COUNT(*) FROM frame"), 2L,
        "forget: only the other night's frames are left");
    test::check_eq(count(db, "SELECT COUNT(*) FROM known_position"), 2L,
        "forget: and its rows");
    test::check(forget_night(db, night.label), "forget: the other night");
    for (const char *table : {"frame", "solution", "known_position",
        "track"}) {
        test::check_eq(count(db, std::string("SELECT COUNT(*) FROM ") +
            table), 0L, std::string("cascade: ") + table + " emptied");
    }
}

// A file on disk with this text.
void
write_file(const std::string &path, const std::string &text)
{
    std::ofstream out(path, std::ios::binary);
    out << text;
}

// Recorded files are compared with the disk: unchanged ones pass; a table
// changed, a table gone, a table recorded with no checksum, a KNOWN table
// changed and a frame of another size are each reported.
void
test_check_files(Database &db, const std::string &work)
{
    db.execute("DELETE FROM frame_set");
    Night night = invented_night();
    for (int i = 0; i < 3; ++i) {
        Night_frame &f = night.frames[static_cast<std::size_t>(i)];
        f.path = work + "/nst_frame" + std::to_string(i) + ".fits";
        write_file(f.path, std::string(100 + i, 'p'));
        f.size_bytes = 100 + i;
        if (i < 2) {
            f.table_path = work + "/nst_f" + std::to_string(i) + ".sky.fits";
            write_file(f.table_path, "table " + std::to_string(i));
            f.table_sha256 = sha256_of_file(f.table_path);
        }
    }
    night.known_path = work + "/nst_known.fits";
    write_file(night.known_path, "known");
    night.known_sha256 = sha256_of_file(night.known_path);
    record_night(db, night);

    Files_checked found = check_recorded_files(db);
    test::check_eq(found.tables, 2, "check: 2 tables looked at");
    test::check_eq(found.known, 1, "check: 1 KNOWN table");
    test::check_eq(found.frames, 3, "check: 3 frames");
    test::check(found.problems.empty(), "check: nothing wrong at first");

    write_file(night.frames[0].table_path, "table 0, edited");
    found = check_recorded_files(db);
    test::check_eq(found.problems.size(), std::size_t(1),
        "check: a changed table is reported");
    test::check(found.problems.size() == 1 &&
        found.problems[0].kind == "table" &&
        found.problems[0].problem == "changed" &&
        found.problems[0].path == night.frames[0].table_path &&
        found.problems[0].night == night.label,
        "check: with its kind, path and night");

    std::remove(night.frames[1].table_path.c_str());
    write_file(night.known_path, "known, edited");
    write_file(night.frames[2].path, std::string(50, 'p'));
    std::remove(night.frames[1].path.c_str());
    found = check_recorded_files(db);
    int missing_table = 0, changed_known = 0, resized = 0, missing_frame = 0;
    for (const File_problem &p : found.problems) {
        missing_table += p.kind == "table" && p.problem == "missing";
        changed_known += p.kind == "KNOWN table" && p.problem == "changed";
        resized += p.kind == "frame" && p.problem == "changed in size";
        missing_frame += p.kind == "frame" && p.problem == "missing";
    }
    test::check_eq(found.problems.size(), std::size_t(5),
        "check: 5 things wrong now");
    test::check_eq(missing_table, 1, "check: a table that is gone");
    test::check_eq(changed_known, 1, "check: a changed KNOWN table");
    test::check_eq(resized, 1, "check: a frame of another size");
    test::check_eq(missing_frame, 1, "check: a frame that is gone");

    // A table recorded with no checksum cannot be vouched for.
    write_file(night.frames[0].table_path, "table 0");
    db.execute("UPDATE solution SET table_sha256 = NULL"
        " WHERE table_path = ?", {night.frames[0].table_path});
    found = check_recorded_files(db);
    int unvouched = 0;
    for (const File_problem &p : found.problems) {
        unvouched += p.problem == "recorded with no checksum";
    }
    test::check_eq(unvouched, 1, "check: a table with no checksum");

    for (const Night_frame &f : night.frames) {
        std::remove(f.path.c_str());
        std::remove(f.table_path.c_str());
    }
    std::remove(night.known_path.c_str());
    db.execute("DELETE FROM frame_set");
}

}  // namespace

// Runs the reading tests always, and the recording tests when OBJ_TEST_DB
// names a database whose name ends in "_test". The argument is a folder to
// write small files in.
int
main(int argc, char **argv)
{
    const std::string work = argc > 1 ? argv[1] : ".";
    test_solution();
    test_known_rows();
    test_label();
    test_one_sequence();

    const char *spec = std::getenv("OBJ_TEST_DB");
    if (spec == nullptr || *spec == '\0') {
        std::printf("night_store_test: OBJ_TEST_DB is not set; the tests "
            "that need a database server were skipped\n");
        return test::test_result();
    }
    try {
        const Db_config config = parse_db_spec(spec);
        const std::string &name = config.database;
        if (name.size() < 5 || name.substr(name.size() - 5) != "_test") {
            std::fprintf(stderr, "night_store_test: the database '%s' does "
                "not end in _test; refusing to empty it\n", name.c_str());
            return 1;
        }
        Database db(config);
        empty_database(db);
        migrate(db);
        test_record(db);
        test_replace_and_list(db);
        test_check_files(db, work);
        empty_database(db);
    } catch (const std::exception &e) {
        test::check(false, std::string("unexpected: ") + e.what());
    }
    return test::test_result();
}
