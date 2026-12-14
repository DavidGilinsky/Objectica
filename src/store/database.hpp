// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/database.hpp
// Purpose:       A connection to the MariaDB database that holds what the
//                pipeline produced and what a person decided about it.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The only file pair that includes the MariaDB Connector/C headers. The
// rest of the program sees a connection that runs a statement and gives
// back rows of text.
//
// Values never enter a statement by being pasted into its text. A statement
// is written with a '?' for each value, and the values are given beside it;
// each is escaped by the server library for the connection's character set
// (utf8mb4, set before connecting) and quoted, or written as NULL. A '?'
// inside a quoted part of the statement is left as it is.
//
// Every failure throws Db_error. Its text names what failed and what the
// server said, and never holds the password.
#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace objectica {

// Where the database is and who asks. Either a socket path or a host and
// port; with neither, the client library's own default applies.
struct Db_config {
    std::string host;
    int port = 0;               // 0 for the server's usual port
    std::string socket;         // a Unix socket path; used when not empty
    std::string database = "objectica";
    std::string user;
    std::string password;       // never printed, never part of an error
};

// Reads "key=value;key=value" with the keys host, port, socket, database,
// user and password, as the tests' OBJ_TEST_DB gives it. Throws
// std::invalid_argument for an unknown key, a part with no '=', or a port
// that is not a number from 1 to 65535.
Db_config parse_db_spec(const std::string &spec);

// What the database layer throws.
class Db_error : public std::runtime_error {
public:
    // An error with this text.
    explicit Db_error(const std::string &what) : std::runtime_error(what) {}
};

// A value given beside a statement: text, or nothing (NULL).
using Db_value = std::optional<std::string>;

// A statement's answer: each row's fields as text, a NULL as nothing.
struct Db_rows {
    std::vector<std::string> columns;
    std::vector<std::vector<Db_value>> rows;
};

// One connection. Not shared between threads.
class Database {
public:
    // Connects, or throws Db_error saying which server and user and what
    // the server answered.
    explicit Database(const Db_config &config);
    // Closes the connection.
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    // Runs a statement that gives no rows. Returns how many rows it
    // changed. Throws Db_error when the statement fails or the number of
    // '?' does not match the number of values.
    long execute(const std::string &statement,
        const std::vector<Db_value> &values = {});
    // Runs a statement and returns its rows. Throws as execute does.
    Db_rows query(const std::string &statement,
        const std::vector<Db_value> &values = {});
    // The first field of the first row, or nothing when there is no row or
    // the field is NULL.
    Db_value one(const std::string &statement,
        const std::vector<Db_value> &values = {});

    // Starts a transaction. Statements that create or alter tables end a
    // transaction on their own (the server's rule), so a transaction
    // protects changes to rows only.
    void begin();
    // Makes the transaction's changes permanent.
    void commit();
    // Undoes the transaction's changes.
    void rollback();

    // The server's version text, as it reports it.
    std::string server_version();
    // The database this connection uses.
    const std::string &name() const { return name_; }

    // The statement with each '?' replaced by its value, escaped and
    // quoted, or NULL. Public for the tests. Throws Db_error on a count
    // mismatch.
    std::string bound(const std::string &statement,
        const std::vector<Db_value> &values);

private:
    void *handle_ = nullptr;    // a MYSQL *, kept out of this header
    std::string name_;
};

// Undoes a transaction when it goes out of scope without commit(), as when
// an exception passes through.
class Transaction {
public:
    // Begins a transaction on `db`.
    explicit Transaction(Database &db);
    // Rolls back unless commit() was called. Never throws.
    ~Transaction();
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;
    // Makes the changes permanent.
    void commit();

private:
    Database &db_;
    bool done_ = false;
};

}  // namespace objectica
