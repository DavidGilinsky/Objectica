// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/store_test.cpp
// Purpose:       Tests of the database layer: the connection settings, the
//                password file, statements with escaped values,
//                transactions, and the numbered steps that make the tables.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The tests that need a server run only when OBJ_TEST_DB names a database,
// as "socket=<path>;database=<name>;user=<u>;password=<p>" or with host
// and port. They drop every table in it, so they refuse any database whose
// name does not end in "_test". The others always run.
//
// usage: store_test <work folder>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>

#include <sys/stat.h>

#include "database.hpp"
#include "db_settings.hpp"
#include "migrations.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// True when calling `f` throws an exception of type E.
template <typename E, typename F>
bool
throws(F f)
{
    try {
        f();
    } catch (const E &) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

// The settings text is read key by key, and anything odd is refused.
void
test_spec()
{
    const Db_config c = parse_db_spec(
        "host=db.example;port=3307;database=obj_test;user=u;password=p=q;");
    test::check_eq(c.host, std::string("db.example"), "spec: host");
    test::check_eq(c.port, 3307, "spec: port");
    test::check_eq(c.database, std::string("obj_test"), "spec: database");
    test::check_eq(c.user, std::string("u"), "spec: user");
    test::check_eq(c.password, std::string("p=q"),
        "spec: a password may hold '='");
    test::check_eq(parse_db_spec("").database, std::string("objectica"),
        "spec: the database is objectica unless named");
    test::check(throws<std::invalid_argument>([] {
        parse_db_spec("hots=x");
    }), "spec: an unknown key is refused");
    test::check(throws<std::invalid_argument>([] {
        parse_db_spec("host");
    }), "spec: a part with no '=' is refused");
    for (const char *port : {"port=0", "port=65536", "port=12x", "port="}) {
        test::check(throws<std::invalid_argument>([port] {
            parse_db_spec(port);
        }), std::string("spec: refused: ") + port);
    }
}

// The password comes from the environment before the file, and a file
// others can reach is refused.
void
test_password(const std::string &work)
{
    const std::string path = work + "/store_test_password";
    {
        std::ofstream out(path);
        out << "from the file\nsecond line\n";
    }
    chmod(path.c_str(), 0600);
    test::check_eq(read_password_file(path), std::string("from the file"),
        "password file: the first line, without its end");

    Database_config section;
    section.name = "obj_test";
    section.user = "u";
    section.socket = "/run/x.sock";
    section.password_file = path;
    Db_config c = db_config_from(section, nullptr);
    test::check_eq(c.password, std::string("from the file"),
        "settings: the file's password when the environment has none");
    test::check_eq(c.database, std::string("obj_test"), "settings: name");
    test::check_eq(c.socket, std::string("/run/x.sock"), "settings: socket");
    c = db_config_from(section, "from the environment");
    test::check_eq(c.password, std::string("from the environment"),
        "settings: the environment's password wins");
    c = db_config_from(section, "");
    test::check_eq(c.password, std::string(),
        "settings: an empty environment value is an empty password");

    for (const mode_t mode : {0640, 0604, 0660, 0610}) {
        chmod(path.c_str(), mode);
        test::check(throws<std::runtime_error>([&path] {
            read_password_file(path);
        }), "password file: refused when group or others can reach it");
    }
    chmod(path.c_str(), 0600);
    test::check(throws<std::runtime_error>([&work] {
        read_password_file(work + "/no_such_password_file");
    }), "password file: a missing file is an error");

    Database_config bare;
    test::check_eq(db_config_from(bare, nullptr).database,
        std::string("objectica"), "settings: objectica when unnamed");
    std::remove(path.c_str());
}

// Drops every table of the test database, whatever order their links to
// each other would otherwise ask for.
void
empty_database(Database &db)
{
    db.execute("SET FOREIGN_KEY_CHECKS = 0");
    const Db_rows tables = db.query(
        "SELECT table_name FROM information_schema.tables"
        " WHERE table_schema = DATABASE()");
    for (const auto &row : tables.rows) {
        db.execute("DROP TABLE `" + *row.at(0) + "`");
    }
    db.execute("SET FOREIGN_KEY_CHECKS = 1");
}

// A wrong password fails with a message that names the server and user and
// does not hold the password.
void
test_connect_failure(Db_config config)
{
    config.password = "not-the-password-4471";
    std::string said;
    try {
        Database db(config);
    } catch (const Db_error &e) {
        said = e.what();
    }
    test::check(!said.empty(), "connect: a wrong password throws");
    test::check(said.find(config.user) != std::string::npos,
        "connect: the error names the user");
    test::check(said.find("not-the-password-4471") == std::string::npos,
        "connect: the error does not hold the password");
}

// Values go in escaped and come back as they were, whatever they hold.
void
test_values(Database &db)
{
    // utf8mb4 named here as every table of the program names it: the
    // server's own default may be a narrower set.
    db.execute("CREATE TABLE t_values (id INT PRIMARY KEY, v TEXT)"
        " DEFAULT CHARSET=utf8mb4");
    const std::string nasty[] = {
        "plain", "it's", "back\\slash", "quote\"double", "semi; DROP TABLE x",
        "question? mark", "percent % under_score", std::string("nul\0byte", 8),
        "caf\xc3\xa9 \xe2\x98\x85 \xf0\x9f\x8c\x91", "line\nbreak\ttab", "",
        "' OR '1'='1",
    };
    int id = 0;
    for (const std::string &text : nasty) {
        ++id;
        test::check_eq(db.execute("INSERT INTO t_values VALUES (?, ?)",
            {std::to_string(id), text}), 1L, "values: 1 row inserted");
        const Db_value back = db.one("SELECT v FROM t_values WHERE id = ?",
            {std::to_string(id)});
        test::check(back.has_value() && *back == text,
            "values: comes back as it went in, case " + std::to_string(id));
    }
    // Characters, not bytes, reach the table: "cafe-acute, star, new moon"
    // with its 2 blanks is 8 characters in 13 bytes. A connection that did
    // not ask for utf8mb4 stores each byte as a character of its own.
    test::check_eq(*db.one("SELECT CHAR_LENGTH(v) FROM t_values WHERE id = 9"),
        std::string("8"), "values: stored as characters, not bytes");
    test::check_eq(*db.one("SELECT @@character_set_connection"),
        std::string("utf8mb4"), "values: the connection uses utf8mb4");
    db.execute("INSERT INTO t_values VALUES (?, ?)",
        {std::string("100"), std::nullopt});
    const Db_rows row = db.query("SELECT id, v FROM t_values WHERE id = 100");
    test::check_eq(row.rows.size(), std::size_t(1), "values: the NULL row");
    test::check(!row.rows[0][1].has_value(), "values: NULL comes back as none");
    test::check_eq(row.columns.size(), std::size_t(2), "values: 2 columns");
    test::check_eq(row.columns[1], std::string("v"), "values: column names");
    test::check(!db.one("SELECT v FROM t_values WHERE id = 999").has_value(),
        "values: no row gives nothing");

    // A '?' inside quotes in the statement is text, not a place for a value.
    test::check_eq(*db.one("SELECT CONCAT('a?b', ?)", {std::string("!")}),
        std::string("a?b!"), "values: a quoted '?' is left alone");
    test::check_eq(db.bound("SELECT ?, ?", {std::string("a'b"), std::nullopt}),
        std::string("SELECT 'a\\'b', NULL"), "values: the bound text");
    test::check(throws<Db_error>([&db] {
        db.query("SELECT ?, ?", {std::string("1")});
    }), "values: too few values is an error");
    test::check(throws<Db_error>([&db] {
        db.query("SELECT ?", {std::string("1"), std::string("2")});
    }), "values: too many values is an error");
    test::check(throws<Db_error>([&db] {
        db.execute("SELEKT 1");
    }), "values: a bad statement is an error");
    // The connection still works after an error.
    test::check_eq(*db.one("SELECT 7"), std::string("7"),
        "values: usable after an error");
    test::check_eq(db.execute("UPDATE t_values SET v = 'x' WHERE id < 4"), 3L,
        "values: rows changed are counted");
    db.execute("DROP TABLE t_values");
}

// A transaction left without commit is undone; a committed one stays.
void
test_transactions(Database &db)
{
    db.execute("CREATE TABLE t_tx (id INT PRIMARY KEY) ENGINE=InnoDB");
    {
        Transaction tx(db);
        db.execute("INSERT INTO t_tx VALUES (1)");
    }
    test::check_eq(*db.one("SELECT COUNT(*) FROM t_tx"), std::string("0"),
        "transaction: undone when left without commit");
    try {
        Transaction tx(db);
        db.execute("INSERT INTO t_tx VALUES (2)");
        throw std::runtime_error("on the way");
    } catch (const std::runtime_error &) {
    }
    test::check_eq(*db.one("SELECT COUNT(*) FROM t_tx"), std::string("0"),
        "transaction: undone when an exception passes");
    {
        Transaction tx(db);
        db.execute("INSERT INTO t_tx VALUES (3)");
        tx.commit();
    }
    test::check_eq(*db.one("SELECT COUNT(*) FROM t_tx"), std::string("1"),
        "transaction: kept after commit");
    db.execute("DROP TABLE t_tx");
}

// The program's own steps: numbered from 1, applied once, recorded, and
// safe to ask for again.
void
test_migrate(Database &db)
{
    const std::vector<Migration> &steps = migrations();
    test::check(!steps.empty(), "migrate: the program has steps");
    for (std::size_t i = 0; i < steps.size(); ++i) {
        test::check_eq(steps[i].number, static_cast<int>(i) + 1,
            "migrate: steps are numbered from 1 without gaps");
        test::check(!steps[i].name.empty() && !steps[i].statements.empty(),
            "migrate: every step has a name and statements");
    }
    const int known = steps.back().number;

    Schema_state state = schema_state(db);
    test::check(!state.has_table && state.applied == 0,
        "migrate: an empty database is at no step");
    test::check_eq(state.known, known, "migrate: what the program knows");
    test::check(!state.current() && !state.newer(),
        "migrate: empty is neither current nor newer");

    // A command about to use the tables is told to make them first.
    std::string said;
    try {
        require_current(db);
    } catch (const Db_error &e) {
        said = e.what();
    }
    test::check(said.find("objectica db init") != std::string::npos,
        "require: an empty database is refused, with what to run");

    std::vector<int> done = migrate(db);
    test::check_eq(done.size(), steps.size(), "migrate: every step applied");
    require_current(db);
    test::check(true, "require: a current database is accepted");
    // One step behind, then one step ahead of the program.
    db.execute("DELETE FROM schema_version WHERE number = ?",
        {std::to_string(known)});
    if (known > 1) {
        test::check(throws<Db_error>([&db] {
            require_current(db);
        }), "require: tables a step behind are refused");
    }
    db.execute("INSERT INTO schema_version VALUES (?, 'x',"
        " UTC_TIMESTAMP(), 'test')", {std::to_string(known)});
    db.execute("INSERT INTO schema_version VALUES (?, 'from the future',"
        " UTC_TIMESTAMP(), 'test')", {std::to_string(known + 1)});
    said.clear();
    try {
        require_current(db);
    } catch (const Db_error &e) {
        said = e.what();
    }
    test::check(said.find("newer Objectica") != std::string::npos,
        "require: a newer program's database is refused");
    db.execute("DELETE FROM schema_version WHERE number = ?",
        {std::to_string(known + 1)});
    state = schema_state(db);
    test::check(state.has_table && state.current(),
        "migrate: current afterward");
    test::check_eq(*db.one("SELECT COUNT(*) FROM schema_version"),
        std::to_string(known), "migrate: a row for each step");
    test::check(db.one("SELECT program FROM schema_version WHERE number = 1")
        ->rfind("objectica ", 0) == 0, "migrate: the program is recorded");
    for (const char *table : {"setting", "audit"}) {
        test::check_eq(*db.one(
            "SELECT COUNT(*) FROM information_schema.tables"
            " WHERE table_schema = DATABASE() AND table_name = ?",
            {std::string(table)}), std::string("1"),
            std::string("migrate: step 1 made the table ") + table);
    }
    db.execute("INSERT INTO setting VALUES ('a', 'b', 'test', UTC_TIMESTAMP())");
    done = migrate(db);
    test::check(done.empty(), "migrate: nothing to do the second time");
    test::check_eq(*db.one("SELECT value FROM setting WHERE name = 'a'"),
        std::string("b"), "migrate: a second run leaves rows alone");
}

// Steps given by the test: later steps are added, an interrupted step is
// run again, a failing step stops the run with earlier ones kept, and a
// database from a newer program or with steps missing is refused untouched.
void
test_migrate_cases(Database &db)
{
    empty_database(db);
    const Migration one{1, "first", {
        "CREATE TABLE IF NOT EXISTS m_a (id INT PRIMARY KEY)"}};
    const Migration two{2, "second", {
        "CREATE TABLE IF NOT EXISTS m_b (id INT PRIMARY KEY)",
        "CREATE TABLE IF NOT EXISTS m_c (id INT PRIMARY KEY)"}};
    const Migration bad{3, "third, broken", {
        "CREATE TABLE IF NOT EXISTS m_d (id INT PRIMARY KEY)",
        "CREATE TABEL m_e (id INT)"}};
    const Migration three{3, "third", {
        "CREATE TABLE IF NOT EXISTS m_d (id INT PRIMARY KEY)",
        "CREATE TABLE IF NOT EXISTS m_e (id INT PRIMARY KEY)"}};

    // Steps not numbered from 1 without gaps are a mistake in the program,
    // refused before anything is made.
    test::check(throws<Db_error>([&] {
        migrate(db, {one, three});
    }), "cases: a gap in the program's steps is refused");
    test::check(!schema_state(db).has_table,
        "cases: and nothing was made");

    test::check_eq(migrate(db, {one}).size(), std::size_t(1),
        "cases: step 1 applied");
    std::vector<int> done = migrate(db, {one, two});
    test::check(done.size() == 1 && done[0] == 2,
        "cases: only the new step is applied");

    test::check(throws<Db_error>([&] {
        migrate(db, {one, two, bad});
    }), "cases: a failing statement throws");
    test::check_eq(*db.one("SELECT MAX(number) FROM schema_version"),
        std::string("2"), "cases: the failed step is not recorded");
    done = migrate(db, {one, two, three});
    test::check(done.size() == 1 && done[0] == 3,
        "cases: the interrupted step runs again and completes");
    test::check_eq(*db.one("SELECT COUNT(*) FROM information_schema.tables"
        " WHERE table_schema = DATABASE() AND table_name IN"
        " ('m_a', 'm_b', 'm_c', 'm_d', 'm_e')"), std::string("5"),
        "cases: every table exists");

    // A newer program's database: refused and left as it was.
    test::check(throws<Db_error>([&] {
        migrate(db, {one, two});
    }), "cases: a database from a newer program is refused");
    test::check_eq(*db.one("SELECT COUNT(*) FROM schema_version"),
        std::string("3"), "cases: and not changed");

    // A step missing from the record: not to be trusted.
    db.execute("DELETE FROM schema_version WHERE number = 2");
    test::check(throws<Db_error>([&] {
        migrate(db, {one, two, three});
    }), "cases: a record with a step missing is refused by migrate");
    test::check(throws<Db_error>([&] {
        schema_state(db);
    }), "cases: and by schema_state");

    empty_database(db);
}

// 2 connections cannot change the tables at once: the second waits for the
// lock and gives up when it does not get it.
void
test_lock(Database &db, const Db_config &config)
{
    Database other(config);
    const std::string name = "objectica_migrate_" + config.database;
    test::check_eq(*other.one("SELECT GET_LOCK(?, 0)", {name}),
        std::string("1"), "lock: the other connection takes it");
    std::string said;
    try {
        migrate(db, migrations(), 1);
    } catch (const Db_error &e) {
        said = e.what();
    }
    test::check(said.find("another program") != std::string::npos,
        "lock: migrate gives up and says why");
    test::check(!schema_state(db).has_table,
        "lock: and made nothing meanwhile");
    other.query("SELECT RELEASE_LOCK(?)", {name});
    test::check_eq(migrate(db, migrations(), 1).size(), migrations().size(),
        "lock: once released, migrate goes ahead");
    // migrate gave the lock back: another connection can take it at once.
    test::check_eq(*other.one("SELECT GET_LOCK(?, 0)", {name}),
        std::string("1"), "lock: migrate released it");
}

}  // namespace

