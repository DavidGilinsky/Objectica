// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          grappa_catalog.cpp
// Purpose:       Reference stars from GRAPPA3E, a copy of Gaia EDR3 kept on
//                disk as 1 file for each square degree of sky, so a field
//                is served with no network: the record format, the files a
//                field needs, and the 10 archives the catalog comes in.
// Created:       2026-12-11
// Last Modified: 2026-12-19
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "grappa_catalog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace objectica {

namespace {

constexpr double k_rad = 3.14159265358979323846 / 180.0;

// The flag byte, lowest bit first, as the record declares them.
constexpr unsigned k_has_motion = 2;
constexpr unsigned k_has_g = 16;
constexpr unsigned k_has_bp = 32;
constexpr unsigned k_has_rp = 64;
constexpr unsigned k_duplicated = 128;

// An unsigned integer of `count` bytes (8 at most), least significant byte
// first.
std::uint64_t
read_unsigned(const unsigned char *bytes, int count)
{
    std::uint64_t value = 0;
    for (int i = count - 1; i >= 0; --i) {
        value = (value << 8) | bytes[i];
    }
    return value;
}

// A signed 32-bit integer from 4 bytes, least significant byte first.
std::int32_t
read_int32(const unsigned char *bytes)
{
    return static_cast<std::int32_t>(
        static_cast<std::uint32_t>(read_unsigned(bytes, 4)));
}

// A magnitude: the low 18 bits, in units of 0.0001.
double
magnitude(const unsigned char *bytes, bool present)
{
    if (!present) {
        return std::nan("");
    }
    return static_cast<double>(read_unsigned(bytes, 4) & 0x3FFFFu) / 1.0e4;
}

}  // namespace

const char *const k_grappa_url =
    "https://ftp.imcce.fr/pub/catalogs/GRAPPA3E/";

// Decodes the 52 bytes at `b` field by field; the flag byte says which
// values are present.
Catalog_row
decode_grappa_record(const unsigned char *b)
{
    Catalog_row row;
    row.source_id = static_cast<std::int64_t>(read_unsigned(b, 8));
    // Thousandths of an arcsecond, and a remainder in units of 4
    // millionths.
    row.ra_deg = (static_cast<double>(read_int32(b + 8)) +
        static_cast<double>(b[12]) / 250.0) / 3.6e6;
    row.ra_error_mas = static_cast<double>(read_unsigned(b + 13, 2)) / 100.0;
    row.dec_deg = (static_cast<double>(read_int32(b + 15)) +
        static_cast<double>(b[19]) / 250.0) / 3.6e6 - 90.0;
    row.dec_error_mas =
        static_cast<double>(read_unsigned(b + 20, 2)) / 100.0;
    const unsigned flags = b[39];
    if ((flags & k_has_motion) != 0) {
        row.pm_ra_mas_yr = static_cast<double>(read_int32(b + 26)) / 1000.0;
        row.pm_ra_error =
            static_cast<double>(read_unsigned(b + 30, 2)) / 1000.0;
        row.pm_dec_mas_yr = static_cast<double>(read_int32(b + 32)) / 1000.0;
        row.pm_dec_error =
            static_cast<double>(read_unsigned(b + 36, 2)) / 1000.0;
        // RUWE is held in tenths with the rest cut off, so 14 stands for
        // anything from 1.4 up to 1.5. The middle of what the byte can
        // mean keeps the catalog interface's test, over 1.4, true for
        // exactly the stars it is true for in the full catalog (checked
        // on 30515 stars against ESA's values).
        row.ruwe = (static_cast<double>(b[38]) + 0.5) / 10.0;
    } else {
        row.pm_ra_mas_yr = std::nan("");
        row.pm_dec_mas_yr = std::nan("");
        row.pm_ra_error = std::nan("");
        row.pm_dec_error = std::nan("");
        row.ruwe = std::nan("");
    }
    row.epoch_year = 2016.0;
    row.g_mag = magnitude(b + 40, (flags & k_has_g) != 0);
    row.bp_mag = magnitude(b + 44, (flags & k_has_bp) != 0);
    row.rp_mag = magnitude(b + 48, (flags & k_has_rp) != 0);
    row.duplicated = (flags & k_duplicated) != 0;
    return row;
}

// The file's path: "S85-90" or "N85-90" for a polar cap, otherwise
// "<dec_dir>/<ra_cell>-<dec_dir>".
std::string
grappa_zone_path(const std::string &dir, const Grappa_zone &zone)
{
    const std::filesystem::path base(dir);
    if (zone.dec_dir < 5) {
        return (base / "S85-90").string();
    }
    if (zone.dec_dir > 174) {
        return (base / "N85-90").string();
    }
    const std::string band = std::to_string(zone.dec_dir);
    return (base / band / (std::to_string(zone.ra_cell) + "-" + band))
        .string();
}

