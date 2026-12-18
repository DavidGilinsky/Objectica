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

#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "accounts.hpp"
#include "api_queries.hpp"
#include "cutout.hpp"
#include "database.hpp"
#include "fits_file.hpp"
#include "fits_fixture.hpp"
#include "httplib.h"
#include "json.hpp"
#include "migrations.hpp"
#include "night_store.hpp"
#include "png_file.hpp"
#include "sha256.hpp"
#ifdef OBJ_WITH_TLS
#include "tls.hpp"
#endif
#include "projection.hpp"
#include "observatory.hpp"
#include "report_store.hpp"
#include "review_server.hpp"
#include "review_store.hpp"
#include "submission_store.hpp"
#include "sha256.hpp"
#include "synth_sky.hpp"
#include "wcs_cards.hpp"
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
    // Binds and starts serving; with `pictures_in` not empty the frame
    // paths answer and keep their pictures there.
    explicit Running(std::function<std::unique_ptr<Database>()> open,
        const std::string &pictures_in = "",
        const Dialect_table &dialects = Dialect_table(),
        const Report_context *reports = nullptr)
        : server(std::move(open), "objectica test")
    {
        if (reports != nullptr) {
            server.set_reports(*reports);
        }
        if (!pictures_in.empty()) {
            server.set_pictures(dialects, pictures_in);
        }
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
    // The frame paths answer 503 until pictures are set up.
    for (const char *what : {"cutout", "overlay"}) {
        got = client.Get(std::string("/api/frames/1/") + what +
            "?ra=10&dec=20");
        test::check(got && got->status == 503,
            std::string(what) + " not set up: 503");
        // Said before the database is asked, which here would fail.
        test::check(got && Json::parse(got->body).at("error")
            .get<std::string>().find("not set up") != std::string::npos,
            std::string(what) + " not set up: and says so");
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

// Which clients count as this machine, which paths another machine may
// have without a session, and which Host names the LAN may use.
void
test_lan_rules()
{
    for (const char *ok : {"127.0.0.1", "127.9.8.7", "::1",
        "::ffff:127.0.0.1"}) {
        test::check(is_loopback_client(ok),
            std::string("loopback client: ") + ok);
    }
    for (const char *no : {"192.168.1.5", "10.0.0.1", "::ffff:10.0.0.1",
        "fe80::1", "", "127.evil", "::", "0.0.0.0", "1127.0.0.1"}) {
        test::check(!is_loopback_client(no),
            std::string("not a loopback client: '") + no + "'");
    }
    for (const char *open : {"/", "/index.html", "/app.css", "/app.js",
        "/favicon.ico", "/api/session", "/api/login"}) {
        test::check(open_without_login(open),
            std::string("open without login: ") + open);
    }
    for (const char *closed : {"/api/nights", "/api/health",
        "/api/logout", "/api/review", "/api/frames/1/cutout",
        "/CHECKLIST.md", "/app.js.map", "/index.htm", "", "/api/login/x"}) {
        test::check(!open_without_login(closed),
            std::string("needs a login: '") + closed + "'");
    }
    const std::vector<std::string> names = {"observatory-pc",
        "192.168.0.10", "fd00::5"};
    for (const char *ok : {"observatory-pc", "observatory-pc:8765",
        "192.168.0.10:8765", "[fd00::5]:8765", "[fd00::5]", "localhost:8765",
        "127.0.0.1"}) {
        test::check(host_allowed(ok, 8765, names),
            std::string("LAN host: ") + ok);
    }
    for (const char *no : {"observatory-pc:80", "fd00::5", "fd00::5:8765",
        "evil.example:8765", "192.168.0.11:8765", "observatory-pc.evil",
        ""}) {
        test::check(!host_allowed(no, 8765, names),
            std::string("LAN host refused: '") + no + "'");
    }
    test::check(!host_allowed("observatory-pc:8765", 8765),
        "a LAN name is refused when none was given");
}

#ifdef OBJ_WITH_TLS
// The bytes of a base64 text, ignoring line breaks. Written here so that
// the fingerprint check shares no code with OpenSSL.
std::string
from_base64(const std::string &text)
{
    const std::string alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    unsigned int bits = 0;
    int count = 0;
    for (char c : text) {
        const std::size_t at = alphabet.find(c);
        if (at == std::string::npos) {
            continue;
        }
        bits = (bits << 6) | static_cast<unsigned int>(at);
        count += 6;
        if (count >= 8) {
            count -= 8;
            out += static_cast<char>((bits >> count) & 0xFF);
        }
    }
    return out;
}

// The SHA-256 of a PEM certificate's DER bytes, as browsers write it,
// taken with Objectica's own SHA-256.
std::string
fingerprint_by_hand(const std::string &cert_path)
{
    std::ifstream in(cert_path);
    std::stringstream all;
    all << in.rdbuf();
    const std::string pem = all.str();
    const std::string begin = "-----BEGIN CERTIFICATE-----";
    const std::size_t from = pem.find(begin);
    const std::size_t to = pem.find("-----END CERTIFICATE-----");
    if (from == std::string::npos || to == std::string::npos) {
        return std::string();
    }
    const std::string der = from_base64(pem.substr(from + begin.size(),
        to - from - begin.size()));
    Sha256 sha;
    sha.add(der.data(), der.size());
    const std::string hex = sha.hex();
    std::string out;
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        out += (i == 0 ? "" : ":");
        out += static_cast<char>(std::toupper(hex[i]));
        out += static_cast<char>(std::toupper(hex[i + 1]));
    }
    return out;
}

// Whether ensure_certificate throws for these arguments.
bool
certificate_refused(const std::string &folder,
    const std::vector<std::string> &names, int days = 825)
{
    try {
        ensure_certificate(folder, names, days);
    } catch (const std::runtime_error &) {
        return true;
    }
    return false;
}

// The certificate is made once with the names asked for, its key is
// readable by its owner only, its fingerprint is the SHA-256 of its bytes,
// it is kept on the next call, and bad arguments are refused.
void
test_certificate(const std::string &work)
{
    namespace fs = std::filesystem;
    const std::string folder = work + "/tls_certificate_test";
    fs::remove_all(folder);
    const std::vector<std::string> names = {"observatory-pc",
        "192.168.0.10", "fd00::5", "localhost", "127.0.0.1"};
    const Certificate_state made = ensure_certificate(folder, names);
    test::check(made.made, "certificate: made the first time");
    test::check(made.names == names, "certificate: names as asked");
    test::check_eq(made.fingerprint, fingerprint_by_hand(made.files.cert),
        "certificate: the fingerprint is the SHA-256 of its bytes");
    test::check_eq(made.fingerprint.size(), std::size_t(95),
        "certificate: 32 pairs of hex digits with colons");
    const fs::perms mode = fs::status(made.files.key).permissions();
    test::check((mode & (fs::perms::group_all | fs::perms::others_all)) ==
        fs::perms::none, "certificate: the key is its owner's only");
    test::check_eq(certificate_fingerprint(made.files.cert),
        made.fingerprint, "certificate: the fingerprint read again");

    const Certificate_state kept = ensure_certificate(folder,
        {"another-name"});
    test::check(!kept.made, "certificate: kept the second time");
    test::check_eq(kept.fingerprint, made.fingerprint,
        "certificate: the same one kept");
    test::check(kept.names == names,
        "certificate: a kept one keeps its own names");

    fs::remove(made.files.cert);
    test::check(certificate_refused(folder, names),
        "certificate: a key without its certificate is refused");
    test::check(fs::exists(made.files.key),
        "certificate: and the key is left alone");

    const std::string fresh = work + "/tls_certificate_bad";
    fs::remove_all(fresh);
    test::check(certificate_refused(fresh, {}), "certificate: no names");
    test::check(certificate_refused(fresh, {"bad name"}),
        "certificate: a name with a space");
    test::check(certificate_refused(fresh, {"a..b"}),
        "certificate: an empty label");
    test::check(certificate_refused(fresh, {"ok-name"}, 0),
        "certificate: valid 0 days");
    test::check(!fs::exists(fresh + "/objectica-key.pem"),
        "certificate: nothing written when refused");

    test::check(is_wildcard_address("0.0.0.0") && is_wildcard_address("::"),
        "wildcard addresses");
    test::check(!is_wildcard_address("127.0.0.1") &&
        !is_wildcard_address("192.168.0.10"), "not wildcard addresses");
    const std::vector<std::string> one = machine_names("10.1.2.3");
    test::check(!one.empty() && one.back() == "10.1.2.3",
        "machine names: the bound address last");
    for (const std::string &name : machine_names("::")) {
        test::check(name.rfind("127.", 0) != 0 && name != "::1" &&
            name.rfind("fe80", 0) != 0,
            "machine names: no loopback or link-local: " + name);
    }
}

// A server speaking HTTPS, in a thread of its own until the object goes
// away.
struct Running_tls {
    Review_server server;
    int port = 0;
    std::thread thread;
    // Binds `address` with the certificate and key, accepting `names` as
    // Host, and starts serving.
    Running_tls(std::function<std::unique_ptr<Database>()> open,
        const Tls_files &files, const std::string &address,
        const std::vector<std::string> &names, const std::string &web)
        : server(std::move(open), "objectica test")
    {
        if (!web.empty()) {
            server.set_pages(web);
        }
        server.set_tls(files.cert, files.key, names);
        port = server.bind(address, 0);
        thread = std::thread([this] {
            server.serve();
        });
        httplib::SSLClient client(address, port);
        client.enable_server_certificate_verification(false);
        for (int i = 0; i < 200; ++i) {
            if (client.Get("/api/session")) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    // Stops the server and waits for its thread.
    ~Running_tls()
    {
        server.stop();
        thread.join();
    }
};

// Over HTTPS: from this machine reading needs no login, the Origin must
// be https, and the cookie is Secure. From another address (this machine's
// own LAN address, so nothing leaves it) every page but the sign-in needs
// a session, and a plain HTTP request gets no answer.
void
test_lan_access(Database &db, const Db_config &config,
    const std::string &work, const std::string &web)
{
    db.execute("DELETE FROM user");
    add_user(db, "lan-user", "a password for the lan", 1000);
    const auto open = [config] {
        return std::make_unique<Database>(config);
    };
    const std::string folder = work + "/tls_lan_test";
    std::filesystem::remove_all(folder);
    std::string lan;
    for (const std::string &name : machine_names("0.0.0.0")) {
        if (lan.empty() &&
            name.find_first_not_of("0123456789.") == std::string::npos) {
            lan = name;
        }
    }
    std::vector<std::string> cert_names = {"localhost", "127.0.0.1"};
    if (!lan.empty()) {
        cert_names.push_back(lan);
    }
    const Tls_files files = ensure_certificate(folder, cert_names).files;
    const std::string login =
        "{\"user\":\"lan-user\",\"password\":\"a password for the lan\"}";

    {
        Running_tls running(open, files, "127.0.0.1", {}, web);
        httplib::SSLClient client("127.0.0.1", running.port);
        client.enable_server_certificate_verification(false);
        auto got = client.Get("/api/nights");
        test::check(got && got->status == 200,
            "TLS on loopback: reading needs no login");
        // A client that trusts this certificate and checks the name it
        // asked for against it: 127.0.0.1 must be in it as an address.
        httplib::SSLClient checked("127.0.0.1", running.port);
        checked.set_ca_cert_path(files.cert.c_str());
        checked.enable_server_certificate_verification(true);
        got = checked.Get("/api/session");
        test::check(got && got->status == 200,
            "TLS: the certificate verifies for 127.0.0.1");
        const std::string port = std::to_string(running.port);
        got = client.Post("/api/login", httplib::Headers{
            {"X-Objectica-Request", "1"},
            {"Origin", "http://127.0.0.1:" + port}}, login,
            "application/json");
        test::check(got && got->status == 403,
            "TLS: an http Origin is not this server's own");
        got = client.Post("/api/login", httplib::Headers{
            {"X-Objectica-Request", "1"},
            {"Origin", "https://127.0.0.1:" + port}}, login,
            "application/json");
        test::check(got && got->status == 200, "TLS: an https Origin passes");
        test::check(got && got->get_header_value("Set-Cookie").find(
            "Secure") != std::string::npos, "TLS: the cookie is Secure");

        httplib::Client plain("127.0.0.1", running.port);
        plain.set_connection_timeout(2, 0);
        plain.set_read_timeout(2, 0);
        got = plain.Get("/api/nights");
        test::check(!got || got->status != 200,
            "TLS: plain HTTP gets no answer");
    }

    if (lan.empty()) {
        std::printf("api_test: this machine has no IPv4 address but the "
            "loopback; the test of another machine's access was "
            "skipped\n");
        return;
    }
    Running_tls running(open, files, lan, {lan}, web);
    httplib::SSLClient client(lan, running.port);
    client.enable_server_certificate_verification(false);
    const std::string own = "https://" + lan + ":" +
        std::to_string(running.port);
    for (const char *path : {"/api/nights", "/api/health",
        "/api/frames/1/cutout?ra=1&dec=1", "/CHECKLIST.md"}) {
        auto got = client.Get(path);
        test::check(got && got->status == 401,
            std::string("LAN, signed out: 401 for ") + path);
    }
    auto got = client.Get("/api/session");
    test::check(got && got->status == 200 &&
        Json::parse(got->body).at("user").is_null(),
        "LAN, signed out: who is signed in may be asked");
    if (!web.empty()) {
        for (const char *path : {"/", "/app.js", "/app.css"}) {
            got = client.Get(path);
            test::check(got && got->status == 200,
                std::string("LAN, signed out: the page itself, ") + path);
        }
    }
    got = client.Get("/api/nights", httplib::Headers{{"Cookie",
        "objectica_session=not-a-token"}});
    test::check(got && got->status == 401,
        "LAN: a cookie that is no token is still refused");
    got = client.Get("/api/session", httplib::Headers{{"Host",
        "evil.example"}});
    test::check(got && got->status == 403, "LAN: a wrong Host, 403");
    got = client.Post("/api/login", httplib::Headers{
        {"X-Objectica-Request", "1"}, {"Origin", own}},
        "{\"user\":\"lan-user\",\"password\":\"wrong one\"}",
        "application/json");
    test::check(got && got->status == 401, "LAN: a wrong password, 401");
    got = client.Post("/api/login", httplib::Headers{
        {"X-Objectica-Request", "1"}, {"Origin", own}}, login,
        "application/json");
    test::check(got && got->status == 200, "LAN: signing in, 200");
    const std::string set = got ? got->get_header_value("Set-Cookie") : "";
    const std::size_t end = set.find(';');
    const std::string cookie = set.substr(0, end);
    test::check(set.find("Secure") != std::string::npos,
        "LAN: the cookie is Secure");
    got = client.Get("/api/nights", httplib::Headers{{"Cookie", cookie}});
    test::check(got && got->status == 200, "LAN, signed in: reading, 200");
    got = client.Get("/api/health", httplib::Headers{{"Cookie", cookie}});
    test::check(got && got->status == 200, "LAN, signed in: health, 200");
    got = client.Post("/api/logout", httplib::Headers{
        {"X-Objectica-Request", "1"}, {"Origin", own}, {"Cookie", cookie}},
        "{}", "application/json");
    test::check(got && got->status == 200, "LAN: signing out");
    got = client.Get("/api/nights", httplib::Headers{{"Cookie", cookie}});
    test::check(got && got->status == 401,
        "LAN: the closed session reads nothing");
}
#endif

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

// A request's values are checked before the database is asked: a server
// with pictures set up and no database answers 400 for each bad value,
// and 503 only for a request that is well formed.
void
test_picture_requests(const std::string &work)
{
    Running running([]() -> std::unique_ptr<Database> {
        throw Db_error("database: invented failure");
    }, work + "/api_test_pictures_none");
    httplib::Client client("127.0.0.1", running.port);
    for (const char *query : {"", "?ra=10", "?dec=20", "?ra=abc&dec=20",
        "?ra=10&dec=20x", "?ra=361&dec=20", "?ra=-1&dec=20",
        "?ra=10&dec=91", "?ra=10&dec=20&size=15", "?ra=10&dec=20&size=1025",
        "?ra=10&dec=20&size=64.5", "?ra=10&dec=20&size=big",
        "?ra=10&dec=20&stretch=0", "?ra=10&dec=20&stretch=1001",
        "?ra=10&dec=20&stretch=x", "?ra=nan&dec=20", "?ra=10&dec=inf"}) {
        for (const char *what : {"cutout", "overlay"}) {
            const auto got = client.Get(
                std::string("/api/frames/1/") + what + query);
            test::check(got && got->status == 400,
                std::string("400 for ") + what + " '" + query + "'");
        }
    }
    const auto got = client.Get(
        "/api/frames/1/cutout?ra=10&dec=20&size=64&stretch=5");
    test::check(got && got->status == 503,
        "a well formed request reaches the database");
    std::error_code ec;
    std::filesystem::remove_all(work + "/api_test_pictures_none", ec);
}

// A frame and its solved table on disk, recorded: the cutout path gives
// the PNG of the picture cut there, keeps it, and gives it again; the
// overlay path lists the known object and the table's sources at their
// places in that picture; what cannot be shown answers 404.
void
test_pictures(Database &db, const Db_config &config,
    const std::string &work, const std::string &dialects_path)
{
    db.execute("DELETE FROM frame_set");
    const long width = 160;
    const long height = 120;
    const std::string frame_path = work + "/api_test_frame.fits";
    const std::string table_path = work + "/api_test_frame.sky.fits";
    const std::string kept = work + "/api_test_pictures";
    std::error_code ec;
    std::filesystem::remove_all(kept, ec);
    // Pixel (x, y) holds 1000 + 100 y + x.
    test::write_fits(frame_path, width, height, USHORT_IMG, false, 1000.0,
        {});
    // North up after a quarter turn: the y axis points east.
    Sky_wcs wcs;
    wcs.linear = synth::make_wcs(150.0, 20.0, static_cast<int>(width),
        static_cast<int>(height), 2.0, 90.0, false);
    std::vector<Card> cards = wcs_cards(wcs);
    Card w;
    w.key = "OBJWIDTH";
    w.value = std::to_string(width);
    cards.push_back(w);
    w.key = "OBJHEIGH";
    w.value = std::to_string(height);
    cards.push_back(w);
    Fits_table table;
    table.name = "SOURCES";
    Table_column xs, ys, star, mag;
    xs.name = "x";
    ys.name = "y";
    star.name = "STAR_G";
    mag.name = "MAG";
    // A star at (80, 60), a source at (85, 62), a source far away.
    xs.values = {80.0, 85.0, 5.0};
    ys.values = {60.0, 62.0, 5.0};
    star.values = {12.5, std::nan(""), std::nan("")};
    mag.values = {12.4, 15.0, 16.0};
    table.columns = {xs, ys, star, mag};
    write_fits_table(table_path, Header(), cards, {}, table);

    double ra = 0.0;
    double dec = 0.0;
    pixel_to_sky(wcs, 80.0, 60.0, ra, dec);
    double object_ra = 0.0;
    double object_dec = 0.0;
    pixel_to_sky(wcs, 83.0, 58.0, object_ra, object_dec);

    Night night = invented_night("2026-04-07");
    night.frames[0].path = frame_path;
    night.frames[0].table_name = "api_test_frame.sky.fits";
    night.frames[0].table_path = table_path;
    night.frames[0].table_sha256 = sha256_of_file(table_path);
    night.frames[0].solution.scale_arcsec = 2.0;
    for (Known_row &row : night.known) {
        row.text["frame"] = "api_test_frame.sky.fits";
    }
    // Object (7): predicted at frame (82, 59), measured at (83, 58).
    night.known[2].number["pred_x"] = 82.0;
    night.known[2].number["pred_y"] = 59.0;
    night.known[2].number["ra"] = object_ra;
    night.known[2].number["dec"] = object_dec;
    // The same object in another frame, predicted at a place that would
    // be inside this frame's picture: it must not be listed here.
    night.known[1].text["frame"] = "another.sky.fits";
    night.known[1].number["pred_x"] = 78.0;
    night.known[1].number["pred_y"] = 61.0;
    record_night(db, night);
    const std::string solved = *db.one(
        "SELECT id FROM frame WHERE name = 'f0.fits'");
    const std::string unsolved = *db.one(
        "SELECT id FROM frame WHERE name = 'f1.fits'");

    Running running([config] {
        return std::make_unique<Database>(config);
    }, kept);
    httplib::Client client("127.0.0.1", running.port);
    char place[120];
    std::snprintf(place, sizeof place, "ra=%.8f&dec=%.8f", ra, dec);
    const std::string query = std::string("?") + place +
        "&size=32&stretch=6";

    auto got = client.Get("/api/frames/" + solved + "/cutout" + query);
    test::check(got && got->status == 200, "cutout: 200");
    if (got) {
        test::check_eq(got->get_header_value("Content-Type"),
            std::string("image/png"), "cutout: a PNG");
        // The same picture made here from the same frame: centered on
        // pixel (80, 60) and turned so that north is up.
        Fits_rows rows(frame_path);
        const Cutout_geometry g = cutout_geometry(80.0, 60.0, 32, false,
            orientation_north_up(0.0, 1.0, 1.0, 0.0));
        const Cutout cut = cut_picture(rows, nullptr, g, 6.0);
        test::check(got->body == png_gray(32, 32, cut.pixels),
            "cutout: the picture cut at that place, north up");
        // East (frame +y, 100 brighter a row) is to the left: brightness
        // falls from left to right along a row of the picture.
        test::check(cut.pixels[16 * 32 + 4] > cut.pixels[16 * 32 + 28],
            "cutout: east is on the left");
    }
    int files = 0;
    for (const auto &item : std::filesystem::directory_iterator(kept, ec)) {
        files += item.path().extension() == ".png" ? 1 : 0;
    }
    test::check_eq(files, 1, "cutout: the picture is kept as a file");
    const std::string first = got ? got->body : std::string();
    // The kept file is what is given again: marked, it comes back marked.
    for (const auto &item : std::filesystem::directory_iterator(kept, ec)) {
        std::ofstream mark(item.path(), std::ios::binary);
        mark << "kept copy";
    }
    got = client.Get("/api/frames/" + solved + "/cutout" + query);
    test::check(got && got->body == "kept copy",
        "cutout: asked again, the kept file is given");
    // Another stretch is another picture.
    got = client.Get("/api/frames/" + solved + "/cutout?" + place +
        "&size=32&stretch=30");
    test::check(got && got->status == 200 && got->body != first &&
        got->body != "kept copy", "cutout: another stretch is made anew");

    got = client.Get("/api/frames/" + solved + "/overlay" + query);
    test::check(got && got->status == 200, "overlay: 200");
    if (got) {
        const Json o = Json::parse(got->body);
        test::check_eq(o.at("picture").at("size").get<int>(), 32,
            "overlay: the size");
        test::check_eq(o.at("picture").at("arcsec_per_pixel").get<double>(),
            2.0, "overlay: arcseconds to a picture pixel");
        // The place was given to 8 decimals of a degree, a few hundred
        // thousandths of a pixel here.
        test::check(std::fabs(o.at("center").at("x").get<double>() - 16.0) <
            1e-3 && std::fabs(o.at("center").at("y").get<double>() - 16.0) <
            1e-3, "overlay: the place asked for is the middle pixel");
        int stars = 0, sources = 0, predicted = 0, measured = 0;
        for (const Json &item : o.at("items")) {
            const std::string kind = item.at("kind");
            const double x = item.at("x");
            const double y = item.at("y");
            if (kind == "star") {
                ++stars;
                test::check(std::fabs(x - 16.0) < 1e-6 &&
                    std::fabs(y - 16.0) < 1e-6 && item.at("g") == 12.5,
                    "overlay: the star at the middle, with its G");
            } else if (kind == "source") {
                ++sources;
                // Frame (85, 62): 5 in x and 2 in y from the center. With
                // y east and x north, that is 2 left and 5 up.
                test::check(std::fabs(x - 14.0) < 1e-6 &&
                    std::fabs(y - 11.0) < 1e-6,
                    "overlay: a source 2 east and 5 north of the middle");
            } else if (kind == "predicted") {
                ++predicted;
                // Frame (82, 59): 2 in x (north) and -1 in y (west) of
                // the center, so 1 to the right and 2 up.
                test::check(std::fabs(x - 17.0) < 1e-6 &&
                    std::fabs(y - 14.0) < 1e-6 && item.at("label") == "(7)",
                    "overlay: where the object was predicted");
            } else if (kind == "measured") {
                ++measured;
                test::check(std::fabs(x - 18.0) < 1e-3 &&
                    std::fabs(y - 13.0) < 1e-3 && item.at("kept") == true,
                    "overlay: where it was measured");
            }
        }
        test::check_eq(stars, 1, "overlay: 1 star in the picture");
        test::check_eq(sources, 1, "overlay: 1 other source; 1 is outside");
        test::check_eq(predicted, 1,
            "overlay: this frame's object, not another frame's");
        test::check_eq(measured, 1, "overlay: its measured place");
    }

    got = client.Get("/api/frames/999999/cutout" + query);
    test::check(got && got->status == 404, "cutout: unknown frame 404");
    got = client.Get("/api/frames/" + unsolved + "/cutout" + query);
    test::check(got && got->status == 404, "cutout: unsolved frame 404");
    test::check(got && Json::parse(got->body).at("error").get<std::string>()
        .find("no plate solution") != std::string::npos,
        "cutout: and says the frame has no plate solution");
    // A place the plate solution can project, 20 pixels off the frame's
    // edge.
    double off_ra = 0.0;
    double off_dec = 0.0;
    pixel_to_sky(wcs, -20.0, 60.0, off_ra, off_dec);
    char off_place[120];
    std::snprintf(off_place, sizeof off_place, "ra=%.8f&dec=%.8f", off_ra,
        off_dec);
    for (const char *what : {"cutout", "overlay"}) {
        got = client.Get("/api/frames/" + solved + "/" + what + "?" +
            off_place + "&size=32");
        test::check(got && got->status == 404,
            std::string(what) + ": a place just off the frame, 404");
    }
    got = client.Get("/api/frames/" + unsolved + "/overlay" + query);
    test::check(got && got->status == 404, "overlay: unsolved frame 404");
    got = client.Get("/api/frames/" + solved +
        "/cutout?ra=200&dec=-40&size=32");
    test::check(got && got->status == 404, "cutout: a place off the frame");
    if (got) {
        test::check(Json::parse(got->body).at("error").get<std::string>()
            .find("not on the frame") != std::string::npos,
            "cutout: and says so");
    }
    // The frame's file gone: the overlay still answers, the picture not.
    std::remove(frame_path.c_str());
    got = client.Get("/api/frames/" + solved + "/cutout?" + place +
        "&size=48");
    test::check(got && got->status == 404, "cutout: no file, 404");
    got = client.Get("/api/frames/" + solved + "/overlay?" + place +
        "&size=48");
    test::check(got && got->status == 200,
        "overlay: answers without the frame's file");
    std::remove(table_path.c_str());
    std::filesystem::remove_all(kept, ec);
    db.execute("DELETE FROM frame_set");

    // A color mosaic: the header names the pattern, and a picture pixel
    // is then a cell of 2 by 2 frame pixels, so 4 arcseconds here.
    if (dialects_path.empty()) {
        return;
    }
    test::write_fits(frame_path, width, height, USHORT_IMG, false, 1000.0,
        {});
    Card pattern;
    pattern.key = "BAYERPAT";
    pattern.value = "RGGB";
    pattern.is_string = true;
    cards.push_back(pattern);
    write_fits_table(table_path, Header(), cards, {}, table);
    night.frames[0].table_sha256 = sha256_of_file(table_path);
    record_night(db, night);
    const std::string mosaic_frame = *db.one(
        "SELECT id FROM frame WHERE name = 'f0.fits'");
    {
        Running mosaic([config] {
            return std::make_unique<Database>(config);
        }, kept, load_dialect_table(dialects_path));
        httplib::Client asks("127.0.0.1", mosaic.port);
        auto shown = asks.Get("/api/frames/" + mosaic_frame + "/overlay" +
            query);
        test::check(shown && shown->status == 200, "mosaic overlay: 200");
        if (shown) {
            const Json o = Json::parse(shown->body);
            test::check_eq(o.at("picture").at("frame_pixels_per_pixel")
                .get<int>(), 2, "mosaic: 2 frame pixels to a picture pixel");
            test::check_eq(o.at("picture").at("arcsec_per_pixel")
                .get<double>(), 4.0, "mosaic: 4 arcseconds to a pixel");
        }
        shown = asks.Get("/api/frames/" + mosaic_frame + "/cutout" + query);
        test::check(shown && shown->status == 200 &&
            shown->body.substr(1, 3) == "PNG", "mosaic cutout: a PNG");
    }
    std::remove(frame_path.c_str());
    std::remove(table_path.c_str());
    std::filesystem::remove_all(kept, ec);
    db.execute("DELETE FROM frame_set");
}

// Signing in, deciding and signing out through the server, and every way
// a request that changes something is turned away: without the header
// that marks it as the pages' own, from another origin, with a body that
// is not JSON, without a session, with a session that is over.
void
test_login_and_review(Database &db, const Db_config &config)
{
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
    add_user(db, "ada", "the first password", 1000);
    record_night(db, invented_night("2026-04-07"));
    const std::string track = *db.one(
        "SELECT id FROM track WHERE `object` = '00007'");
    const std::string position = *db.one("SELECT id FROM known_position"
        " WHERE `object` = '00007' ORDER BY `mjd` LIMIT 1");
    const std::string night = *db.one("SELECT id FROM frame_set");

    Running running([config] {
        return std::make_unique<Database>(config);
    });
    httplib::Client client("127.0.0.1", running.port);
    const std::string own = "http://127.0.0.1:" +
        std::to_string(running.port);
    const auto post = [&client](const std::string &path,
        const std::string &body, httplib::Headers headers) {
        return client.Post(path, headers, body, "application/json");
    };
    const httplib::Headers mark = {{"X-Objectica-Request", "1"}};
    const std::string login =
        "{\"user\":\"ada\",\"password\":\"the first password\"}";
    const std::string accept = "{\"kind\":\"track\",\"id\":" + track +
        ",\"decision\":\"accept\",\"note\":\"clean\"}";

    auto got = client.Get("/api/session");
    test::check(got && Json::parse(got->body).at("user").is_null(),
        "session: nobody at first");
    got = client.Get("/api/session", httplib::Headers{{"Cookie",
        "objectica_session=not-a-token; other=1"}});
    test::check(got && got->status == 200 &&
        Json::parse(got->body).at("user").is_null(),
        "session: a cookie that is no token names nobody");

    // Turned away before anything is looked at.
    got = post("/api/login", login, {});
    test::check(got && got->status == 403,
        "login: without the pages' header, 403");
    got = post("/api/login", login, {{"X-Objectica-Request", "1"},
        {"Origin", "http://evil.example"}});
    test::check(got && got->status == 403, "login: another origin, 403");
    got = post("/api/login", login, {{"X-Objectica-Request", "1"},
        {"Origin", "https://127.0.0.1:" + std::to_string(running.port)}});
    test::check(got && got->status == 403,
        "login: this address under another scheme, 403");
    got = client.Post("/api/login", mark, login, "text/plain");
    test::check(got && got->status == 415, "login: a body not JSON, 415");
    got = post("/api/login", login, {{"X-Objectica-Request", "1"},
        {"Origin", own}});
    test::check(got && got->status == 200,
        "login: this server's own origin passes");

    got = post("/api/login", "{\"user\":\"ada\",\"password\":\"wrong one\"}",
        mark);
    test::check(got && got->status == 401, "login: a wrong password, 401");
    const std::string wrong = got ? got->body : std::string();
    got = post("/api/login",
        "{\"user\":\"nobody\",\"password\":\"the first password\"}", mark);
    test::check(got && got->status == 401 && got->body == wrong,
        "login: an unknown user is answered as a wrong password is");
    test::check(got && !got->has_header("Set-Cookie"),
        "login: a refused login sets no cookie");
    for (const char *body : {"", "[]", "{\"user\":\"ada\"}", "not json",
        "{\"user\":7,\"password\":true}"}) {
        got = post("/api/login", body, mark);
        test::check(got && got->status == 400,
            std::string("login: 400 for the body '") + body + "'");
    }
    got = post("/api/login", "{\"user\":\"ada\",\"password\":\"" +
        std::string(70000, 'p') + "\"}", mark);
    test::check(got && got->status == 413, "login: a body over 64 kB, 413");

    got = post("/api/login", login, mark);
    test::check(got && got->status == 200 &&
        Json::parse(got->body).at("user") == "ada", "login: 200, as ada");
    const std::string set = got ? got->get_header_value("Set-Cookie") : "";
    test::check(set.rfind("objectica_session=", 0) == 0,
        "login: the session cookie is set");
    test::check(set.find("HttpOnly") != std::string::npos &&
        set.find("SameSite=Strict") != std::string::npos &&
        set.find("Path=/") != std::string::npos,
        "login: no script reads it and no other site sends it");
    const std::string cookie = set.substr(0, set.find(';'));
    test::check_eq(cookie.size(),
        std::string("objectica_session=").size() + 64,
        "login: the token is 64 characters");
    const httplib::Headers signed_in = {{"X-Objectica-Request", "1"},
        {"Cookie", cookie}};
    got = client.Get("/api/session", httplib::Headers{{"Cookie", cookie}});
    test::check(got && Json::parse(got->body).at("user") == "ada",
        "session: the cookie names ada");

    // Deciding.
    got = post("/api/review", accept, mark);
    test::check(got && got->status == 401, "review: no session, 401");
    got = post("/api/review", accept, {{"Cookie", cookie}});
    test::check(got && got->status == 403,
        "review: a session without the pages' header, 403");
    got = post("/api/review", accept, {{"X-Objectica-Request", "1"},
        {"Cookie", cookie}, {"Origin", "http://evil.example"}});
    test::check(got && got->status == 403,
        "review: a session from another origin, 403");
    test::check_eq(*db.one("SELECT COUNT(*) FROM review"), std::string("0"),
        "review: nothing recorded by the refused requests");
    got = post("/api/review", accept, signed_in);
    test::check(got && got->status == 200 &&
        Json::parse(got->body).at("night").get<long long>() ==
        std::atoll(night.c_str()), "review: recorded, 200");
    got = post("/api/review", "{\"kind\":\"position\",\"id\":" + position +
        ",\"decision\":\"reject\",\"note\":\"on a star\"}", signed_in);
    test::check(got && got->status == 200, "review: a position, 200");
    for (const char *body : {"{}", "[1]", "nonsense",
        "{\"kind\":\"track\",\"id\":1,\"decision\":\"maybe\"}",
        "{\"kind\":\"frame\",\"id\":1,\"decision\":\"accept\"}",
        "{\"kind\":\"track\",\"id\":\"1\",\"decision\":\"accept\"}",
        "{\"kind\":\"track\",\"id\":1.5,\"decision\":\"accept\"}"}) {
        got = post("/api/review", body, signed_in);
        test::check(got && got->status == 400,
            std::string("review: 400 for '") + body + "'");
    }
    got = post("/api/review",
        "{\"kind\":\"track\",\"id\":999999,\"decision\":\"accept\"}",
        signed_in);
    test::check(got && got->status == 404, "review: an unknown id, 404");

    // What the pages are then told.
    Json shown = Json::parse(*night_json(db, std::atoll(night.c_str())));
    test::check(shown.at("tracks")[0].at("decision") == "accept" &&
        shown.at("tracks")[0].at("decided_by") == "ada" &&
        shown.at("tracks")[0].at("decision_note") == "clean",
        "decisions: the night shows the track accepted, by whom, and why");
    test::check(shown.at("tracks")[1].at("decision").is_null(),
        "decisions: another track has none");
    shown = Json::parse(*track_json(db, std::atoll(track.c_str())));
    test::check(shown.at("track").at("decision") == "accept",
        "decisions: the track's page shows it");
    test::check(shown.at("positions")[0].at("decision") == "reject" &&
        shown.at("positions")[0].at("decision_note") == "on a star" &&
        shown.at("positions")[1].at("decision").is_null(),
        "decisions: 1 position rejected, the other untouched");
    got = post("/api/review", "{\"kind\":\"position\",\"id\":" + position +
        ",\"decision\":\"clear\"}", signed_in);
    shown = Json::parse(*track_json(db, std::atoll(track.c_str())));
    test::check(got && got->status == 200 &&
        shown.at("positions")[0].at("decision").is_null() &&
        shown.at("positions")[0].at("decided_by").is_null(),
        "decisions: taken back, it reads as no decision");

    // Signing out ends it.
    got = post("/api/logout", "{}", {{"Cookie", cookie}});
    test::check(got && got->status == 403,
        "logout: without the pages' header, 403");
    got = post("/api/logout", "{}", signed_in);
    test::check(got && got->status == 200 &&
        got->get_header_value("Set-Cookie").find("Max-Age=0") !=
        std::string::npos, "logout: 200, and the cookie is taken back");
    got = client.Get("/api/session", httplib::Headers{{"Cookie", cookie}});
    test::check(got && Json::parse(got->body).at("user").is_null(),
        "logout: the old cookie names nobody");
    got = post("/api/review", accept, signed_in);
    test::check(got && got->status == 401,
        "logout: and decides nothing more");
    // Every step left its mark.
    test::check(*db.one("SELECT COUNT(*) FROM audit WHERE action ="
        " 'login refused'") == "2" && *db.one("SELECT COUNT(*) FROM audit"
        " WHERE action = 'login'") == "2" && *db.one("SELECT COUNT(*) FROM"
        " audit WHERE action = 'logout'") == "1" && *db.one("SELECT COUNT(*)"
        " FROM audit WHERE action LIKE '% track' OR action LIKE"
        " '% position'") == "3",
        "audit: 2 refused logins, 2 logins, 1 logout and 3 decisions");
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
}

// An invented KNOWN table with every recorded column: `objects` numbered
// near-Earth objects, each found and kept in each of `frames` frames 10
// minutes apart on 1 night, from the rig "rig-a".
Fits_table
whole_known_table(int objects, int frames)
{
    Fits_table table;
    table.name = "KNOWN";
    const int rows = objects * frames;
    for (const std::string &name : known_text_columns()) {
        Table_column c;
        c.is_text = true;
        for (char &ch : c.name = name) {
            ch = static_cast<char>(std::toupper(ch));
        }
        for (int r = 0; r < rows; ++r) {
            const int object = r / frames;
            const int frame = r % frames;
            char text[64];
            if (name == "object") {
                std::snprintf(text, sizeof text, "%05d", 1001 + object);
            } else if (name == "name") {
                std::snprintf(text, sizeof text, "(%d)", 1001 + object);
            } else if (name == "frame") {
                std::snprintf(text, sizeof text, "f%d.sky.fits", frame);
            } else if (name == "utc") {
                std::snprintf(text, sizeof text,
                    "2026-01-02T03:%02d:05.674", 4 + 10 * frame);
            } else if (name == "outcome") {
                std::snprintf(text, sizeof text, "found");
            } else if (name == "rig") {
                std::snprintf(text, sizeof text, "rig-a");
            } else if (name == "catalog") {
                std::snprintf(text, sizeof text, "Gaia3E");
            } else if (name == "band") {
                std::snprintf(text, sizeof text, "Gaia G");
            } else {
                std::snprintf(text, sizeof text, "MPCORB");
            }
            c.text.push_back(text);
        }
        table.columns.push_back(c);
    }
    for (const std::string &name : known_number_columns()) {
        Table_column c;
        for (char &ch : c.name = name) {
            ch = static_cast<char>(std::toupper(ch));
        }
        for (int r = 0; r < rows; ++r) {
            const int object = r / frames;
            const int frame = r % frames;
            double v = 0.0;
            if (name == "mjd") {
                v = 61042.1278 + frame / 144.0;
            } else if (name == "ra" || name == "pred_ra") {
                v = 10.5 + object + 0.001 * frame;
            } else if (name == "dec" || name == "pred_dec") {
                v = 20.5 + object;
            } else if (name == "sigma_ra") {
                v = 0.137;
            } else if (name == "sigma_dec") {
                v = 0.212;
            } else if (name == "mag") {
                v = 17.4;
            } else if (name == "sigma_mag") {
                v = 0.08;
            } else if (name == "kept" || name == "judged" || name == "neo" ||
                name == "numbered" || name == "trailed" ||
                name == "inside") {
                v = 1.0;
            } else if (name == "exptime") {
                v = 300.0;
            } else if (name == "rmsfit") {
                v = 0.04;
            } else if (name == "nstars") {
                v = 2345.0;
            } else if (name == "pred_v") {
                v = 17.2;
            } else if (name == "rate") {
                v = 0.5;
            } else if (name == "seeing") {
                v = 3.3;
            } else if (name == "trail") {
                v = 2.5;
            }
            c.values.push_back(v);
        }
        table.columns.push_back(c);
    }
    return table;
}

// A report is built from the accepted objects of the nights on record,
// less the positions rejected, checked, written to 2 files and recorded;
// what cannot be met is answered 409 with the reason, and a night a
// report was built from is not recorded again unasked.
void
test_reports(Database &db, const Db_config &config,
    const std::string &work, const std::string &values_path)
{
    db.execute("DELETE FROM report");
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
    add_user(db, "ada", "the first password", 1000);
    const std::string known_path = work + "/api_test_known.fits";
    const std::string folder = work + "/api_test_reports";
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    const Fits_table table = whole_known_table(3, 4);
    write_fits_table(known_path, Header(), {}, {}, table);

    Night night;
    night.field = "Field A";
    night.rig = "rig-a";
    night.night = "2026-01-01";
    night.filter = "CLEAR";
    night.label = night_label(night.field, night.night, night.filter,
        night.rig);
    night.program = "objectica test";
    for (int i = 0; i < 4; ++i) {
        Night_frame f;
        f.name = "f" + std::to_string(i) + ".fits";
        f.table_name = "f" + std::to_string(i) + ".sky.fits";
        f.table_path = "/invented/" + f.table_name;
        f.table_sha256 = std::string(64, 'a');
        f.solution.solved = true;
        night.frames.push_back(f);
    }
    night.known = known_rows(table);
    night.known_path = known_path;
    night.known_sha256 = sha256_of_file(known_path);
    record_night(db, night);
    const std::string set = *db.one("SELECT id FROM frame_set");
    const auto track_of = [&db](const char *object) {
        return *db.one("SELECT id FROM track WHERE `object` = ?",
            {std::string(object)});
    };

    Report_context context;
    context.observatory = parse_observatory(R"({
      "report": {"submitter": "E. X. Ample", "observers": ["E. X. Ample"],
        "measurers": ["E. X. Ample"], "position_source": "GPS"},
      "sites": [{"name": "Example Ridge", "latitude_deg": 31.5,
        "longitude_deg": -111.25, "elevation_m": 700.4}],
      "rigs": [{"name": "rig-a", "site": "Example Ridge",
        "time": {"random_uncertainty_s": 0.1,
          "systematic_uncertainty_s": 0.5},
        "telescope": {"design": "Refractor", "aperture_m": 0.15,
          "f_ratio": 8.5, "detector": "CMOS", "mode": "CMO"}}]
    })");
    context.values = load_ades_values(values_path);
    context.folder = folder;
    context.software = "Objectica test";

    const httplib::Headers mark = {{"X-Objectica-Request", "1"}};
    {
        // Without reports set up, the path says so; reading still works.
        Running bare([config] {
            return std::make_unique<Database>(config);
        });
        httplib::Client asks("127.0.0.1", bare.port);
        auto got = asks.Post("/api/reports", mark, "{}", "application/json");
        test::check(got && got->status == 503, "reports: not set up, 503");
        got = asks.Get("/api/reports");
        test::check(got && got->status == 200 &&
            Json::parse(got->body).at("reports").empty(),
            "reports: none at first");
    }
    Running running([config] {
        return std::make_unique<Database>(config);
    }, "", Dialect_table(), &context);
    httplib::Client client("127.0.0.1", running.port);
    auto got = client.Post("/api/reports", mark, "{}", "application/json");
    test::check(got && got->status == 401, "reports: no session, 401");
    got = client.Post("/api/login", mark,
        "{\"user\":\"ada\",\"password\":\"the first password\"}",
        "application/json");
    const std::string set_cookie =
        got ? got->get_header_value("Set-Cookie") : "";
    const httplib::Headers signed_in = {{"X-Objectica-Request", "1"},
        {"Cookie", set_cookie.substr(0, set_cookie.find(';'))}};
    const auto post = [&client, &signed_in](const std::string &path,
        const std::string &body) {
        return client.Post(path, signed_in, body, "application/json");
    };
    got = client.Post("/api/reports", {{"Cookie",
        set_cookie.substr(0, set_cookie.find(';'))}}, "{}",
        "application/json");
    test::check(got && got->status == 403,
        "reports: a session without the pages' header, 403");

    got = post("/api/reports", "{}");
    test::check(got && got->status == 409 &&
        Json::parse(got->body).at("error").get<std::string>().find(
        "accepted") != std::string::npos,
        "reports: nothing accepted, 409 with the reason");
    for (const char *body : {"[]", "{\"application\":\"yes\"}",
        "{\"nights\":7}", "{\"nights\":[\"a\"]}", "{\"nights\":[0]}",
        "{\"nights\":[1.5]}"}) {
        got = post("/api/reports", body);
        test::check(got && got->status == 400,
            std::string("reports: 400 for '") + body + "'");
    }
    test::check_eq(*db.one("SELECT COUNT(*) FROM report"), std::string("0"),
        "reports: nothing recorded by the refused requests");

    // Object 1001 accepted, with its second position rejected; 1002
    // accepted whole; 1003 rejected.
    post("/api/review", "{\"kind\":\"track\",\"id\":" +
        track_of("01001") + ",\"decision\":\"accept\"}");
    // 1002 was rejected first and then accepted: the latest stands.
    post("/api/review", "{\"kind\":\"track\",\"id\":" +
        track_of("01002") + ",\"decision\":\"reject\"}");
    post("/api/review", "{\"kind\":\"track\",\"id\":" +
        track_of("01002") + ",\"decision\":\"accept\"}");
    // 1003 was accepted first and then rejected.
    post("/api/review", "{\"kind\":\"track\",\"id\":" +
        track_of("01003") + ",\"decision\":\"accept\"}");
    post("/api/review", "{\"kind\":\"track\",\"id\":" +
        track_of("01003") + ",\"decision\":\"reject\"}");
    const std::string rejected = *db.one("SELECT id FROM known_position"
        " WHERE `object` = '01001' AND `frame` = 'f1.sky.fits'");
    post("/api/review", "{\"kind\":\"position\",\"id\":" + rejected +
        ",\"decision\":\"reject\"}");

    got = post("/api/reports", "{\"nights\":[999999]}");
    test::check(got && got->status == 409,
        "reports: a night with nothing accepted, 409");
    got = post("/api/reports", "{\"nights\":[" + set + "]}");
    test::check(got && got->status == 200, "reports: built, 200");
    if (!got || got->status != 200) {
        return;
    }
    const Json built = Json::parse(got->body);
    test::check_eq(built.at("positions").get<int>(), 7,
        "reports: 3 of object 1001 and 4 of 1002");
    test::check(built.at("valid") == false && built.at("errors") == 0,
        "reports: no error, and not valid without the schema");
    const std::string id = std::to_string(built.at("id").get<long long>());

    got = client.Get("/api/reports");
    const Json list = Json::parse(got->body).at("reports");
    test::check(list.size() == 1 && list[0].at("kind") == "ordinary" &&
        list[0].at("state") == "not checked" &&
        list[0].at("objects") == 2 && list[0].at("positions") == 7 &&
        list[0].at("built_by") == "ada", "reports: the list's row");
    test::check(!list[0].contains("psv") && !list[0].contains("checks"),
        "reports: the list carries no text");
    got = client.Get("/api/reports/" + id);
    test::check(got && got->status == 200, "report: 200");
    const Json report = Json::parse(got->body);
    const Json &checks = report.at("checks");
    test::check(checks.at("schema_checked") == false &&
        checks.at("rejected_left_out") == 1 &&
        checks.at("findings").empty() && checks.at("progress").empty(),
        "report: what the checks found, and the 1 rejected position");
    test::check_eq(report.at("positions").size(), std::size_t(7),
        "report: its 7 positions");
    int of_1001 = 0;
    bool has_rejected = false;
    bool has_1003 = false;
    for (const Json &p : report.at("positions")) {
        of_1001 += p.at("object") == "01001";
        has_rejected = has_rejected || (p.at("object") == "01001" &&
            p.at("frame") == "f1.sky.fits");
        has_1003 = has_1003 || p.at("object") == "01003";
        test::check(p.at("known_position_id").is_number_integer() &&
            p.at("night") == night.label,
            "report: each position leads back to its row and night");
    }
    test::check(of_1001 == 3 && !has_rejected,
        "report: the rejected position is left out");
    test::check(!has_1003, "report: the rejected object is left out");
    const std::string psv = report.at("psv").get<std::string>();
    const std::string xml = report.at("xml").get<std::string>();
    test::check(psv.find("permID") != std::string::npos &&
        xml.find("<ades") != std::string::npos, "report: both texts");
    test::check_eq(sha256_of(psv),
        report.at("report").at("psv_sha256").get<std::string>(),
        "report: the PSV's checksum is the text's");
    test::check_eq(sha256_of(xml),
        report.at("report").at("xml_sha256").get<std::string>(),
        "report: and the XML's");
    const std::string psv_path = *db.one("SELECT psv_path FROM report");
    test::check(psv_path.rfind(folder + "/report_", 0) == 0 &&
        std::filesystem::is_regular_file(psv_path),
        "report: the file is in the folder for reports");
    test::check_eq(*db.one("SELECT COUNT(*) FROM audit WHERE action ="
        " 'report built'"), std::string("1"), "report: 1 audit row");

    // The file edited afterward is not given as the report's text.
    {
        std::ofstream edit(psv_path, std::ios::app);
        edit << "tampered\n";
    }
    got = client.Get("/api/reports/" + id);
    test::check(got && Json::parse(got->body).at("psv").is_null() &&
        !Json::parse(got->body).at("xml").is_null(),
        "report: a changed file's text is not shown as the report");
    got = client.Get("/api/reports/999999");
    test::check(got && got->status == 404, "report: unknown id, 404");

    // As a code application: the application's rules are applied and each
    // object's standing is recorded.
    got = post("/api/reports", "{\"application\":true}");
    test::check(got && got->status == 200 &&
        Json::parse(got->body).at("valid") == false &&
        Json::parse(got->body).at("errors").get<int>() > 0,
        "application: built, and not valid on 1 night of 2 objects");
    const std::string app =
        std::to_string(Json::parse(got->body).at("id").get<long long>());
    got = client.Get("/api/reports");
    const Json both = Json::parse(got->body).at("reports");
    test::check(both.size() == 2 && std::to_string(
        both[0].at("id").get<long long>()) == app &&
        std::to_string(both[1].at("id").get<long long>()) == id,
        "reports: the list has the newest first");
    got = client.Get("/api/reports/" + app);
    const Json application = Json::parse(got->body);
    test::check(application.at("report").at("kind") == "application" &&
        application.at("report").at("state") == "not valid" &&
        application.at("checks").at("progress").size() == 2 &&
        application.at("checks").at("progress")[0].at("needs_a_night") ==
        true, "application: 2 objects, each needing a second night");

    // The night's measurements are not replaced unasked while reports
    // and decisions hang on them.
    std::string said;
    try {
        record_night(db, night);
    } catch (const std::runtime_error &e) {
        said = e.what();
    }
    test::check(said.find("--discard-reviews") != std::string::npos,
        "night: recording again is refused");
    db.execute("DELETE FROM review");
    said.clear();
    try {
        record_night(db, night);
    } catch (const std::runtime_error &e) {
        said = e.what();
    }
    test::check(said.find("2 reports were built") != std::string::npos,
        "night: refused for the reports alone, saying how many");
    record_night(db, night, true);
    test::check_eq(*db.one("SELECT COUNT(*) FROM report"), std::string("2"),
        "night: recorded again when told, the reports stay");
    test::check_eq(*db.one("SELECT COUNT(*) FROM report_position WHERE"
        " known_position_id IS NOT NULL"), std::string("0"),
        "night: and no longer lead back to rows that are gone");
    test::check_eq(*db.one("SELECT COUNT(*) FROM report_position WHERE"
        " `object` = '01001'"), std::string("6"),
        "night: but keep the object, frame and time of each position");

    // The KNOWN table changed since the night was recorded: refused.
    post("/api/review", "{\"kind\":\"track\",\"id\":" +
        track_of("01001") + ",\"decision\":\"accept\"}");
    write_fits_table(known_path, Header(), {}, {}, whole_known_table(3, 5));
    got = post("/api/reports", "{}");
    test::check(got && got->status == 409 &&
        Json::parse(got->body).at("error").get<std::string>().find(
        "has changed") != std::string::npos,
        "reports: a KNOWN table that changed is refused");
    std::remove(known_path.c_str());
    got = post("/api/reports", "{}");
    test::check(got && got->status == 409 &&
        Json::parse(got->body).at("error").get<std::string>().find(
        "not where it was recorded") != std::string::npos,
        "reports: a KNOWN table that is gone is refused");
    test::check_eq(*db.one("SELECT COUNT(*) FROM report"), std::string("2"),
        "reports: and nothing more is recorded");

    std::filesystem::remove_all(folder, ec);
    db.execute("DELETE FROM report");
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
}

// A doorway that reaches no network: it writes down each form it is asked
// to post and answers as told. Whatever address the code under test asks
// for, nothing leaves the test.
class Recording_doorway : public Http {
public:
    // What every doorway made from the same log shares.
    struct Log {
        std::vector<std::string> urls;
        std::vector<Form_fields> forms;
        long status = 200;
        std::string answer = "[note]. Submission ID is "
            "2026-12-15T01:02:03.456_0000abcd";
        std::vector<std::string> json_urls;
        std::vector<std::string> json_bodies;
        long json_status = 200;
        std::string json_answer;
    };
    // A doorway writing to `log`.
    explicit Recording_doorway(Log *log) : log_(log) {}
    // Not used by the code under test; answers as nothing came back.
    Http_response
    post_form(const std::string &, const Form_fields &, double) override
    {
        return Http_response();
    }
    // Writes down a request with a JSON body, as the status interface is
    // asked, and gives the status answer the log holds.
    Http_response
    send_json(const std::string &method, const std::string &url,
        const std::string &body, double) override
    {
        log_->json_urls.push_back(method + " " + url);
        log_->json_bodies.push_back(body);
        Http_response out;
        out.status = log_->json_status;
        out.body = log_->json_answer;
        return out;
    }
    // Writes the form down and gives the answer the log holds.
    Http_response
    post_multipart(const std::string &url, const Form_fields &fields,
        double) override
    {
        log_->urls.push_back(url);
        log_->forms.push_back(fields);
        Http_response out;
        out.status = log_->status;
        out.body = log_->answer;
        if (log_->status == 0) {
            out.error = "invented: no route";
        }
        return out;
    }

private:
    Log *log_;
};

// The value of a form's field, or empty.
std::string
field_of(const Form_fields &fields, const std::string &name)
{
    for (const auto &field : fields) {
        if (field.first == name) {
            return field.second;
        }
    }
    return std::string();
}

// A valid report is approved by a signed-in person and sent to the test
// endpoint, each step recorded; and every way it may not be is refused
// with nothing sent: not signed in, not approved, no contact address, a
// report that is not valid, a file changed after approval, a position
// rejected or a night no longer accepted since it was built, a night
// recorded again, and the live endpoint.
void
test_approve_and_send(Database &db, const Db_config &config,
    const std::string &work, const std::string &values_path)
{
    db.execute("DELETE FROM report");
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
    add_user(db, "ada", "the first password", 1000);
    const std::string known_path = work + "/api_test_send_known.fits";
    const std::string folder = work + "/api_test_send_reports";
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    const Fits_table table = whole_known_table(2, 4);
    write_fits_table(known_path, Header(), {}, {}, table);
    Night night;
    night.field = "Field S";
    night.rig = "rig-a";
    night.night = "2026-01-01";
    night.filter = "CLEAR";
    night.label = night_label(night.field, night.night, night.filter,
        night.rig);
    night.program = "objectica test";
    for (int i = 0; i < 4; ++i) {
        Night_frame f;
        f.name = "f" + std::to_string(i) + ".fits";
        f.table_name = "f" + std::to_string(i) + ".sky.fits";
        f.table_path = "/invented/" + f.table_name;
        f.table_sha256 = std::string(64, 'a');
        f.solution.solved = true;
        night.frames.push_back(f);
    }
    night.known = known_rows(table);
    night.known_path = known_path;
    night.known_sha256 = sha256_of_file(known_path);
    record_night(db, night);

    // Reports are made here directly, so that 1 can be recorded as valid:
    // the server's own builder calls none valid without the MPC's schema.
    Report_context reports;
    reports.observatory = parse_observatory(R"({
      "report": {"submitter": "E. X. Ample", "observers": ["E. X. Ample"],
        "measurers": ["E. X. Ample"], "position_source": "GPS"},
      "sites": [{"name": "Example Ridge", "latitude_deg": 31.5,
        "longitude_deg": -111.25, "elevation_m": 700.4}],
      "rigs": [{"name": "rig-a", "site": "Example Ridge",
        "time": {"random_uncertainty_s": 0.1,
          "systematic_uncertainty_s": 0.5},
        "telescope": {"design": "Refractor", "aperture_m": 0.15,
          "f_ratio": 8.5, "detector": "CMOS", "mode": "CMO"}}]
    })");
    reports.values = load_ades_values(values_path);
    reports.folder = folder;
    reports.software = "Objectica test";
    const auto accept_all = [&db] {
        const Db_rows tracks = db.query("SELECT id FROM track");
        for (const auto &row : tracks.rows) {
            Review_request r;
            r.kind = "track";
            r.id = std::atoll(row.at(0)->c_str());
            r.decision = "accept";
            r.user = "ada";
            record_review(db, r);
        }
    };
    accept_all();
    // A report as built here is "not checked"; mark_valid records it as
    // if the schema had passed, which is all that is under test.
    const auto build = [&](bool mark_valid) {
        Report_asked asked;
        asked.user = "ada";
        const Report_built built = build_report_from_store(db, reports,
            asked);
        if (mark_valid) {
            db.execute("UPDATE report SET state = 'valid' WHERE id = ?",
                {std::to_string(built.id)});
        }
        return std::to_string(built.id);
    };

    Recording_doorway::Log log;
    Send_context sending;
    sending.http = [&log] {
        return std::unique_ptr<Http>(new Recording_doorway(&log));
    };
    sending.contact = "invented-address@example.invalid";
    sending.test_root = "http://stand-in.invalid";
    sending.software = "Objectica test";

    const httplib::Headers mark = {{"X-Objectica-Request", "1"}};
    Review_server server([config] {
        return std::make_unique<Database>(config);
    }, "objectica test");
    server.set_reports(reports);
    server.set_sending(sending);
    const int port = server.bind("127.0.0.1", 0);
    std::thread serving([&server] {
        server.serve();
    });
    httplib::Client client("127.0.0.1", port);
    for (int i = 0; i < 200 && !client.Get("/api/health"); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    auto got = client.Post("/api/login", mark,
        "{\"user\":\"ada\",\"password\":\"the first password\"}",
        "application/json");
    const std::string set_cookie =
        got ? got->get_header_value("Set-Cookie") : "";
    const httplib::Headers signed_in = {{"X-Objectica-Request", "1"},
        {"Cookie", set_cookie.substr(0, set_cookie.find(';'))}};
    const auto post = [&client, &signed_in](const std::string &path,
        const std::string &body) {
        return client.Post(path, signed_in, body, "application/json");
    };
    const auto refused = [](const httplib::Result &result, int status,
        const std::string &words) {
        return result && result->status == status &&
            Json::parse(result->body).at("error").get<std::string>().find(
            words) != std::string::npos;
    };
    const std::string test_purpose = "{\"purpose\":\"test\"}";
    const std::string test_endpoint = "{\"endpoint\":\"test\"}";

    // A report that is not valid can be neither approved nor sent.
    const std::string unchecked = build(false);
    got = post("/api/reports/" + unchecked + "/approve", test_purpose);
    test::check(refused(got, 409, "not checked"),
        "approve: a report not checked against the schema is refused");
    got = post("/api/reports/" + unchecked + "/submit", test_endpoint);
    test::check(refused(got, 409, "not checked"),
        "send: and cannot be sent");

    const std::string id = build(true);
    const std::string base = "/api/reports/" + id;
    got = client.Post(base + "/approve", mark, test_purpose,
        "application/json");
    test::check(got && got->status == 401, "approve: no session, 401");
    got = client.Post(base + "/submit", mark, test_endpoint,
        "application/json");
    test::check(got && got->status == 401, "send: no session, 401");
    got = client.Post(base + "/submit", {{"Cookie",
        set_cookie.substr(0, set_cookie.find(';'))}}, test_endpoint,
        "application/json");
    test::check(got && got->status == 403,
        "send: a session without the pages' header, 403");
    for (const char *body : {"{}", "{\"purpose\":\"both\"}", "[]"}) {
        got = post(base + "/approve", body);
        test::check(got && got->status == 400,
            std::string("approve: 400 for '") + body + "'");
    }
    got = post(base + "/submit", "{\"endpoint\":\"everywhere\"}");
    test::check(got && got->status == 400, "send: 400 for a bad endpoint");
    got = post("/api/reports/999999/approve", test_purpose);
    test::check(got && got->status == 404, "approve: unknown report, 404");
    got = post("/api/reports/999999/submit", test_endpoint);
    test::check(got && got->status == 404, "send: unknown report, 404");

    // Not approved: nothing is sent.
    got = post(base + "/submit", test_endpoint);
    test::check(refused(got, 409, "has not been approved"),
        "send: not approved, 409");
    // The live endpoint: with live submission off, as it is unless a
    // person turned it on, nothing is approved or sent for it.
    got = post(base + "/approve", "{\"purpose\":\"live\"}");
    test::check(refused(got, 409, "not enabled"),
        "approve: for the live endpoint with live submission off");
    got = post(base + "/submit", "{\"endpoint\":\"live\"}");
    test::check(refused(got, 409, "has not been approved"),
        "send: to the live endpoint, refused");
    test::check(log.urls.empty(), "nothing has been sent so far");

    // Approved, then sent: the bytes of the file, to the test address,
    // with the contact address, and all of it recorded.
    got = post(base + "/approve", test_purpose);
    test::check(got && got->status == 200, "approve: 200");
    const std::string psv_path = *db.one("SELECT psv_path FROM report"
        " WHERE id = ?", {id});
    const std::string psv_sum = *db.one("SELECT psv_sha256 FROM report"
        " WHERE id = ?", {id});
    test::check_eq(*db.one("SELECT CONCAT(purpose, ' ', sha256, ' ',"
        " user_name) FROM approval WHERE report_id = ?", {id}),
        "test " + psv_sum + " ada",
        "approve: recorded with the purpose, the checksum and who");
    got = post(base + "/submit", test_endpoint);
    test::check(got && got->status == 200, "send: 200");
    if (got && got->status == 200) {
        const Json sent = Json::parse(got->body);
        test::check(sent.at("received") == true && sent.at("status") == 200 &&
            sent.at("mpc_id") == "2026-12-15T01:02:03.456_0000abcd",
            "send: received, with the MPC's submission ID read out");
    }
    test::check_eq(log.urls.size(), std::size_t(1), "send: 1 request left");
    if (log.urls.size() == 1) {
        test::check_eq(log.urls[0],
            std::string("http://stand-in.invalid/submit_psv_test"),
            "send: to the test address, as PSV");
        std::stringstream file;
        file << std::ifstream(psv_path, std::ios::binary).rdbuf();
        test::check(field_of(log.forms[0], "source") == file.str() &&
            sha256_of(field_of(log.forms[0], "source")) == psv_sum,
            "send: the bytes sent are the bytes approved");
        test::check_eq(field_of(log.forms[0], "ac2"),
            std::string("invented-address@example.invalid"),
            "send: the contact address goes with it");
        test::check(field_of(log.forms[0], "ack").find("report " + id) !=
            std::string::npos, "send: the message names the report");
    }
    const Db_rows row = db.query("SELECT endpoint, sha256, received,"
        " http_status, mpc_id, user_name, url FROM submission"
        " WHERE report_id = ?", {id});
    test::check(row.rows.size() == 1 && *row.rows[0][0] == "test" &&
        *row.rows[0][1] == psv_sum && *row.rows[0][2] == "1" &&
        *row.rows[0][3] == "200" && *row.rows[0][5] == "ada",
        "send: recorded with the endpoint, the checksum, the outcome and "
        "who");
    // The contact address is in no table.
    bool leaked = false;
    for (const char *statement : {
        "SELECT COUNT(*) FROM submission WHERE CONCAT_WS(' ', url, answer,"
        " error, user_name) LIKE '%invented-address%'",
        "SELECT COUNT(*) FROM audit WHERE CONCAT_WS(' ', who, action,"
        " record, detail) LIKE '%invented-address%'",
        "SELECT COUNT(*) FROM approval WHERE user_name LIKE"
        " '%invented-address%'"}) {
        leaked = leaked || *db.one(statement) != "0";
    }
    test::check(!leaked, "send: the contact address is recorded nowhere");
    test::check(*db.one("SELECT COUNT(*) FROM audit WHERE action ="
        " 'report approved for test'") == "1" && *db.one("SELECT COUNT(*)"
        " FROM audit WHERE action = 'report sent to test'") == "1",
        "send: the approval and the sending are in the audit trail");
    // The report's page is told all of it.
    got = client.Get(base);
    const Json page = Json::parse(got->body).at("sending");
    test::check(page.at("approvals").size() == 1 &&
        page.at("submissions").size() == 1 && page.at("fault").is_null() &&
        page.at("submissions")[0].at("received") == true,
        "page: the approval, the submission, and nothing in the way");

    // An answer that is not 200, and no answer at all, are recorded as
    // not received.
    log.status = 500;
    log.answer = "server error";
    got = post(base + "/submit", test_endpoint);
    test::check(got && got->status == 200 &&
        Json::parse(got->body).at("received") == false &&
        Json::parse(got->body).at("mpc_id").is_null(),
        "send: an answer of 500 is not a receipt");
    log.status = 0;
    got = post(base + "/submit", test_endpoint);
    test::check(got && got->status == 200 &&
        Json::parse(got->body).at("received") == false,
        "send: no answer is not a receipt");
    test::check_eq(*db.one("SELECT COUNT(*) FROM submission WHERE"
        " received = 0"), std::string("2"), "send: both are recorded");
    log.status = 200;
    log.answer = "received with no id";
    const std::size_t before = log.urls.size();

    // The file edited after approval: the approval is of other bytes.
    const std::string edited = build(true);
    post("/api/reports/" + edited + "/approve", test_purpose);
    const std::string edited_path = *db.one("SELECT psv_path FROM report"
        " WHERE id = ?", {edited});
    {
        std::ofstream more(edited_path, std::ios::app);
        more << "one more line\n";
    }
    got = post("/api/reports/" + edited + "/submit", test_endpoint);
    test::check(refused(got, 409, "has changed"),
        "send: a file changed after approval is refused");
    got = post("/api/reports/" + edited + "/approve", test_purpose);
    test::check(refused(got, 409, "has changed"),
        "approve: and cannot be approved again as it is");
    // Were the record made to agree with the edited file, the approval
    // would still be of the bytes it named and not of these.
    db.execute("UPDATE report SET psv_sha256 = ? WHERE id = ?",
        {sha256_of_file(edited_path), edited});
    got = post("/api/reports/" + edited + "/submit", test_endpoint);
    test::check(refused(got, 409, "has not been approved"),
        "send: an approval of other bytes does not cover these");

    // A position rejected after the report was built.
    const std::string late = build(true);
    post("/api/reports/" + late + "/approve", test_purpose);
    Review_request reject;
    reject.kind = "position";
    reject.id = std::atoll(db.one("SELECT known_position_id FROM"
        " report_position WHERE report_id = ? LIMIT 1", {late})->c_str());
    reject.decision = "reject";
    reject.user = "ada";
    record_review(db, reject);
    got = post("/api/reports/" + late + "/submit", test_endpoint);
    test::check(refused(got, 409, "rejected since"),
        "send: a position rejected since the report was built");
    reject.decision = "clear";
    record_review(db, reject);
    // The object's night no longer accepted.
    Review_request track;
    track.kind = "track";
    track.id = std::atoll(db.one("SELECT id FROM track LIMIT 1")->c_str());
    track.decision = "reject";
    track.user = "ada";
    record_review(db, track);
    got = post("/api/reports/" + late + "/submit", test_endpoint);
    test::check(refused(got, 409, "no longer accepted"),
        "send: a night no longer accepted");
    track.decision = "clear";
    record_review(db, track);
    got = post("/api/reports/" + late + "/submit", test_endpoint);
    test::check(refused(got, 409, "no longer accepted"),
        "send: a night whose acceptance was taken back");
    // No decision on record at all is not an acceptance either. This
    // cannot come about through the program, which never removes a
    // decision; the rows are removed here to hold the guard to it.
    db.execute("DELETE FROM review WHERE track_id = ?",
        {std::to_string(track.id)});
    got = post("/api/reports/" + late + "/submit", test_endpoint);
    test::check(refused(got, 409, "no longer accepted"),
        "send: a night with no decision on record");
    track.decision = "accept";
    record_review(db, track);
    got = client.Get("/api/reports/" + late);
    test::check(Json::parse(got->body).at("sending").at("fault").is_null(),
        "page: accepted again, nothing stands in the way");
    // The night recorded again: the report's positions lead nowhere.
    record_night(db, night, true);
    got = post("/api/reports/" + late + "/submit", test_endpoint);
    test::check(refused(got, 409, "no longer lead back"),
        "send: a night recorded again since");
    got = client.Get("/api/reports/" + late);
    test::check(Json::parse(got->body).at("sending").at("fault")
        .get<std::string>().find("no longer lead back") != std::string::npos,
        "page: and the report's page says why");
    test::check_eq(log.urls.size(), before,
        "none of the refused sendings left the machine");

    // No contact address: nothing is sent.
    server.stop();
    serving.join();
    accept_all();
    const std::string again = build(true);
    Send_context silent = sending;
    silent.contact.clear();
    Review_server other([config] {
        return std::make_unique<Database>(config);
    }, "objectica test");
    other.set_sending(silent);
    const int other_port = other.bind("127.0.0.1", 0);
    std::thread other_serving([&other] {
        other.serve();
    });
    httplib::Client other_client("127.0.0.1", other_port);
    for (int i = 0; i < 200 && !other_client.Get("/api/health"); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    other_client.Post("/api/reports/" + again + "/approve", signed_in,
        test_purpose, "application/json");
    got = other_client.Post("/api/reports/" + again + "/submit", signed_in,
        test_endpoint, "application/json");
    test::check(refused(got, 409, "no contact address"),
        "send: with no contact address set, refused");
    test::check_eq(log.urls.size(), before, "and nothing left the machine");
    other.stop();
    other_serving.join();
    // A server with sending not set up says so.
    {
        Running bare([config] {
            return std::make_unique<Database>(config);
        });
        httplib::Client asks("127.0.0.1", bare.port);
        got = asks.Post("/api/reports/" + again + "/submit", signed_in,
            test_endpoint, "application/json");
        test::check(got && got->status == 503, "send: not set up, 503");
    }

    test::check_eq(mpc_submission_id("x. Submission ID is abc_123\n"),
        std::string("abc_123"), "id: read to the end of its word");
    test::check(mpc_submission_id("no id here").empty(), "id: none");
    std::remove(known_path.c_str());
    std::filesystem::remove_all(folder, ec);
    db.execute("DELETE FROM report");
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
}

// The live endpoint, reached only through the stand-in doorway: nothing in
// this test touches a network. Both locks must be open for the text sent,
// and each is tried closed; an approval for the test endpoint does not
// serve; a position already received live is not sent again; a half-made
// rehearsal is refused; and what the MPC says of a submission is asked for
// live submissions only, not more often than once a minute, and recorded.
void
test_live_sending(Database &db, const Db_config &config,
    const std::string &work, const std::string &values_path)
{
    db.execute("DELETE FROM report");
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
    db.execute("DELETE FROM setting");
    add_user(db, "ada", "the first password", 1000);
    const std::string known_path = work + "/api_test_live_known.fits";
    const std::string folder = work + "/api_test_live_reports";
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    const Fits_table table = whole_known_table(2, 4);
    write_fits_table(known_path, Header(), {}, {}, table);
    Night night;
    night.field = "Field L";
    night.rig = "rig-a";
    night.night = "2026-01-01";
    night.filter = "CLEAR";
    night.label = night_label(night.field, night.night, night.filter,
        night.rig);
    night.program = "objectica test";
    for (int i = 0; i < 4; ++i) {
        Night_frame f;
        f.name = "f" + std::to_string(i) + ".fits";
        f.table_name = "f" + std::to_string(i) + ".sky.fits";
        f.table_path = "/invented/" + f.table_name;
        f.table_sha256 = std::string(64, 'a');
        f.solution.solved = true;
        night.frames.push_back(f);
    }
    night.known = known_rows(table);
    night.known_path = known_path;
    night.known_sha256 = sha256_of_file(known_path);
    record_night(db, night);
    Report_context reports;
    reports.observatory = parse_observatory(R"({
      "report": {"submitter": "E. X. Ample", "observers": ["E. X. Ample"],
        "measurers": ["E. X. Ample"], "position_source": "GPS"},
      "sites": [{"name": "Example Ridge", "latitude_deg": 31.5,
        "longitude_deg": -111.25, "elevation_m": 700.4}],
      "rigs": [{"name": "rig-a", "site": "Example Ridge",
        "time": {"random_uncertainty_s": 0.1,
          "systematic_uncertainty_s": 0.5},
        "telescope": {"design": "Refractor", "aperture_m": 0.15,
          "f_ratio": 8.5, "detector": "CMOS", "mode": "CMO"}}]
    })");
    reports.values = load_ades_values(values_path);
    reports.folder = folder;
    reports.software = "Objectica test";
    const Db_rows tracks = db.query("SELECT id FROM track");
    for (const auto &row : tracks.rows) {
        Review_request r;
        r.kind = "track";
        r.id = std::atoll(row.at(0)->c_str());
        r.decision = "accept";
        r.user = "ada";
        record_review(db, r);
    }
    // A report recorded as valid, as if the schema had passed.
    const auto build = [&] {
        Report_asked asked;
        asked.user = "ada";
        const Report_built built = build_report_from_store(db, reports,
            asked);
        db.execute("UPDATE report SET state = 'valid' WHERE id = ?",
            {std::to_string(built.id)});
        return std::to_string(built.id);
    };

    Recording_doorway::Log log;
    Send_context sending;
    sending.http = [&log] {
        return std::unique_ptr<Http>(new Recording_doorway(&log));
    };
    sending.contact = "invented-address@example.invalid";
    sending.software = "Objectica test";
    // No stand-in roots: the MPC's own addresses are asked for, and the
    // doorway writes them down and goes nowhere.

    const httplib::Headers mark = {{"X-Objectica-Request", "1"}};
    const auto serve_with = [&](const Send_context &context,
        const std::function<void(httplib::Client &,
        const httplib::Headers &)> &body) {
        Review_server server([config] {
            return std::make_unique<Database>(config);
        }, "objectica test");
        server.set_reports(reports);
        server.set_sending(context);
        const int port = server.bind("127.0.0.1", 0);
        std::thread serving([&server] {
            server.serve();
        });
        httplib::Client client("127.0.0.1", port);
        for (int i = 0; i < 200 && !client.Get("/api/health"); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        auto got = client.Post("/api/login", mark,
            "{\"user\":\"ada\",\"password\":\"the first password\"}",
            "application/json");
        const std::string set_cookie =
            got ? got->get_header_value("Set-Cookie") : "";
        const httplib::Headers signed_in = {{"X-Objectica-Request", "1"},
            {"Cookie", set_cookie.substr(0, set_cookie.find(';'))}};
        body(client, signed_in);
        server.stop();
        serving.join();
    };
    const auto refused = [](const httplib::Result &result, int status,
        const std::string &words) {
        return result && result->status == status &&
            Json::parse(result->body).at("error").get<std::string>().find(
            words) != std::string::npos;
    };
    const std::string test_purpose = "{\"purpose\":\"test\"}";
    const std::string live_purpose = "{\"purpose\":\"live\"}";
    const std::string test_endpoint = "{\"endpoint\":\"test\"}";
    const std::string live_endpoint = "{\"endpoint\":\"live\"}";
    const std::string live_on =
        "{\"name\":\"mpc.live_enabled\",\"on\":true}";
    const std::string live_off =
        "{\"name\":\"mpc.live_enabled\",\"on\":false}";
    const std::string id = build();
    const std::string base = "/api/reports/" + id;
    std::string live_submission;

    // First a rehearsal: the same report taken all the way to "live"
    // with every address a stand-in's. What it leaves on record must
    // neither open nor close anything for the MPC afterward.
    Send_context rehearsal = sending;
    rehearsal.test_root = "http://127.0.0.1:9";
    rehearsal.live_root = "http://127.0.0.1:9";
    rehearsal.status_url = "http://127.0.0.1:9/status";
    serve_with(rehearsal, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        const auto post = [&](const std::string &path,
            const std::string &body) {
            return client.Post(path, signed_in, body, "application/json");
        };
        post("/api/settings", live_on);
        post(base + "/approve", test_purpose);
        post(base + "/submit", test_endpoint);
        auto got = post(base + "/approve", live_purpose);
        test::check(got && got->status == 200,
            "rehearsal: approved for live after the stand-in test");
        got = post(base + "/submit", live_endpoint);
        test::check(got && got->status == 200 && log.urls.size() == 2 &&
            log.urls[1] == "http://127.0.0.1:9/submit_psv",
            "rehearsal: sent live, to the stand-in");
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "already been received"),
            "rehearsal: and not twice, within the rehearsal");
        got = client.Get(base);
        const Json page = Json::parse(got->body).at("sending");
        test::check(page.at("test_received") == true &&
            page.at("sent_live") == true &&
            page.at("submissions").size() == 2 &&
            page.at("submissions")[0].at("stand_in") == true &&
            page.at("submissions")[1].at("stand_in") == true,
            "rehearsal: its page counts its own sendings, marked as "
            "stand-in");
    });
    // The rehearsal over: the lock and the trail as a new installation's,
    // the sendings and approvals still on record.
    db.execute("DELETE FROM setting");
    db.execute("DELETE FROM audit");
    log = Recording_doorway::Log();
    test::check(*db.one("SELECT COUNT(*) FROM submission WHERE received ="
        " 1") == "2", "rehearsal: 2 sendings stay on record");

    serve_with(sending, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        const auto post = [&](const std::string &path,
            const std::string &body) {
            return client.Post(path, signed_in, body, "application/json");
        };
        // Lock 1 is off unless turned on, and is changed only signed in.
        auto got = client.Get("/api/settings");
        Json settings = Json::parse(got->body).at("settings");
        test::check(settings.size() == 1 &&
            settings[0].at("name") == "mpc.live_enabled" &&
            settings[0].at("on") == false &&
            settings[0].at("changed").is_null(),
            "settings: live submission is off and was never set");
        got = client.Post("/api/settings", mark, live_on,
            "application/json");
        test::check(got && got->status == 401,
            "settings: not signed in, 401");
        for (const char *body : {"{}", "{\"name\":\"mpc.live_enabled\"}",
            "{\"name\":\"mpc.live_enabled\",\"on\":\"yes\"}",
            "{\"name\":\"no.such.setting\",\"on\":true}"}) {
            got = post("/api/settings", body);
            test::check(got && got->status == 400,
                std::string("settings: 400 for '") + body + "'");
        }
        test::check(*db.one("SELECT COUNT(*) FROM setting") == "0",
            "settings: nothing changed by the refused requests");

        // With lock 1 off: no approval for live, and no sending.
        post(base + "/approve", test_purpose);
        got = post(base + "/approve", live_purpose);
        test::check(refused(got, 409, "not enabled"),
            "lock 1 off: no approval for the live endpoint");
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "has not been approved"),
            "lock 1 off: an approval for the test endpoint does not serve");

        got = post("/api/settings", live_on);
        test::check(got && got->status == 200 &&
            Json::parse(got->body).at("on") == true,
            "settings: live submission turned on");
        test::check(*db.one("SELECT COUNT(*) FROM audit WHERE action ="
            " 'setting changed' AND detail = 'now true'") == "1",
            "settings: the change is in the audit trail");
        got = client.Get("/api/settings");
        test::check(Json::parse(got->body).at("settings")[0].at("changed")
            .get<std::string>().rfind("ada at ", 0) == 0,
            "settings: and says who made it");

        // Lock 1 on, but the test endpoint has not received this text.
        got = post(base + "/approve", live_purpose);
        test::check(refused(got, 409, "test endpoint has not received"),
            "lock 2: no live approval before the test endpoint has it");
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "has not been approved"),
            "lock 2: and so no sending");
        test::check(log.urls.empty(), "nothing has left so far");
        got = client.Get(base);
        test::check(Json::parse(got->body).at("sending")
            .at("test_received") == false &&
            Json::parse(got->body).at("sending").at("sent_live") == false,
            "page: a stand-in's sendings do not count as the MPC's");
        {
            const Json approvals = Json::parse(got->body).at("sending")
                .at("approvals");
            // The rehearsal's approvals are told as a stand-in's and
            // as not counting now; the one just given for the MPC's
            // test address counts.
            int stand_ins = 0;
            bool right = true;
            for (const Json &a : approvals) {
                stand_ins += a.at("stand_in") == true;
                right = right &&
                    a.at("for_now") == (a.at("stand_in") == false);
            }
            test::check(right && stand_ins == 2 && approvals.size() == 3,
                "page: the rehearsal's 2 approvals are told as given for "
                "another address");
        }

        // To the test endpoint, then approved for live, then sent.
        got = post(base + "/submit", test_endpoint);
        test::check(got && got->status == 200 && log.urls.size() == 1 &&
            log.urls[0] == "https://minorplanetcenter.net/submit_psv_test",
            "test: sent to the test address");
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "has not been approved"),
            "lock 2: received by the test endpoint is not an approval");
        got = client.Get(base);
        Json page = Json::parse(got->body).at("sending");
        test::check(page.at("live_enabled") == true &&
            page.at("test_received") == true,
            "page: told that lock 1 is on and the test endpoint has it");
        got = post(base + "/approve", live_purpose);
        test::check(got && got->status == 200, "lock 2: approved for live");

        test::check_eq(*db.one("SELECT url FROM approval WHERE purpose ="
            " 'live' ORDER BY id DESC LIMIT 1"),
            std::string("https://minorplanetcenter.net/submit_psv"),
            "lock 2: the approval names the MPC's live address");
        // The test endpoint's receipt is asked for again at the moment
        // of sending, not only when the approval was given.
        db.execute("UPDATE submission SET received = 0 WHERE endpoint ="
            " 'test' AND url LIKE 'https://minorplanetcenter.net/%'");
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "test endpoint has not received"),
            "lock 2: no live sending once the test receipt is gone");
        db.execute("UPDATE submission SET received = 1 WHERE endpoint ="
            " 'test' AND url LIKE 'https://minorplanetcenter.net/%'");

        // Lock 1 turned off again after the approval: nothing is sent.
        post("/api/settings", live_off);
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "not enabled"),
            "lock 1 turned off after the approval: refused");
        test::check_eq(log.urls.size(), std::size_t(1),
            "and nothing more has left");
        post("/api/settings", live_on);

        // A live sending the MPC did not receive is recorded as such and
        // does not stand in the way of trying again.
        log.status = 500;
        log.answer = "an invented failure";
        got = post(base + "/submit", live_endpoint);
        test::check(got && got->status == 200 &&
            Json::parse(got->body).at("received") == false,
            "live: an answer that is not a success is not received");
        test::check(*db.one("SELECT COUNT(*) FROM submission WHERE"
            " endpoint = 'live' AND received = 0") == "1" &&
            Json::parse(client.Get(base)->body).at("sending")
            .at("sent_live") == false,
            "live: and is recorded as not received");
        log.status = 200;

        log.answer = "[note]. Submission ID is "
            "2026-12-15T04:05:06.789_0000LIVE";
        got = post(base + "/submit", live_endpoint);
        test::check(got && got->status == 200 &&
            Json::parse(got->body).at("received") == true,
            "live: after a sending that was not received, it is sent");
        test::check_eq(log.urls.size(), std::size_t(3),
            "live: 1 request more");
        if (log.urls.size() == 3) {
            test::check_eq(log.urls[2],
                std::string("https://minorplanetcenter.net/submit_psv"),
                "live: to the live address, as the MPC's page gives it");
            test::check_eq(sha256_of(field_of(log.forms[2], "source")),
                *db.one("SELECT sha256 FROM approval WHERE report_id = ?"
                " AND purpose = 'live'", {id}),
                "live: the bytes sent are the bytes approved for live");
        }
        const Db_rows row = db.query("SELECT id, endpoint, received, mpc_id"
            " FROM submission WHERE report_id = ? AND endpoint = 'live' AND"
            " received = 1 AND url LIKE 'https://minorplanetcenter.net/%'",
            {id});
        test::check(row.rows.size() == 1 && *row.rows[0][2] == "1" &&
            *row.rows[0][3] == "2026-12-15T04:05:06.789_0000LIVE",
            "live: recorded with the MPC's ID");
        live_submission = row.rows.empty() ? "0" : *row.rows[0][0];
        test::check(*db.one("SELECT COUNT(*) FROM audit WHERE action ="
            " 'report sent to live'") == "2",
            "live: both sendings are in the audit trail");

        // The same report, and another holding the same positions, are
        // not sent live again.
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "already been received"),
            "resend: the same report is refused");
        const std::string twin = build();
        post("/api/reports/" + twin + "/approve", test_purpose);
        post("/api/reports/" + twin + "/submit", test_endpoint);
        got = post("/api/reports/" + twin + "/approve", live_purpose);
        test::check(refused(got, 409, "already been received"),
            "resend: another report of the same positions is refused");
        got = post("/api/reports/" + twin + "/submit", live_endpoint);
        test::check(got && got->status == 409,
            "resend: and cannot be sent");
        int live_posts = 0;
        for (const std::string &url : log.urls) {
            live_posts += url == "https://minorplanetcenter.net/submit_psv";
        }
        test::check_eq(live_posts, 2,
            "resend: 2 live requests in all have left, 1 not received");

        // What the MPC says of it.
        const std::string ask = "/api/submissions/" + live_submission +
            "/status";
        got = client.Post(ask, mark, "{}", "application/json");
        test::check(got && got->status == 401, "status: not signed in, 401");
        log.json_answer = "{\"accepted\": true, \"pipeline_entry_time\":"
            " \"2026-12-15T04:06:00.696565+00:00\", \"fault_events\": []}";
        got = post(ask, "{}");
        test::check(got && got->status == 200 &&
            Json::parse(got->body).at("known") == true &&
            Json::parse(got->body).at("accepted") == true,
            "status: asked, and accepted");
        test::check(log.json_urls.size() == 1 && log.json_urls[0] ==
            "GET https://data.minorplanetcenter.net/api/submission-status" &&
            Json::parse(log.json_bodies[0]).at("submission_id") ==
            "2026-12-15T04:05:06.789_0000LIVE",
            "status: a GET of the status address with the MPC's ID");
        const Db_rows status = db.query("SELECT http_status, accepted,"
            " pipeline_entry_time, user_name FROM submission_status");
        test::check(status.rows.size() == 1 && *status.rows[0][0] == "200" &&
            *status.rows[0][1] == "1" && status.rows[0][2]->rfind(
            "2026-12-15T04:06:00", 0) == 0 && *status.rows[0][3] == "ada",
            "status: recorded as it was answered");
        got = post(ask, "{}");
        test::check(refused(got, 409, "less than 60 seconds"),
            "status: not asked again within a minute");
        test::check_eq(log.json_urls.size(), std::size_t(1),
            "status: and no second request left");
        got = client.Get(base);
        page = Json::parse(got->body).at("sending");
        bool shown = false;
        for (const Json &s : page.at("submissions")) {
            if (s.at("endpoint") == "live") {
                shown = !s.at("status_asked").is_null() &&
                    s.at("status_asked").at("accepted") == true;
            } else {
                test::check(s.at("status_asked").is_null(),
                    "page: a test submission has no status");
            }
        }
        test::check(shown, "page: the live submission shows the answer");
        // A rejection with its reasons, and an ID the MPC does not know.
        db.execute("UPDATE submission_status SET asked_at = asked_at -"
            " INTERVAL 2 MINUTE");
        log.json_answer = "{\"accepted\": false, \"pipeline_entry_time\":"
            " null, \"fault_events\": [{\"message\": \"ingest failed\","
            " \"phase\": 2, \"failure_code\": 7}]}";
        got = post(ask, "{}");
        test::check(got && Json::parse(got->body).at("accepted") == false,
            "status: a rejection is told as one");
        test::check(db.one("SELECT faults FROM submission_status ORDER BY"
            " id DESC LIMIT 1")->find("ingest failed") != std::string::npos,
            "status: with the MPC's reasons kept");
        db.execute("UPDATE submission_status SET asked_at = asked_at -"
            " INTERVAL 2 MINUTE");
        log.json_status = 404;
        log.json_answer = "not found";
        got = post(ask, "{}");
        test::check(got && got->status == 200 &&
            Json::parse(got->body).at("known") == false,
            "status: an ID the MPC does not know is told as unknown");
        // Only live submissions can be asked about.
        const std::string test_submission = *db.one("SELECT id FROM"
            " submission WHERE endpoint = 'test' LIMIT 1");
        got = post("/api/submissions/" + test_submission + "/status", "{}");
        test::check(refused(got, 409, "only a submission to the live"),
            "status: a test submission cannot be asked about");
        got = post("/api/submissions/999999/status", "{}");
        test::check(got && got->status == 404,
            "status: unknown submission, 404");
    });

    // A rehearsal half made: the test address a stand-in, the live and
    // status addresses the MPC's own. Live sending and status asking are
    // refused; nothing leaves.
    db.execute("DELETE FROM submission");
    db.execute("DELETE FROM approval");
    Send_context half = sending;
    half.test_root = "http://stand-in.invalid";
    const std::size_t before = log.urls.size();
    const std::size_t asked_before = log.json_urls.size();
    serve_with(half, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        const auto post = [&](const std::string &path,
            const std::string &body) {
            return client.Post(path, signed_in, body, "application/json");
        };
        post(base + "/approve", test_purpose);
        post(base + "/submit", test_endpoint);
        auto got = post(base + "/approve", live_purpose);
        test::check(got && got->status == 200,
            "half rehearsal: the live approval is a record and is given");
        test::check_eq(*db.one("SELECT url FROM approval WHERE purpose ="
            " 'live' ORDER BY id DESC LIMIT 1"),
            std::string("https://minorplanetcenter.net/submit_psv"),
            "half rehearsal: and names the address a live sending would "
            "go to, the MPC's");
        got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "stand-in"),
            "half rehearsal: live sending is refused");
        test::check(log.urls.size() == before + 1 && log.urls.back() ==
            "http://stand-in.invalid/submit_psv_test",
            "half rehearsal: only the test stand-in was reached");
    });
    // A whole rehearsal: every address a stand-in, and the live sending
    // goes to the stand-in.
    Send_context whole = half;
    whole.live_root = "http://stand-in.invalid";
    whole.status_url = "http://stand-in.invalid/status";
    serve_with(whole, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        const auto post = [&](const std::string &path,
            const std::string &body) {
            return client.Post(path, signed_in, body, "application/json");
        };
        // The live approval above was given for the MPC's own address
        // and does not serve for the stand-in's.
        auto got = post(base + "/submit", live_endpoint);
        test::check(refused(got, 409, "has not been approved"),
            "whole rehearsal: an approval for another address does not "
            "serve");
        got = post(base + "/approve", live_purpose);
        test::check(got && got->status == 200,
            "whole rehearsal: approved for the stand-in's live address");
        got = post(base + "/submit", live_endpoint);
        test::check(got && got->status == 200 && log.urls.back() ==
            "http://stand-in.invalid/submit_psv",
            "whole rehearsal: the live sending goes to the stand-in");
        const std::string sent = *db.one("SELECT id FROM submission WHERE"
            " endpoint = 'live' ORDER BY id DESC LIMIT 1");
        log.json_status = 200;
        log.json_answer = "{\"accepted\": true, \"fault_events\": []}";
        got = post("/api/submissions/" + sent + "/status", "{}");
        test::check(got && got->status == 200 && log.json_urls.back() ==
            "GET http://stand-in.invalid/status",
            "whole rehearsal: the status is asked of the stand-in");
    });
    // With the status address alone left as the MPC's, asking is refused.
    Send_context no_status = whole;
    no_status.status_url.clear();
    db.execute("DELETE FROM submission_status");
    serve_with(no_status, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        const std::string sent = *db.one("SELECT id FROM submission WHERE"
            " endpoint = 'live' ORDER BY id DESC LIMIT 1");
        const std::size_t asked = log.json_urls.size();
        const auto got = client.Post("/api/submissions/" + sent + "/status",
            signed_in, "{}", "application/json");
        test::check(refused(got, 409, "stand-in"),
            "half rehearsal: status asking is refused");
        test::check_eq(log.json_urls.size(), asked, "and nothing was asked");
    });
    test::check(log.json_urls.size() == asked_before + 1,
        "in all, 1 status request went to a stand-in");

    std::remove(known_path.c_str());
    std::filesystem::remove_all(folder, ec);
    db.execute("DELETE FROM report");
    db.execute("DELETE FROM frame_set");
    db.execute("DELETE FROM user");
    db.execute("DELETE FROM setting");
}

