// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/accounts.hpp
// Purpose:       Who may change things through the review pages: users,
//                their passwords, and the sessions a login opens.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Passwords. A password is never stored. What is stored is a key derived
// from it by PBKDF2 with HMAC-SHA-256 (src/core/pbkdf2.hpp), a random salt
// of 16 bytes and a count of iterations, written as
//     pbkdf2-sha256$<iterations>$<salt, hex>$<key, hex>
// so that the count can be raised later and old entries still checked.
// The count used for a new password is 600000, which OWASP's password
// storage guidance recommends for this function ("PBKDF2-HMAC-SHA256:
// 600,000 iterations", saved as
// evidence/m4/auth/Password_Storage_Cheat_Sheet.html, retrieved
// 2026-12-15). On the machine this was written on it takes 0.54 s.
//
// Checking a password takes that long whether or not the user exists: for
// an unknown name a key is derived all the same and thrown away, so the
// time does not say which names are real.
//
// Sessions. A login gives a token of 32 random bytes, as 64 hexadecimal
// digits. The database holds only the token's SHA-256, so a copy of the
// database does not hold anything that opens a session. A session ends
// when it is closed, when it has not been used for 12 hours, or 7 days
// after it was opened, whichever comes first.
//
// Names: 1 to 60 characters from letters, digits, '.', '_' and '-'.
// Passwords: at least 10 characters. Nothing else is asked of them.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "database.hpp"

namespace objectica {

// The iterations a new password is stored with.
constexpr long k_password_iterations = 600000;

// The stored form of a password, with a fresh random salt.
std::string hash_password(const std::string &password,
    long iterations = k_password_iterations);

// True when `password` is the one `stored` was made from. False for a
// stored form that cannot be read.
bool password_matches(const std::string &password, const std::string &stored);

// Empty when the name can be a user's; otherwise what is wrong with it.
std::string user_name_fault(const std::string &name);

// Empty when the password is long enough; otherwise what is wrong.
std::string password_fault(const std::string &password);

// Adds a user. Throws std::invalid_argument for a name or password that
// is refused or a name already taken, and Db_error when the database
// fails. `iterations` is for tests, which cannot spend half a second on
// each password.
void add_user(Database &db, const std::string &name,
    const std::string &password, long iterations = k_password_iterations);

// Gives a user another password and closes every session of theirs.
// Returns false when there is no such user; throws as add_user does.
bool set_password(Database &db, const std::string &name,
    const std::string &password, long iterations = k_password_iterations);

// Removes a user and their sessions. Returns false when there was none.
bool remove_user(Database &db, const std::string &name);

// A user, for a list.
struct User_listed {
    std::string name;
    std::string created_at;
    int sessions = 0;           // open and not expired
};

// Every user, by name.
std::vector<User_listed> list_users(Database &db);

// Checks the name and password and opens a session. Returns its token,
// or nothing when either is wrong; which is not said.
std::optional<std::string> log_in(Database &db, const std::string &name,
    const std::string &password);

// The name of the user a token belongs to, when its session is open and
// not expired; the session is then marked as used now. Nothing otherwise.
std::optional<std::string> session_user(Database &db,
    const std::string &token);

// Closes the session of a token. Returns false when there was none.
bool log_out(Database &db, const std::string &token);

// Removes the sessions that have expired; returns how many.
long remove_expired_sessions(Database &db);

}  // namespace objectica
