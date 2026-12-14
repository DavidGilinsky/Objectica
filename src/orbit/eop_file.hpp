// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          eop_file.hpp
// Purpose:       The IERS file of the Earth's measured rotation, finals2000A
//                (the daily, data or all edition, which share one layout): UT1 -
//                UTC and the pole's position for each day at 0h UTC, measured
//                or predicted. Columns are those of the U.S. Naval Observatory's
//                readme.finals2000A, saved as
//                evidence/m3/ephem/usno_readme.finals2000A.txt. Values between
//                days are taken on a straight line, which leaves out the tidal
//                terms within a day (under 0.1 ms and 0.001 arcsecond). Measured
//                accuracy is stated in the design document, section 4.3.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "site_position.hpp"
#include "utc_time.hpp"

namespace objectica {

// One day of the file, the Bulletin A values.
struct Eop_row {
    double mjd_utc = 0.0;           // Modified Julian Date, 0h UTC
    double pole_x_arcsec = 0.0;
    double pole_y_arcsec = 0.0;
    double ut1_minus_utc = 0.0;     // seconds
    bool pole_predicted = false;    // the file's flag P; I is measured
    bool ut1_predicted = false;
};

// The Earth's orientation at an instant, and whether it rests on a
// prediction.
struct Eop_value {
    Earth_orientation orientation;  // seconds and radians
    bool predicted = false;
};

class Eop_table {
public:
    // From the text of a finals2000A file. A line too short to hold UT1 -
    // UTC, or with a blank value, is passed over. Throws
    // std::runtime_error when no row is usable, when the days are out of
    // order, or when a day is missing between the first row and the last.
    static Eop_table from_finals(const std::string &text);

    // The values at an instant, on a straight line between the 2 days
    // around it; a leap second between them is allowed for. Empty before
    // the first row or after the last: nothing is carried beyond the file.
    std::optional<Eop_value> lookup(Utc_time utc) const;

    // Every row of the table, in order of date.
    const std::vector<Eop_row> &rows() const;
    // The last day whose UT1 - UTC is measured, not predicted; 0 when none.
    double last_measured_mjd() const;

private:
    std::vector<Eop_row> rows_;
};

// The Modified Julian Date (UTC) of an instant.
double mjd_of(Utc_time utc);

}  // namespace objectica