// The data page, with invented files standing for the servers' and no
// network but the loopback address: what is on disk is listed, sizes and
// fetching need a session, a fetch installs the files and is in the audit
// trail, a second fetch is refused while one runs, and a server that
// stops ends a fetch that is running. The settings list the services the
// server was told of.
void
test_data_page(Database &db, const Db_config &config,
    const std::string &work)
{
    db.execute("DELETE FROM user");
    db.execute("DELETE FROM audit");
    add_user(db, "ada", "the first password", 1000);
    // A file:// address needs the whole path.
    const std::string root = std::filesystem::absolute(work).string();
    const std::string dir = root + "/api_test_data";
    const std::string source = root + "/api_test_data_source";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::remove_all(source, ec);
    std::filesystem::create_directories(source);
    const std::string table =
        " 1972 JAN  1 =JD 2441317.5  TAI-UTC=  10.0       S + (MJD - 41317.)"
        " X 0.0      S\n"
        " 2015 JUL  1 =JD 2457204.5  TAI-UTC=  36.0       S + (MJD - 41317.)"
        " X 0.0      S\n"
        " 2017 JAN  1 =JD 2457754.5  TAI-UTC=  37.0       S + (MJD - 41317.)"
        " X 0.0      S\n";
    const std::string bulletin =
        "                          INFORMATION ON UTC - TAI\n\n"
        " NO leap second will be introduced at the end of December 2026.\n"
        " The difference between Coordinated Universal Time UTC and the\n"
        " International Atomic Time TAI is :\n";
    {
        std::ofstream(source + "/tai-utc.dat") << table;
        std::ofstream(source + "/bulletinC.txt") << bulletin;
    }

    // Whether a contact address would be sent is told, and the address
    // is not: for JPL's server with one set, and not otherwise. Nothing
    // is asked of any server here.
    {
        Fetch_options with_contact;
        with_contact.jpl_contact = "invented-address@example.invalid";
        const std::string jpl = "https://ssd.jpl.nasa.gov/ftp/x.bsp";
        const std::string to_jpl = data_size_entry_json("x.bsp", jpl,
            1234, "", with_contact);
        test::check(Json::parse(to_jpl).at("contact_sent") == true &&
            Json::parse(to_jpl).at("size") == 1234 &&
            to_jpl.find("invented-address") == std::string::npos,
            "data size: a contact address for JPL is told of, not shown");
        test::check(Json::parse(data_size_entry_json("x.bsp", jpl, -1,
            "no answer", Fetch_options())).at("contact_sent") == false,
            "data size: none set, none sent");
        test::check(Json::parse(data_size_entry_json("x.dat",
            "https://example.org/x.dat", 5, "", with_contact))
            .at("contact_sent") == false,
            "data size: and none to another server");
    }

    // A stand-in for a slow server, on the loopback address: it states
    // the table's size at once and gives the table only when let.
    std::atomic<bool> let{false};
    httplib::Server slow;
    slow.Get("/tai-utc.dat", [&](const httplib::Request &request,
        httplib::Response &response) {
        for (int i = 0; request.method == "GET" && !let && i < 3000; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        response.set_content(table, "text/plain");
    });
    const int slow_port = slow.bind_to_any_port("127.0.0.1");
    std::thread slow_serving([&slow] {
        slow.listen_after_bind();
    });

    Data_context data;
    data.dir = dir;
    data.options.sources = {
        {"tai-utc.dat", "file://" + source + "/tai-utc.dat"},
        {"bulletinC.txt", "file://" + source + "/bulletinC.txt"}};
    data.services = {{"catalog.online", "An invented service", "off",
        "the observatory file"}};

    const httplib::Headers mark = {{"X-Objectica-Request", "1"}};
    // Runs `body` against a server given `context`, or no data at all
    // when `with_data` is false, signed in as ada.
    const auto serve_with = [&](const Data_context &context, bool with_data,
        const std::function<void(httplib::Client &,
        const httplib::Headers &)> &body) {
        Review_server server([config] {
            return std::make_unique<Database>(config);
        }, "objectica test");
        if (with_data) {
            server.set_data(context);
        }
        const int port = server.bind("127.0.0.1", 0);
        std::thread serving([&server] {
            server.serve();
        });
        httplib::Client client("127.0.0.1", port);
        for (int i = 0; i < 200 && !client.Get("/api/health"); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        auto got = client.Post("/api/login", mark,
            "{\"user\":\"ada\",\"password\":\"the first password\"}",
            "application/json");
        const std::string set_cookie =
            got ? got->get_header_value("Set-Cookie") : "";
        const httplib::Headers signed_in = {{"X-Objectica-Request", "1"},
            {"Cookie", set_cookie.substr(0, set_cookie.find(';'))}};
        body(client, signed_in);
        server.stop();
        serving.join();
    };
    // The files of the set named in a data answer.
    const auto files_of = [](const Json &answer, const std::string &id) {
        for (const Json &set : answer.at("sets")) {
            if (set.at("id") == id) {
                return set.at("files");
            }
        }
        return Json(Json::array());
    };
    // Asks until no fetch is running, for 10 seconds at most.
    const auto when_done = [](httplib::Client &client) {
        Json answer;
        for (int i = 0; i < 1000; ++i) {
            const auto got = client.Get("/api/data");
            answer = got ? Json::parse(got->body) : Json();
            if (!answer.is_object() || answer.at("fetch").is_null() ||
                answer.at("fetch").at("running") == false) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return answer;
    };

    serve_with(data, false, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        auto got = client.Get("/api/data");
        test::check(got && got->status == 503,
            "data: 503 from a server not given the data folder");
        got = client.Post("/api/data/leap/fetch", signed_in, "{}",
            "application/json");
        test::check(got && got->status == 503, "data: and for a fetch");
        got = client.Get("/api/settings");
        test::check(got && Json::parse(got->body).at("services").empty(),
            "settings: and no services are listed");
    });

    serve_with(data, true, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        const auto post = [&](const std::string &path) {
            return client.Post(path, signed_in, "{}", "application/json");
        };
        auto got = client.Get("/api/settings");
        const Json services = Json::parse(got->body).at("services");
        test::check(services.size() == 1 &&
            services[0].at("name") == "catalog.online" &&
            services[0].at("state") == "off" &&
            services[0].at("where") == "the observatory file",
            "settings: the services the server was told of");

        got = client.Get("/api/data");
        test::check(got && got->status == 200, "data: 200");
        Json answer = Json::parse(got->body);
        test::check(answer.at("dir") == dir &&
            answer.at("sets").size() == data_sets().size() &&
            answer.at("fetch").is_null(),
            "data: the folder, every set, and no fetch yet");
        Json files = files_of(answer, "leap");
        test::check(files.size() == 2 &&
            files[0].at("name") == "tai-utc.dat" &&
            files[0].at("state") == "missing" &&
            files[0].at("size").is_null() &&
            files[1].at("state") == "missing",
            "data: the leap set's 2 files, neither installed");

        // Who may ask for sizes or a fetch.
        for (const char *what : {"size", "fetch"}) {
            const std::string path = std::string("/api/data/leap/") + what;
            got = client.Post(path, mark, "{}", "application/json");
            test::check(got && got->status == 401,
                std::string("data ") + what + ": not signed in, 401");
            got = client.Post(path, httplib::Headers{{"Cookie",
                signed_in.find("Cookie")->second}}, "{}",
                "application/json");
            test::check(got && got->status == 403,
                std::string("data ") + what + ": without the mark, 403");
            got = post(std::string("/api/data/weather/") + what);
            test::check(got && got->status == 404,
                std::string("data ") + what + ": no such set, 404");
        }
        got = post("/api/data/leap/remove");
        test::check(got && got->status == 404, "data: no other action");
        test::check(!std::filesystem::exists(dir + "/tai-utc.dat") &&
            *db.one("SELECT COUNT(*) FROM audit WHERE action LIKE"
            " 'data%'") == "0",
            "data: nothing fetched or recorded by the refused requests");

        // The sizes, asked before anything is fetched.
        got = post("/api/data/leap/size");
        test::check(got && got->status == 200, "data size: 200");
        const Json sizes = Json::parse(got->body);
        test::check(sizes.at("set") == "leap" &&
            sizes.at("files").size() == 2 &&
            sizes.at("files")[0].at("size") ==
            static_cast<long long>(table.size()) &&
            sizes.at("files")[1].at("size") ==
            static_cast<long long>(bulletin.size()) &&
            sizes.at("files")[0].at("contact_sent") == false &&
            sizes.at("files")[0].at("url") ==
            "file://" + source + "/tai-utc.dat",
            "data size: each file's size and where it comes from: " +
            sizes.dump());
        test::check(!std::filesystem::exists(dir + "/tai-utc.dat"),
            "data size: and nothing was fetched");

        // A fetch installs both files and is on record.
        got = post("/api/data/leap/fetch");
        test::check(got && got->status == 200 &&
            Json::parse(got->body).at("started") == true,
            "data fetch: started");
        answer = when_done(client);
        const Json fetch = answer.at("fetch");
        test::check(fetch.at("running") == false &&
            fetch.at("set") == "leap" && fetch.at("by") == "ada" &&
            fetch.at("results").size() == 2 &&
            fetch.at("results")[0].at("ok") == true &&
            fetch.at("results")[0].at("already") == false &&
            fetch.at("results")[1].at("ok") == true,
            "data fetch: both files installed, told by whom: " +
            fetch.dump());
        files = files_of(answer, "leap");
        test::check(files[0].at("state") == "installed" &&
            files[0].at("size") == static_cast<long long>(table.size()) &&
            files[0].at("fetched").is_string() &&
            files[1].at("state") == "installed",
            "data: and listed as installed, with size and date");
        {
            std::ifstream in(dir + "/tai-utc.dat");
            const std::string have((std::istreambuf_iterator<char>(in)),
                std::istreambuf_iterator<char>());
            test::check_eq(have, table, "data fetch: the file's bytes");
        }
        // The outcome is recorded by the fetch's own thread, just after
        // it stops being told as running.
        std::string recorded;
        for (int i = 0; i < 300 && recorded != "1"; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            recorded = *db.one("SELECT COUNT(*) FROM audit WHERE action ="
                " 'data fetched' AND who = 'ada' AND record ="
                " 'leap'");
        }
        test::check(recorded == "1" && *db.one("SELECT COUNT(*) FROM audit"
            " WHERE action = 'data fetch started' AND who = 'ada'")
            == "1", "data fetch: its start and its end are in the audit "
            "trail");

        // Fetched again: this set changes at its source, so a new copy
        // is brought, and the results are those of the new fetch alone.
        post("/api/data/leap/fetch");
        answer = when_done(client);
        test::check(answer.at("fetch").at("results").size() == 2 &&
            answer.at("fetch").at("results")[0].at("ok") == true &&
            files_of(answer, "leap")[0].at("state") == "installed",
            "data fetch: again, a new copy and only this fetch's results");
    });

    // A fetch that fails says so and is recorded as failed.
    Data_context broken = data;
    broken.dir = dir + "_broken";
    std::filesystem::remove_all(broken.dir, ec);
    broken.options.sources[0].second = "file://" + source + "/absent.dat";
    serve_with(broken, true, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        client.Post("/api/data/leap/fetch", signed_in, "{}",
            "application/json");
        const Json fetch = when_done(client).at("fetch");
        test::check(fetch.at("results").size() == 2 &&
            fetch.at("results")[0].at("ok") == false &&
            fetch.at("results")[0].at("detail").get<std::string>().size()
            > 0 && fetch.at("results")[1].at("ok") == true,
            "data fetch: a file that fails is told, the next still "
            "fetched");
        std::string recorded;
        for (int i = 0; i < 300 && recorded != "1"; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            recorded = *db.one("SELECT COUNT(*) FROM audit WHERE action ="
                " 'data fetch failed'");
        }
        test::check_eq(recorded, std::string("1"),
            "data fetch: and recorded as failed");
    });

    // While a fetch runs another is refused, and the server stopping
    // ends the one that runs instead of waiting for it.
    Data_context held = data;
    held.dir = dir + "_held";
    std::filesystem::remove_all(held.dir, ec);
    held.options.sources[0].second = "http://127.0.0.1:" +
        std::to_string(slow_port) + "/tai-utc.dat";
    const auto before = std::chrono::steady_clock::now();
    serve_with(held, true, [&](httplib::Client &client,
        const httplib::Headers &signed_in) {
        auto got = client.Post("/api/data/leap/fetch", signed_in, "{}",
            "application/json");
        test::check(got && got->status == 200, "data fetch: a slow one "
            "started");
        got = client.Get("/api/data");
        const Json fetch = Json::parse(got->body).at("fetch");
        test::check(fetch.at("running") == true &&
            fetch.at("results").empty(), "data: told as running");
        got = client.Post("/api/data/earth/fetch", signed_in, "{}",
            "application/json");
        test::check(got && got->status == 409 &&
            Json::parse(got->body).at("error").get<std::string>().find(
            "another fetch") != std::string::npos,
            "data fetch: a second is refused while the first runs");
    });
    const double took = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - before).count();
    test::check(took < 20.0, "data fetch: a stopping server ends a fetch "
        "that is running");
    test::check(!std::filesystem::exists(held.dir + "/tai-utc.dat"),
        "data fetch: and the file it was fetching is not installed");
    let = true;
    slow.stop();
    slow_serving.join();
    db.execute("DELETE FROM user");
    db.execute("DELETE FROM audit");
}

