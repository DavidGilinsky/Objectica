// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/review_server.cpp
// Purpose:       The server the review pages talk to: routes, the checks
//                on who is asking, and JSON answers.
// Created:       2026-12-14
// Last Modified: 2026-12-18
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "review_server.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>

#include "accounts.hpp"
#include "api_queries.hpp"
#include "frame_pictures.hpp"
#include "review_store.hpp"
#include "settings.hpp"
#ifdef OBJ_WITH_TLS
#include "tls.hpp"
#endif
#include "httplib.h"
#include "json.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// {"error": "<text>"} as JSON text.
std::string
error_json(const std::string &text)
{
    Json out;
    out["error"] = text;
    return out.dump();
}

// The id at the end of a path, or -1 when it is not a whole number that
// fits (the route's pattern already allows digits only).
long long
id_of(const std::string &digits)
{
    if (digits.empty() || digits.size() > 18) {
        return -1;
    }
    return std::strtoll(digits.c_str(), nullptr, 10);
}

// Text as a number, or nothing when it is not all a finite number.
std::optional<double>
number_of(const std::string &text)
{
    if (text.empty()) {
        return std::nullopt;
    }
    char *rest = nullptr;
    const double value = std::strtod(text.c_str(), &rest);
    if (*rest != '\0' || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

// Reads a picture request from a path's id and its query. Returns the
// fault as text when a value is missing or is not a number, else nothing.
std::string
read_picture_request(const httplib::Request &request, Picture_request &out)
{
    out.frame_id = id_of(request.matches[1]);
    const std::optional<double> ra = number_of(request.get_param_value("ra"));
    const std::optional<double> dec =
        number_of(request.get_param_value("dec"));
    if (!ra || !dec) {
        return "ra and dec, in degrees, must be given";
    }
    out.ra_deg = *ra;
    out.dec_deg = *dec;
    if (request.has_param("size")) {
        const std::optional<double> size =
            number_of(request.get_param_value("size"));
        if (!size || *size != std::floor(*size) || std::fabs(*size) > 1e6) {
            return "size is a whole number of pixels";
        }
        out.size = static_cast<int>(*size);
    }
    if (request.has_param("stretch")) {
        const std::optional<double> stretch =
            number_of(request.get_param_value("stretch"));
        if (!stretch) {
            return "stretch is a number";
        }
        out.stretch = *stretch;
    }
    return picture_request_fault(out);
}

// The whole of a file, or nothing when it cannot be read.
std::optional<std::string>
file_bytes(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::stringstream bytes;
    bytes << in.rdbuf();
    return bytes.str();
}

// Writes a file by way of a temporary name and a rename, so that a reader
// never sees half of it. A failure is not an error: the picture is made
// again next time.
void
keep_file(const std::string &path, const std::string &bytes)
{
    const std::string temporary = path + ".part";
    {
        std::ofstream out(temporary, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            return;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
}

const char *const k_cookie = "objectica_session";

// What the Host header (and a POST's Origin) may name: the server's port,
// whether it speaks HTTPS, and the names beyond the loopback ones that
// reach it from the LAN.
struct Host_rule {
    int port = 0;
    bool tls = false;
    std::vector<std::string> names;
};

// The session token a request's Cookie header carries, or empty.
std::string
cookie_token(const httplib::Request &request)
{
    const std::string cookies = request.get_header_value("Cookie");
    const std::string name = std::string(k_cookie) + "=";
    std::size_t at = 0;
    while (at < cookies.size()) {
        while (at < cookies.size() &&
            (cookies[at] == ' ' || cookies[at] == ';')) {
            ++at;
        }
        std::size_t end = cookies.find(';', at);
        if (end == std::string::npos) {
            end = cookies.size();
        }
        if (cookies.compare(at, name.size(), name) == 0) {
            return cookies.substr(at + name.size(), end - at - name.size());
        }
        at = end;
    }
    return std::string();
}

// Answers a failure as JSON with a status.
void
refuse(httplib::Response &response, int status, const std::string &why)
{
    response.status = status;
    response.set_content(error_json(why), "application/json");
}

// Whether a POST may be acted on at all: it carries the header a page of
// another site cannot add, its Origin, if any, is this server's own, and
// its body is declared as JSON. Answers 403 or 415 and returns false
// otherwise.
bool
post_allowed(const httplib::Request &request, httplib::Response &response,
    const Host_rule &hosts)
{
    if (!request.has_header("X-Objectica-Request")) {
        refuse(response, 403, "a request that changes something must "
            "carry the X-Objectica-Request header");
        return false;
    }
    const std::string origin = request.get_header_value("Origin");
    if (!origin.empty()) {
        const std::string scheme = hosts.tls ? "https://" : "http://";
        if (origin.rfind(scheme, 0) != 0 ||
            !host_allowed(origin.substr(scheme.size()), hosts.port,
                hosts.names)) {
            refuse(response, 403, "a request that changes something must "
                "come from this server's own pages");
            return false;
        }
    }
    if (request.get_header_value("Content-Type").rfind("application/json",
            0) != 0) {
        refuse(response, 415, "the body must be JSON");
        return false;
    }
    return true;
}

// The body as a JSON object, or nothing when it is not one.
std::optional<Json>
body_object(const httplib::Request &request)
{
    const Json body = Json::parse(request.body, nullptr, false);
    if (!body.is_object()) {
        return std::nullopt;
    }
    return body;
}

// A string member of a JSON object, or empty when it is absent or not a
// string.
std::string
text_member(const Json &object, const char *name)
{
    const auto at = object.find(name);
    return at != object.end() && at->is_string() ?
        at->get<std::string>() : std::string();
}

}  // namespace

// Loopback names and addresses only.
bool
is_loopback_address(const std::string &address)
{
    return address == "localhost" || address == "::1" ||
        (address.rfind("127.", 0) == 0 &&
        address.find_first_not_of("0123456789.") == std::string::npos);
}

// The Host header must be this machine's loopback name, with the server's
// port when it gives one.
bool
host_allowed(const std::string &host_header, int port)
{
    return host_allowed(host_header, port, {});
}

// A loopback name or 1 of `names`, an IPv6 address in brackets, with the
// server's port when the header gives one.
bool
host_allowed(const std::string &host_header, int port,
    const std::vector<std::string> &names)
{
    const std::string with_port = ":" + std::to_string(port);
    std::vector<std::string> all = {"localhost", "127.0.0.1", "[::1]"};
    for (const std::string &name : names) {
        all.push_back(name.find(':') != std::string::npos ?
            "[" + name + "]" : name);
    }
    for (const std::string &name : all) {
        if (host_header == name || host_header == name + with_port) {
            return true;
        }
    }
    return false;
}

// 127.0.0.0/8 and ::1, also as IPv4 written inside IPv6.
bool
is_loopback_client(const std::string &remote_addr)
{
    std::string address = remote_addr;
    const std::string mapped = "::ffff:";
    if (address.rfind(mapped, 0) == 0) {
        address = address.substr(mapped.size());
    }
    return address == "::1" || (address.rfind("127.", 0) == 0 &&
        address.find_first_not_of("0123456789.") == std::string::npos);
}

// The page itself and signing in; nothing that tells what is on record.
bool
open_without_login(const std::string &path)
{
    for (const char *open : {"/", "/index.html", "/app.css", "/app.js",
            "/favicon.ico", "/api/session", "/api/login"}) {
        if (path == open) {
            return true;
        }
    }
    return false;
}

struct Review_server::Impl {
    std::function<std::unique_ptr<Database>()> open;
    std::string program;
    // Made by bind(): a plain server, or with set_tls() 1 that speaks
    // HTTPS.
    std::unique_ptr<httplib::Server> server;
    Host_rule hosts;
    std::string pages;
    std::string tls_cert;
    std::string tls_key;
    bool pictures = false;
    Dialect_table dialects;
    std::string cache_dir;
    bool reports = false;
    Report_context report_context;
    bool sending = false;
    Send_context send_context;
    bool data = false;
    Data_context data_context;
    // Last, so that a running fetch is ended before anything it uses.
    Data_fetcher fetcher;
};

// Keeps how to reach the database; nothing listens until bind() and
// serve().
Review_server::Review_server(std::function<std::unique_ptr<Database>()> open,
    const std::string &program) : impl_(std::make_unique<Impl>())
{
    impl_->open = std::move(open);
    impl_->program = program;
}

// Sets every route on the server bind() made.
void
Review_server::install_routes()
{
    Impl *impl = impl_.get();
    httplib::Server &server = *impl_->server;
    // No request body here is more than a name, a password or a note.
    server.set_payload_max_length(64 * 1024);

    // The library's own default also asks for SO_REUSEPORT, which lets a
    // second program listen on the same port beside this one; a second
    // server must fail to start instead. SO_REUSEADDR alone lets the port
    // be bound again at once after this program ends.
    server.set_socket_options([](socket_t sock) {
        const int yes = 1;
        setsockopt(sock, SOL_SOCKET, SO_REUSEADDR,
            reinterpret_cast<const char *>(&yes), sizeof yes);
    });

    // Before any route: refuse a request that did not ask for this
    // machine's loopback name, and mark every answer as not to be kept or
    // guessed at.
    server.set_pre_routing_handler(
        [impl](const httplib::Request &request, httplib::Response &response) {
            response.set_header("X-Content-Type-Options", "nosniff");
            response.set_header("Cache-Control", "no-store");
            // A page may load only what this server gives it, and runs no
            // script written into it; nothing may put it in a frame.
            response.set_header("Content-Security-Policy",
                "default-src 'none'; script-src 'self'; style-src 'self'; "
                "img-src 'self'; connect-src 'self'; base-uri 'none'; "
                "form-action 'none'; frame-ancestors 'none'");
            response.set_header("Referrer-Policy", "no-referrer");
            if (!host_allowed(request.get_header_value("Host"),
                    impl->hosts.port, impl->hosts.names)) {
                response.status = 403;
                response.set_content(error_json(
                    "this server answers only requests made to this "
                    "machine's own names and addresses"),
                    "application/json");
                return httplib::Server::HandlerResponse::Handled;
            }
            // From another machine, every page but the sign-in needs a
            // session (David's decision of 2026-12-18); from this one,
            // reading needs none (decision 5).
            if (!is_loopback_client(request.remote_addr) &&
                !open_without_login(request.path)) {
                const std::string token = cookie_token(request);
                const std::unique_ptr<Database> db = impl->open();
                if (token.empty() || !session_user(*db, token)) {
                    response.status = 401;
                    response.set_content(error_json(
                        "sign in to read: from another machine every page "
                        "needs a signed-in user"), "application/json");
                    return httplib::Server::HandlerResponse::Handled;
                }
            }
            return httplib::Server::HandlerResponse::Unhandled;
        });
    server.set_error_handler(
        [](const httplib::Request &, httplib::Response &response) {
            if (response.body.empty()) {
                response.set_content(error_json(response.status == 404 ?
                    "there is nothing at this path" : "the request failed"),
                    "application/json");
            }
        });
    // What a handler threw becomes an answer: 503 when the database is
    // the trouble, 500 otherwise. A Db_error never holds the password.
    server.set_exception_handler(
        [](const httplib::Request &, httplib::Response &response,
        std::exception_ptr thrown) {
            try {
                std::rethrow_exception(thrown);
            } catch (const Db_error &e) {
                response.status = 503;
                response.set_content(error_json(e.what()),
                    "application/json");
            } catch (const std::exception &e) {
                response.status = 500;
                response.set_content(error_json(e.what()),
                    "application/json");
            } catch (...) {
                response.status = 500;
                response.set_content(error_json("an unknown failure"),
                    "application/json");
            }
        });

    server.Get("/api/health",
        [impl](const httplib::Request &, httplib::Response &response) {
            Json out;
            out["ok"] = true;
            out["program"] = impl->program;
            response.set_content(out.dump(), "application/json");
        });
    server.Get("/api/nights",
        [impl](const httplib::Request &, httplib::Response &response) {
            const std::unique_ptr<Database> db = impl->open();
            response.set_content(nights_json(*db), "application/json");
        });
    server.Get(R"(/api/nights/(\d+))",
        [impl](const httplib::Request &request, httplib::Response &response) {
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> found =
                night_json(*db, id_of(request.matches[1]));
            if (!found) {
                response.status = 404;
                response.set_content(error_json("no night has that id"),
                    "application/json");
                return;
            }
            response.set_content(*found, "application/json");
        });
    server.Get(R"(/api/tracks/(\d+))",
        [impl](const httplib::Request &request, httplib::Response &response) {
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> found =
                track_json(*db, id_of(request.matches[1]));
            if (!found) {
                response.status = 404;
                response.set_content(error_json("no track has that id"),
                    "application/json");
                return;
            }
            response.set_content(*found, "application/json");
        });

    // Who is signed in.
    server.Get("/api/session",
        [impl](const httplib::Request &request, httplib::Response &response) {
            Json out;
            out["user"] = nullptr;
            const std::string token = cookie_token(request);
            if (!token.empty()) {
                const std::unique_ptr<Database> db = impl->open();
                const std::optional<std::string> user =
                    session_user(*db, token);
                if (user) {
                    out["user"] = *user;
                }
            }
            response.set_content(out.dump(), "application/json");
        });
    // Opens a session. A wrong name and a wrong password are answered
    // alike, and both are written to the audit trail.
    server.Post("/api/login",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            const std::optional<Json> body = body_object(request);
            const std::string name =
                body ? text_member(*body, "user") : std::string();
            const std::string password =
                body ? text_member(*body, "password") : std::string();
            if (name.empty() || password.empty()) {
                refuse(response, 400, "give a user and a password");
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> token =
                log_in(*db, name, password);
            if (!token) {
                audit(*db, name, "login refused", "", "");
                refuse(response, 401, "the name or the password is wrong");
                return;
            }
            audit(*db, name, "login", "", "");
            // HttpOnly: no script reads it. SameSite=Strict: not sent with
            // a request another site started. Secure when the server speaks
            // HTTPS; plain HTTP is served on the loopback address only.
            response.set_header("Set-Cookie", std::string(k_cookie) + "=" +
                *token + "; Path=/; HttpOnly; SameSite=Strict; " +
                (impl->hosts.tls ? "Secure; " : "") +
                "Max-Age=604800");
            Json out;
            out["user"] = name;
            response.set_content(out.dump(), "application/json");
        });
    server.Post("/api/logout",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            const std::string token = cookie_token(request);
            if (!token.empty()) {
                const std::unique_ptr<Database> db = impl->open();
                const std::optional<std::string> user =
                    session_user(*db, token);
                if (log_out(*db, token) && user) {
                    audit(*db, *user, "logout", "", "");
                }
            }
            response.set_header("Set-Cookie", std::string(k_cookie) +
                "=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
            response.set_content("{\"user\":null}", "application/json");
        });
    // Records a decision about a track or a position.
    server.Post("/api/review",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> user =
                session_user(*db, cookie_token(request));
            if (!user) {
                refuse(response, 401, "sign in to record a decision");
                return;
            }
            const std::optional<Json> body = body_object(request);
            if (!body) {
                refuse(response, 400, "the body is not a JSON object");
                return;
            }
            Review_request asked;
            asked.user = *user;
            asked.kind = text_member(*body, "kind");
            asked.decision = text_member(*body, "decision");
            asked.note = text_member(*body, "note");
            const auto id = body->find("id");
            if (id != body->end() && id->is_number_integer()) {
                asked.id = id->get<long long>();
            }
            const std::string fault = review_request_fault(asked);
            if (!fault.empty()) {
                refuse(response, 400, fault);
                return;
            }
            const std::optional<long long> set = record_review(*db, asked);
            if (!set) {
                refuse(response, 404, "no " + asked.kind + " has that id");
                return;
            }
            Json out;
            out["ok"] = true;
            out["night"] = *set;
            response.set_content(out.dump(), "application/json");
        });

    // The reports built, and 1 of them.
    server.Get("/api/reports",
        [impl](const httplib::Request &, httplib::Response &response) {
            const std::unique_ptr<Database> db = impl->open();
            response.set_content(reports_json(*db), "application/json");
        });
    server.Get(R"(/api/reports/(\d+))",
        [impl](const httplib::Request &request, httplib::Response &response) {
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> found =
                report_json(*db, id_of(request.matches[1]),
                Send_roots{impl->send_context.test_root,
                impl->send_context.live_root});
            if (!found) {
                refuse(response, 404, "no report has that id");
                return;
            }
            response.set_content(*found, "application/json");
        });
    // Builds a report from what was accepted.
    server.Post("/api/reports",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            if (!impl->reports) {
                refuse(response, 503,
                    "reports are not set up in this server");
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> user =
                session_user(*db, cookie_token(request));
            if (!user) {
                refuse(response, 401, "sign in to build a report");
                return;
            }
            const std::optional<Json> body = body_object(request);
            if (!body) {
                refuse(response, 400, "the body is not a JSON object");
                return;
            }
            Report_asked asked;
            asked.user = *user;
            const auto application = body->find("application");
            if (application != body->end()) {
                if (!application->is_boolean()) {
                    refuse(response, 400, "application is true or false");
                    return;
                }
                asked.application = application->get<bool>();
            }
            const auto nights = body->find("nights");
            if (nights != body->end()) {
                if (!nights->is_array() || nights->size() > 1000) {
                    refuse(response, 400, "nights is a list of ids");
                    return;
                }
                for (const Json &night : *nights) {
                    if (!night.is_number_integer() ||
                        night.get<long long>() < 1) {
                        refuse(response, 400, "nights is a list of ids");
                        return;
                    }
                    asked.nights.push_back(night.get<long long>());
                }
            }
            try {
                const Report_built built = build_report_from_store(*db,
                    impl->report_context, asked);
                Json out;
                out["id"] = built.id;
                out["valid"] = built.valid;
                out["errors"] = built.errors;
                out["positions"] = built.positions;
                response.set_content(out.dump(), "application/json");
            } catch (const Db_error &) {
                throw;
            } catch (const std::exception &e) {
                // Nothing accepted, a file changed, an observatory file
                // that lacks what a report names: the request was well
                // formed and cannot be met as things stand.
                refuse(response, 409, e.what());
            }
        });

    // A signed-in person's approval to send a report.
    server.Post(R"(/api/reports/(\d+)/approve)",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> user =
                session_user(*db, cookie_token(request));
            if (!user) {
                refuse(response, 401, "sign in to approve a report");
                return;
            }
            const std::optional<Json> body = body_object(request);
            const std::string purpose =
                body ? text_member(*body, "purpose") : std::string();
            if (purpose != "test" && purpose != "live") {
                refuse(response, 400, "purpose is 'test' or 'live'");
                return;
            }
            try {
                const std::optional<long long> approval = approve_report(*db,
                    id_of(request.matches[1]), purpose, *user,
                    impl->program, Send_roots{impl->send_context.test_root,
                    impl->send_context.live_root});
                if (!approval) {
                    refuse(response, 404, "no report has that id");
                    return;
                }
                Json out;
                out["approval"] = *approval;
                response.set_content(out.dump(), "application/json");
            } catch (const Send_refused &e) {
                refuse(response, 409, e.what());
            }
        });
    // Sends an approved report and says what came back.
    server.Post(R"(/api/reports/(\d+)/submit)",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            if (!impl->sending) {
                refuse(response, 503, "sending is not set up in this "
                    "server");
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> user =
                session_user(*db, cookie_token(request));
            if (!user) {
                refuse(response, 401, "sign in to send a report");
                return;
            }
            const std::optional<Json> body = body_object(request);
            const std::string endpoint =
                body ? text_member(*body, "endpoint") : std::string();
            if (endpoint != "test" && endpoint != "live") {
                refuse(response, 400, "endpoint is 'test' or 'live'");
                return;
            }
            try {
                const std::optional<Sent_report> sent = send_report(*db,
                    impl->send_context, id_of(request.matches[1]), endpoint,
                    *user);
                if (!sent) {
                    refuse(response, 404, "no report has that id");
                    return;
                }
                Json out;
                out["submission"] = sent->submission_id;
                out["received"] = sent->received;
                out["status"] = sent->status;
                out["answer"] = sent->answer;
                out["mpc_id"] = sent->mpc_id.empty() ? Json(nullptr) :
                    Json(sent->mpc_id);
                out["error"] = sent->error;
                response.set_content(out.dump(), "application/json");
            } catch (const Send_refused &e) {
                refuse(response, 409, e.what());
            }
        });

    // The settings: each name, whether it is on, and who changed it last.
    server.Get("/api/settings",
        [impl](const httplib::Request &, httplib::Response &response) {
            const std::unique_ptr<Database> db = impl->open();
            Json list = Json::array();
            for (const std::string &name : setting_names()) {
                const std::string changed = setting_changed(*db, name);
                list.push_back({{"name", name},
                    {"on", setting_on(*db, name)},
                    {"changed", changed.empty() ? Json(nullptr) :
                    Json(changed)}});
            }
            Json services = Json::array();
            for (const Service_fact &fact : impl->data_context.services) {
                services.push_back({{"name", fact.name},
                    {"title", fact.title}, {"state", fact.state},
                    {"where", fact.where}});
            }
            Json out;
            out["settings"] = std::move(list);
            out["services"] = std::move(services);
            response.set_content(out.dump(), "application/json");
        });
    server.Post("/api/settings",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> user =
                session_user(*db, cookie_token(request));
            if (!user) {
                refuse(response, 401, "sign in to change a setting");
                return;
            }
            const std::optional<Json> body = body_object(request);
            const std::string name =
                body ? text_member(*body, "name") : std::string();
            if (!body || !body->contains("on") ||
                !(*body)["on"].is_boolean()) {
                refuse(response, 400, "give a name and on: true or false");
                return;
            }
            const bool on = (*body)["on"].get<bool>();
            try {
                set_setting(*db, name, on, *user);
            } catch (const std::invalid_argument &e) {
                refuse(response, 400, e.what());
                return;
            }
            Json out;
            out["name"] = name;
            out["on"] = setting_on(*db, name);
            response.set_content(out.dump(), "application/json");
        });
    // The outside data sets, what is on disk of each, and how the last
    // fetch stands. Reads the data folder only.
    server.Get("/api/data",
        [impl](const httplib::Request &, httplib::Response &response) {
            if (!impl->data) {
                refuse(response, 503, "the data page is not set up in "
                    "this server");
                return;
            }
            Json out = Json::parse(data_json(impl->data_context));
            out["fetch"] = Json::parse(impl->fetcher.state_json());
            response.set_content(out.dump(), "application/json");
        });
    // What a fetch of 1 set would bring ("size", which asks the servers)
    // and the fetch itself ("fetch"), each for a signed-in person.
    server.Post(R"(/api/data/([a-z]{1,20})/(size|fetch))",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            if (!impl->data) {
                refuse(response, 503, "the data page is not set up in "
                    "this server");
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> user =
                session_user(*db, cookie_token(request));
            if (!user) {
                refuse(response, 401, "sign in to fetch data");
                return;
            }
            const Data_set *set = find_data_set(request.matches[1]);
            if (set == nullptr) {
                refuse(response, 404, "no data set has that name");
                return;
            }
            if (request.matches[2] == "size") {
                response.set_content(
                    data_sizes_json(impl->data_context, *set),
                    "application/json");
                return;
            }
            const std::string who = *user;
            const bool begun = impl->fetcher.start(impl->data_context,
                *set, who, [impl, who](const std::string &id, bool ok,
                const std::string &told) {
                    const std::unique_ptr<Database> record = impl->open();
                    audit(*record, who, ok ? "data fetched" :
                        "data fetch failed", id, told);
                });
            if (!begun) {
                refuse(response, 409, "another fetch is running; wait "
                    "for it to end");
                return;
            }
            audit(*db, who, "data fetch started", set->id, "");
            Json out;
            out["set"] = set->id;
            out["started"] = true;
            response.set_content(out.dump(), "application/json");
        });

    // What became of a live submission, asked of the MPC.
    server.Post(R"(/api/submissions/(\d+)/status)",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!post_allowed(request, response, impl->hosts)) {
                return;
            }
            if (!impl->sending) {
                refuse(response, 503, "sending is not set up in this "
                    "server");
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const std::optional<std::string> user =
                session_user(*db, cookie_token(request));
            if (!user) {
                refuse(response, 401, "sign in to ask the MPC");
                return;
            }
            try {
                const std::optional<Status_answer> said =
                    ask_submission_status(*db, impl->send_context,
                    id_of(request.matches[1]), *user);
                if (!said) {
                    refuse(response, 404, "no submission has that id");
                    return;
                }
                Json out;
                out["http_status"] = said->http_status;
                out["known"] = said->known;
                out["accepted"] = said->accepted;
                out["error"] = said->error;
                response.set_content(out.dump(), "application/json");
            } catch (const Send_refused &e) {
                refuse(response, 409, e.what());
            }
        });

    // A picture of a frame around a place. One made before for the same
    // frame, solved table, place, size and stretch is given from the
    // folder of kept pictures.
    server.Get(R"(/api/frames/(\d+)/cutout)",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!impl->pictures) {
                response.status = 503;
                response.set_content(error_json(
                    "pictures are not set up in this server"),
                    "application/json");
                return;
            }
            Picture_request asked;
            const std::string fault = read_picture_request(request, asked);
            if (!fault.empty()) {
                response.status = 400;
                response.set_content(error_json(fault), "application/json");
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            std::string kept;
            if (!impl->cache_dir.empty()) {
                // The table's checksum is part of the name, so a picture
                // cut by an older solution is never given for a newer.
                const Db_value sum = db->one("SELECT table_sha256 FROM"
                    " solution WHERE frame_id = ?",
                    {std::to_string(asked.frame_id)});
                if (sum && sum->size() >= 16) {
                    char name[200];
                    std::snprintf(name, sizeof name,
                        "f%lld_%s_%.7f_%+.7f_%d_%.3f.png", asked.frame_id,
                        sum->substr(0, 16).c_str(), asked.ra_deg,
                        asked.dec_deg, asked.size, asked.stretch);
                    kept = impl->cache_dir + "/" + name;
                    const std::optional<std::string> bytes =
                        file_bytes(kept);
                    if (bytes && !bytes->empty()) {
                        response.set_content(*bytes, "image/png");
                        return;
                    }
                }
            }
            const Picture_answer answer =
                frame_cutout_png(*db, impl->dialects, asked);
            if (answer.status != 200) {
                response.status = answer.status;
                response.set_content(error_json(answer.body),
                    "application/json");
                return;
            }
            if (!kept.empty()) {
                keep_file(kept, answer.body);
            }
            response.set_content(answer.body, "image/png");
        });
    server.Get(R"(/api/frames/(\d+)/overlay)",
        [impl](const httplib::Request &request, httplib::Response &response) {
            if (!impl->pictures) {
                response.status = 503;
                response.set_content(error_json(
                    "pictures are not set up in this server"),
                    "application/json");
                return;
            }
            Picture_request asked;
            const std::string fault = read_picture_request(request, asked);
            if (!fault.empty()) {
                response.status = 400;
                response.set_content(error_json(fault), "application/json");
                return;
            }
            const std::unique_ptr<Database> db = impl->open();
            const Picture_answer answer =
                frame_overlay_json(*db, impl->dialects, asked);
            if (answer.status != 200) {
                response.status = answer.status;
                response.set_content(error_json(answer.body),
                    "application/json");
                return;
            }
            response.set_content(answer.body, "application/json");
        });
}

