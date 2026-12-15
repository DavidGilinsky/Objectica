// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/accounts.cpp
// Purpose:       Users, their passwords, and the sessions a login opens.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "accounts.hpp"

#include <cstdlib>
#include <stdexcept>

#include "pbkdf2.hpp"
#include "sha256.hpp"

namespace objectica {

namespace {

const std::size_t k_salt_bytes = 16;
const std::size_t k_key_bytes = 32;
const std::size_t k_token_bytes = 32;
// A session unused for this long is over, and so is one this old.
const char *const k_idle = "INTERVAL 12 HOUR";
const char *const k_lifetime = "INTERVAL 7 DAY";

// The condition, in SQL, that a session is still open. `table` is the
// name the session table goes by in the statement, with its dot, or empty.
std::string
open_session(const std::string &table)
{
    return table + "last_seen_at > UTC_TIMESTAMP() - " + k_idle + " AND " +
        table + "created_at > UTC_TIMESTAMP() - " + k_lifetime;
}

// A stored form made from a salt nobody will be given, for spending the
// same time on an unknown user as on a known one.
const std::string &
decoy_hash()
{
    static const std::string decoy = hash_password("no such password");
    return decoy;
}

}  // namespace

// Derives the key with a fresh salt and writes the 4 parts.
std::string
hash_password(const std::string &password, long iterations)
{
    const std::string salt = random_bytes(k_salt_bytes);
    return "pbkdf2-sha256$" + std::to_string(iterations) + "$" +
        to_hex(salt) + "$" + to_hex(pbkdf2_hmac_sha256(password, salt,
        iterations, k_key_bytes));
}

// Derives the key again with the stored salt and count and compares.
bool
password_matches(const std::string &password, const std::string &stored)
{
    const std::string head = "pbkdf2-sha256$";
    if (stored.rfind(head, 0) != 0) {
        return false;
    }
    const std::size_t a = head.size();
    const std::size_t b = stored.find('$', a);
    const std::size_t c =
        b == std::string::npos ? b : stored.find('$', b + 1);
    if (b == std::string::npos || c == std::string::npos) {
        return false;
    }
    char *rest = nullptr;
    const std::string count_text = stored.substr(a, b - a);
    const long iterations = std::strtol(count_text.c_str(), &rest, 10);
    if (count_text.empty() || *rest != '\0' || iterations < 1 ||
        iterations > 100000000L) {
        return false;
    }
    try {
        const std::string salt = from_hex(stored.substr(b + 1, c - b - 1));
        const std::string key = from_hex(stored.substr(c + 1));
        if (key.empty() || key.size() > 1024) {
            return false;
        }
        return same_bytes(pbkdf2_hmac_sha256(password, salt, iterations,
            key.size()), key);
    } catch (const std::invalid_argument &) {
        return false;
    }
}

// Letters, digits, '.', '_' and '-', 1 to 60 of them.
std::string
user_name_fault(const std::string &name)
{
    if (name.empty() || name.size() > 60) {
        return "a user's name is 1 to 60 characters";
    }
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) {
            return "a user's name holds letters, digits, '.', '_' and '-' "
                "only";
        }
    }
    return std::string();
}

// At least 10 characters, and not beyond what is sensible to hash.
std::string
password_fault(const std::string &password)
{
    if (password.size() < 10) {
        return "a password is at least 10 characters";
    }
    if (password.size() > 1024) {
        return "a password is at most 1024 characters";
    }
    return std::string();
}

// Checks the name and password, then stores the derived key.
void
add_user(Database &db, const std::string &name, const std::string &password,
    long iterations)
{
    std::string fault = user_name_fault(name);
    if (fault.empty()) {
        fault = password_fault(password);
    }
    if (!fault.empty()) {
        throw std::invalid_argument(fault);
    }
    if (db.one("SELECT id FROM user WHERE name = ?", {name})) {
        throw std::invalid_argument("there is a user '" + name +
            "' already");
    }
    db.execute("INSERT INTO user (name, password_hash, created_at)"
        " VALUES (?, ?, UTC_TIMESTAMP())",
        {name, hash_password(password, iterations)});
}

