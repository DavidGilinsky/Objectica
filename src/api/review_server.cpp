// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/review_server.cpp
// Purpose:       The server the review pages talk to: routes, the checks
//                on who is asking, and JSON answers.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "review_server.hpp"

#include <cstdlib>
#include <stdexcept>

#include "api_queries.hpp"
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
    const std::string with_port = ":" + std::to_string(port);
    for (const char *name : {"localhost", "127.0.0.1", "[::1]"}) {
        if (host_header == name || host_header == name + with_port) {
            return true;
        }
    }
    return false;
}

struct Review_server::Impl {
    std::function<std::unique_ptr<Database>()> open;
    std::string program;
    httplib::Server server;
    int port = 0;
};

// Sets the routes; nothing listens until bind() and serve().
Review_server::Review_server(std::function<std::unique_ptr<Database>()> open,
    const std::string &program) : impl_(std::make_unique<Impl>())
{
    impl_->open = std::move(open);
    impl_->program = program;
    Impl *impl = impl_.get();
    httplib::Server &server = impl_->server;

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
            if (!host_allowed(request.get_header_value("Host"),
                    impl->port)) {
                response.status = 403;
                response.set_content(error_json(
                    "this server answers only requests made to this "
                    "machine's loopback address"), "application/json");
                return httplib::Server::HandlerResponse::Handled;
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
}

// Stops the server.
Review_server::~Review_server()
{
    stop();
}

// Binds a loopback address; refuses any other.
int
Review_server::bind(const std::string &address, int port)
{
    if (!is_loopback_address(address)) {
        throw std::runtime_error("the review server binds only this "
            "machine's loopback address (127.0.0.1, ::1 or localhost), "
            "not '" + address + "'; serving to other machines is not built");
    }
    if (port < 0 || port > 65535) {
        throw std::runtime_error("a port is from 0 to 65535");
    }
    if (port == 0) {
        impl_->port = impl_->server.bind_to_any_port(address);
        if (impl_->port <= 0) {
            throw std::runtime_error("cannot bind a port on " + address);
        }
    } else {
        if (!impl_->server.bind_to_port(address, port)) {
            throw std::runtime_error("cannot bind " + address + ":" +
                std::to_string(port) + "; is something else using it?");
        }
        impl_->port = port;
    }
    return impl_->port;
}

// Answers requests until stopped.
void
Review_server::serve()
{
    impl_->server.listen_after_bind();
}

// Makes serve() return.
void
Review_server::stop()
{
    impl_->server.stop();
}

}  // namespace objectica
