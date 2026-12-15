// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/accounts_test.cpp
// Purpose:       Tests of users, passwords, sessions, review decisions and
//                the audit trail.
// Created:       2026-12-15
// Last Modified: 2026-12-15
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The tests that need a server run only when OBJ_TEST_DB names a database
// whose name ends in "_test"; they empty it. Passwords here are stored
// with 1000 iterations, not the 600000 of real use, so the tests take a
// moment and not minutes. Every name and password is invented.

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "accounts.hpp"
#include "database.hpp"
#include "migrations.hpp"
#include "night_store.hpp"
#include "review_store.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

const long k_fast = 1000;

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

// A stored password checks against its own password and no other; 2
// stored forms of 1 password differ; a stored form that is damaged checks
// against nothing.
void
test_passwords()
{
    const std::string stored = hash_password("correct horse battery", k_fast);
    test::check(stored.rfind("pbkdf2-sha256$1000$", 0) == 0,
        "hash: the form names the function and the count");
    test::check_eq(stored.size(), std::string("pbkdf2-sha256$1000$").size() +
        32 + 1 + 64, "hash: 16 bytes of salt and 32 of key, in hex");
    test::check(password_matches("correct horse battery", stored),
        "hash: the password matches");
    test::check(!password_matches("correct horse batterz", stored),
        "hash: another password does not");
    test::check(!password_matches("", stored), "hash: nor an empty one");
    test::check(stored != hash_password("correct horse battery", k_fast),
        "hash: a fresh salt each time");
    test::check(password_matches("x", hash_password("x", 1)),
        "hash: the count stored is the count used to check");
    // The stored count governs: the same salt and key under another
    // count no longer match.
    std::string other = stored;
    other.replace(other.find("$1000$"), 6, "$1001$");
    test::check(!password_matches("correct horse battery", other),
        "hash: a changed count does not match");
    for (const char *broken : {"", "plain", "pbkdf2-sha256$", "pbkdf2-sha256$5",
        "pbkdf2-sha256$5$00", "pbkdf2-sha256$x$00$00",
        "pbkdf2-sha256$0$00$00", "pbkdf2-sha256$5$zz$00",
        "pbkdf2-sha256$5$00$0", "pbkdf2-sha256$5$00$", "md5$5$00$00",
        "pbkdf2-sha256$-3$00$00"}) {
        test::check(!password_matches("anything", broken),
            std::string("hash: unreadable form matches nothing: '") + broken +
            "'");
    }

    test::check(user_name_fault("reviewer.1_a-b").empty(), "name: allowed");
    for (const char *bad : {"", "has space", "semi;colon", "quote'", "a/b",
        "caf\xc3\xa9"}) {
        test::check(!user_name_fault(bad).empty(),
            std::string("name refused: '") + bad + "'");
    }
    test::check(!user_name_fault(std::string(61, 'a')).empty(),
        "name: 61 characters refused");
    test::check(user_name_fault(std::string(60, 'a')).empty(),
        "name: 60 characters allowed");
    test::check(!password_fault("123456789").empty(),
        "password: 9 characters refused");
    test::check(password_fault("1234567890").empty(),
        "password: 10 characters allowed");
    test::check(!password_fault(std::string(1025, 'p')).empty(),
        "password: over 1024 characters refused");
}

// Drops every table of the test database.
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

// The count a statement gives.
long
count(Database &db, const std::string &statement)
{
    return std::atol(db.one(statement).value_or("-1").c_str());
}