// Stores another derived key and closes the user's sessions.
bool
set_password(Database &db, const std::string &name,
    const std::string &password, long iterations)
{
    const std::string fault = password_fault(password);
    if (!fault.empty()) {
        throw std::invalid_argument(fault);
    }
    const Db_value id = db.one("SELECT id FROM user WHERE name = ?", {name});
    if (!id) {
        return false;
    }
    Transaction tx(db);
    db.execute("UPDATE user SET password_hash = ? WHERE id = ?",
        {hash_password(password, iterations), *id});
    db.execute("DELETE FROM session WHERE user_id = ?", {*id});
    tx.commit();
    return true;
}

// Deletes the user; their sessions go with them.
bool
remove_user(Database &db, const std::string &name)
{
    return db.execute("DELETE FROM user WHERE name = ?", {name}) > 0;
}

// Every user with a count of their open sessions.
std::vector<User_listed>
list_users(Database &db)
{
    const Db_rows rows = db.query("SELECT u.name, u.created_at,"
        " (SELECT COUNT(*) FROM session s WHERE s.user_id = u.id AND " +
        open_session("s.") + ") FROM user u ORDER BY u.name");
    std::vector<User_listed> out;
    for (const auto &row : rows.rows) {
        User_listed u;
        u.name = row.at(0).value_or(std::string());
        u.created_at = row.at(1).value_or(std::string());
        u.sessions = std::atoi(row.at(2).value_or("0").c_str());
        out.push_back(std::move(u));
    }
    return out;
}

// Checks the password, in the same time for a name that is unknown, and
// opens a session for a right one.
std::optional<std::string>
log_in(Database &db, const std::string &name, const std::string &password)
{
    const Db_rows rows = db.query(
        "SELECT id, password_hash FROM user WHERE name = ?", {name});
    if (rows.rows.empty()) {
        password_matches(password, decoy_hash());
        return std::nullopt;
    }
    if (!password_matches(password,
            rows.rows.front().at(1).value_or(std::string()))) {
        return std::nullopt;
    }
    const std::string token = to_hex(random_bytes(k_token_bytes));
    db.execute("INSERT INTO session (user_id, token_sha256, created_at,"
        " last_seen_at) VALUES (?, ?, UTC_TIMESTAMP(), UTC_TIMESTAMP())",
        {*rows.rows.front().at(0), sha256_of(token)});
    return token;
}

// Looks the token's digest up among the open sessions and marks it used.
std::optional<std::string>
session_user(Database &db, const std::string &token)
{
    // A token is 64 hexadecimal digits; anything else is not looked up.
    if (token.size() != 2 * k_token_bytes ||
        token.find_first_not_of("0123456789abcdef") != std::string::npos) {
        return std::nullopt;
    }
    const std::string digest = sha256_of(token);
    const Db_rows rows = db.query("SELECT s.id, u.name FROM session s"
        " JOIN user u ON u.id = s.user_id WHERE s.token_sha256 = ? AND " +
        open_session("s."), {digest});
    if (rows.rows.empty()) {
        return std::nullopt;
    }
    db.execute("UPDATE session SET last_seen_at = UTC_TIMESTAMP()"
        " WHERE id = ?", {*rows.rows.front().at(0)});
    return rows.rows.front().at(1).value_or(std::string());
}

// Deletes the session of the token.
bool
log_out(Database &db, const std::string &token)
{
    return db.execute("DELETE FROM session WHERE token_sha256 = ?",
        {sha256_of(token)}) > 0;
}

// Deletes every session that is no longer open.
long
remove_expired_sessions(Database &db)
{
    return db.execute("DELETE FROM session WHERE NOT (" +
        open_session("") + ")");
}

}  // namespace objectica
