// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/frame_pictures.cpp
// Purpose:       For a recorded frame: a picture cut around a place on the
//                sky, as PNG, and the list of what is in that picture.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "frame_pictures.hpp"

#include <cmath>
#include <cstdlib>
#include <optional>

#include "bayer.hpp"
#include "cutout.hpp"
#include "fits_file.hpp"
#include "json.hpp"
#include "png_file.hpp"
#include "projection.hpp"
#include "wcs_cards.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// A failure with its status.
Picture_answer
failed(int status, const std::string &why)
{
    Picture_answer out;
    out.status = status;
    out.body = why;
    return out;
}

// What both answers need of a frame: where its files are, how its picture
// sits on it, and the solution that turns sky into pixels.
struct Located {
    Picture_answer problem;         // status 200 when all is well
    std::string frame_name;
    std::string frame_path;
    std::string table_path;
    std::string mid_utc;
    long long frame_set_id = 0;
    std::string table_name;
    Header header;                  // the table's primary header
    Fits_table table;               // its sources
    Sky_wcs wcs;
    double scale_arcsec = 0.0;      // per frame pixel
    bool mosaic = false;
    bool bottom_up = false;
    std::optional<Cfa_layout> layout;
    long width = 0;
    long height = 0;
    double center_x = 0.0;          // frame pixels
    double center_y = 0.0;
    Cutout_geometry geometry;
};

// Finds the frame, reads its table's header and sources, and places the
// picture. Any failure is in `problem`.
Located
locate(Database &db, const Dialect_table &dialects,
    const Picture_request &request)
{
    Located out;
    const std::string fault = picture_request_fault(request);
    if (!fault.empty()) {
        out.problem = failed(400, fault);
        return out;
    }
    const Db_rows rows = db.query("SELECT f.name, f.path, f.mid_utc,"
        " f.frame_set_id, s.table_path, s.solved, s.scale_arcsec"
        " FROM frame f LEFT JOIN solution s ON s.frame_id = f.id"
        " WHERE f.id = ?", {std::to_string(request.frame_id)});
    if (rows.rows.empty()) {
        out.problem = failed(404, "no frame has that id");
        return out;
    }
    const auto &row = rows.rows.front();
    out.frame_name = row.at(0).value_or(std::string());
    out.frame_path = row.at(1).value_or(std::string());
    out.mid_utc = row.at(2).value_or(std::string());
    out.frame_set_id = std::atoll(row.at(3).value_or("0").c_str());
    out.table_path = row.at(4).value_or(std::string());
    if (out.table_path.empty() || row.at(5).value_or("0") != "1") {
        out.problem = failed(404, "the frame has no plate solution");
        return out;
    }
    try {
        out.table = read_fits_table(out.table_path, "SOURCES", out.header);
    } catch (const std::exception &) {
        out.problem = failed(404, "the frame's solved table cannot be read");
        return out;
    }
    const std::size_t slash = out.table_path.find_last_of('/');
    out.table_name = slash == std::string::npos ? out.table_path :
        out.table_path.substr(slash + 1);
    const std::optional<Sky_wcs> wcs = wcs_from_header(out.header);
    if (!wcs) {
        out.problem = failed(404, "the table holds no plate solution");
        return out;
    }
    out.wcs = *wcs;
    out.scale_arcsec = std::atof(row.at(6).value_or("0").c_str());
    out.width = static_cast<long>(
        out.header.number("OBJWIDTH").value_or(0.0));
    out.height = static_cast<long>(
        out.header.number("OBJHEIGH").value_or(0.0));
    const Frame_meta meta = resolve_frame_meta(out.header, dialects);
    out.bottom_up = meta.bottom_up;
    if (meta.bayer_pattern) {
        out.layout = make_cfa_layout(*meta.bayer_pattern,
            meta.bayer_x_offset, meta.bayer_y_offset, meta.bottom_up,
            out.height);
        out.mosaic = out.layout.has_value();
    }
    if (!sky_to_pixel(out.wcs, request.ra_deg, request.dec_deg,
            out.center_x, out.center_y) ||
        out.center_x < -0.5 || out.center_y < -0.5 ||
        out.center_x > static_cast<double>(out.width) - 0.5 ||
        out.center_y > static_cast<double>(out.height) - 0.5) {
        out.problem = failed(404, "that place is not on the frame");
        return out;
    }
    // What a step of 1 frame pixel each way is on the sky at the center,
    // in degrees on a great circle, to turn the picture north up.
    double ra0 = 0.0, dec0 = 0.0, ra1 = 0.0, dec1 = 0.0, ra2 = 0.0,
        dec2 = 0.0;
    pixel_to_sky(out.wcs, out.center_x, out.center_y, ra0, dec0);
    pixel_to_sky(out.wcs, out.center_x + 1.0, out.center_y, ra1, dec1);
    pixel_to_sky(out.wcs, out.center_x, out.center_y + 1.0, ra2, dec2);
    const double k_pi = 3.14159265358979323846;
    const double cos_dec = std::cos(dec0 * k_pi / 180.0);
    const auto wrapped = [](double d) {
        return d > 180.0 ? d - 360.0 : (d < -180.0 ? d + 360.0 : d);
    };
    const Orientation turn = orientation_north_up(
        wrapped(ra1 - ra0) * cos_dec, dec1 - dec0,
        wrapped(ra2 - ra0) * cos_dec, dec2 - dec0);
    out.geometry = cutout_geometry(out.center_x, out.center_y,
        request.size, out.mosaic, turn);
    return out;
}

