// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/review_server.hpp
// Purpose:       The server the review pages talk to: JSON answers about
//                the nights on record, on the loopback address.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Read-only in this step: every path is a GET, and nothing here changes
// the database. Paths, all answering JSON:
//
//   /api/health        {"ok": true, "program": "objectica x.y.z"}
//   /api/nights        the nights on record
//   /api/nights/<id>   1 night: frames, solutions, objects
//   /api/tracks/<id>   1 object's night: its row in every frame
//   /api/frames/<id>/cutout?ra=&dec=&size=&stretch=
//                      a picture of the frame around that place, as PNG
//   /api/frames/<id>/overlay?ra=&dec=&size=
//                      what is in that picture, with picture positions
//
// ra and dec are in degrees and must be given; size (picture pixels, 16 to
// 1024, 256 unless given) and stretch (noise units above the sky that
// white is, 1 to 1000, 12 unless given) may be left out. The 2 frame paths
// answer 503 until set_pictures() has been called.
//
// Paths that change something are POSTs with a JSON body:
//
//   /api/login    {"user", "password"}: opens a session, kept by the
//                 browser as a cookie; 401 when either is wrong
//   /api/logout   closes it
//   /api/review   {"kind": "track" or "position", "id", "decision":
//                 "accept", "reject" or "clear", "note"}: records a
//                 decision; needs a session
//
//   /api/reports  {"application": true or false, "nights": [ids]}: builds
//                 a report from the accepted objects of those nights (of
//                 every night when none is named), checks it, writes its
//                 files and records it; needs a session; 409 with the
//                 reason when there is nothing to report
//
//   /api/reports/<id>/approve  {"purpose": "test" or "live"}: records the signed-in
//                 person's approval to send that report's text, named by
//                 its SHA-256
//   /api/reports/<id>/submit   {"endpoint": "test" or "live"}: sends the
//                 approved report and records what came back; 409 with the
//                 reason when it may not be sent. "live" needs live
//                 submission enabled and an approval for the live endpoint
//   /api/settings  {"name": "mpc.live_enabled", "on": true or false}:
//                 turns a setting on or off; needs a session
//   /api/submissions/<id>/status   asks the MPC what became of a live
//                 submission and records the answer
//
// GET /api/settings gives each setting, whether it is on, and who changed
// it last.
//
// and GET /api/session says who is signed in: {"user": name or null},
// GET /api/reports lists the reports built, and GET /api/reports/<id>
// gives 1 with what the checks found and its text. The report paths
// answer 503 until set_reports() has been called.
//
// What guards a POST. Reading needs no login on the loopback address, by
// decision; changing does. A POST is answered only when it carries the
// header "X-Objectica-Request" (a page of another site cannot add a header
// of its own to a request without asking this server's leave first, which
// is never given), when its Origin header, if it has one, is this server's
// own address, and when its body is JSON of at most 64 kB. The session
// cookie is HttpOnly, so no script can read it, and SameSite=Strict, so
// the browser does not send it with a request another site started.
//
// Every other path is looked for among the review pages, a folder of
// static files (set_pages()): "/" is its index.html. The pages are told,
// by a Content-Security-Policy header, to load scripts, styles and
// pictures from this server only and to run no script written into a
// page.
//
// A path not listed, or an id that is on no record, answers 404 with
// {"error": "..."}; a database that cannot be used answers 503.
//
// Who can reach it. The server binds only a loopback address (127.0.0.0/8,
// ::1 or "localhost"), so only programs on the same machine can connect;
// bind() refuses any other address. A page in a browser on this machine
// could still be made to ask on behalf of another site by pointing a name
// it controls at 127.0.0.1, so a request whose Host header is not this
// machine's own loopback name is refused with 403. No header that would
// let another site read an answer is ever sent.
//
// The MariaDB connection is not shared between threads: each request opens
// its own through the function given at construction.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "database.hpp"
#include "dialect.hpp"
#include "report_store.hpp"
#include "data_page.hpp"
#include "submission_store.hpp"

namespace objectica {

// True for an address that only this machine can reach: "localhost",
// "::1", or a dotted address beginning 127.
bool is_loopback_address(const std::string &address);

// True when a request's Host header names this machine's loopback: one of
// "localhost", "127.0.0.1" or "[::1]", alone or followed by ":" and the
// port the server listens on.
bool host_allowed(const std::string &host_header, int port);

// The review server.
class Review_server {
public:
    // `open` gives a new database connection for each request and may
    // throw Db_error; `program` is what /api/health reports.
    Review_server(std::function<std::unique_ptr<Database>()> open,
        const std::string &program);
    // Stops the server if it runs.
    ~Review_server();
    Review_server(const Review_server &) = delete;
    Review_server &operator=(const Review_server &) = delete;

    // Lets the frame paths answer: `dialects` reads a frame's header, and
    // pictures made are kept as files in `cache_dir` and given again from
    // there (an empty name keeps none). Call before serve().
    void set_pictures(const Dialect_table &dialects,
        const std::string &cache_dir);

    // Lets the report paths answer, with what a report names and is
    // checked against. Call before serve().
    void set_reports(const Report_context &context);

    // Lets an approved report be sent: the doorway to the network, the
    // contact address and the software's name. Call before serve().
    void set_sending(const Send_context &context);

    // Gives the data page its folder, its fetch options and the outside
    // services the settings page lists. Without it the data paths answer
    // 503 and the settings list no services.
    void set_data(const Data_context &context);

    // Serves the files of `folder` as the review pages. Throws
    // std::runtime_error when it holds no index.html. Call before serve().
    void set_pages(const std::string &folder);

    // Binds the address and port; a port of 0 takes any free one. Returns
    // the port bound. Throws std::runtime_error for an address that is not
    // a loopback one or a port that cannot be bound.
    int bind(const std::string &address, int port);
    // Answers requests until stop() is called. Call bind() first.
    void serve();
    // Makes serve() return. Safe to call from another thread or from a
    // signal handler.
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace objectica
