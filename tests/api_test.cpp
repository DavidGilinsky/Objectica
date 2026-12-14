// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/api_test.cpp
// Purpose:       Tests of the review server: who may ask, what each path
//                answers, and the JSON made from a recorded night.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The server runs inside the test on the loopback address, on a port the
// system picks, and is asked through the vendored cpp-httplib's client.
// The tests of real answers run only when OBJ_TEST_DB names a database
// whose name ends in "_test"; they empty it. Every value is invented.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "api_queries.hpp"
#include "database.hpp"
#include "httplib.h"
#include "json.hpp"
#include "migrations.hpp"
#include "night_store.hpp"
#include "review_server.hpp"
#include "test_util.hpp"

using namespace objectica;
using Json = nlohmann::json;

namespace {

// Only loopback addresses pass, and only this machine's own names as Host.
void
test_who_may_ask()
{
    for (const char *ok : {"127.0.0.1", "127.1.2.3", "::1", "localhost"}) {
        test::check(is_loopback_address(ok),
            std::string("loopback: ") + ok);
    }
    for (const char *no : {"0.0.0.0", "192.168.1.5", "::", "", "127.evil.com",
        "example.org", "10.0.0.1", "1127.0.0.1"}) {
        test::check(!is_loopback_address(no),
            std::string("not loopback: '") + no + "'");
    }
    for (const char *ok : {"localhost", "localhost:8765", "127.0.0.1",
        "127.0.0.1:8765", "[::1]", "[::1]:8765"}) {
        test::check(host_allowed(ok, 8765), std::string("host: ") + ok);
    }
    for (const char *no : {"evil.example", "evil.example:8765",
        "127.0.0.1:9999", "localhost:80", "", "127.0.0.1.evil.example",
        "localhost.evil.example:8765", "::1"}) {
        test::check(!host_allowed(no, 8765),
            std::string("host refused: '") + no + "'");
    }
}

// A server on a port the system picks, serving in a thread of its own
// until the object goes away.
struct Running {
    Review_server server;
    int port = 0;
    std::thread thread;
    // Binds and starts serving.
    explicit Running(std::function<std::unique_ptr<Database>()> open)
        : server(std::move(open), "objectica test")
    {
        port = server.bind("127.0.0.1", 0);
        thread = std::thread([this] {
            server.serve();
        });
        // Until it answers.
        httplib::Client client("127.0.0.1", port);
        for (int i = 0; i < 200; ++i) {
            if (client.Get("/api/health")) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    // Stops the server and waits for its thread.
    ~Running()
    {
        server.stop();
        thread.join();
    }
};

// With a database that cannot be opened: health still answers, a path that
// needs the database answers 503 with the reason, a wrong Host is refused,
// an unknown path is 404, nothing but GET is answered, and every answer is
// JSON marked not to be kept. Binding an address that is not loopback is
// refused.
void
test_without_database()
{
    Running running([]() -> std::unique_ptr<Database> {
        throw Db_error("database: invented failure");
    });
    test::check(running.port > 0, "server: has a port");
    httplib::Client client("127.0.0.1", running.port);

    auto got = client.Get("/api/health");
    test::check(got && got->status == 200, "health: 200");
    if (got) {
        const Json body = Json::parse(got->body);
        test::check(body.at("ok") == true, "health: ok");
        test::check_eq(body.at("program").get<std::string>(),
            std::string("objectica test"), "health: the program");
        test::check_eq(got->get_header_value("Content-Type"),
            std::string("application/json"), "health: JSON");
        test::check_eq(got->get_header_value("X-Content-Type-Options"),
            std::string("nosniff"), "headers: nosniff");
        test::check_eq(got->get_header_value("Cache-Control"),
            std::string("no-store"), "headers: not to be kept");
        test::check(!got->has_header("Access-Control-Allow-Origin"),
            "headers: no other site is let in");
    }
    for (const char *path : {"/api/nights", "/api/nights/1",
        "/api/tracks/1"}) {
        got = client.Get(path);
        test::check(got && got->status == 503,
            std::string("no database: 503 for ") + path);
        if (got) {
            test::check(Json::parse(got->body).at("error")
                .get<std::string>().find("invented failure") !=
                std::string::npos, "no database: the reason is given");
        }
    }
    for (const char *path : {"/", "/api", "/api/nights/abc",
        "/api/nights/-1", "/api/tracks/", "/api/nights/1/extra"}) {
        got = client.Get(path);
        test::check(got && got->status == 404,
            std::string("404 for ") + path);
        if (got) {
            test::check(Json::parse(got->body).contains("error"),
                "404: an error in JSON");
        }
    }
    got = client.Post("/api/nights", "{}", "application/json");
    test::check(got && got->status == 404, "nothing but GET is answered");
    got = client.Delete("/api/nights/1");
    test::check(got && got->status == 404, "DELETE is not answered");

    // A request made to this address under another name is refused before
    // any route, even one that needs no database.
    for (const char *host : {"evil.example", "127.0.0.1:1",
        "localhost.evil.example"}) {
        got = client.Get("/api/health", httplib::Headers{{"Host", host}});
        test::check(got && got->status == 403,
            std::string("403 for Host ") + host);
    }
    got = client.Get("/api/health", httplib::Headers{{"Host",
        "localhost:" + std::to_string(running.port)}});
    test::check(got && got->status == 200, "localhost with the port passes");

    Review_server other([]() -> std::unique_ptr<Database> {
        return nullptr;
    }, "x");
    for (const char *address : {"0.0.0.0", "192.168.0.10", "::"}) {
        bool threw = false;
        try {
            other.bind(address, 0);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, std::string("bind refused: ") + address);
    }
    bool threw = false;
    try {
        other.bind("127.0.0.1", running.port);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "bind: a port in use is an error");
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

// A night of 2 frames (the second unsolved) and 2 objects: "00007" in both
// frames, kept, and "K24A01B" in the first only, not found.
Night
invented_night(const std::string &date)
{
    Night n;
    n.field = "Field A";
    n.rig = "rig-a";
    n.night = date;
    n.filter = "CLEAR";
    n.label = night_label(n.field, n.night, n.filter, n.rig);
    n.exposure_s = 120.0;
    n.program = "objectica test";
    n.known_path = "/invented/known.fits";
    n.known_sha256 = std::string(64, 'k');
    n.scatter_ratio = 1.25;
    for (int i = 0; i < 2; ++i) {
        Night_frame f;
        f.name = "f" + std::to_string(i) + ".fits";
        f.path = "/invented/" + f.name;
        f.size_bytes = 10;
        f.mid_utc = "2026-04-08T03:3" + std::to_string(i) + ":00.000";
        f.exposure_s = 120.0;
        f.time_rule = "start plus half";
        if (i == 0) {
            f.table_name = "f0.sky.fits";
            f.table_path = "/invented/f0.sky.fits";
            f.table_sha256 = std::string(64, 'a');
            f.solution.solved = true;
            f.solution.ra_deg = 189.5;
            f.solution.dec_deg = -11.25;
            f.solution.scale_arcsec = 0.597;
            f.solution.stars_matched = 1262;
            f.solution.catalog = "Gaia3E";
        } else {
            f.reason = "too few stars";
        }
        n.frames.push_back(f);
    }
    const auto row = [](const std::string &object, const std::string &name,
        int frame, bool found, double v) {
        Known_row r;
        for (const std::string &c : known_text_columns()) {
            r.text[c] = "";
        }
        for (const std::string &c : known_number_columns()) {
            r.number[c] = k_not_a_number;
        }
        r.text["object"] = object;
        r.text["name"] = name;
        r.text["frame"] = "f" + std::to_string(frame) + ".sky.fits";
        r.text["outcome"] = found ? "found" : "not found";
        r.text["utc"] = "2026-04-08T03:3" + std::to_string(frame) + ":00";
        r.number["mjd"] = 61138.15 + frame * 0.01;
        r.number["pred_v"] = v;
        r.number["rate"] = 0.5;
        r.number["kept"] = found ? 1.0 : 0.0;
        r.number["judged"] = 1.0;
        r.number["neo"] = 0.0;
        r.number["numbered"] = 1.0;
        if (found) {
            r.number["ra"] = 189.123456789012;
            r.number["dec"] = -11.5;
            r.number["res_along"] = 0.1 + 0.2 * frame;
            r.number["res_across"] = -0.1;
        }
        return r;
    };
    n.known.push_back(row("K24A01B", "2024 AB1", 0, false, 18.5));
    n.known.push_back(row("00007", "(7)", 1, true, 15.0));
    n.known.push_back(row("00007", "(7)", 0, true, 15.0));
    return n;
}

// The JSON made from recorded nights: numbers are numbers, a NULL is null,
// words are strings, and the order is the one the pages rely on.
void
test_queries(Database &db)
{
    test::check_eq(Json::parse(nights_json(db)).at("nights").size(),
        std::size_t(0), "nights: none at first");
    record_night(db, invented_night("2026-04-07"));
    Night later = invented_night("2026-04-09");
    later.known.clear();
    later.known_path.clear();
    later.scatter_ratio = k_not_a_number;
    record_night(db, later);

    const Json nights = Json::parse(nights_json(db)).at("nights");
    test::check_eq(nights.size(), std::size_t(2), "nights: 2");
    test::check_eq(nights[0].at("night").get<std::string>(),
        std::string("2026-04-09"), "nights: newest first");
    test::check(nights[0].at("objects").is_null(),
        "nights: objects is null when none were measured");
    test::check(nights[0].at("scatter_ratio").is_null(),
        "nights: no ratio is null");
    const Json &first = nights[1];
    test::check(first.at("id").is_number_integer(), "nights: id is a number");
    test::check_eq(first.at("frames").get<int>(), 2, "nights: frames");
    test::check_eq(first.at("solved").get<int>(), 1, "nights: solved");
    test::check_eq(first.at("objects").get<int>(), 2, "nights: objects");
    test::check_eq(first.at("positions").get<int>(), 2,
        "nights: kept positions");
    test::check_eq(first.at("scatter_ratio").get<double>(), 1.25,
        "nights: the ratio is a number");
    test::check(first.at("field").is_string() &&
        first.at("field") == "Field A", "nights: a word is a string");
    test::check(first.at("night").is_string(),
        "nights: a date stays a string");

    const long long id = first.at("id").get<long long>();
    test::check(!night_json(db, 999999).has_value(),
        "night: nothing for an unknown id");
    const Json night = Json::parse(*night_json(db, id));
    test::check_eq(night.at("night").at("label").get<std::string>(),
        first.at("label").get<std::string>(), "night: its own row");
    const Json &frames = night.at("frames");
    test::check_eq(frames.size(), std::size_t(2), "night: 2 frames");
    test::check_eq(frames[0].at("name").get<std::string>(),
        std::string("f0.fits"), "night: frames in time order");
    test::check_eq(frames[0].at("solved").get<int>(), 1, "night: solved");
    test::check_eq(frames[0].at("scale_arcsec").get<double>(), 0.597,
        "night: the scale");
    test::check_eq(frames[0].at("stars_matched").get<int>(), 1262,
        "night: stars matched is a whole number");
    test::check_eq(frames[0].at("catalog").get<std::string>(),
        std::string("Gaia3E"), "night: catalog");
    test::check_eq(frames[1].at("solved").get<int>(), 0, "night: unsolved");
    test::check_eq(frames[1].at("reason").get<std::string>(),
        std::string("too few stars"), "night: the reason");
    test::check(frames[1].at("scale_arcsec").is_null() &&
        frames[1].at("table_path").is_null(),
        "night: an unsolved frame's solution is null");
    const Json &tracks = night.at("tracks");
    test::check_eq(tracks.size(), std::size_t(2), "night: 2 tracks");
    test::check_eq(tracks[0].at("object").get<std::string>(),
        std::string("00007"), "night: brightest predicted first");
    test::check(tracks[0].at("object").is_string(),
        "night: a packed designation of digits stays a string");
    test::check_eq(tracks[0].at("kept").get<int>(), 2, "night: kept");
    test::check(std::fabs(tracks[0].at("mean_along").get<double>() - 0.2) <
        1e-12, "night: mean along");
    test::check_eq(tracks[1].at("found").get<int>(), 0, "night: not found");
    test::check(tracks[1].at("mean_along").is_null(),
        "night: no kept position, no mean");

    const long long track_id = tracks[0].at("id").get<long long>();
    test::check(!track_json(db, 999999).has_value(),
        "track: nothing for an unknown id");
    const Json track = Json::parse(*track_json(db, track_id));
    test::check_eq(track.at("track").at("name").get<std::string>(),
        std::string("(7)"), "track: its own row");
    test::check_eq(track.at("night").at("id").get<long long>(), id,
        "track: its night");
    const Json &positions = track.at("positions");
    test::check_eq(positions.size(), std::size_t(2),
        "track: this object's rows only");
    test::check_eq(positions[0].at("frame_name").get<std::string>(),
        std::string("f0.fits"), "track: in time order, with the frame");
    test::check(positions[1].at("frame_name").is_null(),
        "track: a row whose table no frame has names no frame");
    test::check_eq(positions[0].at("ra").get<double>(), 189.123456789012,
        "track: a position with every digit");
    test::check_eq(positions[0].at("outcome").get<std::string>(),
        std::string("found"), "track: outcome");
    test::check(positions[0].at("mag").is_null(),
        "track: what was not measured is null");
    test::check(std::fabs(positions[1].at("res_along").get<double>() - 0.3) <
        1e-12, "track: a residual");
}

// The same answers through the server, and 404 for ids on no record.
void
test_server_with_database(const Db_config &config)
{
    Running running([config] {
        return std::make_unique<Database>(config);
    });
    httplib::Client client("127.0.0.1", running.port);
    auto got = client.Get("/api/nights");
    test::check(got && got->status == 200, "server: nights 200");
    if (!got) {
        return;
    }
    const Json nights = Json::parse(got->body).at("nights");
    test::check_eq(nights.size(), std::size_t(2), "server: 2 nights");
    const std::string id =
        std::to_string(nights[1].at("id").get<long long>());
    got = client.Get("/api/nights/" + id);
    test::check(got && got->status == 200, "server: a night 200");
    std::string track_id;
    if (got) {
        const Json night = Json::parse(got->body);
        test::check_eq(night.at("frames").size(), std::size_t(2),
            "server: its frames");
        track_id = std::to_string(
            night.at("tracks")[0].at("id").get<long long>());
    }
    got = client.Get("/api/tracks/" + track_id);
    test::check(got && got->status == 200, "server: a track 200");
    if (got) {
        test::check_eq(Json::parse(got->body).at("positions").size(),
            std::size_t(2), "server: its positions");
    }
    got = client.Get("/api/nights/999999");
    test::check(got && got->status == 404, "server: unknown night 404");
    got = client.Get("/api/tracks/999999");
    test::check(got && got->status == 404, "server: unknown track 404");
    got = client.Get("/api/nights/99999999999999999999999");
    test::check(got && got->status == 404, "server: an id too long 404");
}

}  // namespace

// Runs the tests of who may ask and of a server with no database always,
// and the tests of real answers when OBJ_TEST_DB names a database whose
// name ends in "_test".
int
main()
{
    test_who_may_ask();
    test_without_database();

    const char *spec = std::getenv("OBJ_TEST_DB");
    if (spec == nullptr || *spec == '\0') {
        std::printf("api_test: OBJ_TEST_DB is not set; the tests that need "
            "a database server were skipped\n");
        return test::test_result();
    }
    try {
        const Db_config config = parse_db_spec(spec);
        const std::string &name = config.database;
        if (name.size() < 5 || name.substr(name.size() - 5) != "_test") {
            std::fprintf(stderr, "api_test: the database '%s' does not end "
                "in _test; refusing to empty it\n", name.c_str());
            return 1;
        }
        Database db(config);
        empty_database(db);
        migrate(db);
        test_queries(db);
        test_server_with_database(config);
        empty_database(db);
    } catch (const std::exception &e) {
        test::check(false, std::string("unexpected: ") + e.what());
    }
    return test::test_result();
}
