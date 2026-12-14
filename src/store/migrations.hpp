// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/migrations.hpp
// Purpose:       The database's tables, made and changed by numbered steps
//                that the program applies and records.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The schema is a list of steps, numbered from 1 with no gaps. The table
// `schema_version` holds a row for each step applied. Bringing a database
// up to date applies the steps it lacks, in order.
//
// Rules for a step, which the tests hold the list to:
//   - A step is never edited once released. A change is a new step.
//   - A step's statements can be run again without harm (CREATE TABLE IF
//     NOT EXISTS and the like), because the server ends a transaction at
//     every statement that creates or alters a table: a step interrupted
//     halfway is not undone, it is run again.
//
// 2 programs starting at once must not both apply a step, so the work is
// done under a lock the server keeps by name (GET_LOCK), given up at the
// end or when the connection closes.
//
// A database whose newest step this program does not know was made by a
// newer Objectica. It is refused and never changed.
#pragma once

#include <string>
#include <vector>

#include "database.hpp"

namespace objectica {

// One step: its number, a few words for it, and its statements in order.
struct Migration {
    int number = 0;
    std::string name;
    std::vector<std::string> statements;
};

// Every step this program knows, in order from 1.
const std::vector<Migration> &migrations();

// Where a database stands.
struct Schema_state {
    bool has_table = false;     // schema_version exists
    int applied = 0;            // the highest step recorded; 0 for none
    int known = 0;              // the highest step this program knows
    // True when applied is above known: a newer program made it.
    bool newer() const { return applied > known; }
    // True when nothing is left to apply.
    bool current() const { return applied == known; }
};

// Reads where the database stands, changing nothing. Throws Db_error when
// the recorded steps have a gap, which no run of this code can produce.
Schema_state schema_state(Database &db);

// Applies the steps the database lacks from `steps`, in order, recording
// each. Returns the numbers applied. Throws Db_error for a database made
// by a newer program, for a lock not obtained within `wait_s` seconds, or
// when a statement fails; steps before the failed one stay applied.
std::vector<int> migrate(Database &db, const std::vector<Migration> &steps,
    int wait_s = 30);

// The same with the program's own steps.
std::vector<int> migrate(Database &db);

// Throws Db_error, saying what to do, unless the database's tables are at
// the step this program knows: for a command that is about to use them.
void require_current(Database &db);

}  // namespace objectica
