// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          http_curl.cpp
// Purpose:       Posting a form with libcurl.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.3.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "http.hpp"

#include <curl/curl.h>

#include <cstdio>
#include <mutex>

#include "objectica/version.hpp"

namespace objectica {

namespace {

// libcurl's write callback: appends what arrived to the std::string at
// `into` and returns the byte count taken.
std::size_t
collect(char *data, std::size_t size, std::size_t count, void *into)
{
    static_cast<std::string *>(into)->append(data, size * count);
    return size * count;
}

}  // namespace

// Posts the fields as a multipart form and returns the status and body;
// status 0 and `error` when the request fails.
Http_response
Curl_http::post_multipart(const std::string &url, const Form_fields &fields,
    double timeout_s)
{
    static std::once_flag once;
    std::call_once(once, []() {
        curl_global_init(CURL_GLOBAL_DEFAULT);
    });

    Http_response out;
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        out.error = "libcurl would not start";
        return out;
    }
    curl_mime *form = curl_mime_init(curl);
    for (const auto &field : fields) {
        curl_mimepart *part = curl_mime_addpart(form);
        curl_mime_name(part, field.first.c_str());
        curl_mime_data(part, field.second.data(), field.second.size());
    }
    char why[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_MIMEPOST, form);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "objectica/" OBJECTICA_VERSION);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out.body);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, why);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    // A report is posted once: no redirect is followed to post it again
    // somewhere else.
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,
        static_cast<long>(timeout_s * 1000.0));
    const CURLcode code = curl_easy_perform(curl);
    if (code != CURLE_OK) {
        out.error = why[0] != '\0' ? why : curl_easy_strerror(code);
        out.body.clear();
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &out.status);
    }
    curl_mime_free(form);
    curl_easy_cleanup(curl);
    return out;
}

// Sends a JSON body with the method named and returns the status and body;
// status 0 and `error` when the request fails.
Http_response
Curl_http::send_json(const std::string &method, const std::string &url,
    const std::string &json_body, double timeout_s)
{
    static std::once_flag once;
    std::call_once(once, []() {
        curl_global_init(CURL_GLOBAL_DEFAULT);
    });

    Http_response out;
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        out.error = "libcurl would not start";
        return out;
    }
    char why[CURL_ERROR_SIZE] = "";
    curl_slist *headers =
        curl_slist_append(nullptr, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    // The body goes with whatever method is named, GET included.
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
        static_cast<curl_off_t>(json_body.size()));
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "objectica/" OBJECTICA_VERSION);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out.body);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, why);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,
        static_cast<long>(timeout_s * 1000.0));
    const CURLcode code = curl_easy_perform(curl);
    if (code != CURLE_OK) {
        out.error = why[0] != '\0' ? why : curl_easy_strerror(code);
        out.body.clear();
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &out.status);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return out;
}

// Posts the fields URL-encoded and returns the status and body; status 0
// and `error` when the request fails.
Http_response
Curl_http::post_form(const std::string &url, const Form_fields &fields,
    double timeout_s)
{
    static std::once_flag once;
    std::call_once(once, []() {
        curl_global_init(CURL_GLOBAL_DEFAULT);
    });

    Http_response out;
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        out.error = "libcurl would not start";
        return out;
    }
    std::string form;
    for (const auto &field : fields) {
        char *name = curl_easy_escape(curl, field.first.c_str(), 0);
        char *value = curl_easy_escape(curl, field.second.c_str(), 0);
        if (!form.empty()) {
            form += '&';
        }
        form += name != nullptr ? name : "";
        form += '=';
        form += value != nullptr ? value : "";
        curl_free(name);
        curl_free(value);
    }
    char why[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, form.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
        static_cast<curl_off_t>(form.size()));
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "objectica/" OBJECTICA_VERSION);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out.body);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, why);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,
        static_cast<long>(timeout_s * 1000.0));
    const CURLcode code = curl_easy_perform(curl);
    if (code != CURLE_OK) {
        out.error = why[0] != '\0' ? why : curl_easy_strerror(code);
        out.body.clear();
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &out.status);
    }
    curl_easy_cleanup(curl);
    return out;
}

