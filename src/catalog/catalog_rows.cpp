// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          catalog_rows.cpp
// Purpose:       Reading and writing catalog rows as comma-separated text.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "catalog_rows.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace objectica {

const char *const k_gaia_columns =
    "source_id,ra,dec,ra_error,dec_error,pmra,pmdec,pmra_error,"
    "pmdec_error,ref_epoch,phot_g_mean_mag,phot_bp_mean_mag,"
    "phot_rp_mean_mag,ruwe,duplicated_source";

namespace {

constexpr int k_column_count = 15;

const char *const k_names[k_column_count] = {
    "source_id", "ra", "dec", "ra_error", "dec_error", "pmra", "pmdec",
    "pmra_error", "pmdec_error", "ref_epoch", "phot_g_mean_mag",
    "phot_bp_mean_mag", "phot_rp_mean_mag", "ruwe", "duplicated_source"};

// Splits a line at its commas. Double quotes and carriage returns are
// dropped, so a quoted field must hold no comma.
std::vector<std::string>
split_fields(const std::string &line)
{
    std::vector<std::string> out;
    std::string field;
    for (char ch : line) {
        if (ch == ',') {
            out.push_back(field);
            field.clear();
        } else if (ch != '"' && ch != '\r') {
            field += ch;
        }
    }
    out.push_back(field);
    return out;
}

// Throws std::runtime_error naming the line of the table and the reason.
[[noreturn]] void
bad_line(std::size_t line_number, const std::string &why)
{
    throw std::runtime_error("catalog table, line " +
        std::to_string(line_number) + ": " + why);
}

// A field as a number. Empty, "null" and "nan" give not-a-number; text
// that is not wholly a number throws through bad_line.
double
number_or_nan(const std::string &field, std::size_t line_number)
{
    if (field.empty() || field == "null" || field == "NULL" ||
        field == "nan" || field == "NaN") {
        return std::numeric_limits<double>::quiet_NaN();
    }
    errno = 0;
    char *end = nullptr;
    const double value = std::strtod(field.c_str(), &end);
    if (end == field.c_str() || *end != '\0' || errno == ERANGE) {
        bad_line(line_number, "'" + field + "' is not a number");
    }
    return value;
}

// True for the spellings of true a service may write (true, 1, t).
bool
truth(const std::string &field)
{
    return field == "true" || field == "True" || field == "TRUE" ||
        field == "1" || field == "t" || field == "T";
}

// A number with 17 significant digits, so it reads back unchanged;
// not-a-number is written as an empty field.
std::string
number_text(double value)
{
    if (std::isnan(value)) {
        return "";
    }
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", value);
    return buf;
}

}  // namespace

// Reads the column names from the first line that is not empty or a `#`
// comment, then 1 row a line. A missing position uncertainty becomes 0; a
// row with no position or epoch throws.
std::vector<Catalog_row>
parse_catalog_csv(const std::string &text)
{
    std::vector<Catalog_row> rows;
    int where[k_column_count];
    bool have_header = false;
    std::size_t line_number = 0;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        ++line_number;
        if (line.empty() || line == "\r" || line[0] == '#') {
            continue;
        }
        const std::vector<std::string> fields = split_fields(line);
        if (!have_header) {
            for (int c = 0; c < k_column_count; ++c) {
                where[c] = -1;
                for (std::size_t f = 0; f < fields.size(); ++f) {
                    if (fields[f] == k_names[c]) {
                        where[c] = static_cast<int>(f);
                    }
                }
                if (where[c] < 0) {
                    bad_line(line_number, std::string("no column named '") +
                        k_names[c] + "'; this is not the table asked for");
                }
            }
            have_header = true;
            continue;
        }
        double v[k_column_count];
        std::string id_text;
        bool duplicated = false;
        for (int c = 0; c < k_column_count; ++c) {
            if (static_cast<std::size_t>(where[c]) >= fields.size()) {
                bad_line(line_number, "too few fields");
            }
            const std::string &field = fields[where[c]];
            if (c == 0) {
                id_text = field;
                v[c] = 0.0;
            } else if (c == k_column_count - 1) {
                duplicated = truth(field);
                v[c] = 0.0;
            } else {
                v[c] = number_or_nan(field, line_number);
            }
        }
        Catalog_row row;
        errno = 0;
        char *id_end = nullptr;
        row.source_id = std::strtoll(id_text.c_str(), &id_end, 10);
        if (id_end == id_text.c_str() || *id_end != '\0' || errno == ERANGE) {
            bad_line(line_number, "'" + id_text + "' is not an identifier");
        }
        row.ra_deg = v[1];
        row.dec_deg = v[2];
        row.ra_error_mas = v[3];
        row.dec_error_mas = v[4];
        row.pm_ra_mas_yr = v[5];
        row.pm_dec_mas_yr = v[6];
        row.pm_ra_error = v[7];
        row.pm_dec_error = v[8];
        row.epoch_year = v[9];
        row.g_mag = v[10];
        row.bp_mag = v[11];
        row.rp_mag = v[12];
        row.ruwe = v[13];
        row.duplicated = duplicated;
        if (std::isnan(row.ra_deg) || std::isnan(row.dec_deg) ||
            std::isnan(row.epoch_year)) {
            bad_line(line_number, "a star with no position or epoch");
        }
        if (std::isnan(row.ra_error_mas)) {
            row.ra_error_mas = 0.0;
        }
        if (std::isnan(row.dec_error_mas)) {
            row.dec_error_mas = 0.0;
        }
        rows.push_back(row);
    }
    if (!have_header) {
        throw std::runtime_error("catalog table: empty, with no column names");
    }
    return rows;
}

// Writes the line of column names, then 1 line a row.
std::string
write_catalog_csv(const std::vector<Catalog_row> &rows)
{
    std::string out = k_gaia_columns;
    out += '\n';
    for (const Catalog_row &row : rows) {
        out += std::to_string(row.source_id);
        const double v[] = {row.ra_deg, row.dec_deg, row.ra_error_mas,
            row.dec_error_mas, row.pm_ra_mas_yr, row.pm_dec_mas_yr,
            row.pm_ra_error, row.pm_dec_error, row.epoch_year, row.g_mag,
            row.bp_mag, row.rp_mag, row.ruwe};
        for (double value : v) {
            out += ',';
            out += number_text(value);
        }
        out += row.duplicated ? ",true\n" : ",false\n";
    }
    return out;
}

}  // namespace objectica
