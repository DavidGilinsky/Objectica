// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/angle_test.cpp
// Purpose:       Tests for parse_angle on the decimal and 3-field forms found
//                in real headers, and on text that is not an angle.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <string>

#include "angle.hpp"
#include "test_util.hpp"

namespace {

// Checks that the text parses to the value wanted (within 1e-9) and is reported
// as sexagesimal or not.
void
is(const std::string &text, double want, bool sexagesimal)
{
    const auto a = objectica::parse_angle(text);
    test::check(a.has_value(), "parses: '" + text + "'");
    if (a) {
        test::check(std::fabs(a->value - want) < 1e-9,
            "value of '" + text + "'");
        test::check_eq(a->sexagesimal, sexagesimal, "form of '" + text + "'");
    }
}

// Checks that the text does not parse as an angle.
void
rejects(const std::string &text)
{
    test::check(!objectica::parse_angle(text).has_value(),
        "rejects: '" + text + "'");
}

}  // namespace

// Holds parse_angle to decimal and 3-field forms (blanks or colons, the sign
// applying to the whole value) and to refusing text that is not an angle. Takes
// no arguments.
int
main()
{
    is("311.407362340753", 311.407362340753, false);
    is("-111.25", -111.25, false);
    is("+27.5", 27.5, false);
    is("  44.442501 ", 44.442501, false);
    is("0", 0.0, false);

    is("+31 30 45.60", 31.0 + 30.0 / 60.0 + 45.60 / 3600.0, true);
    is("23 38 49.550", 23.0 + 38.0 / 60.0 + 49.550 / 3600.0, true);
    is("8 30 45.295", 8.0 + 30.0 / 60.0 + 45.295 / 3600.0, true);
    is("23:38:49.550", 23.0 + 38.0 / 60.0 + 49.550 / 3600.0, true);
    is("+89 50 57", 89.0 + 50.0 / 60.0 + 57.0 / 3600.0, true);
    // The sign belongs to the whole value, not to the degrees field.
    is("-00 30 00", -0.5, true);
    is("-02 26 39.74", -(2.0 + 26.0 / 60.0 + 39.74 / 3600.0), true);

    rejects("");
    rejects("   ");
    rejects("abc");
    rejects("12 30");
    rejects("12 30 10 5");
    rejects("12 60 00");
    rejects("12 30 60");
    rejects("12 -30 00");
    rejects("1e400x");
    rejects("12.5deg");
    return test::test_result();
}