// The review pages are given out as files of 1 folder and nothing outside
// it: the index at "/", each file with its kind, a policy header that
// lets a page load only from this server, 404 for what is not there and
// for a path that climbs out of the folder; and a folder with no index is
// refused. `web` is the repository's own pages, which must be servable.
void
test_pages(const std::string &work, const std::string &web)
{
    const std::string folder = work + "/api_test_pages";
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    std::filesystem::create_directories(folder + "/sub");
    {
        std::ofstream(folder + "/index.html") << "<!doctype html><p>index";
        std::ofstream(folder + "/app.js") << "'use strict';";
        std::ofstream(folder + "/app.css") << "body{}";
        std::ofstream(folder + "/sub/note.txt") << "inside";
        std::ofstream(work + "/api_test_outside.txt") << "outside";
    }
    Review_server refused([]() -> std::unique_ptr<Database> {
        return nullptr;
    }, "x");
    bool threw = false;
    try {
        refused.set_pages(folder + "/sub");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "pages: a folder with no index.html is refused");

    Review_server server([]() -> std::unique_ptr<Database> {
        throw Db_error("database: invented failure");
    }, "objectica test");
    server.set_pages(folder);
    const int port = server.bind("127.0.0.1", 0);
    std::thread serving([&server] {
        server.serve();
    });
    httplib::Client client("127.0.0.1", port);
    for (int i = 0; i < 200 && !client.Get("/api/health"); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    auto got = client.Get("/");
    test::check(got && got->status == 200 &&
        got->body == "<!doctype html><p>index", "pages: the index at /");
    if (got) {
        test::check(got->get_header_value("Content-Type").rfind("text/html",
            0) == 0, "pages: the index is HTML");
        const std::string policy =
            got->get_header_value("Content-Security-Policy");
        test::check(policy.find("default-src 'none'") != std::string::npos &&
            policy.find("script-src 'self'") != std::string::npos &&
            policy.find("frame-ancestors 'none'") != std::string::npos,
            "pages: a policy that loads from this server only");
        test::check(policy.find("unsafe-inline") == std::string::npos &&
            policy.find("unsafe-eval") == std::string::npos,
            "pages: no script written into a page may run");
        test::check_eq(got->get_header_value("X-Content-Type-Options"),
            std::string("nosniff"), "pages: nosniff");
    }
    got = client.Get("/app.js");
    test::check(got && got->status == 200 &&
        got->get_header_value("Content-Type").find("javascript") !=
        std::string::npos, "pages: the script, as a script");
    got = client.Get("/app.css");
    test::check(got && got->status == 200 &&
        got->get_header_value("Content-Type").rfind("text/css", 0) == 0,
        "pages: the style sheet, as one");
    got = client.Get("/sub/note.txt");
    test::check(got && got->status == 200 && got->body == "inside",
        "pages: a file in a folder inside");
    for (const char *path : {"/no_such_page.html", "/../api_test_outside.txt",
        "/sub/../../api_test_outside.txt", "/%2e%2e/api_test_outside.txt",
        "/..%2fapi_test_outside.txt"}) {
        got = client.Get(path);
        test::check(got && got->status != 200 &&
            got->body.find("outside") == std::string::npos,
            std::string("pages: nothing outside the folder for ") + path);
    }
    // The JSON paths still answer beside the pages, and a wrong Host is
    // refused for a page as for anything else.
    got = client.Get("/api/health");
    test::check(got && got->status == 200, "pages: the JSON paths remain");
    got = client.Get("/", httplib::Headers{{"Host", "evil.example"}});
    test::check(got && got->status == 403, "pages: a wrong Host is refused");
    server.stop();
    serving.join();
    std::filesystem::remove_all(folder, ec);
    std::remove((work + "/api_test_outside.txt").c_str());

    // The repository's own pages: a folder the server accepts, holding
    // the 3 files the index names, with no script or style written in.
    if (web.empty()) {
        return;
    }
    Review_server own([]() -> std::unique_ptr<Database> {
        return nullptr;
    }, "x");
    own.set_pages(web);
    std::stringstream index;
    index << std::ifstream(web + "/index.html").rdbuf();
    const std::string html = index.str();
    test::check(html.find("src=\"app.js\"") != std::string::npos &&
        html.find("href=\"app.css\"") != std::string::npos,
        "own pages: the index names its script and style sheet");
    test::check(std::filesystem::is_regular_file(web + "/app.js") &&
        std::filesystem::is_regular_file(web + "/app.css"),
        "own pages: both are there");
    test::check(html.find("<style") == std::string::npos &&
        html.find("style=") == std::string::npos &&
        html.find("onclick") == std::string::npos &&
        html.find("javascript:") == std::string::npos,
        "own pages: nothing written into the page that the policy forbids");
    std::stringstream script;
    script << std::ifstream(web + "/app.js").rdbuf();
    test::check(script.str().find("innerHTML") == std::string::npos &&
        script.str().find("eval(") == std::string::npos,
        "own pages: the script puts data on the page as text only");
}

}  // namespace