// Users are added, listed and removed; a login gives a token only for the
// right name and password; a session lasts until it is closed, unused for
// 12 hours, or 7 days old; a new password closes the user's sessions; and
// the database never holds the password or the token.
void
test_users_and_sessions(Database &db)
{
    add_user(db, "ada", "the first password", k_fast);
    add_user(db, "grace", "another password!", k_fast);
    test::check(throws<std::invalid_argument>([&db] {
        add_user(db, "ada", "yet another password", k_fast);
    }), "users: a name already taken is refused");
    test::check(throws<std::invalid_argument>([&db] {
        add_user(db, "has space", "long enough password", k_fast);
    }), "users: a bad name is refused");
    test::check(throws<std::invalid_argument>([&db] {
        add_user(db, "bob", "short", k_fast);
    }), "users: a short password is refused");
    test::check_eq(count(db, "SELECT COUNT(*) FROM user"), 2L,
        "users: 2 on record");
    test::check_eq(count(db, "SELECT COUNT(*) FROM user WHERE password_hash"
        " LIKE '%first password%'"), 0L,
        "users: the password itself is not stored");

    test::check(!log_in(db, "ada", "not the password").has_value(),
        "login: a wrong password gives nothing");
    test::check(!log_in(db, "nobody", "the first password").has_value(),
        "login: an unknown name gives nothing");
    test::check(!log_in(db, "ada", "").has_value(),
        "login: an empty password gives nothing");
    test::check(!log_in(db, "grace", "the first password").has_value(),
        "login: another user's password gives nothing");
    test::check_eq(count(db, "SELECT COUNT(*) FROM session"), 0L,
        "login: a refused login opens no session");
    const std::optional<std::string> token =
        log_in(db, "ada", "the first password");
    test::check(token.has_value() && token->size() == 64,
        "login: a token of 64 hexadecimal digits");
    if (!token) {
        return;
    }
    test::check(*token != *log_in(db, "ada", "the first password"),
        "login: each session has its own token");
    test::check_eq(count(db, "SELECT COUNT(*) FROM session WHERE"
        " token_sha256 = '" + *token + "'"), 0L,
        "sessions: the token itself is not stored");
    test::check_eq(*session_user(db, *token), std::string("ada"),
        "sessions: the token names its user");
    test::check(!session_user(db, std::string(64, '0')).has_value(),
        "sessions: an unknown token names nobody");
    for (const char *odd : {"", "short", "' OR '1'='1"}) {
        test::check(!session_user(db, odd).has_value(),
            std::string("sessions: not a token: '") + odd + "'");
    }
    const std::vector<User_listed> users = list_users(db);
    test::check(users.size() == 2 && users[0].name == "ada" &&
        users[0].sessions == 2 && users[1].sessions == 0,
        "users: listed by name with their open sessions");

    // Unused for more than 12 hours: over. Using a session keeps it open.
    db.execute("UPDATE session SET last_seen_at = UTC_TIMESTAMP() -"
        " INTERVAL 11 HOUR");
    test::check(session_user(db, *token).has_value(),
        "sessions: open after 11 hours unused");
    test::check_eq(count(db, "SELECT COUNT(*) FROM session WHERE"
        " last_seen_at > UTC_TIMESTAMP() - INTERVAL 1 MINUTE"), 1L,
        "sessions: being used marks it as used now");
    db.execute("UPDATE session SET last_seen_at = UTC_TIMESTAMP() -"
        " INTERVAL 13 HOUR");
    test::check(!session_user(db, *token).has_value(),
        "sessions: over after 13 hours unused");
    // 7 days old: over, however lately used.
    db.execute("UPDATE session SET last_seen_at = UTC_TIMESTAMP(),"
        " created_at = UTC_TIMESTAMP() - INTERVAL 6 DAY");
    test::check(session_user(db, *token).has_value(),
        "sessions: open at 6 days old");
    db.execute("UPDATE session SET created_at = UTC_TIMESTAMP() -"
        " INTERVAL 8 DAY");
    test::check(!session_user(db, *token).has_value(),
        "sessions: over at 8 days old");
    test::check_eq(list_users(db)[0].sessions, 0,
        "users: sessions that are over are not counted");
    test::check_eq(remove_expired_sessions(db), 2L,
        "sessions: the 2 that are over are removed");

    const std::string a = *log_in(db, "ada", "the first password");
    const std::string g = *log_in(db, "grace", "another password!");
    test::check(log_out(db, a), "logout: closes the session");
    test::check(!log_out(db, a), "logout: once");
    test::check(!session_user(db, a).has_value(),
        "logout: the token names nobody afterward");
    test::check(session_user(db, g).has_value(),
        "logout: another user's session is untouched");

    const std::string a2 = *log_in(db, "ada", "the first password");
    test::check(set_password(db, "ada", "a second password", k_fast),
        "password: set");
    test::check(!session_user(db, a2).has_value(),
        "password: setting it closes the user's sessions");
    test::check(session_user(db, g).has_value(),
        "password: and nobody else's");
    test::check(!log_in(db, "ada", "the first password").has_value(),
        "password: the old one no longer works");
    test::check(log_in(db, "ada", "a second password").has_value(),
        "password: the new one does");
    test::check(!set_password(db, "nobody", "a long password", k_fast),
        "password: an unknown user is reported");
    test::check(throws<std::invalid_argument>([&db] {
        set_password(db, "ada", "short", k_fast);
    }), "password: a short one is refused");

    test::check(remove_user(db, "grace"), "users: removed");
    test::check(!remove_user(db, "grace"), "users: once");
    test::check(!session_user(db, g).has_value(),
        "users: a removed user's session is over");
    test::check_eq(count(db, "SELECT COUNT(*) FROM session s JOIN user u"
        " ON u.id = s.user_id WHERE u.name = 'grace'"), 0L,
        "users: and its row is gone");
}