// All arguments in degrees. Each 1-degree band of declination the cone
// reaches gives the cells of right ascension it can touch there, all 360
// when it holds or nears the pole; each polar cap is listed once, as
// directory 0 (south) or 175 (north).
std::vector<Grappa_zone>
grappa_zones(double ra_deg, double dec_deg, double radius_deg)
{
    std::vector<Grappa_zone> zones;
    const double low = std::max(dec_deg - radius_deg, -90.0);
    const double high = std::min(dec_deg + radius_deg, 90.0);
    // The 1-degree bands the cone reaches, by directory number; anything
    // past 85 degrees is the cap's 1 file.
    const int first = static_cast<int>(std::floor(low + 90.0));
    const int last = std::min(179,
        static_cast<int>(std::floor(high + 90.0)));
    bool south = false;
    bool north = false;
    for (int d = first; d <= last; ++d) {
        if (d < 5) {
            if (!south) {
                zones.push_back({0, 0});
                south = true;
            }
            continue;
        }
        if (d > 174) {
            if (!north) {
                zones.push_back({175, 0});
                north = true;
            }
            continue;
        }
        // How far in right ascension the cone reaches within this band:
        // widest at the band's edge nearer the pole, and all the way
        // round if the cone holds the pole or comes that close.
        const double band_low = d - 90.0;
        const double band_high = band_low + 1.0;
        const double farthest = std::max(std::fabs(band_low),
            std::fabs(band_high));
        const double edge = std::min(farthest,
            std::max(std::fabs(low), std::fabs(high)));
        double reach = 180.0;
        const double cosine = std::cos(edge * k_rad);
        if (cosine > 1.0e-9 &&
            std::sin(radius_deg * k_rad) < cosine &&
            std::fabs(dec_deg) + radius_deg < 90.0) {
            reach = std::asin(std::sin(radius_deg * k_rad) / cosine) / k_rad;
        }
        if (reach >= 179.0) {
            for (int cell = 0; cell < 360; ++cell) {
                zones.push_back({d, cell});
            }
            continue;
        }
        const int from = static_cast<int>(std::floor(ra_deg - reach));
        const int to = static_cast<int>(std::floor(ra_deg + reach));
        for (int cell = from; cell <= to; ++cell) {
            zones.push_back({d, ((cell % 360) + 360) % 360});
        }
    }
    return zones;
}

// The table of the 10 archives, built once.
const std::vector<Grappa_band> &
grappa_bands()
{
    static const std::vector<Grappa_band> k_bands = {
        {"GRAPPA3E_005-025+Zone Sud.7z", 5, 25, true, false, -90.0, -64.0},
        {"GRAPPA3E_026-033.7z", 26, 33, false, false, -64.0, -56.0},
        {"GRAPPA3E_034-044.7z", 34, 44, false, false, -56.0, -45.0},
        {"GRAPPA3E_045-054.7z", 45, 54, false, false, -45.0, -35.0},
        {"GRAPPA3E_055-062.7z", 55, 62, false, false, -35.0, -27.0},
        {"GRAPPA3E_063-071.7z", 63, 71, false, false, -27.0, -18.0},
        {"GRAPPA3E_072-085.7z", 72, 85, false, false, -18.0, -4.0},
        {"GRAPPA3E_086-105.7z", 86, 105, false, false, -4.0, 16.0},
        {"GRAPPA3E_106-127.7z", 106, 127, false, false, 16.0, 38.0},
        {"GRAPPA3E_128-174+Zone Nord.7z", 128, 174, false, true, 38.0,
            90.0},
    };
    return k_bands;
}

// The archive whose directories include the zone's; the first archive for
// the south cap, the last for the north.
const Grappa_band &
grappa_band_of(const Grappa_zone &zone)
{
    const std::vector<Grappa_band> &bands = grappa_bands();
    if (zone.dec_dir < 5) {
        return bands.front();
    }
    for (const Grappa_band &band : bands) {
        if (zone.dec_dir >= band.first_dir && zone.dec_dir <= band.last_dir) {
            return band;
        }
    }
    return bands.back();
}

