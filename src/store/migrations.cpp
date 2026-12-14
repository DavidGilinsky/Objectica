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

}  // namespace objectica
