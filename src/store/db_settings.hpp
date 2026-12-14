// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/db_settings.hpp
// Purpose:       From the observatory file's database section to what a
//                connection needs, with the password found outside it.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The password is never in the observatory file. It is taken from the
// environment variable OBJECTICA_DB_PASSWORD when that is set, and
// otherwise from the file the section names. Such a file must not be
// readable or writable by anyone but its owner (no permission bits for
// group or others), or it is refused: a password others can read is not
// one. An account with no password needs neither.
#pragma once

#include <string>

#include "database.hpp"
#include "observatory.hpp"

namespace objectica {

// The first line of a password file, without its line end. Throws
// std::runtime_error when the file cannot be read or when group or others
// have any permission on it.
std::string read_password_file(const std::string &path);

// What to connect with. `env_password` is the value of
// OBJECTICA_DB_PASSWORD, or null when it is not set. Throws
// std::runtime_error as read_password_file does.
Db_config db_config_from(const Database_config &section,
    const char *env_password);

}  // namespace objectica
