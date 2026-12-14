// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          eop_file.cpp
// Purpose:       Reads the IERS finals2000A file by its fixed columns and
//                interpolates between days. See eop_file.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "eop_file.hpp"

#include <cmath>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace objectica {

namespace {

constexpr double k_mjd_unix_epoch = 40587.0;

// Columns first to last, counted from 1 as the readme counts them, as a
// number. False when the columns are absent, blank or not a number.
bool
number_in(const std::string &line, int first, int last, double &out)
{
    if (static_cast<int>(line.size()) < last) {
        return false;
    }
    const std::string text = line.substr(first - 1, last - first + 1);
    if (text.find_first_not_of(' ') == std::string::npos) {
        return false;
    }
    char *end = nullptr;
    out = std::strtod(text.c_str(), &end);
    while (*end == ' ') {
        ++end;
    }
    return *end == '\0' && end != text.c_str() && std::isfinite(out);
}

}  // namespace

// The Modified Julian Date of an instant, from its nanoseconds since
// 1970-01-01.
double
mjd_of(Utc_time utc)
{
    return k_mjd_unix_epoch + static_cast<double>(utc.ns) / 86400.0e9;
}

// Reads each line by its fixed columns, passing over lines that lack a value
// or a flag of I or P. Throws std::runtime_error for days out of order, a
// missing day, or no usable row.
Eop_table
Eop_table::from_finals(const std::string &text)
{
    Eop_table table;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        Eop_row row;
        // Columns 8-15 the date, 19-27 and 38-46 the pole, 59-68 UT1 - UTC;
        // 17 and 58 the flags.
        if (!number_in(line, 8, 15, row.mjd_utc) ||
            !number_in(line, 19, 27, row.pole_x_arcsec) ||
            !number_in(line, 38, 46, row.pole_y_arcsec) ||
            !number_in(line, 59, 68, row.ut1_minus_utc)) {
            continue;
        }
        const char pole_flag = line[16];
        const char ut1_flag = line[57];
        if ((pole_flag != 'I' && pole_flag != 'P') ||
            (ut1_flag != 'I' && ut1_flag != 'P')) {
            continue;
        }
        row.pole_predicted = pole_flag == 'P';
        row.ut1_predicted = ut1_flag == 'P';
        if (!table.rows_.empty()) {
            const double step = row.mjd_utc - table.rows_.back().mjd_utc;
            if (!(step > 0.0)) {
                throw std::runtime_error("the Earth orientation file's "
                    "days are out of order at MJD " +
                    std::to_string(row.mjd_utc));
            }
            if (std::fabs(step - 1.0) > 1e-6) {
                throw std::runtime_error("the Earth orientation file "
                    "lacks a day before MJD " + std::to_string(row.mjd_utc));
            }
        }
        table.rows_.push_back(row);
    }
    if (table.rows_.empty()) {
        throw std::runtime_error("no usable row in the Earth orientation "
            "file; it should be the IERS finals2000A file");
    }
    return table;
}

// UT1 - UTC in seconds and the pole in radians at an instant, on a straight
// line between the 2 rows around it. Empty outside the table.
std::optional<Eop_value>
Eop_table::lookup(Utc_time utc) const
{
    const double mjd = mjd_of(utc);
    if (rows_.empty() || mjd < rows_.front().mjd_utc ||
        mjd > rows_.back().mjd_utc) {
        return std::nullopt;
    }
    // The days are consecutive, so the row is found by counting.
    std::size_t low = static_cast<std::size_t>(
        std::floor(mjd - rows_.front().mjd_utc));
    if (low + 1 >= rows_.size()) {
        low = rows_.size() - 2;
        if (rows_.size() == 1) {
            Eop_value only;
            only.orientation.ut1_minus_utc = rows_[0].ut1_minus_utc;
            only.orientation.pole.x = rows_[0].pole_x_arcsec * k_arcsec;
            only.orientation.pole.y = rows_[0].pole_y_arcsec * k_arcsec;
            only.predicted = rows_[0].ut1_predicted || rows_[0].pole_predicted;
            return only;
        }
    }
    const Eop_row &a = rows_[low];
    const Eop_row &b = rows_[low + 1];
    const double part = mjd - a.mjd_utc;
    // A leap second at the later day's start makes UT1 - UTC jump by 1 s
    // there; up to that instant the earlier day's count holds.
    double later = b.ut1_minus_utc;
    if (later - a.ut1_minus_utc > 0.5) {
        later -= 1.0;
    } else if (later - a.ut1_minus_utc < -0.5) {
        later += 1.0;
    }
    Eop_value out;
    out.orientation.ut1_minus_utc = part >= 1.0 ? b.ut1_minus_utc :
        a.ut1_minus_utc + part * (later - a.ut1_minus_utc);
    out.orientation.pole.x = (a.pole_x_arcsec +
        part * (b.pole_x_arcsec - a.pole_x_arcsec)) * k_arcsec;
    out.orientation.pole.y = (a.pole_y_arcsec +
        part * (b.pole_y_arcsec - a.pole_y_arcsec)) * k_arcsec;
    out.predicted = a.ut1_predicted || b.ut1_predicted ||
        a.pole_predicted || b.pole_predicted;
    return out;
}

// Every row read, in the file's order.
const std::vector<Eop_row> &
Eop_table::rows() const
{
    return rows_;
}

// The date of the last row whose UT1 - UTC is not predicted; 0 when none.
double
Eop_table::last_measured_mjd() const
{
    double last = 0.0;
    for (const Eop_row &row : rows_) {
        if (!row.ut1_predicted) {
            last = row.mjd_utc;
        }
    }
    return last;
}

}  // namespace objectica
