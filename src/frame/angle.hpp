// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/angle.hpp
// Purpose:       Parsing of angles as capture programs write them: a plain
//                decimal number, or 3 fields of degrees (or hours), minutes
//                and seconds.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <optional>
#include <string>

namespace objectica {

struct Angle_text {
    double value;        // in the unit of the leading field
    bool sexagesimal;    // true if written as 3 fields, false if decimal
};

// Accepts "311.407", "-111.25", "+31 30 45.60", "23:38:49.550" and
// "8 30 45.295". The sign applies to the whole value, so "-00 30 00" is
// minus half a unit. Returns nothing for anything else.
std::optional<Angle_text> parse_angle(const std::string &text);

}  // namespace objectica
