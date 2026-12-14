// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/dialect_test.cpp
// Purpose:       Tests for the dialect table and resolve_frame_meta, using
//                headers modeled on what N.I.N.A., TheSky, the ASIAir and
//                PixInsight write. Site values are invented.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "dialect.hpp"
#include "test_util.hpp"

namespace {

using objectica::Card;
using objectica::Frame_meta;
using objectica::Frame_type;
using objectica::Header;

// Adds a card with a string value to the header.
void
put(Header &h, const std::string &key, const std::string &value)
{
    Card c;
    c.key = key;
    c.value = value;
    c.is_string = true;
    h.add(c);
}

// Adds a card with a numeric value to the header.
void
put(Header &h, const std::string &key, double value)
{
    // 17 significant digits, so the header text holds the exact double.
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", value);
    Card c;
    c.key = key;
    c.value = buf;
    h.add(c);
}

// True when got holds a value within tol of want.
bool
near(const std::optional<double> &got, double want, double tol)
{
    return got.has_value() && std::fabs(*got - want) <= tol;
}

// True when one of the frame's warnings holds part.
bool
has_warning(const Frame_meta &meta, const std::string &part)
{
    for (const std::string &w : meta.warnings) {
        if (w.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

const char *k_small_table = R"({
  "default_fields": {
    "frame_type": ["IMAGETYP"],
    "exposure_s": ["EXPTIME", "EXPOSURE"],
    "site_long": ["SITELONG"]
  },
  "default_frame_types": {"light": "light"},
  "dialects": [
    {"name": "west", "match": [{"keyword": "SWCREATE", "prefix": "West"}],
     "fields": {"site_long": [{"keyword": "SITELONG", "west_positive": true}]},
     "frame_types": {"Science": "light"}}
  ]
})";

}  // namespace

// Holds parse_dialect_table and resolve_frame_meta to a small table written
// here (fallback order, a dialect's override, warnings for what cannot be
// read), then, when OBJ_TEST_DIALECTS names the shipped table, to headers in
// the vocabulary of N.I.N.A., TheSky, ASIAir and PixInsight.
int
main()
{
    // ---- the table itself ----
    const objectica::Dialect_table small =
        objectica::parse_dialect_table(k_small_table);
    test::check_eq(small.dialects.size(), std::size_t(1), "one dialect");
    test::check_eq(small.default_fields.at("exposure_s").size(),
        std::size_t(2), "2 exposure keywords");

    for (const char *bad : {"not json", "{}",
        R"({"default_fields": {"x": "notalist"},
            "default_frame_types": {}, "dialects": []})",
        R"({"default_fields": {"x": [42]},
            "default_frame_types": {}, "dialects": []})",
        R"({"default_fields": {}, "default_frame_types": {},
            "dialects": [{"name": "n"}]})"}) {
        bool threw = false;
        try {
            objectica::parse_dialect_table(bad);
        } catch (const std::runtime_error &) {
            threw = true;
        }
        test::check(threw, std::string("rejects table: ") + bad);
    }

    // ---- fallback order, dialect override, warnings ----
    {
        Header h;
        put(h, "SWCREATE", "Western Capture 2");
        put(h, "IMAGETYP", "SCIENCE");
        put(h, "EXPOSURE", 45.0);
        put(h, "SITELONG", "+111 15 00.00");
        const Frame_meta m = objectica::resolve_frame_meta(h, small);
        test::check_eq(m.dialect, std::string("west"), "dialect by prefix");
        test::check(m.frame_type == Frame_type::Light,
            "dialect frame type, case-insensitive");
        test::check(near(m.exposure_s, 45.0, 0), "second keyword is used");
        test::check_eq(m.sources.at("exposure_s"), std::string("EXPOSURE"),
            "source records the keyword used");
        test::check(near(m.site_long_deg, -111.25, 1e-9),
            "west-positive longitude is negated");
        test::check(m.warnings.empty(), "no warnings");
        test::check(!m.date_obs.has_value() && !m.gain.has_value(),
            "absent fields stay empty");
    }
    {
        Header h;
        put(h, "IMAGETYP", "Mystery");
        put(h, "EXPTIME", "long");
        put(h, "SITELONG", "east of here");
        const Frame_meta m = objectica::resolve_frame_meta(h, small);
        test::check_eq(m.dialect, std::string("unknown"), "no dialect");
        test::check(m.frame_type == Frame_type::Unknown,
            "unknown frame type");
        test::check(has_warning(m, "Mystery"), "unknown type is reported");
        test::check(!m.exposure_s && has_warning(m, "EXPTIME"),
            "unreadable number is reported, not guessed");
        test::check(!m.site_long_deg && has_warning(m, "SITELONG"),
            "unreadable angle is reported");
    }

    // ---- the shipped table, against each program's vocabulary ----
    const char *path = std::getenv("OBJ_TEST_DIALECTS");
    if (path == nullptr) {
        std::cerr << "OBJ_TEST_DIALECTS not set; shipped table not tested\n";
        return test::test_result();
    }
    const objectica::Dialect_table table =
        objectica::load_dialect_table(path);

    {   // N.I.N.A.
        Header h;
        put(h, "SWCREATE", "N.I.N.A. 3.2.0.9001 (x64)");
        put(h, "IMAGETYP", "LIGHT");
        put(h, "EXPTIME", 300.0);
        put(h, "DATE-OBS", "2025-11-27T04:15:52.836847");
        put(h, "DATE-AVG", "2025-11-27T04:18:23.402094");
        put(h, "INSTRUME", "ZWO ASI6200MC Pro");
        put(h, "GAIN", 100.0);
        put(h, "FOCALLEN", 1295.0);
        put(h, "XPIXSZ", 3.76);
        put(h, "XBINNING", 1.0);
        put(h, "RA", 311.407362340753);
        put(h, "DEC", 30.7169186028038);
        put(h, "OBJCTRA", "20 45 42");
        put(h, "OBJCTDEC", "+30 43 00");
        put(h, "SITELAT", 31.5);
        put(h, "SITELONG", -111.25);
        put(h, "SITEELEV", 700.0);
        put(h, "BAYERPAT", "RGGB");
        put(h, "XBAYROFF", 0.0);
        put(h, "YBAYROFF", 0.0);
        put(h, "ROWORDER", "TOP-DOWN");
        put(h, "PIERSIDE", "East");
        const Frame_meta m = objectica::resolve_frame_meta(h, table);
        test::check_eq(m.dialect, std::string("nina"), "nina dialect");
        test::check(m.frame_type == Frame_type::Light, "nina light");
        test::check(m.date_obs && m.date_avg, "nina has both times");
        test::check(near(m.ra_deg, 311.407362340753, 1e-9),
            "nina RA is decimal degrees");
        test::check_eq(m.sources.at("ra"), std::string("RA"), "RA source");
        test::check(near(m.site_long_deg, -111.25, 1e-9),
            "nina longitude is already east-positive");
        test::check(near(objectica::pixel_scale_arcsec(m), 0.5989, 1e-4),
            "scale is 0.599 arcsec per pixel");
        test::check(!m.bottom_up, "TOP-DOWN is not bottom-up");
        test::check(!m.has_wcs, "no WCS");
        test::check(m.warnings.empty(), "nina: no warnings");
    }
    {   // TheSky: sexagesimal, west-positive SITELONG beside OBSGEO-L.
        Header h;
        put(h, "SWCREATE", "TheSky Version 10.5.0 Build 13960 (64 bit)");
        put(h, "IMAGETYP", "Light Frame");
        put(h, "EXPTIME", 120.0);
        put(h, "DATE-OBS", "2025-11-09T06:53:58.122");
        put(h, "OBJCTRA", "23 38 49.221");
        put(h, "OBJCTDEC", "+27 02 44.58");
        put(h, "SITELAT", "+31 30 00.00");
        put(h, "SITELONG", "+111 15 00.00");
        put(h, "OBSGEO-B", 31.5);
        put(h, "OBSGEO-L", -111.25);
        put(h, "OBSGEO-H", 700.0);
        put(h, "GAINRAW", 100.0);
        put(h, "BAYERPAT", "RGGB");
        const Frame_meta m = objectica::resolve_frame_meta(h, table);
        test::check_eq(m.dialect, std::string("thesky"), "thesky dialect");
        test::check(m.frame_type == Frame_type::Light, "'Light Frame'");
        test::check(near(m.ra_deg,
            15.0 * (23.0 + 38.0 / 60.0 + 49.221 / 3600.0), 1e-9),
            "3-field RA is hours, converted to degrees");
        test::check(near(m.dec_deg, 27.0 + 2.0 / 60.0 + 44.58 / 3600.0,
            1e-9), "3-field Dec is degrees");
        test::check(near(m.site_long_deg, -111.25, 1e-9),
            "thesky longitude comes out east-positive");
        test::check(m.warnings.empty(),
            "the 2 longitude keywords agree once the sign is handled");
        test::check(near(m.gain, 100.0, 0), "GAINRAW is the gain fallback");
        test::check(!m.date_avg.has_value(), "TheSky writes no DATE-AVG");
    }
    {   // A TheSky header whose 2 longitudes truly disagree.
        Header h;
        put(h, "SWCREATE", "TheSky Version 10");
        put(h, "SITELONG", "+111 15 00.00");
        put(h, "OBSGEO-L", -111.75);
        const Frame_meta m = objectica::resolve_frame_meta(h, table);
        test::check(has_warning(m, "site_long"),
            "a real disagreement is reported");
        test::check(near(m.site_long_deg, -111.75, 1e-9),
            "the first keyword in the table wins");
    }
    {   // ASIAir: both EXPTIME and EXPOSURE, a WCS, no ROWORDER.
        Header h;
        put(h, "CREATOR", "ZWO ASIAIR Plus");
        put(h, "IMAGETYP", "Light");
        put(h, "EXPOSURE", 60.0);
        put(h, "EXPTIME", 60.0);
        put(h, "DATE-OBS", "2026-10-04T08:36:57.336498");
        put(h, "RA", 355.108335);
        put(h, "DEC", 27.066944);
        put(h, "CTYPE1", "RA---TAN-SIP");
        put(h, "CRVAL1", 354.967123704);
        put(h, "BAYERPAT", "RGGB");
        const Frame_meta m = objectica::resolve_frame_meta(h, table);
        test::check_eq(m.dialect, std::string("asiair"), "asiair dialect");
        test::check(m.has_wcs, "WCS detected");
        test::check(near(m.exposure_s, 60.0, 0), "exposure");
        test::check(m.warnings.empty(), "asiair: no warnings");
    }
    {   // PixInsight master: quoted numbers, LAT-OBS, elevation conflict.
        Header h;
        put(h, "PROGRAM", "PixInsight 1.8.9-3");
        put(h, "IMAGETYP", "Master Dark");
        put(h, "EXPTIME", 90.0);
        put(h, "XBINNING", "1.0");
        put(h, "LAT-OBS", 31.5);
        put(h, "LONG-OBS", -111.25);
        put(h, "OBSGEO-H", 700.0);
        put(h, "ALT-OBS", 725.0);
        const Frame_meta m = objectica::resolve_frame_meta(h, table);
        test::check_eq(m.dialect, std::string("pixinsight"), "pixinsight");
        test::check(m.frame_type == Frame_type::MasterDark, "master dark");
        test::check(near(m.binning, 1.0, 0), "quoted binning reads");
        test::check(near(m.site_lat_deg, 31.5, 1e-9), "LAT-OBS fallback");
        test::check(has_warning(m, "site_elev_m"),
            "elevations 25 m apart are reported");
    }
    test::check_eq(std::string(objectica::frame_type_name(
        Frame_type::FlatDark)), std::string("flat_dark"), "type name");
    return test::test_result();
}
