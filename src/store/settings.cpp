// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/settings.cpp
// Purpose:       The installation's settings that a person changes through
//                the review pages, each change recorded.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "settings.hpp"

#include <algorithm>
#include <stdexcept>

#include "review_store.hpp"

namespace objectica {

// The settings that exist.
const std::vector<std::string> &
setting_names()
{
    static const std::vector<std::string> names = {k_setting_live};
    return names;
}

// On only when a row says "true".
bool
setting_on(Database &db, const std::string &name)
{
    return db.one("SELECT value FROM setting WHERE name = ?", {name})
        .value_or("false") == "true";
}

// Writes the value and the audit row together.
void
set_setting(Database &db, const std::string &name, bool on,
    const std::string &user)
{
    const std::vector<std::string> &names = setting_names();
    if (std::find(names.begin(), names.end(), name) == names.end()) {
        throw std::invalid_argument("'" + name + "' is not a setting");
    }
    if (user.empty()) {
        throw std::invalid_argument("a setting is changed by a user");
    }
    const std::string value = on ? "true" : "false";
    Transaction tx(db);
    db.execute("INSERT INTO setting (name, value, changed_by, changed_at)"
        " VALUES (?, ?, ?, UTC_TIMESTAMP()) ON DUPLICATE KEY UPDATE"
        " value = VALUES(value), changed_by = VALUES(changed_by),"
        " changed_at = VALUES(changed_at)", {name, value, user});
    audit(db, user, "setting changed", name, "now " + value);
    tx.commit();
}

// Who changed it last, and when.
std::string
setting_changed(Database &db, const std::string &name)
{
    const Db_rows rows = db.query("SELECT changed_by, changed_at FROM"
        " setting WHERE name = ?", {name});
    if (rows.rows.empty()) {
        return std::string();
    }
    return rows.rows.front().at(0).value_or("") + " at " +
        rows.rows.front().at(1).value_or("");
}

}  // namespace objectica
