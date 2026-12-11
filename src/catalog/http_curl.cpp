// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          http_curl.cpp
// Purpose:       Posting a form with libcurl.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "http.hpp"

#include <curl/curl.h>

#include <mutex>

#include "objectica/version.hpp"

namespace objectica {

namespace {

std::size_t
collect(char *data, std::size_t size, std::size_t count, void *into)
{
    static_cast<std::string *>(into)->append(data, size * count);
    return size * count;
}

}  // namespace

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

}  // namespace objectica