// Stops the server.
Review_server::~Review_server()
{
    stop();
}

// Turns the frame paths on; makes the folder of kept pictures if it can.
void
Review_server::set_pictures(const Dialect_table &dialects,
    const std::string &cache_dir)
{
    impl_->dialects = dialects;
    impl_->cache_dir = cache_dir;
    if (!cache_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(cache_dir, ec);
        if (ec) {
            impl_->cache_dir.clear();
        }
    }
    impl_->pictures = true;
}

// Lets an approved report be sent.
void
Review_server::set_sending(const Send_context &context)
{
    impl_->send_context = context;
    impl_->sending = true;
}

// Keeps what the data and settings pages work with.
void
Review_server::set_data(const Data_context &context)
{
    impl_->data_context = context;
    impl_->data = true;
}

// Turns the report paths on.
void
Review_server::set_reports(const Report_context &context)
{
    impl_->report_context = context;
    impl_->reports = true;
}

// Keeps the folder to mount at "/" when the server binds. The library
// serves only files inside it.
void
Review_server::set_pages(const std::string &folder)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(folder + "/index.html", ec)) {
        throw std::runtime_error("the review pages are not in " + folder +
            " (no index.html there)");
    }
    impl_->pages = folder;
}

// Keeps the certificate, key and LAN names for bind().
void
Review_server::set_tls(const std::string &cert, const std::string &key,
    const std::vector<std::string> &names)
{
#ifdef OBJ_WITH_TLS
    impl_->tls_cert = cert;
    impl_->tls_key = key;
    impl_->hosts.names = names;
#else
    (void)cert;
    (void)key;
    (void)names;
    throw std::runtime_error("this build cannot speak HTTPS; it was "
        "configured with -DOBJ_WITH_TLS=OFF");
#endif
}