// A number for JSON: null when it is not finite.
Json
number_json(double value)
{
    return std::isfinite(value) ? Json(value) : Json(nullptr);
}

}  // namespace

// The limits of a request's values.
std::string
picture_request_fault(const Picture_request &request)
{
    if (request.size < 16 || request.size > 1024) {
        return "size is from 16 to 1024";
    }
    if (!(request.stretch >= 1.0 && request.stretch <= 1000.0)) {
        return "stretch is from 1 to 1000";
    }
    if (!(request.ra_deg >= 0.0 && request.ra_deg <= 360.0)) {
        return "ra is from 0 to 360 degrees";
    }
    if (!(request.dec_deg >= -90.0 && request.dec_deg <= 90.0)) {
        return "dec is from -90 to 90 degrees";
    }
    return std::string();
}

// Cuts the picture from the frame's file and packs it as PNG.
Picture_answer
frame_cutout_png(Database &db, const Dialect_table &dialects,
    const Picture_request &request)
{
    const Located at = locate(db, dialects, request);
    if (at.problem.status != 200) {
        return at.problem;
    }
    if (at.frame_path.empty()) {
        return failed(404, "the frame's file was not found when the night "
            "was recorded");
    }
    try {
        Fits_rows frame(at.frame_path);
        if (frame.width() != at.width || frame.height() != at.height) {
            return failed(404, "the frame's file is not the size its table "
                "was made from");
        }
        const Cutout cut = cut_picture(frame,
            at.layout ? &*at.layout : nullptr, at.geometry, request.stretch);
        Picture_answer out;
        out.body = png_gray(cut.geometry.size, cut.geometry.size,
            cut.pixels);
        return out;
    } catch (const std::exception &) {
        return failed(404, "the frame's file cannot be read");
    }
}

