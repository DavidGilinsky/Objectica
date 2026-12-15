// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/settings.hpp
// Purpose:       The installation's settings that a person changes through
//                the review pages, each change recorded.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// So far there is 1: "mpc.live_enabled", the first of the 2 locks
// requirement R-508 puts on the Minor Planet Center's live endpoint. It is
// off unless a person turned it on: a database with no row for it reads as
// off. Every change writes a row of the audit trail with who made it.
#pragma once

#include <string>
#include <vector>

#include "database.hpp"

namespace objectica {

// The name of the setting that enables live submission.
constexpr const char *k_setting_live = "mpc.live_enabled";

// The names of the settings that exist.
const std::vector<std::string> &setting_names();

// True when the setting is on. A setting never set, and a name that is no
// setting, are off.
bool setting_on(Database &db, const std::string &name);

// Turns a setting on or off, records who did, and writes an audit row, in
// 1 transaction. Throws std::invalid_argument for a name that is no
// setting or an empty user.
void set_setting(Database &db, const std::string &name, bool on,
    const std::string &user);

// Who last changed the setting and when, as "name at time"; empty when it
// was never set.
std::string setting_changed(Database &db, const std::string &name);

}  // namespace objectica