// Runs the tests of who may ask and of a server with no database always,
// and the tests of real answers when OBJ_TEST_DB names a database whose
// name ends in "_test". The arguments are a folder to write small files
// in, the dialect table, which the mosaic test needs, the folder of the
// repository's own pages, and the MPC's lists of valid values, which the
// report test needs.
int
main(int argc, char **argv)
{
    const std::string work = argc > 1 ? argv[1] : ".";
    const std::string dialects_path = argc > 2 ? argv[2] : "";
    const std::string web = argc > 3 ? argv[3] : "";
    test_who_may_ask();
    test_lan_rules();
#ifdef OBJ_WITH_TLS
    test_certificate(work);
#endif
    test_without_database();
    test_picture_requests(work);
    test_pages(work, web);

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
        test_pictures(db, config, work, dialects_path);
        test_login_and_review(db, config);
        if (argc > 4) {
            test_reports(db, config, work, argv[4]);
            test_approve_and_send(db, config, work, argv[4]);
            test_live_sending(db, config, work, argv[4]);
        }
        test_data_page(db, config, work);
#ifdef OBJ_WITH_TLS
        test_lan_access(db, config, work, web);
#endif
        empty_database(db);
    } catch (const std::exception &e) {
        test::check(false, std::string("unexpected: ") + e.what());
    }
    return test::test_result();
}
