// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/review_store.cpp
// Purpose:       What a person decided about a night's objects, and the
//                record of who did what.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "review_store.hpp"

#include <cstdlib>
#include <stdexcept>

#include "objectica/version.hpp"

namespace objectica {

// The kinds, decisions and lengths a request may have.
std::string
review_request_fault(const Review_request &request)
{
    if (request.kind != "track" && request.kind != "position") {
        return "kind is 'track' or 'position'";
    }
    if (request.decision != "accept" && request.decision != "reject" &&
        request.decision != "clear") {
        return "decision is 'accept', 'reject' or 'clear'";
    }
    if (request.note.size() > 2000) {
        return "a note is at most 2000 characters";
    }
    if (request.user.empty()) {
        return "a decision needs a user";
    }
    if (request.id < 1) {
        return "id is a whole number above 0";
    }
    return std::string();
}

// Finds the thing, then writes the decision and the audit row together.
std::optional<long long>
record_review(Database &db, const Review_request &request)
{
    const std::string fault = review_request_fault(request);
    if (!fault.empty()) {
        throw std::invalid_argument(fault);
    }
    const bool track = request.kind == "track";
    const Db_value id = std::to_string(request.id);
    const Db_rows found = db.query(track ?
        "SELECT frame_set_id, `object` FROM track WHERE id = ?" :
        "SELECT frame_set_id, CONCAT(`object`, ' in ', `frame`)"
        " FROM known_position WHERE id = ?", {id});
    if (found.rows.empty()) {
        return std::nullopt;
    }
    const Db_value set_id = found.rows.front().at(0);
    Transaction tx(db);
    db.execute("INSERT INTO review (frame_set_id, track_id,"
        " known_position_id, decision, note, user_name, decided_at)"
        " VALUES (?, ?, ?, ?, ?, ?, UTC_TIMESTAMP(3))",
        {set_id, track ? id : Db_value(), track ? Db_value() : id,
        request.decision, request.note, request.user});
    audit(db, request.user, request.decision + " " + request.kind,
        request.kind + " " + *id + ": " +
        found.rows.front().at(1).value_or(std::string()), request.note);
    tx.commit();
    return std::atoll(set_id.value_or("0").c_str());
}

// Counts the decisions that hang on a frame set.
long
review_count(Database &db, long long frame_set_id)
{
    return std::atol(db.one("SELECT COUNT(*) FROM review"
        " WHERE frame_set_id = ?", {std::to_string(frame_set_id)})
        .value_or("0").c_str());
}

// Writes the audit row, cutting each text to its column.
void
audit(Database &db, const std::string &who, const std::string &action,
    const std::string &record, const std::string &detail)
{
    db.execute("INSERT INTO audit (at, who, action, record, detail, program)"
        " VALUES (UTC_TIMESTAMP(), ?, ?, ?, ?, ?)",
        {who.substr(0, 120), action.substr(0, 80), record.substr(0, 160),
        detail.substr(0, 4000),
        std::string("objectica " OBJECTICA_VERSION)});
}

}  // namespace objectica