// Lists the known objects' places and the table's sources that fall in
// the picture.
Picture_answer
frame_overlay_json(Database &db, const Dialect_table &dialects,
    const Picture_request &request)
{
    const Located at = locate(db, dialects, request);
    if (at.problem.status != 200) {
        return at.problem;
    }
    const Cutout_geometry &g = at.geometry;
    Json out;
    out["frame"] = {{"id", request.frame_id}, {"name", at.frame_name},
        {"mid_utc", at.mid_utc}};
    out["picture"] = {{"size", g.size},
        {"arcsec_per_pixel", number_json(at.scale_arcsec * g.step)},
        {"frame_pixels_per_pixel", g.step}};
    double cx = 0.0;
    double cy = 0.0;
    g.to_picture(at.center_x, at.center_y, cx, cy);
    out["center"] = {{"ra_deg", request.ra_deg},
        {"dec_deg", request.dec_deg}, {"x", cx}, {"y", cy}};
    Json items = Json::array();

    // The known objects of this frame: where each was predicted and, when
    // it was found, where it was measured.
    const Db_rows known = db.query("SELECT `object`, `name`, `outcome`,"
        " `pred_x`, `pred_y`, `ra`, `dec`, `pred_v`, `kept`, `rate`, `pa`"
        " FROM known_position WHERE frame_set_id = ? AND `frame` = ?"
        " ORDER BY `object`",
        {std::to_string(at.frame_set_id), at.table_name});
    for (const auto &row : known.rows) {
        const std::string object = row.at(0).value_or(std::string());
        const std::string name = row.at(1).value_or(std::string());
        const std::string outcome = row.at(2).value_or(std::string());
        double x = 0.0;
        double y = 0.0;
        if (row.at(3) && row.at(4)) {
            g.to_picture(std::atof(row.at(3)->c_str()),
                std::atof(row.at(4)->c_str()), x, y);
            if (g.inside(x, y)) {
                Json item = {{"kind", "predicted"}, {"object", object},
                    {"label", name}, {"x", x}, {"y", y},
                    {"outcome", outcome}};
                item["pred_v"] = row.at(7) ?
                    Json(std::atof(row.at(7)->c_str())) : Json(nullptr);
                item["rate"] = row.at(9) ?
                    Json(std::atof(row.at(9)->c_str())) : Json(nullptr);
                item["pa"] = row.at(10) ?
                    Json(std::atof(row.at(10)->c_str())) : Json(nullptr);
                items.push_back(std::move(item));
            }
        }
        if (row.at(5) && row.at(6)) {
            double fx = 0.0;
            double fy = 0.0;
            if (sky_to_pixel(at.wcs, std::atof(row.at(5)->c_str()),
                    std::atof(row.at(6)->c_str()), fx, fy)) {
                g.to_picture(fx, fy, x, y);
                if (g.inside(x, y)) {
                    items.push_back({{"kind", "measured"},
                        {"object", object}, {"label", name}, {"x", x},
                        {"y", y}, {"kept",
                        row.at(8).value_or("0") != "0" &&
                        std::atof(row.at(8)->c_str()) > 0.0}});
                }
            }
        }
    }

    // The frame's sources: those on a reference star, and the rest.
    const Table_column *xs = at.table.column("x");
    const Table_column *ys = at.table.column("y");
    const Table_column *star = at.table.column("STAR_G");
    const Table_column *mag = at.table.column("MAG");
    if (xs != nullptr && ys != nullptr) {
        for (std::size_t i = 0; i < xs->values.size(); ++i) {
            double x = 0.0;
            double y = 0.0;
            g.to_picture(xs->values[i], ys->values[i], x, y);
            if (!g.inside(x, y)) {
                continue;
            }
            const bool on_star = star != nullptr &&
                i < star->values.size() && std::isfinite(star->values[i]);
            Json item = {{"kind", on_star ? "star" : "source"}, {"x", x},
                {"y", y}};
            if (on_star) {
                item["g"] = star->values[i];
            }
            if (mag != nullptr && i < mag->values.size()) {
                item["mag"] = number_json(mag->values[i]);
            }
            items.push_back(std::move(item));
        }
    }
    out["items"] = std::move(items);
    Picture_answer answer;
    answer.body = out.dump();
    return answer;
}

}  // namespace objectica
