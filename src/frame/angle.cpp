// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/angle.cpp
// Purpose:       Implementation of parse_angle.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "angle.hpp"

#include <cctype>
#include <cstdlib>
#include <vector>

namespace objectica {

namespace {

// Parses the whole of `s` as a non-negative decimal number.
bool
parse_unsigned(const std::string &s, double &out)
{
    if (s.empty() || !(std::isdigit(static_cast<unsigned char>(s[0])) ||
        s[0] == '.')) {
        return false;
    }
    char *end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end == s.c_str() + s.size();
}

}  // namespace

// Parses a decimal number, or 3 fields separated by spaces or colons, with an
// optional sign in front. Nothing for any other form, or for a minutes or
// seconds field of 60 or more.
std::optional<Angle_text>
parse_angle(const std::string &text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end &&
        std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin &&
        std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    if (begin == end) {
        return std::nullopt;
    }
    double sign = 1.0;
    if (text[begin] == '+' || text[begin] == '-') {
        if (text[begin] == '-') {
            sign = -1.0;
        }
        ++begin;
    }

    std::vector<std::string> fields;
    std::string current;
    for (std::size_t i = begin; i < end; ++i) {
        const char c = text[i];
        if (c == ':' || std::isspace(static_cast<unsigned char>(c))) {
            if (!current.empty()) {
                fields.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) {
        fields.push_back(current);
    }

    Angle_text out;
    if (fields.size() == 1) {
        double v;
        if (!parse_unsigned(fields[0], v)) {
            return std::nullopt;
        }
        out.value = sign * v;
        out.sexagesimal = false;
        return out;
    }
    if (fields.size() == 3) {
        double a, b, c;
        if (!parse_unsigned(fields[0], a) || !parse_unsigned(fields[1], b) ||
            !parse_unsigned(fields[2], c) || b >= 60.0 || c >= 60.0) {
            return std::nullopt;
        }
        out.value = sign * (a + b / 60.0 + c / 3600.0);
        out.sexagesimal = true;
        return out;
    }
    return std::nullopt;
}

}  // namespace objectica
