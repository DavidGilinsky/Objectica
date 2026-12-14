// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/store/database.cpp
// Purpose:       A connection to the MariaDB database: connecting, running
//                statements with their values escaped, and transactions.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "database.hpp"

#include <cstdlib>

#include <mysql.h>

namespace objectica {

namespace {

// The handle as the client library's type.
MYSQL *
my(void *handle)
{
    return static_cast<MYSQL *>(handle);
}

// "what: the server's message", for a Db_error.
std::string
failure(const std::string &what, MYSQL *handle)
{
    return what + ": " + mysql_error(handle);
}

// Frees a result set when it goes out of scope.
struct Result_guard {
    MYSQL_RES *result;
    // Frees the result, if there is one.
    ~Result_guard()
    {
        if (result != nullptr) {
            mysql_free_result(result);
        }
    }
};

// The first words of a statement, for an error message, without its values.
std::string
head_of(const std::string &statement)
{
    const std::size_t most = 60;
    std::string head = statement.substr(0, most);
    for (char &c : head) {
        if (c == '\n' || c == '\t') {
            c = ' ';
        }
    }
    return statement.size() > most ? head + "..." : head;
}

}  // namespace

// Splits "key=value;..." into a Db_config; see the header for the keys.
Db_config
parse_db_spec(const std::string &spec)
{
    Db_config config;
    std::size_t at = 0;
    while (at < spec.size()) {
        std::size_t end = spec.find(';', at);
        if (end == std::string::npos) {
            end = spec.size();
        }
        const std::string part = spec.substr(at, end - at);
        at = end + 1;
        if (part.empty()) {
            continue;
        }
        const std::size_t eq = part.find('=');
        if (eq == std::string::npos) {
            throw std::invalid_argument(
                "database: '" + part + "' is not key=value");
        }
        const std::string key = part.substr(0, eq);
        const std::string value = part.substr(eq + 1);
        if (key == "host") {
            config.host = value;
        } else if (key == "socket") {
            config.socket = value;
        } else if (key == "database") {
            config.database = value;
        } else if (key == "user") {
            config.user = value;
        } else if (key == "password") {
            config.password = value;
        } else if (key == "port") {
            char *rest = nullptr;
            const long port = std::strtol(value.c_str(), &rest, 10);
            if (value.empty() || *rest != '\0' || port < 1 || port > 65535) {
                throw std::invalid_argument(
                    "database: port '" + value + "' is not 1 to 65535");
            }
            config.port = static_cast<int>(port);
        } else {
            throw std::invalid_argument(
                "database: unknown key '" + key + "'");
        }
    }
    return config;
}

// Connects with utf8mb4 as the character set; throws Db_error on failure.
Database::Database(const Db_config &config) : name_(config.database)
{
    MYSQL *handle = mysql_init(nullptr);
    if (handle == nullptr) {
        throw Db_error("database: out of memory");
    }
    // Before connecting, so that escaping and the server agree from the
    // first statement on.
    mysql_options(handle, MYSQL_SET_CHARSET_NAME, "utf8mb4");
    const char *host = config.host.empty() ? nullptr : config.host.c_str();
    const char *socket =
        config.socket.empty() ? nullptr : config.socket.c_str();
    if (mysql_real_connect(handle, socket != nullptr ? nullptr : host,
            config.user.c_str(), config.password.c_str(),
            config.database.c_str(),
            static_cast<unsigned int>(config.port), socket, 0) == nullptr) {
        const std::string where = socket != nullptr ? config.socket :
            (config.host.empty() ? std::string("the default server") :
            config.host);
        const std::string text = "database: cannot connect to '" +
            config.database + "' at " + where + " as '" + config.user +
            "': " + mysql_error(handle);
        mysql_close(handle);
        throw Db_error(text);
    }
    handle_ = handle;
}

// Closes the connection.
Database::~Database()
{
    if (handle_ != nullptr) {
        mysql_close(my(handle_));
    }
}

// Replaces each '?' outside quotes with its value, escaped and quoted.
std::string
Database::bound(const std::string &statement,
    const std::vector<Db_value> &values)
{
    std::string out;
    out.reserve(statement.size() + 16 * values.size());
    std::size_t next = 0;
    char quote = '\0';
    for (std::size_t i = 0; i < statement.size(); ++i) {
        const char c = statement[i];
        if (quote != '\0') {
            out += c;
            if (c == '\\' && i + 1 < statement.size()) {
                out += statement[++i];
            } else if (c == quote) {
                quote = '\0';
            }
            continue;
        }
        if (c == '\'' || c == '"' || c == '`') {
            quote = c;
            out += c;
            continue;
        }
        if (c != '?') {
            out += c;
            continue;
        }
        if (next >= values.size()) {
            throw Db_error("database: more '?' than values in: " +
                head_of(statement));
        }
        const Db_value &value = values[next++];
        if (!value) {
            out += "NULL";
            continue;
        }
        std::string escaped(2 * value->size() + 1, '\0');
        const unsigned long length = mysql_real_escape_string(my(handle_),
            escaped.data(), value->data(),
            static_cast<unsigned long>(value->size()));
        if (length == static_cast<unsigned long>(-1)) {
            throw Db_error(failure("database: cannot escape a value",
                my(handle_)));
        }
        escaped.resize(length);
        out += '\'';
        out += escaped;
        out += '\'';
    }
    if (next != values.size()) {
        throw Db_error("database: more values than '?' in: " +
            head_of(statement));
    }
    return out;
}

// Runs a statement and returns the number of rows it changed.
long
Database::execute(const std::string &statement,
    const std::vector<Db_value> &values)
{
    const std::string text = bound(statement, values);
    if (mysql_real_query(my(handle_), text.data(),
            static_cast<unsigned long>(text.size())) != 0) {
        throw Db_error(failure("database: " + head_of(statement),
            my(handle_)));
    }
    // A statement that does give rows has them read and dropped, so the
    // connection is ready for the next one.
    Result_guard guard{mysql_store_result(my(handle_))};
    return static_cast<long>(mysql_affected_rows(my(handle_)));
}

// Runs a statement and returns every row as text.
Db_rows
Database::query(const std::string &statement,
    const std::vector<Db_value> &values)
{
    const std::string text = bound(statement, values);
    if (mysql_real_query(my(handle_), text.data(),
            static_cast<unsigned long>(text.size())) != 0) {
        throw Db_error(failure("database: " + head_of(statement),
            my(handle_)));
    }
    Db_rows out;
    Result_guard guard{mysql_store_result(my(handle_))};
    if (guard.result == nullptr) {
        if (mysql_field_count(my(handle_)) != 0) {
            throw Db_error(failure("database: reading the answer to " +
                head_of(statement), my(handle_)));
        }
        return out;
    }
    const unsigned int width = mysql_num_fields(guard.result);
    const MYSQL_FIELD *fields = mysql_fetch_fields(guard.result);
    for (unsigned int c = 0; c < width; ++c) {
        out.columns.emplace_back(fields[c].name);
    }
    while (MYSQL_ROW row = mysql_fetch_row(guard.result)) {
        const unsigned long *lengths = mysql_fetch_lengths(guard.result);
        std::vector<Db_value> fields_of_row;
        fields_of_row.reserve(width);
        for (unsigned int c = 0; c < width; ++c) {
            if (row[c] == nullptr) {
                fields_of_row.emplace_back(std::nullopt);
            } else {
                fields_of_row.emplace_back(std::string(row[c], lengths[c]));
            }
        }
        out.rows.push_back(std::move(fields_of_row));
    }
    return out;
}

// The first field of the first row, or nothing.
Db_value
Database::one(const std::string &statement,
    const std::vector<Db_value> &values)
{
    const Db_rows rows = query(statement, values);
    if (rows.rows.empty() || rows.rows.front().empty()) {
        return std::nullopt;
    }
    return rows.rows.front().front();
}

// Starts a transaction.
void
Database::begin()
{
    execute("START TRANSACTION");
}

// Makes the transaction's changes permanent.
void
Database::commit()
{
    execute("COMMIT");
}

// Undoes the transaction's changes.
void
Database::rollback()
{
    execute("ROLLBACK");
}

// The server's version text.
std::string
Database::server_version()
{
    return one("SELECT VERSION()").value_or(std::string());
}

// Begins a transaction on `db`.
Transaction::Transaction(Database &db) : db_(db)
{
    db_.begin();
}

// Rolls back unless committed; an error in doing so is swallowed, since a
// destructor must not throw and the server undoes an open transaction when
// the connection closes.
Transaction::~Transaction()
{
    if (done_) {
        return;
    }
    try {
        db_.rollback();
    } catch (const Db_error &) {
    }
}

// Commits, after which the destructor does nothing.
void
Transaction::commit()
{
    db_.commit();
    done_ = true;
}

}  // namespace objectica
