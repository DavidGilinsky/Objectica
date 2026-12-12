// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          download_test.cpp
// Purpose:       Tests of the downloader in http_curl.cpp against a web
//                server started inside the test on this machine's loopback
//                address (the vendored cpp-httplib), so what is really
//                sent can be seen: the User-Agent with and without a
//                contact note, a whole download, a continued one, and a
//                file the server lacks. Nothing leaves the machine.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "http.hpp"
#include "httplib.h"
#include "objectica/version.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

std::string
read_file(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace

int
main(int argc, char **argv)
{
    const std::string dir = std::filesystem::absolute(
        argc > 1 ? argv[1] : ".").string() + "/download_test_work";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    std::string content;
    for (int i = 0; i < 300000; ++i) {
        content.push_back(static_cast<char>((i * 17 + 5) % 251));
    }
    std::mutex guard;
    std::vector<std::string> agents;
    std::vector<std::string> ranges;
    httplib::Server server;
    server.Get("/file.bin",
        [&](const httplib::Request &request, httplib::Response &response) {
            {
                const std::lock_guard<std::mutex> lock(guard);
                agents.push_back(request.get_header_value("User-Agent"));
                ranges.push_back(request.get_header_value("Range"));
            }
            response.set_content(content, "application/octet-stream");
        });
    const int port = server.bind_to_any_port("127.0.0.1");
    test::check(port > 0, "the test's server has a port");
    std::thread serving([&server] {
        server.listen_after_bind();
    });
    server.wait_until_ready();
    const std::string base = "http://127.0.0.1:" + std::to_string(port);
    const std::string plain = "objectica/" OBJECTICA_VERSION;

    // The size, asked with no note: the User-Agent is the program and its
    // version and nothing else.
    std::string error;
    test::check_eq(remote_size(base + "/file.bin", error), 300000LL,
        "the server's size for the file");
    {
        const std::lock_guard<std::mutex> lock(guard);
        test::check(agents.size() == 1 && agents[0] == plain,
            "with no note the User-Agent is the program and version only");
        agents.clear();
    }
    // With a note, it follows in parentheses.
    test::check_eq(remote_size(base + "/file.bin", error,
        "someone@example.org"), 300000LL, "the size, asked with a note");
    {
        const std::lock_guard<std::mutex> lock(guard);
        test::check(agents.size() == 1 &&
            agents[0] == plain + " (someone@example.org)",
            "the note is sent in the User-Agent");
        agents.clear();
    }

    // A whole download, with a note: every request of it carries the note.
    const std::string path = dir + "/file.bin";
    long long seen = 0;
    const Download_result whole = download_file(base + "/file.bin", path,
        [&seen](long long now, long long) {
            seen = now;
        }, "someone@example.org");
    test::check(whole.ok && !whole.resumed && whole.bytes == 300000 &&
        whole.expected == 300000, "a whole download: " + whole.error);
    test::check_eq(read_file(path), content, "the bytes are the server's");
    {
        const std::lock_guard<std::mutex> lock(guard);
        bool all_noted = !agents.empty();
        for (const std::string &a : agents) {
            all_noted = all_noted && a == plain + " (someone@example.org)";
        }
        test::check(all_noted, "every request of a download carries it");
        agents.clear();
        ranges.clear();
    }

    // The same with no note sends none.
    std::filesystem::remove(path);
    const Download_result quiet = download_file(base + "/file.bin", path,
        nullptr);
    test::check(quiet.ok, "a download with no note");
    {
        const std::lock_guard<std::mutex> lock(guard);
        bool none_noted = !agents.empty();
        for (const std::string &a : agents) {
            none_noted = none_noted && a == plain;
        }
        test::check(none_noted, "and no request of it carries one");
        agents.clear();
        ranges.clear();
    }

    // A file already complete is not fetched again.
    const Download_result again = download_file(base + "/file.bin", path,
        nullptr);
    test::check(again.ok && again.resumed && again.bytes == 300000,
        "a complete file is left alone");

    // An earlier part is continued from where it stopped.
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << content.substr(0, 123456);
    }
    {
        const std::lock_guard<std::mutex> lock(guard);
        ranges.clear();
    }
    const Download_result continued = download_file(base + "/file.bin",
        path, nullptr);
    test::check(continued.ok && continued.resumed &&
        continued.bytes == 300000, "a part is continued: " +
        continued.error);
    test::check_eq(read_file(path), content, "to the same bytes");
    {
        const std::lock_guard<std::mutex> lock(guard);
        bool asked_from = false;
        for (const std::string &r : ranges) {
            asked_from = asked_from || r == "bytes=123456-";
        }
        test::check(asked_from, "only the rest was asked for");
    }

    // A file on disk larger than the server's is not touched.
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << content << "more";
    }
    const Download_result larger = download_file(base + "/file.bin", path,
        nullptr);
    test::check(!larger.ok && read_file(path).size() == 300004,
        "a larger file on disk is refused and left");

    // A file the server lacks: an error, and nothing left behind.
    const std::string absent = dir + "/absent.bin";
    test::check_eq(remote_size(base + "/absent.bin", error), -1LL,
        "no size for a file the server lacks");
    test::check(error.find("404") != std::string::npos,
        "and the reason is the server's answer");
    const Download_result missing = download_file(base + "/absent.bin",
        absent, nullptr);
    test::check(!missing.ok && !std::filesystem::exists(absent),
        "a failed download leaves no empty file");

    server.stop();
    serving.join();
    std::filesystem::remove_all(dir);
    return test::test_result();
}