// Counts which of the archive's directories and polar file are on disk.
Grappa_band_state
grappa_band_state(const std::string &dir, const Grappa_band &band)
{
    Grappa_band_state state;
    std::error_code ignored;
    for (int d = band.first_dir; d <= band.last_dir; ++d) {
        ++state.expected;
        if (std::filesystem::is_directory(
                std::filesystem::path(dir) / std::to_string(d), ignored)) {
            ++state.present;
        }
    }
    if (band.south_cap || band.north_cap) {
        ++state.expected;
        if (std::filesystem::is_regular_file(std::filesystem::path(dir) /
                (band.south_cap ? "S85-90" : "N85-90"), ignored)) {
            ++state.present;
        }
    }
    return state;
}

// Names each archive that holds a zone file the cone needs and that is
// not on disk, once, in the order of the table (south first).
std::vector<std::string>
grappa_missing_archives(const std::string &dir, double ra_deg,
    double dec_deg, double radius_deg)
{
    std::vector<std::string> missing;
    std::error_code ignored;
    for (const Grappa_zone &zone :
        grappa_zones(ra_deg, dec_deg, radius_deg)) {
        if (std::filesystem::is_regular_file(grappa_zone_path(dir, zone),
                ignored)) {
            continue;
        }
        const std::string &file = grappa_band_of(zone).file;
        if (std::find(missing.begin(), missing.end(), file) ==
            missing.end()) {
            missing.push_back(file);
        }
    }
    const std::vector<Grappa_band> &bands = grappa_bands();
    std::sort(missing.begin(), missing.end(),
        [&bands](const std::string &a, const std::string &b) {
            const auto place = [&bands](const std::string &file) {
                return std::find_if(bands.begin(), bands.end(),
                    [&file](const Grappa_band &band) {
                        return band.file == file;
                    }) - bands.begin();
            };
            return place(a) < place(b);
        });
    return missing;
}

// Keeps the settings.
Grappa_catalog::Grappa_catalog(Grappa_settings settings)
    : settings_(std::move(settings))
{
}

// Reads every file a slightly widened cone needs, keeps the records no
// fainter than the request, and selects the stars at the date asked for.
// Throws std::runtime_error when no folder is set, a file is missing, or a
// file is not a whole number of records.
Cone_result
Grappa_catalog::cone(const Cone &request)
{
    if (settings_.dir.empty()) {
        throw std::runtime_error("GRAPPA3E: no folder is set for the "
            "catalog; name it with --grappa or as \"grappa3e_dir\" in the "
            "\"catalog\" section of the observatory file");
    }
    // A star may have moved a little since 2016, so files are read for a
    // cone slightly wider than the one asked for; the stars are then
    // chosen by where they are at the date asked for.
    const double years = std::fabs(request.epoch_year - 2016.0);
    const double margin = std::min(1.0, 0.003 * (years + 1.0));
    const std::vector<Grappa_zone> zones = grappa_zones(request.ra_deg,
        request.dec_deg, request.radius_deg + margin);

    std::vector<Catalog_row> rows;
    std::vector<unsigned char> buffer;
    for (const Grappa_zone &zone : zones) {
        const std::string path = grappa_zone_path(settings_.dir, zone);
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            throw std::runtime_error("GRAPPA3E: " + path + " is not there. "
                "It comes in the archive '" + grappa_band_of(zone).file +
                "'; 'objectica catalog --grappa-bands' shows what is "
                "installed");
        }
        in.seekg(0, std::ios::end);
        const std::streamoff size = in.tellg();
        in.seekg(0, std::ios::beg);
        if (size < 0 || size % k_grappa_record != 0) {
            throw std::runtime_error("GRAPPA3E: " + path + " is " +
                std::to_string(static_cast<long long>(size)) + " bytes, "
                "which is not a whole number of 52-byte records; the file "
                "is damaged or was not fully unpacked");
        }
        buffer.resize(static_cast<std::size_t>(size));
        if (size > 0 && !in.read(reinterpret_cast<char *>(buffer.data()),
                size)) {
            throw std::runtime_error("GRAPPA3E: " + path +
                " could not be read");
        }
        for (std::size_t at = 0; at + k_grappa_record <= buffer.size();
            at += k_grappa_record) {
            // Only the magnitude is looked at before a record is kept:
            // most of a file's stars are fainter than any field asks for.
            const unsigned char *record = buffer.data() + at;
            if ((record[39] & k_has_g) == 0 ||
                magnitude(record + 40, true) > request.faintest) {
                continue;
            }
            rows.push_back(decode_grappa_record(record));
        }
    }
    Cone_result out;
    out.stars = select_cone(rows, request);
    out.origin = settings_.dir + " (" + std::to_string(zones.size()) +
        (zones.size() == 1 ? " file)" : " files)");
    out.from_cache = false;
    return out;
}

}  // namespace objectica
