// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/api_queries.hpp
// Purpose:       What the review pages ask of the database, answered as
//                JSON text: the nights on record, 1 night, 1 object's
//                night.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Every answer is JSON in UTF-8. A column the database holds as a number
// is a JSON number, a NULL is null, and everything else is a string. Names
// are the database's column names. Units are those of the tables: degrees
// on the sky, arcseconds for residuals and uncertainties, pixels on the
// detector, seconds, magnitudes.
//
// A track and a position each carry "decision" ("accept", "reject" or
// null), "decided_by" and "decision_note": the latest decision a person
// made about it, null when there is none or it was taken back.
//
// These only read. Each throws Db_error when the database fails.
#pragma once

#include <optional>
#include <string>

#include "database.hpp"

namespace objectica {

// {"nights": [...]}: every frame set, newest night first, with its counts
// and the night's summary.
std::string nights_json(Database &db);

// {"night": {...}, "frames": [...], "tracks": [...]} for the frame set of
// that id: each frame with its solution's summary, in time order, and each
// object's summed row, brightest predicted first. Nothing when no frame
// set has that id.
std::optional<std::string> night_json(Database &db, long long id);

// {"track": {...}, "night": {...}, "positions": [...]} for the track of
// that id: the object's row in every frame of the night, in time order,
// each with the frame's name. Nothing when no track has that id.
std::optional<std::string> track_json(Database &db, long long id);

}  // namespace objectica
