// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/review_store.hpp
// Purpose:       What a person decided about a night's objects, and the
//                record of who did what.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// A decision is about a track (an object on a night) or about 1 position
// of it (the object in 1 frame), and is "accept", "reject" or "clear",
// the last taking an earlier decision back. Every decision is a new row;
// the latest about a thing is the one in force and the earlier ones stay
// as its history. Each also writes a row of the audit trail.
//
// A decision belongs to the measurement it was made about. Recording the
// night again makes new measurements, so the decisions about the old ones
// go with them; record_night refuses to do that unless told to.
#pragma once

#include <optional>
#include <string>

#include "database.hpp"

namespace objectica {

// A decision to record.
struct Review_request {
    std::string kind;       // "track" or "position"
    long long id = 0;       // the track's or the position's
    std::string decision;   // "accept", "reject" or "clear"
    std::string note;       // why; may be empty; 2000 characters at most
    std::string user;       // who decides
};

// Empty when the request can be recorded; otherwise what is wrong with
// its kind, decision, note or user.
std::string review_request_fault(const Review_request &request);

// Records the decision and an audit row, in 1 transaction. Returns the
// frame set the thing belongs to, or nothing when no track or position
// has that id. Throws std::invalid_argument for a request with a fault
// and Db_error when the database fails.
std::optional<long long> record_review(Database &db,
    const Review_request &request);

// How many decisions are on record about a night's tracks and positions.
long review_count(Database &db, long long frame_set_id);

// Adds a row to the audit trail: who did what to which record, with any
// detail. Text longer than the table's columns is cut to fit.
void audit(Database &db, const std::string &who, const std::string &action,
    const std::string &record, const std::string &detail);

}  // namespace objectica