// Makes the server, plain or HTTPS, sets its routes and pages, and binds.
// A plain server binds a loopback address only.
int
Review_server::bind(const std::string &address, int port)
{
    if (impl_->server) {
        throw std::runtime_error("the review server is bound already");
    }
    const bool tls = !impl_->tls_cert.empty();
    if (!tls && !is_loopback_address(address)) {
        throw std::runtime_error("serving beyond this machine needs HTTPS: "
            "without a certificate the review server binds only a "
            "loopback address (127.0.0.1, ::1 or localhost), not '" +
            address + "'");
    }
    if (port < 0 || port > 65535) {
        throw std::runtime_error("a port is from 0 to 65535");
    }
#ifdef OBJ_WITH_TLS
    if (tls) {
        auto made = std::make_unique<httplib::SSLServer>(
            impl_->tls_cert.c_str(), impl_->tls_key.c_str());
        if (!made->is_valid()) {
            throw std::runtime_error("cannot use the certificate " +
                impl_->tls_cert + " with the key " + impl_->tls_key);
        }
        impl_->server = std::move(made);
    } else {
        impl_->server = std::make_unique<httplib::Server>();
    }
#else
    impl_->server = std::make_unique<httplib::Server>();
#endif
    impl_->hosts.tls = tls;
    install_routes();
    if (!impl_->pages.empty() &&
        !impl_->server->set_mount_point("/", impl_->pages)) {
        throw std::runtime_error("cannot serve the review pages from " +
            impl_->pages);
    }
    if (port == 0) {
        impl_->hosts.port = impl_->server->bind_to_any_port(address);
        if (impl_->hosts.port <= 0) {
            throw std::runtime_error("cannot bind a port on " + address);
        }
    } else {
        if (!impl_->server->bind_to_port(address, port)) {
            throw std::runtime_error("cannot bind " + address + ":" +
                std::to_string(port) + "; is something else using it?");
        }
        impl_->hosts.port = port;
    }
    return impl_->hosts.port;
}

// Answers requests until stopped.
void
Review_server::serve()
{
    if (!impl_->server) {
        throw std::runtime_error("the review server is not bound");
    }
    impl_->server->listen_after_bind();
}

// Makes serve() return.
void
Review_server::stop()
{
    if (impl_->server) {
        impl_->server->stop();
    }
}

}  // namespace objectica