// Runs the settings and password tests always, and the server tests when
// OBJ_TEST_DB names a database whose name ends in "_test". The argument is
// a folder to write a password file in.
int
main(int argc, char **argv)
{
    const std::string work = argc > 1 ? argv[1] : ".";
    test_spec();
    test_password(work);

    const char *spec = std::getenv("OBJ_TEST_DB");
    if (spec == nullptr || *spec == '\0') {
        std::printf("store_test: OBJ_TEST_DB is not set; the tests that "
            "need a database server were skipped\n");
        return test::test_result();
    }
    try {
        const Db_config config = parse_db_spec(spec);
        const std::string &name = config.database;
        if (name.size() < 5 || name.substr(name.size() - 5) != "_test") {
            std::fprintf(stderr, "store_test: the database '%s' does not "
                "end in _test; refusing to empty it\n", name.c_str());
            return 1;
        }
        test_connect_failure(config);
        Database db(config);
        test::check(!db.server_version().empty(), "server: has a version");
        test::check_eq(db.name(), name, "server: the database's name");
        empty_database(db);
        test_values(db);
        test_transactions(db);
        test_migrate(db);
        test_migrate_cases(db);
        test_lock(db, config);
        empty_database(db);
    } catch (const std::exception &e) {
        test::check(false, std::string("unexpected: ") + e.what());
    }
    return test::test_result();
}
