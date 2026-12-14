// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          grappa_fixture.hpp
// Purpose:       Writes invented stars as GRAPPA3E files for the tests:
//                the record encoded by its published layout, and the
//                folder of 1 file for each square degree.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "grappa_catalog.hpp"

namespace grappa_fixture {

// Writes the low count bytes of value at out, lowest byte first.
inline void
put(unsigned char *out, std::uint64_t value, int count)
{
    for (int i = 0; i < count; ++i) {
        out[i] = static_cast<unsigned char>(value >> (8 * i));
    }
}

// The 52 bytes of 1 star. A proper motion that is not-a-number leaves the
// motion flag off, and a magnitude that is not-a-number its own.
inline void
encode(const objectica::Catalog_row &row, unsigned char *out)
{
    std::fill(out, out + objectica::k_grappa_record,
        static_cast<unsigned char>(0));
    put(out, static_cast<std::uint64_t>(row.source_id), 8);
    // Whole thousandths of an arcsecond, then the rest in units of 4
    // millionths.
    const double ra_mas = row.ra_deg * 3.6e6;
    const double ra_whole = std::floor(ra_mas);
    put(out + 8, static_cast<std::uint32_t>(ra_whole), 4);
    out[12] = static_cast<unsigned char>(
        std::min(249.0, std::floor((ra_mas - ra_whole) * 250.0 + 0.5)));
    put(out + 13, static_cast<std::uint64_t>(
        std::lround(row.ra_error_mas * 100.0)), 2);
    const double dec_mas = (row.dec_deg + 90.0) * 3.6e6;
    const double dec_whole = std::floor(dec_mas);
    put(out + 15, static_cast<std::uint32_t>(dec_whole), 4);
    out[19] = static_cast<unsigned char>(
        std::min(249.0, std::floor((dec_mas - dec_whole) * 250.0 + 0.5)));
    put(out + 20, static_cast<std::uint64_t>(
        std::lround(row.dec_error_mas * 100.0)), 2);
    unsigned flags = 0;
    if (!std::isnan(row.pm_ra_mas_yr) && !std::isnan(row.pm_dec_mas_yr)) {
        flags |= 2;
        put(out + 26, static_cast<std::uint32_t>(static_cast<std::int32_t>(
            std::lround(row.pm_ra_mas_yr * 1000.0))), 4);
        put(out + 30, static_cast<std::uint64_t>(
            std::lround(row.pm_ra_error * 1000.0)), 2);
        put(out + 32, static_cast<std::uint32_t>(static_cast<std::int32_t>(
            std::lround(row.pm_dec_mas_yr * 1000.0))), 4);
        put(out + 36, static_cast<std::uint64_t>(
            std::lround(row.pm_dec_error * 1000.0)), 2);
        // Tenths, with the rest cut off, as the catalog holds it.
        out[38] = static_cast<unsigned char>(
            std::min(255.0, std::floor(row.ruwe * 10.0 + 1.0e-9)));
    }
    // A magnitude in the low 18 bits, with an invented uncertainty above
    // them that a reader must not mix into it.
    const auto magnitude = [&](double mag, unsigned flag, int at) {
        if (std::isnan(mag)) {
            return;
        }
        flags |= flag;
        const std::uint32_t coded = static_cast<std::uint32_t>(
            std::lround(mag * 1.0e4)) | (37u << 18);
        put(out + at, coded, 4);
    };
    magnitude(row.g_mag, 16, 40);
    magnitude(row.bp_mag, 32, 44);
    magnitude(row.rp_mag, 64, 48);
    if (row.duplicated) {
        flags |= 128;
    }
    // The 3 flags this reader has no use for, set on some stars so that
    // they are seen to be ignored.
    if (row.source_id % 3 == 0) {
        flags |= 1 | 4 | 8;
    }
    out[39] = static_cast<unsigned char>(flags);
}

// Writes the stars under `dir`, each into the file of its square degree,
// in order of right ascension within a file. Returns how many files.
inline int
write_catalog(const std::string &dir,
    std::vector<objectica::Catalog_row> rows)
{
    std::sort(rows.begin(), rows.end(),
        [](const objectica::Catalog_row &a, const objectica::Catalog_row &b) {
            return a.ra_deg < b.ra_deg;
        });
    std::map<std::string, std::vector<unsigned char>> files;
    for (const objectica::Catalog_row &row : rows) {
        objectica::Grappa_zone zone;
        zone.dec_dir = static_cast<int>(std::floor(row.dec_deg + 90.0));
        zone.ra_cell = static_cast<int>(std::floor(row.ra_deg)) % 360;
        std::vector<unsigned char> &bytes =
            files[objectica::grappa_zone_path(dir, zone)];
        bytes.resize(bytes.size() + objectica::k_grappa_record);
        encode(row, bytes.data() + bytes.size() -
            objectica::k_grappa_record);
    }
    for (const auto &file : files) {
        std::filesystem::create_directories(
            std::filesystem::path(file.first).parent_path());
        std::ofstream out(file.first, std::ios::binary);
        out.write(reinterpret_cast<const char *>(file.second.data()),
            static_cast<std::streamsize>(file.second.size()));
    }
    return static_cast<int>(files.size());
}

// An empty file for every zone a cone needs that has none yet, as the
// real catalog has a file for every square degree.
inline void
fill_zones(const std::string &dir, double ra_deg, double dec_deg,
    double radius_deg)
{
    for (const objectica::Grappa_zone &zone :
        objectica::grappa_zones(ra_deg, dec_deg, radius_deg)) {
        const std::filesystem::path path =
            objectica::grappa_zone_path(dir, zone);
        if (!std::filesystem::exists(path)) {
            std::filesystem::create_directories(path.parent_path());
            std::ofstream out(path, std::ios::binary);
        }
    }
}

}  // namespace grappa_fixture
