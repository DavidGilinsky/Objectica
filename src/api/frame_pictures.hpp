// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/frame_pictures.hpp
// Purpose:       For a recorded frame: a picture cut around a place on the
//                sky, as PNG, and the list of what is in that picture.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The frame's file and its solved table are found through the database by
// the frame's id; a request never names a file. The place asked for is
// turned into a frame position by the plate solution in the table's
// header, and the picture is cut there (cutout.hpp says how).
//
// The list of what is in a picture is drawn by the browser over it, so
// labels can be switched without fetching the picture again. Positions in
// it are in picture pixels: (0, 0) the center of the top left pixel, x to
// the right, y down. Each item has a "kind":
//   "predicted"  where a known object should be, from its orbit
//   "measured"   where it was measured, when it was found
//   "star"       a source matched to a reference star, with its G
//   "source"     any other source of the frame's table
//
// Units: degrees on the sky; `size` in picture pixels; `stretch` in noise
// units above the sky.
#pragma once

#include <string>

#include "database.hpp"
#include "dialect.hpp"

namespace objectica {

// What is asked of a frame.
struct Picture_request {
    long long frame_id = 0;
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    int size = 256;
    double stretch = 12.0;
};

// An answer: the body with its HTTP status. On a failure the body is a
// sentence saying why, and the status is 404 (no such frame, no file, no
// plate solution, or the place is not on the frame) or 400 (a value out of
// range).
struct Picture_answer {
    int status = 200;
    std::string body;
};

// Checks the request's values: a size from 16 to 1024, a stretch from 1 to
// 1000, a right ascension from 0 to 360 and a declination from -90 to 90,
// all finite. Returns an empty text when they pass, or the fault.
std::string picture_request_fault(const Picture_request &request);

// The picture as PNG bytes. Throws Db_error when the database fails.
Picture_answer frame_cutout_png(Database &db, const Dialect_table &dialects,
    const Picture_request &request);

// The list of what is in that picture, as JSON text:
// {"frame": {...}, "picture": {"size", "arcsec_per_pixel", "covered"},
//  "center": {"ra_deg", "dec_deg", "x", "y"}, "items": [...]}.
// Throws Db_error when the database fails.
Picture_answer frame_overlay_json(Database &db,
    const Dialect_table &dialects, const Picture_request &request);

}  // namespace objectica
