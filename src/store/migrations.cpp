// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/migrations.cpp
// Purpose:       The numbered steps that make the database's tables, and
//                the code that applies and records them.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "migrations.hpp"

#include <cstdlib>

#include "objectica/version.hpp"

namespace objectica {

namespace {

// The name of the server-side lock taken while steps are applied. It
// carries the database's name, since such locks are shared by the server.
std::string
lock_name(const Database &db)
{
    return "objectica_migrate_" + db.name();
}

// Gives the lock up when it goes out of scope.
struct Lock_guard {
    Database &db;
    std::string name;
    // Releases the lock; an error is swallowed, since the server frees it
    // when the connection closes.
    ~Lock_guard()
    {
        try {
            db.query("SELECT RELEASE_LOCK(?)", {name});
        } catch (const Db_error &) {
        }
    }
};

// Text as a whole number; throws Db_error when it is not one.
int
to_int(const Db_value &value, const char *what)
{
    if (!value || value->empty()) {
        throw Db_error(std::string("database: ") + what + " is missing");
    }
    char *rest = nullptr;
    const long n = std::strtol(value->c_str(), &rest, 10);
    if (*rest != '\0') {
        throw Db_error(std::string("database: ") + what + " '" + *value +
            "' is not a number");
    }
    return static_cast<int>(n);
}

// The table that records the steps; made before the first step.
const char *const k_version_table =
    "CREATE TABLE IF NOT EXISTS schema_version ("
    " number INT NOT NULL PRIMARY KEY,"
    " name VARCHAR(120) NOT NULL,"
    " applied_at DATETIME NOT NULL,"
    " program VARCHAR(40) NOT NULL"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4";

}  // namespace

// The program's steps. Step 1 holds what every later table leans on:
// settings, and the record of who did what.
const std::vector<Migration> &
migrations()
{
    static const std::vector<Migration> steps = {
        {1, "settings and the audit trail", {
            "CREATE TABLE IF NOT EXISTS setting ("
            " name VARCHAR(120) NOT NULL PRIMARY KEY,"
            " value TEXT NOT NULL,"
            " changed_by VARCHAR(120) NOT NULL,"
            " changed_at DATETIME NOT NULL"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS audit ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " at DATETIME NOT NULL,"
            " who VARCHAR(120) NOT NULL,"
            " action VARCHAR(80) NOT NULL,"
            " record VARCHAR(160) NOT NULL,"
            " detail TEXT NOT NULL,"
            " program VARCHAR(40) NOT NULL,"
            " KEY audit_at (at)"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        }},
        // A night's results: the sequence, its frames, each frame's plate
        // solution in summary, each known object's place in each frame
        // (the KNOWN table's columns, lower case), and 1 row per object
        // for the night. Files are named by path with a checksum or, for
        // frames, their size and time of last change.
        {2, "a night: frame sets, frames, solutions, known objects", {
            "CREATE TABLE IF NOT EXISTS frame_set ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " label VARCHAR(250) NOT NULL,"
            " field VARCHAR(120) NOT NULL,"
            " rig VARCHAR(120) NOT NULL,"
            " night VARCHAR(10) NOT NULL,"
            " filter VARCHAR(60) NOT NULL,"
            " exposure_s DOUBLE NULL,"
            " frames INT NOT NULL,"
            " solved INT NOT NULL,"
            " known_path TEXT NULL,"
            " known_sha256 CHAR(64) NULL,"
            " objects INT NULL,"
            " positions INT NULL,"
            " scatter_ratio DOUBLE NULL,"
            " clock_s DOUBLE NULL,"
            " clock_sigma_s DOUBLE NULL,"
            " recorded_at DATETIME NOT NULL,"
            " program VARCHAR(40) NOT NULL,"
            " UNIQUE KEY frame_set_label (label)"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS frame ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " frame_set_id BIGINT NOT NULL,"
            " name VARCHAR(250) NOT NULL,"
            " path TEXT NULL,"
            " size_bytes BIGINT NULL,"
            " modified_at DATETIME NULL,"
            " mid_utc VARCHAR(40) NULL,"
            " exposure_s DOUBLE NULL,"
            " time_rule VARCHAR(120) NULL,"
            " timing_suspect TINYINT NOT NULL,"
            " calibrated TINYINT NOT NULL,"
            " UNIQUE KEY frame_name (frame_set_id, name),"
            " CONSTRAINT frame_set_fk FOREIGN KEY (frame_set_id)"
            "  REFERENCES frame_set (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS solution ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " frame_id BIGINT NOT NULL,"
            " solved TINYINT NOT NULL,"
            " reason TEXT NULL,"
            " table_path TEXT NULL,"
            " table_sha256 CHAR(64) NULL,"
            " ra_deg DOUBLE NULL,"
            " dec_deg DOUBLE NULL,"
            " scale_arcsec DOUBLE NULL,"
            " rotation_deg DOUBLE NULL,"
            " rms_ra_arcsec DOUBLE NULL,"
            " rms_dec_arcsec DOUBLE NULL,"
            " distortion_order INT NULL,"
            " sources INT NULL,"
            " stars_matched INT NULL,"
            " stars_fitted INT NULL,"
            " fwhm_px DOUBLE NULL,"
            " catalog VARCHAR(40) NULL,"
            " zero_point DOUBLE NULL,"
            " limiting_mag DOUBLE NULL,"
            " position_factor DOUBLE NULL,"
            " position_floor_arcsec DOUBLE NULL,"
            " UNIQUE KEY solution_frame (frame_id),"
            " CONSTRAINT solution_frame_fk FOREIGN KEY (frame_id)"
            "  REFERENCES frame (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS known_position ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " frame_set_id BIGINT NOT NULL,"
            " frame_id BIGINT NULL,"
            " `object` VARCHAR(20) NOT NULL,"
            " `name` VARCHAR(80) NULL,"
            " `frame` VARCHAR(250) NOT NULL,"
            " `utc` VARCHAR(40) NULL,"
            " `outcome` VARCHAR(40) NULL,"
            " `rig` VARCHAR(120) NULL,"
            " `catalog` VARCHAR(40) NULL,"
            " `band` VARCHAR(40) NULL,"
            " `orbit` VARCHAR(80) NULL,"
            " `mjd` DOUBLE NULL,"
            " `pred_ra` DOUBLE NULL,"
            " `pred_dec` DOUBLE NULL,"
            " `pred_x` DOUBLE NULL,"
            " `pred_y` DOUBLE NULL,"
            " `rate` DOUBLE NULL,"
            " `pa` DOUBLE NULL,"
            " `pred_v` DOUBLE NULL,"
            " `delta` DOUBLE NULL,"
            " `r` DOUBLE NULL,"
            " `phase` DOUBLE NULL,"
            " `inside` DOUBLE NULL,"
            " `row` DOUBLE NULL,"
            " `ra` DOUBLE NULL,"
            " `dec` DOUBLE NULL,"
            " `sigma_ra` DOUBLE NULL,"
            " `sigma_dec` DOUBLE NULL,"
            " `res_ra` DOUBLE NULL,"
            " `res_dec` DOUBLE NULL,"
            " `res_along` DOUBLE NULL,"
            " `res_across` DOUBLE NULL,"
            " `mag` DOUBLE NULL,"
            " `sigma_mag` DOUBLE NULL,"
            " `kept` DOUBLE NULL,"
            " `judged` DOUBLE NULL,"
            " `exptime` DOUBLE NULL,"
            " `rmsfit` DOUBLE NULL,"
            " `nstars` DOUBLE NULL,"
            " `neo` DOUBLE NULL,"
            " `numbered` DOUBLE NULL,"
            " `timesus` DOUBLE NULL,"
            " `trailed` DOUBLE NULL,"
            " `trail` DOUBLE NULL,"
            " `seeing` DOUBLE NULL,"
            " KEY known_object (frame_set_id, `object`),"
            " CONSTRAINT known_set_fk FOREIGN KEY (frame_set_id)"
            "  REFERENCES frame_set (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS track ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " frame_set_id BIGINT NOT NULL,"
            " `object` VARCHAR(20) NOT NULL,"
            " `name` VARCHAR(80) NULL,"
            " predicted INT NOT NULL,"
            " found INT NOT NULL,"
            " kept INT NOT NULL,"
            " judged TINYINT NOT NULL,"
            " pred_v DOUBLE NULL,"
            " rate DOUBLE NULL,"
            " mean_along DOUBLE NULL,"
            " mean_across DOUBLE NULL,"
            " rms_along DOUBLE NULL,"
            " rms_across DOUBLE NULL,"
            " neo TINYINT NOT NULL,"
            " numbered TINYINT NOT NULL,"
            " UNIQUE KEY track_object (frame_set_id, `object`),"
            " CONSTRAINT track_set_fk FOREIGN KEY (frame_set_id)"
            "  REFERENCES frame_set (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        }},
        // Who may change things, their open sessions, and what they
        // decided about a night's objects. A decision hangs on the night
        // it was made about and goes with it; the latest decision about a
        // track or a position is the one in force, and the earlier ones
        // stay as its history.
        {3, "users, sessions and review decisions", {
            "CREATE TABLE IF NOT EXISTS user ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " name VARCHAR(60) NOT NULL,"
            " password_hash VARCHAR(255) NOT NULL,"
            " created_at DATETIME NOT NULL,"
            " UNIQUE KEY user_name (name)"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS session ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " user_id BIGINT NOT NULL,"
            " token_sha256 CHAR(64) NOT NULL,"
            " created_at DATETIME NOT NULL,"
            " last_seen_at DATETIME NOT NULL,"
            " UNIQUE KEY session_token (token_sha256),"
            " CONSTRAINT session_user_fk FOREIGN KEY (user_id)"
            "  REFERENCES user (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS review ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " frame_set_id BIGINT NOT NULL,"
            " track_id BIGINT NULL,"
            " known_position_id BIGINT NULL,"
            " decision VARCHAR(10) NOT NULL,"
            " note TEXT NOT NULL,"
            " user_name VARCHAR(60) NOT NULL,"
            " decided_at DATETIME(3) NOT NULL,"
            " KEY review_track (track_id, id),"
            " KEY review_position (known_position_id, id),"
            " CONSTRAINT review_set_fk FOREIGN KEY (frame_set_id)"
            "  REFERENCES frame_set (id) ON DELETE CASCADE,"
            " CONSTRAINT review_track_fk FOREIGN KEY (track_id)"
            "  REFERENCES track (id) ON DELETE CASCADE,"
            " CONSTRAINT review_position_fk FOREIGN KEY (known_position_id)"
            "  REFERENCES known_position (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        }},
        // Reports built from what was accepted. A report is a record of
        // what was built and when, so it outlives the night it came from:
        // each of its positions keeps the object, frame and time as
        // words, and its link to the measured position goes empty when
        // that position is removed. The checksums are of the files as
        // written; an approval will name a report by them.
        {4, "reports and the positions in them", {
            "CREATE TABLE IF NOT EXISTS report ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " kind VARCHAR(20) NOT NULL,"
            " state VARCHAR(20) NOT NULL,"
            " errors INT NOT NULL,"
            " warnings INT NOT NULL,"
            " objects INT NOT NULL,"
            " positions INT NOT NULL,"
            " xml_path TEXT NOT NULL,"
            " xml_sha256 CHAR(64) NOT NULL,"
            " psv_path TEXT NOT NULL,"
            " psv_sha256 CHAR(64) NOT NULL,"
            " checks MEDIUMTEXT NOT NULL,"
            " built_by VARCHAR(60) NOT NULL,"
            " built_at DATETIME NOT NULL,"
            " program VARCHAR(40) NOT NULL"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS report_position ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " report_id BIGINT NOT NULL,"
            " known_position_id BIGINT NULL,"
            " night_label VARCHAR(250) NOT NULL,"
            " `object` VARCHAR(20) NOT NULL,"
            " `frame` VARCHAR(250) NOT NULL,"
            " `utc` VARCHAR(40) NOT NULL,"
            " KEY report_position_report (report_id),"
            " CONSTRAINT report_position_fk FOREIGN KEY (report_id)"
            "  REFERENCES report (id) ON DELETE CASCADE,"
            " CONSTRAINT report_known_fk FOREIGN KEY (known_position_id)"
            "  REFERENCES known_position (id) ON DELETE SET NULL"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        }},
        // A person's approval to send a report, and each sending. An
        // approval names the report by the SHA-256 of what will be sent,
        // and says which endpoint it is for. A submission records what
        // was sent, where, and what came back, as it came.
        {5, "approvals and submissions", {
            "CREATE TABLE IF NOT EXISTS approval ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " report_id BIGINT NOT NULL,"
            " purpose VARCHAR(10) NOT NULL,"
            " sha256 CHAR(64) NOT NULL,"
            " user_name VARCHAR(60) NOT NULL,"
            " approved_at DATETIME NOT NULL,"
            " program VARCHAR(40) NOT NULL,"
            " KEY approval_report (report_id),"
            " CONSTRAINT approval_report_fk FOREIGN KEY (report_id)"
            "  REFERENCES report (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
            "CREATE TABLE IF NOT EXISTS submission ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " report_id BIGINT NOT NULL,"
            " approval_id BIGINT NOT NULL,"
            " endpoint VARCHAR(10) NOT NULL,"
            " url TEXT NOT NULL,"
            " form VARCHAR(10) NOT NULL,"
            " sha256 CHAR(64) NOT NULL,"
            " sent_at DATETIME NOT NULL,"
            " received TINYINT NOT NULL,"
            " http_status INT NOT NULL,"
            " answer TEXT NOT NULL,"
            " mpc_id VARCHAR(80) NULL,"
            " error TEXT NOT NULL,"
            " user_name VARCHAR(60) NOT NULL,"
            " program VARCHAR(40) NOT NULL,"
            " KEY submission_report (report_id),"
            " CONSTRAINT submission_report_fk FOREIGN KEY (report_id)"
            "  REFERENCES report (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        }},
        // What the MPC said when asked what became of a live submission:
        // each asking is a row, kept as it was answered.
        {6, "what the MPC said of a submission", {
            "CREATE TABLE IF NOT EXISTS submission_status ("
            " id BIGINT NOT NULL AUTO_INCREMENT PRIMARY KEY,"
            " submission_id BIGINT NOT NULL,"
            " asked_at DATETIME NOT NULL,"
            " http_status INT NOT NULL,"
            " accepted TINYINT NULL,"
            " pipeline_entry_time VARCHAR(60) NULL,"
            " faults TEXT NOT NULL,"
            " answer TEXT NOT NULL,"
            " user_name VARCHAR(60) NOT NULL,"
            " KEY status_submission (submission_id, id),"
            " CONSTRAINT status_submission_fk FOREIGN KEY (submission_id)"
            "  REFERENCES submission (id) ON DELETE CASCADE"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        }},
        // An approval is for 1 address: the MPC's, or a stand-in's during
        // a rehearsal. One given before this step names none and so
        // serves for no sending; it must be given again.
        {7, "the address an approval was given for", {
            "ALTER TABLE approval ADD COLUMN IF NOT EXISTS"
            " url VARCHAR(255) NOT NULL DEFAULT ''",
        }},
    };
    return steps;
}

// Reads the recorded steps without changing anything.
Schema_state
schema_state(Database &db)
{
    Schema_state state;
    state.known = migrations().empty() ? 0 : migrations().back().number;
    const Db_value table = db.one(
        "SELECT COUNT(*) FROM information_schema.tables"
        " WHERE table_schema = DATABASE() AND table_name = ?",
        {std::string("schema_version")});
    state.has_table = to_int(table, "the table count") > 0;
    if (!state.has_table) {
        return state;
    }
    const Db_rows rows =
        db.query("SELECT COUNT(*), COALESCE(MAX(number), 0),"
        " COALESCE(MIN(number), 0) FROM schema_version");
    const int count = to_int(rows.rows.at(0).at(0), "the step count");
    state.applied = to_int(rows.rows.at(0).at(1), "the highest step");
    const int lowest = to_int(rows.rows.at(0).at(2), "the lowest step");
    if (count != 0 && (lowest != 1 || count != state.applied)) {
        throw Db_error("database: schema_version records " +
            std::to_string(count) + " steps from " + std::to_string(lowest) +
            " to " + std::to_string(state.applied) +
            "; steps are missing, and this database is not to be trusted");
    }
    return state;
}

// Applies the steps the database lacks, under the server-side lock.
std::vector<int>
migrate(Database &db, const std::vector<Migration> &steps, int wait_s)
{
    for (std::size_t i = 0; i < steps.size(); ++i) {
        if (steps[i].number != static_cast<int>(i) + 1) {
            throw Db_error("database: the steps are not numbered from 1 "
                "without gaps");
        }
    }
    const std::string name = lock_name(db);
    const Db_value got = db.one("SELECT GET_LOCK(?, ?)",
        {name, std::to_string(wait_s)});
    if (!got || *got != "1") {
        throw Db_error("database: another program is changing the tables "
            "of '" + db.name() + "'; not obtained in " +
            std::to_string(wait_s) + " s");
    }
    Lock_guard guard{db, name};

    db.execute(k_version_table);
    const Db_rows rows = db.query(
        "SELECT COUNT(*), COALESCE(MAX(number), 0) FROM schema_version");
    const int count = to_int(rows.rows.at(0).at(0), "the step count");
    const int applied = to_int(rows.rows.at(0).at(1), "the highest step");
    if (count != applied) {
        throw Db_error("database: schema_version has steps missing; "
            "nothing was changed");
    }
    const int known = static_cast<int>(steps.size());
    if (applied > known) {
        throw Db_error("database: '" + db.name() + "' is at step " +
            std::to_string(applied) + " and this program knows " +
            std::to_string(known) +
            "; it was made by a newer Objectica and was not changed");
    }
    std::vector<int> done;
    for (const Migration &step : steps) {
        if (step.number <= applied) {
            continue;
        }
        for (const std::string &statement : step.statements) {
            db.execute(statement);
        }
        db.execute("INSERT INTO schema_version"
            " (number, name, applied_at, program)"
            " VALUES (?, ?, UTC_TIMESTAMP(), ?)",
            {std::to_string(step.number), step.name,
            std::string("objectica " OBJECTICA_VERSION)});
        done.push_back(step.number);
    }
    return done;
}

// Applies the program's own steps.
std::vector<int>
migrate(Database &db)
{
    return migrate(db, migrations());
}

// Refuses a database that is newer than the program or not yet made or
// brought up to date.
void
require_current(Database &db)
{
    const Schema_state state = schema_state(db);
    if (state.newer()) {
        throw Db_error("the database '" + db.name() + "' was made by a "
            "newer Objectica; this program will not use it");
    }
    if (!state.current()) {
        throw Db_error("the tables of the database '" + db.name() +
            "' are not up to date; run 'objectica db init'");
    }
}

}  // namespace objectica