// A night of 1 solved frame and 1 object found in it.
Night
small_night()
{
    Night n;
    n.field = "Field R";
    n.rig = "rig-r";
    n.night = "2026-04-07";
    n.filter = "CLEAR";
    n.label = night_label(n.field, n.night, n.filter, n.rig);
    n.program = "objectica test";
    Night_frame f;
    f.name = "f0.fits";
    f.table_name = "f0.sky.fits";
    f.table_path = "/invented/f0.sky.fits";
    f.table_sha256 = std::string(64, 'a');
    f.solution.solved = true;
    n.frames.push_back(f);
    Known_row row;
    for (const std::string &c : known_text_columns()) {
        row.text[c] = "";
    }
    for (const std::string &c : known_number_columns()) {
        row.number[c] = k_not_a_number;
    }
    row.text["object"] = "00007";
    row.text["name"] = "(7)";
    row.text["frame"] = "f0.sky.fits";
    row.text["outcome"] = "found";
    row.number["kept"] = 1.0;
    row.number["judged"] = 1.0;
    row.number["neo"] = 0.0;
    row.number["numbered"] = 1.0;
    n.known.push_back(row);
    n.known_path = "/invented/known.fits";
    n.known_sha256 = std::string(64, 'k');
    return n;
}

// A decision is recorded with who made it and an audit row; the latest
// about a thing stands; an unknown id is reported; a request with a fault
// is refused; and recording the night again is refused while decisions
// are on record, unless told to discard them.
void
test_reviews(Database &db)
{
    record_night(db, small_night());
    const long long track = std::atoll(
        db.one("SELECT id FROM track")->c_str());
    const long long position = std::atoll(
        db.one("SELECT id FROM known_position")->c_str());
    const long long set = std::atoll(db.one("SELECT id FROM frame_set")
        ->c_str());
    const long audits = count(db, "SELECT COUNT(*) FROM audit");

    Review_request r;
    r.kind = "track";
    r.id = track;
    r.decision = "accept";
    r.note = "clean; it's fine";
    r.user = "ada";
    test::check(review_request_fault(r).empty(), "review: a good request");
    const std::optional<long long> done = record_review(db, r);
    test::check(done && *done == set, "review: recorded, with its night");
    test::check_eq(review_count(db, set), 1L, "review: 1 on record");
    const Db_rows row = db.query("SELECT track_id, known_position_id,"
        " decision, note, user_name FROM review");
    test::check(*row.rows.at(0)[0] == std::to_string(track) &&
        !row.rows.at(0)[1].has_value(), "review: about the track");
    test::check_eq(*row.rows.at(0)[2], std::string("accept"),
        "review: the decision");
    test::check_eq(*row.rows.at(0)[3], std::string("clean; it's fine"),
        "review: the note, quote and all");
    test::check_eq(*row.rows.at(0)[4], std::string("ada"), "review: who");
    test::check_eq(count(db, "SELECT COUNT(*) FROM audit"), audits + 1,
        "review: 1 audit row");
    const Db_rows audited = db.query("SELECT who, action, record, detail"
        " FROM audit ORDER BY id DESC LIMIT 1");
    test::check(*audited.rows.at(0)[0] == "ada" &&
        *audited.rows.at(0)[1] == "accept track" &&
        audited.rows.at(0)[2]->find("00007") != std::string::npos &&
        *audited.rows.at(0)[3] == "clean; it's fine",
        "review: the audit row says who did what to which object");

    r.kind = "position";
    r.id = position;
    r.decision = "reject";
    r.note = "";
    test::check(record_review(db, r).has_value(),
        "review: a position's decision");
    r.decision = "clear";
    record_review(db, r);
    test::check_eq(review_count(db, set), 3L,
        "review: every decision is kept as history");
    test::check_eq(*db.one("SELECT decision FROM review WHERE"
        " known_position_id IS NOT NULL ORDER BY id DESC LIMIT 1"),
        std::string("clear"), "review: the latest is the one in force");

    r.id = 999999;
    test::check(!record_review(db, r).has_value(),
        "review: an unknown position is reported");
    r.kind = "track";
    test::check(!record_review(db, r).has_value(),
        "review: an unknown track is reported");
    test::check_eq(review_count(db, set), 3L,
        "review: and nothing is recorded for it");
    for (int fault = 0; fault < 5; ++fault) {
        Review_request bad;
        bad.kind = "track";
        bad.id = track;
        bad.decision = "accept";
        bad.user = "ada";
        if (fault == 0) {
            bad.kind = "frame";
        } else if (fault == 1) {
            bad.decision = "maybe";
        } else if (fault == 2) {
            bad.note = std::string(2001, 'n');
        } else if (fault == 3) {
            bad.user.clear();
        } else {
            bad.id = 0;
        }
        test::check(!review_request_fault(bad).empty(),
            "review: a fault is named, case " + std::to_string(fault));
        test::check(throws<std::invalid_argument>([&] {
            record_review(db, bad);
        }), "review: and the request refused, case " + std::to_string(fault));
    }

    // The audit trail cuts text longer than its columns and takes any
    // characters.
    audit(db, std::string(300, 'w'), std::string(200, 'a'),
        std::string(400, 'r'), "it's \"quoted\"; DROP TABLE audit");
    const Db_rows cut = db.query("SELECT CHAR_LENGTH(who),"
        " CHAR_LENGTH(action), CHAR_LENGTH(record), detail, program"
        " FROM audit ORDER BY id DESC LIMIT 1");
    test::check(*cut.rows.at(0)[0] == "120" && *cut.rows.at(0)[1] == "80" &&
        *cut.rows.at(0)[2] == "160", "audit: long text is cut to fit");
    test::check_eq(*cut.rows.at(0)[3],
        std::string("it's \"quoted\"; DROP TABLE audit"),
        "audit: the detail as it was given");
    test::check(cut.rows.at(0)[4]->rfind("objectica ", 0) == 0,
        "audit: the program is recorded");

    // Recording the night again would drop the decisions with the old
    // measurements: refused unless told.
    std::string said;
    try {
        record_night(db, small_night());
    } catch (const std::runtime_error &e) {
        said = e.what();
    }
    test::check(said.find("3 review decisions") != std::string::npos &&
        said.find("--discard-reviews") != std::string::npos,
        "night: recording again is refused, saying how many decisions");
    test::check_eq(review_count(db, set), 3L,
        "night: and the decisions are still there");
    test::check_eq(count(db, "SELECT COUNT(*) FROM frame_set WHERE id = " +
        std::to_string(set)), 1L, "night: with the night's record");
    const Night_recorded again = record_night(db, small_night(), true);
    test::check(again.replaced, "night: told to discard, it is recorded");
    test::check_eq(count(db, "SELECT COUNT(*) FROM review"), 0L,
        "night: and the old decisions are gone with the old measurements");
    // A night with no decisions is replaced without being told.
    test::check(record_night(db, small_night()).replaced,
        "night: with no decisions, recording again needs no telling");
    db.execute("DELETE FROM frame_set");
}

}  // namespace

// Runs the password tests always, and the rest when OBJ_TEST_DB names a
// database whose name ends in "_test".
int
main()
{
    test_passwords();
    const char *spec = std::getenv("OBJ_TEST_DB");
    if (spec == nullptr || *spec == '\0') {
        std::printf("accounts_test: OBJ_TEST_DB is not set; the tests that "
            "need a database server were skipped\n");
        return test::test_result();
    }
    try {
        const Db_config config = parse_db_spec(spec);
        const std::string &name = config.database;
        if (name.size() < 5 || name.substr(name.size() - 5) != "_test") {
            std::fprintf(stderr, "accounts_test: the database '%s' does not "
                "end in _test; refusing to empty it\n", name.c_str());
            return 1;
        }
        Database db(config);
        empty_database(db);
        migrate(db);
        test_users_and_sessions(db);
        test_reviews(db);
        empty_database(db);
    } catch (const std::exception &e) {
        test::check(false, std::string("unexpected: ") + e.what());
    }
    return test::test_result();
}
