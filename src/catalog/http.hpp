// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          http.hpp
// Purpose:       The one doorway to the network: a form posted to a service
//                and its answer. Catalog code is written against the
//                interface, so tests run with no network at all.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace objectica {

struct Http_response {
    long status = 0;        // the HTTP status; 0 when nothing came back
    std::string body;
    std::string error;      // why nothing came back, when status is 0
};

using Form_fields = std::vector<std::pair<std::string, std::string>>;

class Http {
public:
    virtual ~Http() = default;
    virtual Http_response post_form(const std::string &url,
        const Form_fields &fields, double timeout_s) = 0;
};

// Requests made with libcurl. What is sent is the form and a User-Agent of
// "objectica/<version>": no name, address, site or credential, and no
// cookies kept (requirement R-813).
class Curl_http : public Http {
public:
    Http_response post_form(const std::string &url,
        const Form_fields &fields, double timeout_s) override;
};

}  // namespace objectica