namespace {

// Initializes libcurl once for the process.
void
start_curl()
{
    static std::once_flag once;
    std::call_once(once, []() {
        curl_global_init(CURL_GLOBAL_DEFAULT);
    });
}

struct Download_state {
    std::FILE *file = nullptr;
    long long start = 0;        // bytes on disk before this request
    const std::function<void(long long, long long)> *progress = nullptr;
    const std::function<bool()> *stop = nullptr;
};

// libcurl's write callback for a download: writes what arrived to the
// state's file and returns the bytes written, so a short write stops the
// transfer.
std::size_t
to_file(char *data, std::size_t size, std::size_t count, void *into)
{
    Download_state *state = static_cast<Download_state *>(into);
    return std::fwrite(data, size, count, state->file) * size;
}

// libcurl's progress callback: passes the bytes on disk and the bytes
// expected to the caller's function, each counted from the start of the
// file. Returns 0, which lets the transfer go on, or 1, which ends it,
// when the caller's stop function says to give up.
int
report(void *into, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
    const Download_state *state = static_cast<const Download_state *>(into);
    if (state->stop != nullptr && *state->stop && (*state->stop)()) {
        return 1;
    }
    if (state->progress != nullptr && *state->progress && total > 0) {
        (*state->progress)(state->start + static_cast<long long>(now),
            state->start + static_cast<long long>(total));
    }
    return 0;
}

// The User-Agent: the program and its version, and the caller's note in
// parentheses when there is one.
std::string
agent_text(const std::string &note)
{
    std::string text = "objectica/" OBJECTICA_VERSION;
    if (!note.empty()) {
        text += " (" + note + ")";
    }
    return text;
}

// True for a URL that begins file://.
bool
is_local(const std::string &url)
{
    return url.rfind("file://", 0) == 0;
}

}  // namespace

// Asks for the headers only (60 s at most) and returns the stated length
// in bytes, or -1 with `error` set.
long long
remote_size(const std::string &url, std::string &error,
    const std::string &agent_note)
{
    start_curl();
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        error = "libcurl would not start";
        return -1;
    }
    char why[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, agent_text(agent_note).c_str());
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, why);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
    const CURLcode code = curl_easy_perform(curl);
    long status = 0;
    curl_off_t length = -1;
    if (code == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
    }
    curl_easy_cleanup(curl);
    if (code != CURLE_OK) {
        error = why[0] != '\0' ? why : curl_easy_strerror(code);
        return -1;
    }
    // A file on this machine has no status; a server must answer 200.
    if (status != 200 && !is_local(url)) {
        error = "the server answered " + std::to_string(status);
        return -1;
    }
    return static_cast<long long>(length);
}

// Appends to the file at `path` from where it ends, then checks the size
// against the one the server stated. A file already whole is not fetched
// again, and a file left empty by a failure is removed.
Download_result
download_file(const std::string &url, const std::string &path,
    const std::function<void(long long, long long)> &progress,
    const std::string &agent_note, const std::function<bool()> &stop)
{
    Download_result out;
    start_curl();
    std::string size_error;
    out.expected = remote_size(url, size_error, agent_note);
    Download_state state;
    state.progress = &progress;
    state.stop = &stop;
    // What is on disk already is the start of the same file.
    std::FILE *have = std::fopen(path.c_str(), "rb");
    if (have != nullptr) {
        std::fseek(have, 0, SEEK_END);
        state.start = static_cast<long long>(std::ftell(have));
        std::fclose(have);
    }
    if (out.expected >= 0 && state.start == out.expected) {
        out.ok = true;
        out.bytes = state.start;
        out.resumed = true;
        return out;
    }
    if (out.expected >= 0 && state.start > out.expected) {
        out.error = "the file on disk is larger than the one on the "
            "server; remove it and fetch again";
        out.bytes = state.start;
        return out;
    }
    state.file = std::fopen(path.c_str(), "ab");
    if (state.file == nullptr) {
        out.error = "cannot be written";
        return out;
    }
    out.resumed = state.start > 0;
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        std::fclose(state.file);
        out.error = "libcurl would not start";
        return out;
    }
    char why[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, agent_text(agent_note).c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, to_file);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, report);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &state);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, why);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    // No limit on the whole transfer, which may take hours; given up
    // only when nothing has arrived for 2 minutes.
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 120L);
    if (state.start > 0) {
        curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE,
            static_cast<curl_off_t>(state.start));
    }
    const CURLcode code = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    std::fseek(state.file, 0, SEEK_END);
    out.bytes = static_cast<long long>(std::ftell(state.file));
    const bool closed = std::fclose(state.file) == 0;
    if (code != CURLE_OK) {
        out.error = why[0] != '\0' ? why : curl_easy_strerror(code);
    } else if (!closed) {
        out.error = "the disk would not take the whole file";
    } else if (out.expected >= 0 && out.bytes != out.expected) {
        out.error = "the file is " + std::to_string(out.bytes) +
            " bytes and the server stated " + std::to_string(out.expected);
    } else {
        out.ok = true;
    }
    if (!out.ok && out.bytes == 0) {
        // Nothing arrived: no empty file is left to look like a start.
        std::remove(path.c_str());
    }
    return out;
}

}  // namespace objectica
